#!/usr/bin/env bash
# lighttpd-client.sh — check and measure lighttpd from the wired client (curl, wrk; the wrk tests of ../rpi-nginx-port/nginx-client.sh)
#
#   bash lighttpd-client.sh <IP>      (run-baremetal.sh copies it to the CLIENT_HOST machine and runs it)
#
# 1. index.html and hello.txt of lighttpd-port/initrd/www with curl
# 2. wrk -t1 -c1, wrk -t2 -c8 (keep-alive) and wrk -t1 -c1 with Connection: close, 8 s each, on /index.html
set -u
IP="${1:?usage: lighttpd-client.sh <IP>}"
U="http://$IP:80"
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
echo "client: $(hostname) $(uname -r), rtt $(ping -c 3 -q "$IP" | tail -1 | cut -d= -f2)"
echo "check: index.html=$(curl -s -m 5 -o /dev/null -w '%{http_code} %{size_download}' "$U/index.html") hello.txt=$(curl -s -m 5 "$U/hello.txt" | head -c 40)"
echo "wrk -t1 -c1 keep-alive: $(timeout 15 wrk -t1 -c1 -d8s --timeout 5s --latency "$U/index.html" 2>&1 | wrkline)"
echo "wrk -t2 -c8 keep-alive: $(timeout 15 wrk -t2 -c8 -d8s --timeout 5s --latency "$U/index.html" 2>&1 | wrkline)"
echo "wrk -t1 -c1 close:      $(timeout 15 wrk -t1 -c1 -d8s --timeout 5s --latency -H 'Connection: close' "$U/index.html" 2>&1 | wrkline)"
