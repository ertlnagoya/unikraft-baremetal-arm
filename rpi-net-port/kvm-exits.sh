#!/usr/bin/env bash
# kvm-exits.sh — how many VM exits does sending cost? Sample the host's KVM exit counters (debugfs) every second
# while run-kvm.sh measures the guest from the wired client, so the exits per second of the source phase (TX at line
# rate) can be set against the frames per second (README §5 item 3)
#
#   CLIENT_HOST=pi5b bash kvm-exits.sh [image]
#
# Record: evidence/kvmexits-<datetime>.txt (the run-kvm.sh log, then one line per second:
# time exits mmio_exit_kernel mmio_exit_user wfi_exit_stat hvc_exit_stat, as totals since boot)
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
O="evidence/kvmexits-$(date +%Y%m%d-%H%M).txt"
# The sampling loop runs on the Pi as root (debugfs); it is passed on stdin and stopped by its pid file
ssh "$PI" 'cat > /tmp/kvmexits-loop.sh' <<'LOOP'
cd /sys/kernel/debug/kvm || exit 1
while :; do
    echo "$(date +%s.%N | cut -c1-14) $(cat exits mmio_exit_kernel mmio_exit_user wfi_exit_stat hvc_exit_stat | tr '\n' ' ')"
    sleep 1
done
LOOP
ssh "$PI" 'sudo rm -f /tmp/kvmexits.log; sudo nohup bash /tmp/kvmexits-loop.sh > /tmp/kvmexits.log 2>&1 & echo $! > /tmp/kvmexits.pid'
bash run-kvm.sh "$@" > "$O.run" 2>&1
ssh "$PI" 'sudo kill $(cat /tmp/kvmexits.pid); rm -f /tmp/kvmexits.pid /tmp/kvmexits-loop.sh'
{ cat "$O.run"; echo "# exit counters, one line per second: time exits mmio_exit_kernel mmio_exit_user wfi_exit_stat hvc_exit_stat"; ssh "$PI" cat /tmp/kvmexits.log; } > "$O"
rm -f "$O.run"
# The 3 seconds with the most mmio_exit_kernel per second (the source phase if TX notifications dominate)
awk '/^[0-9]+\.[0-9]+ [0-9]/{ if (p) printf "%s exits/s=%d mmio_kernel/s=%d mmio_user/s=%d wfi/s=%d\n", $1, $2-p2, $3-p3, $4-p4, $5-p5; p=1; p2=$2; p3=$3; p4=$4; p5=$5 }' "$O" | sort -t= -k3 -n -r | head -3
grep -E '^source|^sink' "$O"
