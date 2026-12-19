/* bench.h — small measurements for the 3-way comparison (Linux native, Unikraft KVM, Unikraft bare metal)
 *
 * Unikraft's rpihello (CONFIG_APPRPIHELLO_BENCH) and bench-native.c for Linux
 * use the same functions. Time is measured with bench_now_ns() supplied by the caller. No floating point is used.
 *
 *   bench_stream()  STREAM-like bandwidth (copy, scale, add, triad; 64-bit integers). The 3 arrays are
 *                   BENCH_STREAM_MB MiB each, much larger than the cache (the Pi 5 L3 is 2 MiB)
 *   bench_chase()   latency of reads that follow pointers in sequence. A BENCH_CHASE_MB MiB region is
 *                   traversed in one random cycle with a 64-byte stride. Differences in TLB and page size show up
 *   parwork_unit()  CPU-only computation (parwork.h)
 *   bench_sweep()   read latency (the same random cycle) and read, write and copy bandwidth for working sets
 *                   from 16 KiB to 64 MiB (BENCH_SWEEP_KB), to see at which cache level two environments differ
 */
#ifndef BENCH_H
#define BENCH_H

#include "parwork.h"

#define BENCH_STREAM_MB		64UL
#define BENCH_STREAM_REPS	5
#define BENCH_CHASE_MB		256UL
#define BENCH_CHASE_STEPS	(64UL * 1000 * 1000)

typedef unsigned long (*bench_clock_t)(void);

struct bench_stream_res {
	unsigned long copy_mbs, scale_mbs, add_mbs, triad_mbs;	/* best run */
};

/* a, b, c are BENCH_STREAM_MB MiB each */
static inline void bench_stream(unsigned long *a, unsigned long *b,
				unsigned long *c, bench_clock_t now,
				struct bench_stream_res *res)
{
	const unsigned long n = (BENCH_STREAM_MB << 20UL) / sizeof(unsigned long);
	const unsigned long k = 3;
	unsigned long best[4] = {~0UL, ~0UL, ~0UL, ~0UL};
	unsigned long i, r, t0, t;

	for (i = 0; i < n; i++) {
		a[i] = 1;
		b[i] = 2;
		c[i] = 0;
	}
	for (r = 0; r < BENCH_STREAM_REPS; r++) {
		t0 = now();
		for (i = 0; i < n; i++)
			c[i] = a[i];
		t = now() - t0;
		best[0] = t < best[0] ? t : best[0];

		t0 = now();
		for (i = 0; i < n; i++)
			b[i] = k * c[i];
		t = now() - t0;
		best[1] = t < best[1] ? t : best[1];

		t0 = now();
		for (i = 0; i < n; i++)
			c[i] = a[i] + b[i];
		t = now() - t0;
		best[2] = t < best[2] ? t : best[2];

		t0 = now();
		for (i = 0; i < n; i++)
			a[i] = b[i] + k * c[i];
		t = now() - t0;
		best[3] = t < best[3] ? t : best[3];
	}
	/* Amount moved (2 arrays for copy and scale, 3 for add and triad) in MB/s (10^6) */
	res->copy_mbs = 2UL * (n * 8) * 1000 / best[0];
	res->scale_mbs = 2UL * (n * 8) * 1000 / best[1];
	res->add_mbs = 3UL * (n * 8) * 1000 / best[2];
	res->triad_mbs = 3UL * (n * 8) * 1000 / best[3];
}

/* buf is bytes long (a multiple of 64). Returns the average of one read (picoseconds).
 * With warm, one lap goes first to fill the caches and TLB (bench_chase() does not, as in §1.1)
 */
static inline unsigned long bench_chase_n(unsigned long *buf, unsigned long bytes,
					  unsigned long steps, int warm, bench_clock_t now)
{
	const unsigned long lines = bytes / 64;
	const unsigned long stride = 64 / sizeof(unsigned long);
	unsigned long i, j, tmp, x = 88172645463325252UL;
	unsigned long *perm = buf;	/* temporarily use the head of each line for the permutation */
	unsigned long p, t0, t;

	/* Build a permutation of 0..lines-1 (Fisher-Yates), and write the next line into each line so they form one cycle in that order */
	for (i = 0; i < lines; i++)
		perm[i * stride] = i;
	for (i = lines - 1; i > 0; i--) {
		x ^= x << 13;
		x ^= x >> 7;
		x ^= x << 17;
		j = x % (i + 1);
		tmp = perm[i * stride];
		perm[i * stride] = perm[j * stride];
		perm[j * stride] = tmp;
	}
	/* Link in the order of perm[i] (the number placed in line i). Write the next address in the 2nd word of the line */
	for (i = 0; i < lines; i++)
		buf[perm[i * stride] * stride + 1] =
			(unsigned long)&buf[perm[((i + 1) % lines) * stride] * stride + 1];

	p = (unsigned long)&buf[perm[0] * stride + 1];
	for (i = 0; warm && i < lines; i++)
		p = *(volatile unsigned long *)p;
	t0 = now();
	for (i = 0; i < steps; i++)
		p = *(volatile unsigned long *)p;
	t = now() - t0;
	__asm__ __volatile__("" :: "r" (p));
	return t * 1000 / steps;
}

/* buf is BENCH_CHASE_MB MiB. Returns the average of one read (picoseconds) */
static inline unsigned long bench_chase(unsigned long *buf, bench_clock_t now)
{
	return bench_chase_n(buf, BENCH_CHASE_MB << 20UL, BENCH_CHASE_STEPS, 0, now);
}

/* Working sets of bench_sweep() in KiB: L1D 64 KiB, L2 512 KiB (per core), L3 2 MiB (shared) on the Pi 5 */
#define BENCH_SWEEP_KB		{16, 32, 48, 96, 256, 384, 768, 1024, 1536, 3072, 8192, 65536}
#define BENCH_SWEEP_N		12
#define BENCH_SWEEP_MAX_KB	65536UL
#define BENCH_SWEEP_STEPS	(16UL * 1000 * 1000)	/* reads per latency measurement */
#define BENCH_SWEEP_BYTES	(2UL << 30)		/* bytes moved per bandwidth measurement */

struct bench_sweep_res {
	unsigned long kb, lat_ps, rd_mbs, wr_mbs, cp_mbs;
};

/* a is BENCH_SWEEP_MAX_KB KiB. Read: sum of 64-bit words; write: store of 64-bit words;
 * copy: a half to the other half of the working set (so copy touches as many bytes as read).
 * Bandwidth in MB/s (10^6) of bytes touched; each kernel runs over the working set until BENCH_SWEEP_BYTES are moved
 */
static inline void bench_sweep(unsigned long *a, bench_clock_t now,
			       struct bench_sweep_res res[BENCH_SWEEP_N])
{
	static const unsigned long kbs[BENCH_SWEEP_N] = BENCH_SWEEP_KB;
	unsigned long k, i, r, reps, n, t0, sum = 0;

	for (k = 0; k < BENCH_SWEEP_N; k++) {
		n = kbs[k] * 1024 / sizeof(unsigned long);
		reps = BENCH_SWEEP_BYTES / (kbs[k] * 1024);
		res[k].kb = kbs[k];

		for (i = 0; i < n; i++)
			a[i] = i;
		t0 = now();
		for (r = 0; r < reps; r++)
			for (i = 0; i < n; i++)
				sum += ((volatile unsigned long *)a)[i];
		res[k].rd_mbs = BENCH_SWEEP_BYTES * 1000 / (now() - t0);

		t0 = now();
		for (r = 0; r < reps; r++)
			for (i = 0; i < n; i++)
				((volatile unsigned long *)a)[i] = r;
		res[k].wr_mbs = BENCH_SWEEP_BYTES * 1000 / (now() - t0);

		t0 = now();
		for (r = 0; r < reps; r++)
			for (i = 0; i < n / 2; i++)
				((volatile unsigned long *)a)[n / 2 + i] =
					((volatile unsigned long *)a)[i];
		res[k].cp_mbs = BENCH_SWEEP_BYTES * 1000 / (now() - t0);

		res[k].lat_ps = bench_chase_n(a, kbs[k] * 1024, BENCH_SWEEP_STEPS, 1, now);
	}
	__asm__ __volatile__("" :: "r" (sum));
}

/* The write kernel of bench_sweep() alone: store 64-bit words over kb KiB of a until bytes are written */
static inline void bench_write_n(unsigned long *a, unsigned long kb, unsigned long bytes)
{
	const unsigned long n = kb * 1024 / sizeof(unsigned long);
	unsigned long i, r, reps = bytes / (kb * 1024);

	for (r = 0; r < reps; r++)
		for (i = 0; i < n; i++)
			((volatile unsigned long *)a)[i] = r;
}

/* Write kernel for comparing physical placements: for reps rounds, store a whole 64-byte line per
 * step (8 stores) to the chunk_kb KiB chunks base + order[0..n-1] * chunk_kb KiB in that order. With
 * order = 0, 1, 2, ... the region is written contiguously. Unrolled so that the loop itself can run well
 * above the DRAM bandwidth (about 4 cycles per line), unlike the one-store loops of bench_sweep(),
 * whose speed depended on where the build placed them. Returns MB/s (10^6) written
 */
static inline unsigned long bench_write_chunks(unsigned long *base, const unsigned int *order,
					       unsigned long n, unsigned long chunk_kb,
					       unsigned long reps, bench_clock_t now)
{
	const unsigned long cw = chunk_kb * 1024 / sizeof(unsigned long);
	unsigned long r, c, i, t0;
	volatile unsigned long *p;

	t0 = now();
	for (r = 0; r < reps; r++)
		for (c = 0; c < n; c++) {
			p = base + order[c] * cw;
			for (i = 0; i < cw; i += 8) {
				p[i] = r; p[i + 1] = r; p[i + 2] = r; p[i + 3] = r;
				p[i + 4] = r; p[i + 5] = r; p[i + 6] = r; p[i + 7] = r;
			}
		}
	return reps * n * chunk_kb * 1024 * 1000 / (now() - t0);
}

/* order[0..n-1] = a random permutation of 0..n-1 (seeded), or 0..n-1 in order if !shuffle */
static inline void bench_order(unsigned int *order, unsigned long n, int shuffle)
{
	unsigned long x = 88172645463325252UL, c, j;
	unsigned int tmp;

	for (c = 0; c < n; c++)
		order[c] = c;
	for (c = n - 1; shuffle && c > 0; c--) {
		x ^= x << 13;
		x ^= x >> 7;
		x ^= x << 17;
		j = x % (c + 1);
		tmp = order[c];
		order[c] = order[j];
		order[j] = tmp;
	}
}

#endif /* BENCH_H */
