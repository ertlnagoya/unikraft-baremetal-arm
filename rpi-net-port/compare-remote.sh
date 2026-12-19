#!/usr/bin/env bash
# compare-remote.sh — measure the rpi-net-port server (main.c) from the wired client (Linux, wrk, nc, curl)
#
#   bash compare-remote.sh <IP>      (compare-client.sh copies it to the CLIENT_HOST machine and runs it)
#
# Same for all three (Linux native, Unikraft KVM, Unikraft bare metal). Bare metal reboots after 120 seconds,
# so the amount is chosen so that the whole run finishes in about 50 seconds. Each stage is cut off with timeout.
#   1. HTTP with curl 10 times (time of each one)
#   2. wrk -t1 -c1 -d8s     (keep-alive, one at a time: round-trip time of one request)
#   3. wrk -t2 -c8 -d8s     (keep-alive, 8 concurrent: maximum request rate)
#   4. wrk -t1 -c1 -d8s -H "Connection: close"  (reconnect per request: includes connection setup)
#   5. source: receive 256 MiB from the server (time measured on the client side)
#   6. sink: send 256 MiB to the server (nc -N closes when done sending. The server-side time is used)
set -u
IP="${1:?usage: compare-remote.sh <IP>}"
now() { date +%s.%N; }
# pi5b keeps wrk and its LuaJIT in ~/wrk-bin
[ -x "$HOME/wrk-bin/wrk" ] && export PATH="$HOME/wrk-bin:$PATH" LD_LIBRARY_PATH="$HOME/wrk-bin${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
wrkline() {	# summarize wrk --latency output in one line (latencies normalized to ms)
    awk 'function ms(v) { if (v ~ /us$/) return v / 1000; if (v ~ /ms$/) return v + 0; if (v ~ /s$/) return v * 1000; return v }
         /^ +Latency/ && !lat {avg=ms($2); lat=1} /^ +50%/{p50=ms($2)} /^ +99%/{p99=ms($2)}
         /requests in/{n=$1} /Socket errors/{err=$0; sub(/.*Socket errors: /, "", err)} /Non-2xx/{bad=$NF}
         /Requests\/sec/{r=$2}
         END{printf "requests=%s req_per_s=%s avg_ms=%.3f p50_ms=%.3f p99_ms=%.3f errors=%s non2xx=%s\n",
             n, r, avg, p50, p99, (err == "" ? "none" : err), (bad == "" ? 0 : bad)}'
}
echo "client: $(hostname) $(uname -r), rtt $(ping -c 3 -q "$IP" | tail -1 | cut -d= -f2)"
echo "curl x10 (s): $(for _ in $(seq 10); do curl -s -m 5 -o /dev/null -w '%{time_total} ' "http://$IP:8080/"; done)"
echo "wrk -t1 -c1 keep-alive: $(timeout 15 wrk -t1 -c1 -d8s --timeout 5s --latency "http://$IP:8080/" 2>&1 | wrkline)"
echo "wrk -t2 -c8 keep-alive: $(timeout 15 wrk -t2 -c8 -d8s --timeout 5s --latency "http://$IP:8080/" 2>&1 | wrkline)"
echo "wrk -t1 -c1 close:      $(timeout 15 wrk -t1 -c1 -d8s --timeout 5s --latency -H 'Connection: close' "http://$IP:8080/" 2>&1 | wrkline)"
t0=$(now); b=$(timeout 20 nc -q 0 "$IP" 5002 < /dev/null | wc -c); t1=$(now)
echo "source: bytes=$b sec=$(echo "$t1 - $t0" | bc) mbit_s=$(echo "scale=1; $b * 8 / ($t1 - $t0) / 1000000" | bc)"
t0=$(now); head -c 268435456 /dev/zero | timeout 20 nc -N "$IP" 5001; t1=$(now)
echo "sink: bytes=268435456 sec=$(echo "$t1 - $t0" | bc) mbit_s=$(echo "scale=1; 268435456 * 8 / ($t1 - $t0) / 1000000" | bc) (client-side time)"
