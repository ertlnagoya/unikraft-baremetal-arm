#!/usr/bin/env bash
# aligned-recheck.sh — memory, SQLite, nginx and small-server measurements with the bare-metal heap spread over the DRAM
# regions (heapspread.c, ARM_NATIVE_BENCHMARK §4.10), alternating with the same build unspread, with native and KVM in the same session
#
#   bash aligned-recheck.sh memory|sqlite|nginx|net
#
# Prerequisites: build.sh rpi-bench rpi-bench-spread qemu-virt-bench; build-native.sh;
# in ../rpi-sqlite-port the two rpi-size400 images below; in ../rpi-nginx-port rpi-tlsf rpi-tlsf-spread qemu-virt-tlsf, build-native.sh;
# in ../rpi-net-port rpi-irq-buddy rpi-irq-spread qemu-virt-buddy (the spread build uses binary buddy), build-native.sh. Rounds: REPS (default 3).
# Records: evidence/aligned-<what>-<datetime>.txt here, and the logs of the run-*.sh scripts under their own ports
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
REPS="${REPS:-3}"
export CLIENT_HOST="${CLIENT_HOST:-pi5b}"
WHAT="${1:?usage: aligned-recheck.sh memory|sqlite|nginx|net}"
OUT="$PWD/evidence/aligned-$WHAT-$(date +%Y%m%d-%H%M).txt"
log() { echo "$*" | tee -a "$OUT"; }
governor() { ssh "$PI" "echo $1 | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"; }
bare() {	# <label> <image>: run one bare-metal image, log its results
    local res=""
    bash pi-checkpoints.sh "$2" >/dev/null 2>&1
    for _ in $(seq 40); do
        res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null) && [ -n "$res" ] && break
        sleep 15
    done
    log "$1 rep=$r $(echo "${res:-FAILED}" | tr '\n' ' ')"
}
log "# aligned-recheck $WHAT $(date '+%F %T') on $PI ($(ssh "$PI" uname -r)), client $CLIENT_HOST"
case "$WHAT" in
memory)
    scp -q native/bench-native-ukflags build-artifacts/rpihello_qemu-virt-bench.img "$PI":/tmp/
    GOV0=$(ssh "$PI" cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)
    trap 'governor "$GOV0"' EXIT
    governor performance
    for r in $(seq "$REPS"); do
        log "native rep=$r $(ssh "$PI" taskset -c 1 /tmp/bench-native-ukflags | grep -a 'parwork\|stream\|chase' | tr '\n' ' ')"
        log "kvm rep=$r $(ssh "$PI" "timeout 300 taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 3G -display none -monitor none -no-reboot -net none -serial stdio -kernel /tmp/rpihello_qemu-virt-bench.img -append 'rpihello -- bench'" | tr -d '\r' | grep -a 'parwork\|stream\|chase' | tr '\n' ' ')"
    done
    governor "$GOV0"
    for r in $(seq "$REPS"); do
        bare contiguous build-artifacts/rpihello_rpi-bench.img
        bare spread build-artifacts/rpihello_rpi-bench-spread.img
    done
    ;;
sqlite)
    SQ=../rpi-sqlite-port/build-artifacts/sqlite_rpi-size400-tlsf-aor-strcspn-ssbs
    for r in $(seq "$REPS"); do
        bare whole-heap $SQ-spread-quiet-result.img
        bare speedtest1-heap-only $SQ-scatter4-64k-quiet-result.img
    done
    ;;
nginx)
    cd ../rpi-nginx-port
    for r in $(seq "$REPS"); do
        bash run-native.sh 2>&1 | tee -a "$OUT"
        bash run-kvm.sh build-artifacts/nginx_qemu-virt-tlsf.img 2>&1 | tee -a "$OUT"
        log "## contiguous"; bash run-baremetal.sh build-artifacts/nginx_rpi-tlsf.img 2>&1 | tee -a "$OUT"
        log "## spread"; bash run-baremetal.sh build-artifacts/nginx_rpi-tlsf-spread.img 2>&1 | tee -a "$OUT"
    done
    ;;
net)
    cd ../rpi-net-port
    export CLIENT=compare
    for r in $(seq "$REPS"); do
        bash run-native.sh 2>&1 | tee -a "$OUT"
        bash run-kvm.sh build-artifacts/net_qemu-virt-buddy.img 2>&1 | tee -a "$OUT"
        log "## contiguous"; bash run-baremetal.sh build-artifacts/net_rpi-irq-buddy.img 2>&1 | tee -a "$OUT"
        log "## spread"; bash run-baremetal.sh build-artifacts/net_rpi-irq-spread.img 2>&1 | tee -a "$OUT"
    done
    ;;
esac
log "# done $(date '+%H:%M:%S')"
