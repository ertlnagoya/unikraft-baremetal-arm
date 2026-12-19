/* runner.c — bare-metal runner for rpi-redis-port (CONFIG_APPRPIREDIS_RUNNER)
 *
 * Redis does not finish in main but keeps running, so a separate thread does the following:
 *  - extend the watchdog every second (CONFIG_APPRPINET_RPIWDT. With the cooperative scheduler, if Redis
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
#if CONFIG_APPRPIREDIS_MEMSTATS
#include <stdio.h>
#include <uk/alloc.h>

/* For resource comparison (CONFIG_APPRPIREDIS_MEMSTATS): allocator statistics (LIBUKALLOC_IFSTATS_GLOBAL, including page-granular rounding).
 * Usage at the time the runner thread is created (before Redis's main) is the baseline; printed every 10 seconds and at the end.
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
#endif /* CONFIG_APPRPIREDIS_MEMSTATS */
#if CONFIG_APPRPIREDIS_TLSFSTATS
#include <stdio.h>
#include <stdint.h>
#include <uk/alloc.h>
/* TLSF 2.4.6 (lib-tlsf). The pool is right after the allocator struct (same as glue.c in lib-tlsf) */
size_t get_used_size(void *mem_pool);
size_t get_max_size(void *mem_pool);
#define TLSF_POOL()	((void *)((uintptr_t)uk_alloc_get_default() + sizeof(struct uk_alloc)))

/* For resource comparison (CONFIG_APPRPIREDIS_TLSFSTATS): print the usage and peak counted by TLSF as increments from the time
 * the runner thread was created (before Redis's main). TLSF 2.4.6 subtracts from used_size each time a region is added, so the raw value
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
#endif /* CONFIG_APPRPIREDIS_TLSFSTATS */

/* Leave in RAM how far it got (there is no UART, so this is for diagnosis when it stalls). 1 = platform init stage,
 * 2 = late init stage (creates the runner thread), 3 = just before calling main (Redis), 4 or more = seconds the runner
 * has run + 4. Overwritten by the final result (below)
 */
void rpiredis_mark(unsigned long stage)
{
#if CONFIG_APPRPINET_RESULT
	ukresult_begin();
	ukresult_put("redis_stage", stage);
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
		rpiredis_mark(4 + s);
#if CONFIG_APPRPIREDIS_MEMSTATS
		if (s % 10 == 0)
			mem_print(s);
#endif /* CONFIG_APPRPIREDIS_MEMSTATS */
#if CONFIG_APPRPIREDIS_TLSFSTATS
		if (s % 10 == 0)
			tlsf_print(s);
#endif /* CONFIG_APPRPIREDIS_TLSFSTATS */
		uk_sched_thread_sleep(UKARCH_NSEC_PER_SEC);
	}
	uk_pr_info("runner: %d s elapsed\n", CONFIG_APPRPINET_RUN_SECONDS);
#if CONFIG_APPRPIREDIS_MEMSTATS
	mem_print(CONFIG_APPRPINET_RUN_SECONDS);
#endif /* CONFIG_APPRPIREDIS_MEMSTATS */
#if CONFIG_APPRPIREDIS_TLSFSTATS
	tlsf_print(CONFIG_APPRPINET_RUN_SECONDS);
#endif /* CONFIG_APPRPIREDIS_TLSFSTATS */
#if CONFIG_APPRPINET_RESULT
	ukresult_begin();
	ukresult_put("redis_stage", 4 + CONFIG_APPRPINET_RUN_SECONDS);
	ukresult_put("redis_run_s", CONFIG_APPRPINET_RUN_SECONDS);
#if CONFIG_APPRPIREDIS_MEMSTATS
	{
		struct uk_alloc_stats ms;

		uk_alloc_stats_get_global(&ms);
		ukresult_put("mem_boot_cur", mem_boot_cur);
		ukresult_put("mem_max", ms.max_mem_use);
		ukresult_put("mem_cur", ms.cur_mem_use);
		ukresult_put("mem_max_nb", ms.max_nb_allocs);
		ukresult_put("mem_allocs", ms.tot_nb_allocs);
	}
#endif /* CONFIG_APPRPIREDIS_MEMSTATS */
#if CONFIG_APPRPIREDIS_TLSFSTATS
	ukresult_put("tlsf_peak_since_init", get_max_size(TLSF_POOL()) - tlsf_used0);
	ukresult_put("tlsf_cur_since_init", get_used_size(TLSF_POOL()) - tlsf_used0);
#endif /* CONFIG_APPRPIREDIS_TLSFSTATS */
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
	rpiredis_mark(1);
	return 0;
}

uk_plat_initcall_prio(runner_early, 0, UK_PRIO_EARLIEST);

static int runner_init(struct uk_init_ctx *ictx __unused)
{
	rpiredis_mark(2);
#if CONFIG_APPRPIREDIS_TLSFSTATS
	tlsf_used0 = (long)get_used_size(TLSF_POOL());
	tlsf_max0 = (long)get_max_size(TLSF_POOL());
#endif /* CONFIG_APPRPIREDIS_TLSFSTATS */
#if CONFIG_APPRPIREDIS_MEMSTATS
	{
		struct uk_alloc_stats ms;

		uk_alloc_stats_get_global(&ms);
		mem_boot_cur = ms.cur_mem_use;
	}
#endif /* CONFIG_APPRPIREDIS_MEMSTATS */
	if (!uk_sched_thread_create(uk_sched_current(), runner, NULL, "runner"))
		uk_pr_err("runner: could not create the thread\n");
	return 0;
}

uk_late_initcall(runner_init, 0x0);

/* Wrap main (--wrap=main in Makefile.uk). Discard the DT bootargs (Linux cmdline.txt etc.) and start redis-server with
 * the options redis-port was run with on KVM: persistence off, so there is no fork()
 */
int __real_main(int argc, char *argv[]);

int __wrap_main(int argc __unused, char *argv[] __unused)
{
	static char *args[] = { "redis-server", "--port", "6379", "--bind", "0.0.0.0", "--save", "",
				"--appendonly", "no", "--repl-diskless-sync", "no", "--protected-mode", "no",
				"--daemonize", "no", NULL };

	rpiredis_mark(3);
	return __real_main(sizeof(args) / sizeof(args[0]) - 1, args);
}
