/* dramreplay.c — replay speedtest1's accesses to the L3 on chosen physical pages (native Linux, root)
 *
 *   gcc -O2 -o dramreplay dramreplay.c && sudo taskset -c 2 ./dramreplay <trace from memorder.c> [rounds, default 5] [rw|r|w, default rw] [events, default 0] [gaps file from memorder.c] [permille]
 *
 * Does speedtest1's own order of accesses gain from spreading the heap (ARM_NATIVE_BENCHMARK §4.10)? Takes the part of the
 * trace above 1 GiB, closes up the 4 MiB blocks it touches into one range (the compared heaps are one 448 MiB range), and gives it ordinary pages from /proc/self/pagemap, moved with mremap to contiguous
 * virtual addresses:
 *   same      all in one 1 GiB region, in physical order
 *   spread64k 64 KiB chunks in turn from 7 regions (APPRPISQLITE_SCATTER=4)
 *   spread2m  2 MiB chunks in turn from 7 regions
 *   shuffle   all in one region, its 16 KiB pages in a random order (the form of §4.4 that did not help)
 *   same2     as same, in another region, to see that the region itself does not matter
 * Goes through the trace: a line read is a load, a line written back is a dc zva, so that the line is not read first.
 * With r or w only the reads or only the write-backs are replayed. With events, each run of that many accesses is sorted by
 * address: the same accesses with the order within the run taken away.
 * With a gaps file, each access is preceded by a loop without memory of (instructions before it) * permille / 1000 steps, and
 * the placements are same, spread16k and spread64k. Also counts L3D_CACHE, L3D_CACHE_REFILL, L3D_CACHE_WB, L2D_CACHE_WB.
 * Otherwise only the memory work runs, without speedtest1's instructions. Prints seconds per pass:
 *   <placement> <round> <seconds>
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MARK	0xffffffffu
#define RAMLINE	((1UL << 30) >> 6)
#define NREG	7
#define ALLOC	(5120UL << 20)

struct page { unsigned long pa; char *va; };
static unsigned long pgsz, npg, nreplay, start[9], used[8];
static struct page *pg;
static uint32_t *tr;
static uint8_t *gp;
static unsigned long permille;
static int pfd[4];
static const unsigned long pev[4] = { 0x2b, 0x2a, 0x2c, 0x18 };
static unsigned long len;
static uint32_t blk[1U << 15];

static int cmp_page(const void *a, const void *b)
{
	unsigned long x = ((const struct page *)a)->pa, y = ((const struct page *)b)->pa;

	return x < y ? -1 : x > y;
}

static int cmp_line(const void *a, const void *b)
{
	uint32_t x = *(const uint32_t *)a & 0x7fffffffu, y = *(const uint32_t *)b & 0x7fffffffu;

	return x < y ? -1 : x > y;
}

static double replay(char *base)
{
	struct timespec a, b;
	unsigned long i, s = 0;

	clock_gettime(CLOCK_MONOTONIC, &a);
	for (i = 0; i < nreplay; i++) {
		uint32_t w = tr[i];
		if (gp && gp[i]) {
			unsigned long n = ((unsigned long)gp[i] * 8 * permille + 500) / 1000;

			if (n)
				__asm__ __volatile__("1: subs %0, %0, #1; b.ne 1b" : "+r" (n) :: "cc");
		}
		char *p = base + (((unsigned long)blk[(w & 0x7fffffffu) >> 16] - 1) << 22) +
			  (((unsigned long)(w & 0xffffu)) << 6);

		if (w >> 31)
			__asm__ __volatile__("dc zva, %0" :: "r" (p) : "memory");
		else
			s += *(volatile unsigned long *)p;
	}
	clock_gettime(CLOCK_MONOTONIC, &b);
	if (s == 1)
		puts("");
	return b.tv_sec - a.tv_sec + (b.tv_nsec - a.tv_nsec) / 1e9;
}

static void pmu_open(void)
{
	int k;

	for (k = 0; k < 4; k++) {
		struct perf_event_attr a;

		memset(&a, 0, sizeof(a));
		a.size = sizeof(a);
		a.type = PERF_TYPE_RAW;
		a.config = pev[k];
		a.exclude_kernel = 1;
		pfd[k] = syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
	}
}

static void pmu_print(const char *name, int r, double sec)
{
	long v[4] = { 0 };
	int k;

	for (k = 0; k < 4; k++)
		if (pfd[k] < 0 || read(pfd[k], &v[k], 8) != 8)
			v[k] = -1;
	printf("%s %d %.3f l3 %ld refill %ld l3wb %ld l2wb %ld\n", name, r, sec, v[0], v[1], v[2], v[3]);
}

static void pmu_reset(void)
{
	int k;

	for (k = 0; k < 4; k++)
		if (pfd[k] >= 0)
			ioctl(pfd[k], PERF_EVENT_IOC_RESET, 0);
}

static char *build(unsigned long chunk, int fullest)
{
	char *v = mmap(NULL, len, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	unsigned long i, np = len / pgsz, per = chunk / pgsz;

	if (v == MAP_FAILED)
		exit(3);
	for (i = 0; i < np; i++) {
		int r = chunk ? (int)((i / per) % NREG) : fullest;
		struct page *q;

		if (start[r] + used[r] >= start[r + 1])
			exit(5);
		q = &pg[start[r] + used[r]++];
		if (mremap(q->va, pgsz, pgsz, MREMAP_MAYMOVE | MREMAP_FIXED, v + i * pgsz) != v + i * pgsz)
			exit(4);
	}
	return v;
}

/* swap every page with a random one, through a spare mapping */
static void shuffle(char *v)
{
	char *t = mmap(NULL, pgsz, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	unsigned long i, j, np = len / pgsz;

	srand(1);
	for (i = np - 1; i > 0; i--) {
		j = ((unsigned long)rand() * RAND_MAX + rand()) % (i + 1);
		if (i == j)
			continue;
		if (mremap(v + i * pgsz, pgsz, pgsz, MREMAP_MAYMOVE | MREMAP_FIXED, t) != t ||
		    mremap(v + j * pgsz, pgsz, pgsz, MREMAP_MAYMOVE | MREMAP_FIXED, v + i * pgsz) != v + i * pgsz ||
		    mremap(t, pgsz, pgsz, MREMAP_MAYMOVE | MREMAP_FIXED, v + j * pgsz) != v + j * pgsz)
			exit(6);
	}
}

int main(int argc, char **argv)
{
	int rounds = argc > 2 ? atoi(argv[2]) : 5, fd = open("/proc/self/pagemap", O_RDONLY), r, k, best = 0;
	FILE *f = fopen(argv[1], "rb");
	char only = argc > 3 && argv[3][1] == 0 ? argv[3][0] : 0;
	struct stat st;
	unsigned long nsort, i, ent, n, hi = 0, nr = 0, nw = 0, cnt[8] = { 0 };
	char *mem, *set[5];
	static const char *name[5] = { "same", "spread64k", "spread2m", "shuffle", "same2" };
	uint32_t *all;
	uint8_t *g = NULL;
	unsigned long pending = 0;

	pgsz = sysconf(_SC_PAGESIZE);
	if (fd < 0 || !f || fstat(fileno(f), &st))
		return 1;
	n = st.st_size / 4;
	all = malloc(n * 4);
	if (!all || fread(all, 4, n, f) != n)
		return 1;
	tr = all;
	if (argc > 6) {
		FILE *fg = fopen(argv[5], "rb");

		g = malloc(n);
		if (!fg || !g || fread(g, 1, n, fg) != n)
			return 1;
		permille = strtoul(argv[6], NULL, 0);
	}
	for (i = 0; i < n; i++) {
		unsigned long l = all[i] & 0x7fffffffu;

		if (all[i] == MARK || l < RAMLINE) {
			pending += g ? g[i] : 0;
			continue;
		}
		blk[l >> 16] = 1;
		pending += g ? g[i] : 0;
		if (only && only != (all[i] >> 31 ? 'w' : 'r'))
			continue;
		if (g) {
			g[nreplay] = pending > 255 ? 255 : pending;
			pending = 0;
		}
		all[i] >> 31 ? nw++ : nr++;
		tr[nreplay++] = all[i];
	}
	for (i = 0; i < 1U << 15; i++)
		if (blk[i])
			blk[i] = ++hi;
	len = hi << 22;
	if (argc > 4 && (nsort = strtoul(argv[4], NULL, 0)))
		for (i = 0; i < nreplay; i += nsort)
			qsort(tr + i, nreplay - i < nsort ? nreplay - i : nsort, 4, cmp_line);
	printf("# %lu reads, %lu write-backs, %lu MiB touched\n", nr, nw, len >> 20);

	npg = ALLOC / pgsz;
	mem = mmap(NULL, ALLOC, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	pg = malloc(npg * sizeof(*pg));
	if (mem == MAP_FAILED || !pg)
		return 1;
	for (i = 0; i < ALLOC; i += pgsz)
		mem[i] = 1;
	for (i = 0; i < npg; i++) {
		if (pread(fd, &ent, 8, ((uintptr_t)mem + i * pgsz) / pgsz * 8) != 8 ||
		    !(ent & (1UL << 63)) || !(ent & ((1UL << 55) - 1)))
			return 1;
		pg[i].pa = (ent & ((1UL << 55) - 1)) * pgsz;
		pg[i].va = mem + i * pgsz;
	}
	qsort(pg, npg, sizeof(*pg), cmp_page);
	/* regions by bit 30-32: "same" in the 8th and "shuffle" in the 7th, which the spreads use little of */
	for (i = 0; i < npg; i++)
		cnt[(pg[i].pa >> 30) & 7]++;
	start[0] = 0;
	for (r = 0; r < 8; r++) {
		start[r + 1] = start[r] + cnt[r];
		printf("# region %d: %lu MiB\n", r, (cnt[r] * pgsz) >> 20);
	}
	best = 7;
	fflush(stdout);
	/* hold each placement's pages: same from region 7, the spreads from the rest, one after the other */
	gp = g;
	pmu_open();
	if (g) {
		static const char *gname[3] = { "same", "spread16k", "spread64k" };

		set[0] = build(0, best);
		set[1] = build(16UL << 10, 0);
		set[2] = build(64UL << 10, 0);
		for (k = 0; k < 3; k++)
			replay(set[k]);
		for (r = 0; r < rounds; r++)
			for (k = 0; k < 3; k++) {
				double sec;

				pmu_reset();
				sec = replay(set[k]);
				pmu_print(gname[k], r, sec);
				fflush(stdout);
			}
		return 0;
	}
	set[0] = build(0, best);
	set[1] = build(64UL << 10, 0);
	set[2] = build(2UL << 20, 0);
	set[3] = build(0, best - 1);
	shuffle(set[3]);
	set[4] = build(0, 2);
	for (k = 0; k < 5; k++)		/* first touch of everything is not timed */
		replay(set[k]);
	for (r = 0; r < rounds; r++)
		for (k = 0; k < 5; k++) {
			double sec;

			pmu_reset();
			sec = replay(set[k]);
			pmu_print(name[k], r, sec);
			fflush(stdout);
		}
	return 0;
}
