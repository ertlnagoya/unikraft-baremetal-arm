/* rp1gem-lat.h — counters of CONFIG_APPRPINET_RP1GEM_LAT in rp1gem.c (where a request's time goes on bare metal, ARM_NATIVE_BENCHMARK §1.6) */
#ifndef RP1GEM_LAT_H
#define RP1GEM_LAT_H
#include <uk/arch/types.h>

struct rp1gem_lat {
	__u64 area;		/* integral of TCP data frames in flight (in - out) over time, ns */
	long inflight;
	unsigned long rx_frames, rx_data, tx_frames, tx_data;
	unsigned long irq2rx_n;
	__u64 irq2rx_ns;	/* RX interrupt -> RX thread takes the first frame */
	unsigned long stall_n[3];
	__u64 stall_ns[3];	/* frame handed to the GEM -> re-kick of the stalled TX, by caller: recv, interrupt, kicker */
};

void rp1gem_lat_get(struct rp1gem_lat *l);
#endif /* RP1GEM_LAT_H */
