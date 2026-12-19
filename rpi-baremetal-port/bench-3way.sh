#!/usr/bin/env bash
# bench-3way.sh — compare Linux native, Unikraft KVM and Unikraft bare metal on the same Pi 5 (pi5)
#
#   bash bench-3way.sh native     Linux native (bench with 2 sets of flags, speedtest1 with default and MEMSYS5)
#   bash bench-3way.sh kvm        Unikraft + QEMU/KVM (same measurements)
#   bash bench-3way.sh baremetal  Unikraft bare metal (tryboot; pi-result.py reads the results via RAM)
#
# Prerequisites (Mac side): build.sh qemu-virt-bench rpi-bench, build-native.sh, and in ../rpi-sqlite-port
#   build.sh qemu-virt-quiet qemu-virt-memsys5-quiet rpi-size400-quiet-result rpi-size400-heap-quiet-result,
#   and the 2 binaries in native/. The Unikraft builds of speedtest1 are the "quiet" ones (boot log ERR and above, stdout discarded).
#   This removes waiting for output to the bare-metal PL011 (115200 baud) from the measurement, and puts KVM under the same condition
# Prerequisites (Pi side): mem=8176M in cmdline.txt (frees space for the bare-metal results)
# Conditions: 1 core (native and KVM use taskset -c 1). Only during native and KVM is the governor set to performance
#   (for bare metal the firmware hands over at 2.4 GHz; checked with cpu_hz). Repetitions: REPS (default 5),
#   speedtest1 uses ST_REPS (default 3). Records go to evidence/bench-3way-<datetime>-<kind>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
REPS="${REPS:-5}"
ST_REPS="${ST_REPS:-3}"
KIND="${1:?usage: bench-3way.sh native|kvm|baremetal}"
OUT="evidence/bench-3way-$(date +%Y%m%d-%H%M)-$KIND.txt"
SQ=../rpi-sqlite-port
STARGS="--memdb --size 400 --testset main"
HEAP="--heap 1073676288 64"
log() { echo "$*" | tee -a "$OUT"; }
temp() { ssh "$PI" 'echo $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))'; }
governor() { ssh "$PI" "echo $1 | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"; }
# Remember the original governor and restore it on exit (including interruption)
GOV0=$(ssh "$PI" cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)
trap 'governor "$GOV0"' EXIT
# Actual frequency (measured by the firmware). The cpufreq value is the governor's requested value, not a measurement
armclk() { ssh "$PI" vcgencmd measure_clock arm | cut -d= -f2; }

log "# bench-3way $KIND $(date '+%Y-%m-%d %H:%M:%S') on $PI ($(ssh "$PI" uname -r))"
case "$KIND" in
native)
    scp -q native/bench-native-ukflags native/bench-native-default $SQ/native/speedtest1 $SQ/native/speedtest1-memsys5 "$PI":/tmp/
    governor performance
    for v in ukflags default; do
        for r in $(seq "$REPS"); do
            # Measure the actual frequency while running (2nd second of parwork)
            log "native-$v rep=$r temp=$(temp) $(ssh "$PI" "taskset -c 1 /tmp/bench-native-$v & sleep 2; echo armclk=\$(vcgencmd measure_clock arm | cut -d= -f2); wait" | tr '\n' ' ')"
        done
    done
    for v in speedtest1 speedtest1-memsys5; do
        a="$STARGS"; [ $v = speedtest1-memsys5 ] && a="$STARGS $HEAP"
        for r in $(seq "$ST_REPS"); do
            t=$(ssh "$PI" "taskset -c 1 /tmp/$v $a" | sed -nE 's/.*TOTAL[.]+ *([0-9]+\.[0-9]+)s.*/\1/p')
            log "native-$v rep=$r temp=$(temp) total=$t"
        done
    done
    ;;
kvm)
    scp -q build-artifacts/rpihello_qemu-virt-bench.img $SQ/build-artifacts/sqlite_qemu-virt-quiet.img $SQ/build-artifacts/sqlite_qemu-virt-memsys5-quiet.img "$PI":/tmp/
    governor performance
    Q="taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 3G -display none -monitor none -no-reboot -net none -serial stdio"
    for r in $(seq "$REPS"); do
        o=$(ssh "$PI" "timeout 300 $Q -kernel /tmp/rpihello_qemu-virt-bench.img -append 'rpihello -- bench'" | tr -d '\r' | grep -a "cpu_hz\|parwork\|stream\|chase" | tr '\n' ' ')
        log "kvm-bench rep=$r temp=$(temp) $o"
    done
    for v in sqlite_qemu-virt-quiet sqlite_qemu-virt-memsys5-quiet; do
        a="$STARGS"; [ $v = sqlite_qemu-virt-memsys5-quiet ] && a="$STARGS $HEAP"
        for r in $(seq "$ST_REPS"); do
            # The quiet build does not print TOTAL. After the measurement, read the result line it prints to the kernel log
            o=$(ssh "$PI" "timeout 300 $Q -kernel /tmp/$v.img -append 'speedtest1 -- $a'" | tr -d '\r')
            log "kvm-$v rep=$r temp=$(temp) $(echo "$o" | grep -ao 'rc=[0-9]* wall_us=[0-9]* main_ns=[0-9]*')"
        done
    done
    ;;
baremetal)
    run() {  # image name count
        local img="$1" name="$2" r="$3" res
        bash pi-checkpoints.sh "$img" >/dev/null 2>&1
        # Even if monitoring gives up first, reading after the Pi returns is fine (the results remain in RAM)
        for _ in $(seq 60); do
            # The script is passed each time on ssh stdin (if put in /tmp it would be lost on Pi reboot). Clear the marker after reading
            res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null)
            [ -n "$res" ] && break
            sleep 15
        done
        [ -n "$res" ] || res="FAILED: no result after 15 min"
        log "baremetal-$name rep=$r temp=$(temp) $(echo "$res" | tr '\n' ' ')"
        tail -1 evidence/pi-checkpoints.log | sed 's/^/  # /' | tee -a "$OUT" >/dev/null
    }
    for r in $(seq "$REPS"); do run build-artifacts/rpihello_rpi-bench.img bench $r; done
    for r in $(seq "$ST_REPS"); do run $SQ/build-artifacts/sqlite_rpi-size400-quiet-result.img speedtest1 $r; done
    for r in $(seq "$ST_REPS"); do run $SQ/build-artifacts/sqlite_rpi-size400-heap-quiet-result.img speedtest1-memsys5 $r; done
    ;;
esac
log "# done $(date '+%H:%M:%S')"
