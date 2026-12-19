/* rpihello — check of minimal boot of Raspberry Pi 4/5 bare metal (P1)
 *
 * After printing the execution environment to serial, performs a 1-second timed wait 3 times. The timed wait
 * wakes from the idle thread's WFI on a timer interrupt, so if the generic timer and
 * GIC-400 interrupts do not get through, it stops here.
 */
#include <stdio.h>
#include <uk/arch/time.h>
#include <uk/plat/time.h>
#include <uk/plat/memory.h>
#if CONFIG_APPRPIHELLO_SMP
#include <uk/alloc.h>
#include <uk/lcpu.h>
#include <uk/lcpu/pm.h>
#endif /* CONFIG_APPRPIHELLO_SMP */
#if CONFIG_APPRPIHELLO_PARWORK
#include "parwork.h"
#endif /* CONFIG_APPRPIHELLO_PARWORK */
#if CONFIG_APPRPIHELLO_GAPS
#include "gaps.h"
#endif /* CONFIG_APPRPIHELLO_GAPS */
#include <uk/sched.h>
#include <uk/pm.h>
#if CONFIG_APPRPIHELLO_BENCH
#include <uk/alloc.h>
#include "bench.h"
#include "cpuhz.h"
#endif /* CONFIG_APPRPIHELLO_BENCH */
#if CONFIG_APPRPIHELLO_RESULT
#include "ukresult.h"
#endif /* CONFIG_APPRPIHELLO_RESULT */
#if CONFIG_APPRPIHELLO_RP1PROBE
void rp1probe_run(void);
#endif /* CONFIG_APPRPIHELLO_RP1PROBE */
#if CONFIG_APPRPIHELLO_SDPROBE
void sdprobe_run(void);
#endif /* CONFIG_APPRPIHELLO_SDPROBE */
#if CONFIG_APPRPIHELLO_RPISD
void rpisd_test_run(void);
#endif /* CONFIG_APPRPIHELLO_RPISD */
#if CONFIG_APPRPIHELLO_MBOXCLK
void mboxclk_run(void);
#endif /* CONFIG_APPRPIHELLO_MBOXCLK */
#if CONFIG_APPRPIHELLO_MBOX_ARMMAX
void mboxclk_arm_max(void);
extern __u32 mbox_arm_before, mbox_arm_after;
#endif /* CONFIG_APPRPIHELLO_MBOX_ARMMAX */

#define read_sysreg(r) ({					\
	unsigned long __v;					\
	__asm__ __volatile__("mrs %0, " #r : "=r" (__v));	\
	__v;							\
})

#if CONFIG_APPRPIHELLO_MEMTEST
#include <uk/alloc.h>
/* Check of RAM above 1 GiB: allocate 256 MiB chunks with uk_palloc up to the target amount, write a value
 * determined by the address to all of them and read back. Success if at least one chunk is above 4 GiB, no chunk is in 3-4 GiB
 * (the Pi 4 peripheral window), and all read-backs match
 */
#define MT_CHUNK_PAGES	(256UL * 1024 * 1024 / 4096)
#define MT_MAX_CHUNKS	64

static int memtest(void)
{
	struct uk_alloc *a = uk_alloc_get_default();
	unsigned long *chunk[MT_MAX_CHUNKS];
	unsigned long n = 0, i, j, words, bad = 0, high = 0, hole = 0;
	unsigned long target = (unsigned long)CONFIG_APPRPIHELLO_MEMTEST_MB / 256;
	__nsec t0, t1;

	t0 = ukplat_monotonic_clock();
	while (n < target && n < MT_MAX_CHUNKS) {
		chunk[n] = uk_palloc(a, MT_CHUNK_PAGES);
		if (!chunk[n])
			break;
		if ((unsigned long)chunk[n] >= 0x100000000UL)
			high++;
		if ((unsigned long)chunk[n] < 0x100000000UL &&
		    (unsigned long)chunk[n] + MT_CHUNK_PAGES * 4096 > 0xc0000000UL)
			hole++;
		n++;
	}
	words = MT_CHUNK_PAGES * 4096 / sizeof(unsigned long);
#if !CONFIG_APPRPIHELLO_MEMTEST_WRITE
	words = 0;	/* check allocation only (for diagnosis) */
#endif
	for (i = 0; i < n; i++)
		for (j = 0; j < words; j++)
			chunk[i][j] = (unsigned long)&chunk[i][j] ^ 0x5a5a5a5a5a5a5a5aUL;
	for (i = 0; i < n; i++)
		for (j = 0; j < words; j++)
			bad += chunk[i][j] != ((unsigned long)&chunk[i][j] ^
					       0x5a5a5a5a5a5a5a5aUL);
	t1 = ukplat_monotonic_clock();
	printf("  memtest   : %lu MiB in %lu chunks (%lu above 4 GiB, %lu in 3-4 GiB), %lu bad words, %lu ms\n",
	       n * 256, n, high, hole, bad,
	       (unsigned long)((t1 - t0) / 1000000));
	for (i = 0; i < n; i++)
		printf("    chunk %2lu : %012lx\n", i, (unsigned long)chunk[i]);
#if CONFIG_APPRPIHELLO_MEMTEST_REPORT_DELAY
	/* Carry the count out without UART: wait 20 s per chunk above 4 GiB before returning.
	 * Time from the reboot request to the new kernel (Pi btime) - fixed cost ≒ 20 × high.
	 * Only 2 things halt as real failures: corrupted contents, and a chunk in 3-4 GiB
	 */
	if (hole || bad)
		return -1;
	printf("  memtest   : report delay %lu s\n", high * 20);
	uk_sched_thread_sleep(high * 20 * UKARCH_NSEC_PER_SEC);
	return 0;
#else /* !CONFIG_APPRPIHELLO_MEMTEST_REPORT_DELAY */
	/* The success condition is "total at least 4 GiB, including some above 4 GiB". Exactly the target amount (default 6 GiB)
	 * is not required: binary buddy puts management data at the start of each region it is given, so
	 * on the Pi 5, where the free memory is split into 3 regions, there is one 256 MiB chunk fewer per region, and 24 chunks
	 * may not be reached (2026-10-23, it halted twice because of this)
	 */
	return (n >= 16 && high > 0 && hole == 0 && bad == 0) ? 0 : -1;
#endif /* !CONFIG_APPRPIHELLO_MEMTEST_REPORT_DELAY */
}
#endif /* CONFIG_APPRPIHELLO_MEMTEST */

static const char *mrd_type(__u16 type)
{
	switch (type) {
	case UKPLAT_MEMRT_FREE:		return "free";
	case UKPLAT_MEMRT_RESERVED:	return "reserved";
	case UKPLAT_MEMRT_KERNEL:	return "kernel";
	case UKPLAT_MEMRT_INITRD:	return "initrd";
	case UKPLAT_MEMRT_DEVICETREE:	return "dtb";
	case UKPLAT_MEMRT_STACK:	return "stack";
	case UKPLAT_MEMRT_DEVICE:	return "device";
	default:			return "?";
	}
}

#if CONFIG_KVM_DEBUG_RESET_AT
/* For diagnosing where it halts: PSCI SYSTEM_RESET at the specified stage (KVM_DEBUG_RESET_AT) */
static void debug_reset_at(int checkpoint)
{
	register unsigned long x0 __asm__("x0") = 0x84000009;

	if (checkpoint != CONFIG_KVM_DEBUG_RESET_AT)
		return;
	__asm__ __volatile__("smc #0" : "+r" (x0) : : "memory");
	for (;;)
		__asm__ __volatile__("wfe");
}
#else
#define debug_reset_at(checkpoint) do { } while (0)
#endif

#if CONFIG_APPRPIHELLO_SMP
/* SMP boot check: wake the second and subsequent cores with PSCI CPU_ON, and have each run one
 * function that writes its MPIDR. If all reply, the drop, MMU, GIC
 * IPI and per-CPU variables work on the second and subsequent cores too
 */
#define NCPU CONFIG_UKPLAT_CPU_MAXCOUNT
#define SMP_STACK_SIZE (16 * 1024)

static volatile unsigned long smp_mpidr[NCPU];
static volatile unsigned long smp_el[NCPU];
static unsigned long smp_seen;

static void smp_hello(struct uk_lcpu_regs *regs __unused, void *arg)
{
	unsigned long i = (unsigned long)arg;

	smp_mpidr[i] = read_sysreg(mpidr_el1);
	smp_el[i] = (read_sysreg(CurrentEL) >> 2) & 3;
	__atomic_fetch_add(&smp_seen, 1, __ATOMIC_SEQ_CST);
}

static int smp_test(void)
{
	__u64 idx[NCPU - 1];
	__uptr sp[NCPU - 1];
	unsigned int n, m, i;
	struct uk_lcpu_func fn[NCPU - 1];
	__nsec t0;
	void *stack;
	int rc;

	for (i = 0; i < NCPU - 1; i++) {
		idx[i] = i + 1;
		stack = uk_malloc(uk_alloc_get_default(), SMP_STACK_SIZE);
		if (!stack)
			return -1;
		sp[i] = (__uptr)stack + SMP_STACK_SIZE;
	}

	n = NCPU - 1;
	rc = uk_lcpu_start(idx, &n, sp, NULL, 0);
	printf("  smp start : rc=%d, %u of %d started\n", rc, n, NCPU - 1);

	n = NCPU - 1;
	rc = uk_lcpu_wait(idx, &n, 2 * UKARCH_NSEC_PER_SEC);
	printf("  smp online: rc=%d, %u of %d idle\n", rc, n, NCPU - 1);

	for (i = 0; i < n; i++) {
		fn[i].fn = smp_hello;
		fn[i].user = (void *)(unsigned long)(i + 1);
		m = 1;
		uk_lcpu_run(&idx[i], &m, &fn[i], 0);
	}
	t0 = ukplat_monotonic_clock();
	while (__atomic_load_n(&smp_seen, __ATOMIC_SEQ_CST) < n &&
	       ukplat_monotonic_clock() - t0 < 2 * UKARCH_NSEC_PER_SEC)
		;
	for (i = 1; i <= n; i++)
		printf("  cpu %u     : MPIDR=0x%08lx EL%lu\n", i, smp_mpidr[i],
		       smp_el[i]);
	printf("  smp reply : %lu of %u\n", smp_seen, n);
	return (smp_seen == NCPU - 1) ? 0 : -1;
}

#if CONFIG_APPRPIHELLO_PARWORK
/* Check of splitting work with SMP: perform a fixed amount of work, 4 units (parwork.h), on 1 core
 * sequentially, or on 4 cores with 1 unit each concurrently. The 0.21 scheduler does not support
 * multiple cores, so work is passed directly to each core with uk_lcpu_run() (runs in interrupt context).
 * Success only if all results match the expected values.
 */
#define PW_UNITS	4
#define PW_ITERS	((unsigned long)CONFIG_APPRPIHELLO_PARWORK_MITERS * 1000000UL)

static volatile unsigned long pw_result[PW_UNITS];
static volatile unsigned long pw_unit_ns[PW_UNITS];	/* time of each unit, on the core that ran it */
static unsigned long pw_done;

#if CONFIG_APPRPIHELLO_PARWORK_SLICES
/* Where does a unit get longer (§1.3, ARM_NATIVE_BENCHMARK §4.4)? The same computation as
 * parwork_unit(1, PW_ITERS), timed in PW_SLICES slices with the counter, and with this core's PMU
 * cycle counter over the whole unit. A slice more than 0.5% longer than the shortest one of the unit
 * is recorded (up to PW_SLOW_MAX per unit): index and length in counter ticks
 */
#define PW_SLICES	1000
#define PW_SLOW_MAX	8
static unsigned int pw_slice_t[PW_UNITS][PW_SLICES];
static volatile unsigned long pw_cycles[PW_UNITS];

static unsigned long pw_sliced(unsigned long u)
{
	const unsigned long per = PW_ITERS / PW_SLICES;
	unsigned long x = 1, i, k, c0, c1, t, t0;

	__asm__ __volatile__("msr pmccfiltr_el0, xzr; msr pmcr_el0, %0; msr pmcntenset_el0, %1; isb"
			     :: "r" ((1UL << 0) | (1UL << 6)), "r" (1UL << 31));
	__asm__ __volatile__("isb; mrs %0, pmccntr_el0" : "=r" (c0));
	__asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r" (t0));
	for (k = 0; k < PW_SLICES; k++) {
		for (i = 0; i < per; i++) {
			x ^= x >> 12;
			x ^= x << 25;
			x ^= x >> 27;
			x *= 0x2545F4914F6CDD1DUL;
			__asm__ __volatile__("" : "+r" (x));
		}
		__asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r" (t));
		pw_slice_t[u][k] = t - t0;
		t0 = t;
	}
	__asm__ __volatile__("isb; mrs %0, pmccntr_el0" : "=r" (c1));
	pw_cycles[u] = c1 - c0;
	return x;
}
#endif /* CONFIG_APPRPIHELLO_PARWORK_SLICES */

static void pw_run_unit(unsigned long u)
{
	__nsec t0 = ukplat_monotonic_clock();

#if CONFIG_APPRPIHELLO_PARWORK_SLICES
	pw_result[u] = pw_sliced(u);
#else /* !CONFIG_APPRPIHELLO_PARWORK_SLICES */
	pw_result[u] = parwork_unit(1, PW_ITERS);
#endif /* !CONFIG_APPRPIHELLO_PARWORK_SLICES */
	pw_unit_ns[u] = ukplat_monotonic_clock() - t0;
}

static void pw_remote(struct uk_lcpu_regs *regs __unused, void *arg)
{
	pw_run_unit((unsigned long)arg);
	__atomic_fetch_add(&pw_done, 1, __ATOMIC_SEQ_CST);
}

static int parwork_test(void)
{
	const unsigned long expect = CONFIG_APPRPIHELLO_PARWORK_EXPECT;
	struct uk_lcpu_func fn[PW_UNITS];
	__u64 idx;
	unsigned int m;
	unsigned long u, ok = 0;
	__nsec t0, t1;

	t0 = ukplat_monotonic_clock();
#if CONFIG_APPRPIHELLO_PARWORK_CORES == 4
	/* Units 1-3 to cores 2-4, unit 0 on the boot core */
	for (u = 1; u < PW_UNITS; u++) {
		idx = u;
		fn[u].fn = pw_remote;
		fn[u].user = (void *)u;
		m = 1;
		uk_lcpu_run(&idx, &m, &fn[u], 0);
	}
	pw_run_unit(0);
	while (__atomic_load_n(&pw_done, __ATOMIC_SEQ_CST) < PW_UNITS - 1)
		;
#else /* 1 core: 4 units sequentially */
	for (u = 0; u < PW_UNITS; u++)
		pw_run_unit(u);
#endif
	t1 = ukplat_monotonic_clock();

	for (u = 0; u < PW_UNITS; u++)
		ok += (pw_result[u] == expect);
	printf("  parwork   : %d core(s), %d units x %lu Miters, %lu ms, %lu of %d correct\n",
	       CONFIG_APPRPIHELLO_PARWORK_CORES, PW_UNITS,
	       (unsigned long)CONFIG_APPRPIHELLO_PARWORK_MITERS,
	       (unsigned long)((t1 - t0) / 1000000), ok, PW_UNITS);
	printf("  units (ms): %lu %lu %lu %lu\n", pw_unit_ns[0] / 1000000,
	       pw_unit_ns[1] / 1000000, pw_unit_ns[2] / 1000000,
	       pw_unit_ns[3] / 1000000);
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_begin();
	ukresult_put("pw_cores", CONFIG_APPRPIHELLO_PARWORK_CORES);
	ukresult_put("pw_miters", CONFIG_APPRPIHELLO_PARWORK_MITERS);
	ukresult_put("pw_ok", ok);
	ukresult_put("pw_total_ns", t1 - t0);
	ukresult_put("pw_unit0_ns", pw_unit_ns[0]);
	ukresult_put("pw_unit1_ns", pw_unit_ns[1]);
	ukresult_put("pw_unit2_ns", pw_unit_ns[2]);
	ukresult_put("pw_unit3_ns", pw_unit_ns[3]);
#if CONFIG_APPRPIHELLO_PARWORK_SLICES
	for (u = 0; u < PW_UNITS; u++) {
		unsigned long k, mn = ~0UL, n = 0;
		char key[32];

		for (k = 0; k < PW_SLICES; k++)
			mn = pw_slice_t[u][k] < mn ? pw_slice_t[u][k] : mn;
		snprintf(key, sizeof(key), "pw%lu_cycles", u);
		ukresult_put(key, pw_cycles[u]);
		snprintf(key, sizeof(key), "pw%lu_slice_min", u);
		ukresult_put(key, mn);
		for (k = 0; k < PW_SLICES; k++) {
			if (pw_slice_t[u][k] * 1000UL <= mn * 1005UL)
				continue;
			if (n < PW_SLOW_MAX) {
				snprintf(key, sizeof(key), "pw%lu_slow%lu", u, n);
				ukresult_put(key, k << 32 | pw_slice_t[u][k]);
			}
			n++;
		}
		snprintf(key, sizeof(key), "pw%lu_slow_n", u);
		ukresult_put(key, n);
	}
#endif /* CONFIG_APPRPIHELLO_PARWORK_SLICES */
	ukresult_commit();
#endif /* CONFIG_APPRPIHELLO_RESULT */
	return ok == PW_UNITS ? 0 : -1;
}
#endif /* CONFIG_APPRPIHELLO_PARWORK */

#if CONFIG_APPRPIHELLO_GAPS
/* Find the moments when a core stops running our code (gaps.h): all 4 cores spin on the counter at
 * the same time for CONFIG_APPRPIHELLO_GAPS_SECONDS, recording jumps over CONFIG_APPRPIHELLO_GAPS_US.
 * Starts of the gaps are relative to a common t0, so simultaneous gaps on several cores line up.
 */
static struct gaps_res gp_res[NCPU];
static unsigned long gp_t0, gp_span, gp_thr;
static unsigned long gp_done;

static void gp_remote(struct uk_lcpu_regs *regs __unused, void *arg)
{
	gaps_spin(gp_t0, gp_span, gp_thr, &gp_res[(unsigned long)arg]);
	__atomic_fetch_add(&gp_done, 1, __ATOMIC_SEQ_CST);
}

static void gaps_test(void)
{
	unsigned long freq = read_sysreg(cntfrq_el0);
	struct uk_lcpu_func fn[NCPU];
	unsigned long c, i;
	unsigned int m;
	__u64 idx;
#if CONFIG_APPRPIHELLO_RESULT
	char key[24];
#endif /* CONFIG_APPRPIHELLO_RESULT */

	gp_span = (unsigned long)CONFIG_APPRPIHELLO_GAPS_SECONDS * freq;
	gp_thr = (unsigned long)CONFIG_APPRPIHELLO_GAPS_US * freq / 1000000;
	gp_t0 = gaps_cntvct() + freq / 10;
	for (c = 1; c < NCPU; c++) {
		idx = c;
		fn[c].fn = gp_remote;
		fn[c].user = (void *)c;
		m = 1;
		uk_lcpu_run(&idx, &m, &fn[c], 0);
	}
	gaps_spin(gp_t0, gp_span, gp_thr, &gp_res[0]);
	while (__atomic_load_n(&gp_done, __ATOMIC_SEQ_CST) < NCPU - 1)
		;
	for (c = 0; c < NCPU; c++) {
		printf("  gaps cpu%lu: count=%lu sum_us=%lu max_us=%lu (ms:us)", c,
		       gp_res[c].count, gp_res[c].sum_ticks * 1000000 / freq,
		       gp_res[c].max_ticks * 1000000 / freq);
		for (i = 0; i < gp_res[c].count && i < GAPS_MAX; i++)
			printf(" %lu:%lu", gp_res[c].start[i] * 1000 / freq,
			       gp_res[c].len[i] * 1000000 / freq);
		printf("\n");
	}
#if CONFIG_APPRPIHELLO_RESULT
	/* Each gap is one value: start in us << 32 | length in us */
	ukresult_begin();
	ukresult_put("gaps_seconds", CONFIG_APPRPIHELLO_GAPS_SECONDS);
	ukresult_put("gaps_thr_us", CONFIG_APPRPIHELLO_GAPS_US);
	for (c = 0; c < NCPU; c++) {
		snprintf(key, sizeof(key), "cpu%lu_count", c);
		ukresult_put(key, gp_res[c].count);
		snprintf(key, sizeof(key), "cpu%lu_sum_us", c);
		ukresult_put(key, gp_res[c].sum_ticks * 1000000 / freq);
		for (i = 0; i < gp_res[c].count && i < GAPS_MAX; i++) {
			snprintf(key, sizeof(key), "cpu%lu_gap%lu", c, i);
			ukresult_put(key, (gp_res[c].start[i] * 1000000 / freq) << 32
				     | (gp_res[c].len[i] * 1000000 / freq));
		}
	}
	ukresult_commit();
#endif /* CONFIG_APPRPIHELLO_RESULT */
}
#endif /* CONFIG_APPRPIHELLO_GAPS */
#endif /* CONFIG_APPRPIHELLO_SMP */

#if CONFIG_APPRPIHELLO_BENCH
/* Measurements for the 3-way comparison (bench.h). Print the results, and for real hardware leave them in ukresult */
static unsigned long bench_now_ns(void)
{
	return (unsigned long)ukplat_monotonic_clock();
}

#define BENCH_PAGES(mb)	((unsigned long)(mb) * 1024 * 1024 / 4096)

#if CONFIG_APPRPIHELLO_BENCH_SWEEP
/* Latency and bandwidth by working-set size (bench_sweep) instead of the usual measurements */
static int bench_sweep_run(void)
{
	struct bench_sweep_res res[BENCH_SWEEP_N];
	unsigned long hz, k, *a;

	hz = cpuhz_measure(200);
	printf("  cpu_hz    : %lu\n", hz);
	a = uk_palloc(uk_alloc_get_default(), BENCH_PAGES(BENCH_SWEEP_MAX_KB / 1024));
	if (!a) {
		printf("BENCH: out of memory\n");
		return -1;
	}
	bench_sweep(a, bench_now_ns, res);
	for (k = 0; k < BENCH_SWEEP_N; k++)
		printf("  sweep %5lu KiB: lat %lu ps, read %lu, write %lu, copy %lu MB/s\n",
		       res[k].kb, res[k].lat_ps, res[k].rd_mbs, res[k].wr_mbs, res[k].cp_mbs);
#if CONFIG_APPRPIHELLO_RESULT
	{
		char key[32];

		ukresult_begin();
		ukresult_put("cpu_hz", hz);
		for (k = 0; k < BENCH_SWEEP_N; k++) {
			snprintf(key, sizeof(key), "sw%lu_lat_ps", res[k].kb);
			ukresult_put(key, res[k].lat_ps);
			snprintf(key, sizeof(key), "sw%lu_rd", res[k].kb);
			ukresult_put(key, res[k].rd_mbs);
			snprintf(key, sizeof(key), "sw%lu_wr", res[k].kb);
			ukresult_put(key, res[k].wr_mbs);
			snprintf(key, sizeof(key), "sw%lu_cp", res[k].kb);
			ukresult_put(key, res[k].cp_mbs);
		}
#if CONFIG_APPRPIHELLO_MBOX_ARMMAX
		ukresult_put("arm_set_before", mbox_arm_before);
		ukresult_put("arm_set_after", mbox_arm_after);
#endif /* CONFIG_APPRPIHELLO_MBOX_ARMMAX */
		ukresult_put("cpu_hz_end", cpuhz_measure(200));
		ukresult_commit();
	}
#endif /* CONFIG_APPRPIHELLO_RESULT */
	return 0;
}
#endif /* CONFIG_APPRPIHELLO_BENCH_SWEEP */

#if CONFIG_APPRPIHELLO_BENCH_WRPMU
#include "pmucount.h"
/* Count cache and bus events during the write kernel of bench_sweep() alone, for working sets in L2,
 * in L3 and in DRAM, to see where writes are held up (ARM_NATIVE_BENCHMARK §4.4). Values per 1000
 * cache lines written (64 bytes each); 256 MiB are written per measurement, so the 32-bit counters
 * of the KVM virtual PMU do not overflow
 */
#define WRPMU_BYTES	(256UL << 20)
#define WRPMU_SETS	4
static const unsigned int wrpmu_events[WRPMU_SETS][PMUCOUNT_N] = {
	{0x43, 0x53, 0x56},	/* L1D_CACHE_REFILL_WR, L2D_CACHE_REFILL_WR, L2D_CACHE_WB_VICTIM */
	{0x2b, 0x2a, 0x29},	/* L3D_CACHE, L3D_CACHE_REFILL, L3D_CACHE_ALLOCATE */
	{0x60, 0x61, 0x24},	/* BUS_ACCESS_RD, BUS_ACCESS_WR, STALL_BACKEND */
	{0x51, 0x52, 0x18},	/* L2D_CACHE_WR, L2D_CACHE_REFILL_RD, L2D_CACHE_WB */
};
static const char *const wrpmu_names[WRPMU_SETS][PMUCOUNT_N] = {
	{"l1d_refill_wr", "l2d_refill_wr", "l2d_wb_victim"},
	{"l3d", "l3d_refill", "l3d_alloc"},
	{"bus_rd", "bus_wr", "stall_back"},
	{"l2d_wr", "l2d_refill_rd", "l2d_wb"},
};
static const unsigned long wrpmu_kb[] = {384, 1024, 65536};

static int bench_wrpmu_run(void)
{
	const unsigned long lines = WRPMU_BYTES / 64;
	unsigned long hz, k, set, i, cnt[PMUCOUNT_N], cyc, ovf, t0, ns, *a;
	char key[40];

	hz = cpuhz_measure(200);
	printf("  cpu_hz    : %lu\n", hz);
	a = uk_palloc(uk_alloc_get_default(), BENCH_PAGES(BENCH_SWEEP_MAX_KB / 1024));
	if (!a) {
		printf("BENCH: out of memory\n");
		return -1;
	}
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_begin();
	ukresult_put("cpu_hz", hz);
#endif /* CONFIG_APPRPIHELLO_RESULT */
	for (k = 0; k < sizeof(wrpmu_kb) / sizeof(wrpmu_kb[0]); k++) {
		bench_write_n(a, wrpmu_kb[k], wrpmu_kb[k] * 1024);	/* touch once */
		for (set = 0; set < WRPMU_SETS; set++) {
			t0 = bench_now_ns();
			pmucount_start_events(wrpmu_events[set]);
			bench_write_n(a, wrpmu_kb[k], WRPMU_BYTES);
			pmucount_stop(cnt, &cyc, &ovf);
			ns = bench_now_ns() - t0;
			printf("  wrpmu %5lu KiB: %lu MB/s, cycles/kline %lu", wrpmu_kb[k],
			       WRPMU_BYTES * 1000 / ns, cyc * 1000 / lines);
			for (i = 0; i < PMUCOUNT_N; i++)
				printf(", %s %lu", wrpmu_names[set][i], cnt[i] * 1000 / lines);
			printf("\n");
#if CONFIG_APPRPIHELLO_RESULT
			if (set == 0) {
				snprintf(key, sizeof(key), "wp%lu_mbs", wrpmu_kb[k]);
				ukresult_put(key, WRPMU_BYTES * 1000 / ns);
				snprintf(key, sizeof(key), "wp%lu_cyc", wrpmu_kb[k]);
				ukresult_put(key, cyc * 1000 / lines);
			}
			for (i = 0; i < PMUCOUNT_N; i++) {
				snprintf(key, sizeof(key), "wp%lu_%s", wrpmu_kb[k], wrpmu_names[set][i]);
				ukresult_put(key, cnt[i] * 1000 / lines);
			}
#endif /* CONFIG_APPRPIHELLO_RESULT */
		}
	}
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_commit();
#endif /* CONFIG_APPRPIHELLO_RESULT */
	return 0;
}
#endif /* CONFIG_APPRPIHELLO_BENCH_WRPMU */

#if CONFIG_APPRPIHELLO_BENCH_WRPLACE
#if CONFIG_APPRPIHELLO_TICK_HZ
#include "tick.h"
#endif /* CONFIG_APPRPIHELLO_TICK_HZ */
/* Write bandwidth by physical placement (bench_write_chunks): the same kernel writes 16 KiB chunks
 * contiguously, in shuffled order within the same region, and scattered over a 1 GiB span, the way
 * Linux and KVM place their 16 KiB pages. Compared with bench-native wrplace (heap pages and a
 * contiguous CMA buffer). ARM_NATIVE_BENCHMARK §4.4
 */
#define WRPLACE_SPAN	(1UL << 30)
#define WRPLACE_BYTES	(1UL << 30)

static unsigned int wrplace_order[WRPLACE_SPAN / (16 * 1024)];

#if CONFIG_APPRPIHELLO_REMAP
#include "remap.h"
static void *remap_alloc(unsigned long bytes)
{
	return uk_palloc(uk_alloc_get_default(), (bytes + 4095) / 4096);
}
#endif /* CONFIG_APPRPIHELLO_REMAP */

static int bench_wrplace_run(void)
{
	static const unsigned long kbs[] = {32, 384, 32768};
	unsigned long hz, k, n, v, *a;
	char key[40];

	hz = cpuhz_measure(200);
	printf("  cpu_hz    : %lu\n", hz);
#if CONFIG_APPRPIHELLO_TICK_HZ
	if (tick_start(CONFIG_APPRPIHELLO_TICK_HZ))
		printf("  tick      : could not arm\n");
#endif /* CONFIG_APPRPIHELLO_TICK_HZ */
	a = uk_palloc(uk_alloc_get_default(), WRPLACE_SPAN / 4096);
	if (!a) {
		printf("BENCH: out of memory\n");
		return -1;
	}
	printf("  span      : 0x%lx, %lu MiB\n", (unsigned long)a, WRPLACE_SPAN >> 20);
#if CONFIG_APPRPIHELLO_REMAP
	/* Map the GiBs of the span again with smaller units (include/remap.h) */
	for (k = (unsigned long)a >> 30; k <= ((unsigned long)a + WRPLACE_SPAN - 1) >> 30; k++)
		if (remap_gib(k, CONFIG_APPRPIHELLO_REMAP, remap_alloc))
			printf("  remap     : GiB %lu failed\n", k);
#endif /* CONFIG_APPRPIHELLO_REMAP */
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_begin();
	ukresult_put("cpu_hz", hz);
	ukresult_put("span_addr", (unsigned long)a);
#endif /* CONFIG_APPRPIHELLO_RESULT */
	for (k = 0; k < sizeof(kbs) / sizeof(kbs[0]); k++) {
		n = kbs[k] / 16;
		/* contiguous: the first kbs[k] KiB of the span */
		bench_order(wrplace_order, n, 0);
		bench_write_chunks(a, wrplace_order, n, 16, 1, bench_now_ns);
		v = bench_write_chunks(a, wrplace_order, n, 16, WRPLACE_BYTES / (kbs[k] * 1024), bench_now_ns);
		printf("  wrplace %5lu KiB: contiguous %lu", kbs[k], v);
#if CONFIG_APPRPIHELLO_RESULT
		snprintf(key, sizeof(key), "wl%lu_contig", kbs[k]);
		ukresult_put(key, v);
#endif /* CONFIG_APPRPIHELLO_RESULT */
		/* the same chunks in shuffled order */
		bench_order(wrplace_order, n, 1);
		v = bench_write_chunks(a, wrplace_order, n, 16, WRPLACE_BYTES / (kbs[k] * 1024), bench_now_ns);
		printf(", shuffled %lu", v);
#if CONFIG_APPRPIHELLO_RESULT
		snprintf(key, sizeof(key), "wl%lu_shuf", kbs[k]);
		ukresult_put(key, v);
#endif /* CONFIG_APPRPIHELLO_RESULT */
		/* n random chunks of the whole 1 GiB span */
		bench_order(wrplace_order, WRPLACE_SPAN / (16 * 1024), 1);
		bench_write_chunks(a, wrplace_order, n, 16, 1, bench_now_ns);
		v = bench_write_chunks(a, wrplace_order, n, 16, WRPLACE_BYTES / (kbs[k] * 1024), bench_now_ns);
		printf(", spread over 1 GiB %lu MB/s\n", v);
#if CONFIG_APPRPIHELLO_RESULT
		snprintf(key, sizeof(key), "wl%lu_spread", kbs[k]);
		ukresult_put(key, v);
#endif /* CONFIG_APPRPIHELLO_RESULT */
	}
#if CONFIG_APPRPIHELLO_TICK_HZ
	tick_stop();
	printf("  tick      : %lu interrupts\n", tick_count);
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_put("tick_count", tick_count);
#endif /* CONFIG_APPRPIHELLO_RESULT */
#endif /* CONFIG_APPRPIHELLO_TICK_HZ */
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_commit();
#endif /* CONFIG_APPRPIHELLO_RESULT */
	return 0;
}
#endif /* CONFIG_APPRPIHELLO_BENCH_WRPLACE */

#if CONFIG_APPRPIHELLO_BENCH_DRAMBIT
/* Which physical address bits make writes and reads to DRAM faster (ARM_NATIVE_BENCHMARK §4.10)? The same
 * 32 MiB of virtual memory, written and read in order, is mapped with 4 KiB pages at a new address for
 * each set, so TLB misses are the same; only the physical address of each 16 KiB chunk changes:
 *   seq      physically contiguous
 *   bitB     contiguous, but with address bit B alternating from chunk to chunk
 *   wK       chunks in turn from K blocks in different 1 GiB regions
 *   uU       the same over all regions, moving to the next region every U KiB
 * Best of 5 passes of 1 GiB
 */
#include "remap.h"
#define DB_BLOCK	(64UL << 20)
#define DB_MAXBLOCKS	160
#define DB_CHUNK	(16UL << 10)
#define DB_N		((32UL << 20) / DB_CHUNK)
#define DB_VA		(1UL << 40)
#define DB_MAXSETS	48

static unsigned long db_pa[DB_N];
static unsigned long db_map[(16UL << 30) / DB_BLOCK];	/* block number -> address, or 0 */
static unsigned long db_sets;
static struct { char name[16]; unsigned long wr, rd; } db_res[DB_MAXSETS];

static void *db_alloc(unsigned long bytes)
{
	return uk_palloc(uk_alloc_get_default(), (bytes + 4095) / 4096);
}

static void db_measure(const char *name)
{
	volatile unsigned long *p = (volatile unsigned long *)(DB_VA + db_sets * (1UL << 30));
	const unsigned long words = DB_N * DB_CHUNK / 8, reps = (1UL << 30) / (DB_N * DB_CHUNK);
	unsigned long k, r, i, t, v, s = 0, wr = 0, rd = 0;

	if (db_sets == DB_MAXSETS)
		return;
	if (remap_alias((unsigned long)p, DB_N * DB_CHUNK, DB_CHUNK, db_pa, db_pa[0], db_alloc)) {
		printf("  %-8s: could not map\n", name);
		return;
	}
	for (k = 0; k < 5; k++) {
		t = bench_now_ns();
		for (r = 0; r < reps; r++)
			for (i = 0; i < words; i += 8) {
				p[i] = r; p[i + 1] = r; p[i + 2] = r; p[i + 3] = r;
				p[i + 4] = r; p[i + 5] = r; p[i + 6] = r; p[i + 7] = r;
			}
		v = reps * words * 8 * 1000 / (bench_now_ns() - t);
		wr = v > wr ? v : wr;
		t = bench_now_ns();
		for (r = 0; r < reps; r++)
			for (i = 0; i < words; i += 8)
				s += p[i] + p[i + 1] + p[i + 2] + p[i + 3] +
				     p[i + 4] + p[i + 5] + p[i + 6] + p[i + 7];
		v = reps * words * 8 * 1000 / (bench_now_ns() - t);
		rd = v > rd ? v : rd;
	}
	*(volatile unsigned long *)p = s;
	snprintf(db_res[db_sets].name, sizeof(db_res[0].name), "%s", name);
	db_res[db_sets].wr = wr;
	db_res[db_sets].rd = rd;
	db_sets++;
	printf("  %-8s: write %lu, read %lu MB/s\n", name, wr, rd);
}

static int bench_drambit_run(void)
{
	static void *got[DB_MAXBLOCKS];
	static const unsigned long ways[] = {2, 4, 6, 7, 8};
	static const unsigned long units_kb[] = {16, 64, 256, 1024, 2048, 8192};
	unsigned long region[16], used = 0, nreg = 0, ngot, i, b, k, base, q, off;
	char name[16];

	for (ngot = 0; ngot < DB_MAXBLOCKS; ngot++)
		if (!(got[ngot] = uk_palloc(uk_alloc_get_default(), DB_BLOCK / 4096)))
			break;
	if (ngot < 2) {
		printf("BENCH: out of memory\n");
		return -1;
	}
	uk_pfree(uk_alloc_get_default(), got[--ngot], DB_BLOCK / 4096);	/* for the page tables */
	for (i = 0; i < ngot; i++) {
		b = (unsigned long)got[i];
		if (b / DB_BLOCK < sizeof(db_map) / sizeof(db_map[0]))
			db_map[b / DB_BLOCK] = b;
		if (!(used & (1UL << (b >> 30))) && nreg < 16) {
			used |= 1UL << (b >> 30);
			region[nreg++] = b;
		}
	}
	/* lowest regions first, as the blocks may come in any order */
	for (i = 1; i < nreg; i++)
		for (k = i; k > 0 && region[k] < region[k - 1]; k--) {
			b = region[k]; region[k] = region[k - 1]; region[k - 1] = b;
		}
	printf("  blocks    : %lu of 64 MiB, regions (GiB) mask 0x%lx\n", ngot, used);

	base = region[nreg > 1 ? 1 : 0];
	for (i = 0; i < DB_N; i++)
		db_pa[i] = base + i * DB_CHUNK;
	db_measure("seq");
	for (b = 14; b <= 32; b++) {
		unsigned long b0 = 0;

		/* a base whose partner with bit b set is ours too */
		if (b < 26) {
			b0 = base;
		} else {
			for (i = 0; i < sizeof(db_map) / sizeof(db_map[0]) && !b0; i++)
				if (db_map[i] && !(db_map[i] & (1UL << b)) &&
				    db_map[i] + (1UL << b) < sizeof(db_map) / sizeof(db_map[0]) * DB_BLOCK &&
				    db_map[(db_map[i] + (1UL << b)) / DB_BLOCK])
					b0 = db_map[i];
			if (!b0) {
				printf("  bit%lu: no pair of blocks\n", b);
				continue;
			}
		}
		for (i = 0; i < DB_N; i++) {
			q = i / 2;
			off = q * DB_CHUNK;
			db_pa[i] = b0 + (off & ((1UL << b) - 1)) + ((off >> b) << (b + 1)) + ((i & 1) << b);
		}
		snprintf(name, sizeof(name), "bit%lu", b);
		db_measure(name);
	}
	for (k = 0; k < sizeof(ways) / sizeof(ways[0]); k++) {
		if (ways[k] > nreg)
			continue;
		for (i = 0; i < DB_N; i++)
			db_pa[i] = region[i % ways[k]] + (i / ways[k]) * DB_CHUNK;
		snprintf(name, sizeof(name), "w%lu", ways[k]);
		db_measure(name);
	}
	for (k = 0; k < sizeof(units_kb) / sizeof(units_kb[0]); k++) {
		const unsigned long per = (units_kb[k] << 10) / DB_CHUNK;

		for (i = 0; i < DB_N; i++)
			db_pa[i] = region[(i / per) % nreg] + ((i / per) / nreg * per + i % per) * DB_CHUNK;
		snprintf(name, sizeof(name), "u%lu", units_kb[k]);
		db_measure(name);
	}
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_begin();
	ukresult_put("regions", used);
	for (i = 0; i < db_sets; i++) {
		char key[24];

		snprintf(key, sizeof(key), "%s_wr", db_res[i].name);
		ukresult_put(key, db_res[i].wr);
		snprintf(key, sizeof(key), "%s_rd", db_res[i].name);
		ukresult_put(key, db_res[i].rd);
	}
	ukresult_commit();
#endif /* CONFIG_APPRPIHELLO_RESULT */
	return 0;
}
#endif /* CONFIG_APPRPIHELLO_BENCH_DRAMBIT */

#if CONFIG_APPRPIHELLO_BENCH_DRAMPAT
/* What in the physical placement makes DRAM writes faster (ARM_NATIVE_BENCHMARK §4.10)? Two measurements:
 * - address pairs as in tools/dramwr/drambank.c, at physical addresses of the identity map: 16 lines per mask,
 *   median of 9 runs of 4000 iterations, each accessing both lines and evicting them with dc civac
 * - the same 32 MiB of virtual memory mapped with 4 KiB pages at placements given by dp_place(), written and read
 *   in order, best of 5 passes of 1 GiB. Writes are plain stores, or with dc cvac per line, or dc zva, or
 *   plain stores with the last dp_clean bytes cleaned each time that many are written: in address order then
 *   dsb, or without the dsb (dp_nodsb), or in reverse order (dp_rev)
 * Each result is one key: (write << 32) | read, in 1/100 ns per iteration or in MB/s
 */
#include "remap.h"
#define DP_BLOCK	(64UL << 20)
#define DP_MAXBLOCKS	160
#define DP_PAGE		4096UL
#define DP_N		((32UL << 20) / DP_PAGE)
#define DP_VA		(1UL << 40)
#define DP_NBASE	16
#define DP_NREP		9
#define DP_NITER	4000
#define DP_MAXRES	90
#define B(n)		(1UL << (n))

enum { DP_PLAIN, DP_CVAC, DP_ZVA };

static unsigned long dp_pa[DP_N];
static unsigned long dp_map[(16UL << 30) / DP_BLOCK];	/* block number -> address, or 0 */
static void *dp_got[DP_MAXBLOCKS];
static unsigned long dp_ngot, dp_sets, dp_nres, dp_rnd = 1, dp_clean, dp_nodsb, dp_rev;
static struct { char name[24]; unsigned long v; } dp_res[DP_MAXRES];

static void *dp_alloc(unsigned long bytes)
{
	return uk_palloc(uk_alloc_get_default(), (bytes + 4095) / 4096);
}

static void dp_save(const char *name, unsigned long hi, unsigned long lo)
{
	if (dp_nres == DP_MAXRES)
		return;
	snprintf(dp_res[dp_nres].name, sizeof(dp_res[0].name), "%s", name);
	dp_res[dp_nres++].v = (hi << 32) | lo;
}

static int dp_ours(unsigned long pa)
{
	unsigned long k = pa / DP_BLOCK;

	return k < sizeof(dp_map) / sizeof(dp_map[0]) && dp_map[k];
}

static unsigned long dp_rand(void)
{
	dp_rnd = dp_rnd * 6364136223846793005UL + 1442695039888769UL;
	return dp_rnd >> 33;
}

static inline unsigned long dp_ticks(void)
{
	unsigned long t;

	__asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r" (t));
	return t;
}

static void dp_sort(unsigned long *t, int n)
{
	int i, k;
	unsigned long x;

	for (i = 1; i < n; i++) {
		x = t[i];
		for (k = i; k > 0 && t[k - 1] > x; k--)
			t[k] = t[k - 1];
		t[k] = x;
	}
}

/* median of DP_NREP runs, in 1/100 ns per iteration */
static unsigned long dp_pair(unsigned long pa, unsigned long mask, int write, unsigned long freq)
{
	volatile unsigned long *a = (void *)pa, *b = (void *)(pa ^ mask);
	unsigned long t[DP_NREP], t0, i, sink = 0;
	int r;

	for (r = 0; r < DP_NREP; r++) {
		t0 = dp_ticks();
		for (i = 0; i < DP_NITER; i++) {
			if (write) {
				*a = i;
				*b = i;
			} else {
				sink += *a;
				sink += *b;
			}
			__asm__ __volatile__("dc civac, %0; dc civac, %1; dsb ish" :: "r" (a), "r" (b) : "memory");
		}
		t[r] = (dp_ticks() - t0) * 100000000000UL / freq / DP_NITER;
	}
	(void)sink;
	dp_sort(t, DP_NREP);
	return t[DP_NREP / 2];
}

static void dp_mask(const char *name, unsigned long mask, unsigned long freq)
{
	unsigned long base[DP_NBASE], t[DP_NBASE], wr, rd;
	int n = 0, tries, k;

	for (tries = 0; tries < 100000 && n < DP_NBASE; tries++) {
		unsigned long pa = (unsigned long)dp_got[dp_rand() % dp_ngot] + dp_rand() % (DP_BLOCK / 64) * 64;

		if (dp_ours(pa ^ mask))
			base[n++] = pa;
	}
	if (!n) {
		printf("  %-14s: no pair\n", name);
		return;
	}
	for (k = 0; k < n; k++)
		t[k] = dp_pair(base[k], mask, 0, freq);
	dp_sort(t, n);
	rd = t[n / 2];
	for (k = 0; k < n; k++)
		t[k] = dp_pair(base[k], mask, 1, freq);
	dp_sort(t, n);
	wr = t[n / 2];
	dp_save(name, wr, rd);
	printf("  %-14s: read %lu, write %lu (1/100 ns)\n", name, rd, wr);
}

/* A base whose partners under every combination of the bits in need are ours too */
static unsigned long dp_base(unsigned long need)
{
	unsigned long i, s;

	for (i = 0; i < sizeof(dp_map) / sizeof(dp_map[0]); i++) {
		if (!dp_map[i] || (dp_map[i] & need))
			continue;
		for (s = need; s; s = (s - 1) & need)
			if (!dp_ours(dp_map[i] | s))
				break;
		if (!s)
			return dp_map[i];
	}
	return 0;
}

/* Pages in order, taken from nsel placements in turn, chunk bytes from each. stride is the distance between pages
 * inside a placement: 4 KiB is contiguous, 8 KiB keeps address bit 12 fixed. sel[j] is ORed into the address.
 */
static int dp_place(unsigned long stride, unsigned long chunk, const unsigned long *sel, unsigned long nsel)
{
	unsigned long need = 0, per = chunk / DP_PAGE, b0, i, c;

	for (i = 0; i < nsel; i++)
		need |= sel[i];
	b0 = dp_base(need);
	if (!b0)
		return -1;
	for (i = 0; i < DP_N; i++) {
		unsigned long off, b;

		c = i / per;
		off = (c / nsel * per + i % per) * stride;
		/* leave the selecting bits out of the offset, or the placements would overlap */
		for (b = 0; b < 40; b++)
			if (need & (1UL << b))
				off = (off & ((1UL << b) - 1)) | ((off >> b) << (b + 1));
		dp_pa[i] = b0 + off + sel[c % nsel];
	}
	return 0;
}

static void dp_measure(const char *name, int kind)
{
	volatile unsigned long *p = (volatile unsigned long *)(DP_VA + dp_sets * (1UL << 30));
	const unsigned long words = DP_N * DP_PAGE / 8, reps = (1UL << 30) / (DP_N * DP_PAGE);
	unsigned long k, r, i, t, v, s = 0, wr = 0, rd = 0;

	if (dp_sets == 200 || remap_alias((unsigned long)p, DP_N * DP_PAGE, DP_PAGE, dp_pa, dp_pa[0], dp_alloc)) {
		printf("  %-14s: could not map\n", name);
		return;
	}
	dp_sets++;
	for (k = 0; k < 5; k++) {
		t = bench_now_ns();
		for (r = 0; r < reps && dp_clean; r++)
			for (i = 0; i < words; i += 8) {
				p[i] = r; p[i + 1] = r; p[i + 2] = r; p[i + 3] = r;
				p[i + 4] = r; p[i + 5] = r; p[i + 6] = r; p[i + 7] = r;
				if (!((i + 8) * 8 % dp_clean)) {
					unsigned long l;

					for (l = 0; l < dp_clean / 8; l += 8) {
						unsigned long a = dp_rev ? i - l : i + 8 - dp_clean / 8 + l;

						__asm__ __volatile__("dc cvac, %0" :: "r" (&p[a]) : "memory");
					}
					if (!dp_nodsb)
						__asm__ __volatile__("dsb ish" ::: "memory");
				}
			}
		for (r = 0; r < reps && !dp_clean; r++)
			for (i = 0; i < words; i += 8) {
				if (kind == DP_ZVA) {
					__asm__ __volatile__("dc zva, %0" :: "r" (&p[i]) : "memory");
					continue;
				}
				p[i] = r; p[i + 1] = r; p[i + 2] = r; p[i + 3] = r;
				p[i + 4] = r; p[i + 5] = r; p[i + 6] = r; p[i + 7] = r;
				if (kind == DP_CVAC)
					__asm__ __volatile__("dc cvac, %0" :: "r" (&p[i]) : "memory");
			}
		__asm__ __volatile__("dsb ish" ::: "memory");
		v = reps * words * 8 * 1000 / (bench_now_ns() - t);
		wr = v > wr ? v : wr;
		t = bench_now_ns();
		for (r = 0; r < reps; r++)
			for (i = 0; i < words; i += 8)
				s += p[i] + p[i + 1] + p[i + 2] + p[i + 3] +
				     p[i + 4] + p[i + 5] + p[i + 6] + p[i + 7];
		v = reps * words * 8 * 1000 / (bench_now_ns() - t);
		rd = v > rd ? v : rd;
	}
	*(volatile unsigned long *)p = s;
	dp_save(name, wr, rd);
	printf("  %-14s: write %lu, read %lu MB/s\n", name, wr, rd);
}

static void dp_set(const char *name, unsigned long stride, unsigned long chunk_kb, unsigned long m1, unsigned long m2,
		   unsigned long m3, int kind)
{
	unsigned long sel[8], n = 1, i, m[3] = { m1, m2, m3 };

	/* every combination of the masks */
	sel[0] = 0;
	for (i = 0; i < 3; i++) {
		unsigned long j, n0 = n;

		if (!m[i])
			continue;
		for (j = 0; j < n0; j++)
			sel[n++] = sel[j] | m[i];
	}
	if (dp_place(stride, chunk_kb << 10, sel, n)) {
		printf("  %-14s: no blocks\n", name);
		return;
	}
	dp_measure(name, kind);
}

#if CONFIG_APPRPIHELLO_BENCH_DRAMMIX
void mboxclk_status(const char *key, unsigned long *temp_mc, unsigned long *arm_hz, unsigned long *throttled);

/* Temperature (m°C) and measured ARM clock (Hz) from the firmware, read only */
static void dp_status(const char *name)
{
	unsigned long t, hz, th;

	mboxclk_status(name, &t, &hz, &th);
	dp_save(name, t, hz / 1000000);
	printf("  %-14s: %lu mC, %lu Hz, throttled 0x%lx\n", name, t, hz, th);
}

/* Bursts of 4 KiB (64 lines) in rows chosen by nrows and sel, written line by line at the identity map:
 * bit 12 fixed; sel NULL means nrows rows of one bank, otherwise one row in each of nrows banks. interleave takes the
 * rows in turn line by line; otherwise they are written one after the other. clean cleans the burst in the order
 * written, without dsb. Best of 5 passes of 1 GiB, in MB/s (hi) with 0 as lo
 */
static void dp_mix(const char *name, unsigned long nrows, const unsigned long *sel, int interleave, int clean)
{
	static unsigned long off[64];
	unsigned long need = 0, b0, n, k, j, t, v, best = 0, bursts, step;
	const unsigned long total = (1UL << 30) / (64 * 64);

	for (n = 0; sel && n < nrows; n++)
		need |= sel[n];
	b0 = dp_base(need);
	if (!b0) {
		printf("  %-14s: no blocks\n", name);
		return;
	}
	for (n = 0; n < 64; n++) {
		unsigned long q = interleave ? n % nrows : n * nrows / 64;
		unsigned long l = interleave ? n / nrows : n % (64 / nrows);

		off[n] = (sel ? sel[q] : q << 13) + (l << 6);
	}
	step = sel ? 1UL << 13 : nrows << 13;
	bursts = DP_BLOCK / step;
	for (k = 0; k < 5; k++) {
		t = bench_now_ns();
		for (j = 0; j < total; j++) {
			unsigned long a = b0 + (j % bursts) * step;

			for (n = 0; n < 64; n++) {
				volatile unsigned long *p = (volatile unsigned long *)(a + off[n]);

				p[0] = j; p[1] = j; p[2] = j; p[3] = j;
				p[4] = j; p[5] = j; p[6] = j; p[7] = j;
			}
			for (n = 0; n < 64 && clean; n++)
				__asm__ __volatile__("dc cvac, %0" :: "r" (a + off[n]) : "memory");
		}
		__asm__ __volatile__("dsb ish" ::: "memory");
		v = total * 64 * 64 * 1000 / (bench_now_ns() - t);
		best = v > best ? v : best;
	}
	dp_save(name, best, 0);
	printf("  %-14s: write %lu MB/s\n", name, best);
}

/* Whole 4 KiB pages of the mapping in a random order: writes that do not move in one stream, like speedtest1 */
static void dp_shuf(const char *name, unsigned long stride, unsigned long chunk_kb, unsigned long m1, unsigned long m2)
{
	static unsigned int order[DP_N];
	unsigned long sel[4], ns = 1, c, i, k, t, v, s = 0, wr = 0, rd = 0;
	volatile unsigned long *p = (volatile unsigned long *)(DP_VA + dp_sets * (1UL << 30));
	const unsigned long reps = (1UL << 30) / (DP_N * DP_PAGE);

	sel[0] = 0;
	if (m1)
		sel[ns++] = m1;
	if (m2) {
		sel[ns++] = m2;
		sel[ns++] = m1 | m2;
	}
	if (dp_place(stride, chunk_kb << 10, sel, ns)) {
		printf("  %-14s: no blocks\n", name);
		return;
	}
	if (remap_alias((unsigned long)p, DP_N * DP_PAGE, DP_PAGE, dp_pa, dp_pa[0], dp_alloc)) {
		printf("  %-14s: could not map\n", name);
		return;
	}
	dp_sets++;
	dp_rnd = 1;
	for (i = 0; i < DP_N; i++)
		order[i] = i;
	for (i = DP_N - 1; i > 0; i--) {
		unsigned long x = dp_rand() % (i + 1);
		unsigned int y = order[i];

		order[i] = order[x];
		order[x] = y;
	}
	for (k = 0; k < 5; k++) {
		t = bench_now_ns();
		for (c = 0; c < reps * DP_N; c++) {
			volatile unsigned long *q = p + order[c % DP_N] * (DP_PAGE / 8);

			for (i = 0; i < DP_PAGE / 8; i += 8) {
				q[i] = c; q[i + 1] = c; q[i + 2] = c; q[i + 3] = c;
				q[i + 4] = c; q[i + 5] = c; q[i + 6] = c; q[i + 7] = c;
			}
		}
		__asm__ __volatile__("dsb ish" ::: "memory");
		v = reps * DP_N * DP_PAGE * 1000 / (bench_now_ns() - t);
		wr = v > wr ? v : wr;
		t = bench_now_ns();
		for (c = 0; c < reps * DP_N; c++) {
			volatile unsigned long *q = p + order[c % DP_N] * (DP_PAGE / 8);

			for (i = 0; i < DP_PAGE / 8; i += 8)
				s += q[i] + q[i + 1] + q[i + 2] + q[i + 3] + q[i + 4] + q[i + 5] + q[i + 6] + q[i + 7];
		}
		v = reps * DP_N * DP_PAGE * 1000 / (bench_now_ns() - t);
		rd = v > rd ? v : rd;
	}
	*(volatile unsigned long *)p = s;
	dp_save(name, wr, rd);
	printf("  %-14s: write %lu, read %lu MB/s\n", name, wr, rd);
}

static void dp_mix_all(void)
{
	static const unsigned long b2[] = { 0, 1UL << 30 };
	static const unsigned long b4[] = { 0, 1UL << 30, 1UL << 31, (1UL << 30) | (1UL << 31) };
	const unsigned long K4 = 4096, K8 = 8192, b30 = 1UL << 30, b31 = 1UL << 31;

	dp_status("st_start");
	dp_set("seq", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12", K8, 4, 0, 0, 0, DP_PLAIN);
	/* rows mixed line by line (i) or one after the other (s): of one bank, or of different banks. c = cleaned */
	dp_mix("r1_c", 1, NULL, 0, 1);
	dp_mix("r2same_i_c", 2, NULL, 1, 1);
	dp_mix("r2same_s_c", 2, NULL, 0, 1);
	dp_mix("r2bank_i_c", 2, b2, 1, 1);
	dp_mix("r2bank_s_c", 2, b2, 0, 1);
	dp_mix("r4same_i_c", 4, NULL, 1, 1);
	dp_mix("r4same_s_c", 4, NULL, 0, 1);
	dp_mix("r4bank_i_c", 4, b4, 1, 1);
	dp_mix("r4bank_s_c", 4, b4, 0, 1);
	dp_mix("r1", 1, NULL, 0, 0);
	dp_mix("r2same_i", 2, NULL, 1, 0);
	dp_mix("r2bank_i", 2, b2, 1, 0);
	dp_mix("r4same_i", 4, NULL, 1, 0);
	dp_mix("r4bank_i", 4, b4, 1, 0);
	dp_status("st_mix");
	/* the size of what is cleaned at a time, without dsb */
	dp_nodsb = 1;
	dp_clean = 4UL << 10;
	dp_set("seq_c4k", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_c4k", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_clean = 8UL << 10;
	dp_set("seq_c8k", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_c8k", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_clean = 12UL << 10;
	dp_set("seq_c12k", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_c12k", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_clean = 16UL << 10;
	dp_set("seq_c16k", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_c16k", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_clean = 32UL << 10;
	dp_set("seq_c32k", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_c32k", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_clean = 0;
	dp_nodsb = 0;
	dp_status("st_clean");
	/* random page order: does spreading in large units still help? */
	dp_shuf("sh_seq", K4, 4, 0, 0);
	dp_shuf("sh_f12", K8, 4, 0, 0);
	dp_shuf("sh_a30_4k", K4, 4, b30, 0);
	dp_shuf("sh_a30_16k", K4, 16, b30, 0);
	dp_shuf("sh_a30_64k", K4, 64, b30, 0);
	dp_shuf("sh_a30_2m", K4, 2048, b30, 0);
	dp_shuf("sh_a30_8m", K4, 8192, b30, 0);
	dp_shuf("sh_a3031_2m", K4, 2048, b30, b31);
	dp_status("st_shuf");
	dp_set("seq_end", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_end", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_status("st_end");
}

#if CONFIG_APPRPIHELLO_BENCH_DRAMTIME
void mboxclk_other(unsigned long *core_hz, unsigned long *sdram_hz);

/* The same measurements every DT_PERIOD s from boot: does anything step with time, without any network traffic?
 * Keys per sample i: t<i> (write<<32)|read MB/s of contiguous pages, s<i> (temp mC<<32)|ARM MHz, c<i> (core MHz<<32)|SDRAM
 * MHz as measured by the firmware, l<i> (throttled<<32)|ns of a loop of 100 M iterations without memory
 */
#define DT_SAMPLES	22
#define DT_PERIOD	8

static void dp_time_all(void)
{
	__nsec t0 = ukplat_monotonic_clock();
	char name[16];
	int i;

	for (i = 0; i < DT_SAMPLES; i++) {
		unsigned long core, sdram, t, hz, th, n = 100000000UL;
		__nsec a;

		while (ukplat_monotonic_clock() - t0 < (__nsec)i * DT_PERIOD * UKARCH_NSEC_PER_SEC)
			;
		snprintf(name, sizeof(name), "t%02d", i);
		dp_set(name, 4096, 4, 0, 0, 0, DP_PLAIN);
		a = ukplat_monotonic_clock();
		__asm__ __volatile__("1: subs %0, %0, #1; b.ne 1b" : "+r" (n) :: "cc");
		a = ukplat_monotonic_clock() - a;
		snprintf(name, sizeof(name), "l%02d", i);
		mboxclk_status(name, &t, &hz, &th);
		dp_save(name, th, a);
		mboxclk_other(&core, &sdram);
		snprintf(name, sizeof(name), "s%02d", i);
		dp_save(name, t, hz / 1000000);
		snprintf(name, sizeof(name), "c%02d", i);
		dp_save(name, core / 1000000, sdram / 1000000);
	}
}
#endif /* CONFIG_APPRPIHELLO_BENCH_DRAMTIME */
#endif /* CONFIG_APPRPIHELLO_BENCH_DRAMMIX */

static int bench_drampat_run(void)
{
	static const struct { const char *name; unsigned long mask; } masks[] = {
		{ "m6", B(6) }, { "m7", B(7) }, { "m8", B(8) }, { "m9", B(9) }, { "m10", B(10) }, { "m11", B(11) },
		{ "m12", B(12) }, { "m13", B(13) }, { "m14", B(14) }, { "m16", B(16) }, { "m17", B(17) },
		{ "m20", B(20) }, { "m25", B(25) }, { "m29", B(29) }, { "m30", B(30) }, { "m31", B(31) }, { "m32", B(32) },
		{ "m12+13", B(12) | B(13) }, { "m12+30", B(12) | B(30) }, { "m12+31", B(12) | B(31) },
		{ "m12+32", B(12) | B(32) }, { "m13+30", B(13) | B(30) }, { "m13+32", B(13) | B(32) },
		{ "m14+30", B(14) | B(30) }, { "m16+30", B(16) | B(30) }, { "m17+30", B(17) | B(30) },
		{ "m20+30", B(20) | B(30) }, { "m20+31", B(20) | B(31) }, { "m20+32", B(20) | B(32) },
		{ "m29+30", B(29) | B(30) }, { "m30+31", B(30) | B(31) }, { "m30+32", B(30) | B(32) },
		{ "m31+32", B(31) | B(32) }, { "m30+31+32", B(30) | B(31) | B(32) },
		{ "m12+30+31", B(12) | B(30) | B(31) }, { "m13+14", B(13) | B(14) }, { "m20+25", B(20) | B(25) },
	};
	const unsigned long K4 = 4096, K8 = 8192, b30 = B(30), b31 = B(31), b32 = B(32);
	unsigned long freq, i;

	__asm__ __volatile__("mrs %0, cntfrq_el0" : "=r" (freq));
	for (dp_ngot = 0; dp_ngot < DP_MAXBLOCKS; dp_ngot++)
		if (!(dp_got[dp_ngot] = uk_palloc(uk_alloc_get_default(), DP_BLOCK / 4096)))
			break;
	if (dp_ngot < 2) {
		printf("BENCH: out of memory\n");
		return -1;
	}
	uk_pfree(uk_alloc_get_default(), dp_got[--dp_ngot], DP_BLOCK / 4096);	/* for the page tables */
	for (i = 0; i < dp_ngot; i++) {
		unsigned long b = (unsigned long)dp_got[i];

		if (b / DP_BLOCK < sizeof(dp_map) / sizeof(dp_map[0]))
			dp_map[b / DP_BLOCK] = b;
	}
	printf("  blocks    : %lu of 64 MiB\n", dp_ngot);
	dp_save("blocks", 0, dp_ngot);

#if CONFIG_APPRPIHELLO_BENCH_DRAMTIME
	dp_time_all();
	(void)masks; (void)K4; (void)K8; (void)b30; (void)b31; (void)b32; (void)freq;
#elif CONFIG_APPRPIHELLO_BENCH_DRAMMIX
	dp_mix_all();
	(void)masks; (void)K4; (void)K8; (void)b30; (void)b31; (void)b32; (void)freq;
#else
	for (i = 0; i < sizeof(masks) / sizeof(masks[0]); i++)
		dp_mask(masks[i].name, masks[i].mask, freq);

	/* bit 12 free: pages contiguous, alternating between two placements every chunk */
	dp_set("seq", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("a30_4k", K4, 4, b30, 0, 0, DP_PLAIN);
	dp_set("a30_8k", K4, 8, b30, 0, 0, DP_PLAIN);
	dp_set("a30_16k", K4, 16, b30, 0, 0, DP_PLAIN);
	dp_set("a30_32k", K4, 32, b30, 0, 0, DP_PLAIN);
	dp_set("a30_48k", K4, 48, b30, 0, 0, DP_PLAIN);
	dp_set("a30_64k", K4, 64, b30, 0, 0, DP_PLAIN);
	dp_set("a30_128k", K4, 128, b30, 0, 0, DP_PLAIN);
	dp_set("a30_1m", K4, 1024, b30, 0, 0, DP_PLAIN);
	dp_set("a31_16k", K4, 16, b31, 0, 0, DP_PLAIN);
	dp_set("a32_16k", K4, 16, b32, 0, 0, DP_PLAIN);
	dp_set("a3031_16k", K4, 16, b30, b31, 0, DP_PLAIN);
	dp_set("a303132_16k", K4, 16, b30, b31, b32, DP_PLAIN);
	dp_set("a14_16k", K4, 16, B(14), 0, 0, DP_PLAIN);
	dp_set("a20_16k", K4, 16, B(20), 0, 0, DP_PLAIN);
	/* bit 12 fixed: one bank, then two or more banks told apart only by bits 30-32 */
	dp_set("f12", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_a30_4k", K8, 4, b30, 0, 0, DP_PLAIN);
	dp_set("f12_a31_4k", K8, 4, b31, 0, 0, DP_PLAIN);
	dp_set("f12_a32_4k", K8, 4, b32, 0, 0, DP_PLAIN);
	dp_set("f12_a30_16k", K8, 16, b30, 0, 0, DP_PLAIN);
	dp_set("f12_a3031_4k", K8, 4, b30, b31, 0, DP_PLAIN);
	/* the order the lines leave the caches: evicted one by one, and written without being fetched */
	dp_set("seq_cvac", K4, 4, 0, 0, 0, DP_CVAC);
	dp_set("a30_16k_cvac", K4, 16, b30, 0, 0, DP_CVAC);
	dp_set("a30_1m_cvac", K4, 1024, b30, 0, 0, DP_CVAC);
	dp_set("seq_zva", K4, 4, 0, 0, 0, DP_ZVA);
	dp_set("a30_16k_zva", K4, 16, b30, 0, 0, DP_ZVA);
	dp_set("a30_1m_zva", K4, 1024, b30, 0, 0, DP_ZVA);
	dp_set("f12_cvac", K8, 4, 0, 0, 0, DP_CVAC);
	dp_set("seq_mid", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_clean = 4UL << 10;
	dp_nodsb = 1;
	dp_set("seq_c4k_nodsb", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_c4k_nodsb", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_nodsb = 0;
	dp_rev = 1;
	dp_set("seq_c4k_rev", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_c4k_rev", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_rev = 0;
	dp_set("seq_c4k", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_c4k", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_clean = 16UL << 10;
	dp_set("seq_c16k", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_c16k", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_nodsb = 1;
	dp_set("f12_c16k_nodsb", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_nodsb = 0;
	dp_clean = 64UL << 10;
	dp_set("seq_c64k", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_c64k", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_clean = 512UL << 10;
	dp_set("seq_c512k", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_c512k", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_clean = 2UL << 20;
	dp_set("seq_c2m", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_c2m", K8, 4, 0, 0, 0, DP_PLAIN);
	dp_clean = 8UL << 20;
	dp_set("seq_c8m", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_clean = 0;
	dp_set("seq_again", K4, 4, 0, 0, 0, DP_PLAIN);
	dp_set("f12_again", K8, 4, 0, 0, 0, DP_PLAIN);
#endif /* CONFIG_APPRPIHELLO_BENCH_DRAMMIX */
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_begin();
	for (i = 0; i < dp_nres; i++)
		ukresult_put(dp_res[i].name, dp_res[i].v);
	ukresult_commit();
#endif /* CONFIG_APPRPIHELLO_RESULT */
	return 0;
}
#undef B
#endif /* CONFIG_APPRPIHELLO_BENCH_DRAMPAT */

#if CONFIG_APPRPIHELLO_BENCH_WSTHR
/* After how many whole-line writes in a row does the core switch to write streaming, what takes it
 * out again, and from which region size (ARM_NATIVE_BENCHMARK §4.4)? Over regions of 256 KiB to 1 MiB,
 * write runs of n whole 64-byte lines, and between runs do one breaker: a store of 8 bytes to another
 * line (a write that is not a whole line), or a load from the region. While the core allocates the
 * lines, a region that fits in L2 stays in the caches (tens of GB/s); in write streaming the lines go
 * to memory (about 6 GB/s). The position wraps with a compare, not a division: a division per line
 * made the loop itself the limit at about 15 GB/s
 */
#define WSTHR_MAX_KB	1024
#define WSTHR_BYTES	(256UL << 20)

static int bench_wsthr_run(void)
{
	static const unsigned long kbs[] = {256, 384, 1024};
	static const unsigned long ns[] = {1, 4, 16, 64, 256, 1024, 4096};
	static volatile unsigned long other[16] __attribute__((aligned(64)));
	unsigned long hz, z, k, b, r, i, n, t0, v, sink = 0;
	volatile unsigned long *a, *p, *end, *half;
	char key[40];

	hz = cpuhz_measure(200);
	printf("  cpu_hz    : %lu\n", hz);
	a = uk_palloc(uk_alloc_get_default(), WSTHR_MAX_KB / 4);
	if (!a) {
		printf("BENCH: out of memory\n");
		return -1;
	}
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_begin();
	ukresult_put("cpu_hz", hz);
#endif /* CONFIG_APPRPIHELLO_RESULT */
	for (z = 0; z < sizeof(kbs) / sizeof(kbs[0]); z++) {
		end = a + kbs[z] * 1024 / sizeof(unsigned long);
		for (b = 0; b < 2; b++) {	/* 0: partial store, 1: load */
			for (k = 0; k < sizeof(ns) / sizeof(ns[0]); k++) {
				n = ns[k];
				p = a;
				t0 = bench_now_ns();
				for (r = 0; r < WSTHR_BYTES / 64 / n; r++) {
					for (i = 0; i < n; i++) {
						p[0] = r; p[1] = r; p[2] = r; p[3] = r;
						p[4] = r; p[5] = r; p[6] = r; p[7] = r;
						p += 8;
						if (p == end)
							p = a;
					}
					if (b) {
						/* a line half a region away from the write position */
						half = p + (end - a) / 2;
						sink += *(half >= end ? half - (end - a) : half);
					} else {
						other[0] = r;
					}
				}
				v = WSTHR_BYTES / 64 / n * n * 64 * 1000 / (bench_now_ns() - t0);
				printf("  wsthr %4lu KiB %s run %4lu lines: %lu MB/s\n", kbs[z],
				       b ? "load " : "store", n, v);
#if CONFIG_APPRPIHELLO_RESULT
				snprintf(key, sizeof(key), "ws%lu_%s%lu", kbs[z], b ? "ld" : "st", n);
				ukresult_put(key, v);
#endif /* CONFIG_APPRPIHELLO_RESULT */
			}
		}
	}
	__asm__ __volatile__("" :: "r" (sink));
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_commit();
#endif /* CONFIG_APPRPIHELLO_RESULT */
	return 0;
}
#endif /* CONFIG_APPRPIHELLO_BENCH_WSTHR */

#if CONFIG_APPRPIHELLO_BENCH_PWSTEPS
#if CONFIG_APPRPIHELLO_TICK_HZ && !CONFIG_APPRPIHELLO_BENCH_WRPLACE
#include "tick.h"
#endif
/* What decides the speed step of parwork (0.32% apart, ARM_NATIVE_BENCHMARK §4.4)? The same
 * computation, PWS_ITERS iterations, PWS_N times in a row on the boot core, then PWS_N times with
 * the instruction cache invalidated before each (IC IALLU). Every unit is timed in counter ticks
 */
#define PWS_N		24
#define PWS_ITERS	(250UL * 1000 * 1000)

#if CONFIG_APPRPIHELLO_PWSTEPS_KICK
/* Which part of an interrupt resets the slow mode (ARM_NATIVE_BENCHMARK §4.11)? The same computation in
 * PWS_SLICES slices (about every 3 ms, like the 250 Hz tick that removes the steps), with one operation
 * between slices and no interrupt: 1 nothing (only the loop around the slices), 2 DSB SY, 3 an exception
 * return to the next instruction (ERET without an exception entry), 4 SEVL + WFE (a brief wait for event),
 * 5 a burst of unrelated, branchy code (about what a handler runs), 6 SEVL alone, 8 SVC #0 taken by
 * a vector table of our own whose synchronous entry only returns (an exception entry and return
 * without an interrupt). 7: no slices, one SEVL + WFE just before each unit.
 * Added 2026-11-04 to narrow down what exception entry and WFE share: 9 TLBI VMALLE1 + DSB + ISB, 10 IC IALLU + DSB + ISB,
 * 11 CLREX, 12 SMC #0 with PSCI_VERSION (an exception entry to EL3 and back), 13 writing SCTLR_EL1 back unchanged + ISB
 */
#define PWS_SLICES	250

#if CONFIG_APPRPIHELLO_PWSTEPS_KICK == 8
/* 16 entries of 128 bytes; each returns at once (ELR_EL1 already points after the SVC) */
__asm__(".pushsection .text\n"
	".balign 2048\n"
	"pws_vectors:\n"
	".rept 16\n"
	"eret\n"
	".balign 128\n"
	".endr\n"
	".popsection\n");
extern char pws_vectors[];
#endif /* CONFIG_APPRPIHELLO_PWSTEPS_KICK == 8 */

#if CONFIG_APPRPIHELLO_PWSTEPS_KICK == 5
static unsigned long pws_noise(unsigned long v)
{
	static volatile unsigned char tab[4096];
	unsigned long i;

	for (i = 0; i < 512; i++) {
		v = v * 6364136223846793005UL + 1442695040888963407UL;
		if (v & (1UL << 40))
			tab[(v >> 20) & 4095]++;
		else if (v & (1UL << 41))
			v ^= tab[(v >> 30) & 4095];
	}
	return v;
}
#endif /* CONFIG_APPRPIHELLO_PWSTEPS_KICK == 5 */

static unsigned long pws_kicked(unsigned long iters)
{
	const unsigned long per = iters / PWS_SLICES;
	unsigned long x = 1, i, k, nv = 1;
#if CONFIG_APPRPIHELLO_PWSTEPS_KICK == 8
	unsigned long vbar;

	__asm__ __volatile__("mrs %0, vbar_el1; msr vbar_el1, %1; isb" : "=&r" (vbar) : "r" (pws_vectors));
#endif

	for (k = 0; k < PWS_SLICES; k++) {
		for (i = 0; i < per; i++) {
			x ^= x >> 12;
			x ^= x << 25;
			x ^= x >> 27;
			x *= 0x2545F4914F6CDD1DUL;
			__asm__ __volatile__("" : "+r" (x));
		}
#if CONFIG_APPRPIHELLO_PWSTEPS_KICK == 2
		__asm__ __volatile__("dsb sy" ::: "memory");
#elif CONFIG_APPRPIHELLO_PWSTEPS_KICK == 3
		/* ERET to the next instruction at EL1h with the current DAIF (no exception is being handled here) */
		__asm__ __volatile__("mrs x9, daif\n\t"
				     "mov x10, #5\n\t"
				     "orr x9, x9, x10\n\t"
				     "msr spsr_el1, x9\n\t"
				     "adr x9, 1f\n\t"
				     "msr elr_el1, x9\n\t"
				     "eret\n"
				     "1:" ::: "x9", "x10", "memory");
#elif CONFIG_APPRPIHELLO_PWSTEPS_KICK == 4
		__asm__ __volatile__("sevl; wfe" ::: "memory");
#elif CONFIG_APPRPIHELLO_PWSTEPS_KICK == 5
		nv = pws_noise(nv);
#elif CONFIG_APPRPIHELLO_PWSTEPS_KICK == 6
		__asm__ __volatile__("sevl" ::: "memory");
#elif CONFIG_APPRPIHELLO_PWSTEPS_KICK == 8
		__asm__ __volatile__("svc #0" ::: "memory");
#elif CONFIG_APPRPIHELLO_PWSTEPS_KICK == 9
		__asm__ __volatile__("tlbi vmalle1; dsb ish; isb" ::: "memory");
#elif CONFIG_APPRPIHELLO_PWSTEPS_KICK == 10
		__asm__ __volatile__("ic iallu; dsb ish; isb" ::: "memory");
#elif CONFIG_APPRPIHELLO_PWSTEPS_KICK == 11
		__asm__ __volatile__("clrex" ::: "memory");
#elif CONFIG_APPRPIHELLO_PWSTEPS_KICK == 12
		{
			register unsigned long x0 __asm__("x0") = 0x84000000UL;	/* PSCI_VERSION (SMCCC) */

			__asm__ __volatile__("smc #0" : "+r" (x0) :
					     : "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12",
					       "x13", "x14", "x15", "x16", "x17", "memory");
		}
#elif CONFIG_APPRPIHELLO_PWSTEPS_KICK == 13
		{
			unsigned long v;

			__asm__ __volatile__("mrs %0, sctlr_el1; msr sctlr_el1, %0; isb" : "=&r" (v) :: "memory");
		}
#endif
	}
#if CONFIG_APPRPIHELLO_PWSTEPS_KICK == 8
	__asm__ __volatile__("msr vbar_el1, %0; isb" :: "r" (vbar));
#endif
	return x + (nv & 0);
}
#endif /* CONFIG_APPRPIHELLO_PWSTEPS_KICK */

static int bench_pwsteps_run(void)
{
	unsigned long hz, f, k, t0, t1, r, ok = 0;
	char key[32];

	hz = cpuhz_measure(200);
	printf("  cpu_hz    : %lu\n", hz);
#if CONFIG_APPRPIHELLO_TICK_HZ
	if (tick_start(CONFIG_APPRPIHELLO_TICK_HZ))
		printf("  tick      : could not arm\n");
#endif /* CONFIG_APPRPIHELLO_TICK_HZ */
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_begin();
	ukresult_put("cpu_hz", hz);
#endif /* CONFIG_APPRPIHELLO_RESULT */
	for (f = 0; f < 2; f++)
		for (k = 0; k < PWS_N; k++) {
			if (f)
				__asm__ __volatile__("ic iallu; dsb ish; isb" ::: "memory");
			__asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r" (t0));
#if CONFIG_APPRPIHELLO_PWSTEPS_KICK == 7
			__asm__ __volatile__("sevl; wfe" ::: "memory");
			r = parwork_unit(1, PWS_ITERS);
#elif CONFIG_APPRPIHELLO_PWSTEPS_KICK
			r = pws_kicked(PWS_ITERS);
#else
			r = parwork_unit(1, PWS_ITERS);
#endif
			__asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r" (t1));
			ok += (r != 0);
			printf("  pwsteps %s %2lu: %lu ticks\n", f ? "flush" : "plain", k, t1 - t0);
#if CONFIG_APPRPIHELLO_RESULT
			snprintf(key, sizeof(key), "pws_%s%lu", f ? "f" : "p", k);
			ukresult_put(key, t1 - t0);
#endif /* CONFIG_APPRPIHELLO_RESULT */
		}
#if CONFIG_APPRPIHELLO_TICK_HZ
	tick_stop();
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_put("tick_count", tick_count);
#endif /* CONFIG_APPRPIHELLO_RESULT */
#endif /* CONFIG_APPRPIHELLO_TICK_HZ */
#if CONFIG_APPRPIHELLO_RESULT
	ukresult_commit();
#endif /* CONFIG_APPRPIHELLO_RESULT */
	return ok == 2 * PWS_N ? 0 : -1;
}
#endif /* CONFIG_APPRPIHELLO_BENCH_PWSTEPS */

static int bench_run(void)
{
#if CONFIG_APPRPIHELLO_BENCH_PWSTEPS
	return bench_pwsteps_run();
#endif /* CONFIG_APPRPIHELLO_BENCH_PWSTEPS */
#if CONFIG_APPRPIHELLO_BENCH_WSTHR
	return bench_wsthr_run();
#endif /* CONFIG_APPRPIHELLO_BENCH_WSTHR */
#if CONFIG_APPRPIHELLO_BENCH_DRAMBIT
	return bench_drambit_run();
#endif /* CONFIG_APPRPIHELLO_BENCH_DRAMBIT */
#if CONFIG_APPRPIHELLO_BENCH_DRAMPAT
	return bench_drampat_run();
#endif /* CONFIG_APPRPIHELLO_BENCH_DRAMPAT */
#if CONFIG_APPRPIHELLO_BENCH_WRPLACE
	return bench_wrplace_run();
#endif /* CONFIG_APPRPIHELLO_BENCH_WRPLACE */
#if CONFIG_APPRPIHELLO_BENCH_WRPMU
	return bench_wrpmu_run();
#endif /* CONFIG_APPRPIHELLO_BENCH_WRPMU */
#if CONFIG_APPRPIHELLO_BENCH_SWEEP
	return bench_sweep_run();
#endif /* CONFIG_APPRPIHELLO_BENCH_SWEEP */

	struct uk_alloc *a = uk_alloc_get_default();
	struct bench_stream_res sr;
	unsigned long hz, pw, pw_ns, lat_ps, t0;
	unsigned long *sa, *sb, *sc, *cb;

	hz = cpuhz_measure(200);
	printf("  cpu_hz    : %lu\n", hz);

	t0 = bench_now_ns();
	pw = parwork_unit(1, (unsigned long)CONFIG_APPRPIHELLO_BENCH_PW_MITERS * 1000000UL);
	pw_ns = bench_now_ns() - t0;
	printf("  parwork   : %lu Miters, %lu us, result 0x%016lx\n",
	       (unsigned long)CONFIG_APPRPIHELLO_BENCH_PW_MITERS, pw_ns / 1000, pw);

	sa = uk_palloc(a, BENCH_PAGES(BENCH_STREAM_MB));
	sb = uk_palloc(a, BENCH_PAGES(BENCH_STREAM_MB));
	sc = uk_palloc(a, BENCH_PAGES(BENCH_STREAM_MB));
	cb = uk_palloc(a, BENCH_PAGES(BENCH_CHASE_MB));
	if (!sa || !sb || !sc || !cb) {
		printf("BENCH: out of memory\n");
		return -1;
	}
	bench_stream(sa, sb, sc, bench_now_ns, &sr);
	printf("  stream    : copy %lu, scale %lu, add %lu, triad %lu MB/s\n",
	       sr.copy_mbs, sr.scale_mbs, sr.add_mbs, sr.triad_mbs);
	lat_ps = bench_chase(cb, bench_now_ns);
	printf("  chase     : %lu ps per load (%lu MiB)\n", lat_ps, BENCH_CHASE_MB);

#if CONFIG_APPRPIHELLO_RESULT
	ukresult_begin();
	ukresult_put("cpu_hz", hz);
	ukresult_put("pw_miters", CONFIG_APPRPIHELLO_BENCH_PW_MITERS);
	ukresult_put("pw_ns", pw_ns);
	ukresult_put("pw_result", pw);
	ukresult_put("copy_mbs", sr.copy_mbs);
	ukresult_put("scale_mbs", sr.scale_mbs);
	ukresult_put("add_mbs", sr.add_mbs);
	ukresult_put("triad_mbs", sr.triad_mbs);
	ukresult_put("chase_ps", lat_ps);
	ukresult_put("cpu_hz_end", cpuhz_measure(200));
	ukresult_commit();
#endif /* CONFIG_APPRPIHELLO_RESULT */
	return 0;
}
#endif /* CONFIG_APPRPIHELLO_BENCH */

int main(int argc, char *argv[])
{
	struct ukplat_memregion_desc *mrd;
	__nsec t0, t1;
	int i;

	debug_reset_at(6);
	printf("Hello from Unikraft on bare metal!\n");
	printf("  CurrentEL : EL%lu\n", (read_sysreg(CurrentEL) >> 2) & 3);
	printf("  MIDR_EL1  : 0x%08lx\n", read_sysreg(midr_el1));
	printf("  MPIDR_EL1 : 0x%08lx\n", read_sysreg(mpidr_el1));
	printf("  CNTFRQ_EL0: %lu Hz\n", read_sysreg(cntfrq_el0));
	printf("  argc      : %d\n", argc);
	for (i = 0; i < argc; i++)
		printf("  argv[%d]   : %s\n", i, argv[i]);

	/* Check whether reserved regions (such as TF-A on the Pi 5) are excluded from the free regions */
	printf("  memory regions:\n");
	for (i = 0; ukplat_memregion_get(i, &mrd) == 0; i++)
		printf("    %012lx-%012lx %s\n", (unsigned long)mrd->pbase,
		       (unsigned long)(mrd->pbase + mrd->pg_count * 4096),
		       mrd_type(mrd->type));

	for (i = 1; i <= 3; i++) {
		t0 = ukplat_monotonic_clock();
		uk_sched_thread_sleep(UKARCH_NSEC_PER_SEC);
		t1 = ukplat_monotonic_clock();
		printf("  sleep %d   : %lu us\n", i,
		       (unsigned long)((t1 - t0) / 1000));
		debug_reset_at(7);
	}

#if CONFIG_APPRPIHELLO_SMP
	if (smp_test() == 0) {
		printf("SMP: OK\n");
	} else {
		/* Do not reboot: even without UART, "not returning" shows the failure */
		printf("SMP: FAILED\n");
		return 1;
	}
#if CONFIG_APPRPIHELLO_PARWORK
	if (parwork_test() == 0) {
		printf("PARWORK: OK\n");
	} else {
		printf("PARWORK: FAILED\n");
		return 1;
	}
#endif /* CONFIG_APPRPIHELLO_PARWORK */
#if CONFIG_APPRPIHELLO_GAPS
	gaps_test();
#endif /* CONFIG_APPRPIHELLO_GAPS */
#endif /* CONFIG_APPRPIHELLO_SMP */

#if CONFIG_APPRPIHELLO_MEMTEST
	if (memtest() == 0) {
		printf("MEMTEST: OK\n");
	} else {
		printf("MEMTEST: FAILED\n");
		return 1;
	}
#endif /* CONFIG_APPRPIHELLO_MEMTEST */

#if CONFIG_APPRPIHELLO_RP1PROBE
	/* Check of RP1 and Ethernet (rp1probe.c) */
	rp1probe_run();
#endif /* CONFIG_APPRPIHELLO_RP1PROBE */

#if CONFIG_APPRPIHELLO_SDPROBE
	/* Read the SD card, read only (sdprobe.c) */
	sdprobe_run();
#endif /* CONFIG_APPRPIHELLO_SDPROBE */

#if CONFIG_APPRPIHELLO_RPISD
	/* Read the SD card through ukblkdev (rpisd.c, rpisd-test.c) */
	rpisd_test_run();
#endif /* CONFIG_APPRPIHELLO_RPISD */

#if CONFIG_APPRPIHELLO_MBOX_ARMMAX
	/* Ask for the maximum ARM clock, as Linux's cpufreq does (mboxclk.c) */
	mboxclk_arm_max();
#endif /* CONFIG_APPRPIHELLO_MBOX_ARMMAX */

#if CONFIG_APPRPIHELLO_MBOXCLK
	/* Read clocks, voltages and temperature via the mailbox (mboxclk.c) */
	mboxclk_run();
#endif /* CONFIG_APPRPIHELLO_MBOXCLK */

#if CONFIG_APPRPIHELLO_BENCH
	if (bench_run() == 0) {
		printf("BENCH: OK\n");
	} else {
		printf("BENCH: FAILED\n");
		return 1;
	}
#endif /* CONFIG_APPRPIHELLO_BENCH */

	printf("P1: OK\n");

#if CONFIG_APPRPIHELLO_REBOOT
	printf("Rebooting in 3 s\n");
	uk_sched_thread_sleep(3 * UKARCH_NSEC_PER_SEC);
	uk_pm_sysrestart();
#endif /* CONFIG_APPRPIHELLO_REBOOT */
	return 0;
}
