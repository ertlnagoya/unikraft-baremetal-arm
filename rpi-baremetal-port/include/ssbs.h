/* ssbs.h — disable the Speculative Store Bypass mitigation (PSTATE.SSBS = 1). For experiments
 *
 * KVM starts the vCPU PSTATE without SSBS (Linux arch/arm64/kvm/reset.c), and on bare metal too
 * patch 01 drops from EL2 to EL1 with SPSR_EL2 = 0x3c5 (SSBS = 0). Unikraft sets neither PSTATE.SSBS
 * nor SCTLR_EL1.DSSBS, so in both cases everything runs with the mitigation (Spectre v4 mitigation on).
 * Normal Linux processes run without the mitigation (SSBS = 1). First seen with SQLite under KVM (2026-10-21);
 * here the setting is usable on bare metal as well.
 *
 * Set SCTLR_EL1.DSSBS (SSBS becomes 1 on exception entry to EL1), set SPSR_EL1.SSBS and
 * ERET to itself (the current PSTATE.SSBS becomes 1). FEAT_SSBS on Cortex-A76 is at the level of PSTATE.SSBS and
 * MSR immediate; MRS SSBS (FEAT_SSBS2) is an undefined instruction, so it is not used.
 * Returns ID_AA64PFR1_EL1.SSBS (does nothing if 0)
 */
#ifndef SSBS_H
#define SSBS_H

#define SSBS_SCTLR_DSSBS	(1UL << 44)
#define SSBS_SPSR_SSBS		(1UL << 12)

static inline unsigned long ssbs_enable(void)
{
	unsigned long sctlr, tmp, pfr1;

	__asm__ __volatile__("mrs %0, id_aa64pfr1_el1" : "=r"(pfr1));
	if (!((pfr1 >> 4) & 0xf))
		return 0;
	__asm__ __volatile__("mrs %0, sctlr_el1" : "=r"(sctlr));
	sctlr |= SSBS_SCTLR_DSSBS;
	__asm__ __volatile__("msr sctlr_el1, %0\n\tisb" : : "r"(sctlr) : "memory");
	__asm__ __volatile__(
		"mrs	%0, daif\n\t"
		"msr	daifset, #0xf\n\t"
		"orr	%0, %0, %1\n\t"		/* SPSR.SSBS */
		"orr	%0, %0, #0x4\n\t"	/* EL1h = 0b0101 */
		"orr	%0, %0, #0x1\n\t"
		"msr	spsr_el1, %0\n\t"
		"adr	%0, 1f\n\t"
		"msr	elr_el1, %0\n\t"
		"eret\n"
		"1:"
		: "=&r"(tmp) : "r"(SSBS_SPSR_SSBS) : "memory", "cc");
	return (pfr1 >> 4) & 0xf;
}

#endif /* SSBS_H */
