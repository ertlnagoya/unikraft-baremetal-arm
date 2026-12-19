#!/usr/bin/env bash
# pmu-3way.sh — count speedtest1 PMU events in 3 ways (Linux native, Unikraft KVM, Unikraft bare metal)
#
#   bash pmu-3way.sh native|kvm|baremetal
#
# Count sets SETS (default "1 2 3 4", 1-7 in include/pmucount.h) for each allocator in ALLOCS (default "default memsys5"),
# REPS times each (default 2). ALLOCS can also select tlsf-asmstr (TLSF + musl assembly memcpy and memset).
# For native, tlsf-asmstr counts the default speedtest1 (glibc malloc and memcpy).
# The amount is speedtest1 --size SIZE (default 20). The KVM virtual PMU overflows at 32 bits (pmucount.h), so
# the amount is chosen so the instruction count does not exceed 2^32. The Unikraft side uses the "quiet" builds (no waiting for UART output).
#   native       native/pmurun (perf_event_open, user and kernel), run as root
#   KVM          qemu-virt{,-memsys5,-tlsf-asmstr}-quiet-pmu in ../rpi-sqlite-port (the set is chosen with --pmu=N)
#   bare metal   rpi-size20{,-heap,-tlsf-asmstr}-quiet-pmuN-result in ../rpi-sqlite-port (one image per set, results via RAM)
# Records go to evidence/pmu-3way-<datetime>-<kind>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
KIND="${1:?usage: pmu-3way.sh native|kvm|baremetal}"
REPS="${REPS:-2}"
SIZE="${SIZE:-20}"
SETS="${SETS:-1 2 3 4}"
ALLOCS="${ALLOCS:-default memsys5}"
OUT="evidence/pmu-3way-$(date +%Y%m%d-%H%M)-$KIND.txt"
SQ=../rpi-sqlite-port
STARGS="--memdb --size $SIZE --testset main"
HEAP="--heap 1073676288 64"
log() { echo "$*" | tee -a "$OUT"; }
governor() { ssh "$PI" "echo $1 | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"; }
GOV0=$(ssh "$PI" cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)
trap 'governor "$GOV0"' EXIT

log "# pmu-3way $KIND $(date '+%Y-%m-%d %H:%M:%S') on $PI ($(ssh "$PI" uname -r)) size=$SIZE sets=$SETS allocs=$ALLOCS"
case "$KIND" in
native)
    scp -q native/pmurun $SQ/native/speedtest1 $SQ/native/speedtest1-memsys5 "$PI":/tmp/
    governor performance
    for alloc in $ALLOCS; do
        bin=/tmp/speedtest1; a="$STARGS"
        [ $alloc = memsys5 ] && { bin=/tmp/speedtest1-memsys5; a="$STARGS $HEAP"; }
        for s in $SETS; do
            for r in $(seq "$REPS"); do
                o=$(ssh "$PI" "sudo taskset -c 1 /tmp/pmurun $s $bin $a" | tr -d '\r')
                log "native-$alloc set=$s rep=$r total=$(echo "$o" | sed -nE 's/.*TOTAL[.]+ *([0-9]+\.[0-9]+)s.*/\1/p') $(echo "$o" | grep -a '^pmu set')"
            done
        done
    done
    ;;
kvm)
    for alloc in $ALLOCS; do
        t=""; [ $alloc = default ] || t="-$alloc"
        scp -q $SQ/build-artifacts/sqlite_qemu-virt$t-quiet-pmu.img "$PI":/tmp/
    done
    governor performance
    Q="taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 3G -display none -monitor none -no-reboot -net none -serial stdio"
    for alloc in $ALLOCS; do
        t=""; [ $alloc = default ] || t="-$alloc"
        img=/tmp/sqlite_qemu-virt$t-quiet-pmu.img; a="$STARGS"
        [ $alloc = memsys5 ] && a="$STARGS $HEAP"
        for s in $SETS; do
            for r in $(seq "$REPS"); do
                o=$(ssh "$PI" "timeout 300 $Q -kernel $img -append 'speedtest1 -- $a --pmu=$s'" | tr -d '\r')
                log "kvm-$alloc set=$s rep=$r $(echo "$o" | grep -ao 'P2: pmu .*' | sed 's/^P2: //') $(echo "$o" | grep -ao 'wall_us=[0-9]*')"
            done
        done
    done
    ;;
baremetal)
    run() {  # image label
        local img="$1" name="$2" res
        bash pi-checkpoints.sh "$img" >/dev/null 2>&1
        for _ in $(seq 60); do
            res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null)
            [ -n "$res" ] && break
            sleep 15
        done
        [ -n "$res" ] || res="FAILED: no result after 15 min"
        log "$name $(echo "$res" | tr '\n' ' ')"
    }
    for alloc in $ALLOCS; do
        h=""; [ $alloc = memsys5 ] && h="-heap"; [ $alloc = tlsf-asmstr ] && h="-tlsf-asmstr"
        for s in $SETS; do
            for r in $(seq "$REPS"); do
                run $SQ/build-artifacts/sqlite_rpi-size$SIZE$h-quiet-pmu$s-result.img "baremetal-$alloc set=$s rep=$r"
            done
        done
    done
    ;;
esac
log "# done $(date '+%H:%M:%S')"
