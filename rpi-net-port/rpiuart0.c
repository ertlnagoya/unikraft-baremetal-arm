/* rpiuart0.c — also send Unikraft output (ukconsole) to UART0 (RP1 PL011) on 40-pin GPIO 14/15 (P4)
 *
 * CONFIG_APPRPINET_UART0. Bare metal (KVM_VMM_RPI) only. tryboot.txt needs pciex4_reset=0 (RP1 is
 * visible in the firmware outbound window 0x1c00000000; same as rp1gem.c). Does nothing if the PCIe link is down.
 *
 * Like ramlog.c, wraps the console 0 (debug UART PL011) operations and writes the same thing to UART0 too
 * (because posix-tty stdout and stderr go only to console 0). If there is no console at all, registers itself.
 * On UART0, \r is added before \n for readability in a terminal. Each write waits until fully sent (so output right before
 * reboot is not cut off. While waiting, console 0 also keeps sending). RX (input from UART0) is not used.
 *
 * Settings match the values read under Linux (enable_uart=1, dtparam=uart0_console) (2026-10-25):
 *  - GPIO 14/15 CTRL 0x84 (FUNCSEL 4 = UART0), pads 0x52 (TX), 0x5a (RX, pull-up)
 *  - UART0 IBRD 27, FBRD 8 (115200 with a 50 MHz clock), LCR_H 0x70 (8N1, FIFO)
 *  - The UART clock (RP1 clocks) has the same value as left by the firmware and as under Linux, so it need not be enabled
 *    (only the Ethernet clock differs. Compared with ../rpi-baremetal-port/evidence/rp1-regs-baremetal-20261024-1930.txt)
 */
#include <stdio.h>
#include <uk/arch/types.h>
#include <uk/console.h>
#include <uk/console/driver.h>
#include <uk/init.h>
#include <uk/print.h>

#define PCIE_RC_BASE	0x1000120000UL	/* BCM2712 PCIe RC (RP1 side) */
#define RC_STATUS	0x4068		/* bit 4 PHY link, bit 5 data link */
#define RP1_BASE	0x1c00000000UL	/* firmware outbound window */
#define RP1_CHIP_ID	0x20001927

#define RP1_UART0	0x30000
#define RP1_IO_BANK0	0xd0000		/* GPIO 0-27: STATUS and CTRL per pin */
#define RP1_PADS_BANK0	0xf0000

#define UART_DR		0x00
#define UART_FR		0x18
#define UART_FR_TXFF	(1U << 5)
#define UART_FR_BUSY	(1U << 3)
#define UART_IBRD	0x24
#define UART_FBRD	0x28
#define UART_LCRH	0x2c
#define UART_CR		0x30
#define UART_IMSC	0x38
#define UART_ICR	0x44

static volatile __u32 *const rp1 = (volatile __u32 *)RP1_BASE;
static volatile __u32 *const pcie_rc = (volatile __u32 *)PCIE_RC_BASE;

static inline __u32 rp1_rd(unsigned long off)
{
	return rp1[off / 4];
}

static inline void rp1_wr(unsigned long off, __u32 v)
{
	rp1[off / 4] = v;
}

static void uart0_putc(char c)
{
	while (rp1_rd(RP1_UART0 + UART_FR) & UART_FR_TXFF)
		;
	rp1_wr(RP1_UART0 + UART_DR, (__u8)c);
}

static void uart0_write(const char *buf, __sz len)
{
	__sz i;

	for (i = 0; i < len; i++) {
		if (buf[i] == '\n')
			uart0_putc('\r');
		uart0_putc(buf[i]);
	}
	/* wait until fully sent. Otherwise what remains in the FIFO is lost by the reboot (PSCI) right after */
	while (rp1_rd(RP1_UART0 + UART_FR) & UART_FR_BUSY)
		;
}

static void uart0_setup(void)
{
	int pin;

	/* GPIO 14 (TXD0) and 15 (RXD0) to UART0. Pads use the values under Linux */
	for (pin = 14; pin <= 15; pin++)
		rp1_wr(RP1_IO_BANK0 + 8 * pin + 4, 0x84);
	rp1_wr(RP1_PADS_BANK0 + 4 + 4 * 14, 0x52);
	rp1_wr(RP1_PADS_BANK0 + 4 + 4 * 15, 0x5a);

	/* PL011: disable, then write baud rate -> LCR_H in that order (IBRD and FBRD take effect when LCR_H is written) */
	rp1_wr(RP1_UART0 + UART_CR, 0);
	while (rp1_rd(RP1_UART0 + UART_FR) & UART_FR_BUSY)
		;
	rp1_wr(RP1_UART0 + UART_IBRD, 27);
	rp1_wr(RP1_UART0 + UART_FBRD, 8);
	rp1_wr(RP1_UART0 + UART_LCRH, 0x70);
	rp1_wr(RP1_UART0 + UART_IMSC, 0);
	rp1_wr(RP1_UART0 + UART_ICR, 0x7ff);
	rp1_wr(RP1_UART0 + UART_CR, 0x301);	/* UARTEN, TXE, RXE */
}

static __ssz uart0_out(struct uk_console *dev __unused, const char *buf, __sz len)
{
	uart0_write(buf, len);
	return len;
}

static const struct uk_console_ops uart0_ops = {
	.out = uart0_out,
	.emerg_out = uart0_out,
};

static struct uk_console uart0_dev;

/* Wrap console 0: after the original operation, also write to UART0 */
static const struct uk_console_ops *cons0_ops;

static __ssz wrap_out(struct uk_console *dev, const char *buf, __sz len)
{
	__ssz rc = cons0_ops->out ? cons0_ops->out(dev, buf, len) : (__ssz)len;

	uart0_write(buf, len);
	return rc;
}

static __ssz wrap_emerg_out(struct uk_console *dev, const char *buf, __sz len)
{
	__ssz rc = cons0_ops->emerg_out ? cons0_ops->emerg_out(dev, buf, len) : (__ssz)len;

	uart0_write(buf, len);
	return rc;
}

static struct uk_console_ops wrap_ops;

static int rpiuart0_init(struct uk_init_ctx *ictx __unused)
{
	static const char hello[] = "rpiuart0: Unikraft console on GPIO 14/15 (RP1 UART0)\n";

	if ((pcie_rc[RC_STATUS / 4] & 0x30) != 0x30 || rp1_rd(0) != RP1_CHIP_ID) {
		uk_pr_warn("rpiuart0: RP1 not reachable (pciex4_reset=0?); not using UART0\n");
		return 0;
	}
	uart0_setup();
	if (uk_console_count() > 0) {
		struct uk_console *c0 = uk_console_get(0);

		cons0_ops = c0->ops;
		wrap_ops = *cons0_ops;
		wrap_ops.out = wrap_out;
		wrap_ops.emerg_out = wrap_emerg_out;
		c0->ops = &wrap_ops;
	} else {
		uk_console_init(&uart0_dev, "rp1-uart0", &uart0_ops,
				UK_CONSOLE_FLAG_STDOUT | UK_CONSOLE_FLAG_EMERG_STDOUT,
				UK_CONSOLE_CLASS_NONE);
		uk_console_register(&uart0_dev);
	}
	uart0_write(hello, sizeof(hello) - 1);
	/* generic counter now (CNTVOFF_EL2 is 0, so this is the physical count), to split the boot into stages (ARM_NATIVE_BENCHMARK §2.1) */
	{
		unsigned long cnt, frq;
		char line[80];
		int n;

		__asm__ __volatile__("isb; mrs %0, cntvct_el0; mrs %1, cntfrq_el0" : "=r" (cnt), "=r" (frq));
		n = snprintf(line, sizeof(line), "rpiuart0: counter %lu at %lu Hz\n", cnt, frq);
		if (n > 0)
			uart0_write(line, n < (int)sizeof(line) ? n : (int)sizeof(line) - 1);
	}
	return 0;
}

uk_plat_initcall_prio(rpiuart0_init, 0, UK_PRIO_EARLIEST);
