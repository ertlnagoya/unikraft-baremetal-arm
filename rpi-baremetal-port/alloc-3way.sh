#!/usr/bin/env bash
# alloc-3way.sh — measure speedtest1 (size 400) with the allocator replaced by TLSF, on KVM and bare metal
#
#   bash alloc-3way.sh kvm|baremetal
#
# Time uses the "quiet" builds (*-tlsf-quiet*) REPS times (default 3); memory uses the stats build (*-tlsf-stats) once.
# Values for the default allocator (binary buddy) are compared with the records of bench-3way.sh and resource-3way.sh.
# TLSF is unikraft/lib-tlsf with the 2 patches from ../rpi-sqlite-port/patches-tlsf/ applied
# (TLSF handles malloc. TLSF 2.4.6 cannot handle chunks of 1 GiB or more, so regions are passed 512 MiB at a time).
# Records go to evidence/alloc-3way-<datetime>-<kind>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
KIND="${1:?usage: alloc-3way.sh kvm|baremetal}"
REPS="${REPS:-3}"
OUT="evidence/alloc-3way-$(date +%Y%m%d-%H%M)-$KIND.txt"
SQ=../rpi-sqlite-port
STARGS="--memdb --size 400 --testset main"
log() { echo "$*" | tee -a "$OUT"; }
governor() { ssh "$PI" "echo $1 | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"; }
GOV0=$(ssh "$PI" cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)
trap 'governor "$GOV0"' EXIT
MAXRSS='import resource,subprocess,sys
p=subprocess.run(sys.argv[1:],capture_output=True,text=True)
import re
mem=re.findall(r"P2: mem .*",p.stdout+p.stderr); w=re.findall(r"P2: done .*",p.stdout+p.stderr)
print("maxrss_kib=%d rc=%d %s %s"%(resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss,p.returncode,w[0] if w else "",mem[0] if mem else ""))'

log "# alloc-3way $KIND $(date '+%Y-%m-%d %H:%M:%S') on $PI ($(ssh "$PI" uname -r)) allocator=tlsf"
case "$KIND" in
kvm)
    scp -q $SQ/build-artifacts/sqlite_qemu-virt-tlsf-quiet.img $SQ/build-artifacts/sqlite_qemu-virt-tlsf-stats.img "$PI":/tmp/
    governor performance
    Q="taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 3G -display none -monitor none -no-reboot -net none -serial stdio"
    for r in $(seq "$REPS"); do
        o=$(ssh "$PI" "timeout 300 $Q -kernel /tmp/sqlite_qemu-virt-tlsf-quiet.img -append 'speedtest1 -- $STARGS'" | tr -d '\r\0')
        log "kvm-tlsf rep=$r $(echo "$o" | grep -ao 'rc=[0-9]* wall_us=[0-9]* main_ns=[0-9]*')"
    done
    log "kvm-tlsf-stats $(ssh "$PI" "python3 -c '$MAXRSS' $Q -kernel /tmp/sqlite_qemu-virt-tlsf-stats.img -append 'speedtest1 -- $STARGS'")"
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
    for r in $(seq "$REPS"); do run $SQ/build-artifacts/sqlite_rpi-size400-tlsf-quiet-result.img "baremetal-tlsf rep=$r"; done
    run $SQ/build-artifacts/sqlite_rpi-size400-tlsf-stats.img "baremetal-tlsf-stats"
    ;;
esac
log "# done $(date '+%H:%M:%S')"
