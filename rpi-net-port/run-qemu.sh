#!/usr/bin/env bash
# run-qemu.sh — check rpi-net-port on QEMU on the Mac (HVF, slirp) with legacy and modern virtio-net-pci
#
#   bash run-qemu.sh [image (default build-artifacts/net_qemu-virt.img)]
#
# HTTP, source (256 MiB) and sink (64 MiB) once each. Log: evidence/qemu-<datetime>.txt
set -u
cd "$(dirname "$0")"
IMG="${1:-build-artifacts/net_qemu-virt.img}"
S="${TMPDIR:-/tmp}/run-qemu.$$"
mkdir -p "$S"
O="evidence/qemu-$(date +%Y%m%d-%H%M).txt"
P=
trap 'kill $P 2>/dev/null; rm -f "$S"/legacy.log "$S"/modern.log; rmdir "$S" 2>/dev/null' EXIT
{
echo "# rpi-net-port on QEMU/HVF (slirp), $(date '+%Y-%m-%d %H:%M'), $(qemu-system-aarch64 --version | head -1), $IMG ($(shasum -a 256 "$IMG" | cut -c1-12))"
for mode in legacy modern; do
    opt=""; [ $mode = modern ] && opt=",disable-legacy=on"
    L="$S/$mode.log"; : > "$L"
    qemu-system-aarch64 -accel hvf -cpu host -M virt -smp 1 -m 512M -display none -monitor none -no-reboot \
        -serial file:"$L" \
        -netdev user,id=n0,hostfwd=tcp:127.0.0.1:18080-:8080,hostfwd=tcp:127.0.0.1:15001-:5001,hostfwd=tcp:127.0.0.1:15002-:5002 \
        -device virtio-net-pci,netdev=n0$opt -kernel "$IMG" -append "rpinet" >/dev/null 2>&1 &
    P=$!
    for _ in $(seq 20); do sleep 1; grep -aq "P4: listening" "$L" 2>/dev/null && break; done
    echo "== $mode: http=$(curl -s -m 5 http://127.0.0.1:18080/ | head -c 8) source=$(nc -w 10 127.0.0.1 15002 < /dev/null | wc -c | tr -d ' ') bytes"
    dd if=/dev/zero bs=1m count=64 2>/dev/null | nc -w 3 127.0.0.1 15001
    sleep 2
    tr -d '\r\0' < "$L" | grep -a "P4: s\|refused"
    kill $P; wait $P 2>/dev/null; P=
done
} | tee "$O"
