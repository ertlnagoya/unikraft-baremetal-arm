#!/usr/bin/env bash
# speedtest-runs.sh — measurements for ARM_NATIVE_BENCHMARK.md §4 (TLSF statistics), §4.1, §4.2
#
#   bash speedtest-runs.sh pertest                       # §4.1 time per test (2 runs each)
#   bash speedtest-runs.sh asmstr-kvm                    # §4.2 KVM (3 runs each)
#   bash speedtest-runs.sh asmstr-baremetal              # §4.2 bare metal (tryboot, 3 runs each)
#   bash speedtest-runs.sh tlsfstats                     # §4 TLSF's own statistics (1 run)
#   bash speedtest-runs.sh memops-kvm                    # §4.3 memcmp, memmove and SSBS (KVM, 3 runs each)
#   bash speedtest-runs.sh memops-baremetal              # §4.3 the same 4 kinds (bare metal, REPS runs each, default 2)
#   NAME=align bash speedtest-runs.sh kvm <config> ...      # any quiet builds, alternately on KVM (REPS runs, default 3)
#   NAME=align bash speedtest-runs.sh baremetal <config> ... # any builds with results, alternately on bare metal (REPS runs, default 2)
#
# The commands typed by hand on 2026-10-24, turned into a script as is (the record format is also the same).
# Images used (configurations built with build.sh in ../rpi-sqlite-port):
#   pertest          native/speedtest1, qemu-virt-buddy, qemu-virt-tlsf (builds with output)
#   asmstr-kvm       qemu-virt-quiet, qemu-virt-asmstr-quiet, qemu-virt-tlsf-quiet, qemu-virt-tlsf-asmstr-quiet
#   asmstr-baremetal rpi-size400-tlsf-asmstr-quiet-result, rpi-size400-asmstr-quiet-result
#   tlsfstats        qemu-virt-tlsf-tlsfstats
#   memops-kvm       qemu-virt-tlsf-{asmstr-sysregs,memops,asmstr-ssbs,memops-ssbs}-quiet
#   memops-baremetal rpi-size400-tlsf-{asmstr-sysregs,memops,asmstr-ssbs,memops-ssbs}-quiet-result
# KVM uses 1 core (taskset -c 1), -m 3G. Only during native and KVM is the governor set to performance.
# Records go to evidence/<name>-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
SQ=../rpi-sqlite-port
A="--memdb --size 400 --testset main"
Q="taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 3G -display none -monitor none -no-reboot -net none -serial stdio"
GOV_ON="echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"
GOV_OFF="echo ondemand | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null"
stamp() { date '+%Y-%m-%d %H:%M'; }
env_line() { ssh "$PI" 'echo "# $(uname -r), $(vcgencmd measure_temp)"'; }

case "${1:-}" in
pertest)
    O="evidence/pertest-$(date +%Y%m%d-%H%M).txt"
    scp -q $SQ/native/speedtest1 $SQ/build-artifacts/sqlite_qemu-virt-buddy.img $SQ/build-artifacts/sqlite_qemu-virt-tlsf.img "$PI":/tmp/
    { echo "# speedtest1 size 400 time per test (native, KVM binary buddy, KVM TLSF, 2 runs each, builds with output), $(stamp), $PI"
      env_line
      ssh "$PI" "$GOV_ON; for r in 1 2; do
          echo \"### native rep=\$r\"; taskset -c 1 /tmp/speedtest1 $A
          echo \"### kvm-bbuddy rep=\$r\"; $Q -kernel /tmp/sqlite_qemu-virt-buddy.img -append 'speedtest1 -- $A' | tr -d '\r\0' | grep -a ' - \|TOTAL'
          echo \"### kvm-tlsf rep=\$r\"; $Q -kernel /tmp/sqlite_qemu-virt-tlsf.img -append 'speedtest1 -- $A' | tr -d '\r\0' | grep -a ' - \|TOTAL'
      done; $GOV_OFF" 2>&1 | tr -d '\0'; } > "$O"
    ;;
asmstr-kvm)
    O="evidence/asmstr-$(date +%Y%m%d-%H%M)-kvm.txt"
    I="qemu-virt-quiet qemu-virt-asmstr-quiet qemu-virt-tlsf-quiet qemu-virt-tlsf-asmstr-quiet"
    for i in $I; do scp -q $SQ/build-artifacts/sqlite_$i.img "$PI":/tmp/; done
    { echo "# musl memcpy and memset: generic C version vs aarch64 assembly version (KVM -m 3G, quiet builds, speedtest1 size 400), $(stamp), $PI"
      env_line
      ssh "$PI" "$GOV_ON; for r in 1 2 3; do for i in $I; do
          echo \"\$i rep=\$r \$($Q -kernel /tmp/sqlite_\$i.img -append 'speedtest1 -- $A' | tr -d '\r\0' | grep -ao 'rc=[0-9]* wall_us=[0-9]* main_ns=[0-9]*')\"
      done; done; $GOV_OFF"; } | tee "$O"
    ;;
asmstr-baremetal)
    O="evidence/asmstr-$(date +%Y%m%d-%H%M)-baremetal.txt"
    echo "# bare metal with musl memcpy and memset switched to the aarch64 assembly version (quiet builds, speedtest1 size 400), $(stamp), $PI" > "$O"
    for r in 1 2 3; do for v in tlsf-asmstr asmstr; do
        bash pi-checkpoints.sh $SQ/build-artifacts/sqlite_rpi-size400-$v-quiet-result.img >/dev/null 2>&1
        res=""
        for _ in $(seq 60); do
            res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null)
            [ -n "$res" ] && break
            sleep 15
        done
        echo "baremetal-$v rep=$r $(echo "${res:-FAILED}" | tr '\n' ' ')" | tee -a "$O"
    done; done
    ;;
tlsfstats)
    O="evidence/alloc-3way-$(date +%Y%m%d-%H%M)-tlsfstats-kvm.txt"
    scp -q $SQ/build-artifacts/sqlite_qemu-virt-tlsf-tlsfstats.img "$PI":/tmp/
    { echo "# TLSF's own statistics (TLSF_STATISTIC, peak increase since main, including block management data), KVM -m 3G, speedtest1 size 400, $(stamp)"
      ssh "$PI" "$Q -kernel /tmp/sqlite_qemu-virt-tlsf-tlsfstats.img -append 'speedtest1 -- $A' | tr -d '\r\0' | grep -a 'P2: tlsf\|P2: done'"; } | tee "$O"
    ;;
memops-kvm)
    O="evidence/memops-$(date +%Y%m%d-%H%M)-kvm.txt"
    I="qemu-virt-tlsf-asmstr-sysregs-quiet qemu-virt-tlsf-memops-quiet qemu-virt-tlsf-asmstr-ssbs-quiet qemu-virt-tlsf-memops-ssbs-quiet"
    for i in $I; do scp -q $SQ/build-artifacts/sqlite_$i.img "$PI":/tmp/; done
    { echo "# word-at-a-time memcmp and memmove and SSBS = 1 (KVM -m 3G, quiet builds, speedtest1 size 400), $(stamp), $PI"
      env_line
      ssh "$PI" "$GOV_ON; for r in 1 2 3; do for i in $I; do
          o=\$($Q -kernel /tmp/sqlite_\$i.img -append 'speedtest1 -- $A' | tr -d '\r\0')
          echo \"\$i rep=\$r \$(echo \"\$o\" | grep -ao 'rc=[0-9]* wall_us=[0-9]* main_ns=[0-9]*') \$(echo \"\$o\" | grep -ao 'ssbs level=[0-9]*\|sysreg [a-z0-9_]*=0x[0-9a-f]*' | tr '\n' ' ')\"
      done; done; $GOV_OFF"; } | tee "$O"
    ;;
memops-baremetal)
    O="evidence/memops-$(date +%Y%m%d-%H%M)-baremetal.txt"
    echo "# word-at-a-time memcmp and memmove and SSBS = 1 (bare metal, quiet builds, speedtest1 size 400), $(stamp), $PI" > "$O"
    for r in $(seq "${REPS:-2}"); do for v in tlsf-asmstr-sysregs tlsf-memops tlsf-asmstr-ssbs tlsf-memops-ssbs; do
        bash pi-checkpoints.sh $SQ/build-artifacts/sqlite_rpi-size400-$v-quiet-result.img >/dev/null 2>&1
        res=""
        for _ in $(seq 60); do
            res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null)
            [ -n "$res" ] && break
            sleep 15
        done
        echo "baremetal-$v rep=$r $(echo "${res:-FAILED}" | tr '\n' ' ')" | tee -a "$O"
    done; done
    ;;
kvm)
    shift
    O="evidence/${NAME:-kvm}-$(date +%Y%m%d-%H%M)-kvm.txt"
    for i in "$@"; do scp -q $SQ/build-artifacts/sqlite_$i.img "$PI":/tmp/; done
    { echo "# ${NOTE:-} KVM -m 3G, quiet builds, speedtest1 size 400, $(stamp), $PI: $*"
      env_line
      ssh "$PI" "$GOV_ON; for r in \$(seq ${REPS:-3}); do for i in $*; do
          echo \"\$i rep=\$r \$($Q -kernel /tmp/sqlite_\$i.img -append 'speedtest1 -- $A' | tr -d '\r\0' | grep -ao 'rc=[0-9]* wall_us=[0-9]* main_ns=[0-9]*')\"
      done; done; $GOV_OFF"; } | tee "$O"
    ;;
baremetal)
    shift
    O="evidence/${NAME:-baremetal}-$(date +%Y%m%d-%H%M)-baremetal.txt"
    echo "# ${NOTE:-} bare metal, speedtest1 size 400, $(stamp), $PI: $*" > "$O"
    for r in $(seq "${REPS:-2}"); do for v in "$@"; do
        bash pi-checkpoints.sh $SQ/build-artifacts/sqlite_$v.img >/dev/null 2>&1
        res=""
        for _ in $(seq 60); do
            res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null)
            [ -n "$res" ] && break
            sleep 15
        done
        echo "$v rep=$r $(echo "${res:-FAILED}" | tr '\n' ' ')" | tee -a "$O"
    done; done
    ;;
*)
    sed -n '2,12p' "$0"; exit 2 ;;
esac
