/* runner.c — bare-metal runner for rpi-nginx-port (CONFIG_APPRPINGINX_RUNNER)
 *
 * nginx does not finish in main but keeps running, so a separate thread does the following:
 *  - extend the watchdog every second (CONFIG_APPRPINET_RPIWDT. With the cooperative scheduler, if nginx
 *    keeps running without yielding it cannot be extended, and the system is reset and returns to Linux)
 *  - after CONFIG_APPRPINET_RUN_SECONDS seconds, leave the driver's counted amounts (rp1gem_report) at the top of RAM
 *    (CONFIG_APPRPINET_RESULT) and reboot (CONFIG_APPRPINET_REBOOT). They are read with pi-result.py in Linux after returning
 */
#include <uk/arch/time.h>
#include <uk/init.h>
#include <uk/print.h>
#include <uk/sched.h>
#if CONFIG_APPRPINET_REBOOT
#include <uk/pm.h>
#endif /* CONFIG_APPRPINET_REBOOT */
#if CONFIG_APPRPINET_RESULT
#include "ukresult.h"
#include <lwip/netif.h>
#if CONFIG_APPRPINET_RP1GEM
void rp1gem_report(void);
#endif /* CONFIG_APPRPINET_RP1GEM */
#endif /* CONFIG_APPRPINET_RESULT */
#if CONFIG_APPRPINET_RPIWDT
void rpiwdt_kick(void);
#endif /* CONFIG_APPRPINET_RPIWDT */
#if CONFIG_APPRPINGINX_MEMSTATS
#include <stdio.h>
#include <uk/alloc.h>

/* For resource comparison (CONFIG_APPRPINGINX_MEMSTATS): allocator statistics (LIBUKALLOC_IFSTATS_GLOBAL, including page-granular rounding).
 * Usage at the time the runner thread is created (before nginx's main) is the baseline; printed every 10 seconds and at the end.
 * Counted the same way as APPRPISQLITE_MEMSTATS in ../rpi-sqlite-port
 */
static long mem_boot_cur;

static void mem_print(int s)
{
	struct uk_alloc_stats ms;

	uk_alloc_stats_get_global(&ms);
	printf("P4: mem t=%d boot_cur=%ld max=%ld cur=%ld max_nb=%ld allocs=%lu\n", s, mem_boot_cur,
	       (long)ms.max_mem_use, (long)ms.cur_mem_use, (long)ms.max_nb_allocs,
	       (unsigned long)ms.tot_nb_allocs);
	fflush(stdout);
}
#endif /* CONFIG_APPRPINGINX_MEMSTATS */
#if CONFIG_APPRPINGINX_TLSFSTATS
#include <stdio.h>
#include <stdint.h>
#include <uk/alloc.h>
/* TLSF 2.4.6 (lib-tlsf). The pool is right after the allocator struct (same as glue.c in lib-tlsf) */
size_t get_used_size(void *mem_pool);
size_t get_max_size(void *mem_pool);
#define TLSF_POOL()	((void *)((uintptr_t)uk_alloc_get_default() + sizeof(struct uk_alloc)))

/* For resource comparison (CONFIG_APPRPINGINX_TLSFSTATS): print the usage and peak counted by TLSF as increments from the time
 * the runner thread was created (before nginx's main). TLSF 2.4.6 subtracts from used_size each time a region is added, so the raw value
 * wraps around right after boot. The peak record uses the same scale, so increments are readable (same as ../rpi-sqlite-port)
 */
static long tlsf_used0, tlsf_max0;

static void tlsf_print(int s)
{
	printf("P4: tlsf t=%d peak_since_init=%ld cur_since_init=%ld%s\n", s,
	       (long)get_max_size(TLSF_POOL()) - tlsf_used0,
	       (long)get_used_size(TLSF_POOL()) - tlsf_used0,
	       tlsf_max0 != tlsf_used0 ? " (WARNING: max != used at init; peak may be wrong)" : "");
	fflush(stdout);
}
#endif /* CONFIG_APPRPINGINX_TLSFSTATS */
#if CONFIG_APPRPINGINX_LIVE
#include <stdio.h>
#include <uk/plat/time.h>
#include <lwip/netif.h>
void rp1gem_traffic(unsigned long *rx_frames, unsigned long *rx_bytes,
		    unsigned long *tx_frames, unsigned long *tx_bytes);

/* For the video (CONFIG_APPRPINGINX_LIVE): once the address is known, print the URL once, and after that every second
 * print one line with the amounts received and sent (seconds below 0.1 Mbit/s are not printed). Output goes to stdout (console 0, also to UART0)
 */
static void live_tick(int s)
{
	static unsigned long rf0, rb0, tf0, tb0;
	static __nsec t0;
	static int shown;
	unsigned long rf, rb, tf, tb, us;
	__nsec t = ukplat_monotonic_clock();

	rp1gem_traffic(&rf, &rb, &tf, &tb);
	if (!shown && netif_default && !ip4_addr_isany_val(*netif_ip4_addr(netif_default))) {
		printf("\n*** nginx 1.28.3 on Unikraft, Raspberry Pi 5 bare metal: http://%s:8080/ ***\n\n",
		       ip4addr_ntoa(netif_ip4_addr(netif_default)));
		shown = 1;
	}
	us = (t - t0) / 1000;
	/* do not print for small traffic while idle (ARP, DHCP, etc.): only seconds where TX or RX is 0.1 Mbit/s or more */
	if (shown && t0 && us && ((tb - tb0) * 80 / us > 0 || (rb - rb0) * 80 / us > 0))
		printf("[%4d s] in %6lu pkt %6lu.%lu Mbit/s | out %6lu pkt %6lu.%lu Mbit/s\n", s,
		       rf - rf0, (rb - rb0) * 8 / us, (rb - rb0) * 80 / us % 10,
		       tf - tf0, (tb - tb0) * 8 / us, (tb - tb0) * 80 / us % 10);
	fflush(stdout);
	rf0 = rf, rb0 = rb, tf0 = tf, tb0 = tb, t0 = t;
}
#endif /* CONFIG_APPRPINGINX_LIVE */

/* Leave in RAM how far it got (there is no UART, so this is for diagnosis when it stalls). 1 = platform init stage,
 * 2 = late init stage (creates the runner thread), 3 = just before calling main (nginx), 4 or more = seconds the runner
 * has run + 4. Overwritten by the final result (below)
 */
void rpinginx_mark(unsigned long stage)
{
#if CONFIG_APPRPINET_RESULT
	ukresult_begin();
	ukresult_put("ngx_stage", stage);
	ukresult_commit();
#endif /* CONFIG_APPRPINET_RESULT */
}

static void runner(void *arg __unused)
{
	int s;

	for (s = 0; s < CONFIG_APPRPINET_RUN_SECONDS; s++) {
#if CONFIG_APPRPINET_RPIWDT
		rpiwdt_kick();
#endif /* CONFIG_APPRPINET_RPIWDT */
		rpinginx_mark(4 + s);
#if CONFIG_APPRPINGINX_LIVE
		live_tick(s);
#endif /* CONFIG_APPRPINGINX_LIVE */
#if CONFIG_APPRPINGINX_MEMSTATS
		if (s % 10 == 0)
			mem_print(s);
#endif /* CONFIG_APPRPINGINX_MEMSTATS */
#if CONFIG_APPRPINGINX_TLSFSTATS
		if (s % 10 == 0)
			tlsf_print(s);
#endif /* CONFIG_APPRPINGINX_TLSFSTATS */
		uk_sched_thread_sleep(UKARCH_NSEC_PER_SEC);
	}
	uk_pr_info("runner: %d s elapsed\n", CONFIG_APPRPINET_RUN_SECONDS);
#if CONFIG_APPRPINGINX_MEMSTATS
	mem_print(CONFIG_APPRPINET_RUN_SECONDS);
#endif /* CONFIG_APPRPINGINX_MEMSTATS */
#if CONFIG_APPRPINGINX_TLSFSTATS
	tlsf_print(CONFIG_APPRPINET_RUN_SECONDS);
#endif /* CONFIG_APPRPINGINX_TLSFSTATS */
#if CONFIG_APPRPINET_RESULT
	ukresult_begin();
	ukresult_put("ngx_stage", 4 + CONFIG_APPRPINET_RUN_SECONDS);
	ukresult_put("ngx_run_s", CONFIG_APPRPINET_RUN_SECONDS);
#if CONFIG_APPRPINGINX_MEMSTATS
	{
		struct uk_alloc_stats ms;

		uk_alloc_stats_get_global(&ms);
		ukresult_put("mem_boot_cur", mem_boot_cur);
		ukresult_put("mem_max", ms.max_mem_use);
		ukresult_put("mem_cur", ms.cur_mem_use);
		ukresult_put("mem_max_nb", ms.max_nb_allocs);
		ukresult_put("mem_allocs", ms.tot_nb_allocs);
	}
#endif /* CONFIG_APPRPINGINX_MEMSTATS */
#if CONFIG_APPRPINGINX_TLSFSTATS
	ukresult_put("tlsf_peak_since_init", get_max_size(TLSF_POOL()) - tlsf_used0);
	ukresult_put("tlsf_cur_since_init", get_used_size(TLSF_POOL()) - tlsf_used0);
#endif /* CONFIG_APPRPINGINX_TLSFSTATS */
	ukresult_put("net_ipv4", netif_default ?
		     lwip_ntohl(ip4_addr_get_u32(netif_ip4_addr(netif_default))) : 0);
#if CONFIG_APPRPINET_RP1GEM
	rp1gem_report();
#endif /* CONFIG_APPRPINET_RP1GEM */
	ukresult_commit();
#endif /* CONFIG_APPRPINET_RESULT */
#if CONFIG_APPRPINET_REBOOT
	uk_pm_sysrestart();
#endif /* CONFIG_APPRPINET_REBOOT */
}

static int runner_early(struct uk_init_ctx *ictx __unused)
{
	rpinginx_mark(1);
	return 0;
}

uk_plat_initcall_prio(runner_early, 0, UK_PRIO_EARLIEST);

static int runner_init(struct uk_init_ctx *ictx __unused)
{
	rpinginx_mark(2);
#if CONFIG_APPRPINGINX_TLSFSTATS
	tlsf_used0 = (long)get_used_size(TLSF_POOL());
	tlsf_max0 = (long)get_max_size(TLSF_POOL());
#endif /* CONFIG_APPRPINGINX_TLSFSTATS */
#if CONFIG_APPRPINGINX_MEMSTATS
	{
		struct uk_alloc_stats ms;

		uk_alloc_stats_get_global(&ms);
		mem_boot_cur = ms.cur_mem_use;
	}
#endif /* CONFIG_APPRPINGINX_MEMSTATS */
	if (!uk_sched_thread_create(uk_sched_current(), runner, NULL, "runner"))
		uk_pr_err("runner: could not create the thread\n");
	return 0;
}

uk_late_initcall(runner_init, 0x0);

/* Wrap main (--wrap=main in Makefile.uk). Discard the DT bootargs (Linux cmdline.txt etc.) and start nginx
 * without arguments (with the default prefix /usr/local/nginx/ and conf/nginx.conf)
 */
int __real_main(int argc, char *argv[]);

int __wrap_main(int argc __unused, char *argv[] __unused)
{
	static char arg0[] = "nginx";
	static char *args[] = { arg0, NULL };

	rpinginx_mark(3);
	return __real_main(1, args);
}
