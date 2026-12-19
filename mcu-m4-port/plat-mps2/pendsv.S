/* SPDX-License-Identifier: BSD-3-Clause */
/* Preemption on Armv7-M through PendSV (CONFIG_MPS2_PREEMPT).
 *
 * The scheduler is cooperative, so a thread is preempted by making it call
 * uk_sched_yield() itself: the PendSV handler stacks a second exception
 * frame whose PC is _mps2_preempt_tramp. On exception return the thread
 * continues in the trampoline, on its own stack, with the frame of the
 * interrupted code above it. The trampoline yields (an ordinary function
 * call, so r4-r11 are kept by the callee) and then restores r0-r3, r12, lr,
 * the flags and the PC from that frame.
 * Threads, exceptions and the kernel all run on MSP (privileged thread mode),
 * so the frame the core stacked is at MSP when the handler starts.
 */
	.syntax unified
	.thumb

#define XPSR_ALIGN	(1 << 9)	/* the core inserted a word to align SP */
#define XPSR_ICI_IT	0x0600fc00	/* IT/ICI state: do not resume elsewhere */
#define XPSR_T		(1 << 24)

	.text
	.globl _mps2_pendsv
	.type _mps2_pendsv, %function
	.thumb_func
_mps2_pendsv:
	mrs	r0, msp
	ldr	r1, [r0, #28]		/* stacked xPSR */
	ldr	r2, =XPSR_ICI_IT
	tst	r1, r2
	bne	1f			/* inside an IT block or LDM/STM: next tick */
	ldr	r2, =mps2_preempt_allowed
	ldr	r2, [r2]
	cbz	r2, 1f
	/* A new frame below the stacked one: only PC and xPSR matter */
	sub	r0, r0, #32
	ldr	r2, =_mps2_preempt_tramp
	str	r2, [r0, #24]
	mov	r2, #XPSR_T
	str	r2, [r0, #28]
	msr	msp, r0
1:	bx	lr
	.size _mps2_pendsv, . - _mps2_pendsv

	.globl _mps2_preempt_tramp
	.type _mps2_preempt_tramp, %function
	.thumb_func
_mps2_preempt_tramp:
	/* sp: the interrupted frame (r0-r3, r12, lr, pc, xpsr [, pad]) */
	bl	mps2_preempt_yield
	ldr	r0, [sp, #28]		/* xPSR */
	ldr	r1, [sp, #24]		/* PC */
	orr	r1, r1, #1
	tst	r0, #XPSR_ALIGN
	bne	2f
	str	r1, [sp, #28]		/* PC where pop {pc} finds it */
	msr	APSR_nzcvq, r0		/* flags; nothing below changes them */
	pop	{r0-r3, r12, lr}
	add	sp, sp, #4
	pop	{pc}
2:	str	r1, [sp, #32]		/* over the alignment word */
	msr	APSR_nzcvq, r0
	pop	{r0-r3, r12, lr}
	add	sp, sp, #8
	pop	{pc}
	.size _mps2_preempt_tramp, . - _mps2_preempt_tramp
