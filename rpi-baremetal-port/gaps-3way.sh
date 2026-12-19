#!/usr/bin/env bash
# gaps-3way.sh — when do the cores stop running our code? gaps.h on Linux native, Unikraft + QEMU/KVM and
# Unikraft bare metal on the same Pi 5 (pi5). All 4 cores spin on the counter for 30 s at the same time and
# record every jump over 100 us (start relative to a common t0, so simultaneous gaps line up)
#
#   bash gaps-3way.sh native|kvm|baremetal
#
# Prerequisites (Mac side): build-native.sh (native/gaps-native), build.sh qemu-virt-gaps-kvm rpi-gaps-result
# The governor is performance for native and KVM only. Repetitions REPS (default 2).
# Records go to evidence/gaps-3way-<datetime>-<kind>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
REPS="${REPS:-2}"
KIND="${1:?usage: gaps-3way.sh native|kvm|baremetal}"
OUT="evidence/gaps-3way-$(date +%Y%m%d-%H%M)-$KIND.txt"
log() { echo "$*" | tee -a "$OUT"; }
governor() { ssh "$PI" "echo $1 | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"; }

log "# gaps-3way $KIND $(date '+%Y-%m-%d %H:%M:%S') on $PI ($(ssh "$PI" uname -r)), 30 s, threshold 100 us"
case "$KIND" in
native)
    GOV0=$(ssh "$PI" cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)
    trap 'governor "$GOV0"' EXIT
    scp -q native/gaps-native "$PI":/tmp/
    governor performance
    for r in $(seq "$REPS"); do
        log "## native rep=$r"
        ssh "$PI" /tmp/gaps-native 30 100 | tee -a "$OUT"
    done
    ;;
kvm)
    GOV0=$(ssh "$PI" cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)
    trap 'governor "$GOV0"' EXIT
    scp -q build-artifacts/rpihello_qemu-virt-gaps-kvm.img "$PI":/tmp/
    governor performance
    Q="taskset -c 0-3 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 4 -m 1G -display none -monitor none -no-reboot -net none -serial stdio"
    for r in $(seq "$REPS"); do
        log "## kvm rep=$r"
        ssh "$PI" "timeout 300 $Q -kernel /tmp/rpihello_qemu-virt-gaps-kvm.img" | tr -d '\r' | grep -a "gaps cpu" | tee -a "$OUT"
    done
    ;;
baremetal)
    for r in $(seq "$REPS"); do
        bash pi-checkpoints.sh build-artifacts/rpihello_rpi-gaps-result.img >/dev/null 2>&1
        res=""
        for _ in $(seq 60); do
            res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null)
            [ -n "$res" ] && break
            sleep 15
        done
        log "## baremetal rep=$r"
        # Unpack the gaps (start in us << 32 | length in us) into the same form as the other two
        echo "${res:-FAILED}" | python3 -c '
import sys, collections
kv = dict(l.strip().split("=", 1) for l in sys.stdin if "=" in l)
for c in range(4):
    g = [int(kv[k]) for k in sorted((k for k in kv if k.startswith("cpu%d_gap" % c)), key=lambda k: int(k.split("gap")[1]))]
    print("core%d count=%s sum_us=%s gaps(ms:us)=%s" % (c, kv.get("cpu%d_count" % c), kv.get("cpu%d_sum_us" % c),
          " ".join("%d:%d" % ((v >> 32) // 1000, v & 0xffffffff) for v in g)))
' | tee -a "$OUT"
        tail -1 evidence/pi-checkpoints.log | sed 's/^/  # /' | tee -a "$OUT" >/dev/null
    done
    ;;
esac
log "# done $(date '+%H:%M:%S')"
