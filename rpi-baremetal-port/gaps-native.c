/* gaps-native.c — gaps.h on Linux: 4 threads pinned to cores 0-3, each spinning for the given seconds
 *
 *   gaps-native <seconds> <threshold in us>
 *
 * Prints, per core, the number and total of the gaps over the threshold and the first GAPS_MAX of them
 * (start in ms from the common start, length in us). Linux's own interrupts and the scheduler show up too.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include "gaps.h"

#define NCORES	4

static unsigned long t0, span, thr, freq;
static struct gaps_res res[NCORES];

static void *thread_main(void *arg)
{
	gaps_spin(t0, span, thr, &res[(long)arg]);
	return NULL;
}

int main(int argc, char *argv[])
{
	unsigned long secs = argc > 1 ? strtoul(argv[1], NULL, 0) : 30;
	unsigned long thr_us = argc > 2 ? strtoul(argv[2], NULL, 0) : 100;
	pthread_t th[NCORES];
	pthread_attr_t attr;
	cpu_set_t set;
	long c;
	unsigned long i;

	__asm__ __volatile__("mrs %0, cntfrq_el0" : "=r" (freq));
	span = secs * freq;
	thr = thr_us * freq / 1000000;
	/* Start a little later so all threads are spinning before t0 */
	t0 = gaps_cntvct() + freq / 10;
	for (c = 0; c < NCORES; c++) {
		pthread_attr_init(&attr);
		CPU_ZERO(&set);
		CPU_SET(c, &set);
		pthread_attr_setaffinity_np(&attr, sizeof(set), &set);
		pthread_create(&th[c], &attr, thread_main, (void *)c);
	}
	for (c = 0; c < NCORES; c++)
		pthread_join(th[c], NULL);
	for (c = 0; c < NCORES; c++) {
		printf("core%ld count=%lu sum_us=%lu max_us=%lu gaps(ms:us)=", c,
		       res[c].count, res[c].sum_ticks * 1000000 / freq,
		       res[c].max_ticks * 1000000 / freq);
		for (i = 0; i < res[c].count && i < GAPS_MAX; i++)
			printf("%lu:%lu ", res[c].start[i] * 1000 / freq,
			       res[c].len[i] * 1000000 / freq);
		printf("\n");
	}
	return 0;
}
