/* maintime.c — LD_PRELOAD shim for the native side of the SQLite comparison (ARM_NATIVE_BENCHMARK §5.5, "what is measured"):
 * prints to stderr the time from just before main (constructor) to the end of the process (destructor), the native counterpart of
 * what the Unikraft builds report (all of speedtest1's main, rpi-sqlite-port/main_wrap.c), next to speedtest1's own TOTAL
 *
 *   gcc -O2 -shared -fPIC -o maintime.so maintime.c
 *   LD_PRELOAD=./maintime.so ./speedtest1 ...      → "maintime_ns=<n>" on stderr
 */
#include <stdio.h>
#include <time.h>

static struct timespec t0;

__attribute__((constructor)) static void start(void)
{
	clock_gettime(CLOCK_MONOTONIC, &t0);
}

__attribute__((destructor)) static void stop(void)
{
	struct timespec t1;

	clock_gettime(CLOCK_MONOTONIC, &t1);
	fprintf(stderr, "maintime_ns=%lld\n",
		(long long)(t1.tv_sec - t0.tv_sec) * 1000000000LL + (t1.tv_nsec - t0.tv_nsec));
}
