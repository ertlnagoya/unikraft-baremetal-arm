/* l3sim.c — from the stream memorder.c writes (accesses reaching the L3) to the accesses reaching DRAM
 *
 *   cc -O2 -o l3sim l3sim.c && ./l3sim <trace> <dram-trace> [KiB of L3, default 2048]
 *
 * A 16-way LRU cache: a line read that misses is read from DRAM and held, a write-back is held dirty, and a dirty
 * line pushed out is written to DRAM. Output has the same format as the input: the word for a DRAM write has bit 31 set,
 * and marks are kept.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define WAYS 16
#define MARK 0xffffffffu

struct way { uint32_t tag; uint32_t lru; uint8_t valid, dirty; };

int main(int argc, char **argv)
{
	unsigned long kib = argc > 3 ? strtoul(argv[3], NULL, 0) : 2048, sets = kib * 1024 / 64 / WAYS;
	struct way *c = calloc(sets * WAYS, sizeof(*c));
	FILE *in = fopen(argv[1], "rb"), *out = fopen(argv[2], "wb");
	unsigned long n = 0, rd = 0, wr = 0, nrd = 0, nwb = 0;
	uint32_t w, tick = 0;

	if (!c || !in || !out)
		return 1;
	while (fread(&w, 4, 1, in) == 1) {
		uint32_t line, o;
		int wb, i;
		struct way *s, *v;

		if (w == MARK) {
			fwrite(&w, 4, 1, out);
			continue;
		}
		n++;
		wb = w >> 31;
		line = w & 0x7fffffffu;
		wb ? nwb++ : nrd++;
		s = c + (line % sets) * WAYS;
		v = s;
		for (i = 0; i < WAYS; i++)
			if (s[i].valid && s[i].tag == line)
				break;
		if (i < WAYS) {
			s[i].lru = ++tick;
			s[i].dirty |= wb;
			continue;
		}
		for (i = 0; i < WAYS; i++) {
			if (!s[i].valid) {
				v = &s[i];
				break;
			}
			if (s[i].lru < v->lru)
				v = &s[i];
		}
		if (v->valid && v->dirty) {
			o = v->tag | 0x80000000u;
			fwrite(&o, 4, 1, out);
			wr++;
		}
		if (!wb) {
			fwrite(&line, 4, 1, out);
			rd++;
		}
		v->valid = 1;
		v->tag = line;
		v->dirty = wb;
		v->lru = ++tick;
	}
	fclose(out);
	printf("l3 in: %lu (reads %lu, write-backs %lu); dram reads %lu, writes %lu\n", n, nrd, nwb, rd, wr);
	return 0;
}
