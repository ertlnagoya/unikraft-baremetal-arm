#!/usr/bin/env bash
# nginx-client.sh — measure nginx from the wired client (Linux, wrk, curl) (same procedure for all three)
#
#   bash nginx-client.sh <IP>      (run-*.sh copies it to the CLIENT_HOST machine and runs it)
#
# Bare metal reboots after 120 seconds, so the amount is chosen so that the whole run finishes in about 45 seconds.
#   1. index.html with curl 10 times (time of each one)
#   2. wrk -t1 -c1 -d8s /            (keep-alive, one at a time)
#   3. wrk -t2 -c8 -d8s /            (keep-alive, 8 concurrent)
#   4. wrk -t1 -c1 -d8s / Connection: close  (reconnect per request)
#   5. wrk -t2 -c8 -d8s /1m.bin      (1 MiB file: TX bandwidth)
# With MODE=close REPEAT=n, only 4, n times (each line also gives the client's TIME_WAIT count to the server)
# With MODE=c8 REPEAT=n, only 3, n times (the driver counts after the run then belong to it alone)
set -u
IP="${1:?usage: nginx-client.sh <IP>}"
U="http://$IP:8080"
# pi5b keeps wrk and its LuaJIT in ~/wrk-bin
[ -x "$HOME/wrk-bin/wrk" ] && export PATH="$HOME/wrk-bin:$PATH" LD_LIBRARY_PATH="$HOME/wrk-bin${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
wrkline() {
    awk 'function ms(v) { if (v ~ /us$/) return v / 1000; if (v ~ /ms$/) return v + 0; if (v ~ /s$/) return v * 1000; return v }
         /^ +Latency/ && !lat {avg=ms($2); lat=1} /^ +50%/{p50=ms($2)} /^ +99%/{p99=ms($2)}
         /requests in/{n=$1} /Socket errors/{err=$0; sub(/.*Socket errors: /, "", err)} /Non-2xx/{bad=$NF}
         /Requests\/sec/{r=$2} /Transfer\/sec/{t=$2}
         END{printf "requests=%s req_per_s=%s transfer_per_s=%s avg_ms=%.3f p50_ms=%.3f p99_ms=%.3f errors=%s non2xx=%s\n",
             n, r, t, avg, p50, p99, (err == "" ? "none" : err), (bad == "" ? 0 : bad)}'
}
echo "client: $(hostname) $(uname -r), rtt $(ping -c 3 -q "$IP" | tail -1 | cut -d= -f2)"
# MODE=close: repeat only the reconnect-per-request test (4) REPEAT times (default 9, an amount that fits in the 120 seconds of bare metal). Shows how often delays occur
if [ "${MODE:-}" = close ]; then
    for k in $(seq "${REPEAT:-9}"); do
        # tw: the client's TIME_WAIT connections to the server after the round (the client closed first on those)
        echo "wrk -t1 -c1 close / ($k):    $(timeout 15 wrk -t1 -c1 -d8s --timeout 5s --latency -H 'Connection: close' "$U/" 2>&1 | wrkline) tw=$(ss -Htan state time-wait dst "$IP" | wc -l)"
    done
    exit 0
fi
# MODE=c8: repeat only the 8-connection keep-alive test (3) REPEAT times (default 5), so that the driver's counts belong to it alone
if [ "${MODE:-}" = c8 ]; then
    for k in $(seq "${REPEAT:-5}"); do
        echo "wrk -t2 -c8 keep-alive / ($k): $(timeout 15 wrk -t2 -c8 -d8s --timeout 5s --latency "$U/" 2>&1 | wrkline)"
    done
    exit 0
fi
# MODE=video: short 1-second runs for the video of the three-way comparison (rpi-nginx-port/video/load3way/): C1 reconnect-per-request
# runs, then C8 runs of 8 concurrent keep-alive connections, 0.5 s apart; each line carries the client's clock at its end
if [ "${MODE:-}" = video ]; then
    echo "video-start $(date +%s.%N)"
    for k in $(seq "${C1:-6}"); do sleep 0.5
        echo "video $(date +%s.%N) c1close $k $(timeout 5 wrk -t1 -c1 -d1s --timeout 3s -H 'Connection: close' "$U/" 2>&1 | wrkline) end=$(date +%s.%N)"; done
    for k in $(seq "${C8:-10}"); do sleep 0.5
        echo "video $(date +%s.%N) c8 $k $(timeout 5 wrk -t2 -c8 -d1s --timeout 3s "$U/" 2>&1 | wrkline) end=$(date +%s.%N)"; done
    echo "video-end $(date +%s.%N)"
    exit 0
fi
echo "curl x10 (s): $(for _ in $(seq 10); do curl -s -m 5 -o /dev/null -w '%{time_total} ' "$U/"; done)"
echo "wrk -t1 -c1 keep-alive /:   $(timeout 15 wrk -t1 -c1 -d8s --timeout 5s --latency "$U/" 2>&1 | wrkline)"
echo "wrk -t2 -c8 keep-alive /:   $(timeout 15 wrk -t2 -c8 -d8s --timeout 5s --latency "$U/" 2>&1 | wrkline)"
echo "wrk -t1 -c1 close /:        $(timeout 15 wrk -t1 -c1 -d8s --timeout 5s --latency -H 'Connection: close' "$U/" 2>&1 | wrkline)"
echo "wrk -t2 -c8 /1m.bin:        $(timeout 15 wrk -t2 -c8 -d8s --timeout 5s --latency "$U/1m.bin" 2>&1 | wrkline)"
