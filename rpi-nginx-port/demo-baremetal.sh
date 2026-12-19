#!/usr/bin/env bash
# demo-baremetal.sh — for the video: boot the video build of nginx (defconfig rpi-demo) on Pi 5 bare metal and help with filming (README §5)
#
#   bash build.sh rpi-demo && bash demo-baremetal.sh        boot, and print the URL once HTTP responds. Waits until it returns to Linux
#   bash demo-baremetal.sh load [seconds]                    fetch a 1 MiB file on 8 concurrent connections from the wired client (CLIENT_HOST) (default 10 seconds.
#                                                            ab on the Mac if it cannot connect)
#   bash demo-baremetal.sh curl                              fetch once with curl on the Mac (one request log line appears on UART0)
#
# What to show on screen: UART0 (the serial console serial port terminal, /dev/ttyS1, 115200) and http://$IP:8080/ in a browser.
# The image reboots and returns to Linux after 300 seconds (if it stalls, the watchdog brings it back after 15 seconds).
# wrk does not send User-Agent, so during load no request log appears, only the per-second amounts from runner.c
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
IP="${IP:-192.0.2.10}"
CLIENT_HOST="${CLIENT_HOST:-pi5b}"
BP=../rpi-baremetal-port

case "${1:-}" in
load)
    # If the wired client cannot connect, use ab on the Mac (Wi-Fi, so bandwidth is lower). Empty User-Agent so no request log is printed
    if ssh -o ConnectTimeout=5 -o BatchMode=yes "$CLIENT_HOST" true 2>/dev/null; then
        ssh "$CLIENT_HOST" PATH="\$HOME/wrk-bin:\$PATH" LD_LIBRARY_PATH="\$HOME/wrk-bin" wrk -t2 -c8 -d"${2:-10}"s "http://$IP:8080/1m.bin"
    else
        echo "# cannot connect to $CLIENT_HOST, so fetching with ab on the Mac"
        ab -q -k -t "${2:-10}" -n 1000000 -c 8 -H "User-Agent:" "http://$IP:8080/1m.bin" | grep -E "Complete|Failed|Transfer rate|Time taken"
    fi ;;
curl)
    curl -s -o /dev/null -w "%{http_code} %{size_download} bytes %{time_total} s\n" "http://$IP:8080/" ;;
*)
    IMG="${1:-build-artifacts/nginx_rpi-demo.img}"
    echo "# $(date '+%Y-%m-%d %H:%M:%S') booting $IMG with tryboot (Linux goes down)"
    (cd $BP && WAIT=480 TRYBOOT_EXTRA="pciex4_reset=0" bash pi-checkpoints.sh "../rpi-nginx-port/$IMG" > /dev/null 2>&1) &
    P=$!
    sleep 20		# wait for Linux to go down (the watch for the return allows up to 480 seconds, for the 300-second run plus boot)
    up=""
    for i in $(seq 120); do
        if curl -s -m 2 "http://$IP:8080/" | grep -q "Hello from Unikraft"; then
            up=$i
            echo "# $(date '+%H:%M:%S') ready: http://$IP:8080/ (about $((20 + i * 2)) seconds after the reboot command. Returns to Linux about 300 seconds after this)"
            break
        fi
        sleep 2
    done
    [ -n "$up" ] || echo "# $(date '+%H:%M:%S') HTTP does not respond even after about 260 seconds (check the UART0 output)"
    wait $P
    echo "# $(date '+%H:%M:%S') $(tail -1 $BP/evidence/pi-checkpoints.log | cut -c21-140)" ;;
esac
