/* pmucount.h — count PMU events on Unikraft (EL1). For diagnosing the cause in the 3-way comparison
 *
 * The A76 (PMUv3, Armv8.2) event counters are 32-bit and overflow in speedtest1 (about 28 s).
 * So events are assigned to even-numbered counters, and CHAIN (0x1e, counts overflows of the even
 * counter) to odd-numbered ones, making 64 bits from 2 counters (bare metal). The KVM virtual PMU is
 * PMUv3p1 (ID_AA64DFR0_EL1 = 0x10305408, pi5), does not handle CHAIN, and has no 64-bit counters
 * (PMUv3p5) either. PMOVSSET was not set even on 32-bit overflow (2026-10-24), so
 * on KVM we count amounts that do not exceed 2^32. Where PMUv3p5 exists, LP is used. 6 counters, 3 events at a time,
 * run while switching sets. The cycle counter is 64-bit, so it is counted every time.
 * The native version counts the same events with pmurun.c (perf_event_open).
 * Counts EL0 and EL1, not EL2 (on bare metal, all of EL1; on KVM, all of the
 * guest; native, user and kernel). When dropping from EL2, the PMU is handed to EL1.
 * QEMU with HVF (Mac) emulates only the cycle counter and reports PMCEID0/1 = 0; PMEVTYPERn,
 * PMEVCNTRn and PMOVSSET are undefined there. Then only cycles are counted (pmucount_has_events).
 */
#ifndef PMUCOUNT_H
#define PMUCOUNT_H

#define PMUCOUNT_SETS	15
#define PMUCOUNT_N	3

static const unsigned int pmucount_events[PMUCOUNT_SETS][PMUCOUNT_N] = {
	{0x08, 0x03, 0x17},	/* INST_RETIRED, L1D_CACHE_REFILL, L2D_CACHE_REFILL */
	{0x05, 0x2d, 0x10},	/* L1D_TLB_REFILL, L2D_TLB_REFILL, BR_MIS_PRED */
	{0x01, 0x23, 0x24},	/* L1I_CACHE_REFILL, STALL_FRONTEND, STALL_BACKEND */
	{0x2a, 0x34, 0x35},	/* L3D_CACHE_REFILL, DTLB_WALK, ITLB_WALK */
	/* 5-7: diagnosing why bare metal is slower than KVM (added the evening of 2026-10-24) */
	{0x09, 0x86, 0x13},	/* EXC_TAKEN, EXC_IRQ, MEM_ACCESS */
	{0x70, 0x71, 0x1b},	/* LD_SPEC, ST_SPEC, INST_SPEC */
	{0x04, 0x14, 0x16},	/* L1D_CACHE, L1I_CACHE, L2D_CACHE */
	/* 8-12: breaking the stalls down further (2026-10-30) */
	{0x21, 0x22, 0x02},	/* BR_RETIRED, BR_MIS_PRED_RETIRED, L1I_TLB_REFILL */
	{0x44, 0x45, 0x2b},	/* L1D_CACHE_REFILL_INNER, L1D_CACHE_REFILL_OUTER, L3D_CACHE */
	{0x40, 0x41, 0x50},	/* L1D_CACHE_RD, L1D_CACHE_WR, L2D_CACHE_RD */
	{0x51, 0x52, 0x53},	/* L2D_CACHE_WR, L2D_CACHE_REFILL_RD, L2D_CACHE_REFILL_WR */
	{0x60, 0x61, 0x19},	/* BUS_ACCESS_RD, BUS_ACCESS_WR, BUS_ACCESS */
	/* 13-15: the write-back path and the last-level cache (2026-10-30 evening) */
	{0x15, 0x18, 0x20},	/* L1D_CACHE_WB, L2D_CACHE_WB, L2D_CACHE_ALLOCATE */
	{0x46, 0x56, 0x57},	/* L1D_CACHE_WB_VICTIM, L2D_CACHE_WB_VICTIM, L2D_CACHE_WB_CLEAN */
	{0x36, 0x37, 0x29},	/* LL_CACHE_RD, LL_CACHE_MISS_RD, L3D_CACHE_ALLOCATE */
};
static const char *const pmucount_names[PMUCOUNT_SETS][PMUCOUNT_N] = {
	{"inst", "l1d_refill", "l2d_refill"},
	{"l1d_tlb_refill", "l2d_tlb_refill", "br_mispred"},
	{"l1i_refill", "stall_front", "stall_back"},
	{"l3d_refill", "dtlb_walk", "itlb_walk"},
	{"exc_taken", "exc_irq", "mem_access"},
	{"ld_spec", "st_spec", "inst_spec"},
	{"l1d_cache", "l1i_cache", "l2d_cache"},
	{"br_retired", "br_mispred_retired", "l1i_tlb_refill"},
	{"l1d_refill_inner", "l1d_refill_outer", "l3d_cache"},
	{"l1d_rd", "l1d_wr", "l2d_rd"},
	{"l2d_wr", "l2d_refill_rd", "l2d_refill_wr"},
	{"bus_rd", "bus_wr", "bus_access"},
	{"l1d_wb", "l2d_wb", "l2d_allocate"},
	{"l1d_wb_victim", "l2d_wb_victim", "l2d_wb_clean"},
	{"ll_rd", "ll_miss_rd", "l3d_allocate"},
};

#define PMUCOUNT_CHAIN	0x1e

#define PMU_WRITE_EVTYPER(n, v) \
	__asm__ __volatile__("msr pmevtyper" #n "_el0, %0" :: "r" ((unsigned long)(v)))
#define PMU_READ_EVCNTR(n, v) \
	__asm__ __volatile__("mrs %0, pmevcntr" #n "_el0" : "=r" (v))
#define PMU_ZERO_EVCNTR(n) \
	__asm__ __volatile__("msr pmevcntr" #n "_el0, xzr")

/* Whether PMUv3p5 (64-bit event counters) is present */
static inline int pmucount_has_lp(void)
{
	unsigned long dfr0;

	__asm__ __volatile__("mrs %0, id_aa64dfr0_el1" : "=r" (dfr0));
	return ((dfr0 >> 8) & 0xf) >= 6 && ((dfr0 >> 8) & 0xf) != 0xf;
}

/* Whether any common event is implemented (PMCEID0/1). 0 under QEMU with HVF, which emulates
 * only the cycle counter (target/arm/hvf/hvf.c, QEMU 11.0.0)
 */
static inline int pmucount_has_events(void)
{
	unsigned long id0, id1;

	__asm__ __volatile__("mrs %0, pmceid0_el0" : "=r" (id0));
	__asm__ __volatile__("mrs %0, pmceid1_el0" : "=r" (id1));
	return (id0 | id1) != 0;
}

/* Assign the 3 events e[] and start all counters counting from 0 */
static inline void pmucount_start_events(const unsigned int e[PMUCOUNT_N])
{
	const int lp = pmucount_has_lp();
	const unsigned long odd = lp ? 0 : PMUCOUNT_CHAIN;

	__asm__ __volatile__("msr pmcntenclr_el0, %0" :: "r" (~0UL));
	__asm__ __volatile__("msr pmovsclr_el0, %0" :: "r" (~0UL));
	if (!pmucount_has_events()) {
		/* Cycle counter only: PMCR_EL0 E, C, LC */
		__asm__ __volatile__("msr pmccfiltr_el0, xzr");
		__asm__ __volatile__("msr pmcr_el0, %0" :: "r" ((1UL << 0) | (1UL << 2) | (1UL << 6)));
		__asm__ __volatile__("msr pmcntenset_el0, %0" :: "r" (1UL << 31));
		__asm__ __volatile__("isb");
		return;
	}
	/* Clear type bits 31 (P) and 30 (U) to count EL1 and EL0, and clear 27 (NSH) to not count EL2 */
	PMU_WRITE_EVTYPER(0, e[0]); PMU_WRITE_EVTYPER(1, odd);
	PMU_WRITE_EVTYPER(2, e[1]); PMU_WRITE_EVTYPER(3, odd);
	PMU_WRITE_EVTYPER(4, e[2]); PMU_WRITE_EVTYPER(5, odd);
	__asm__ __volatile__("msr pmccfiltr_el0, xzr");
	PMU_ZERO_EVCNTR(0); PMU_ZERO_EVCNTR(1); PMU_ZERO_EVCNTR(2);
	PMU_ZERO_EVCNTR(3); PMU_ZERO_EVCNTR(4); PMU_ZERO_EVCNTR(5);
	/* PMCR_EL0: E (enable), C (reset cycle counter to 0), LC (cycle counter in 64 bits),
	 * LP (event counters in 64 bits; only with PMUv3p5)
	 */
	__asm__ __volatile__("msr pmcr_el0, %0" :: "r" ((1UL << 0) | (1UL << 2) | (1UL << 6) |
						      (lp ? 1UL << 7 : 0)));
	__asm__ __volatile__("msr pmcntenset_el0, %0" :: "r" ((1UL << 31) | (lp ? 0x15UL : 0x3fUL)));
	__asm__ __volatile__("isb");
}

/* Assign the events of set `set` and start all counters counting from 0 */
static inline void pmucount_start(int set)
{
	pmucount_start_events(pmucount_events[set]);
}

/* Stop and read. With CHAIN, cnt[i] = odd counter (upper 32 bits) << 32 | even counter (lower 32 bits).
 * With PMUv3p5, the even counter is 64 bits as is
 */
/* ovf returns PMOVSSET_EL0 (overflow flags) at the time of stopping. With CHAIN only overflow of the odd
 * counter (exceeding 64 bits) is a problem; overflow of the even counter is normal. On KVM (PMUv3p1)
 * the flag was not set even on 32-bit overflow, so KVM values are kept below 2^32 by limiting the amount
 */
static inline void pmucount_stop(unsigned long cnt[PMUCOUNT_N],
				 unsigned long *cycles, unsigned long *ovf)
{
	unsigned long v[6];
	int i;

	__asm__ __volatile__("isb; msr pmcntenclr_el0, %0" :: "r" (~0UL));
	__asm__ __volatile__("isb");
	if (!pmucount_has_events()) {
		__asm__ __volatile__("mrs %0, pmccntr_el0" : "=r" (*cycles));
		for (i = 0; i < PMUCOUNT_N; i++)
			cnt[i] = 0;
		*ovf = 0;
		return;
	}
	PMU_READ_EVCNTR(0, v[0]); PMU_READ_EVCNTR(1, v[1]); PMU_READ_EVCNTR(2, v[2]);
	PMU_READ_EVCNTR(3, v[3]); PMU_READ_EVCNTR(4, v[4]); PMU_READ_EVCNTR(5, v[5]);
	__asm__ __volatile__("mrs %0, pmccntr_el0" : "=r" (*cycles));
	__asm__ __volatile__("mrs %0, pmovsset_el0" : "=r" (*ovf));
	__asm__ __volatile__("msr pmovsclr_el0, %0" :: "r" (~0UL));
	for (i = 0; i < PMUCOUNT_N; i++)
		cnt[i] = pmucount_has_lp() ? v[2 * i] :
			 ((v[2 * i + 1] & 0xffffffffUL) << 32) | (v[2 * i] & 0xffffffffUL);
}

#endif /* PMUCOUNT_H */
