/* SPDX-License-Identifier: BSD-3-Clause */
/* Interrupt numbers of the NVIC driver (nvic.c): external interrupts 0-31
 * of the MPS2 AN386 (exception numbers 16-47). They are fixed by the board;
 * the allocable range is the upper part of the 32 lines.
 */
#ifndef __UK_INTCTLR_NVIC_LIMITS_H__
#define __UK_INTCTLR_NVIC_LIMITS_H__

#define UK_INTCTLR_MAX_IRQ			32
#define UK_INTCTLR_FIRST_ALLOCABLE_IRQ		24
#define UK_INTCTLR_LAST_ALLOCABLE_IRQ		31
#define UK_INTCTLR_ALLOCABLE_IRQ_COUNT		\
	(UK_INTCTLR_LAST_ALLOCABLE_IRQ - UK_INTCTLR_FIRST_ALLOCABLE_IRQ + 1)

#endif /* __UK_INTCTLR_NVIC_LIMITS_H__ */
