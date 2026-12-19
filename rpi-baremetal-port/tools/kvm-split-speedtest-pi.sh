#!/bin/bash
# kvm-split-speedtest-pi.sh — runs on the Pi (copy it there with ../rpi-sqlite-port/build-artifacts/sqlite_qemu-virt-tlsf-aor-strcspn-ssbs-nozero-quiet.img
# as /tmp/sqk.img). KVM speedtest1 size 400 (as apps-3way.sh sqlite) three times each, alternating: the whole QEMU on core 1 (as
# apps-3way.sh) and only the vCPU thread (the QEMU thread with the highest TID) on core 1, the other threads on core 0
# (ARM_NATIVE_BENCHMARK §5.5). Governor performance while running.
set -u
trap 'sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor < /tmp/sqs.gov >/dev/null; rm -f /tmp/sqs.gov' EXIT
cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor > /tmp/sqs.gov
echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null
run() {
  taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 3G -display none -monitor none -no-reboot -net none -serial file:/tmp/sqs.out -kernel /tmp/sqk.img -append "speedtest1 -- --memdb --size 400 --testset main" &
  q=$!
  if [ $1 = split ]; then sleep 0.3; vc=$(for d in /proc/$q/task/*; do grep -q '^qemu' $d/comm && echo ${d##*/}; done | sort -n | tail -1)
    for d in /proc/$q/task/*; do t=${d##*/}; taskset -pc $([ $t = $vc ] && echo 1 || echo 0) $t >/dev/null; done; fi
  wait $q
  echo "$1 $(tr -d '\r\0' < /tmp/sqs.out | grep -ao 'rc=[0-9]* wall_us=[0-9]* main_ns=[0-9]*')"
}
for r in 1 2 3; do run one; run split; done
