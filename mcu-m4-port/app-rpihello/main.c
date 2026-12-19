/* SPDX-License-Identifier: BSD-3-Clause */
/* rpihello for a Cortex-M4 (QEMU mps2-an386).
 *
 * The same checks as rpi-baremetal-port/main.c where they do not depend on
 * the Raspberry Pi. Differences:
 * - CPU identification reads the Armv7-M SCB registers instead of the AArch64
 *   system registers (MIDR_EL1 etc.).
 * - parwork uses uint64_t. The original uses unsigned long, which is 64 bits
 *   on arm64 (LP64) but 32 bits here (ILP32): the 64-bit multiplier would be
 *   truncated and the result would not match the Pi 5.
 * - memtest allocates 1 MiB chunks up to 16 MiB instead of 256 MiB chunks,
 *   with uk_malloc() instead of uk_palloc() (the TLSF glue has no page
 *   allocation), and counts the chunks in PSRAM instead of those above 4 GiB.
 *   The words are uintptr_t.
 * - A two-thread test is added, since this port is the first to run threads
 *   on Armv7-M.
 * No SMP (the Cortex-M4 has one core), no bench (it measures the CPU clock
 * with the AArch64 PMU and uses buffers of 64-256 MiB), no RP1 or mailbox.
 */
#include <uk/config.h>
#include <stdio.h>
#include <stdint.h>
#include <uk/plat/time.h>
#include <uk/plat/memory.h>
#include <uk/sched.h>
#include <uk/thread.h>
#include <uk/alloc.h>

#define SCB_CPUID	(*(volatile uint32_t *)0xE000ED00)
#define SCB_VTOR	(*(volatile uint32_t *)0xE000ED08)
#define SYST_CALIB	(*(volatile uint32_t *)0xE000E01C)

static const char *mrd_type(int type)
{
	switch (type) {
	case UKPLAT_MEMRT_FREE:		return "free";
	case UKPLAT_MEMRT_RESERVED:	return "reserved";
	case UKPLAT_MEMRT_KERNEL:	return "kernel";
	case UKPLAT_MEMRT_INITRD:	return "initrd";
	case UKPLAT_MEMRT_DEVICETREE:	return "devicetree";
	case UKPLAT_MEMRT_STACK:	return "stack";
	default:			return "other";
	}
}

/* parwork.h of rpi-baremetal-port with 64-bit types */
static uint64_t parwork_unit(uint64_t seed, uint64_t iters)
{
	uint64_t x = seed | 1;
	uint64_t i;

	for (i = 0; i < iters; i++) {
		x ^= x >> 12;
		x ^= x << 25;
		x ^= x >> 27;
		x *= 0x2545F4914F6CDD1DULL;
		__asm__ __volatile__("" : "+r" (x));
	}
	return x;
}

#define PW_UNITS	4
#define PW_ITERS	((uint64_t)CONFIG_APPRPIHELLO_PARWORK_MITERS * 1000000ULL)

static int parwork_test(void)
{
	const uint64_t expect = CONFIG_APPRPIHELLO_PARWORK_EXPECT;
	uint64_t r[PW_UNITS];
	unsigned int u, ok = 0;
	__nsec t0, t1;

	t0 = ukplat_monotonic_clock();
	for (u = 0; u < PW_UNITS; u++)
		r[u] = parwork_unit(1, PW_ITERS);
	t1 = ukplat_monotonic_clock();
	for (u = 0; u < PW_UNITS; u++)
		ok += (r[u] == expect);
	printf("  parwork   : 1 core, %d units x %d Miters, %lu ms, result 0x%08lx%08lx, %u of %d correct\n",
	       PW_UNITS, CONFIG_APPRPIHELLO_PARWORK_MITERS,
	       (unsigned long)((t1 - t0) / 1000000),
	       (unsigned long)(r[0] >> 32), (unsigned long)r[0],
	       ok, PW_UNITS);
	return (expect == 0 || ok == PW_UNITS) ? 0 : -1;
}

#define MT_CHUNK_BYTES	(1024UL * 1024)
#define MT_MAX_CHUNKS	64

static int memtest(void)
{
	struct uk_alloc *a = uk_alloc_get_default();
	uintptr_t *chunk[MT_MAX_CHUNKS];
	unsigned long n = 0, i, j, words, bad = 0, psram = 0;
	unsigned long target = CONFIG_APPRPIHELLO_MEMTEST_MB;
	__nsec t0, t1;

	t0 = ukplat_monotonic_clock();
	while (n < target && n < MT_MAX_CHUNKS) {
		chunk[n] = uk_malloc(a, MT_CHUNK_BYTES);
		if (!chunk[n])
			break;
		if ((uintptr_t)chunk[n] >= 0x21000000)
			psram++;
		n++;
	}
	words = MT_CHUNK_BYTES / sizeof(uintptr_t);
	for (i = 0; i < n; i++)
		for (j = 0; j < words; j++)
			chunk[i][j] = (uintptr_t)&chunk[i][j] ^ 0x5a5a5a5aU;
	for (i = 0; i < n; i++)
		for (j = 0; j < words; j++)
			bad += chunk[i][j] != ((uintptr_t)&chunk[i][j] ^
					       0x5a5a5a5aU);
	t1 = ukplat_monotonic_clock();
	printf("  memtest   : %lu MiB in %lu chunks (%lu in PSRAM), %lu bad words, %lu ms\n",
	       n, n, psram, bad, (unsigned long)((t1 - t0) / 1000000));
	for (i = 0; i < n; i++)
		uk_free(a, chunk[i]);
	return (n == target && bad == 0) ? 0 : -1;
}

/* Two threads sleep for different periods and log the order they wake up */
static volatile char order[16];
static volatile int norder;

static void ticker(void *arg)
{
	int id = (int)(intptr_t)arg;
	int i;

	for (i = 0; i < 3; i++) {
		uk_sched_thread_sleep((id == 1 ? 30 : 50) * 1000000ULL);
		order[norder++] = '0' + id;
	}
	/* Thread functions must not return (there is no return address) */
	uk_sched_thread_exit();
}

static int thread_test(void)
{
	struct uk_sched *s = uk_sched_current();
	struct uk_thread *t1, *t2;

	t1 = uk_sched_thread_create(s, ticker, (void *)1, "ticker1");
	t2 = uk_sched_thread_create(s, ticker, (void *)2, "ticker2");
	if (!t1 || !t2)
		return -1;
	/* 30 ms ticks at 30, 60, 90; 50 ms ticks at 50, 100, 150 */
	uk_sched_thread_sleep(300 * 1000000ULL);
	order[norder] = 0;
	printf("  threads   : wake-up order %s (expected 121122)\n",
	       (const char *)order);
	return __builtin_strcmp((const char *)order, "121122") == 0 ? 0 : -1;
}

/* Preemption: two threads compute for 200 ms each without ever yielding.
 * Each counts the gaps (> 3 ms) in its own view of the clock, i.e. the
 * times another thread ran in between. Without preemption the first runs
 * to the end before the second starts (no gaps); with the 10 ms PendSV
 * slices of CONFIG_MPS2_PREEMPT they take turns. The computation is short
 * parwork units checked against a value computed beforehand, so that a
 * register or flag that the preemption does not restore shows up as a
 * wrong result
 */
#define SPIN_ITERS	2000
static volatile unsigned int gaps[3], wrong[3], units[3];
static volatile int spin_done[3];
static uint64_t spin_ref[3];

static void spinner(void *arg)
{
	int id = (int)(intptr_t)arg;
	__nsec start, last, now;
	__nsec busy = 0;

	start = last = ukplat_monotonic_clock();
	while (busy < 200 * 1000000ULL) {
		if (parwork_unit(id, SPIN_ITERS) != spin_ref[id])
			wrong[id]++;
		units[id]++;
		now = ukplat_monotonic_clock();
		if (now - last > 3 * 1000000ULL)
			gaps[id]++;
		else
			busy += now - last;
		last = now;
	}
	(void)start;
	spin_done[id] = 1;
	uk_sched_thread_exit();
}

#if CONFIG_MPS2_PREEMPT
extern unsigned long mps2_preempt_count;
#endif /* CONFIG_MPS2_PREEMPT */

static int preempt_test(void)
{
	struct uk_sched *s = uk_sched_current();

	spin_ref[1] = parwork_unit(1, SPIN_ITERS);
	spin_ref[2] = parwork_unit(2, SPIN_ITERS);
	if (!uk_sched_thread_create(s, spinner, (void *)1, "spin1") ||
	    !uk_sched_thread_create(s, spinner, (void *)2, "spin2"))
		return -1;
	uk_sched_thread_sleep(1000 * 1000000ULL);
	printf("  preempt   : gaps %u and %u, units %u and %u, wrong %u, done %d%d",
	       gaps[1], gaps[2], units[1], units[2], wrong[1] + wrong[2],
	       spin_done[1], spin_done[2]);
#if CONFIG_MPS2_PREEMPT
	printf(", forced yields %lu\n", mps2_preempt_count);
	return (spin_done[1] && spin_done[2] && !wrong[1] && !wrong[2] &&
		gaps[1] >= 5 && gaps[2] >= 5) ? 0 : -1;
#else /* !CONFIG_MPS2_PREEMPT */
	printf(" (no preemption configured)\n");
	return (spin_done[1] && spin_done[2] && !wrong[1] && !wrong[2]) ?
		0 : -1;
#endif /* !CONFIG_MPS2_PREEMPT */
}

int main(int argc, char *argv[])
{
	struct ukplat_memregion_desc *mrd;
	__nsec t0, t1;
	int i;

	printf("Hello from Unikraft on bare metal!\n");
	printf("  CPUID     : 0x%08lx\n", (unsigned long)SCB_CPUID);
	printf("  VTOR      : 0x%08lx\n", (unsigned long)SCB_VTOR);
	printf("  SYST_CALIB: 0x%08lx\n", (unsigned long)SYST_CALIB);
	printf("  argc      : %d\n", argc);
	for (i = 0; i < argc; i++)
		printf("  argv[%d]   : %s\n", i, argv[i]);

	printf("  memory regions:\n");
	for (i = 0; ukplat_memregion_get(i, &mrd) == 0; i++)
		printf("    %08lx-%08lx %s\n", (unsigned long)mrd->pbase,
		       (unsigned long)(mrd->pbase + mrd->pg_count * 4096),
		       mrd_type(mrd->type));

	for (i = 1; i <= 3; i++) {
		t0 = ukplat_monotonic_clock();
		uk_sched_thread_sleep(UKARCH_NSEC_PER_SEC);
		t1 = ukplat_monotonic_clock();
		printf("  sleep %d   : %lu us\n", i,
		       (unsigned long)((t1 - t0) / 1000));
	}

	if (thread_test() == 0) {
		printf("THREADS: OK\n");
	} else {
		printf("THREADS: FAILED\n");
		return 1;
	}
	if (preempt_test() == 0) {
		printf("PREEMPT: OK\n");
	} else {
		printf("PREEMPT: FAILED\n");
		return 1;
	}
	if (parwork_test() == 0) {
		printf("PARWORK: OK\n");
	} else {
		printf("PARWORK: FAILED\n");
		return 1;
	}
	if (memtest() == 0) {
		printf("MEMTEST: OK\n");
	} else {
		printf("MEMTEST: FAILED\n");
		return 1;
	}

	printf("P1: OK\n");
	return 0;
}
