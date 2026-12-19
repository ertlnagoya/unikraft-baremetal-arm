#!/usr/bin/env bash
# intmod-ab.sh — does bare metal's 8-connection memcached (0.59x native) change with one 800 ns step of RX interrupt moderation in GEM
# INTMOD (ARM_NATIVE_BENCHMARK §1.7)? With the client's own moderation lowered (2026-11-05 11:33-11:51) the bare-metal answers still
# reached the client in groups of 8, the first answer 56 us after the latest request although the earliest left 110 us before it: the
# server holds answers until the last request arrives. Linux with moderation 0 leaves a frame that arrives shortly after another in the
# ring without an interrupt; the bare-metal driver also runs with INTMOD 0.
# Boots build-artifacts/memcached_<b>.img for each b in BUILDS (default "rpi rpi-intmod1"), REPS times in turn, client at its Pi OS
# moderation. CAPTURE=1 is passed on; then the client capture is copied to CAPDIR (default /tmp, gzipped; not kept in the repository)
# and analyzed with capture-groups.py.
# Also used for other pairs of builds, e.g. BUILDS="rpi rpi-amp" (the GEM's AXI maximum pipeline, 2026-11-05 afternoon).
# Summary: evidence/intmod-ab-<datetime>.txt
set -u
cd "$(dirname "$0")"
REPS="${REPS:-2}"
BUILDS="${BUILDS:-rpi rpi-intmod1}"
CLIENT_HOST="${CLIENT_HOST:-pi5b}"
export TRYBOOT_EXTRA="${TRYBOOT_EXTRA:-pciex4_reset=0 arm_freq_min=2400}"
O="evidence/intmod-ab-$(date +%Y%m%d-%H%M).txt"
echo "# memcached bare metal, builds $BUILDS, $(date '+%F %T'), client $CLIENT_HOST ($(ssh "$CLIENT_HOST" "sudo ethtool -c eth0 | grep -E '^rx-usecs:' | tr -s '\t ' ' '")), REPS=$REPS${CAPTURE:+, CAPTURE}, tryboot.txt + $TRYBOOT_EXTRA" | tee "$O"
for b in $BUILDS; do echo "# $b: $(shasum -a 256 "build-artifacts/memcached_$b.img" | cut -c1-12)" | tee -a "$O"; done
for r in $(seq "$REPS"); do
    for b in $BUILDS; do
        bash run-baremetal.sh "build-artifacts/memcached_$b.img" > /dev/null 2>&1
        l=$(ls -t evidence/baremetal-2*.txt | head -1)
        echo "r$r $b | $(grep -a -o 'c[18] get: req_per_s=[0-9]*' "$l" | tr '\n' ' ')| $(grep -a '^result' "$l" | grep -o 'gem_intmod=[0-9]*\|gem_amp=[0-9]*\|gem_tx_rekick=[0-9]*\|gem_kicker_rx=[0-9]*\|gem_kicker_rx_lost=[0-9]*\|gem_irq_rx=[0-9]*\|gem_rx_frames=[0-9]*' | tr '\n' ' ')| $l" | tee -a "$O"
        if [ "${CAPTURE:-}" = 1 ]; then
            c="${CAPDIR:-/tmp}/mc-capture-${l#evidence/baremetal-}"; c="${c%.txt}.out"
            scp -q "$CLIENT_HOST":/tmp/mc-capture.out "$c" && gzip -f "$c"
            grep -a '^capture c' "$l" | sed 's/^/   /' | tee -a "$O"
            python3 capture-groups.py <(gzip -dc "$c.gz") | grep -E '^answers in gap<=2|^groups' | sed 's/^/   /' | tee -a "$O"
        fi
    done
done
