#!/usr/bin/env bash
# vfs-3way.sh — run vfsbench.c on Linux native (tmpfs and ext4), Unikraft KVM and Unikraft bare metal (ramfs), REPS rounds
#
#   bash build-native.sh && bash build.sh qemu-virt && bash build.sh rpi && bash vfs-3way.sh
#
# Native and KVM on one core (taskset -c 1), governor performance only while measuring. Log: evidence/vfs3way-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
REPS="${REPS:-3}"
SUF="${SUF:-}"	# image suffix: -dcache for the defconfigs with the cache of unused dentries (2026-11-07)
BP=../rpi-baremetal-port
O="evidence/vfs3way$SUF-$(date +%Y%m%d-%H%M).txt"
gov() { ssh "$PI" "echo $1 | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"; }
GOV0=$(ssh "$PI" cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)
trap 'gov "$GOV0"' EXIT
{
echo "# vfsbench on $PI ($(ssh "$PI" uname -r)), $(date '+%F %H:%M'), REPS=$REPS: $(shasum -a 256 native/vfsbench build-artifacts/vfs_qemu-virt$SUF.img build-artifacts/vfs_rpi$SUF.img | awk '{printf "%s %s, ", substr($1, 1, 12), $2}')"
for r in $(seq "$REPS"); do
    scp -q native/vfsbench build-artifacts/vfs_qemu-virt$SUF.img "$PI":/tmp/	# again each round: the bare-metal run empties /tmp
    gov performance
    echo "### native tmpfs (/tmp) rep=$r"; ssh "$PI" taskset -c 1 /tmp/vfsbench /tmp | grep "VFS: [a-z]"
    echo "### native ext4 (home) rep=$r"; ssh "$PI" 'taskset -c 1 /tmp/vfsbench $HOME' | grep "VFS: [a-z]"
    echo "### kvm ramfs rep=$r"; ssh "$PI" "taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 256M -display none -monitor none -no-reboot -nic none -serial stdio -kernel /tmp/vfs_qemu-virt$SUF.img" | tr -d '\r' | grep -a "VFS: [a-z]"
    gov "$GOV0"
    echo "### baremetal ramfs rep=$r"
    (cd $BP && bash pi-checkpoints.sh ../rpi-vfs-port/build-artifacts/vfs_rpi$SUF.img > /dev/null 2>&1)
    res=""
    for _ in $(seq 40); do
        res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < $BP/pi-result.py 2>/dev/null) && [ -n "$res" ] && break
        sleep 15
    done
    echo "${res:-FAILED}"
done
} | tee "$O"
