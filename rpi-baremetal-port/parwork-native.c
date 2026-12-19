/* parwork-native.c — measure the time of 1 unit of parwork_unit() on Linux on the Pi */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "parwork.h"

int main(int argc, char *argv[])
{
	unsigned long iters = argc > 1 ? strtoul(argv[1], NULL, 0) : 1000000000UL;
	struct timespec t0, t1;
	unsigned long r;

	clock_gettime(CLOCK_MONOTONIC, &t0);
	r = parwork_unit(1, iters);
	clock_gettime(CLOCK_MONOTONIC, &t1);
	printf("iters=%lu result=0x%016lx time=%.3f s\n", iters, r,
	       (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9);
	return 0;
}
