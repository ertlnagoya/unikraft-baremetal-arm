#!/usr/bin/env bash
# trace-run.sh — one bare-metal run of the trace build (defconfigs/rpi-trace) with the client capture, then fetch both
# (ARM_NATIVE_BENCHMARK §1.7: where bare metal holds its 8-connection answers, why its 1-connection round trip is longer)
#
#   bash build.sh rpi-trace && bash trace-run.sh            client at its Pi OS moderation
#   CLI_RX=1 bash trace-run.sh                                the client's eth0 rx-usecs set to 1 for the run (put back to 49)
#   IMG=build-artifacts/memcached_rpi-trace-amp.img bash trace-run.sh   another trace build
# Output (OUT, default /tmp/mc-trace-<datetime>): trace.bin (pi-trace.py), gem-regs.txt (pi-dump.py), capture.out (the client's /tmp/mc-capture.out), and the
# usual evidence/baremetal-<datetime>.txt. Analyze with python3 trace-analyze.py <OUT>.
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
CLIENT_HOST="${CLIENT_HOST:-pi5b}"
OUT="${OUT:-/tmp/mc-trace-$(date +%Y%m%d-%H%M)}"
mkdir -p "$OUT"
if [ -n "${CLI_RX:-}" ]; then
    trap 'ssh "$CLIENT_HOST" "sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49"' EXIT
    ssh "$CLIENT_HOST" "sudo ethtool -C eth0 rx-usecs $CLI_RX tx-usecs 49"
fi
CAPTURE=1 TRYBOOT_EXTRA="${TRYBOOT_EXTRA:-pciex4_reset=0 arm_freq_min=2400}" bash run-baremetal.sh "${IMG:-build-artifacts/memcached_rpi-trace.img}" > /dev/null 2>&1
l=$(ls -t evidence/baremetal-2*.txt | head -1)
ssh "$PI" "sudo python3 -" < ../rpi-baremetal-port/pi-trace.py > "$OUT/trace.bin"
ssh "$PI" "sudo python3 -" < ../rpi-baremetal-port/pi-dump.py > "$OUT/gem-regs.txt"	# the GEM registers at the end (rp1gem.c)
scp -q "$CLIENT_HOST":/tmp/mc-capture.out "$OUT/capture.out"
cp "$l" "$OUT/"
echo "$l -> $OUT ($(wc -c < "$OUT/trace.bin") bytes of trace, client rx-usecs ${CLI_RX:-49})"
