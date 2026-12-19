/* cpuhz.h — measure the actual CPU frequency from the ratio of the PMU cycle counter to the generic timer
 *
 * On bare metal there is no cpufreq, and it runs at the frequency left by the firmware. Used to check
 * whether the frequency matches Linux (governor performance). When dropping from EL2,
 * the PMU is handed to EL1 (el2.S). On virtual machines, if KVM exposes a virtual PMU
 * it can be measured the same way; if not, 0 is returned. The virtual PMU counts only while the guest
 * is running, so the result is smaller by the time spent in the host.
 */
#ifndef CPUHZ_H
#define CPUHZ_H

static inline unsigned long cpuhz_measure(unsigned long ms)
{
	unsigned long dfr0, frq, c0, c1, t0, t1, end;

	__asm__ __volatile__("mrs %0, id_aa64dfr0_el1" : "=r" (dfr0));
	if (((dfr0 >> 8) & 0xf) == 0 || ((dfr0 >> 8) & 0xf) == 0xf)
		return 0;	/* no PMU, or implementation defined */

	/* PMCR_EL0: E (enable), C (reset cycle counter to 0), LC (64-bit) */
	__asm__ __volatile__("msr pmcr_el0, %0" :: "r" ((1UL << 0) | (1UL << 2) | (1UL << 6)));
	__asm__ __volatile__("msr pmccfiltr_el0, xzr");		/* count both EL0 and EL1 */
	__asm__ __volatile__("msr pmcntenset_el0, %0" :: "r" (1UL << 31));
	__asm__ __volatile__("isb");

	__asm__ __volatile__("mrs %0, cntfrq_el0" : "=r" (frq));
	__asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r" (t0));
	__asm__ __volatile__("isb; mrs %0, pmccntr_el0" : "=r" (c0));
	end = t0 + frq * ms / 1000;
	do {
		__asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r" (t1));
	} while (t1 < end);
	__asm__ __volatile__("isb; mrs %0, pmccntr_el0" : "=r" (c1));

	if (c1 <= c0)
		return 0;
	return (c1 - c0) * frq / (t1 - t0);
}

#endif /* CPUHZ_H */
