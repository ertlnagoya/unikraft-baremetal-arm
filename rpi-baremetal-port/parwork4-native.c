/* parwork4-native.c — the same work as rpihello's parwork test (4 units of parwork_unit()) on Linux
 *
 *   parwork4-native <cores 1|4> <Miters>
 *
 * cores 4: one thread per unit, pinned to cores 0-3 (unit u on core u, like rpihello on bare metal).
 * cores 1: the 4 units one after another in the calling thread (pin it with taskset).
 * Prints the total time, the time of each unit and whether all results are the same.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "parwork.h"

#define UNITS	4

static unsigned long iters;
static unsigned long result[UNITS];
static unsigned long unit_ns[UNITS];

/* Integers only: built with -mgeneral-regs-only like rpihello */
static unsigned long now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000UL + t.tv_nsec;
}

static void run_unit(long u)
{
	unsigned long t0 = now();

	result[u] = parwork_unit(1, iters);
	unit_ns[u] = now() - t0;
}

static void *thread_main(void *arg)
{
	run_unit((long)arg);
	return NULL;
}

int main(int argc, char *argv[])
{
	int cores = argc > 1 ? atoi(argv[1]) : 4;
	pthread_t th[UNITS];
	pthread_attr_t attr;
	cpu_set_t set;
	unsigned long t0, t1;
	long u;
	int ok = 0;

	iters = (argc > 2 ? strtoul(argv[2], NULL, 0) : 2500) * 1000000UL;
	t0 = now();
	if (cores == 4) {
		for (u = 0; u < UNITS; u++) {
			pthread_attr_init(&attr);
			CPU_ZERO(&set);
			CPU_SET(u, &set);
			pthread_attr_setaffinity_np(&attr, sizeof(set), &set);
			pthread_create(&th[u], &attr, thread_main, (void *)u);
		}
		for (u = 0; u < UNITS; u++)
			pthread_join(th[u], NULL);
	} else {
		for (u = 0; u < UNITS; u++)
			run_unit(u);
	}
	t1 = now();
	for (u = 0; u < UNITS; u++)
		ok += result[u] == result[0];
	printf("cores=%d miters=%lu total_ms=%lu units_ms=%lu,%lu,%lu,%lu same=%d result=0x%016lx\n",
	       cores, iters / 1000000, (t1 - t0) / 1000000,
	       unit_ns[0] / 1000000, unit_ns[1] / 1000000,
	       unit_ns[2] / 1000000, unit_ns[3] / 1000000, ok, result[0]);
	return 0;
}
