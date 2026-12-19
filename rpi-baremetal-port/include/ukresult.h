/* ukresult.h — a place to leave results on UART-less bare metal, to be read after reboot
 *
 * Writes a "key and value" table at a fixed RAM address (UKRESULT_ADDR), cleans the data cache,
 * and then reboots. The Linux that comes back reads it via /dev/mem (pi-result.py).
 * The address is inside the top region (0x1ff400000-8 GiB) freed by passing mem=8176M to Linux on pi5.
 * On virtual machines the address is outside guest RAM, so it is not used (enabled only for real hardware via Kconfig).
 *
 * The initial page table maps RAM with virtual address = physical address, so it can be written directly.
 *
 * Note: this address is not reserved on the Unikraft side (it lies in the allocator's free region).
 * It may overlap measurement buffers, so call ukresult_begin() and later only after the measurement is done.
 */
#ifndef UKRESULT_H
#define UKRESULT_H

#include <string.h>

#define UKRESULT_ADDR		0x1fff00000UL
#define UKRESULT_MAGIC		0x544c555345524b55UL	/* "UKRESULT" */
#define UKRESULT_MAX		96

struct ukresult_item {
	char key[24];
	unsigned long value;
};

struct ukresult {
	unsigned long magic;		/* written last */
	unsigned long count;
	struct ukresult_item item[UKRESULT_MAX];
};

#define ukresult_area()	((volatile struct ukresult *)UKRESULT_ADDR)

/* Start writing: clear the marker and empty the table */
static inline void ukresult_begin(void)
{
	ukresult_area()->magic = 0;
	ukresult_area()->count = 0;
}

static inline void ukresult_put(const char *key, unsigned long value)
{
	volatile struct ukresult *r = ukresult_area();
	unsigned long n = r->count;

	if (n >= UKRESULT_MAX)
		return;
	strncpy((char *)r->item[n].key, key, sizeof(r->item[n].key) - 1);
	r->item[n].key[sizeof(r->item[n].key) - 1] = '\0';
	r->item[n].value = value;
	r->count = n + 1;
}

/* Write the marker and clean the table from the data cache to RAM. Call just before reboot */
static inline void ukresult_commit(void)
{
	unsigned long p, end = UKRESULT_ADDR + sizeof(struct ukresult);

	__asm__ __volatile__("dmb ish" ::: "memory");
	ukresult_area()->magic = UKRESULT_MAGIC;
	for (p = UKRESULT_ADDR & ~63UL; p < end; p += 64)
		__asm__ __volatile__("dc civac, %0" :: "r" (p) : "memory");
	__asm__ __volatile__("dsb sy" ::: "memory");
}

/* A place for amounts that do not fit in the key-value table, such as register copies (2026-10-24, P4). 64 KiB after the result table
 * it places the marker, the count, and a sequence of (address << 32 | value). Read by pi-dump.py
 */
#define UKDUMP_ADDR		(UKRESULT_ADDR + 0x10000UL)
#define UKDUMP_MAGIC		0x31304d5550444b55UL	/* "UKDUMP01" */
#define UKDUMP_MAX		8192

#define ukdump_area()	((volatile unsigned long *)UKDUMP_ADDR)

static inline void ukdump_begin(void)
{
	ukdump_area()[0] = 0;
	ukdump_area()[1] = 0;
}

static inline void ukdump_put(unsigned long addr, unsigned int value)
{
	volatile unsigned long *d = ukdump_area();
	unsigned long n = d[1];

	if (n >= UKDUMP_MAX)
		return;
	d[2 + n] = (addr << 32) | value;
	d[1] = n + 1;
}

/* Write the marker and clean the used range from the data cache to RAM */
static inline void ukdump_commit(void)
{
	unsigned long p, end = UKDUMP_ADDR + (2 + ukdump_area()[1]) * 8;

	__asm__ __volatile__("dmb ish" ::: "memory");
	ukdump_area()[0] = UKDUMP_MAGIC;
	for (p = UKDUMP_ADDR & ~63UL; p < end; p += 64)
		__asm__ __volatile__("dc civac, %0" :: "r" (p) : "memory");
	__asm__ __volatile__("dsb sy" ::: "memory");
}

#endif /* UKRESULT_H */
