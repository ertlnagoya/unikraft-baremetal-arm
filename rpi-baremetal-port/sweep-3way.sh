#!/usr/bin/env bash
# sweep-3way.sh — read latency and read, write and copy bandwidth by working-set size (bench_sweep in bench.h)
# on Linux native, Unikraft + QEMU/KVM and Unikraft bare metal on the same Pi 5 (pi5), to see at which
# cache level bare metal and KVM differ (ARM_NATIVE_BENCHMARK §4.4)
#
#   bash sweep-3way.sh native|kvm|baremetal
#
# Prerequisites (Mac side): build-native.sh (native/bench-native-ukflags), build.sh qemu-virt-sweep rpi-sweep
# IMG picks another bare-metal build: rpi-sweep-smp (the other 3 cores started first and left idle),
# rpi-sweep-armmax (the maximum ARM clock asked for through the mailbox first, as Linux cpufreq does)
# 1 core (native and KVM use taskset -c 1, KVM -m 3G as for speedtest1). The governor is performance for
# native and KVM only. Repetitions REPS (default 2). Records go to evidence/sweep-3way-<datetime>-<kind>.txt,
# one line per working set: "<kind> rep=<n> kb=<KiB> lat_ps=... rd=... wr=... cp=..." (MB/s)
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
REPS="${REPS:-2}"
IMG="${IMG:-rpi-sweep}"
KIND="${1:?usage: sweep-3way.sh native|kvm|baremetal}"
OUT="evidence/sweep-3way-$(date +%Y%m%d-%H%M)-$KIND.txt"
log() { echo "$*" | tee -a "$OUT"; }
governor() { ssh "$PI" "echo $1 | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"; }
# "  sweep    16 KiB: lat 1667 ps, read 1, write 2, copy 3 MB/s" -> "kb=16 lat_ps=1667 rd=1 wr=2 cp=3"
fmt() { sed -nE 's/.*sweep +([0-9]+) KiB: lat ([0-9]+) ps, read ([0-9]+), write ([0-9]+), copy ([0-9]+) MB\/s.*/kb=\1 lat_ps=\2 rd=\3 wr=\4 cp=\5/p'; }

log "# sweep-3way $KIND$([ "$KIND" = baremetal ] && echo " ($IMG)") $(date '+%Y-%m-%d %H:%M:%S') on $PI ($(ssh "$PI" uname -r)), temp $(ssh "$PI" vcgencmd measure_temp)"
case "$KIND" in
native|kvm)
    GOV0=$(ssh "$PI" cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)
    trap 'governor "$GOV0"' EXIT
    governor performance
    if [ "$KIND" = native ]; then
        scp -q native/bench-native-ukflags "$PI":/tmp/
        CMD="taskset -c 1 /tmp/bench-native-ukflags sweep"
    else
        scp -q build-artifacts/rpihello_qemu-virt-sweep.img "$PI":/tmp/
        CMD="timeout 600 taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 3G -display none -monitor none -no-reboot -net none -serial stdio -kernel /tmp/rpihello_qemu-virt-sweep.img"
    fi
    for r in $(seq "$REPS"); do
        ssh "$PI" "$CMD" | tr -d '\r' | fmt | sed "s/^/$KIND rep=$r /" | tee -a "$OUT"
    done
    ;;
baremetal)
    for r in $(seq "$REPS"); do
        bash pi-checkpoints.sh "build-artifacts/rpihello_$IMG.img" >/dev/null 2>&1
        res=""
        for _ in $(seq 60); do
            res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null)
            [ -n "$res" ] && break
            sleep 15
        done
        echo "${res:-FAILED}" | R=$r python3 -c '
import os, sys
kv = dict(l.strip().split("=", 1) for l in sys.stdin if "=" in l)
kbs = sorted({int(k[2:].split("_")[0]) for k in kv if k.startswith("sw")})
print("# cpu_hz=%s cpu_hz_end=%s" % (kv.get("cpu_hz"), kv.get("cpu_hz_end"))
      + "".join(" %s=%s" % (k, kv[k]) for k in ("arm_set_before", "arm_set_after") if k in kv))
for kb in kbs:
    print("baremetal rep=%s kb=%d lat_ps=%s rd=%s wr=%s cp=%s" % (os.environ["R"], kb, kv["sw%d_lat_ps" % kb],
          kv["sw%d_rd" % kb], kv["sw%d_wr" % kb], kv["sw%d_cp" % kb]))
' | tee -a "$OUT"
    done
    ;;
esac
log "# done $(date '+%H:%M:%S')"
