#!/usr/bin/env bash
# intmod-ab.sh — can one 800 ns step of RX interrupt moderation in GEM INTMOD replace the kicker thread's RX wake-up on bare metal
# (ARM_NATIVE_BENCHMARK §1.7, ../rpi-net-port README §4.4 items 11 and 14)? Native Linux with moderation 0 stalls about 200 ms on this
# test (1 connection through HAProxy, the backend closing each connection): the backend's FIN, arriving 47-50 us after its body, waits in
# the ring with no interrupt. One step avoids it there. Boots, in turn (REPS times), the builds where the kicker only counts RX frames
# left in the ring and does not wake the RX thread (it still re-kicks stalled TX):
#   rpi-rxcount          INTMOD left at 0
#   rpi-rxcount-intmod1  INTMOD RX field 1 (CONFIG_APPRPINET_RP1GEM_INTMOD_RX=1)
# Summary: evidence/intmod-ab-<datetime>.txt (per-run logs: evidence/baremetal-<datetime>.txt)
set -u
cd "$(dirname "$0")"
REPS="${REPS:-2}"
BUILDS="${BUILDS:-rpi-rxcount rpi-rxcount-intmod1}"
export CLIENT_HOST="${CLIENT_HOST:-pi5b}" TRYBOOT_EXTRA="${TRYBOOT_EXTRA:-pciex4_reset=0 arm_freq_min=2400}"
O="evidence/intmod-ab-$(date +%Y%m%d-%H%M).txt"
echo "# haproxy bare metal, INTMOD 0 vs 1 step, count-only kicker, $(date '+%F %T'), client $CLIENT_HOST, REPS=$REPS, tryboot.txt + $TRYBOOT_EXTRA" | tee "$O"
for b in $BUILDS; do echo "# $b: $(shasum -a 256 "build-artifacts/haproxy_$b.img" | cut -c1-12)" | tee -a "$O"; done
echo "# columns: build | wrk -t1 -c1 through haproxy | wrk -t2 -c8 through haproxy | gem_intmod kicker_rx kicker_rx_lost kicker_rx_stale irq_rx rx_frames | log" | tee -a "$O"
for r in $(seq "$REPS"); do
    for b in $BUILDS; do
        bash run-baremetal.sh "build-artifacts/haproxy_$b.img" > /dev/null 2>&1
        l=$(ls -t evidence/baremetal-2*.txt | head -1)
        c1=$(grep -a '^wrk -t1 -c1 keep-alive (through' "$l" | sed 's/^[^:]*: *//; s/ errors=.*//')
        c8=$(grep -a '^wrk -t2 -c8 keep-alive (through' "$l" | sed 's/^[^:]*: *//; s/ errors=.*//')
        g=$(grep -a '^result' "$l" | grep -o 'gem_intmod=[0-9]*\|gem_kicker_rx=[0-9]*\|gem_kicker_rx_lost=[0-9]*\|gem_kicker_rx_stale=[0-9]*\|gem_irq_rx=[0-9]*\|gem_rx_frames=[0-9]*' | tr '\n' ' ')
        echo "r$r $b | c1 $c1 | c8 $c8 | ${g:-no result} | $l" | tee -a "$O"
    done
done
