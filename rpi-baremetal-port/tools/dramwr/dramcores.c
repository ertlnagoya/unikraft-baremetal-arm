/* dramcores.c — bandwidth of 1 to 4 cores on page sets chosen by physical address (native Linux, root)
 *
 *   gcc -O2 -pthread -o dramcores dramcores.c && sudo ./dramcores [MiB, default 6144]
 *
 * Does placement matter for reads once several cores compete for DRAM (ARM_NATIVE_BENCHMARK §4.10)? One core reads
 * 14 GB/s even from one bank. Allocates ordinary pages, reads the physical addresses from /proc/self/pagemap, and gives
 * each thread its own 2048 pages (32 MiB with 16 KiB pages):
 *   same    all threads in one 1 GiB region (bits 30-32 equal), each set in physical order
 *   spread  each thread's pages taken in turn from all regions
 * Each set is moved with mremap to contiguous virtual addresses, as the prefetchers stop at breaks in the virtual order.
 * Each thread writes or reads its pages in order, 64 bytes per step, for 2 GiB; the threads start together. Prints the
 * total of the threads' rates, best of 5, going through the sets twice as later rounds run warmer:
 *   <set> <cores> write <MB/s> read <MB/s>
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define NSET	2048
#define NCORE	4
#define NREG	8
#define BYTES	(2UL << 30)

struct page { unsigned long pa; char *va; };
static unsigned long pgsz, npg;
static struct page *pg;
static char *set[2][NCORE];
static int cur;
static pthread_barrier_t bar;

struct job { int core, write; unsigned long mbs; };

static unsigned long now_ns(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000UL + t.tv_nsec;
}

static int cmp_page(const void *a, const void *b)
{
	unsigned long x = ((const struct page *)a)->pa, y = ((const struct page *)b)->pa;

	return x < y ? -1 : x > y;
}

static void *worker(void *arg)
{
	struct job *j = arg;
	const unsigned long reps = BYTES / (NSET * pgsz);
	unsigned long r, c, i, t, s = 0;
	cpu_set_t cs;

	CPU_ZERO(&cs);
	CPU_SET(j->core, &cs);
	sched_setaffinity(0, sizeof(cs), &cs);
	pthread_barrier_wait(&bar);
	t = now_ns();
	for (r = 0; r < reps; r++)
		for (c = 0; c < NSET; c++) {
			volatile unsigned long *p = (volatile unsigned long *)(set[cur][j->core] + c * pgsz);

			for (i = 0; i < pgsz / 8; i += 8) {
				if (j->write) {
					p[i] = r; p[i + 1] = r; p[i + 2] = r; p[i + 3] = r;
					p[i + 4] = r; p[i + 5] = r; p[i + 6] = r; p[i + 7] = r;
				} else {
					s += p[i] + p[i + 1] + p[i + 2] + p[i + 3] +
					     p[i + 4] + p[i + 5] + p[i + 6] + p[i + 7];
				}
			}
		}
	j->mbs = reps * NSET * pgsz * 1000 / (now_ns() - t);
	return (void *)s;
}

static unsigned long run(int ncore, int write)
{
	pthread_t th[NCORE];
	struct job job[NCORE];
	unsigned long best = 0, sum;
	int k, c;

	for (k = 0; k < 5; k++) {
		pthread_barrier_init(&bar, NULL, ncore);
		for (c = 0; c < ncore; c++) {
			job[c].core = c;
			job[c].write = write;
			pthread_create(&th[c], NULL, worker, &job[c]);
		}
		sum = 0;
		for (c = 0; c < ncore; c++) {
			pthread_join(th[c], NULL);
			sum += job[c].mbs;
		}
		pthread_barrier_destroy(&bar);
		if (sum > best)
			best = sum;
	}
	return best;
}

static void all(const char *name)
{
	int n;

	for (n = 1; n <= NCORE; n++) {
		unsigned long w = run(n, 1), r = run(n, 0);

		printf("%s %d write %lu read %lu\n", name, n, w, r);
		fflush(stdout);
	}
}

static char *reserve(void)
{
	char *p = mmap(NULL, NSET * pgsz, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

	if (p == MAP_FAILED)
		exit(3);
	return p;
}

static void move(char *from, char *to)
{
	if (mremap(from, pgsz, pgsz, MREMAP_MAYMOVE | MREMAP_FIXED, to) != to)
		exit(4);
}

int main(int argc, char **argv)
{
	unsigned long alloc = (argc > 1 ? strtoul(argv[1], NULL, 0) : 6144) << 20, i, ent, start[NREG + 1], used[NREG];
	unsigned long cnt[NREG] = { 0 };
	char *mem;
	int fd, c, r, best = 0;

	pgsz = sysconf(_SC_PAGESIZE);
	npg = alloc / pgsz;
	mem = mmap(NULL, alloc, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	pg = malloc(npg * sizeof(*pg));
	fd = open("/proc/self/pagemap", O_RDONLY);
	if (mem == MAP_FAILED || !pg || fd < 0)
		return 1;
	for (i = 0; i < alloc; i += pgsz)
		mem[i] = 1;
	for (i = 0; i < npg; i++) {
		if (pread(fd, &ent, 8, ((uintptr_t)mem + i * pgsz) / pgsz * 8) != 8 ||
		    !(ent & (1UL << 63)) || !(ent & ((1UL << 55) - 1)))
			return 1;	/* not root: the frame number reads as 0 */
		pg[i].pa = (ent & ((1UL << 55) - 1)) * pgsz;
		pg[i].va = mem + i * pgsz;
	}
	qsort(pg, npg, sizeof(*pg), cmp_page);
	for (i = 0; i < npg; i++)
		cnt[(pg[i].pa >> 30) & (NREG - 1)]++;
	start[0] = 0;
	for (r = 0; r < NREG; r++) {
		start[r + 1] = start[r] + cnt[r];
		used[r] = 0;
		if (cnt[r] > cnt[best])
			best = r;
		printf("# region %d: %lu pages\n", r, cnt[r]);
	}
	if (cnt[best] < NCORE * NSET)
		return 2;
	/* same: consecutive pages at the end of the fullest region */
	for (c = 0; c < NCORE; c++) {
		set[0][c] = reserve();
		for (i = 0; i < NSET; i++)
			move(pg[start[best + 1] - (c + 1) * NSET + i].va, set[0][c] + i * pgsz);
	}
	cnt[best] -= NCORE * NSET;
	/* spread: every thread takes the next page of each region in turn */
	for (c = 0; c < NCORE; c++) {
		set[1][c] = reserve();
		for (i = 0; i < NSET; i++) {
			int tries = 0;

			r = i % NREG;
			while (used[r] >= cnt[r] && tries++ < NREG)
				r = (r + 1) % NREG;
			move(pg[start[r] + used[r]++].va, set[1][c] + i * pgsz);
		}
	}
	for (i = 0; i < 2; i++) {
		cur = 0;
		all("same");
		cur = 1;
		all("spread");
	}
	return 0;
}
