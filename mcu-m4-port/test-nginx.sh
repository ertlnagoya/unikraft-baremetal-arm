#!/usr/bin/env bash
# test-nginx.sh — check app-nginx (nginx-port on musl) on QEMU mps2-an386 from this machine
#
#   bash test-nginx.sh [defconfig]     (default mps2-an386)
#
# Starts QEMU with user networking (the image gets 10.0.2.15 by DHCP) and forwards
# 127.0.0.1:$PORT_BASE+8080 (default 28080) to nginx's port 8080. Then: the body of / must be
# ../rpi-nginx-port/root/html/index.html, 500 requests with ab on one keep-alive connection,
# 200 requests with a new connection each, and a missing file must give 404.
# One connection at a time, for the same reason as test-net.sh (QEMU's user network on macOS resets
# connections when there are 4 or more).
# The numbers are those of an emulated CPU (QEMU TCG); they say nothing about a real Cortex-M4.
# Environment variables: PORT_BASE (default 20000), TIMEOUT (default 120)
set -u
cd "$(dirname "$0")"
NAME="${1:-mps2-an386}"
PB="${PORT_BASE:-20000}"
P=$((PB + 8080))
if lsof -nP -iTCP:$P -sTCP:LISTEN >/dev/null 2>&1; then
    echo "port $P is in use (set PORT_BASE)"; exit 1
fi
LOG=$(mktemp)
trap 'rm -f "$LOG"' EXIT
TIMEOUT="${TIMEOUT:-120}" QEMU_ARGS="-nic user,hostfwd=tcp:127.0.0.1:$P-:8080" \
    bash run-qemu.sh "$NAME" nginx > "$LOG" 2>&1 &
RP=$!
# nginx prints nothing once it listens; wait until / answers
CODE=000
for i in $(seq 1 60); do
    CODE=$(curl -s -m 2 -o /dev/null -w '%{http_code}' "http://127.0.0.1:$P/")
    [ "$CODE" = 200 ] && break
    grep -q "unexpected exception\|main returned" "$LOG" && break
    sleep 0.5
done
tr -d '\000\r' < "$LOG" | grep -E "lan9118: started|Set IPv4|Calling main|emerg|unexpected exception|main returned"
[ "$CODE" = 200 ] || { tr -d '\000\r' < "$LOG"; echo "test-nginx: nginx did not answer"; kill $RP 2>/dev/null; exit 1; }
OK=1
curl -s -m 5 "http://127.0.0.1:$P/" | cmp -s - ../rpi-nginx-port/root/html/index.html \
    && echo "body: same as rpi-nginx-port/root/html/index.html" || { echo "body: differs"; OK=0; }
AB=$(ab -q -n 500 -c 1 -k "http://127.0.0.1:$P/" 2>&1)
echo "keep-alive:     $(echo "$AB" | grep -E "Complete requests|Failed requests|Requests per second" | tr -s ' ' | tr '\n' ' ')"
echo "$AB" | grep -q "Complete requests: *500" || OK=0
echo "$AB" | grep -q "Failed requests: *0" || OK=0
AB=$(ab -q -n 200 -c 1 "http://127.0.0.1:$P/" 2>&1)
echo "new connection: $(echo "$AB" | grep -E "Complete requests|Failed requests|Requests per second" | tr -s ' ' | tr '\n' ' ')"
echo "$AB" | grep -q "Complete requests: *200" || OK=0
echo "$AB" | grep -q "Failed requests: *0" || OK=0
C404=$(curl -s -m 5 -o /dev/null -w '%{http_code}' "http://127.0.0.1:$P/missing")
echo "missing file: HTTP $C404"
[ "$C404" = 404 ] || OK=0
grep -q "unexpected exception" "$LOG" && OK=0
pkill -P $RP qemu-system-arm 2>/dev/null; kill $RP 2>/dev/null; wait $RP 2>/dev/null
[ $OK = 1 ] && echo "NGINX: OK" || { tr -d '\000\r' < "$LOG" | tail -20; echo "NGINX: FAILED"; exit 1; }
