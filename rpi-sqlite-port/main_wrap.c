/* main_wrap.c — wraps speedtest1's main (P2)
 *
 * 1. speedtest1's arguments are everything in argv from the first word starting with "--". On the Pi
 *    the firmware prepends words meant for Linux (reboot=w etc., none of which start with --)
 *    to argv, so this skips them. If there is no such word,
 *    runs with CONFIG_APPRPISQLITE_DEFAULT_ARGS
 * 2. When finished, prints the result line and, in an image for real hardware, only on success (rc == 0)
 *    reboots via PSCI. On failure it does not reboot (ukboot halts, and on the Pi 5 the power
 *    goes off). So that even without UART, "returned on its own = speedtest1 succeeded" can be read
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uk/plat/time.h>
#include <uk/pm.h>
#include <uk/print.h>
#if CONFIG_APPRPISQLITE_PMU
#include "pmucount.h"
#endif /* CONFIG_APPRPISQLITE_PMU */
#if CONFIG_APPRPISQLITE_DSUPMU
#if CONFIG_APPRPISQLITE_DSUPMU_LONG
#define DSUPMU_LONG
#endif /* CONFIG_APPRPISQLITE_DSUPMU_LONG */
#include "dsupmu.h"
#endif /* CONFIG_APPRPISQLITE_DSUPMU */
#if CONFIG_APPRPISQLITE_MEMSTATS || CONFIG_APPRPISQLITE_TLSFSTATS
#include <uk/alloc.h>
#endif
#if CONFIG_APPRPISQLITE_TLSFSTATS
#include <stdint.h>
/* TLSF 2.4.6 (lib-tlsf). The pool is right after the allocator struct (same as glue.c in lib-tlsf) */
size_t get_used_size(void *mem_pool);
size_t get_max_size(void *mem_pool);
#define TLSF_POOL()	((void *)((uintptr_t)uk_alloc_get_default() + sizeof(struct uk_alloc)))
#endif /* CONFIG_APPRPISQLITE_TLSFSTATS */
#if CONFIG_APPRPISQLITE_SSBS
#include "ssbs.h"
#endif /* CONFIG_APPRPISQLITE_SSBS */
#if CONFIG_APPRPISQLITE_RESULT
#include "ukresult.h"
#include "cpuhz.h"
#if CONFIG_APPRPISQLITE_TICK_HZ
#include "tick.h"
#endif /* CONFIG_APPRPISQLITE_TICK_HZ */
#endif /* CONFIG_APPRPISQLITE_RESULT */
#if CONFIG_APPRPISQLITE_SCATTER
/* Does the physical layout of the heap explain why bare metal is slower than KVM
 * (ARM_NATIVE_BENCHMARK §4.4)? Linux and KVM hand out 16 KiB pages scattered over RAM, bare metal
 * one contiguous region. speedtest1 runs on its own TLSF heap of SC_LEN bytes at SC_VA, mapped with
 * 4 KiB pages onto SC_BLOCKS physical blocks taken from the heap:
 *   2  in order (each 64 MiB block contiguous)
 *   3  with its 16 KiB chunks in shuffled order over all blocks
 *   4  with its chunks (APPRPISQLITE_SCATTER_CHUNK_KB, 16 KiB like a Linux page) taken in turn from
 *      7 blocks in different 1 GiB regions (Linux uses 8; the bare-metal heap reaches 7), as the Pi 5 Linux hands out pages (numa=fake=8
 *      numa_policy=interleave: consecutive pages about 1 GiB apart, ARM_NATIVE_BENCHMARK §4.10).
 *      Chunks of 64 KiB or more are mapped with the contiguous bit, of 2 MiB with 2 MiB blocks
 */
#include <uk/alloc.h>
#include <uk/tlsf.h>
#include "remap.h"
#define SC_BLOCK	(64UL << 20)	/* TLSF allocates a little under 512 MiB at most */
#define SC_BLOCKS	7
#define SC_LEN		(SC_BLOCK * SC_BLOCKS)	/* 448 MiB; the peak of speedtest1 is 349 MiB */
#if CONFIG_APPRPISQLITE_SCATTER == 4
#define SC_CHUNK	((unsigned long)CONFIG_APPRPISQLITE_SCATTER_CHUNK_KB << 10)
#define SC_IBLOCKS	SC_BLOCKS		/* mode 4: one block per region; the heap reaches 7 regions */
#define SC_IBLOCK	SC_BLOCK
#else
#define SC_CHUNK	(16UL << 10)
#endif
#define SC_VA		(1UL << 40)	/* 1 TiB: unused on the Pi and on QEMU virt */
static unsigned long sc_chunk_pa[SC_LEN / SC_CHUNK];
static struct uk_alloc *sc_orig;
static unsigned long sc_regions;	/* mode 4: number of distinct 1 GiB regions used */
#define SC_TRY		160	/* mode 4: blocks allocated to find ones in different regions */

static void *sc_alloc(unsigned long bytes)
{
	return uk_memalign(sc_orig, 4096, bytes);
}

/* Returns the allocator to use as default for speedtest1, or NULL. *pa: the first block */
static struct uk_alloc *sc_setup(unsigned long *pa)
{
	const unsigned long n = SC_LEN / SC_CHUNK, per = SC_BLOCK / SC_CHUNK;
	unsigned long x = 88172645463325252UL, i, j, t;
	void *b;

	sc_orig = uk_alloc_get_default();
#if CONFIG_APPRPISQLITE_SCATTER == 4
	{
		static void *got[SC_TRY];
		void *pick[SC_IBLOCKS];
		const unsigned long iper = SC_IBLOCK / SC_CHUNK;
		unsigned long ngot, used = 0, k;

		for (ngot = 0; ngot < SC_TRY; ngot++)
			if (!(got[ngot] = uk_memalign(sc_orig, SC_CHUNK < 4096 ? 4096 : SC_CHUNK, SC_IBLOCK)))
				break;
		/* one block per 1 GiB region, lowest regions first */
		for (k = 0; k < ngot && sc_regions < SC_IBLOCKS; k++) {
			unsigned long r = (unsigned long)got[k] >> 30;

			if (used & (1UL << r) || (((unsigned long)got[k] + SC_IBLOCK - 1) >> 30) != r)
				continue;
			used |= 1UL << r;
			pick[sc_regions++] = got[k];
			got[k] = NULL;
		}
		for (k = 0; k < ngot; k++)
			if (got[k])
				uk_free(sc_orig, got[k]);
		if (sc_regions < 2) {
			uk_pr_err("P2: scatter: blocks in only %lu region(s) (of %lu blocks)\n", sc_regions, ngot);
			return NULL;
		}
		*pa = (unsigned long)pick[0];
		/* chunk i from block i % regions, at offset (i / regions) chunks; blocks are reused in turn */
		for (i = 0; i < n; i++)
			sc_chunk_pa[i] = (unsigned long)pick[i % sc_regions] +
					 (i / sc_regions) % iper * SC_CHUNK;
		(void)per;
		if (sc_regions < SC_IBLOCKS) {
			uk_pr_err("P2: scatter: only %lu regions; chunks would repeat\n", sc_regions);
			return NULL;
		}
		goto map;
	}
#endif /* CONFIG_APPRPISQLITE_SCATTER == 4 */
	for (i = 0; i < SC_BLOCKS; i++) {
		/* uk_palloc() of TLSF returned NULL for blocks this large */
		b = uk_memalign(sc_orig, SC_CHUNK, SC_BLOCK);
		if (!b) {
			uk_pr_err("P2: scatter: no %lu MiB block\n", SC_BLOCK >> 20);
			return NULL;
		}
		if (!i)
			*pa = (unsigned long)b;
		for (j = 0; j < per; j++)
			sc_chunk_pa[i * per + j] = (unsigned long)b + j * SC_CHUNK;
	}
	for (i = n - 1; CONFIG_APPRPISQLITE_SCATTER == 3 && i > 0; i--) {
		x ^= x << 13;
		x ^= x >> 7;
		x ^= x << 17;
		j = x % (i + 1);
		t = sc_chunk_pa[i];
		sc_chunk_pa[i] = sc_chunk_pa[j];
		sc_chunk_pa[j] = t;
	}
#if CONFIG_APPRPISQLITE_SCATTER == 4
map:
#endif /* CONFIG_APPRPISQLITE_SCATTER == 4 */
	if (remap_alias(SC_VA, SC_LEN, SC_CHUNK, sc_chunk_pa, *pa, sc_alloc)) {
		uk_pr_err("P2: scatter: could not map at 0x%lx\n", SC_VA);
		return NULL;
	}
	return uk_tlsf_init((void *)SC_VA, SC_LEN);
}
#endif /* CONFIG_APPRPISQLITE_SCATTER */

int __real_main(int argc, char *argv[]);

#if CONFIG_APPRPISQLITE_RAMFS_HOLES
#include <fcntl.h>
#include <unistd.h>

/* Bytes of buf[from, to) that are not zero */
static long nonzero(const char *buf, long from, long to)
{
	long i, n = 0;

	for (i = from; i < to; i++)
		n += buf[i] != 0;
	return n;
}

/* Leave 0xaa in freed heap blocks of the sizes ramfs will ask for (page multiples) */
static void heap_poison(void)
{
	static const long junk_len[] = {65536, 8192, 20480};
	char *junk;
	int i;

	for (i = 0; i < 3; i++) {
		junk = malloc(junk_len[i]);
		if (junk) {
			memset(junk, 0xaa, junk_len[i]);
			/* keep the compiler from dropping the memset before free() */
			__asm__ __volatile__("" : : "r"(junk) : "memory");
			free(junk);
		}
	}
}

/* ramfs (lib/ramfs) keeps a file in one heap buffer. Growing a file must make the new part
 * read as zero, both into a new buffer and within the old one after the file was shrunk.
 * 0xaa is left in freed heap memory before each growth into a new buffer, and the file is
 * filled with 'C' before each shrink. Counts the gap bytes that are not zero
 */
static void ramfs_holes_check(void)
{
	static char buf[24576];
	long tn, tr, wn, wr;
	int fd;

	fd = open("/holes", O_RDWR | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		uk_pr_err("P2: ramfs_holes open failed\n");
		return;
	}
	pwrite(fd, "A", 1, 0);
	heap_poison();
	ftruncate(fd, 8192);			/* new buffer (malloc); gap [1, 8192) */
	pread(fd, buf, 8192, 0);
	tn = nonzero(buf, 1, 8192);

	memset(buf, 'C', 8192);
	pwrite(fd, buf, 8192, 0);
	ftruncate(fd, 1);
	ftruncate(fd, 8192);			/* same buffer; gap [1, 8192) */
	pread(fd, buf, 8192, 0);
	tr = nonzero(buf, 1, 8192);

	memset(buf, 'C', 8192);
	pwrite(fd, buf, 8192, 0);
	ftruncate(fd, 1);
	pwrite(fd, "B", 1, 5000);		/* same buffer; gap [1, 5000) */
	pread(fd, buf, 5001, 0);
	wr = nonzero(buf, 1, 5000);

	heap_poison();
	pwrite(fd, "B", 1, 20000);		/* new buffer (calloc); gap [5001, 20000) */
	pread(fd, buf, 20001, 0);
	wn = nonzero(buf, 5001, 20000);
	close(fd);
	unlink("/holes");
	uk_pr_err("P2: ramfs_holes truncate_new=%ld truncate_reuse=%ld write_new=%ld write_reuse=%ld\n",
		  tn, tr, wn, wr);
}
#endif /* CONFIG_APPRPISQLITE_RAMFS_HOLES */

#if CONFIG_APPRPISQLITE_SYSREGS
/* Compare architectural registers readable from EL1 (no exception on either)
 * between bare metal and KVM. ACTLR_EL1 is trapped on KVM by HCR_EL2.TACR, and KVM returns the value
 */
#define SYSREG_READ(r) ({ unsigned long __v; __asm__ __volatile__("mrs %0, " #r : "=r"(__v)); __v; })
static const char *const sysreg_names[] = {
	"sctlr_el1", "tcr_el1", "mair_el1", "actlr_el1", "id_aa64pfr1_el1", "midr_el1", "cntfrq_el0",
	"addr_code", "addr_stack", "addr_heap",
};
#define SYSREG_N	10
/* The last three are not registers: where the code, the stack and a fresh heap block are (virtual
 * addresses; Unikraft maps them 1:1, so on bare metal they are also the physical addresses)
 */
static void sysregs_read(unsigned long v[SYSREG_N])
{
	void *h = malloc(64);

	v[0] = SYSREG_READ(sctlr_el1);
	v[1] = SYSREG_READ(tcr_el1);
	v[2] = SYSREG_READ(mair_el1);
	v[3] = SYSREG_READ(actlr_el1);
	v[4] = SYSREG_READ(id_aa64pfr1_el1);
	v[5] = SYSREG_READ(midr_el1);
	v[6] = SYSREG_READ(cntfrq_el0);
	v[7] = (unsigned long)&__real_main;
	v[8] = (unsigned long)__builtin_frame_address(0);
	v[9] = (unsigned long)h;
	free(h);
}
#endif /* CONFIG_APPRPISQLITE_SYSREGS */

#if CONFIG_KVM_RPI_READ_IMPREGS
/* Cortex-A76 implementation-defined control registers, read by the entry code at EL2 (patch 24 to
 * Unikraft): CPUACTLR, CPUACTLR2, CPUACTLR3, CPUECTLR. All 0 if not entered at EL2 on an A76
 */
extern unsigned long _libkvmplat_el2_impregs[4];
#if CONFIG_KVM_RPI_READ_DSUREGS
/* With patch 27: the DSU cluster registers instead, two 32-bit ones per slot (high << 32 | low) */
static const char *const impreg_names[] = {
	"dsu_ectlr_pwrctlr", "dsu_pwrstat_partcr", "dsu_busqos_actlr", "dsu_cfr_idr",
};
#else
static const char *const impreg_names[] = {
	"imp_cpuactlr", "imp_cpuactlr2", "imp_cpuactlr3", "imp_cpuectlr",
};
#endif
#endif /* CONFIG_KVM_RPI_READ_IMPREGS */

#if CONFIG_APPRPISQLITE_TIME_SIGNAL
/* Signal progress to the outside in environments without a console (Apple Virtualization.framework):
 * wait 2 seconds after entering main, and a further 4 seconds if speedtest1 fails, then power off.
 * If the externally measured "start to stop" time is under 2 seconds, it crashed before main
 */
static void busy_wait_ns(__nsec ns)
{
	__nsec t0 = ukplat_monotonic_clock();

	while (ukplat_monotonic_clock() - t0 < ns)
		;
}
#endif /* CONFIG_APPRPISQLITE_TIME_SIGNAL */

#define MAXARGS 32

int __wrap_main(int argc, char *argv[])
{
	static char defargs[] = CONFIG_APPRPISQLITE_DEFAULT_ARGS;
	char *av[MAXARGS];
	int ac = 0, i, rc;
	__nsec t0, t1;
	char *tok;
#if CONFIG_APPRPISQLITE_PMU
	int pmu_set = CONFIG_APPRPISQLITE_PMU_SET;
#endif /* CONFIG_APPRPISQLITE_PMU */
	/* Time main was entered. The zero point of ukplat_monotonic_clock() is the time initialization
	 * (ukplat_time_init, after the allocator initialization), so this is "from time initialization to main"
	 */
	__nsec main_ns = ukplat_monotonic_clock();
#if CONFIG_APPRPISQLITE_RESULT
	/* The counter itself at main: on bare metal it starts at the SoC reset, so it also covers the
	 * firmware and the boot steps before Unikraft's clock starts (such as setting up the allocator)
	 */
	unsigned long cntvct_main;

	__asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r"(cntvct_main));
#endif /* CONFIG_APPRPISQLITE_RESULT */
#if CONFIG_APPRPISQLITE_TLSFSTATS
	long tlsf_used0 = (long)get_used_size(TLSF_POOL());
	long tlsf_max0 = (long)get_max_size(TLSF_POOL());
#endif /* CONFIG_APPRPISQLITE_TLSFSTATS */
#if CONFIG_APPRPISQLITE_MEMSTATS
	/* Resource measurement: the amount allocated by boot processing so far. Uses the allocator statistics
	 * (LIBUKALLOC_IFSTATS_GLOBAL)
	 */
	struct uk_alloc_stats ms0, ms1;

	uk_alloc_stats_get_global(&ms0);
#endif /* CONFIG_APPRPISQLITE_MEMSTATS */

#if CONFIG_APPRPISQLITE_PMU
	/* "--pmu=N" is not passed to speedtest1 but used to select the PMU group (to switch groups on KVM
	 * with a single image). Removed before deciding whether to use the default arguments
	 * (so that the default arguments are also used when only "--pmu=N" is given). If absent,
	 * CONFIG_APPRPISQLITE_PMU_SET
	 */
	for (i = 1; i < argc; i++) {
		if (!strncmp(argv[i], "--pmu=", 6)) {
			int j, v = 0;

			for (tok = argv[i] + 6; *tok >= '0' && *tok <= '9'; tok++)
				v = v * 10 + (*tok - '0');
			pmu_set = v;
			for (j = i; j < argc - 1; j++)
				argv[j] = argv[j + 1];
			argc--;
			break;
		}
	}
	if (pmu_set < 1 || pmu_set > PMUCOUNT_SETS)
		pmu_set = CONFIG_APPRPISQLITE_PMU_SET;
#endif /* CONFIG_APPRPISQLITE_PMU */

	av[ac++] = "speedtest1";
	/* Skip words that are just "--" (library argument separator) */
	for (i = 1; i < argc && (strncmp(argv[i], "--", 2) || !argv[i][2]); i++)
		;
	if (i < argc) {
		for (; i < argc && ac < MAXARGS - 1; i++)
			av[ac++] = argv[i];
	} else {
		for (tok = strtok(defargs, " "); tok && ac < MAXARGS - 1;
		     tok = strtok(NULL, " "))
			av[ac++] = tok;
	}
	av[ac] = NULL;
	argc = ac;
	argv = av;

	printf("P2: speedtest1");
	for (ac = 1; ac < argc; ac++)
		printf(" %s", argv[ac]);
	printf("\n");

#if CONFIG_APPRPISQLITE_TIME_SIGNAL
	busy_wait_ns(2000000000ULL);
#endif /* CONFIG_APPRPISQLITE_TIME_SIGNAL */
#if CONFIG_APPRPISQLITE_SSBS
	/* Disable the Speculative Store Bypass mitigation before measuring (include/ssbs.h) */
	unsigned long ssbs_level = ssbs_enable();
#endif /* CONFIG_APPRPISQLITE_SSBS */
#if CONFIG_APPRPISQLITE_SYSREGS
	unsigned long sr[SYSREG_N];

	sysregs_read(sr);
#endif /* CONFIG_APPRPISQLITE_SYSREGS */
#if CONFIG_APPRPISQLITE_PMU
	unsigned long pmu_cnt[PMUCOUNT_N], pmu_cyc, pmu_ovf;

	/* On bare metal, CHAIN gives 64 bits. KVM's virtual PMU (PMUv3p1) does not handle CHAIN and
	 * overflows at 32 bits, so on KVM count with a workload that stays below 2^32 (size 20)
	 */
	pmucount_start(pmu_set - 1);
#endif /* CONFIG_APPRPISQLITE_PMU */
#if CONFIG_APPRPISQLITE_DSUPMU
	unsigned long dsu_cnt[DSUPMU_N], dsu_cyc;

	dsupmu_start();
#endif /* CONFIG_APPRPISQLITE_DSUPMU */
#if CONFIG_APPRPISQLITE_SCATTER
	unsigned long sc_pa = 0;
	struct uk_alloc *sc_a = sc_setup(&sc_pa);

	if (sc_a)
		_uk_alloc_head = sc_a;
	else
		uk_pr_err("P2: scatter heap could not be set up\n");
#endif /* CONFIG_APPRPISQLITE_SCATTER */
#if CONFIG_APPRPISQLITE_TICK_HZ
	/* Periodic do-nothing interrupts, as Linux and KVM take (../rpi-baremetal-port/include/tick.h) */
	if (tick_start(CONFIG_APPRPISQLITE_TICK_HZ))
		uk_pr_err("P2: tick could not be armed\n");
#endif /* CONFIG_APPRPISQLITE_TICK_HZ */
	t0 = ukplat_monotonic_clock();
#if CONFIG_APPRPISQLITE_RAMFS_HOLES
	ramfs_holes_check();
#endif /* CONFIG_APPRPISQLITE_RAMFS_HOLES */
	rc = __real_main(argc, argv);
	t1 = ukplat_monotonic_clock();
#if CONFIG_APPRPISQLITE_TICK_HZ
	tick_stop();
#endif /* CONFIG_APPRPISQLITE_TICK_HZ */
#if CONFIG_APPRPISQLITE_SCATTER
	if (sc_a)
		_uk_alloc_head = sc_orig;
#endif /* CONFIG_APPRPISQLITE_SCATTER */
#if CONFIG_APPRPISQLITE_DSUPMU
	dsupmu_stop(dsu_cnt, &dsu_cyc);
#endif /* CONFIG_APPRPISQLITE_DSUPMU */
#if CONFIG_APPRPISQLITE_PMU
	pmucount_stop(pmu_cnt, &pmu_cyc, &pmu_ovf);
	{
		const char *const *nm = pmucount_names[pmu_set - 1];

		if (!pmucount_has_events())
			uk_pr_err("P2: pmu set=%d cycles=%lu (no event counters: PMCEID0/1 = 0)\n",
				  pmu_set, pmu_cyc);
		else
			uk_pr_err("P2: pmu set=%d cycles=%lu %s=%lu %s=%lu %s=%lu ovf=0x%lx\n",
				  pmu_set, pmu_cyc, nm[0], pmu_cnt[0],
				  nm[1], pmu_cnt[1], nm[2], pmu_cnt[2], pmu_ovf);
	}
#endif /* CONFIG_APPRPISQLITE_PMU */
#if CONFIG_APPRPISQLITE_TIME_SIGNAL
	if (rc != 0)
		busy_wait_ns(4000000000ULL);
#endif /* CONFIG_APPRPISQLITE_TIME_SIGNAL */

	printf("P2: done rc=%d wall=%lu ms main_ns=%lu\n", rc,
	       (unsigned long)((t1 - t0) / 1000000), (unsigned long)main_ns);
#if CONFIG_LIBPOSIX_TTY_STDOUT_NULL
	/* In configurations that discard stdout (the "quiet" variant that keeps waiting on UART output out of the measurement),
	 * print only the result line, via the kernel log, after the measurement
	 */
	uk_pr_err("P2: done rc=%d wall_us=%lu main_ns=%lu\n", rc,
		  (unsigned long)((t1 - t0) / 1000), (unsigned long)main_ns);
#endif /* CONFIG_LIBPOSIX_TTY_STDOUT_NULL */
#if CONFIG_APPRPISQLITE_MEMSTATS
	uk_alloc_stats_get_global(&ms1);
	printf("P2: mem boot_cur=%ld max=%ld cur=%ld max_nb=%ld allocs=%lu\n",
	       (long)ms0.cur_mem_use,
	       (long)ms1.max_mem_use, (long)ms1.cur_mem_use,
	       (long)ms1.max_nb_allocs, (unsigned long)ms1.tot_nb_allocs);
#endif /* CONFIG_APPRPISQLITE_MEMSTATS */
#if CONFIG_APPRPISQLITE_TLSFSTATS
	/* TLSF 2.4.6 subtracts from used_size each time an extra area is added, so the value is negative
	 * (wrapping around as unsigned) right after boot. The peak record uses the same scale, so report
	 * the increase relative to the value at main entry (including block management information).
	 * The peak record (max_size) is updated by an unsigned comparison, so this reading is correct only
	 * when all areas have been added before the first malloc (Unikraft's boot path).
	 * In that case max_size == used_size at main entry. Otherwise the peak
	 * may still be a value from boot, so print a warning
	 */
	/* printed at error level so that the quiet builds, which drop stdout, show it too (2026-11-03) */
	if (tlsf_max0 != tlsf_used0)
		uk_pr_err("P2: tlsf WARNING max_at_main(%ld) != used_at_main(%ld); peak may be wrong\n",
		       tlsf_max0, tlsf_used0);
	uk_pr_err("P2: tlsf peak_since_main=%ld end_since_main=%ld\n",
	       (long)get_max_size(TLSF_POOL()) - tlsf_used0,
	       (long)get_used_size(TLSF_POOL()) - tlsf_used0);
#endif /* CONFIG_APPRPISQLITE_TLSFSTATS */
#if CONFIG_APPRPISQLITE_SSBS
	uk_pr_err("P2: ssbs level=%lu (PSTATE.SSBS=1 and SCTLR_EL1.DSSBS=1 if level>0)\n", ssbs_level);
#endif /* CONFIG_APPRPISQLITE_SSBS */
#if CONFIG_APPRPISQLITE_SYSREGS
	for (i = 0; i < SYSREG_N; i++)
		uk_pr_err("P2: sysreg %s=0x%lx\n", sysreg_names[i], sr[i]);
#endif /* CONFIG_APPRPISQLITE_SYSREGS */
#if CONFIG_KVM_RPI_READ_IMPREGS
	for (i = 0; i < 4; i++)
		uk_pr_err("P2: impreg %s=0x%lx\n", impreg_names[i], _libkvmplat_el2_impregs[i]);
#endif /* CONFIG_KVM_RPI_READ_IMPREGS */
	fflush(stdout);

#if CONFIG_APPRPISQLITE_RESULT
	/* No UART, so leave the time corresponding to TOTAL at the top of RAM (ukresult.h).
	 * t1 - t0 is all of speedtest1's main, longer than TOTAL by the initialization and output
	 * (about 0.03 seconds, 0.1%, in the KVM records)
	 */
	ukresult_begin();
	ukresult_put("st_rc", (unsigned long)rc);
	ukresult_put("st_main_ns", (unsigned long)(t1 - t0));
	ukresult_put("cpu_hz", cpuhz_measure(200));
	ukresult_put("main_ns", (unsigned long)main_ns);
	ukresult_put("cntvct_main", cntvct_main);
#if CONFIG_APPRPISQLITE_TLSFSTATS
	/* the same increments as the "P2: tlsf" line, for bare metal where the console is not read (2026-11-03) */
	ukresult_put("tlsf_peak_since_main", get_max_size(TLSF_POOL()) - tlsf_used0);
	ukresult_put("tlsf_max_ne_used_at_main", tlsf_max0 != tlsf_used0);
#endif /* CONFIG_APPRPISQLITE_TLSFSTATS */
#if CONFIG_APPRPISQLITE_TICK_HZ
	ukresult_put("tick_count", tick_count);
#endif /* CONFIG_APPRPISQLITE_TICK_HZ */
#if CONFIG_APPRPISQLITE_SCATTER
	ukresult_put("scatter_mode", sc_a ? CONFIG_APPRPISQLITE_SCATTER : 0);
	ukresult_put("scatter_pa", sc_pa);
	ukresult_put("scatter_regions", sc_regions);
#endif /* CONFIG_APPRPISQLITE_SCATTER */
#if CONFIG_APPRPISQLITE_PMU
	ukresult_put("pmu_set", pmu_set);
	ukresult_put("pmu_ovf", pmu_ovf);
	ukresult_put("cycles", pmu_cyc);
	ukresult_put(pmucount_names[pmu_set - 1][0], pmu_cnt[0]);
	ukresult_put(pmucount_names[pmu_set - 1][1], pmu_cnt[1]);
	ukresult_put(pmucount_names[pmu_set - 1][2], pmu_cnt[2]);
#endif /* CONFIG_APPRPISQLITE_PMU */
#if CONFIG_APPRPISQLITE_DSUPMU
	ukresult_put("dsu_cycles", dsu_cyc);
	for (int k = 0; k < DSUPMU_N; k++)
		ukresult_put(dsupmu_names[k], dsu_cnt[k]);
#endif /* CONFIG_APPRPISQLITE_DSUPMU */
#if CONFIG_APPRPISQLITE_MEMSTATS
	ukresult_put("boot_cur_mem", (unsigned long)ms0.cur_mem_use);
	ukresult_put("max_mem_use", (unsigned long)ms1.max_mem_use);
	ukresult_put("cur_mem_use", (unsigned long)ms1.cur_mem_use);
	ukresult_put("max_nb_allocs", (unsigned long)ms1.max_nb_allocs);
	ukresult_put("tot_nb_allocs", (unsigned long)ms1.tot_nb_allocs);
#endif /* CONFIG_APPRPISQLITE_MEMSTATS */
#if CONFIG_APPRPISQLITE_SSBS
	ukresult_put("ssbs_level", ssbs_level);
#endif /* CONFIG_APPRPISQLITE_SSBS */
#if CONFIG_APPRPISQLITE_SYSREGS
	for (i = 0; i < SYSREG_N; i++)
		ukresult_put(sysreg_names[i], sr[i]);
#endif /* CONFIG_APPRPISQLITE_SYSREGS */
#if CONFIG_KVM_RPI_READ_IMPREGS
	for (i = 0; i < 4; i++)
		ukresult_put(impreg_names[i], _libkvmplat_el2_impregs[i]);
#endif /* CONFIG_KVM_RPI_READ_IMPREGS */
	ukresult_commit();
#endif /* CONFIG_APPRPISQLITE_RESULT */
#if CONFIG_APPRPISQLITE_REBOOT
	if (rc == 0)
		uk_pm_sysrestart();
#endif /* CONFIG_APPRPISQLITE_REBOOT */
	return rc;
}
