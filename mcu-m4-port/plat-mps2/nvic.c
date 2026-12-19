/* SPDX-License-Identifier: BSD-3-Clause */
/* Armv7-M NVIC as a uk_intctlr driver.
 *
 * The vector table sends every external interrupt to _mps2_irq (start.S),
 * which passes the interrupt number (IPSR - 16) to mps2_irq_handle(); that
 * hands it to uk_intctlr_irq_handle() with the registered handlers. The
 * NVIC itself needs no acknowledgement: a level-triggered line is taken
 * again as long as the device keeps it asserted, so handlers clear the
 * cause in the device. All interrupts get the same priority (no nesting).
 */
#include <errno.h>
#include <uk/config.h>
#include <uk/essentials.h>
#include <uk/intctlr.h>
#include <uk/intctlr/limits.h>
#include <uk/lcpu.h>
#include <mps2/mps2.h>

#define NVIC_ISER(n)	(0xE000E100 + 4 * (n))	/* set enable */
#define NVIC_ICER(n)	(0xE000E180 + 4 * (n))	/* clear enable */
#define NVIC_ICPR(n)	(0xE000E280 + 4 * (n))	/* clear pending */
#define NVIC_IPR(n)	(0xE000E400 + (n))	/* priority, one byte each */
#define NVIC_PRIO	0x80	/* below the faults, above PendSV (0xff) */

static int nvic_configure_irq(struct uk_intctlr_irq *irq)
{
	if (irq->id >= UK_INTCTLR_MAX_IRQ)
		return -EINVAL;
	/* The NVIC has no trigger setting: lines from the board are levels */
	*(volatile __u8 *)NVIC_IPR(irq->id) = NVIC_PRIO;
	return 0;
}

static void nvic_mask_irq(unsigned int irq)
{
	mps2_write32(NVIC_ICER(irq / 32), 1U << (irq % 32));
	__asm__ __volatile__("dsb\n\tisb" : : : "memory");
}

static void nvic_unmask_irq(unsigned int irq)
{
	mps2_write32(NVIC_ISER(irq / 32), 1U << (irq % 32));
}

static struct uk_intctlr_driver_ops nvic_ops = {
	.configure_irq = nvic_configure_irq,
	.mask_irq = nvic_mask_irq,
	.unmask_irq = nvic_unmask_irq,
};

static struct uk_intctlr_desc nvic_desc = {
	.name = "nvic",
	.ops = &nvic_ops,
};

int uk_intctlr_probe(void)
{
	unsigned int i;

	for (i = 0; i < UK_INTCTLR_MAX_IRQ; i++) {
		nvic_mask_irq(i);
		*(volatile __u8 *)NVIC_IPR(i) = NVIC_PRIO;
	}
	mps2_write32(NVIC_ICPR(0), ~0U);
	return uk_intctlr_register(&nvic_desc);
}

/* Called by _mps2_irq (start.S) in handler mode */
void mps2_irq_handle(unsigned int irq)
{
	struct uk_pal_except_irq_ctx ctx = { .regs = __NULL, .irq = irq };

	uk_intctlr_irq_handle((struct uk_lcpu_except_irq_ctx *)&ctx);
}
