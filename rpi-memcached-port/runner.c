/* runner.c — bare-metal runner for rpi-memcached-port (CONFIG_APPRPIMEMCACHED_RUNNER)
 *
 * memcached does not finish in main but keeps running, so a separate thread does the following:
 *  - extend the watchdog every second (CONFIG_APPRPINET_RPIWDT. With the cooperative scheduler, if memcached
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
#if CONFIG_APPRPIMEMCACHED_MEMSTATS
#include <stdio.h>
#include <uk/alloc.h>

/* For resource comparison (CONFIG_APPRPIMEMCACHED_MEMSTATS): allocator statistics (LIBUKALLOC_IFSTATS_GLOBAL, including page-granular rounding).
 * Usage at the time the runner thread is created (before memcached's main) is the baseline; printed every 10 seconds and at the end.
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
#endif /* CONFIG_APPRPIMEMCACHED_MEMSTATS */
#if CONFIG_APPRPIMEMCACHED_TLSFSTATS
#include <stdio.h>
#include <stdint.h>
#include <uk/alloc.h>
/* TLSF 2.4.6 (lib-tlsf). The pool is right after the allocator struct (same as glue.c in lib-tlsf) */
size_t get_used_size(void *mem_pool);
size_t get_max_size(void *mem_pool);
#define TLSF_POOL()	((void *)((uintptr_t)uk_alloc_get_default() + sizeof(struct uk_alloc)))

/* For resource comparison (CONFIG_APPRPIMEMCACHED_TLSFSTATS): print the usage and peak counted by TLSF as increments from the time
 * the runner thread was created (before memcached's main). TLSF 2.4.6 subtracts from used_size each time a region is added, so the raw value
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
#endif /* CONFIG_APPRPIMEMCACHED_TLSFSTATS */

#if CONFIG_APPRPIMEMCACHED_BUSY
#include <string.h>
#include <uk/plat/time.h>
#include <uk/thread.h>
#include <stdio.h>
/* How busy the one CPU is (CONFIG_APPRPIMEMCACHED_BUSY, ARM_NATIVE_BENCHMARK §1.6): every second, the time not spent in the
 * scheduler's idle thread (exec_time, kept by ukschedcoop on each switch), and for the busiest second the time of each thread.
 * Interrupts are counted in the thread they interrupt (in idle, as idle). The runner's own time is counted up to its last switch
 */
#if CONFIG_APPRPINET_RP1GEM_LAT
#include "../rpi-net-port/rp1gem-lat.h"
/* With CONFIG_APPRPINET_RP1GEM_LAT: the driver's counters for the busiest second (8 connections) and for the second with the most data
 * frames in among those with 3,000 to 15,000 (1 connection) */
static struct rp1gem_lat lat_prev, lat_d8, lat_d1;

static void lat_diff(struct rp1gem_lat *d, const struct rp1gem_lat *a, const struct rp1gem_lat *b)
{
	int k;

	d->area = a->area - b->area;
	d->rx_frames = a->rx_frames - b->rx_frames;
	d->rx_data = a->rx_data - b->rx_data;
	d->tx_frames = a->tx_frames - b->tx_frames;
	d->tx_data = a->tx_data - b->tx_data;
	d->irq2rx_n = a->irq2rx_n - b->irq2rx_n;
	d->irq2rx_ns = a->irq2rx_ns - b->irq2rx_ns;
	for (k = 0; k < 3; k++) {
		d->stall_n[k] = a->stall_n[k] - b->stall_n[k];
		d->stall_ns[k] = a->stall_ns[k] - b->stall_ns[k];
	}
}

static void lat_put(const char *p, const struct rp1gem_lat *d)
{
	char k[24];
	static const char *const from[3] = { "rx", "irq", "kick" };
	int i;

#define LP(name, v) do { snprintf(k, sizeof(k), "%s_%s", p, name); ukresult_put(k, (v)); } while (0)
	LP("rx_data", d->rx_data);
	LP("tx_data", d->tx_data);
	LP("resid_ns", d->rx_data ? d->area / d->rx_data : 0);
	LP("irq2rx_n", d->irq2rx_n);
	LP("irq2rx_ns", d->irq2rx_n ? d->irq2rx_ns / d->irq2rx_n : 0);
	for (i = 0; i < 3; i++) {
		snprintf(k, sizeof(k), "%s_st%s_n", p, from[i]);
		ukresult_put(k, d->stall_n[i]);
		snprintf(k, sizeof(k), "%s_st%s_us", p, from[i]);
		ukresult_put(k, d->stall_ns[i] / 1000);
	}
#undef LP
}
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */
#define BUSY_THREADS 16
static const struct uk_thread *busy_th[BUSY_THREADS];
static __nsec busy_prev[BUSY_THREADS], busy_maxd[BUSY_THREADS];
static const char *busy_maxname[BUSY_THREADS];
static int busy_n, busy_maxn, busy_max_s = -1;
static __nsec busy_t0, busy_max, busy_maxwin;

static void busy_sample(int s)
{
	struct uk_sched *sc = uk_sched_current();
	const struct uk_thread *idle = uk_sched_idle_thread(sc, 0);
	const struct uk_thread *th[BUSY_THREADS], *t;
	__nsec now = ukplat_monotonic_clock(), d[BUSY_THREADS], cur[BUSY_THREADS], idle_d = 0;
	int n = 0, i, j;

	uk_sched_foreach_thread(sc, t) {
		if (n == BUSY_THREADS)
			break;
		th[n] = t;
		cur[n] = t->exec_time;
		d[n] = cur[n];
		for (j = 0; j < busy_n; j++)
			if (busy_th[j] == t) {
				d[n] = cur[n] - busy_prev[j];
				break;
			}
		if (t == idle)
			idle_d = d[n];
		n++;
	}
#if CONFIG_APPRPINET_RP1GEM_LAT
	{
		struct rp1gem_lat l, d;

		rp1gem_lat_get(&l);
		lat_diff(&d, &l, &lat_prev);
		lat_prev = l;
		if (busy_t0 && s > 0 && now - busy_t0 > idle_d && now - busy_t0 - idle_d > busy_max)
			lat_d8 = d;
		if (s > 0 && d.rx_data >= 3000 && d.rx_data <= 15000 && d.rx_data > lat_d1.rx_data)
			lat_d1 = d;
	}
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */
	if (busy_t0 && s > 0 && now - busy_t0 > idle_d && now - busy_t0 - idle_d > busy_max) {
		busy_max = now - busy_t0 - idle_d;
		busy_maxwin = now - busy_t0;
		busy_max_s = s;
		busy_maxn = n;
		for (i = 0; i < n; i++) {
			busy_maxd[i] = d[i];
			busy_maxname[i] = th[i]->name;
		}
	}
	for (i = 0; i < n; i++) {
		busy_th[i] = th[i];
		busy_prev[i] = cur[i];
	}
	busy_n = n;
	busy_t0 = now;
}

static void busy_put(void)
{
	char k[24];
	int i;

	ukresult_put("busy_max_s", busy_max_s);
	ukresult_put("busy_max_win_us", busy_maxwin / 1000);
	ukresult_put("busy_max_us", busy_max / 1000);
	for (i = 0; i < busy_maxn; i++) {
		snprintf(k, sizeof(k), "th%d_%s", i, busy_maxname[i] ? busy_maxname[i] : "-");
		ukresult_put(k, busy_maxd[i] / 1000);
	}
#if CONFIG_APPRPINET_RP1GEM_LAT
	lat_put("c8", &lat_d8);
	lat_put("c1", &lat_d1);
#endif /* CONFIG_APPRPINET_RP1GEM_LAT */
}
#endif /* CONFIG_APPRPIMEMCACHED_BUSY */

/* Leave in RAM how far it got (there is no UART, so this is for diagnosis when it stalls). 1 = platform init stage,
 * 2 = late init stage (creates the runner thread), 3 = just before calling main (memcached), 4 or more = seconds the runner
 * has run + 4. Overwritten by the final result (below)
 */
void rpimemcached_mark(unsigned long stage)
{
#if CONFIG_APPRPINET_RESULT
	ukresult_begin();
	ukresult_put("memcached_stage", stage);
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
		rpimemcached_mark(4 + s);
#if CONFIG_APPRPIMEMCACHED_BUSY
		busy_sample(s);
#endif /* CONFIG_APPRPIMEMCACHED_BUSY */
#if CONFIG_APPRPIMEMCACHED_MEMSTATS
		if (s % 10 == 0)
			mem_print(s);
#endif /* CONFIG_APPRPIMEMCACHED_MEMSTATS */
#if CONFIG_APPRPIMEMCACHED_TLSFSTATS
		if (s % 10 == 0)
			tlsf_print(s);
#endif /* CONFIG_APPRPIMEMCACHED_TLSFSTATS */
		uk_sched_thread_sleep(UKARCH_NSEC_PER_SEC);
	}
	uk_pr_info("runner: %d s elapsed\n", CONFIG_APPRPINET_RUN_SECONDS);
#if CONFIG_APPRPIMEMCACHED_MEMSTATS
	mem_print(CONFIG_APPRPINET_RUN_SECONDS);
#endif /* CONFIG_APPRPIMEMCACHED_MEMSTATS */
#if CONFIG_APPRPIMEMCACHED_TLSFSTATS
	tlsf_print(CONFIG_APPRPINET_RUN_SECONDS);
#endif /* CONFIG_APPRPIMEMCACHED_TLSFSTATS */
#if CONFIG_APPRPINET_RESULT
	ukresult_begin();
	ukresult_put("memcached_stage", 4 + CONFIG_APPRPINET_RUN_SECONDS);
	ukresult_put("memcached_run_s", CONFIG_APPRPINET_RUN_SECONDS);
#if CONFIG_APPRPIMEMCACHED_MEMSTATS
	{
		struct uk_alloc_stats ms;

		uk_alloc_stats_get_global(&ms);
		ukresult_put("mem_boot_cur", mem_boot_cur);
		ukresult_put("mem_max", ms.max_mem_use);
		ukresult_put("mem_cur", ms.cur_mem_use);
		ukresult_put("mem_max_nb", ms.max_nb_allocs);
		ukresult_put("mem_allocs", ms.tot_nb_allocs);
	}
#endif /* CONFIG_APPRPIMEMCACHED_MEMSTATS */
#if CONFIG_APPRPIMEMCACHED_TLSFSTATS
	ukresult_put("tlsf_peak_since_init", get_max_size(TLSF_POOL()) - tlsf_used0);
	ukresult_put("tlsf_cur_since_init", get_used_size(TLSF_POOL()) - tlsf_used0);
#endif /* CONFIG_APPRPIMEMCACHED_TLSFSTATS */
#if CONFIG_APPRPIMEMCACHED_BUSY
	busy_put();
#endif /* CONFIG_APPRPIMEMCACHED_BUSY */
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
	rpimemcached_mark(1);
	return 0;
}

uk_plat_initcall_prio(runner_early, 0, UK_PRIO_EARLIEST);

static int runner_init(struct uk_init_ctx *ictx __unused)
{
	rpimemcached_mark(2);
#if CONFIG_APPRPIMEMCACHED_TLSFSTATS
	tlsf_used0 = (long)get_used_size(TLSF_POOL());
	tlsf_max0 = (long)get_max_size(TLSF_POOL());
#endif /* CONFIG_APPRPIMEMCACHED_TLSFSTATS */
#if CONFIG_APPRPIMEMCACHED_MEMSTATS
	{
		struct uk_alloc_stats ms;

		uk_alloc_stats_get_global(&ms);
		mem_boot_cur = ms.cur_mem_use;
	}
#endif /* CONFIG_APPRPIMEMCACHED_MEMSTATS */
	if (!uk_sched_thread_create(uk_sched_current(), runner, NULL, "runner"))
		uk_pr_err("runner: could not create the thread\n");
	return 0;
}

uk_late_initcall(runner_init, 0x0);

/* Wrap main (--wrap=main in Makefile.uk). Discard the DT bootargs (Linux cmdline.txt etc.) and start memcached with
 * the options memcached-port was run with on KVM
 */
int __real_main(int argc, char *argv[]);

int __wrap_main(int argc __unused, char *argv[] __unused)
{
	static char *args[] = { "memcached", "-p", "11211", "-U", "0", "-m", "64", "-t", "1", NULL };

	rpimemcached_mark(3);
	return __real_main(sizeof(args) / sizeof(args[0]) - 1, args);
}
