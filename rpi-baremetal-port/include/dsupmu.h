/* dsupmu.h — count with the DSU (DynamIQ Shared Unit) PMU of the Pi 5's A76 cluster on Unikraft (EL1)
 *
 * The same registers and events as tools/dsupmu (the Linux module used for the KVM side). The DSU PMU
 * counts for the whole cluster (4 cores and the L3). Writing these registers from EL1 needs the
 * CLUSTERPMUEN bit (12) set in ACTLR_EL3 and ACTLR_EL2; the Pi 5's stock TF-A leaves it clear, and a
 * write then traps to EL3 and hangs the Pi (ARM_NATIVE_BENCHMARK §4.8). Use with a TF-A that sets it
 * (armstub= in tryboot.txt). The event counters are 32 bits, the cycle counter 64 bits.
 */
#ifndef DSUPMU_H
#define DSUPMU_H

#define DSUPMU_N	6

/* BUS_ACCESS, BUS_CYCLES, L3D_CACHE, L3D_CACHE_REFILL, L3D_CACHE_WB, L3D_CACHE_ALLOCATE
 * (the events CLUSTERPMCEID0/1 advertise on the Pi 5, besides CYCLES, MEMORY_ERROR and CHAIN)
 */
#ifndef DSUPMU_LONG
static const unsigned int dsupmu_events[DSUPMU_N] = {0x19, 0x1d, 0x2b, 0x2a, 0x2c, 0x29};
static const char *const dsupmu_names[DSUPMU_N] = {
	"dsu_bus_access", "dsu_bus_cycles", "dsu_l3d_cache", "dsu_l3d_refill", "dsu_l3d_wb",
	"dsu_l3d_allocate",
};
#else
/* For long runs (speedtest1 size 400, about 20 s): BUS_CYCLES would pass 2^32, so it is replaced by
 * MEMORY_ERROR (0x1a, expected 0)
 */
static const unsigned int dsupmu_events[DSUPMU_N] = {0x19, 0x1a, 0x2b, 0x2a, 0x2c, 0x29};
static const char *const dsupmu_names[DSUPMU_N] = {
	"dsu_bus_access", "dsu_memory_error", "dsu_l3d_cache", "dsu_l3d_refill", "dsu_l3d_wb",
	"dsu_l3d_allocate",
};
#endif /* DSUPMU_LONG */

#define DSUPMU_RD(enc, v)	__asm__ __volatile__("mrs %0, " enc : "=r" (v))
#define DSUPMU_WR(enc, v)	__asm__ __volatile__("msr " enc ", %0; isb" :: "r" ((unsigned long)(v)))
#define DSU_PMCR	"S3_0_C15_C5_0"
#define DSU_PMCNTENSET	"S3_0_C15_C5_1"
#define DSU_PMCNTENCLR	"S3_0_C15_C5_2"
#define DSU_PMSELR	"S3_0_C15_C5_5"
#define DSU_PMCCNTR	"S3_0_C15_C6_0"
#define DSU_PMXEVTYPER	"S3_0_C15_C6_1"
#define DSU_PMXEVCNTR	"S3_0_C15_C6_2"

/* Assign the events and start the 6 counters and the cycle counter from 0 */
static inline void dsupmu_start(void)
{
	unsigned long pmcr;
	int i;

	DSUPMU_WR(DSU_PMCNTENCLR, 0xffffffffUL);
	for (i = 0; i < DSUPMU_N; i++) {
		DSUPMU_WR(DSU_PMSELR, i);
		DSUPMU_WR(DSU_PMXEVTYPER, dsupmu_events[i]);
	}
	DSUPMU_RD(DSU_PMCR, pmcr);
	DSUPMU_WR(DSU_PMCR, pmcr | 1 | 2 | 4);	/* E, reset the event counters, reset the cycle counter */
	DSUPMU_WR(DSU_PMCNTENSET, (1UL << 31) | 0x3f);
}

/* Stop and read */
static inline void dsupmu_stop(unsigned long cnt[DSUPMU_N], unsigned long *cycles)
{
	int i;

	DSUPMU_WR(DSU_PMCNTENCLR, 0xffffffffUL);
	DSUPMU_RD(DSU_PMCCNTR, *cycles);
	for (i = 0; i < DSUPMU_N; i++) {
		DSUPMU_WR(DSU_PMSELR, i);
		DSUPMU_RD(DSU_PMXEVCNTR, cnt[i]);
	}
}

#endif /* DSUPMU_H */
