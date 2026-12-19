/* tick.h — a periodic interrupt that does nothing, for bare metal (ARM_NATIVE_BENCHMARK §4.4)
 *
 * Linux and KVM take timer interrupts all the time; bare-metal Unikraft takes none during a
 * measurement. tick_start(hz) arms the EL1 physical timer (CNTP, the non-secure physical timer
 * of the DT "arm,armv8-timer" node; Unikraft itself uses the virtual timer) to interrupt hz times
 * a second. The handler only re-arms the timer and counts (tick_count). Bare metal only: EL1 may
 * use the physical timer there (patch 01 sets CNTHCTL_EL2.EL1PCEN), while KVM traps it.
 */
#ifndef TICK_H
#define TICK_H

#include <uk/intctlr.h>
#include <uk/plat/common/bootinfo.h>
#include <libfdt.h>

static unsigned long tick_period;
static volatile unsigned long tick_count;

static int tick_handler(void *arg __unused)
{
	__asm__ __volatile__("msr cntp_tval_el0, %0" :: "r" (tick_period));
	tick_count++;
	return 1;
}

/* Returns 0 when armed */
static inline int tick_start(unsigned long hz)
{
	const void *dtb = (const void *)ukplat_bootinfo_get()->dtb;
	struct uk_intctlr_irq irq;
	unsigned long freq;
	int offs, rc;

	offs = fdt_node_offset_by_compatible(dtb, -1, "arm,armv8-timer");
	if (offs < 0)
		return offs;
	rc = uk_intctlr_irq_fdt_xlat(dtb, offs, 1, &irq);	/* 1: non-secure physical timer */
	if (rc < 0)
		return rc;
	uk_intctlr_irq_configure(&irq);
	rc = uk_intctlr_irq_register(irq.id, tick_handler, NULL);
	if (rc < 0)
		return rc;
	__asm__ __volatile__("mrs %0, cntfrq_el0" : "=r" (freq));
	tick_period = freq / hz;
	__asm__ __volatile__("msr cntp_tval_el0, %0; msr cntp_ctl_el0, %1; isb"
			     :: "r" (tick_period), "r" (1UL));
	return 0;
}

static inline void tick_stop(void)
{
	__asm__ __volatile__("msr cntp_ctl_el0, xzr; isb");
}

#endif /* TICK_H */
