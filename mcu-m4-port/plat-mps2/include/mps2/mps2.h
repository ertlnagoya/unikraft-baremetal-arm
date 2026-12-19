/* SPDX-License-Identifier: BSD-3-Clause */
/* Memory map of the MPS2 AN386 image as emulated by QEMU (-M mps2-an386) */
#ifndef __MPS2_MPS2_H__
#define __MPS2_MPS2_H__

/* SSRAM1, 4 MiB: the image (vector table, code, data, bss) */
#define MPS2_SSRAM1_BASE	0x00000000
#define MPS2_SSRAM1_SIZE	0x00400000
/* SSRAM2/3, 4 MiB: boot stack at the top, the rest is free memory */
#define MPS2_SSRAM23_BASE	0x20000000
#define MPS2_SSRAM23_SIZE	0x00400000
#define MPS2_BOOT_STACK_SIZE	0x00010000
#define MPS2_BOOT_STACK_TOP	(MPS2_SSRAM23_BASE + MPS2_SSRAM23_SIZE)

/* PSRAM, 16 MiB: free memory (CONFIG_MPS2_PSRAM) */
#define MPS2_PSRAM_BASE		0x21000000
#define MPS2_PSRAM_SIZE		0x01000000

/* CMSDK APB UART0 */
#define MPS2_UART0_BASE		0x40004000

/* System control block and SysTick (Armv7-M architecture) */
#define SCB_ICSR		0xE000ED04
#define SCB_VTOR		0xE000ED08
#define SCB_AIRCR		0xE000ED0C
#define SCB_SHCSR		0xE000ED24
#define SCB_CFSR		0xE000ED28
#define SCB_HFSR		0xE000ED2C
#define SCB_MMFAR		0xE000ED34
#define SCB_BFAR		0xE000ED38
#define SYST_CSR		0xE000E010
#define SYST_RVR		0xE000E014
#define SYST_CVR		0xE000E018

#ifndef __ASSEMBLY__
#include <uk/arch/types.h>

static inline __u32 mps2_read32(__uptr a)
{
	return *(volatile __u32 *)a;
}

static inline void mps2_write32(__uptr a, __u32 v)
{
	*(volatile __u32 *)a = v;
}

/* Raw output to UART0, usable before the console is registered and in faults */
void mps2_uart_putc(char c);
void mps2_uart_puts(const char *s);
void mps2_uart_puthex(__u32 v);

void __noreturn mps2_exit(int code);
#endif /* !__ASSEMBLY__ */

#endif /* __MPS2_MPS2_H__ */
