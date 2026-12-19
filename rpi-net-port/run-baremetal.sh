#!/usr/bin/env bash
# run-baremetal.sh — boot rpi-net-port on Pi 5 bare metal (RP1 Ethernet, rp1gem.c) and check it from the Mac
#
#   bash run-baremetal.sh [image (default build-artifacts/net_rpi.img)]
#
# tryboot with ../rpi-baremetal-port/pi-checkpoints.sh (pciex4_reset=0 in tryboot.txt), and meanwhile wait from the Mac
# for the guest HTTP (8080) to respond. For rpi (DHCP), the MAC is the same as Linux, so this assumes the DHCP server hands out the same
# address as to Linux (IP, default 192.0.2.10. This is the pi5 LAN value, so change it with IP= for your network). For rpi-static it is
# the address in defconfigs/rpi-static. Once it responds, try HTTP (1+10+100 times), source (256 MiB, cut at 20 seconds), sink (16 MiB).
# "Seconds until HTTP responds" is approximate, from the start of pi-checkpoints (excluding curl timeouts).
# Prerequisites: same as for ../rpi-baremetal-port (mem=8176M on the Pi Linux, passwordless sudo; pi-checkpoints.sh
# copies pi-tryboot.sh to the Pi and runs tryboot)
# The guest leaves the counted amounts in RAM after CONFIG_APPRPINET_RUN_SECONDS (default 120 seconds) and reboots, so read them from Linux after returning
# with pi-result.py. If it stalls, the watchdog (CONFIG_APPRPINET_RPIWDT, 15 seconds) resets it and it returns to Linux (in builds without it, someone power-cycles it). Log: evidence/baremetal-<datetime>.txt
# With CLIENT=compare, measure with the common client of the comparison (compare-client.sh) (log: evidence/compare-baremetal-<datetime>.txt).
# With CLIENT_HOST set, measure from the wired client (see compare-client.sh)
# With CLIENT=gap CLIENT_HOST=<client>, send the two-datagram gap test instead (log: evidence/gap-baremetal-<datetime>.txt); TRACE_OUT=<file>
# fetches the per-frame trace of a CONFIG_APPRPINET_RP1GEM_TRACE build after the return
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
IP="${IP:-192.0.2.10}"
IMG="${1:-build-artifacts/net_rpi.img}"
BP=../rpi-baremetal-port
case "${CLIENT:-}" in compare) O="evidence/compare-baremetal-$(date +%Y%m%d-%H%M).txt" ;; gap) O="evidence/gap-baremetal-$(date +%Y%m%d-%H%M).txt" ;; *) O="evidence/baremetal-$(date +%Y%m%d-%H%M).txt" ;; esac
{
echo "# rpi-net-port on Pi 5 bare metal (RP1 GEM), $(date '+%Y-%m-%d %H:%M'), $PI, $IMG ($(shasum -a 256 "$IMG" | cut -c1-12))${CLIENT:+, client ${CLIENT_HOST:-Mac}}${TRYBOOT_EXTRA:+, tryboot.txt + $TRYBOOT_EXTRA}"
(cd $BP && TRYBOOT_EXTRA="${TRYBOOT_EXTRA:-pciex4_reset=0}" bash pi-checkpoints.sh "../rpi-net-port/$IMG" > /dev/null 2>&1) &
P=$!
sleep 20		# wait for Linux to go down (so we do not query Linux before it goes down)
up=""
for i in $(seq 120); do
    if [ "$(curl -s -m 2 http://$IP:8080/ | head -c 8)" = "unikraft" ]; then up=$i; break; fi
    sleep 2
done
if [ -n "$up" ] && [ "${CLIENT:-}" = gap ]; then
    # two-datagram gap test (../rpi-baremetal-port/tools/gap-pairs.py, ARM_NATIVE_BENCHMARK §1.7): GAPS, PAIRS, SPACING from the caller
    echo "http up: about $((20 + up * 2)) s after the reboot order"
    scp -q $BP/tools/gap-pairs.py "$CLIENT_HOST":/tmp/gap-pairs.py && ssh "$CLIENT_HOST" ${CLIENT_CPUS:+taskset -c $CLIENT_CPUS} "python3 /tmp/gap-pairs.py send $IP 5555 ${GAPS:-0,5,10,20,40} ${PAIRS:-1000} ${SPACING:-3000}"
elif [ -n "$up" ] && [ "${CLIENT:-}" = compare ]; then
    echo "http up: about $((20 + up * 2)) s after the reboot order"
    bash compare-client.sh "$IP"	# common client of the comparison (when CLIENT=compare)
elif [ -n "$up" ]; then
    echo "http up: about $((20 + up * 2)) s after the reboot order"
    echo "http: $(curl -s -m 5 http://$IP:8080/ | head -c 8)"
    echo "http times (s, 10 requests): $(for _ in $(seq 10); do curl -s -m 5 -o /dev/null -w '%{time_total} ' http://$IP:8080/; done)"
    echo "source (256 MiB, cut at 20 s): $(perl -e 'alarm 20; exec @ARGV' nc -w 5 "$IP" 5002 < /dev/null | wc -c | tr -d ' ') bytes"
    dd if=/dev/zero bs=1m count=16 2>/dev/null | perl -e 'alarm 20; exec @ARGV' nc -w 5 "$IP" 5001
    echo "http x100: $( (time (for _ in $(seq 100); do curl -s -m 5 -o /dev/null http://$IP:8080/; done)) 2>&1 | grep real)"
else
    echo "http did not answer within ~260 s"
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
# builds with CONFIG_APPRPINET_RP1GEM_TRACE: fetch the per-frame trace to TRACE_OUT
[ -n "${TRACE_OUT:-}" ] && ssh "$PI" "sudo python3 -" < $BP/pi-trace.py > "$TRACE_OUT"
} | tee "$O"
