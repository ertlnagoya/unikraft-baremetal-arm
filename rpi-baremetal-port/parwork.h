/* parwork.h — a fixed amount of CPU-only work, used to check SMP parallel execution
 *
 * Iterates xorshift64* ITERS times and returns the final value. Uses almost no memory
 * (so that contention for cache and bandwidth does not blur the parallel effect). Uses the same function as the native version
 * (parwork-native.c), which determines the time of 1 unit on the Pi.
 */
#ifndef PARWORK_H
#define PARWORK_H

static inline unsigned long parwork_unit(unsigned long seed,
					 unsigned long iters)
{
	unsigned long x = seed | 1;
	unsigned long i;

	for (i = 0; i < iters; i++) {
		x ^= x >> 12;
		x ^= x << 25;
		x ^= x >> 27;
		x *= 0x2545F4914F6CDD1DUL;
		/* Use the value inside the loop so the optimizer does not fold it away */
		__asm__ __volatile__("" : "+r" (x));
	}
	return x;
}

#endif /* PARWORK_H */
