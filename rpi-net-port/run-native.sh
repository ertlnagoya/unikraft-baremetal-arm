#!/usr/bin/env bash
# run-native.sh — native side of the comparison: run the main.c server (native/rpinet) on one core on Pi 5 Linux,
# and measure with compare-client.sh
#
#   bash build-native.sh && bash run-native.sh
#   CLIENT_HOST=pi5b bash run-native.sh    measure from the wired client (see compare-client.sh)
#
# Server on taskset -c 1, governor performance only while measuring. The sink time uses the line the server prints (P4: sink ...)
# (client-side time may include the nc wait). When done (even if interrupted), stop the server and restore the governor.
# With RESOURCE=1, also print the server's resident memory and CPU time before and after measuring (as ../rpi-nginx-port §7).
# Log: evidence/compare-native-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
IP="${IP:-192.0.2.10}"
O="evidence/compare-native-$(date +%Y%m%d-%H%M).txt"
scp -q native/rpinet "$PI":/tmp/rpinet || { echo "scp failed"; exit 1; }
cleanup() {
    cond_restore
    ssh "$PI" 'p=$(cat /tmp/rpinet.pid 2>/dev/null); [ -n "$p" ] && grep -q rpinet /proc/$p/comm 2>/dev/null && kill $p
rm -f /tmp/rpinet.pid
[ -f /tmp/rpinet.gov ] && sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor < /tmp/rpinet.gov >/dev/null && rm -f /tmp/rpinet.gov
true'
}
trap cleanup EXIT
trap 'exit 130' INT TERM
. ../rpi-baremetal-port/tools/pi-cond.sh	# ONECORE=1, SETTLE=<s> (ARM_NATIVE_BENCHMARK §5.5)
{
echo "# rpi-net-port (main.c) on Linux native (Pi 5, taskset -c 1, performance), $(date '+%Y-%m-%d %H:%M'), $PI ($(ssh "$PI" uname -r)), client ${CLIENT_HOST:-Mac}${RESOURCE:+, RESOURCE}${ONECORE:+, ONECORE (eth0 interrupt on core 1)}${SETTLE:+, SETTLE=$SETTLE}"
cond_setup || exit 1
ssh "$PI" '[ -f /tmp/rpinet.gov ] || cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor > /tmp/rpinet.gov
echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null
nohup taskset -c 1 /tmp/rpinet > /tmp/rpinet.log 2>&1 & echo $! > /tmp/rpinet.pid'
sleep 1
# RESOURCE=1: before and after the client measurement, the server's resident memory (VmRSS, peak VmHWM), and CPU time of the whole Pi
# (non-idle in /proc/stat) and of the server (as ../rpi-nginx-port/run-native.sh)
res() { printf '%s ' "$1"; ssh "$PI" 'p=$(cat /tmp/rpinet.pid); echo "rpinet $(grep -E "VmRSS|VmHWM" /proc/$p/status | tr -s " \t" " " | tr "\n" " ")cpu_ticks=$(awk "{print \$14+\$15}" /proc/$p/stat) pi_busy_ticks=$(awk "/^cpu /{print \$2+\$3+\$4+\$7+\$8}" /proc/stat) (USER_HZ=$(getconf CLK_TCK))"'; }
[ -n "${RESOURCE:-}" ] && res before
bash compare-client.sh "$IP"
[ -n "${RESOURCE:-}" ] && res after
sleep 1
ssh "$PI" 'grep "P4: s" /tmp/rpinet.log'
} | tee "$O"
