#!/usr/bin/env bash
# parwork-3way.sh — the 4-core comparison: rpihello's parwork test (4 units of xorshift64*, 2.5x10^9 iterations each)
# on 1 core and on 4 cores, with Linux native, Unikraft + QEMU/KVM and Unikraft bare metal on the same Pi 5 (pi5)
#
#   bash parwork-3way.sh native|kvm|baremetal
#
# Prerequisites (Mac side): build-native.sh (native/parwork4-native), and
#   build.sh qemu-virt-par1-kvm qemu-virt-par4-kvm rpi-par1-result rpi-par4-result
# Conditions: native 1 core runs on core 0 and on core 1 (taskset); 4 cores pins unit u to core u.
#   KVM is -smp 4 on cores 0-3 (taskset -c 0-3); the guest runs unit u on its vCPU u.
#   Bare metal runs unit u on core u (unit 0 on the boot core). The governor is performance for native and KVM only
#   (bare metal: the firmware hands over at 2.4 GHz). Repetitions REPS (default 3; bare metal BM_REPS, default 2).
# Records go to evidence/parwork-3way-<datetime>-<kind>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
REPS="${REPS:-3}"
BM_REPS="${BM_REPS:-2}"
KIND="${1:?usage: parwork-3way.sh native|kvm|baremetal}"
OUT="evidence/parwork-3way-$(date +%Y%m%d-%H%M)-$KIND.txt"
log() { echo "$*" | tee -a "$OUT"; }
temp() { ssh "$PI" 'echo $(( $(cat /sys/class/thermal/thermal_zone0/temp) / 1000 ))'; }
governor() { ssh "$PI" "echo $1 | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"; }

log "# parwork-3way $KIND $(date '+%Y-%m-%d %H:%M:%S') on $PI ($(ssh "$PI" uname -r))"
case "$KIND" in
native)
    GOV0=$(ssh "$PI" cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)
    trap 'governor "$GOV0"' EXIT
    scp -q native/parwork4-native "$PI":/tmp/
    governor performance
    for r in $(seq "$REPS"); do
        log "native-1core-cpu0 rep=$r temp=$(temp) $(ssh "$PI" taskset -c 0 /tmp/parwork4-native 1 2500)"
        log "native-1core-cpu1 rep=$r temp=$(temp) $(ssh "$PI" taskset -c 1 /tmp/parwork4-native 1 2500)"
        log "native-4core rep=$r temp=$(temp) $(ssh "$PI" /tmp/parwork4-native 4 2500)"
    done
    ;;
kvm)
    GOV0=$(ssh "$PI" cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor)
    trap 'governor "$GOV0"' EXIT
    scp -q build-artifacts/rpihello_qemu-virt-par1-kvm.img build-artifacts/rpihello_qemu-virt-par4-kvm.img "$PI":/tmp/
    governor performance
    Q="taskset -c 0-3 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 4 -m 1G -display none -monitor none -no-reboot -net none -serial stdio"
    for r in $(seq "$REPS"); do
        for c in 1 4; do
            o=$(ssh "$PI" "timeout 300 $Q -kernel /tmp/rpihello_qemu-virt-par$c-kvm.img" | tr -d '\r' | grep -a "parwork \|units\|PARWORK" | tr -s ' ' | tr '\n' ' ')
            log "kvm-${c}core rep=$r temp=$(temp) $o"
        done
    done
    ;;
baremetal)
    run() {  # image name rep
        local img="$1" name="$2" r="$3" res
        bash pi-checkpoints.sh "$img" >/dev/null 2>&1
        for _ in $(seq 60); do
            res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null)
            [ -n "$res" ] && break
            sleep 15
        done
        [ -n "$res" ] || res="FAILED: no result after 15 min"
        log "baremetal-$name rep=$r temp=$(temp) $(echo "$res" | tr '\n' ' ')"
        tail -1 evidence/pi-checkpoints.log | sed 's/^/  # /' | tee -a "$OUT" >/dev/null
    }
    for r in $(seq "$BM_REPS"); do
        run build-artifacts/rpihello_rpi-par1-result.img 1core $r
        run build-artifacts/rpihello_rpi-par4-result.img 4core $r
    done
    ;;
esac
log "# done $(date '+%H:%M:%S')"
