/* bench-native.c — run the bench.h measurements on Linux on the Pi (native version for the 3-way comparison)
 *
 * Measures with the same functions and the same amounts as rpihello (CONFIG_APPRPIHELLO_BENCH). Built by build-native.sh.
 * "bench-native sweep" runs bench_sweep() only. The CPU frequency printed is the cpufreq value (because the PMU cannot be read from user space).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <linux/dma-heap.h>
#include <time.h>
#include "bench.h"

static unsigned long bench_now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (unsigned long)ts.tv_sec * 1000000000UL + ts.tv_nsec;
}

static unsigned long cpufreq_khz(void)
{
	unsigned long khz = 0;
	FILE *f = fopen("/sys/devices/system/cpu/cpu1/cpufreq/scaling_cur_freq", "r");

	if (f) {
		if (fscanf(f, "%lu", &khz) != 1)
			khz = 0;
		fclose(f);
	}
	return khz;
}

int main(int argc, char *argv[])
{
	unsigned long miters = argc > 1 ? strtoul(argv[1], NULL, 0) : 2000;
	struct bench_stream_res sr;
	unsigned long pw, pw_ns, lat_ps, t0;
	unsigned long *sa, *sb, *sc, *cb;

	printf("  cpu_hz    : %lu (cpufreq)\n", cpufreq_khz() * 1000);
	if (argc > 1 && !strcmp(argv[1], "sweep")) {	/* bench_sweep() only (CONFIG_APPRPIHELLO_BENCH_SWEEP) */
		struct bench_sweep_res res[BENCH_SWEEP_N];
		unsigned long k, *a;

		/* "sweep <node>": allocate from that NUMA node only (pi5 boots with numa=fake=8 and
		 * numa_policy=interleave, which spreads the pages over 8 regions of 1 GiB), the way the
		 * bare-metal Unikraft gets one contiguous region
		 */
		if (argc > 2) {
			unsigned long mask = 1UL << strtoul(argv[2], NULL, 0);

			if (syscall(SYS_set_mempolicy, 2 /* MPOL_BIND */, &mask, 64) != 0) {
				perror("set_mempolicy");
				return 1;
			}
			printf("  mempolicy : bind to node %s\n", argv[2]);
		}
		a = aligned_alloc(4096, BENCH_SWEEP_MAX_KB << 10);

		if (!a)
			return 1;
		bench_sweep(a, bench_now_ns, res);
		for (k = 0; k < BENCH_SWEEP_N; k++)
			printf("  sweep %5lu KiB: lat %lu ps, read %lu, write %lu, copy %lu MB/s\n",
			       res[k].kb, res[k].lat_ps, res[k].rd_mbs, res[k].wr_mbs, res[k].cp_mbs);
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "wrplace")) {	/* write bandwidth by placement (CONFIG_APPRPIHELLO_BENCH_WRPLACE) */
		static const unsigned long kbs[] = {32, 384, 32768};
		static unsigned int order[2048];
		const unsigned long len = 32UL << 20, bytes = 1UL << 30;
		struct dma_heap_allocation_data d = { .len = len, .fd_flags = O_RDWR | O_CLOEXEC };
		unsigned long *heap = aligned_alloc(4096, len), *cma, k, n;
		int fd = open("/dev/dma_heap/linux,cma", O_RDWR);

		if (fd < 0 || ioctl(fd, DMA_HEAP_IOCTL_ALLOC, &d) != 0) {
			perror("dma_heap");
			return 1;
		}
		cma = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, d.fd, 0);
		if (cma == MAP_FAILED || !heap) {
			perror("mmap");
			return 1;
		}
		for (k = 0; k < sizeof(kbs) / sizeof(kbs[0]); k++) {
			n = kbs[k] / 16;
			bench_order(order, n, 0);
			bench_write_chunks(heap, order, n, 16, 1, bench_now_ns);
			bench_write_chunks(cma, order, n, 16, 1, bench_now_ns);
			printf("  wrplace %5lu KiB: pages %lu", kbs[k],
			       bench_write_chunks(heap, order, n, 16, bytes / (kbs[k] * 1024), bench_now_ns));
			printf(", contiguous (CMA) %lu",
			       bench_write_chunks(cma, order, n, 16, bytes / (kbs[k] * 1024), bench_now_ns));
			bench_order(order, n, 1);
			printf(", CMA shuffled %lu MB/s\n",
			       bench_write_chunks(cma, order, n, 16, bytes / (kbs[k] * 1024), bench_now_ns));
		}
		return 0;
	}
	t0 = bench_now_ns();
	pw = parwork_unit(1, miters * 1000000UL);
	pw_ns = bench_now_ns() - t0;
	printf("  parwork   : %lu Miters, %lu us, result 0x%016lx\n", miters, pw_ns / 1000, pw);

	sa = aligned_alloc(4096, (size_t)BENCH_STREAM_MB << 20);
	sb = aligned_alloc(4096, (size_t)BENCH_STREAM_MB << 20);
	sc = aligned_alloc(4096, (size_t)BENCH_STREAM_MB << 20);
	cb = aligned_alloc(4096, (size_t)BENCH_CHASE_MB << 20);
	if (!sa || !sb || !sc || !cb)
		return 1;
	bench_stream(sa, sb, sc, bench_now_ns, &sr);
	printf("  stream    : copy %lu, scale %lu, add %lu, triad %lu MB/s\n",
	       sr.copy_mbs, sr.scale_mbs, sr.add_mbs, sr.triad_mbs);
	lat_ps = bench_chase(cb, bench_now_ns);
	printf("  chase     : %lu ps per load (%lu MiB)\n", lat_ps, BENCH_CHASE_MB);
	printf("  cpu_hz_end: %lu (cpufreq)\n", cpufreq_khz() * 1000);
	return 0;
}
