#!/usr/bin/env bash
# run-native.sh — native side of the comparison: on Pi 5 Linux, run nginx built from the same sources (native/nginx) on one core,
# and measure with nginx-client.sh from the wired client (CLIENT_HOST)
#
#   bash build.sh rpi (to create root/html/1m.bin) && bash build-native.sh && bash run-native.sh
#
# With RESOURCE=1, also print nginx resident memory and CPU time before and after measuring (README §7).
# CONF_DIR=root-rpi-ofc/conf uses another nginx.conf (README §9: open_file_cache), copied as conf/ like root/conf.
# The configuration and HTML: the same root/ as Unikraft is copied to /tmp/ngx and used as the prefix (-p). taskset -c 1, governor
# performance only while measuring. When done (even if interrupted), stop nginx and restore the governor. Log: evidence/native-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
IP="${IP:-192.0.2.10}"
CLIENT_HOST="${CLIENT_HOST:-pi5b}"
O="evidence/native-$(date +%Y%m%d-%H%M).txt"
[ -e "$O" ] && O="${O%.txt}-$(date +%S).txt"	# do not overwrite the log of a run started in the same minute
[ -f root/html/1m.bin ] || { echo "no root/html/1m.bin (run build.sh first)"; exit 1; }
ssh "$PI" 'mkdir -p /tmp/ngx/logs' && scp -q -r "${CONF_DIR:-root/conf}" root/html native/nginx "$PI":/tmp/ngx/ || { echo "scp failed"; exit 1; }
cleanup() {
    cond_restore
    ssh "$PI" 'p=$(cat /tmp/ngx.pid 2>/dev/null); [ -n "$p" ] && grep -q nginx /proc/$p/comm 2>/dev/null && kill $p
rm -f /tmp/ngx.pid
[ -f /tmp/ngx.gov ] && sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor < /tmp/ngx.gov >/dev/null && rm -f /tmp/ngx.gov
true'
}
trap cleanup EXIT
trap 'exit 130' INT TERM
. ../rpi-baremetal-port/tools/pi-cond.sh	# ONECORE=1, SETTLE=<s> (ARM_NATIVE_BENCHMARK §5.5)
{
echo "# nginx (same sources, glibc static) on Linux native (Pi 5, taskset -c 1, performance), $(date '+%Y-%m-%d %H:%M'), $PI ($(ssh "$PI" uname -r)), client $CLIENT_HOST${MODE:+, MODE=$MODE}${RESOURCE:+, RESOURCE}${ONECORE:+, ONECORE (eth0 interrupt on core 1)}${SETTLE:+, SETTLE=$SETTLE}"
cond_setup || exit 1
ssh "$PI" '[ -f /tmp/ngx.gov ] || cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor > /tmp/ngx.gov
echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null
nohup taskset -c 1 /tmp/ngx/nginx -p /tmp/ngx/ -c conf/nginx.conf > /tmp/ngx.log 2>&1 & echo $! > /tmp/ngx.pid'
sleep 1
# RESOURCE=1: before and after the client measurement, print nginx resident memory (VmRSS, peak VmHWM), and CPU time of the whole Pi (non-idle in /proc/stat) and
# of nginx (resource comparison, README §7)
res() { printf '%s ' "$1"; ssh "$PI" 'p=$(cat /tmp/ngx.pid); echo "nginx $(grep -E "VmRSS|VmHWM" /proc/$p/status | tr -s " \t" " " | tr "\n" " ")cpu_ticks=$(awk "{print \$14+\$15}" /proc/$p/stat) pi_busy_ticks=$(awk "/^cpu /{print \$2+\$3+\$4+\$7+\$8}" /proc/stat) (USER_HZ=$(getconf CLK_TCK))"'; }
[ -n "${RESOURCE:-}" ] && res before
scp -q nginx-client.sh "$CLIENT_HOST":/tmp/nginx-client.sh && ssh "$CLIENT_HOST" MODE="${MODE:-}" REPEAT="${REPEAT:-9}" ${CLIENT_CPUS:+taskset -c $CLIENT_CPUS} bash /tmp/nginx-client.sh "$IP"
[ -n "${RESOURCE:-}" ] && res after
ssh "$PI" 'head -3 /tmp/ngx.log'
} | tee "$O"
