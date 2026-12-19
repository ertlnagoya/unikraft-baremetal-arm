#!/usr/bin/env bash
# kvm-local.sh — where the packet work of the KVM runs goes (ARM_NATIVE_BENCHMARK §1.5): run the guest (memcached_qemu-virt.img) on the Pi
# and the client on the Pi's own cores 2 and 3 through a private tap, in three modes (kvm-local-pi.sh): the whole QEMU on core 1 (as
# run-kvm.sh), only the vCPU on core 1, and native memcached on core 1 over loopback. Needs no other machine.
#
#   bash build.sh qemu-virt && bash build-native.sh && bash kvm-local.sh
#
# Log: evidence/kvm-local-<datetime>.txt. The client is the Pi itself, so the req/s are not compared with run-kvm.sh or run-native.sh.
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
IMG="${1:-build-artifacts/memcached_qemu-virt.img}"
O="evidence/kvm-local-$(date +%Y%m%d-%H%M).txt"
scp -q "$IMG" "$PI":/tmp/memcached_kvml.img && scp -q native/memcached "$PI":/tmp/memcached &&
    scp -q kvm-local-pi.sh memcached-load.py "$PI":/tmp/ || { echo "scp failed"; exit 1; }
{
echo "# memcached KVM with the client on the Pi itself (private tap + vhost-net, 1 vCPU; client memcached-load.py on cores 2,3), $(date '+%Y-%m-%d %H:%M'), $PI ($(ssh "$PI" uname -r)), $IMG ($(shasum -a 256 "$IMG" | cut -c1-12))"
for m in one split native; do
    echo "## mode $m"
    ssh "$PI" bash /tmp/kvm-local-pi.sh /tmp/memcached_kvml.img $m
done
} | tee "$O"
