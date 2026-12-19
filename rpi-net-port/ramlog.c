/* ramlog.c — also copy Unikraft output (ukconsole) to RAM, to be read from Linux after reboot (P4, for diagnosis)
 *
 * CONFIG_APPRPINET_RAMLOG. Bare metal (KVM_VMM_RPI) only. Even without a UART, the boot log and UK_CRASH
 * messages can be read. Wraps the console 0 (PL011) operations and writes the same thing that goes to the UART to RAM as well
 * (posix-tty stdout and stderr go only to console 0, so registering as a separate console would lose the application's
 * output). If there is no console at all, registers itself. Location: 128 KiB starting 256 KiB after the result table (ukresult.h, 0x1fff00000)
 * (pi5 uses mem=8176M, which excludes this range from Linux). At the start a magic mark and the amount written, followed by the characters.
 * When full, stops writing (the first 128 KiB remain). Each write is flushed from the cache to RAM, so
 * it survives a reset. Read with ../rpi-baremetal-port/pi-ramlog.py
 */
#include <uk/console.h>
#include <uk/console/driver.h>
#include <uk/init.h>

#define RAMLOG_ADDR	(0x1fff00000UL + 0x40000UL)
#define RAMLOG_SIZE	0x20000UL
#define RAMLOG_MAGIC	0x31474f4c4d4152UL	/* "RAMLOG1" */

struct ramlog {
	unsigned long magic;
	unsigned long len;
	char data[];
};

static volatile struct ramlog *const rl = (volatile struct ramlog *)RAMLOG_ADDR;
#define RAMLOG_MAX	(RAMLOG_SIZE - sizeof(struct ramlog))

static void ramlog_flush(unsigned long from, unsigned long to)
{
	unsigned long a;

	for (a = from & ~63UL; a < to; a += 64)
		__asm__ __volatile__("dc civac, %0" :: "r" (a) : "memory");
	__asm__ __volatile__("dsb sy" ::: "memory");
}

static void ramlog_write(const char *buf, __sz len)
{
	unsigned long n = rl->len, i;

	for (i = 0; i < len && n < RAMLOG_MAX; i++)
		rl->data[n++] = buf[i];
	rl->len = n;
	ramlog_flush((unsigned long)&rl->data[n - i], (unsigned long)&rl->data[n]);
	ramlog_flush((unsigned long)rl, (unsigned long)rl + 16);
}

static __ssz ramlog_out(struct uk_console *dev __unused, const char *buf, __sz len)
{
	ramlog_write(buf, len);
	return len;
}

static const struct uk_console_ops ramlog_ops = {
	.out = ramlog_out,
	.emerg_out = ramlog_out,
};

static struct uk_console ramlog_dev;

/* Wrap console 0: after the original operation, also write to RAM */
static const struct uk_console_ops *cons0_ops;

static __ssz wrap_out(struct uk_console *dev, const char *buf, __sz len)
{
	__ssz rc = cons0_ops->out ? cons0_ops->out(dev, buf, len) : (__ssz)len;

	ramlog_write(buf, len);
	return rc;
}

static __ssz wrap_emerg_out(struct uk_console *dev, const char *buf, __sz len)
{
	__ssz rc = cons0_ops->emerg_out ? cons0_ops->emerg_out(dev, buf, len) : (__ssz)len;

	ramlog_write(buf, len);
	return rc;
}

static struct uk_console_ops wrap_ops;

static int ramlog_init(struct uk_init_ctx *ictx __unused)
{
	rl->magic = RAMLOG_MAGIC;
	rl->len = 0;
	ramlog_flush((unsigned long)rl, (unsigned long)rl + 16);
	if (uk_console_count() > 0) {
		struct uk_console *c0 = uk_console_get(0);

		cons0_ops = c0->ops;
		wrap_ops = *cons0_ops;
		wrap_ops.out = wrap_out;
		wrap_ops.emerg_out = wrap_emerg_out;
		c0->ops = &wrap_ops;
		return 0;
	}
	uk_console_init(&ramlog_dev, "ramlog", &ramlog_ops,
			UK_CONSOLE_FLAG_STDOUT | UK_CONSOLE_FLAG_EMERG_STDOUT, UK_CONSOLE_CLASS_NONE);
	uk_console_register(&ramlog_dev);
	return 0;
}

uk_plat_initcall_prio(ramlog_init, 0, UK_PRIO_EARLIEST);
