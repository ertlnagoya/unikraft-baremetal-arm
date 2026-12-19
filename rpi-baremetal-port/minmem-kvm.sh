#!/usr/bin/env bash
# minmem-kvm.sh — check, per allocator, the guest memory (-m) with which speedtest1 size 400 runs on KVM
#
#   bash minmem-kvm.sh "tlsf-quiet 320M" "tlsf-quiet 384M" "quiet 896M" "quiet 960M" ...
#
# Arguments are pairs of "image label (../rpi-sqlite-port/build-artifacts/sqlite_qemu-virt-<label>.img) and -m".
# Each point once. For quiet builds, success if the result line (P2: done) appears, failure otherwise. The reason for failure
# is not visible in quiet builds, so check once with the stats builds that print logs (stats, tlsf-stats)
# (on 2026-10-24, both were speedtest1 "SQL error: out of memory").
# Records go to evidence/alloc-3way-<datetime>-minmem-kvm.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
SQ=../rpi-sqlite-port
OUT="evidence/alloc-3way-$(date +%Y%m%d-%H%M)-minmem-kvm.txt"
echo "# Guest memory (-m) with which speedtest1 size 400 runs on KVM, $(date '+%Y-%m-%d %H:%M'), $PI" | tee -a "$OUT"
for t in "$@"; do
    set -- $t
    scp -q "$SQ/build-artifacts/sqlite_qemu-virt-$1.img" "$PI":/tmp/
    o=$(ssh "$PI" "timeout 300 taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m $2 -display none -monitor none -no-reboot -net none -serial stdio -kernel /tmp/sqlite_qemu-virt-$1.img -append 'speedtest1 -- --memdb --size 400 --testset main'; echo qemu_rc=\$?" 2>&1 | tr -d '\r\0')
    echo "$1 -m $2: $(echo "$o" | grep -ao 'P2: done rc=[0-9]* wall[_a-z]*=[0-9]*' | head -1) $(echo "$o" | grep -ao 'out of memory' | head -1) $(echo "$o" | grep -ao 'qemu_rc=[0-9]*')" | tee -a "$OUT"
done
