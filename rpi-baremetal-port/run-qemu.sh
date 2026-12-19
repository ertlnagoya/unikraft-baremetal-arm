#!/usr/bin/env bash
# run-qemu.sh — run rpihello on QEMU for a fixed time and save the serial output to a log
#
#   bash run-qemu.sh <seconds> <log> <qemu args...>
# Example:
#   bash run-qemu.sh 20 evidence/virt-el2.log -M virt,virtualization=on,gic-version=2 \
#        -cpu cortex-a72 -m 512M -kernel build-artifacts/rpihello_qemu-virt.img
set -u
SECS="$1"; LOG="$2"; shift 2
mkdir -p "$(dirname "$LOG")"
qemu-system-aarch64 -accel tcg -display none -monitor none -no-reboot \
    -serial "file:$LOG" "$@" &
PID=$!
for _ in $(seq "$SECS"); do
    sleep 1
    kill -0 "$PID" 2>/dev/null || break
    grep -q "P1: OK" "$LOG" 2>/dev/null && { sleep 1; break; }
done
kill "$PID" 2>/dev/null && echo "[run-qemu] stopped after ${SECS}s or on P1: OK"
wait "$PID" 2>/dev/null
tr -d '\r' < "$LOG"
