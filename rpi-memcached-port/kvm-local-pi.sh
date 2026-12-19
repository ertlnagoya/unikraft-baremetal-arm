#!/bin/bash
# kvm-local-pi.sh — runs on the Pi (kvm-local.sh copies it there). Where the packet work of KVM runs: the guest is reached from the Pi
# itself through a private tap (ukt0, host 10.99.0.1, guest 10.99.0.2 from busybox udhcpd), so no other machine is needed.
#
#   bash kvm-local-pi.sh <img> <mode>
#     mode one:    the whole QEMU process on core 1 (as run-kvm.sh: the vCPU, the vhost thread and the QEMU main thread share it)
#     mode split:  only the vCPU thread (the QEMU thread with the highest TID) on core 1, the other threads on core 0
#     mode native: native/memcached (copied to /tmp/memcached) on core 1 over loopback, for reference
# The client (memcached-load.py) runs on cores 2 and 3 in every mode. Prints req/s at 1 and 8 connections (5 s each, twice) and the CPU
# time of each QEMU thread during each run (ticks, USER_HZ=100, so 500 = one core for the 5 s) with the core it was last on.
# When done (even if interrupted), stop QEMU and udhcpd, delete the tap and restore the governor.
set -u
IMG=$1 MODE=$2
cleanup() {
    pkill -x memcached
    sudo pkill -f /tmp/kvml.udhcpd.conf
    p=$(cat /tmp/kvml.pid 2>/dev/null); [ -n "$p" ] && grep -q qemu /proc/$p/comm 2>/dev/null && sudo kill $p && sleep 0.5
    sudo rm -f /tmp/kvml.pid
    ip link show ukt0 >/dev/null 2>&1 && sudo ip link del ukt0
    [ -f /tmp/kvml.gov ] && sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor < /tmp/kvml.gov >/dev/null && rm -f /tmp/kvml.gov
    true
}
trap cleanup EXIT
trap 'exit 130' INT TERM
[ -f /tmp/kvml.gov ] || cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor > /tmp/kvml.gov
echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null
load() { taskset -c 2,3 python3 /tmp/memcached-load.py "$1" "$2" 5; }
if [ "$MODE" = native ]; then
    setsid -f taskset -c 1 /tmp/memcached -p 11211 -U 0 -m 64 -t 1 < /dev/null > /dev/null 2>&1
    sleep 0.5
    st() { awk '/^cpu1 /{print $2+$3+$4+$7+$8}' /proc/stat; }
    for c in 1 8 1 8; do a=$(st); r=$(load 127.0.0.1 $c); b=$(st); echo "$r core1_busy_ticks=$((b - a))"; done
    exit 0
fi
ip link show ukt0 >/dev/null 2>&1 && sudo ip link del ukt0
sudo ip tuntap add ukt0 mode tap && sudo ip addr add 10.99.0.1/24 dev ukt0 && sudo ip link set ukt0 up
printf 'start 10.99.0.2\nend 10.99.0.2\ninterface ukt0\nlease_file /tmp/kvml.leases\noption subnet 255.255.255.0\n' > /tmp/kvml.udhcpd.conf
touch /tmp/kvml.leases
sudo busybox udhcpd -f /tmp/kvml.udhcpd.conf > /dev/null 2>&1 &
sudo sh -c "nohup taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 512M -display none -monitor none -no-reboot \
  -serial file:/tmp/kvml.log -netdev tap,id=n0,ifname=ukt0,script=no,downscript=no,vhost=on \
  -device virtio-net-pci,netdev=n0,mac=02:75:6b:00:00:13 -kernel $IMG > /tmp/kvml.qemu.log 2>&1 & echo \$! > /tmp/kvml.pid"
for _ in $(seq 30); do sleep 1; nc -z -w1 10.99.0.2 11211 2>/dev/null && break; done
p=$(cat /tmp/kvml.pid)
VC=$(for d in /proc/$p/task/*; do grep -q '^qemu' $d/comm && echo ${d##*/}; done | sort -n | tail -1)
echo "threads: $(for d in /proc/$p/task/*; do printf '%s=%s ' ${d##*/} "$(cat $d/comm)"; done), vCPU $VC"
if [ "$MODE" = split ]; then
    for d in /proc/$p/task/*; do t=${d##*/}; sudo taskset -pc $([ "$t" = "$VC" ] && echo 1 || echo 0) $t > /dev/null; done
fi
snap() { for d in /proc/$p/task/*; do t=${d##*/}; echo "$t $([ "$t" = "$VC" ] && echo vcpu || cut -c1-6 $d/comm) $(awk '{print $14+$15, $39}' $d/stat)"; done | sort; }
for c in 1 8 1 8; do
    snap > /tmp/kvml.a; r=$(load 10.99.0.2 $c); snap > /tmp/kvml.b
    echo "$r threads(ticks@core): $(join /tmp/kvml.a /tmp/kvml.b | awk '$6-$3>2{printf "%s=%d@%s ", $2, $6-$3, $7}')"
done
