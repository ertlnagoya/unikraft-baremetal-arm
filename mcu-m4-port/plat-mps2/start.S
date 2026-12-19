/* SPDX-License-Identifier: BSD-3-Clause */
/* Vector table and reset entry for the MPS2 AN386 (Cortex-M4).
 *
 * The core fetches the initial MSP from word 0 and the reset vector from
 * word 1 of the table at VTOR (0 after reset). It starts in Thumb state,
 * privileged, on the main stack, with interrupts enabled (PRIMASK = 0).
 */
#include <uk/config.h>
#include <mps2/mps2.h>

#if CONFIG_MPS2_PREEMPT
#define PENDSV_VECTOR	_mps2_pendsv	/* pendsv.S */
#else
#define PENDSV_VECTOR	_mps2_fault
#endif
#if CONFIG_LIBUKINTCTLR
#define IRQ_VECTOR	_mps2_irq	/* NVIC lines, nvic.c */
#else
#define IRQ_VECTOR	_mps2_fault
#endif

	.syntax unified
	.thumb

	.section .vectors, "a"
	.align 7
	.globl _mps2_vectors
_mps2_vectors:
	.word	MPS2_BOOT_STACK_TOP	/* 0: initial MSP */
	.word	_mps2_reset		/* 1: reset */
	.word	_mps2_fault		/* 2: NMI */
	.word	_mps2_fault		/* 3: HardFault */
	.word	_mps2_fault		/* 4: MemManage */
	.word	_mps2_fault		/* 5: BusFault */
	.word	_mps2_fault		/* 6: UsageFault */
	.word	0, 0, 0, 0		/* 7-10: reserved */
	.word	_mps2_fault		/* 11: SVCall */
	.word	_mps2_fault		/* 12: DebugMonitor */
	.word	0			/* 13: reserved */
	.word	PENDSV_VECTOR		/* 14: PendSV */
	.word	_mps2_systick		/* 15: SysTick */
	.rept	32			/* 16-47: external interrupts */
	.word	IRQ_VECTOR
	.endr

	.text
	.globl _mps2_reset
	.type _mps2_reset, %function
	.thumb_func
_mps2_reset:
	/* Mask interrupts until Unikraft enables them (uk_lcpu_enable_irq) */
	cpsid	i

	/* Clear .bss (__bss_start to _end, both word aligned) */
	ldr	r0, =__bss_start
	ldr	r1, =_end
	movs	r2, #0
1:	cmp	r0, r1
	bhs	2f
	str	r2, [r0], #4
	b	1b
2:
	/* Usage, bus and memory management faults get their own exception
	 * numbers instead of escalating to HardFault
	 */
	ldr	r0, =SCB_SHCSR
	ldr	r1, [r0]
	orr	r1, r1, #(7 << 16)
	str	r1, [r0]

	bl	_mps2_entry
3:	wfi
	b	3b
	.size _mps2_reset, . - _mps2_reset

	/* Unexpected exceptions: pass the frame the core stacked (r0-r3, r12,
	 * lr, pc, xpsr) to the C handler, from MSP or PSP as EXC_RETURN says
	 */
	.globl _mps2_fault
	.type _mps2_fault, %function
	.thumb_func
_mps2_fault:
	tst	lr, #4
	ite	eq
	mrseq	r0, msp
	mrsne	r0, psp
	b	_mps2_fault_c
	.size _mps2_fault, . - _mps2_fault

#if CONFIG_LIBUKINTCTLR
	/* External interrupts: the NVIC line is the exception number - 16.
	 * EXC_RETURN in lr is kept and used to return (pop pc)
	 */
	.globl _mps2_irq
	.type _mps2_irq, %function
	.thumb_func
_mps2_irq:
	push	{r4, lr}
	mrs	r0, ipsr
	sub	r0, r0, #16
	bl	mps2_irq_handle
	pop	{r4, pc}
	.size _mps2_irq, . - _mps2_irq
#endif /* CONFIG_LIBUKINTCTLR */

	/* Thread pointer for TLS accesses. Armv7-M has no TPIDRURO, so GCC
	 * (-mtp=soft) calls this. AEABI: only r0 may be changed
	 */
	.globl __aeabi_read_tp
	.type __aeabi_read_tp, %function
	.thumb_func
__aeabi_read_tp:
	ldr	r0, =mps2_tlsp
	ldr	r0, [r0]
	bx	lr
	.size __aeabi_read_tp, . - __aeabi_read_tp
