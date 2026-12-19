#!/usr/bin/env bash
# run-qemu.sh <name>: run build-artifacts/pse51test_<name>.img on QEMU virt (TCG) and keep the console log in evidence/
# EL2 entry by default. Upstream 0.21.0 has no EL2 entry (patch 01 here adds it), so run it with VIRT_OPTS= (EL1 entry)
set -u
cd "$(dirname "$0")"
N="${1:?usage: run-qemu.sh <name>}"
L="evidence/qemu-$N.log"
timeout 120 qemu-system-aarch64 -accel tcg -machine "virt${VIRT_OPTS-,virtualization=on}" -cpu cortex-a72 -m 512 \
    -display none -monitor none -no-reboot -net none -serial stdio \
    -kernel "build-artifacts/pse51test_$N.img" > "$L" 2>&1
echo "exit=$? log=$L"
grep -a "PSE51" "$L"
