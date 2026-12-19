/* SPDX-License-Identifier: BSD-3-Clause */
/* MPS2 PAL: exceptions and interrupt masking on Armv7-M (PRIMASK) */
#ifndef __UK_PLAT_PAL_EXCEPT_H__
#define __UK_PLAT_PAL_EXCEPT_H__

#include <uk/arch/types.h>
#include <uk/essentials.h>
#include <uk/plat/pal/regs.h>

#define UK_PAL_EXCEPT_EVENT_DEBUG		0
#define UK_PAL_EXCEPT_EVENT_ERR_INVALID_OP	1
#define UK_PAL_EXCEPT_EVENT_ERR_PAGE_FAULT	2
#define UK_PAL_EXCEPT_EVENT_ERR_BUS_ERROR	3
#define UK_PAL_EXCEPT_EVENT_ERR_MATH		4
#define UK_PAL_EXCEPT_EVENT_ERR_SECURITY	5
#define UK_PAL_EXCEPT_EVENT_SYSCALL		6
#define UK_PAL_EXCEPT_EVENT_IRQ			7
#define UK_PAL_EXCEPT_EVENT_UNHANDLED		8

#if !__ASSEMBLY__
struct uk_pal_except_err_ctx {
	const char *str;
	int handler_err;
	struct uk_pal_regs *regs;
	__u64 fault_addr;
};

struct uk_pal_except_irq_ctx {
	struct uk_pal_regs *regs;
	__u32 irq;
};

__isr static inline const char *
uk_pal_except_err_ctx_get_str(const struct uk_pal_except_err_ctx *ctx)
{
	return ctx->str;
}

__isr static inline void
uk_pal_except_err_ctx_set_str(struct uk_pal_except_err_ctx *ctx,
			      const char *str)
{
	ctx->str = str;
}

__isr static inline int
uk_pal_except_err_ctx_get_handler_err(const struct uk_pal_except_err_ctx *ctx)
{
	return ctx->handler_err;
}

__isr static inline void
uk_pal_except_err_ctx_set_handler_err(struct uk_pal_except_err_ctx *ctx,
				      int handler_err)
{
	ctx->handler_err = handler_err;
}

__isr static inline struct uk_pal_regs *
uk_pal_except_err_ctx_get_regs(const struct uk_pal_except_err_ctx *ctx)
{
	return ctx->regs;
}

__isr static inline void
uk_pal_except_err_ctx_set_regs(struct uk_pal_except_err_ctx *ctx,
			       struct uk_pal_regs *regs)
{
	ctx->regs = regs;
}

__isr static inline __u64
uk_pal_except_err_ctx_get_fault_addr(const struct uk_pal_except_err_ctx *ctx)
{
	return ctx->fault_addr;
}

__isr static inline void
uk_pal_except_err_ctx_set_fault_addr(struct uk_pal_except_err_ctx *ctx,
				     __u64 fault_addr)
{
	ctx->fault_addr = fault_addr;
}

__isr static inline struct uk_pal_regs *
uk_pal_except_irq_ctx_get_regs(const struct uk_pal_except_irq_ctx *ctx)
{
	return ctx->regs;
}

__isr static inline void
uk_pal_except_irq_ctx_set_regs(struct uk_pal_except_irq_ctx *ctx,
			       struct uk_pal_regs *regs)
{
	ctx->regs = regs;
}

__isr static inline __u64
uk_pal_except_irq_ctx_get_irq(const struct uk_pal_except_irq_ctx *ctx)
{
	return ctx->irq;
}

__isr static inline void
uk_pal_except_irq_ctx_set_irq(struct uk_pal_except_irq_ctx *ctx, __u32 irq)
{
	ctx->irq = irq;
}

__isr static inline void uk_pal_enable_irq(void)
{
	__asm__ __volatile__("cpsie i" : : : "memory");
}

__isr static inline void uk_pal_disable_irq(void)
{
	__asm__ __volatile__("cpsid i" : : : "memory");
}

__isr static inline unsigned long uk_pal_save_irqf(void)
{
	unsigned long primask;

	__asm__ __volatile__("mrs %0, primask\n"
			     "cpsid i" : "=r"(primask) : : "memory");
	return primask;
}

__isr static inline void uk_pal_restore_irqf(unsigned long flags)
{
	__asm__ __volatile__("msr primask, %0" : : "r"(flags) : "memory");
}

__isr static inline int uk_pal_irqs_disabled(void)
{
	unsigned long primask;

	__asm__ __volatile__("mrs %0, primask" : "=r"(primask));
	return primask & 1;
}

static inline void uk_pal_irqs_handle_pending(void)
{
	/* Pending interrupts are taken by the core as soon as PRIMASK is
	 * cleared; nothing to replay in software
	 */
}

__isr static inline __uptr uk_pal_except_get_except_stack_base(void)
{
	/* Exceptions run on the main stack (MSP), which is the boot stack */
	return 0;
}

__isr static inline void uk_pal_except_push_nested(void)
{
}

__isr static inline void uk_pal_except_pop_nested(void)
{
}

__isr static inline int uk_pal_except_init(void)
{
	return 0;
}
#endif /* !__ASSEMBLY__ */
#endif /* __UK_PLAT_PAL_EXCEPT_H__ */
