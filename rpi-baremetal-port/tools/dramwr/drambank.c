/* drambank.c — access time of address pairs that differ in chosen physical address bits (native Linux, root)
 *
 *   gcc -O2 -o drambank drambank.c && sudo taskset -c 2 ./drambank [MiB, default 4096]
 *
 * Which physical address bits select the DRAM bank (ARM_NATIVE_BENCHMARK §4.10). Two lines in the same bank but
 * different rows must close and open a row at every access, so alternating between them takes longer than between
 * two lines of one row or of two banks (the DRAMA method). Allocates ordinary pages, reads the physical
 * addresses from /proc/self/pagemap, and times pairs at several base addresses: each iteration accesses both lines
 * and evicts them with dc civac. Touches no system registers. Prints one line per mask, median ns per iteration:
 *   <r|w> <mask bits> <median over bases> <min> <max> <bases found>
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#define NBASE	16
#define NREP	9
#define NITER	4000
#define BITLO	6
#define BITHI	32

static unsigned long pgsz, npg;
struct page { unsigned long pa; char *va; };
static struct page *pg;

static int cmp_page(const void *a, const void *b)
{
	unsigned long x = ((const struct page *)a)->pa, y = ((const struct page *)b)->pa;

	return x < y ? -1 : x > y;
}

static int cmp_ul(const void *a, const void *b)
{
	unsigned long x = *(const unsigned long *)a, y = *(const unsigned long *)b;

	return x < y ? -1 : x > y;
}

static char *pa2va(unsigned long pa)
{
	unsigned long lo = 0, hi = npg, m, base = pa & ~(pgsz - 1);

	while (lo < hi) {
		m = (lo + hi) / 2;
		if (pg[m].pa == base)
			return pg[m].va + (pa - base);
		if (pg[m].pa < base)
			lo = m + 1;
		else
			hi = m;
	}
	return NULL;
}

static inline unsigned long ticks(void)
{
	unsigned long t;

	__asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r" (t));
	return t;
}

static unsigned long pair_once(volatile unsigned long *a, volatile unsigned long *b, int write, double ns_per_tick)
{
	unsigned long t0, t1, i, sink = 0;

	t0 = ticks();
	for (i = 0; i < NITER; i++) {
		if (write) {
			*a = i;
			*b = i;
		} else {
			sink += *a;
			sink += *b;
		}
		__asm__ __volatile__("dc civac, %0; dc civac, %1; dsb ish" :: "r" (a), "r" (b) : "memory");
	}
	t1 = ticks();
	(void)sink;
	return (unsigned long)((t1 - t0) * ns_per_tick * 100 / NITER);
}

/* median of NREP, in 1/100 ns per iteration, or 0 if the partner line is not ours */
static unsigned long pair_time(unsigned long pa, unsigned long mask, int write, double ns_per_tick)
{
	volatile unsigned long *a = (void *)pa2va(pa), *b = (void *)pa2va(pa ^ mask);
	unsigned long t[NREP];
	int r;

	for (r = 0; r < NREP; r++)
		t[r] = pair_once(a, b, write, ns_per_tick);
	qsort(t, NREP, sizeof(t[0]), cmp_ul);
	return t[NREP / 2];
}

/* NBASE random lines whose partner under mask is also ours (not every mask has one at every line) */
static int pick_bases(unsigned long mask, unsigned long *base)
{
	int k = 0, tries;

	for (tries = 0; tries < 100000 && k < NBASE; tries++) {
		unsigned long pa = pg[(unsigned long)rand() % npg].pa + ((unsigned long)rand() % (pgsz / 64)) * 64;

		if (pa2va(pa ^ mask))
			base[k++] = pa;
	}
	return k;
}

static void measure(unsigned long mask, const char *name, double ns_per_tick)
{
	unsigned long t[NBASE], base[NBASE];
	int w, k, n = pick_bases(mask, base);

	for (w = 0; w < 2; w++) {
		if (!n) {
			printf("%c %s none\n", w ? 'w' : 'r', name);
			continue;
		}
		for (k = 0; k < n; k++)
			t[k] = pair_time(base[k], mask, w, ns_per_tick);
		qsort(t, n, sizeof(t[0]), cmp_ul);
		printf("%c %s %.2f %.2f %.2f %d\n", w ? 'w' : 'r', name, t[n / 2] / 100.0, t[0] / 100.0,
		       t[n - 1] / 100.0, n);
	}
	fflush(stdout);
}

int main(int argc, char **argv)
{
	unsigned long i, alloc = (argc > 1 ? strtoul(argv[1], NULL, 0) : 4096) << 20, m, freq, ent;
	double ns_per_tick;
	char *mem, name[32];
	int fd, b1, b2, k;
	static const int high[] = { 12, 13, 29, 30, 31, 32 };

	pgsz = sysconf(_SC_PAGESIZE);
	npg = alloc / pgsz;
	mem = mmap(NULL, alloc, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	pg = malloc(npg * sizeof(*pg));
	if (mem == MAP_FAILED || !pg)
		return 1;
	for (i = 0; i < alloc; i += pgsz)
		mem[i] = 1;
	fd = open("/proc/self/pagemap", O_RDONLY);
	if (fd < 0)
		return 1;
	for (i = 0; i < npg; i++) {
		if (pread(fd, &ent, 8, ((uintptr_t)mem + i * pgsz) / pgsz * 8) != 8)
			return 1;
		if (!(ent & (1UL << 63)) || !(ent & ((1UL << 55) - 1)))
			return 1;	/* not root: the frame number reads as 0 */
		pg[i].pa = (ent & ((1UL << 55) - 1)) * pgsz;
		pg[i].va = mem + i * pgsz;
	}
	qsort(pg, npg, sizeof(*pg), cmp_page);
	__asm__ __volatile__("mrs %0, cntfrq_el0" : "=r" (freq));
	ns_per_tick = 1e9 / freq;
	srand(1);
	printf("# page %lu, %lu pages, pa 0x%lx-0x%lx, timer %lu Hz\n", pgsz, npg, pg[0].pa, pg[npg - 1].pa, freq);
	printf("# kind mask median min max bases (ns per iteration)\n");

	for (b1 = BITLO; b1 <= BITHI; b1++) {
		snprintf(name, sizeof(name), "%d", b1);
		measure(1UL << b1, name, ns_per_tick);
	}
	for (b1 = 14; b1 <= BITHI; b1++)
		for (b2 = b1 + 1; b2 <= BITHI; b2++) {
			snprintf(name, sizeof(name), "%d+%d", b1, b2);
			measure((1UL << b1) | (1UL << b2), name, ns_per_tick);
		}
	/* bits 12 and 13 with every higher bit, then all combinations of the bits that are not row bits */
	for (b1 = 12; b1 <= 13; b1++)
		for (b2 = 14; b2 <= BITHI; b2++) {
			snprintf(name, sizeof(name), "%d+%d", b1, b2);
			measure((1UL << b1) | (1UL << b2), name, ns_per_tick);
		}
	for (i = 1; i < 64; i++) {
		char *p = name;

		for (m = k = 0; k < 6; k++)
			if (i & (1UL << k)) {
				m |= 1UL << high[k];
				p += sprintf(p, "%s%d", p == name ? "" : "+", high[k]);
			}
		measure(m, name, ns_per_tick);
	}
	return 0;
}
