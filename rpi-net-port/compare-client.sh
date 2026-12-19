#!/usr/bin/env bash
# compare-client.sh — measure the rpi-net-port server (main.c) from the Mac with the same procedure (common client for the comparison)
#
#   bash compare-client.sh <IP>
#   CLIENT_HOST=pi5b bash compare-client.sh <IP>   wired client (copies compare-remote.sh over and runs it)
#
# If CLIENT_HOST is empty, the following is done on the Mac (Wi-Fi) (the comparison around 22:00 on 2026-10-24 used this).
# Same for all three (Linux native, Unikraft KVM, Unikraft bare metal). Bare metal reboots after 120 seconds,
# so the amount is chosen so that the whole run finishes in about 90 seconds. Each stage is cut off with perl alarm.
#   1. HTTP with curl 10 times (time of each one)
#   2. ab -k -n 2000 -c 1   (keep-alive, one at a time: round-trip time of one request)
#   3. ab -k -n 4000 -c 8   (keep-alive, 8 concurrent: maximum request rate)
#   4. ab -n 500 -c 1       (reconnect per request: includes connection setup)
#   5. source: receive 256 MiB from the server (time measured on the Mac side)
#   6. sink: send 64 MiB to the server
set -u
IP="${1:?usage: compare-client.sh <IP>}"
if [ -n "${CLIENT_HOST:-}" ]; then
    scp -q "$(dirname "$0")/compare-remote.sh" "$CLIENT_HOST":/tmp/compare-remote.sh && ssh "$CLIENT_HOST" ${CLIENT_CPUS:+taskset -c $CLIENT_CPUS} bash /tmp/compare-remote.sh "$IP"
    exit
fi
lim() { local s=$1; shift; perl -e 'alarm shift; exec @ARGV' "$s" "$@"; }
now() { perl -MTime::HiRes=time -e 'printf "%.6f\n", time'; }
abline() {	# summarize ab output in one line
    awk '/Complete requests/{c=$3} /Failed requests/{f=$3} /Requests per second/{r=$4}
         /Time per request:.*\(mean\)$/{t=$4} /^  50%/{p50=$2} /^  99%/{p99=$2}
         END{printf "complete=%s failed=%s req_per_s=%s mean_ms=%s p50_ms=%s p99_ms=%s\n", c, f, r, t, p50, p99}'
}
echo "curl x10 (s): $(for _ in $(seq 10); do curl -s -m 5 -o /dev/null -w '%{time_total} ' http://$IP:8080/; done)"
echo "ab -k -n 2000 -c 1: $(lim 25 ab -k -n 2000 -c 1 -s 5 http://$IP:8080/ 2>/dev/null | abline)"
echo "ab -k -n 4000 -c 8: $(lim 25 ab -k -n 4000 -c 8 -s 5 http://$IP:8080/ 2>/dev/null | abline)"
echo "ab -n 500 -c 1:     $(lim 25 ab -n 500 -c 1 -s 5 http://$IP:8080/ 2>/dev/null | abline)"
t0=$(now); b=$(lim 20 nc -w 5 "$IP" 5002 < /dev/null | wc -c | tr -d ' '); t1=$(now)
echo "source: bytes=$b sec=$(echo "$t1 - $t0" | bc) mbit_s=$(echo "scale=1; $b * 8 / ($t1 - $t0) / 1000000" | bc)"
t0=$(now); dd if=/dev/zero bs=1m count=64 2>/dev/null | lim 20 nc -w 3 "$IP" 5001; t1=$(now)
echo "sink: bytes=67108864 sec=$(echo "$t1 - $t0" | bc) mbit_s=$(echo "scale=1; 67108864 * 8 / ($t1 - $t0) / 1000000" | bc) (Mac-side time. May include the nc -w 3 wait)"
