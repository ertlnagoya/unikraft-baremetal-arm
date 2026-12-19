#!/usr/bin/env bash
# gap-pairs-bm.sh — bare metal: with GEM INTMOD 0 and one 800 ns step, is the second of two UDP datagrams sent d us apart left in the
# receive ring (ARM_NATIVE_BENCHMARK §1.7)? Native Linux with moderation 0 leaves it at d = 36 us in 16% of the pairs
# (../rpi-baremetal-port/tools/gap-pairs.sh). Boots the count-only trace builds in turn (the kicker counts frames left in the ring
# and does not wake the RX thread, so a left frame waits for the next pair, SPACING us later), sends the pairs from CLIENT_HOST,
# and reads the per-frame trace (when each datagram was taken from the ring).
#   bash build.sh rpi-rxcount-trace && bash build.sh rpi-rxcount-intmod1-trace && bash gap-pairs-bm.sh
# Summary: evidence/gap-pairs-bm-<datetime>.txt (per-run logs evidence/gap-baremetal-<datetime>.txt; traces in TRDIR, default /tmp)
set -u
cd "$(dirname "$0")"
REPS="${REPS:-1}"
BUILDS="${BUILDS:-rpi-rxcount-trace rpi-rxcount-intmod1-trace}"
export CLIENT=gap CLIENT_HOST="${CLIENT_HOST:-pi5b}" TRYBOOT_EXTRA="${TRYBOOT_EXTRA:-pciex4_reset=0 arm_freq_min=2400}"
export GAPS="${GAPS:-0,2,4,6,8,10,12,15,20,25,30,35,40,50,60}" PAIRS="${PAIRS:-1000}" SPACING="${SPACING:-3000}"
TRDIR="${TRDIR:-/tmp}"
O="evidence/gap-pairs-bm-$(date +%Y%m%d-%H%M).txt"
echo "# gap pairs on bare metal, $(date '+%F %T'), client $CLIENT_HOST, GAPS=$GAPS PAIRS=$PAIRS SPACING=$SPACING us, tryboot.txt + $TRYBOOT_EXTRA" | tee "$O"
for b in $BUILDS; do echo "# $b: $(shasum -a 256 "build-artifacts/net_$b.img" | cut -c1-12)" | tee -a "$O"; done
for r in $(seq "$REPS"); do
    for b in $BUILDS; do
        tr="$TRDIR/gap-trace-$b-$(date +%Y%m%d-%H%M%S).bin"
        TRACE_OUT="$tr" bash run-baremetal.sh "build-artifacts/net_$b.img" > /dev/null 2>&1
        l=$(ls -t evidence/gap-baremetal-2*.txt | head -1)
        echo "## r$r $b ($l): $(grep -a '^result' "$l" | grep -o 'gem_intmod=[0-9]*\|gem_kicker_rx_lost=[0-9]*\|gem_kicker_rx_stale=[0-9]*\|gem_rcomp_[a-z_]*=[0-9]*\|gem_trace_n=[0-9]*' | tr '\n' ' ')" | tee -a "$O"
        grep -a '^sent gap' "$l" | sed 's/^/   /' | tee -a "$O"
        python3 ../rpi-baremetal-port/tools/gap-pairs-trace.py "$tr" "$GAPS" "$PAIRS" | sed 's/^/   /' | tee -a "$O"
    done
done
