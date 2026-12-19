#!/usr/bin/env bash
# test-net.sh — check app-net (rpi-net-port's server) on QEMU mps2-an386 from this machine
#
#   bash test-net.sh [defconfig]     (default mps2-an386)
#
# Starts QEMU with user networking (the image gets 10.0.2.15 by DHCP) and forwards
# 127.0.0.1:$PORT_BASE+8080/+5001/+5002 (default 20000: 28080, 25001, 25002) to the server.
# Then: 500 HTTP requests with ab (keep-alive, one connection), 4 MiB into the sink, 4 MiB out of
# the source. With 4 or more concurrent connections ab often stops after one request with
# "Connection reset by peer": the RST comes from QEMU's user network on the host side (seen in a
# packet capture), and the arm64 build of the same server on QEMU/HVF shows the same (2026-10-27),
# so this test uses one connection. Passes if ab reports no failure and the server logs both transfers.
# The numbers are those of an emulated CPU (QEMU TCG); they say nothing about a real Cortex-M4.
# Environment variables: PORT_BASE (default 20000), TIMEOUT (default 120)
set -u
cd "$(dirname "$0")"
NAME="${1:-mps2-an386}"
PB="${PORT_BASE:-20000}"
for p in $((PB + 8080)) $((PB + 5001)) $((PB + 5002)); do
    if lsof -nP -iTCP:$p -sTCP:LISTEN >/dev/null 2>&1; then
        echo "port $p is in use (set PORT_BASE)"; exit 1
    fi
done
LOG=$(mktemp)
trap 'rm -f "$LOG"' EXIT
TIMEOUT="${TIMEOUT:-120}" QEMU_ARGS="-nic user,hostfwd=tcp:127.0.0.1:$((PB + 8080))-:8080,hostfwd=tcp:127.0.0.1:$((PB + 5001))-:5001,hostfwd=tcp:127.0.0.1:$((PB + 5002))-:5002" \
    bash run-qemu.sh "$NAME" net > "$LOG" 2>&1 &
RP=$!
for i in $(seq 1 120); do
    grep -q "P4: listening" "$LOG" && break
    grep -q "unexpected exception\|halting" "$LOG" && break
    sleep 0.5
done
grep -q "P4: listening" "$LOG" || { tr -d '\000\r' < "$LOG"; echo "test-net: the server did not start"; kill $RP 2>/dev/null; exit 1; }
tr -d '\000\r' < "$LOG" | grep -E "lan9118|Set IPv4|listening"
# Try ab up to 3 times and say which attempt passed
for TRY in 1 2 3; do
    AB=$(ab -q -n 500 -c 1 -k "http://127.0.0.1:$((PB + 8080))/" 2>&1)
    echo "$AB" | grep -q "Complete requests: *500" && break
    echo "ab attempt $TRY: $(echo "$AB" | grep -E "apr_|Total of" | tr '\n' ' ')"
    sleep 1
done
echo "$AB" | grep -E "Complete requests|Failed requests|Requests per second"
dd if=/dev/zero bs=65536 count=64 2>/dev/null | nc -w 5 127.0.0.1 $((PB + 5001))
SRC=$(nc -w 3 127.0.0.1 $((PB + 5002)) | head -c 4194304 | wc -c | tr -d ' ')
echo "source: received $SRC bytes"
# The server logs a transfer when the connection is closed; wait up to 10 s for both lines
for i in $(seq 1 20); do
    grep -q "P4: sink" "$LOG" && grep -q "P4: source" "$LOG" && break
    sleep 0.5
done
tr -d '\000\r' < "$LOG" | grep -E "P4: (sink|source)"
pkill -P $RP qemu-system-arm 2>/dev/null; kill $RP 2>/dev/null; wait $RP 2>/dev/null
OK=1
echo "$AB" | grep -q "Complete requests: *500" || { OK=0; echo "$AB"; }
echo "$AB" | grep -q "Failed requests: *0" || OK=0
[ "$SRC" = 4194304 ] || OK=0
grep -q "P4: sink bytes=4194304" "$LOG" || OK=0
grep -q "P4: source bytes=" "$LOG" || OK=0
[ $OK = 1 ] && echo "NET: OK" || { echo "NET: FAILED"; exit 1; }
