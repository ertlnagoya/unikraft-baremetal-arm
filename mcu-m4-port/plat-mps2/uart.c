/* SPDX-License-Identifier: BSD-3-Clause */
/* CMSDK APB UART0 of the MPS2 as the Unikraft console (output only) */
#include <uk/config.h>
#include <uk/essentials.h>
#include <uk/console/driver.h>
#include <uk/boot/earlytab.h>
#include <uk/prio.h>
#include <mps2/mps2.h>

#define UART_DATA	(MPS2_UART0_BASE + 0x00)
#define UART_STATE	(MPS2_UART0_BASE + 0x04)
#define UART_CTRL	(MPS2_UART0_BASE + 0x08)
#define UART_BAUDDIV	(MPS2_UART0_BASE + 0x10)
#define STATE_TXFULL	(1 << 0)
#define CTRL_TXEN	(1 << 0)

static int uart_ready;

static void uart_setup(void)
{
	if (uart_ready)
		return;
	/* QEMU ignores the divisor but warns when it is below 16 */
	mps2_write32(UART_BAUDDIV, 16);
	mps2_write32(UART_CTRL, CTRL_TXEN);
	uart_ready = 1;
}

static void uart_putc_raw(char c)
{
	uart_setup();
	while (mps2_read32(UART_STATE) & STATE_TXFULL)
		;
	mps2_write32(UART_DATA, (unsigned char)c);
}

/* Raw output adds the carriage return itself; the console path does not,
 * because ukprint already sends "\r\n"
 */
void mps2_uart_putc(char c)
{
	if (c == '\n')
		uart_putc_raw('\r');
	uart_putc_raw(c);
}

void mps2_uart_puts(const char *s)
{
	while (*s)
		mps2_uart_putc(*s++);
}

void mps2_uart_puthex(__u32 v)
{
	int i;

	mps2_uart_puts("0x");
	for (i = 28; i >= 0; i -= 4)
		mps2_uart_putc("0123456789abcdef"[(v >> i) & 0xf]);
}

static __ssz uart_out(struct uk_console *dev __unused, const char *buf,
		      __sz len)
{
	__sz i;

	for (i = 0; i < len; i++)
		uart_putc_raw(buf[i]);
	return len;
}

static __ssz uart_in(struct uk_console *dev __unused, char *buf __unused,
		     __sz len __unused)
{
	return 0;
}

static const struct uk_console_ops uart_ops = {
	.out = uart_out,
	.in = uart_in,
	.emerg_out = uart_out,
};

static struct uk_console uart_dev;

static int uart_early_init(struct ukplat_bootinfo *bi __unused)
{
	uart_setup();
	uk_console_init(&uart_dev, "CMSDK-UART0", &uart_ops,
			UK_CONSOLE_FLAG_STDOUT | UK_CONSOLE_FLAG_STDIN,
			UK_CONSOLE_CLASS_UART);
	uk_console_register(&uart_dev);
	return 0;
}

UK_BOOT_EARLYTAB_ENTRY(uart_early_init, UK_PRIO_AFTER(UK_PRIO_EARLIEST));
