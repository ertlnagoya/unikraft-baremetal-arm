#!/usr/bin/env bash
# place-ab.sh — HAProxy on 1 connection: does the rate depend on the image, or on the cores the client's programs land on?
#
#   bash place-ab.sh <image>|native|kvm[=<image>]|wait=<s> [...]     (one tryboot for each image, in the order given; 2026-12-20, ARM_NATIVE_BENCHMARK §1.8)
#
# "native" runs native/haproxy (build-native.sh) on the Pi's Linux under the conditions of native-warm in apps-3way.sh amp-pin: up for
# 180 s, governor performance, server and eth0 interrupt on core 1, rx/tx-usecs 1, after 64 MiB sent with TXUBR masked.
# "kvm" runs build-artifacts/haproxy_qemu-virt.img (or the image given) with run-kvm.sh under the same conditions (kvm-warm).
# "wait=<s>" waits before the next entry: the client keeps a closed connection in TIME_WAIT for 60 s.
# COAL=<us> sets another value of rx/tx-usecs for native and kvm (Pi OS: 49).
# Before each entry the client (a shared machine) is checked, and the run stops if other programs use more than 5% of its CPUs.
#
# While one boot answers (the image returns to Linux after 120 s), runs 3-second wrk -t1 -c1 in turn, each with a new backend:
#   free   backend and wrk on cores 1-3, as apps-3way.sh amp-pin
#   split  backend on core 1, wrk on core 2
#   same   both on core 2
# and samples every 50 ms the core of the backend's main thread and of wrk's thread ("same_core" = share of samples on one core).
# segs_in, segs_out: TCP segments the client received and sent per request (both connections); tw: its TIME_WAIT sockets before the run.
# Log: evidence/place-ab-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"; IP="${IP:-192.0.2.10}"; CLIENT_HOST="${CLIENT_HOST:-pi5b}"; SECS="${SECS:-92}"
BP=../rpi-baremetal-port
O="evidence/place-ab-$(date +%Y%m%d-%H%M).txt"
read -r -d '' CL <<'P'
import os, re, subprocess, sys, tempfile, time
ip, secs = sys.argv[1], float(sys.argv[2])
end = time.time() + secs
wb = os.path.expanduser("~/wrk-bin")
env = dict(os.environ, PATH=wb + ":" + os.environ["PATH"], LD_LIBRARY_PATH=wb)
os.sched_setaffinity(0, {0})
def core(pid, last):
    try:
        t = sorted(map(int, os.listdir("/proc/%d/task" % pid)))
        return int(open("/proc/%d/task/%d/stat" % (pid, t[-1 if last else 0])).read().rsplit(")", 1)[1].split()[36])
    except (OSError, IndexError):
        return None
def segs():
    v = [l.split()[1:] for l in open("/proc/net/snmp") if l.startswith("Tcp:")]
    v = dict(zip(*v))
    return int(v["InSegs"]), int(v["OutSegs"])
with tempfile.TemporaryDirectory() as d:
    open(d + "/index.html", "w").write("Hello from the backend behind HAProxy on Unikraft\n")
    n = 0
    while time.time() + 5 < end:
        c = ("free", "free", "split", "free", "same")[n % 5]
        n += 1
        bc, wc = {"free": ("1-3", "1-3"), "split": ("1", "2"), "same": ("2", "2")}[c]
        b = subprocess.Popen(["taskset", "-c", bc, "python3", "-m", "http.server", "9000", "--bind", "0.0.0.0"], cwd=d,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            time.sleep(0.8)
            tw = re.search(r" tw (\d+)", open("/proc/net/sockstat").read())[1]
            s0 = segs()
            w = subprocess.Popen(["taskset", "-c", wc, "wrk", "-t1", "-c1", "-d3s", "--timeout", "5s", "--latency", "http://%s:8404/" % ip],
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
            s = []
            while w.poll() is None:
                s.append((core(b.pid, False), core(w.pid, True)))
                time.sleep(0.05)
            o = w.stdout.read()
            s1 = segs()
        finally:
            b.terminate()
            b.wait()
        s = [x for x in s if None not in x]
        g = lambda r: (re.search(r, o) or [None, "?"])[1]
        q = int(g(r"(\d+) requests in").replace("?", "0")) or 1
        print("%-5s req_per_s=%s p50=%s p99=%s same_core=%.2f errors=%s segs_in=%.2f segs_out=%.2f tw=%s" % (c, g(r"Requests/sec:\s+(\S+)"), g(r"50%\s+(\d\S*)"), g(r"99%\s+(\d\S*)"),
              sum(x == y for x, y in s) / max(len(s), 1), "yes" if "errors" in o or "Non-2xx" in o else "none",
              (s1[0] - s0[0]) / q, (s1[1] - s0[1]) / q, tw), flush=True)
P
ONECORE=1; SETTLE=180
. $BP/tools/pi-cond.sh
gem() { ssh "$PI" "sudo busybox devmem $1 32 ${2:-}"; }
coal() { ssh "$PI" "sudo ethtool -C eth0 rx-usecs $1 tx-usecs $1; sudo ethtool -c eth0 | grep -E '^(rx|tx)-usecs:' | tr -s '\t ' ' ' | tr '\n' ' '"; }
NATIVE_ON=""
native_stop() {	# stop the server and put the Pi's settings back
    [ -n "$NATIVE_ON" ] || return 0
    ssh "$PI" 'p=$(cat /tmp/haproxy.pid 2>/dev/null); [ -n "$p" ] && grep -q haproxy /proc/$p/comm 2>/dev/null && kill $p
[ -f /tmp/haproxy.gov ] && sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor < /tmp/haproxy.gov > /dev/null
rm -rf /tmp/haproxy.pid /tmp/haproxy.gov /tmp/haproxy.log /tmp/haproxy /tmp/haproxy-native'
    cond_restore
    echo "cond: back to $(coal 49) governor $(ssh "$PI" cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)"
    NATIVE_ON=""
}
linux_cond() {	# the conditions of native and kvm
    NATIVE_ON=1
    cond_setup || return 1
    echo "cond: $(coal "${COAL:-1}")"
    gem 0x1f0010002c 0x8
    local n; n=$(ssh "$PI" 'head -c 67108864 /dev/zero' | wc -c | tr -d ' ')
    gem 0x1f00100028 0x8
    echo "cond: sent $n bytes with TXUBR masked, IMR $(gem 0x1f00100030), BQL limit $(ssh "$PI" cat /sys/class/net/eth0/queues/tx-0/byte_queue_limits/limit)"
}
native_start() {
    linux_cond || return 1
    ssh "$PI" "mkdir -p /tmp/haproxy-native" && scp -q native/haproxy "$PI":/tmp/haproxy && scp -q root-lan/etc/haproxy.cfg "$PI":/tmp/haproxy-native/ || return 1
    ssh "$PI" 'cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor > /tmp/haproxy.gov
echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor > /dev/null
cd /tmp && setsid -f taskset -c 1 /tmp/haproxy -f /tmp/haproxy-native/haproxy.cfg -db < /dev/null > /tmp/haproxy.log 2>&1
sleep 0.5; pgrep -nx haproxy > /tmp/haproxy.pid'
}
client_idle() {
    ssh "$CLIENT_HOST" 'b() { awk "/^cpu /{print \$2+\$3+\$4+\$7+\$8, \$2+\$3+\$4+\$5+\$6+\$7+\$8}" /proc/stat; }
sleep 1; a=$(b); sleep 2; c=$(b); echo "$a $c" | awk "{p = 100*(\$3-\$1)/(\$4-\$2); printf \"client busy %.1f%%\\n\", p; exit p > 5}"'
}
{
trap native_stop EXIT	# in here: the braces are a subshell (pipe to tee)
trap 'exit 130' INT TERM
echo "# place-ab $(date '+%F %T'), $PI, client $CLIENT_HOST, bare metal with tryboot.txt + pciex4_reset=0 force_turbo=1"
for img in "$@"; do
    case "$img" in wait=*) echo "## ${img}"; sleep "${img#wait=}"; continue ;; esac
    client_idle || { echo "the client is busy or does not answer; stopping"; break; }
    if [ "$img" = native ]; then
        echo "## native ($(shasum -a 256 native/haproxy | cut -c1-12), Linux $(ssh "$PI" uname -r)), $(date +%T); client $(ssh "$CLIENT_HOST" 'cut -d" " -f1-3 /proc/loadavg')"
        native_start && nc -z -w 2 "$IP" 8404 && ssh "$CLIENT_HOST" "python3 - $IP $SECS" <<< "$CL" || echo "native run failed"
        native_stop
        continue
    fi
    if [ "${img%%=*}" = kvm ]; then
        K=build-artifacts/haproxy_qemu-virt.img
        [ "$img" = kvm ] || K="${img#kvm=}"
        echo "## kvm $K ($(shasum -a 256 $K | cut -c1-12)), $(date +%T); client $(ssh "$CLIENT_HOST" 'cut -d" " -f1-3 /proc/loadavg')"
        linux_cond && ONECORE=1 SETTLE=$SETTLE CLIENT_HOST="$CLIENT_HOST" PI="$PI" CLIENT_PY=<(printf '%s' "$CL") SECS="$SECS" LOG=/dev/null bash run-kvm.sh $K
        ssh "$PI" 'rm -f /tmp/haproxy_kvm.img'
        native_stop
        continue
    fi
    echo "## $img ($(shasum -a 256 "$img" | cut -c1-12)), $(date +%T); client $(ssh "$CLIENT_HOST" 'cut -d" " -f1-3 /proc/loadavg')"
    (cd $BP && TRYBOOT_EXTRA="pciex4_reset=0 force_turbo=1" bash pi-checkpoints.sh "../rpi-haproxy-port/$img" > /dev/null 2>&1) &
    P=$!
    sleep 20
    up=""
    for _ in $(seq 120); do nc -z -w 2 "$IP" 8404 2>/dev/null && { up=1; break; }; sleep 1; done
    if [ -n "$up" ]; then ssh "$CLIENT_HOST" "python3 - $IP $SECS" <<< "$CL"; else echo "haproxy did not answer"; fi
    wait $P
    tail -1 $BP/evidence/pi-checkpoints.log | cut -c1-160
done
} 2>&1 | tee "$O"
