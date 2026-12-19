#!/usr/bin/env bash
# haproxy-client.sh — check and measure HAProxy from the wired client (python3, curl, wrk)
#
#   bash haproxy-client.sh <IP>      (run-baremetal.sh copies it to the CLIENT_HOST machine and runs it)
#
# Starts the backend that root-lan/etc/haproxy.cfg names (python3's http.server on this machine, port 9000, one small page),
# then: the page through HAProxy (port 8404) with curl, wrk -t1 -c1 and -t2 -c8 through HAProxy, and wrk -t2 -c8 on the backend
# directly (python3's server is slow, so it is the limit of the rates through HAProxy too). Stops the backend at the end.
set -u
IP="${1:?usage: haproxy-client.sh <IP>}"
U="http://$IP:8404"
# pi5b keeps wrk and its LuaJIT in ~/wrk-bin
[ -x "$HOME/wrk-bin/wrk" ] && export PATH="$HOME/wrk-bin:$PATH" LD_LIBRARY_PATH="$HOME/wrk-bin${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
wrkline() {
    awk 'function ms(v) { if (v ~ /us$/) return v / 1000; if (v ~ /ms$/) return v + 0; if (v ~ /s$/) return v * 1000; return v }
         /^ +Latency/ && !lat {avg=ms($2); lat=1} /^ +50%/{p50=ms($2)} /^ +99%/{p99=ms($2)}
         /requests in/{n=$1} /Socket errors/{err=$0; sub(/.*Socket errors: /, "", err)} /Non-2xx/{bad=$NF}
         /Requests\/sec/{r=$2}
         END{printf "requests=%s req_per_s=%s avg_ms=%.3f p50_ms=%.3f p99_ms=%.3f errors=%s non2xx=%s\n",
             n, r, avg, p50, p99, (err == "" ? "none" : err), (bad == "" ? 0 : bad)}'
}
B=$(mktemp -d)
echo "Hello from the backend behind HAProxy on Unikraft" > "$B/index.html"
# BACKLOG=<n>: the backend's listen backlog (socketserver's request_queue_size, 5 by default) set to n (2026-11-07,
# README §3: with 8 connections through HAProxy the backend's accept queue overflows, and a dropped SYN waits for its retransmit)
if [ -n "${BACKLOG:-}" ]; then
    (cd "$B" && exec python3 -c "import http.server as h; h.ThreadingHTTPServer.request_queue_size = $BACKLOG; h.ThreadingHTTPServer(('0.0.0.0', 9000), h.SimpleHTTPRequestHandler).serve_forever()" > /dev/null 2>&1) &
else
    (cd "$B" && exec python3 -m http.server 9000 --bind 0.0.0.0 > /dev/null 2>&1) &
fi
BPID=$!
# overflows of this machine's listen queues (the backend's): absolute counters, printed before and after each wrk
lq() { nstat -az TcpExtListenOverflows TcpExtListenDrops 2>/dev/null | awk '/^TcpExt/{sub(/TcpExt/, "", $1); printf "%s=%s ", $1, $2}'; }
trap 'kill $BPID 2>/dev/null; rm -rf "$B"' EXIT	# only the backend started here (the client machine is shared)
sleep 1
echo "client: $(hostname) $(uname -r), rtt $(ping -c 3 -q "$IP" | tail -1 | cut -d= -f2), backend backlog ${BACKLOG:-5 (default)}, somaxconn $(cat /proc/sys/net/core/somaxconn)"
echo "check: through haproxy=$(curl -s -m 5 "$U/" | head -c 60) | backend directly=$(curl -s -m 5 http://127.0.0.1:9000/ | head -c 20)"
echo "# listen queue before: $(lq)"
echo "wrk -t1 -c1 keep-alive (through haproxy): $(timeout 15 wrk -t1 -c1 -d8s --timeout 5s --latency "$U/" 2>&1 | wrkline)"
echo "# listen queue after:  $(lq)"
echo "# listen queue before: $(lq)"
echo "wrk -t2 -c8 keep-alive (through haproxy): $(timeout 15 wrk -t2 -c8 -d8s --timeout 5s --latency "$U/" 2>&1 | wrkline)"
echo "# listen queue after:  $(lq)"
echo "# listen queue before: $(lq)"
echo "wrk -t2 -c8 (backend directly):          $(timeout 15 wrk -t2 -c8 -d8s --timeout 5s --latency http://127.0.0.1:9000/ 2>&1 | wrkline)"
echo "# listen queue after:  $(lq)"
