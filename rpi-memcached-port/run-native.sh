#!/usr/bin/env bash
# run-native.sh — native side of the comparison: on Pi 5 Linux, run memcached built from the same sources (native/memcached)
# on one core, and measure with memcached-client.sh from the wired client (CLIENT_HOST)
#
#   bash build-native.sh && bash run-native.sh
#   BIN=native/memcached-epoll bash run-native.sh     another build (EPOLL=1 bash build-native.sh)
#   SPIN=<cores> bash run-native.sh     while measuring, keep those cores out of idle with a SCHED_IDLE busy loop each (it runs only when
#                                       nothing else wants the core), and print the /proc/stat lines of cores 0 and 1 before and after
#                                       (ARM_NATIVE_BENCHMARK §1.6: is the wait on 8 connections the cores waking from idle?)
#
# With RESOURCE=1, also print the server's resident memory and CPU time before and after measuring (as ../rpi-nginx-port §7).
# Same server options as the Unikraft runs (runner.c). taskset -c 1, governor performance only while measuring.
# When done (even if interrupted), stop memcached and restore the governor. Log: evidence/native-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
IP="${IP:-192.0.2.10}"
CLIENT_HOST="${CLIENT_HOST:-pi5b}"
O="evidence/native-$(date +%Y%m%d-%H%M).txt"
[ -e "$O" ] && O="${O%.txt}-$(date +%S).txt"	# do not overwrite the log of a run started in the same minute
BIN="${BIN:-native/memcached}"
ssh "$PI" rm -f /tmp/memcached	# unlink first: right after an earlier run the old binary may still be running (scp then fails, 2026-11-04)
scp -q "$BIN" "$PI":/tmp/memcached || { echo "scp failed"; exit 1; }
cleanup() {
    [ -n "${SPIN:-}" ] && ssh "$PI" 'pkill -f "^sh -c while :; do :; done" ; true'
    cond_restore
    ssh "$PI" 'p=$(cat /tmp/memcached.pid 2>/dev/null); [ -n "$p" ] && grep -q memcached /proc/$p/comm 2>/dev/null && kill $p
rm -f /tmp/memcached.pid
[ -f /tmp/memcached.gov ] && sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor < /tmp/memcached.gov >/dev/null && rm -f /tmp/memcached.gov
true'
}
trap cleanup EXIT
trap 'exit 130' INT TERM
. ../rpi-baremetal-port/tools/pi-cond.sh	# ONECORE=1, SETTLE=<s> (ARM_NATIVE_BENCHMARK §5.5)
{
echo "# memcached (same sources, glibc static) on Linux native (Pi 5, taskset -c 1, performance), $(date '+%Y-%m-%d %H:%M'), $PI ($(ssh "$PI" uname -r)), $BIN ($(shasum -a 256 "$BIN" | cut -c1-12)), client $CLIENT_HOST${RESOURCE:+, RESOURCE}${SPIN:+, SPIN=$SPIN}${ONECORE:+, ONECORE (eth0 interrupt on core 1)}${SETTLE:+, SETTLE=$SETTLE}"
cond_setup || exit 1
ssh "$PI" '[ -f /tmp/memcached.gov ] || cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor > /tmp/memcached.gov
echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null
# setsid -f: the server stays in the foreground, and with a plain & the ssh session would wait for it
cd /tmp && setsid -f taskset -c 1 /tmp/memcached -p 11211 -U 0 -m 64 -t 1 < /dev/null > /tmp/memcached.log 2>&1
sleep 0.5; pgrep -nx memcached > /tmp/memcached.pid'
sleep 1
# RESOURCE=1: before and after the client measurement, print the server's resident memory (VmRSS, peak VmHWM), and CPU time of the
# whole Pi (non-idle in /proc/stat) and of the server (as ../rpi-nginx-port §7)
res() { printf '%s ' "$1"; ssh "$PI" 'p=$(cat /tmp/memcached.pid); echo "memcached $(grep -E "VmRSS|VmHWM" /proc/$p/status | tr -s " \t" " " | tr "\n" " ")cpu_ticks=$(awk "{print \$14+\$15}" /proc/$p/stat) pi_busy_ticks=$(awk "/^cpu /{print \$2+\$3+\$4+\$7+\$8}" /proc/stat) (USER_HZ=$(getconf CLK_TCK))"'; }
[ -n "${RESOURCE:-}" ] && res before
if [ -n "${SPIN:-}" ]; then
    ssh "$PI" 'for c in $(echo '"$SPIN"' | tr , " "); do setsid -f chrt -i 0 taskset -c $c sh -c "while :; do :; done" < /dev/null > /dev/null 2>&1; done; sleep 0.5
echo "spin: $(pgrep -fc "^sh -c while :; do :; done") busy loops (SCHED_IDLE) on cores '"$SPIN"'"'
fi
st() { ssh "$PI" 'grep -E "^cpu[01] " /proc/stat | tr "\n" " "; echo "(user nice system idle iowait irq softirq, USER_HZ)"' | sed "s/^/$1 /"; }
[ -n "${SPIN:-}${RESOURCE:-}" ] && st stat_before
scp -q memcached-client.sh "$CLIENT_HOST":/tmp/ && ssh "$CLIENT_HOST" ${CAPTURE:+CAPTURE=$CAPTURE} ${CLOAD:+CLOAD=$CLOAD} ${HWTS:+HWTS=$HWTS} ${CFTRACE:+CFTRACE=$CFTRACE} ${CLIENT_CPUS:+taskset -c $CLIENT_CPUS} bash /tmp/memcached-client.sh "$IP"
[ -n "${SPIN:-}${RESOURCE:-}" ] && st stat_after
[ -n "${RESOURCE:-}" ] && res after
ssh "$PI" 'head -3 /tmp/memcached.log'
} | tee "$O"
