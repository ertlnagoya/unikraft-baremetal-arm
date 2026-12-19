#!/usr/bin/env bash
# run-baremetal.sh — run rpi-haproxy-port on Pi 5 bare metal and measure with haproxy-client.sh from the wired client (CLIENT_HOST)
#
#   bash build.sh rpi && CLIENT_HOST=pi5b bash run-baremetal.sh
#
# Like ../rpi-net-port/run-baremetal.sh, tryboot with ../rpi-baremetal-port/pi-checkpoints.sh (pciex4_reset=0),
# and measure once it answers (checked from the Mac). The guest leaves the counted amounts in RAM after 120 seconds and reboots, so read them with pi-result.py from Linux after returning.
# If it stalls, the watchdog (15 seconds) resets it and it returns to Linux. Log: evidence/baremetal-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
IP="${IP:-192.0.2.10}"
CLIENT_HOST="${CLIENT_HOST:-pi5b}"
IMG="${1:-build-artifacts/haproxy_rpi.img}"
BP=../rpi-baremetal-port
O="evidence/baremetal-$(date +%Y%m%d-%H%M).txt"
{
echo "# haproxy (rpi-haproxy-port) on Pi 5 bare metal (RP1 GEM), $(date '+%Y-%m-%d %H:%M'), $PI, $IMG ($(shasum -a 256 "$IMG" | cut -c1-12)), client $CLIENT_HOST${TRYBOOT_EXTRA:+, tryboot.txt + $TRYBOOT_EXTRA}"
(cd $BP && TRYBOOT_EXTRA="${TRYBOOT_EXTRA:-pciex4_reset=0}" bash pi-checkpoints.sh "../rpi-haproxy-port/$IMG" > /dev/null 2>&1) &
P=$!
sleep 20		# wait for Linux to go down
up=""
for i in $(seq 120); do
    # a TCP connection is enough: the backend starts only with haproxy-client.sh, and until then HAProxy retries it for
    # several seconds before answering 503 (2026-11-04)
    if nc -z -w 2 "$IP" 8404 2>/dev/null; then up=$i; break; fi
    sleep 2
done
if [ -n "$up" ]; then
    echo "haproxy up: about $((20 + up * 2)) s after the reboot order"
    scp -q haproxy-client.sh "$CLIENT_HOST":/tmp/haproxy-client.sh && ssh "$CLIENT_HOST" ${BACKLOG:+BACKLOG=$BACKLOG} ${CLIENT_CPUS:+taskset -c $CLIENT_CPUS} bash /tmp/haproxy-client.sh "$IP"
else
    echo "haproxy did not answer within ~260 s"
fi
wait $P
tail -2 $BP/evidence/pi-checkpoints.log | cut -c1-160
res=""
for _ in $(seq 40); do
    res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < $BP/pi-result.py 2>/dev/null)
    [ -n "$res" ] && break
    sleep 15
done
echo "result: $(echo "${res:-none}" | tr '\n' ' ')"
# For CONFIG_APPRPINET_RAMLOG builds, the tail of the Unikraft output (ramlog.c)
if grep -q '^CONFIG_APPRPINET_RAMLOG=y' "build/$(basename "$IMG" .img | sed 's/^haproxy_//')/.config" 2>/dev/null; then
    echo "ramlog (last ${RAMLOG_LINES:-40} lines):"
    ssh -o ConnectTimeout=8 "$PI" "sudo python3 -" < $BP/pi-ramlog.py 2>&1 | tr -d '\r' |
        sed -E 's/([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}/<mac>/g; s/PARTUUID=[0-9A-Fa-f-]+/PARTUUID=<x>/g; s/rpi-imager-[0-9]+/rpi-imager-<x>/g' |
        tail -${RAMLOG_LINES:-40}	# MAC, PARTUUID and Imager numbers are not kept in the log
fi
} | tee "$O"
