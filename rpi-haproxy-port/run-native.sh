#!/usr/bin/env bash
# run-native.sh — native side of the comparison: on Pi 5 Linux, run haproxy built from the same sources (native/haproxy)
# on one core, and measure with haproxy-client.sh from the wired client (CLIENT_HOST)
#
#   bash build-native.sh && bash run-native.sh
#
# With RESOURCE=1, also print the server's resident memory and CPU time before and after measuring (as ../rpi-nginx-port §7).
# Same server options as the Unikraft runs (runner.c). taskset -c 1, governor performance only while measuring.
# When done (even if interrupted), stop haproxy and restore the governor. Log: evidence/native-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
IP="${IP:-192.0.2.10}"
CLIENT_HOST="${CLIENT_HOST:-pi5b}"
O="evidence/native-$(date +%Y%m%d-%H%M).txt"
[ -e "$O" ] && O="${O%.txt}-$(date +%S).txt"	# do not overwrite the log of a run started in the same minute
scp -q native/haproxy "$PI":/tmp/haproxy || { echo "scp failed"; exit 1; }
# the configuration of the Unikraft runs (root-lan/etc/haproxy.cfg: the backend on pi5b)
ssh "$PI" "rm -rf /tmp/haproxy-native && mkdir -p /tmp/haproxy-native/etc" && scp -q root-lan/etc/haproxy.cfg "$PI":/tmp/haproxy-native/etc/ || { echo "scp failed"; exit 1; }
cleanup() {
    cond_restore
    ssh "$PI" 'p=$(cat /tmp/haproxy.pid 2>/dev/null); [ -n "$p" ] && grep -q haproxy /proc/$p/comm 2>/dev/null && kill $p
rm -f /tmp/haproxy.pid
[ -f /tmp/haproxy.gov ] && sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor < /tmp/haproxy.gov >/dev/null && rm -f /tmp/haproxy.gov
true'
}
trap cleanup EXIT
trap 'exit 130' INT TERM
. ../rpi-baremetal-port/tools/pi-cond.sh	# ONECORE=1, SETTLE=<s> (ARM_NATIVE_BENCHMARK §5.5)
{
echo "# haproxy (same sources, glibc static) on Linux native (Pi 5, taskset -c 1, performance), $(date '+%Y-%m-%d %H:%M'), $PI ($(ssh "$PI" uname -r)), client $CLIENT_HOST${RESOURCE:+, RESOURCE}${ONECORE:+, ONECORE (eth0 interrupt on core 1)}${SETTLE:+, SETTLE=$SETTLE}"
cond_setup || exit 1
ssh "$PI" '[ -f /tmp/haproxy.gov ] || cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor > /tmp/haproxy.gov
echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null
# setsid -f: the server stays in the foreground, and with a plain & the ssh session would wait for it
cd /tmp && setsid -f taskset -c 1 /tmp/haproxy -f /tmp/haproxy-native/etc/haproxy.cfg -db < /dev/null > /tmp/haproxy.log 2>&1
sleep 0.5; pgrep -nx haproxy > /tmp/haproxy.pid'
sleep 1
# RESOURCE=1: before and after the client measurement, print the server's resident memory (VmRSS, peak VmHWM), and CPU time of the
# whole Pi (non-idle in /proc/stat) and of the server (as ../rpi-nginx-port §7)
res() { printf '%s ' "$1"; ssh "$PI" 'p=$(cat /tmp/haproxy.pid); echo "haproxy $(grep -E "VmRSS|VmHWM" /proc/$p/status | tr -s " \t" " " | tr "\n" " ")cpu_ticks=$(awk "{print \$14+\$15}" /proc/$p/stat) pi_busy_ticks=$(awk "/^cpu /{print \$2+\$3+\$4+\$7+\$8}" /proc/stat) (USER_HZ=$(getconf CLK_TCK))"'; }
[ -n "${RESOURCE:-}" ] && res before
scp -q haproxy-client.sh "$CLIENT_HOST":/tmp/ && ssh "$CLIENT_HOST" ${BACKLOG:+BACKLOG=$BACKLOG} ${CLIENT_CPUS:+taskset -c $CLIENT_CPUS} bash /tmp/haproxy-client.sh "$IP"
[ -n "${RESOURCE:-}" ] && res after
ssh "$PI" 'head -3 /tmp/haproxy.log'
} | tee "$O"
