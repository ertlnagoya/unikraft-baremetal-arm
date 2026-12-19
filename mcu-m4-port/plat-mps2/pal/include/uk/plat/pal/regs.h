/* SPDX-License-Identifier: BSD-3-Clause */
/* MPS2 PAL: register snapshot of an Armv7-M core */
#ifndef __UK_PLAT_PAL_REGS_H__
#define __UK_PLAT_PAL_REGS_H__

#include <uk/arch/types.h>
#include <uk/essentials.h>

/* r0-r12, sp, lr, pc, xpsr, padding to a multiple of 16 bytes */
#define UK_PAL_ARM_REGS_OFFSETOF_R0	0x00
#define UK_PAL_ARM_REGS_OFFSETOF_R1	0x04
#define UK_PAL_ARM_REGS_OFFSETOF_R2	0x08
#define UK_PAL_ARM_REGS_OFFSETOF_R3	0x0c
#define UK_PAL_ARM_REGS_OFFSETOF_R4	0x10
#define UK_PAL_ARM_REGS_OFFSETOF_R5	0x14
#define UK_PAL_ARM_REGS_OFFSETOF_R6	0x18
#define UK_PAL_ARM_REGS_OFFSETOF_R7	0x1c
#define UK_PAL_ARM_REGS_OFFSETOF_R8	0x20
#define UK_PAL_ARM_REGS_OFFSETOF_R9	0x24
#define UK_PAL_ARM_REGS_OFFSETOF_R10	0x28
#define UK_PAL_ARM_REGS_OFFSETOF_R11	0x2c
#define UK_PAL_ARM_REGS_OFFSETOF_R12	0x30
#define UK_PAL_REGS_OFFSETOF_SP		0x34
#define UK_PAL_ARM_REGS_OFFSETOF_LR	0x38
#define UK_PAL_REGS_OFFSETOF_PC		0x3c
#define UK_PAL_ARM_REGS_OFFSETOF_XPSR	0x40
#define UK_PAL_REGS_SIZE		0x50

#if !__ASSEMBLY__
struct uk_pal_regs {
	__u32 r[13];
	__u32 sp;
	__u32 lr;
	__u32 pc;
	__u32 xpsr;
	__u32 pad[3];
};

__isr static inline
__u64 uk_pal_regs_get(const struct uk_pal_regs *regs, __sz offset)
{
	return *(const __u32 *)((const char *)regs + offset);
}

__isr static inline
void uk_pal_regs_set(struct uk_pal_regs *regs, __sz offset, __u64 val)
{
	*(__u32 *)((char *)regs + offset) = (__u32)val;
}
#endif /* !__ASSEMBLY__ */
#endif /* __UK_PLAT_PAL_REGS_H__ */
