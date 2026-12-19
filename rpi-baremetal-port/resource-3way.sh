#!/usr/bin/env bash
# resource-3way.sh — measure the resource consumption of the 3 (Linux native, Unikraft KVM, Unikraft bare metal)
#
#   bash resource-3way.sh native|kvm|baremetal|sizes
#
# Run speedtest1 size 400 (default and MEMSYS5) once each and record the following.
#   native       peak resident memory of speedtest1 (max RSS, getrusage), Linux usage when idle
#   KVM          peak resident memory of QEMU (RAM touched by the guest and QEMU itself), allocator statistics inside the guest
#   bare metal   allocator statistics (results via RAM, pi-result.py)
# The Unikraft side uses images for resource measurement (*-stats in ../rpi-sqlite-port, APPRPISQLITE_MEMSTATS).
# Records go to evidence/resource-3way-<datetime>-<kind>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
KIND="${1:?usage: resource-3way.sh native|kvm|baremetal|sizes}"
OUT="evidence/resource-3way-$(date +%Y%m%d-%H%M)-$KIND.txt"
SQ=../rpi-sqlite-port
STARGS="--memdb --size 400 --testset main"
HEAP="--heap 1073676288 64"
log() { echo "$*" | tee -a "$OUT"; }
# Run a child process on the Pi and print the child's peak resident memory (KiB) and elapsed time
MAXRSS='import resource,subprocess,sys,time
t=time.time(); p=subprocess.run(sys.argv[1:],capture_output=True,text=True); t=time.time()-t
out=p.stdout+p.stderr
import re
tot=re.findall(r"TOTAL[.]+ *([0-9.]+)s",out); mem=re.findall(r"P2: mem .*",out)
print("maxrss_kib=%d elapsed=%.2f rc=%d total=%s %s"%(resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss,t,p.returncode,tot[0] if tot else "-",mem[0] if mem else ""))'

log "# resource-3way $KIND $(date '+%Y-%m-%d %H:%M:%S') on $PI ($(ssh "$PI" uname -r))"
log "# pi meminfo: $(ssh "$PI" "grep -E 'MemTotal|MemAvailable' /proc/meminfo | tr -s ' ' | tr '\n' ' '")"
case "$KIND" in
sizes)
    # Image and in-memory size. For Linux, usage of the kernel, initramfs and root FS
    log "# linux: $(ssh "$PI" 'ls -l /boot/firmware/kernel_2712.img /boot/firmware/initramfs_2712 | awk "{print \$NF\"=\"\$5}" | tr "\n" " "; df -B1 --output=used / | tail -1 | sed "s/^ */rootfs_used=/"')"
    log "# native binaries: $(ls -l $SQ/native/speedtest1 | awk '{print "speedtest1="$5}') $(ssh "$PI" 'ls -lL /lib/aarch64-linux-gnu/libc.so.6 | awk "{print \"libc.so.6=\"\$5}"')"
    for f in $SQ/build-artifacts/sqlite_qemu-virt $SQ/build-artifacts/sqlite_rpi-size400-result; do
        log "# unikraft $(basename $f): file=$(stat -f %z $f.img) $(nm $f.dbg | python3 -c 'import sys
d={l.split()[2]:int(l.split()[0],16) for l in sys.stdin if len(l.split())==3}
print("mem=%d text=%d bss=%d" % (d["_end"]-d["_base_addr"], d["_etext"]-d["_base_addr"], d["_end"]-d["__bss_start"]))')"
    done
    ;;
native)
    scp -q $SQ/native/speedtest1 $SQ/native/speedtest1-memsys5 "$PI":/tmp/
    log "# systemd-analyze: $(ssh "$PI" systemd-analyze | head -1)"
    log "# processes: $(ssh "$PI" 'ps -e --no-headers | wc -l')"
    log "native-speedtest1 $(ssh "$PI" "python3 -c '$MAXRSS' taskset -c 1 /tmp/speedtest1 $STARGS")"
    log "native-speedtest1-memsys5 $(ssh "$PI" "python3 -c '$MAXRSS' taskset -c 1 /tmp/speedtest1-memsys5 $STARGS $HEAP")"
    ;;
kvm)
    scp -q $SQ/build-artifacts/sqlite_qemu-virt-stats.img $SQ/build-artifacts/sqlite_qemu-virt-memsys5-stats.img "$PI":/tmp/
    Q="taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 3G -display none -monitor none -no-reboot -net none -serial stdio"
    log "kvm-speedtest1 $(ssh "$PI" "python3 -c '$MAXRSS' $Q -kernel /tmp/sqlite_qemu-virt-stats.img -append 'speedtest1 -- $STARGS'")"
    log "kvm-speedtest1-memsys5 $(ssh "$PI" "python3 -c '$MAXRSS' $Q -kernel /tmp/sqlite_qemu-virt-memsys5-stats.img -append 'speedtest1 -- $STARGS $HEAP'")"
    # For comparison: QEMU resident memory of a guest that does nothing (hello)
    scp -q build-artifacts/rpihello_qemu-virt.img "$PI":/tmp/
    log "kvm-hello $(ssh "$PI" "python3 -c '$MAXRSS' $Q -kernel /tmp/rpihello_qemu-virt.img -append 'rpihello -- x'")"
    ;;
baremetal)
    run() {
        local img="$1" name="$2" res
        bash pi-checkpoints.sh "$img" >/dev/null 2>&1
        for _ in $(seq 60); do
            res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null)
            [ -n "$res" ] && break
            sleep 15
        done
        log "baremetal-$name $(echo "$res" | tr '\n' ' ')"
        tail -1 evidence/pi-checkpoints.log | sed 's/^/  # /' | tee -a "$OUT" >/dev/null
    }
    run $SQ/build-artifacts/sqlite_rpi-size400-stats.img speedtest1
    run $SQ/build-artifacts/sqlite_rpi-size400-heap-stats.img speedtest1-memsys5
    ;;
esac
log "# done $(date '+%H:%M:%S')"
