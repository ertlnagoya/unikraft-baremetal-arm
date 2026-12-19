#!/usr/bin/env bash
# client-placement.sh — wrk -c8 from the wired client with its threads on chosen CPUs (ARM_NATIVE_BENCHMARK §4.10)
#
#   bash client-placement.sh native|<bare-metal image> [rounds, default 2]
#   ONLY=default bash client-placement.sh ...   the same placement again and again (rounds of it)
#   EXTRA="arm_freq_min=2400" ...               more lines for tryboot.txt (bare metal)
#   DELAY=70 ...                                wait so long after the server answers before the first wrk
#
# CLIENT_HOST picks the client (default pi5b, where wrk is in ~/wrk-bin), WRK the command there. Looks for the client state behind the 62,000 req/s of the night of 2026-10-31. Stops if another measurement runs on the client.
# Prints: <CPUs>-t<threads> <req/s> p50 p99. Log: ../rpi-baremetal-port/evidence/clientplace-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"; IP="${IP:-192.0.2.10}"; C="${CLIENT_HOST:-pi5b}"; WRK="${WRK:-LD_LIBRARY_PATH=\$HOME/wrk-bin \$HOME/wrk-bin/wrk}"; WHAT="$1"; R="${2:-2}"
O="../rpi-baremetal-port/evidence/clientplace-$(date +%Y%m%d-%H%M).txt"
ssh "$C" 'pgrep -f run_phase' >/dev/null && { echo "another measurement runs on $C"; exit 1; }
once() {	# <cpus> <threads>: also the CPUs wrk's threads and eth0's interrupt thread are on after 3 s, and what else is busy
    local pre=""; [ "$1" = default ] || pre="taskset -c $1"
    echo "$1-t$2 $(ssh "$C" "$pre env $WRK -t$2 -c8 -d5s --timeout 5s --latency http://$IP:8080/ > /tmp/cp.$$ & sleep 3; ps -eLo comm,psr,pcpu | awk '/^wrk/{w=w\" \"\$2} /^irq.*eth/{q=\$2} END{print \"wrk-cpus\" w, \"irq-cpu\", q}' > /tmp/cq.$$; ps -eo comm,pcpu --sort=-pcpu | awk 'NR>1 && \$1!=\"wrk\" && \$2>50{printf \"busy=%s:%s \", \$1, \$2}' >> /tmp/cq.$$; wait; awk '/50%/{a=\$2} /99%/{b=\$2} /Requests.sec/{r=\$2} END{printf \"%s p50=%s p99=%s \", r, a, b}' /tmp/cp.$$; tr '\\n' ' ' < /tmp/cq.$$; rm -f /tmp/cp.$$ /tmp/cq.$$")"
}
stop_native() { ssh "$PI" 'pkill -x rpinet; G=/sys/devices/system/cpu/cpufreq/policy0/scaling_governor; cat /tmp/cp.gov 2>/dev/null | sudo tee $G >/dev/null; rm -f /tmp/cp.gov /tmp/rpinet'; }
{
echo "# $WHAT, client $C, $(date '+%F %T'), ONLY=${ONLY:-} DELAY=${DELAY:-0} EXTRA=${EXTRA:-}"
if [ "$WHAT" = native ]; then
    trap stop_native EXIT
    scp -q native/rpinet "$PI":/tmp/rpinet
    ssh "$PI" 'G=/sys/devices/system/cpu/cpufreq/policy0/scaling_governor; cat $G > /tmp/cp.gov; echo performance | sudo tee $G >/dev/null; nohup taskset -c 1 /tmp/rpinet >/dev/null 2>&1 &'
    sleep 1
else
    (cd ../rpi-baremetal-port && TRYBOOT_EXTRA="pciex4_reset=0 ${EXTRA:-}" bash pi-checkpoints.sh "../rpi-net-port/$WHAT" >/dev/null 2>&1) &
    sleep 20
    for _ in $(seq 120); do [ "$(curl -s -m 2 http://$IP:8080/ | head -c 8)" = unikraft ] && break; sleep 2; done
fi
sleep "${DELAY:-0}"
for r in $(seq "$R"); do
    if [ -n "${ONLY:-}" ]; then once "$ONLY" 2; continue; fi
    for c in default 0 1 2 3; do once "$c" 2; done
    for c in 0,1 0,2 0,3 1,2 1,3 2,3 0-3; do once "$c" 2; done
    once 0-3 4
done
[ "$WHAT" = native ] || wait
} 2>&1 | tee "$O"
