/* SPDX-License-Identifier: BSD-3-Clause */
/* Report unexpected exceptions on UART0 and stop */
#include <uk/config.h>
#include <uk/essentials.h>
#include <mps2/mps2.h>

void _mps2_fault_c(__u32 *frame)
{
	__u32 ipsr;

	__asm__ volatile("mrs %0, ipsr" : "=r"(ipsr));

	mps2_uart_puts("\nmps2: unexpected exception ");
	mps2_uart_puthex(ipsr & 0x1ff);
	mps2_uart_puts("\n  CFSR=");
	mps2_uart_puthex(mps2_read32(SCB_CFSR));
	mps2_uart_puts(" HFSR=");
	mps2_uart_puthex(mps2_read32(SCB_HFSR));
	mps2_uart_puts(" MMFAR=");
	mps2_uart_puthex(mps2_read32(SCB_MMFAR));
	mps2_uart_puts(" BFAR=");
	mps2_uart_puthex(mps2_read32(SCB_BFAR));
	mps2_uart_puts("\n  pc=");
	mps2_uart_puthex(frame[6]);
	mps2_uart_puts(" lr=");
	mps2_uart_puthex(frame[5]);
	mps2_uart_puts(" xpsr=");
	mps2_uart_puthex(frame[7]);
	mps2_uart_puts(" sp=");
	mps2_uart_puthex((__u32)frame + 32);
	mps2_uart_puts("\n  r0=");
	mps2_uart_puthex(frame[0]);
	mps2_uart_puts(" r1=");
	mps2_uart_puthex(frame[1]);
	mps2_uart_puts(" r2=");
	mps2_uart_puthex(frame[2]);
	mps2_uart_puts(" r3=");
	mps2_uart_puthex(frame[3]);
	mps2_uart_puts("\n");
	mps2_exit(255);
}
