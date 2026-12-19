#!/usr/bin/env bash
# intmod-ab.sh — can one 800 ns step of RX interrupt moderation in GEM INTMOD replace the kicker thread's RX wake-up (README §4.4 items 11
# and 14, ARM_NATIVE_BENCHMARK §1.7)? Boots the count-only builds in turn (the kicker counts RX frames left in the ring but does not wake
# the RX thread; it still re-kicks stalled TX):
#   rpi-rxcount          INTMOD left at 0 (as the firmware leaves it)
#   rpi-rxcount-intmod1  INTMOD RX field 1 (CONFIG_APPRPINET_RP1GEM_INTMOD_RX=1)
# and measures each with the common client (CLIENT=compare, compare-remote.sh on CLIENT_HOST): the reconnect-per-request line
# (wrk -c1 Connection: close) shows the about 120-200 ms stalls in its p99, and the counters show frames left in the ring.
#   bash intmod-ab.sh            REPS=3, BUILDS="rpi-rxcount rpi-rxcount-intmod1", TRYBOOT_EXTRA="pciex4_reset=0 arm_freq_min=2400"
# Summary: evidence/intmod-ab-<datetime>.txt (per-run logs: evidence/compare-baremetal-<datetime>.txt)
set -u
cd "$(dirname "$0")"
REPS="${REPS:-3}"
BUILDS="${BUILDS:-rpi-rxcount rpi-rxcount-intmod1}"
export CLIENT=compare CLIENT_HOST="${CLIENT_HOST:-pi5b}" TRYBOOT_EXTRA="${TRYBOOT_EXTRA:-pciex4_reset=0 arm_freq_min=2400}"
O="evidence/intmod-ab-$(date +%Y%m%d-%H%M).txt"
echo "# INTMOD 0 vs 1 step, count-only kicker, $(date '+%F %T'), client $CLIENT_HOST, REPS=$REPS, tryboot.txt + $TRYBOOT_EXTRA" | tee "$O"
for b in $BUILDS; do echo "# $b: $(shasum -a 256 "build-artifacts/net_$b.img" | cut -c1-12)" | tee -a "$O"; done
echo "# columns: build | wrk -c1 close (reconnect per request) | keep-alive c1, c8 req/s | gem_intmod kicker_rx kicker_rx_lost kicker_rx_stale irq_rx rx_frames | log" | tee -a "$O"
for r in $(seq "$REPS"); do
    for b in $BUILDS; do
        bash run-baremetal.sh "build-artifacts/net_$b.img" > /dev/null 2>&1
        l=$(ls -t evidence/compare-baremetal-2*.txt | head -1)
        c=$(grep -a '^wrk -t1 -c1 close' "$l" | sed 's/^wrk -t1 -c1 close: *//; s/ errors=.*//')
        k1=$(grep -a '^wrk -t1 -c1 keep-alive' "$l" | grep -o 'req_per_s=[0-9.]*')
        k8=$(grep -a '^wrk -t2 -c8 keep-alive' "$l" | grep -o 'req_per_s=[0-9.]*')
        g=$(grep -a '^result' "$l" | grep -o 'gem_intmod=[0-9]*\|gem_kicker_rx=[0-9]*\|gem_kicker_rx_lost=[0-9]*\|gem_kicker_rx_stale=[0-9]*\|gem_irq_rx=[0-9]*\|gem_rx_frames=[0-9]*' | tr '\n' ' ')
        echo "r$r $b | $c | c1 $k1 c8 $k8 | ${g:-no result} | $l" | tee -a "$O"
    done
done
