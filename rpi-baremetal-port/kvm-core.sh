#!/usr/bin/env bash
# kvm-core.sh — does the core matter? speedtest1 size 400 on QEMU + KVM pinned to core 0 (where bare metal runs)
# and to core 1 (where the other KVM measurements run), alternately (ARM_NATIVE_BENCHMARK §4.4)
#
#   bash kvm-core.sh [config (default qemu-virt-tlsf-memops-ssbs-quiet)]
#
# Prerequisite: ../rpi-sqlite-port build.sh <config>. REPS (default 3). Record: evidence/kvmcore-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
V="${1:-qemu-virt-tlsf-memops-ssbs-quiet}"
A="--memdb --size 400 --testset main"
O="evidence/kvmcore-$(date +%Y%m%d-%H%M).txt"
scp -q ../rpi-sqlite-port/build-artifacts/sqlite_$V.img "$PI":/tmp/
{ echo "# KVM core 0 vs core 1, speedtest1 size 400, $V, $(date '+%Y-%m-%d %H:%M'), $PI"
  ssh "$PI" "echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null
    for r in \$(seq ${REPS:-3}); do for c in 0 1; do
        echo \"core\$c rep=\$r \$(taskset -c \$c qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 3G -display none -monitor none -no-reboot -net none -serial stdio -kernel /tmp/sqlite_$V.img -append 'speedtest1 -- $A' | tr -d '\r\0' | grep -ao 'rc=[0-9]* wall_us=[0-9]* main_ns=[0-9]*\|addr_[a-z]*=0x[0-9a-f]*' | tr '\n' ' ')\"
    done; done
    echo ondemand | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"; } | tee "$O"
