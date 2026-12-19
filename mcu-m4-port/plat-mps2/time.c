/* SPDX-License-Identifier: BSD-3-Clause */
/* Platform time on the Armv7-M SysTick: a 1 ms tick counted in software */
#include <uk/config.h>
#include <uk/essentials.h>
#include <uk/plat/time.h>
#include <uk/arch/time.h>
#include <mps2/mps2.h>

#define TICK_HZ		1000
#define CSR_ENABLE	(1 << 0)
#define CSR_TICKINT	(1 << 1)
#define CSR_CLKSOURCE	(1 << 2)	/* processor clock */

static volatile __u32 ticks_lo, ticks_hi;

#if CONFIG_MPS2_PREEMPT
void mps2_preempt_tick(void);
#endif /* CONFIG_MPS2_PREEMPT */

void _mps2_systick(void)
{
	if (++ticks_lo == 0)
		ticks_hi++;
#if CONFIG_MPS2_PREEMPT
	mps2_preempt_tick();
#endif /* CONFIG_MPS2_PREEMPT */
}

/* Set by uk_intctlr_irq_handle() for any interrupt but the timer's, so that
 * a sleeping scheduler wakes up for the work the interrupt brought
 */
unsigned long sched_have_pending_events;

/* SysTick is an exception of the core, not an NVIC line */
__u32 ukplat_time_get_irq(void)
{
	return ~0U;
}

void ukplat_time_init(void)
{
	mps2_write32(SYST_RVR, CONFIG_MPS2_SYSCLK_HZ / TICK_HZ - 1);
	mps2_write32(SYST_CVR, 0);
	mps2_write32(SYST_CSR, CSR_ENABLE | CSR_TICKINT | CSR_CLKSOURCE);
}

__nsec ukplat_monotonic_clock(void)
{
	__u32 hi, lo, cvr, rvr;

	/* Not started yet (before ukplat_time_init) */
	if (!(mps2_read32(SYST_CSR) & CSR_ENABLE))
		return 0;

	rvr = mps2_read32(SYST_RVR) + 1;
	do {
		hi = ticks_hi;
		lo = ticks_lo;
		cvr = mps2_read32(SYST_CVR);
	} while (lo != ticks_lo || hi != ticks_hi);

	/* SysTick counts down from RVR; the elapsed part of the current tick */
	return ((((__u64)hi << 32) | lo) * (UKARCH_NSEC_PER_SEC / TICK_HZ))
	       + (__u64)(rvr - cvr) * (UKARCH_NSEC_PER_SEC / TICK_HZ) / rvr;
}

__nsec ukplat_wall_clock(void)
{
	return ukplat_monotonic_clock();
}

/* Sleep until the monotonic clock reaches `until`, or until an interrupt
 * brings work (sched_have_pending_events). Called with interrupts disabled
 * by the scheduler; the SysTick interrupt wakes the core every tick.
 * With preemption, BASEPRI keeps PendSV (the lowest priority) out of this
 * window: the scheduler itself must not be made to yield
 */
/* Time spent in WFI, for comparing polling with interrupts (read with a
 * debugger, or by an application through this symbol)
 */
__u64 mps2_idle_ns;

void time_block_until(__snsec until)
{
	__nsec t0 = ukplat_monotonic_clock();

	while ((__snsec)ukplat_monotonic_clock() < until) {
#if CONFIG_MPS2_PREEMPT
		__asm__ __volatile__("msr basepri, %0" : : "r"(0xf0) : "memory");
#endif /* CONFIG_MPS2_PREEMPT */
		__asm__ __volatile__("cpsie i\n"
				     "wfi\n"
				     "cpsid i" : : : "memory");
#if CONFIG_MPS2_PREEMPT
		__asm__ __volatile__("msr basepri, %0" : : "r"(0) : "memory");
#endif /* CONFIG_MPS2_PREEMPT */
		if (__atomic_exchange_n(&sched_have_pending_events, 0,
					__ATOMIC_SEQ_CST))
			break;
	}
	mps2_idle_ns += ukplat_monotonic_clock() - t0;
}
