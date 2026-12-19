#!/usr/bin/env bash
# redis-client.sh — measure redis-server from the wired client (Linux, redis-benchmark, redis-cli) (same procedure for all three)
#
#   bash redis-client.sh <IP>      (run-*.sh copies it to the CLIENT_HOST machine and runs it)
#
# Bare metal reboots after 120 seconds, so the amount is chosen so that the whole run finishes in about 40 seconds.
#   1. SET, GET and INCR with redis-cli (checks the answers)
#   2. redis-benchmark -c 1  PING_INLINE, SET, GET (one connection at a time: round-trip time)
#   3. redis-benchmark -c 8  PING_INLINE, SET, GET (8 concurrent)
#   4. redis-benchmark -c 8 -P 16 SET, GET (pipelined, 16 per round trip)
#   5. INFO memory (used_memory and its peak)
set -u
IP="${1:?usage: redis-client.sh <IP>}"
# pi5b keeps redis-tools (Debian 13, unpacked without installing) in ~/redis-bin
R="$HOME/redis-bin/root/usr"
[ -x "$R/bin/redis-benchmark" ] && export PATH="$R/bin:$PATH" LD_LIBRARY_PATH="$R/lib/aarch64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
echo "client: $(hostname) $(uname -r), rtt $(ping -c 3 -q "$IP" | tail -1 | cut -d= -f2), $(redis-benchmark --version)"
k="rpi-redis-$$"
echo "redis-cli: set=$(redis-cli -h "$IP" set "$k" hello) get=$(redis-cli -h "$IP" get "$k") incr=$(redis-cli -h "$IP" incr "$k-n") incr=$(redis-cli -h "$IP" incr "$k-n")"
bench() {	# <label> <options>: one line per test, requests per second and p50/p99 in ms
    local label="$1"; shift
    timeout 30 redis-benchmark -h "$IP" --csv "$@" 2>/dev/null | tail -n +2 | tr -d '"' |
        awk -F, -v l="$label" '{printf "%s %s: req_per_s=%s avg_ms=%s p50_ms=%s p99_ms=%s\n", l, $1, $2, $3, $5, $7}'
}
bench "c1" -c 1 -n 20000 -t ping_inline,set,get
bench "c8" -c 8 -n 100000 -t ping_inline,set,get
bench "c8 P16" -c 8 -P 16 -n 400000 -t set,get
echo "memory: $(redis-cli -h "$IP" info memory | tr -d '\r' | grep -E '^used_memory:|^used_memory_peak:|^used_memory_rss:' | tr '\n' ' ')"
