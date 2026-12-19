/* gaps.h — find the moments when a core stops running our code
 *
 * Each core spins for a fixed time reading the generic timer counter (CNTVCT_EL0) and records every
 * jump between two consecutive reads longer than a threshold: an interrupt, an exception to a higher
 * exception level, or the core being held by something else. Uses no memory in the loop. The same
 * function runs in rpihello (bare metal, KVM) and in gaps-native.c (Linux), so the results compare.
 */
#ifndef GAPS_H
#define GAPS_H

#define GAPS_MAX	16	/* gaps recorded per core (all are counted) */

struct gaps_res {
	unsigned long count;		/* gaps longer than the threshold */
	unsigned long sum_ticks;	/* their total length */
	unsigned long max_ticks;
	unsigned long start[GAPS_MAX];	/* ticks from t0 to the start of the gap */
	unsigned long len[GAPS_MAX];	/* ticks */
};

static inline unsigned long gaps_cntvct(void)
{
	unsigned long v;

	__asm__ __volatile__("isb; mrs %0, cntvct_el0" : "=r" (v) :: "memory");
	return v;
}

/* Spin from t0 until t0 + span ticks, recording jumps over thr ticks */
static inline void gaps_spin(unsigned long t0, unsigned long span,
			     unsigned long thr, struct gaps_res *r)
{
	unsigned long prev, now, d;

	r->count = r->sum_ticks = r->max_ticks = 0;
	/* wait for the common start, so that all cores measure the same interval */
	while ((long)((prev = gaps_cntvct()) - t0) < 0)
		;
	while (prev - t0 < span) {
		now = gaps_cntvct();
		d = now - prev;
		if (d > thr) {
			if (r->count < GAPS_MAX) {
				r->start[r->count] = prev - t0;
				r->len[r->count] = d;
			}
			r->count++;
			r->sum_ticks += d;
			if (d > r->max_ticks)
				r->max_ticks = d;
		}
		prev = now;
	}
}

#endif /* GAPS_H */
