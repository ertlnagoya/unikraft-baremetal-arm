#!/usr/bin/env bash
# apps-3way.sh — performance and resource use of the ported apps on the Pi 5 in one session: SQLite (speedtest1), the small
# server (rpi-net-port), nginx and Redis, each on Linux native, Unikraft KVM and Unikraft bare metal (ARM_NATIVE_BENCHMARK §1.4 and §2.2)
#
#   bash apps-3way.sh perf      REPS rounds (default 3); in each, every app on native, KVM and bare metal in turn
#   bash apps-3way.sh stats     once per app, the statistics builds on KVM and bare metal (TLSF's own peak since main)
#   bash apps-3way.sh sqlite    REPS rounds of SQLite on native and KVM only (2026-11-03: in the first perf run, rounds 2 and 3
#                               of these found /tmp emptied by the bare-metal reboot; the copies are now made before each run)
#   bash apps-3way.sh sqlite-bm REPS rounds of SQLite on native, KVM and bare metal in turn (2026-12-19). With SETTLE=<s>, native (and so
#                               KVM after it) starts only when the Pi has been up for <s> s: bare metal, last in a round, reboots it
#   bash apps-3way.sh net-extra the small server's KVM statistics build (waiting for the guest to end) and the builds with
#                               lwIP's TIME_WAIT connections limited to 64 (as nginx), on KVM and bare metal
#   bash apps-3way.sh dcache-stats once each, the statistics builds of SQLite and the seven servers with the dentry cache at 64 (the
#                               default) and off (-nodcache), on KVM and bare metal (the cache's memory, 2026-11-09)
#   bash apps-3way.sh notw-stats  the small server's statistics builds with and without lwIP's TIME_WAIT limit, on KVM and bare
#                               metal: is the larger peak of 2026-11-03 (ARM_NATIVE_BENCHMARK §2.2) the TIME_WAIT connections (2026-11-12)
#   bash apps-3way.sh apps4       REPS rounds of memcached, lighttpd, HAProxy and dnsmasq (2026-11-04) on native, KVM and bare metal
#   bash apps-3way.sh apps4-stats once each, their statistics builds on KVM and bare metal (TLSF's own peak)
#   bash apps-3way.sh coal        REPS rounds (default 3) of the seven servers on native and KVM, once for each value in COALS
#                               (default "49 1") of the interrupt moderation of the RP1 Ethernet (rx-usecs and tx-usecs; Pi OS 49).
#                               The bare-metal driver leaves the GEM's moderation at 0 (read on 2026-11-05). On Linux 0 strands
#                               received frames until a retransmission (~200 ms stalls), so 1 (one 800 ns step) stands for none
#                               (ARM_NATIVE_BENCHMARK §1.6). Linux's own NAPI settings stay at the Pi OS values; 49 again at the end
#   bash apps-3way.sh psh       REPS rounds (default 3) of the seven servers on native and KVM with the Pi's rx/tx-usecs at 1 (as coal 1)
#                               and on bare metal, after lwIP got PSH at the end of multi-vector writes (LWIP_WRITEV_PSH, the default
#                               from 2026-11-06; ARM_NATIVE_BENCHMARK §1.7). The client stays at its Pi OS settings. 49 again at the end
#   bash apps-3way.sh amp       as psh, with the GEM's AMP at the Linux value on bare metal (RP1GEM_AMP, the default from 2026-11-06),
#                               and native measured twice: as booted (native-cold) and after the Pi has sent 64 MiB (native-warm).
#                               Right after boot native's many-connection rates are lower and vary (the low state, ARM_NATIVE_BENCHMARK
#                               §1.7). The 64 MiB alone did not always leave it (2026-11-06), so since 2026-11-07 they are sent with
#                               TXUBR masked (GEM IDR, enabled again after), which always does. KVM is measured after it (kvm-warm).
#                               The eth0 TX queue's BQL limit is logged before each Linux run, the eth0 interrupts during it after.
#                               APPS (default all seven) picks the apps
#   bash apps-3way.sh amp-pin   as amp, with the client's tools on cores CLIENT_CPUS (default 1-3) of the client (taskset). The
#                               client's eth0 interrupts all go to its core 0 (no RPS), and a client process placed there is
#                               slower (Redis 8 connections 85k against 102k on bare metal, 2026-11-06, ARM_NATIVE_BENCHMARK §1.7).
#                               Without pinning, wrk, redis-benchmark and the memcached client land on core 0 or not by chance.
#                               CLIENT_CPUS also works with the other modes and with each port's run-*.sh
#   bash apps-3way.sh bm-fwclock    the three servers on bare metal once each with only pciex4_reset=0 (no arm_freq_min): the
#                               firmware's own clocks, which hold for the first ~60 s (the 1- and 8-connection tests fall
#                               inside it; the later tests may not)
#
# Images: the current defaults (TLSF without clearing at boot) of each port, and for SQLite the builds of §1.2
# (TLSF, AOR string functions, strcspn, SSBS; quiet; on KVM without clearing at boot, on bare metal the heap spread over the
# DRAM regions). Native: the same
# sources built for Linux (build-native.sh of each port). One core (taskset -c 1) and governor performance on native and KVM;
# KVM guests -m 3G (SQLite) or 512M (servers). The servers are measured from pi5b with each port's client script.
# The servers run longer than the ~60 s after which the firmware lowers the bare-metal clocks (§4.10 item 12), so bare metal
# gets arm_freq_min=2400 in tryboot.txt (ARM kept at 2.4 GHz; core 500 MHz from the start). SQLite finishes in ~20 s and runs
# without it, as in §1.2.
# ONECORE=1 and SETTLE=<s> pass through to each port's run-native.sh and run-kvm.sh (rpi-baremetal-port/tools/pi-cond.sh): the Pi's
# Ethernet interrupt also on core 1, and native and KVM measured only after the Pi has been up for <s> s (ARM_NATIVE_BENCHMARK §5.5).
# CLIENT_IDLE=1 (2026-12-19) logs the load of the client (a shared machine) before each server run and waits while other programs use
# more than 5% of its CPUs; after 30 minutes of that the whole run stops.
# Records: evidence/apps3way-<mode>-<datetime>.txt here; each server run also leaves its own log in its port's evidence/.
# Prerequisites (built on the Mac): see the image list below; native/speedtest1, rpi-net-port native/rpinet,
# rpi-nginx-port native/nginx, rpi-redis-port native/redis-server
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
REPS="${REPS:-3}"
APPS="${APPS:-net nginx redis memcached lighttpd haproxy dnsmasq}"	# amp and amp-pin only: the apps to measure, in this order
UKSUF="${UKSUF:-}"	# amp and amp-pin only: suffix of the Unikraft images of APPS, e.g. -nodcache for the dentry cache off (on by default from 2026-11-08; -dcache was the cache before that)
export CLIENT_HOST="${CLIENT_HOST:-pi5b}"
# amp-pin keeps the conditions of the amp run of 2026-11-06 13:43 unless they are given: ONECORE=1 SETTLE=180 and force_turbo=1
# (the first amp-pin run, 18:16, lacked them: native's eth0 interrupt was not on core 1 and bare metal's core clock was 500 MHz)
[ "${1:-}" = amp-pin ] && export ONECORE="${ONECORE-1}" SETTLE="${SETTLE-180}" BM_SERVER_TRYBOOT="${BM_SERVER_TRYBOOT:-pciex4_reset=0 force_turbo=1}"
BM_SERVER_TRYBOOT="${BM_SERVER_TRYBOOT:-pciex4_reset=0 arm_freq_min=2400}"	# firmware settings. pciex4_reset=0 force_turbo=1 keeps ARM 2.4 GHz and core 910 MHz like Linux (§4.10 item 12, §5.5)
WHAT="${1:?usage: apps-3way.sh perf|stats}"
[ "$WHAT" = amp-pin ] && export CLIENT_CPUS="${CLIENT_CPUS:-1-3}"
OUT="$PWD/evidence/apps3way-$WHAT-$(date +%Y%m%d-%H%M).txt"
SQ=../rpi-sqlite-port
SQ_KVM=qemu-virt-tlsf-aor-strcspn-ssbs-nozero-quiet	# no clearing at boot, so QEMU's resident memory is what the guest touches
SQ_BM=rpi-size400-tlsf-aor-strcspn-ssbs-spread-quiet-result
SQ_KVM_STATS=qemu-virt-tlsf-aor-strcspn-ssbs-tlsfstats
SQ_BM_STATS=rpi-size400-tlsf-aor-strcspn-ssbs-spread-tlsfstats-result
ST_ARGS="${ST_ARGS:---memdb --size 400 --testset main}"
log() { echo "$*" | tee -a "$OUT"; }
gov() { ssh "$PI" "echo $1 | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"; }
newest() { ls -t "$1"/evidence/$2 2>/dev/null | head -1; }

# speedtest1 under python's getrusage: the time speedtest1 prints (TOTAL) or the quiet image's main time, and the peak
# resident memory of the child (speedtest1 itself, or QEMU)
sqlite_native() {
    scp -q $SQ/native/speedtest1 "$PI":/tmp/	# again each time: a bare-metal run reboots the Pi, which empties /tmp
    gov performance
    log "sqlite native rep=$r $(ssh "$PI" "python3 -c '
import resource, subprocess, time
t = time.time()
p = subprocess.run([\"taskset\", \"-c\", \"1\", \"/tmp/speedtest1\"] + \"$ST_ARGS\".split(), capture_output=True, text=True)
tot = [l.split()[-1] for l in p.stdout.splitlines() if \"TOTAL\" in l]
print(\"total=%s process_wall_s=%.2f maxrss_kib=%d\" % (tot[0] if tot else \"none\", time.time() - t, resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss))
'")"
    gov "$GOV0"
}
sqlite_kvm() {	# <config>
    scp -q $SQ/build-artifacts/sqlite_$1.img "$PI":/tmp/
    gov performance
    log "sqlite kvm $1 rep=$r $(ssh "$PI" "python3 -c '
import resource, subprocess, time
t = time.time()
p = subprocess.run(\"taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 3G -display none -monitor none -no-reboot -net none -serial stdio -kernel /tmp/sqlite_$1.img\".split() + [\"-append\", \"speedtest1 -- $ST_ARGS\"], capture_output=True)
out = p.stdout.decode(errors=\"replace\").replace(\"\\r\", \"\").replace(\"\\0\", \"\")
keep = [w for l in out.splitlines() for w in l.split() if w.startswith((\"wall_us=\", \"main_ns=\", \"rc=\", \"peak_since_main=\"))]
print(\" \".join(keep), \"qemu_wall_s=%.2f qemu_maxrss_kib=%d\" % (time.time() - t, resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss))
'")"
    gov "$GOV0"
}
# stop the whole run if a bare-metal run cannot be prepared: tryboot.txt left on the Pi (by a run stopped while the Pi was in
# bare metal, 2026-11-04) makes every later bare-metal run fail. Check it, then `ssh <pi> sudo bash pi-tryboot.sh clean`
bm_ready() {	# <label>
    ssh "$PI" '[ ! -e /boot/firmware/tryboot.txt ]' && return 0
    log "$1: /boot/firmware/tryboot.txt is left on $PI; stopping (check it, then run pi-tryboot.sh clean there)"
    exit 1
}
sqlite_bm() {	# <config>
    local res=""
    bm_ready "sqlite baremetal $1 rep=$r"
    bash pi-checkpoints.sh "$SQ/build-artifacts/sqlite_$1.img" > /dev/null 2>&1 \
        || { log "sqlite baremetal $1 rep=$r FAILED (pi-checkpoints.sh: $(tail -1 evidence/pi-checkpoints.log | cut -d' ' -f3-))"; return; }
    for _ in $(seq 60); do
        res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null) && [ -n "$res" ] && break
        sleep 15
    done
    log "sqlite baremetal $1 rep=$r $(echo "${res:-FAILED}" | tr '\n' ' ')"
}
client_idle() {
    [ -n "${CLIENT_IDLE:-}" ] || return 0
    local l i
    for i in $(seq 60); do
        l=$(ssh -o ConnectTimeout=10 "$CLIENT_HOST" 'b() { awk "/^cpu /{print \$2+\$3+\$4+\$7+\$8, \$2+\$3+\$4+\$5+\$6+\$7+\$8}" /proc/stat; }
sleep 1; a=$(b); sleep 2; c=$(b); echo "$a $c" | awk "{printf \"busy_pct=%.1f \", 100*(\$3-\$1)/(\$4-\$2)}"
echo "load $(cut -d" " -f1-3 /proc/loadavg) top $(ps -eo comm,pcpu --sort=-pcpu | awk "NR>1 && NR<4{printf \"%s:%s \", \$1, \$2}")"')
        log "# client before the run: ${l:-no answer}"
        echo "$l" | awk -F'[= ]' '/^busy_pct=/{exit !($2 <= 5)} {exit 1}' && return 0
        sleep 30
    done
    log "# the client stayed busy; stopping"; exit 1
}
# a server run through its port's script; the log goes to the port's evidence/ and is also copied here
server() {	# <port dir> <env label> <log glob> <command...>
    local d="$1" env="$2" glob="$3"; shift 3
    log "### $(basename "$d") $env rep=$r"
    case "$env" in baremetal*) bm_ready "$(basename "$d") $env rep=$r" ;; esac
    client_idle
    (cd "$d" && "$@") > /dev/null 2>&1
    local f; f=$(newest "$d" "$glob")
    log "# log: $d/${f#$d/}"
    grep -av "^ *\[\|^\s*$" "$f" | grep -a "^#\|client:\|req_per_s\|requests=\|redis-cli:\|memory:\|before \|after \|P4: \|curl\|source\|sink\|result:\| up:\|guest IP\|check:\|rate:" | cut -c1-400 | tee -a "$OUT" > /dev/null
}

GOV0=$(ssh "$PI" cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)
trap 'gov "$GOV0"' EXIT
log "# apps-3way $WHAT $(date '+%F %T') on $PI ($(ssh "$PI" uname -r)), client $CLIENT_HOST, REPS=$REPS, bare-metal servers with tryboot.txt + $BM_SERVER_TRYBOOT${ONECORE:+, ONECORE}${SETTLE:+, SETTLE=$SETTLE}${CLIENT_CPUS:+, client tools on cores $CLIENT_CPUS}"
client_info() {	# the client's eth0 interrupt, its CPU affinity, RPS and the clocks of its cores
    ssh "$CLIENT_HOST" bash -s <<'EOS'
i=$(awk '/eth0/{sub(":", "", $1); print $1; exit}' /proc/interrupts)
echo "eth0 irq $i affinity $(cat /proc/irq/$i/smp_affinity_list) rps $(cat /sys/class/net/eth0/queues/rx-0/rps_cpus) clocks $(cat /sys/devices/system/cpu/cpu[0-3]/cpufreq/scaling_cur_freq | tr '\n' ' ')"
EOS
}
[ -n "${CLIENT_CPUS:-}" ] && log "# client: $(client_info)"
case "$WHAT" in
perf)
    log "# images: $(cd .. && shasum -a 256 rpi-sqlite-port/native/speedtest1 rpi-sqlite-port/build-artifacts/sqlite_{$SQ_KVM,$SQ_BM}.img rpi-net-port/native/rpinet rpi-net-port/build-artifacts/net_{qemu-virt,rpi-irq}.img rpi-nginx-port/native/nginx rpi-nginx-port/build-artifacts/nginx_{qemu-virt,rpi}.img rpi-redis-port/native/redis-server rpi-redis-port/build-artifacts/redis_{qemu-virt,rpi}.img | awk '{printf "%s %s, ", substr($1, 1, 12), $2}')"
    for r in $(seq "$REPS"); do
        sqlite_native
        sqlite_kvm $SQ_KVM
        sqlite_bm $SQ_BM
        server ../rpi-net-port native "compare-native-*" env RESOURCE=1 bash run-native.sh
        server ../rpi-net-port kvm "compare-kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/net_qemu-virt.img
        server ../rpi-net-port baremetal "compare-baremetal-*" env CLIENT=compare TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/net_rpi-irq.img
        server ../rpi-nginx-port native "native-*" env RESOURCE=1 bash run-native.sh
        server ../rpi-nginx-port kvm "kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/nginx_qemu-virt.img
        server ../rpi-nginx-port baremetal "baremetal-*" env TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/nginx_rpi.img
        server ../rpi-redis-port native "native-*" env RESOURCE=1 bash run-native.sh
        server ../rpi-redis-port kvm "kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/redis_qemu-virt.img
        server ../rpi-redis-port baremetal "baremetal-*" env TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/redis_rpi.img
    done
    ;;
stats)
    r=1
    sqlite_kvm $SQ_KVM_STATS
    sqlite_bm $SQ_BM_STATS
    server ../rpi-net-port kvm-stats "compare-kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/net_qemu-virt-stats.img
    server ../rpi-net-port baremetal-stats "compare-baremetal-*" env CLIENT=compare TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/net_rpi-irq-stats.img
    server ../rpi-nginx-port kvm-stats "kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/nginx_qemu-virt-tlsf-stats.img
    server ../rpi-nginx-port baremetal-stats "baremetal-*" env TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/nginx_rpi-tlsf-stats.img
    server ../rpi-redis-port kvm-stats "kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/redis_qemu-virt-stats.img
    server ../rpi-redis-port baremetal-stats "baremetal-*" env TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/redis_rpi-stats.img
    ;;
sqlite)
    for r in $(seq "$REPS"); do
        sqlite_native
        sqlite_kvm $SQ_KVM
    done
    ;;
sqlite-bm)
    log "# images: $(cd .. && shasum -a 256 rpi-sqlite-port/native/speedtest1 rpi-sqlite-port/build-artifacts/sqlite_{$SQ_KVM,$SQ_BM}.img | awk '{printf "%s %s, ", substr($1, 1, 12), $2}')"
    for r in $(seq "$REPS"); do
        [ -n "${SETTLE:-}" ] && log "# $(ssh "$PI" "u=\$(cut -d. -f1 /proc/uptime); [ \$u -lt $SETTLE ] && sleep \$(( $SETTLE - u )); echo up \$(cut -d. -f1 /proc/uptime) s")"
        sqlite_native
        sqlite_kvm $SQ_KVM
        sqlite_bm $SQ_BM
    done
    ;;
net-extra)
    r=1
    server ../rpi-net-port kvm-stats "compare-kvm-*" env RESOURCE=1 WAIT_GUEST_END=1 bash run-kvm.sh build-artifacts/net_qemu-virt-stats.img
    server ../rpi-net-port kvm-tw64 "compare-kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/net_qemu-virt-tw64.img
    server ../rpi-net-port baremetal-tw64 "compare-baremetal-*" env CLIENT=compare TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/net_rpi-irq-tw64.img
    ;;
coal)
    coal() {	# <usecs>: set rx-usecs and tx-usecs of eth0 on the Pi; prints what the driver took
        ssh "$PI" "sudo ethtool -C eth0 rx-usecs $1 tx-usecs $1 && sudo ethtool -c eth0 | grep -E '^(rx|tx)-usecs:' | tr -s '\t ' ' ' | tr '\n' ' '"
    }
    trap 'coal 49 > /dev/null; gov "$GOV0"' EXIT
    log "# images: $(cd .. && shasum -a 256 rpi-net-port/native/rpinet rpi-net-port/build-artifacts/net_qemu-virt.img rpi-nginx-port/native/nginx rpi-nginx-port/build-artifacts/nginx_qemu-virt.img rpi-redis-port/native/redis-server rpi-redis-port/build-artifacts/redis_qemu-virt.img $(for a in memcached lighttpd haproxy dnsmasq; do echo rpi-$a-port/native/* rpi-$a-port/build-artifacts/${a}_qemu-virt.img; done) | awk '{printf "%s %s, ", substr($1, 1, 12), $2}')"
    for r in $(seq "$REPS"); do
        for a in net nginx redis memcached lighttpd haproxy dnsmasq; do
            for env in native kvm; do
                for c in ${COALS:-49 1}; do
                    log "# coalescing: $(coal $c)" || exit 1
                    case "$a.$env" in
                    net.native) server ../rpi-net-port native-coal$c "compare-native-*" env RESOURCE=1 bash run-native.sh ;;
                    net.kvm) server ../rpi-net-port kvm-coal$c "compare-kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/net_qemu-virt.img ;;
                    *.native) server ../rpi-$a-port native-coal$c "native-*" env RESOURCE=1 bash run-native.sh ;;
                    *.kvm)
                        case $a in nginx) img=nginx_qemu-virt.img ;; redis) img=redis_qemu-virt.img ;; *) img=${a}_qemu-virt.img ;; esac
                        server ../rpi-$a-port kvm-coal$c "kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/$img ;;
                    esac
                done
            done
        done
    done
    log "# coalescing at the end: $(coal 49)"
    ;;
psh)
    coal() { ssh "$PI" "sudo ethtool -C eth0 rx-usecs $1 tx-usecs $1 && sudo ethtool -c eth0 | grep -E '^(rx|tx)-usecs:' | tr -s '\t ' ' ' | tr '\n' ' '"; }
    trap 'coal 49 > /dev/null; gov "$GOV0"' EXIT
    log "# images: $(cd .. && shasum -a 256 rpi-net-port/build-artifacts/net_{qemu-virt,rpi-irq}.img rpi-nginx-port/build-artifacts/nginx_{qemu-virt,rpi}.img rpi-redis-port/build-artifacts/redis_{qemu-virt,rpi}.img $(for a in memcached lighttpd haproxy dnsmasq; do echo rpi-$a-port/build-artifacts/${a}_{qemu-virt,rpi}.img; done) | awk '{printf "%s %s, ", substr($1, 1, 12), $2}')"
    for r in $(seq "$REPS"); do
        for a in net nginx redis memcached lighttpd haproxy dnsmasq; do
            for env in native kvm baremetal; do
                case "$a.$env" in
                *.native|*.kvm) log "# coalescing: $(coal 1)" || exit 1 ;;	# again each time: a bare-metal run reboots the Pi (Pi OS 49)
                esac
                case "$a.$env" in
                net.native) server ../rpi-net-port native-coal1 "compare-native-*" env RESOURCE=1 bash run-native.sh ;;
                net.kvm) server ../rpi-net-port kvm-coal1 "compare-kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/net_qemu-virt.img ;;
                net.baremetal) server ../rpi-net-port baremetal "compare-baremetal-*" env CLIENT=compare TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/net_rpi-irq.img ;;
                *.native) server ../rpi-$a-port native-coal1 "native-*" env RESOURCE=1 bash run-native.sh ;;
                *.kvm) server ../rpi-$a-port kvm-coal1 "kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/${a}_qemu-virt.img ;;
                *.baremetal) server ../rpi-$a-port baremetal "baremetal-*" env TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/${a}_rpi.img ;;
                esac
            done
        done
    done
    log "# coalescing at the end: $(coal 49)"
    ;;
amp|amp-pin)
    coal() { ssh "$PI" "sudo ethtool -C eth0 rx-usecs $1 tx-usecs $1 && sudo ethtool -c eth0 | grep -E '^(rx|tx)-usecs:' | tr -s '\t ' ' ' | tr '\n' ' '"; }
    bql() { ssh "$PI" "cat /sys/class/net/eth0/queues/tx-0/byte_queue_limits/limit"; }
    warm() { ssh "$PI" 'head -c 67108864 /dev/zero' | wc -c | tr -d ' '; }	# 64 MiB from the Pi over ssh (eth0)
    # native's high state for native-warm (2026-11-07, ARM_NATIVE_BENCHMARK §1.7): the 64 MiB alone sometimes leaves native in the
    # low state, so TXUBR (GEM interrupt bit 3) is masked through the GEM's IDR while the 64 MiB go out, and enabled again through
    # IER before the measurement; native then stays in the high state until eth0 is set up again (a reboot or ip link down/up)
    gem() { ssh "$PI" "sudo busybox devmem $1 32 ${2:-}"; }
    high() { gem 0x1f0010002c 0x8; local n; n=$(warm); gem 0x1f00100028 0x8; echo "$n bytes with TXUBR masked, IMR $(gem 0x1f00100030)"; }
    eirq() { ssh "$PI" "awk '/ eth0\$/{print \$3}' /proc/interrupts"; }	# eth0 interrupts on core 1 (ONECORE)
    trap 'coal 49 > /dev/null; gov "$GOV0"' EXIT
    log "# images: $(cd .. && shasum -a 256 rpi-net-port/build-artifacts/net_{qemu-virt,rpi-irq}.img rpi-nginx-port/build-artifacts/nginx_{qemu-virt,rpi}.img rpi-redis-port/build-artifacts/redis_{qemu-virt,rpi}.img $(for a in memcached lighttpd haproxy dnsmasq; do echo rpi-$a-port/build-artifacts/${a}_{qemu-virt,rpi}.img; done) | awk '{printf "%s %s, ", substr($1, 1, 12), $2}')"
    [ -n "$UKSUF" ] && log "# Unikraft images $UKSUF: $(cd .. && for a in $APPS; do shasum -a 256 rpi-$a-port/build-artifacts/${a}_{qemu-virt,rpi}$UKSUF.img; done | awk '{printf "%s %s, ", substr($1, 1, 12), $2}')"
    for r in $(seq "$REPS"); do
        for a in $APPS; do
            for env in native-cold native-warm kvm-warm baremetal; do
                case "$env" in
                native-cold) log "# coalescing: $(coal 1)" || exit 1 ;;	# again each time: a bare-metal run reboots the Pi (Pi OS 49)
                native-warm) log "# sent $(high) from the Pi" ;;
                esac
                case "$env" in native*|kvm*) log "# BQL limit of eth0 tx-0: $(bql)"; i0=$(eirq) ;; esac
                case "$a.$env" in
                net.native*) server ../rpi-net-port $env "compare-native-*" env RESOURCE=1 bash run-native.sh ;;
                net.kvm*) server ../rpi-net-port $env "compare-kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/net_qemu-virt.img ;;
                net.baremetal) server ../rpi-net-port baremetal "compare-baremetal-*" env CLIENT=compare TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/net_rpi-irq.img ;;
                *.native*) server ../rpi-$a-port $env "native-*" env RESOURCE=1 bash run-native.sh ;;
                *.kvm*) server ../rpi-$a-port $env "kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/${a}_qemu-virt$UKSUF.img ;;
                *.baremetal) server ../rpi-$a-port baremetal "baremetal-*" env TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/${a}_rpi$UKSUF.img ;;
                esac
                case "$env" in native*|kvm*) log "# eth0 interrupts on core 1 during $env: $(( $(eirq) - i0 ))" ;; esac
            done
        done
    done
    log "# coalescing at the end: $(coal 49)"
    ;;
bm-fwclock)
    r=1
    server ../rpi-net-port baremetal-fwclock "compare-baremetal-*" env CLIENT=compare TRYBOOT_EXTRA=pciex4_reset=0 bash run-baremetal.sh build-artifacts/net_rpi-irq.img
    server ../rpi-nginx-port baremetal-fwclock "baremetal-*" env TRYBOOT_EXTRA=pciex4_reset=0 bash run-baremetal.sh build-artifacts/nginx_rpi.img
    server ../rpi-redis-port baremetal-fwclock "baremetal-*" env TRYBOOT_EXTRA=pciex4_reset=0 bash run-baremetal.sh build-artifacts/redis_rpi.img
    ;;
apps4)
    for r in $(seq "$REPS"); do
        for a in memcached lighttpd haproxy dnsmasq; do
            server ../rpi-$a-port native "native-*" env RESOURCE=1 bash run-native.sh
            server ../rpi-$a-port kvm "kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/${a}_qemu-virt.img
            server ../rpi-$a-port baremetal "baremetal-*" env TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/${a}_rpi.img
        done
    done
    ;;
apps4-stats)
    r=1
    for a in memcached lighttpd haproxy dnsmasq; do
        server ../rpi-$a-port kvm-stats "kvm-*" env RESOURCE=1 WAIT_EXIT=1 bash run-kvm.sh build-artifacts/${a}_qemu-virt-stats.img
        server ../rpi-$a-port baremetal-stats "baremetal-*" env TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/${a}_rpi-stats.img
    done
    ;;
dcache-stats)
    # the statistics builds of SQLite and the seven servers with the dentry cache at its default (64) and off (-nodcache), in turn
    # for each app, on KVM and bare metal: how much memory the cache adds (2026-11-09). KVM waits for the guest's end
    # where the port's script can (as net-extra and apps4-stats)
    r=1
    for s in "" -nodcache; do sqlite_kvm $SQ_KVM_STATS$s; sqlite_bm $SQ_BM_STATS$s; done
    for s in "" -nodcache; do
        server ../rpi-net-port kvm-stats$s "compare-kvm-*" env RESOURCE=1 WAIT_GUEST_END=1 bash run-kvm.sh build-artifacts/net_qemu-virt-stats$s.img
        server ../rpi-net-port baremetal-stats$s "compare-baremetal-*" env CLIENT=compare TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/net_rpi-irq-stats$s.img
    done
    for s in "" -nodcache; do
        server ../rpi-nginx-port kvm-stats$s "kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/nginx_qemu-virt-tlsf-stats$s.img
        server ../rpi-nginx-port baremetal-stats$s "baremetal-*" env TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/nginx_rpi-tlsf-stats$s.img
    done
    for s in "" -nodcache; do
        server ../rpi-redis-port kvm-stats$s "kvm-*" env RESOURCE=1 bash run-kvm.sh build-artifacts/redis_qemu-virt-stats$s.img
        server ../rpi-redis-port baremetal-stats$s "baremetal-*" env TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/redis_rpi-stats$s.img
    done
    for a in memcached lighttpd haproxy dnsmasq; do
        for s in "" -nodcache; do
            server ../rpi-$a-port kvm-stats$s "kvm-*" env RESOURCE=1 WAIT_EXIT=1 bash run-kvm.sh build-artifacts/${a}_qemu-virt-stats$s.img
            server ../rpi-$a-port baremetal-stats$s "baremetal-*" env TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/${a}_rpi-stats$s.img
        done
    done
    ;;
notw-stats)
    # the 2026-11-03 09:47 statistics build had no TIME_WAIT limit (the default from that day's 198aa9e), and every connection of
    # the close test stayed until the end. Each order: the current build, then -notw. ENVS (default "kvm baremetal") picks
    r=1
    for s in "" -notw; do
        case " ${ENVS:-kvm baremetal} " in *" kvm "*)
        server ../rpi-net-port kvm-stats$s "compare-kvm-*" env RESOURCE=1 WAIT_GUEST_END=1 bash run-kvm.sh build-artifacts/net_qemu-virt-stats$s.img ;; esac
        case " ${ENVS:-kvm baremetal} " in *" baremetal "*)
        server ../rpi-net-port baremetal-stats$s "compare-baremetal-*" env CLIENT=compare TRYBOOT_EXTRA="$BM_SERVER_TRYBOOT" bash run-baremetal.sh build-artifacts/net_rpi-irq-stats$s.img ;; esac
    done
    ;;
esac
log "# done $(date '+%H:%M:%S')"
