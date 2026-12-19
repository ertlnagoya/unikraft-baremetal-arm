#!/usr/bin/env bash
# boot-nozero.sh — what does TLSF's clearing of every memory region cost at boot? speedtest1 size 1 on QEMU + KVM
# with -m 6G, with and without TLSF_NO_AREA_ZERO, alternately. The host measures the whole QEMU run (the guest's own
# clock starts after the allocator is set up, so main_ns does not include the clearing)
#
#   bash boot-nozero.sh
#
# Prerequisite: ../rpi-sqlite-port build.sh qemu-virt-tlsf-memops-ssbs-quiet qemu-virt-tlsf-memops-ssbs-nozero-quiet
# REPS (default 3). Record: evidence/boot-nozero-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
O="evidence/boot-nozero-$(date +%Y%m%d-%H%M).txt"
for v in qemu-virt-tlsf-memops-ssbs-quiet qemu-virt-tlsf-memops-ssbs-nozero-quiet; do
    scp -q ../rpi-sqlite-port/build-artifacts/sqlite_$v.img "$PI":/tmp/
done
{ echo "# QEMU + KVM -m 6G, speedtest1 size 1, whole QEMU run measured on the host (ms), $(date '+%Y-%m-%d %H:%M'), $PI"
  ssh "$PI" "echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null
    for r in \$(seq ${REPS:-3}); do for v in qemu-virt-tlsf-memops-ssbs-quiet qemu-virt-tlsf-memops-ssbs-nozero-quiet; do
        t0=\$(date +%s%N)
        o=\$(taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 6G -display none -monitor none -no-reboot -net none -serial stdio -kernel /tmp/sqlite_\$v.img -append 'speedtest1 -- --memdb --size 1 --testset main' | tr -d '\r\0' | grep -ao 'rc=[0-9]* wall_us=[0-9]* main_ns=[0-9]*')
        echo \"\$v rep=\$r qemu_ms=\$(( (\$(date +%s%N) - t0) / 1000000 )) \$o\"
    done; done
    echo ondemand | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"; } | tee "$O"
