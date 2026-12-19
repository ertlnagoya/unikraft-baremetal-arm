/* orderstats.c — how speedtest1's accesses to DRAM fall on banks and rows (ARM_NATIVE_BENCHMARK §4.10)
 *
 *   cc -O2 -o orderstats orderstats.c && ./orderstats <dram-trace>
 *
 * Bank and row as inferred in §4.10: bits 13-29 row, bits 12, 30, 31, 32 bank. Two placements: contiguous (physical =
 * virtual, as the bare-metal heap) and spread (64 KiB chunks in turn from 7 regions of 1 GiB, APPRPISQLITE_SCATTER=4).
 * Addresses below 1 GiB are devices and are left out. The 4 MiB blocks touched are closed up into one range from 1 GiB, as
 * under QEMU the allocator's memory is in several pieces while the compared heaps are one 448 MiB range. For consecutive accesses, the fraction where the next one is the next line, in the same 4 KiB page, in the same bank
 * and row, in the same bank and another row, in another bank. Also the distance in pages between consecutive writes.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define MARK 0xffffffffu
#define RAM  (1ULL << 30)

#define NBLK (1U << 15)

static uint32_t blk[NBLK];	/* 4 MiB block -> closed-up position + 1 */

static uint64_t closeup(uint32_t w)
{
	uint64_t a = (uint64_t)(w & 0x7fffffffu) << 6;

	return RAM + ((uint64_t)(blk[a >> 22] - 1) << 22) + (a & 0x3fffff);
}

struct st { uint64_t prev, n, nextl, page, bkrow, bkother, other; int have; };

static uint64_t place(uint64_t p, int spread)
{
	uint64_t off, c;

	if (!spread)
		return p;
	off = p - RAM;
	c = off >> 16;
	return ((c % 7) << 30) + ((c / 7) << 16) + (off & 0xffff);
}

static unsigned bank(uint64_t p)
{
	return ((p >> 12) & 1) | ((p >> 30) & 7) << 1;
}

static void add(struct st *s, uint64_t p)
{
	if (s->have) {
		s->n++;
		s->nextl += p == s->prev + 64;
		s->page += p >> 12 == s->prev >> 12;
		if (bank(p) != bank(s->prev))
			s->other++;
		else if (((p ^ s->prev) >> 13 & 0x1ffff) == 0)
			s->bkrow++;
		else
			s->bkother++;
	}
	s->prev = p;
	s->have = 1;
}

static void show(const char *name, struct st *s)
{
	double n = s->n ? s->n : 1;

	printf("%-18s n=%-10llu next-line %.3f same-page %.3f bank+row %.3f bank,other-row %.3f other-bank %.3f\n", name,
	       (unsigned long long)s->n, s->nextl / n, s->page / n, s->bkrow / n, s->bkother / n, s->other / n);
}

int main(int argc, char **argv)
{
	FILE *f = fopen(argv[1], "rb");
	struct st all[2] = {{0}}, wr[2] = {{0}}, rd[2] = {{0}};
	uint64_t nm = 0, nblk = 0, pp = 0, d0 = 0, d1 = 0, d16 = 0, dfar = 0, nd = 0, visits = 0, nw = 0;
	uint32_t w;
	int k, havep = 0;

	if (!f)
		return 1;
	while (fread(&w, 4, 1, f) == 1) {
		uint64_t a;

		if (w == MARK) {
			nm++;
			continue;
		}
		a = (uint64_t)(w & 0x7fffffffu) << 6;
		if (a < RAM)
			continue;
		blk[a >> 22] = 1;
	}
	for (k = 0; k < NBLK; k++)
		if (blk[k])
			blk[k] = ++nblk;
	rewind(f);
	while (fread(&w, 4, 1, f) == 1) {
		uint64_t a;

		if (w == MARK)
			continue;
		a = (uint64_t)(w & 0x7fffffffu) << 6;
		if (a < RAM)
			continue;
		a = closeup(w);
		for (k = 0; k < 2; k++) {
			uint64_t p = place(a, k);

			add(&all[k], p);
			add(w >> 31 ? &wr[k] : &rd[k], p);
		}
		if (w >> 31) {
			uint64_t pg = a >> 12, d;

			nw++;
			if (havep) {
				d = pg > pp ? pg - pp : pp - pg;
				nd++;
				d0 += d == 0;
				d1 += d == 1;
				d16 += d > 1 && d <= 16;
				dfar += d > 16;
				visits += d != 0;
			}
			pp = pg;
			havep = 1;
		}
	}
	printf("# %llu MiB touched, %llu test marks\n", (unsigned long long)nblk * 4, (unsigned long long)nm);
	show("all contiguous", &all[0]);
	show("all spread", &all[1]);
	show("writes contiguous", &wr[0]);
	show("writes spread", &wr[1]);
	show("reads contiguous", &rd[0]);
	show("reads spread", &rd[1]);
	printf("writes, pages between consecutive: 0: %.3f 1: %.3f 2-16: %.3f >16: %.3f; writes per visit to a page %.2f\n",
	       (double)d0 / nd, (double)d1 / nd, (double)d16 / nd, (double)dfar / nd, (double)nw / (visits + 1));
	return 0;
}
