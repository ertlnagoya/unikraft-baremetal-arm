/* dramwr.c — write and read bandwidth of 32 MiB page sets chosen by physical address (native Linux, root)
 *
 *   gcc -O2 -o dramwr dramwr.c && sudo taskset -c 2 ./dramwr
 *
 * Diagnosing why physically contiguous writes to DRAM are slower (6.2 GB/s on bare metal and on a native CMA
 * buffer) than writes to Linux's scattered pages (8.85 GB/s) (ARM_NATIVE_BENCHMARK §4.10). Allocates 4 GiB of
 * ordinary pages, reads each page's physical address from /proc/self/pagemap, and measures sets of 2048 pages
 * (32 MiB with 16 KiB pages): spread over all RAM, inside one physical window, and with one address bit fixed.
 * Each page is written (or read) whole, 64 bytes per step, in the order of the set; best of 5 passes of 1 GiB.
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define ALLOC	(4UL << 30)
#define NSET	2048

static unsigned long pgsz, npg;
static char **va;
static unsigned long *pa;

static unsigned long now_ns(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000UL + t.tv_nsec;
}

static void wr(char **set, unsigned long n, unsigned long v)
{
	unsigned long c, i;

	for (c = 0; c < n; c++) {
		volatile unsigned long *p = (volatile unsigned long *)set[c];

		for (i = 0; i < pgsz / 8; i += 8) {
			p[i] = v; p[i + 1] = v; p[i + 2] = v; p[i + 3] = v;
			p[i + 4] = v; p[i + 5] = v; p[i + 6] = v; p[i + 7] = v;
		}
	}
}

static unsigned long rd(char **set, unsigned long n)
{
	unsigned long c, i, s = 0;

	for (c = 0; c < n; c++) {
		const volatile unsigned long *p = (const volatile unsigned long *)set[c];

		for (i = 0; i < pgsz / 8; i += 8)
			s += p[i] + p[i + 1] + p[i + 2] + p[i + 3] + p[i + 4] + p[i + 5] + p[i + 6] + p[i + 7];
	}
	return s;
}

/* Best of 5 passes; each pass moves 1 GiB (the set repeated). Returns MB/s */
static void measure(const char *name, char **set, unsigned long n)
{
	unsigned long reps = (1UL << 30) / (n * pgsz), best_w = 0, best_r = 0, k, r, t, mbs;
	volatile unsigned long sink = 0;

	if (n < NSET) {
		printf("%-28s only %lu pages\n", name, n);
		return;
	}
	for (k = 0; k < 5; k++) {
		t = now_ns();
		for (r = 0; r < reps; r++)
			wr(set, n, r);
		mbs = reps * n * pgsz * 1000 / (now_ns() - t);
		if (mbs > best_w)
			best_w = mbs;
		t = now_ns();
		for (r = 0; r < reps; r++)
			sink += rd(set, n);
		mbs = reps * n * pgsz * 1000 / (now_ns() - t);
		if (mbs > best_r)
			best_r = mbs;
	}
	printf("%-28s write %5lu MB/s  read %5lu MB/s\n", name, best_w, best_r);
	fflush(stdout);
}

int main(void)
{
	static char *set[NSET];
	unsigned long i, n, b, lo = ~0UL, hi = 0, w;
	char *mem;
	int fd;

	pgsz = sysconf(_SC_PAGESIZE);
	npg = ALLOC / pgsz;
	mem = mmap(NULL, ALLOC, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0);
	va = malloc(npg * sizeof(*va));
	pa = malloc(npg * sizeof(*pa));
	fd = open("/proc/self/pagemap", O_RDONLY);
	if (mem == MAP_FAILED || !va || !pa || fd < 0) {
		perror("setup");
		return 1;
	}
	for (i = 0; i < npg; i++) {
		uint64_t e;

		va[i] = mem + i * pgsz;
		va[i][0] = 1;
		if (pread(fd, &e, 8, (unsigned long)va[i] / pgsz * 8) != 8 || !(e >> 63) || !(e & ((1UL << 55) - 1))) {
			fprintf(stderr, "pagemap: no PFN (run as root)\n");
			return 1;
		}
		pa[i] = (e & ((1UL << 55) - 1)) * pgsz;
		if (pa[i] < lo)
			lo = pa[i];
		if (pa[i] > hi)
			hi = pa[i];
	}
	printf("# page %lu bytes, %lu pages, physical 0x%lx-0x%lx\n", pgsz, npg, lo, hi);

	/* Pages close in virtual memory (the first NSET pages, 32 MiB), so the TLB does not differ:
	 * in allocation order, sorted by physical address, and in a random order
	 */
	{
		unsigned long consec = 0, x = 88172645463325252UL, j;

		for (i = 0; i < NSET; i++)
			set[i] = va[i];
		for (i = 1; i < NSET; i++)
			consec += pa[i] == pa[i - 1] + pgsz;
		printf("# first %d pages: %lu of %d follow the previous one physically\n", NSET, consec, NSET - 1);
		printf("# physical address deltas of the first 24 pages (KiB):");
		for (i = 1; i < 24; i++)
			printf(" %ld", ((long)pa[i] - (long)pa[i - 1]) / 1024);
		printf("\n");
		measure("VA-local, allocation order", set, NSET);
		for (i = 0; i < NSET; i++)	/* insertion sort by physical address */
			for (j = i; j > 0 && pa[(set[j] - mem) / pgsz] < pa[(set[j - 1] - mem) / pgsz]; j--) {
				char *t = set[j]; set[j] = set[j - 1]; set[j - 1] = t;
			}
		for (consec = 0, i = 1; i < NSET; i++)
			consec += pa[(set[i] - mem) / pgsz] == pa[(set[i - 1] - mem) / pgsz] + pgsz;
		printf("# sorted: %lu of %d follow the previous one physically\n", consec, NSET - 1);
		measure("VA-local, physical order", set, NSET);
		for (i = NSET - 1; i > 0; i--) {
			char *t;

			x ^= x << 13; x ^= x >> 7; x ^= x << 17;
			j = x % (i + 1);
			t = set[i]; set[i] = set[j]; set[j] = t;
		}
		measure("VA-local, random order", set, NSET);
	}
	if (getenv("DRAMWR_QUICK"))
		return 0;

	/* Spread: every (npg / NSET)-th page in allocation order */
	for (n = 0, i = 0; i < npg && n < NSET; i += npg / NSET)
		set[n++] = va[i];
	measure("spread over 4 GiB", set, n);

	/* Sorted by physical address within a window of width w at several bases */
	for (w = 256UL << 20; w <= (1UL << 30); w <<= 2)
		for (b = lo & ~(w - 1); b < hi; b += w) {
			char name[64];

			for (n = 0, i = 0; i < npg && n < NSET; i++)
				if (pa[i] >= b && pa[i] < b + w)
					set[n++] = va[i];
			snprintf(name, sizeof(name), "window 0x%lx +%luM", b, w >> 20);
			measure(name, set, n);
		}

	/* One physical address bit fixed to 0 (pages from all over) */
	for (b = 14; b <= 32; b++) {
		char name[64];

		for (n = 0, i = 0; i < npg && n < NSET; i++)
			if (!((pa[i] >> b) & 1))
				set[n++] = va[i];
		snprintf(name, sizeof(name), "bit %lu = 0", b);
		measure(name, set, n);
	}
	return 0;
}
