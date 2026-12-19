/* SPDX-License-Identifier: BSD-3-Clause */
/* Time-slice preemption (CONFIG_MPS2_PREEMPT): SysTick pends PendSV every
 * CONFIG_MPS2_PREEMPT_SLICE_MS, and pendsv.S makes the running thread yield.
 *
 * Unikraft assumes cooperative threads: the allocators, lwIP and many
 * libraries keep shared state without locks, and are only safe because a
 * thread never loses the CPU in the middle of them. With preemption a thread
 * can lose it anywhere interrupts are enabled, so this is for experiments
 * with threads that only compute (app-rpihello's preemption test), not for
 * applications in general.
 */
#include <uk/config.h>
#include <uk/essentials.h>
#include <uk/init.h>
#include <uk/sched.h>
#include <mps2/mps2.h>

#define ICSR_PENDSVSET	(1U << 28)
#define SCB_SHPR3	0xE000ED20

/* Set once the scheduler runs; read by pendsv.S */
volatile unsigned long mps2_preempt_allowed;
static unsigned int slice_left;
unsigned long mps2_preempt_count;	/* yields forced by PendSV */

/* From the SysTick handler (time.c), every millisecond */
void mps2_preempt_tick(void)
{
	if (!mps2_preempt_allowed)
		return;
	if (--slice_left)
		return;
	slice_left = CONFIG_MPS2_PREEMPT_SLICE_MS;
	mps2_write32(SCB_ICSR, ICSR_PENDSVSET);
}

/* From _mps2_preempt_tramp, in thread mode on the preempted thread */
void mps2_preempt_yield(void)
{
	struct uk_thread *t = uk_thread_current();

	/* The idle thread is not in the run queue, and a thread that is
	 * blocking is already on its way into the scheduler
	 */
	if (!t || !uk_thread_is_runnable(t) ||
	    t == uk_sched_idle_thread(t->sched, 0))
		return;
	mps2_preempt_count++;
	uk_sched_yield();
}

static int mps2_preempt_init(struct uk_init_ctx *ictx __unused)
{
	/* PendSV at the lowest priority: it only runs when no other
	 * exception is active, so it always returns to thread mode
	 */
	mps2_write32(SCB_SHPR3, mps2_read32(SCB_SHPR3) | (0xffU << 16));
	slice_left = CONFIG_MPS2_PREEMPT_SLICE_MS;
	mps2_preempt_allowed = 1;
	return 0;
}
uk_late_initcall(mps2_preempt_init, 0x0);
