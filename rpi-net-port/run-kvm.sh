#!/usr/bin/env bash
# run-kvm.sh — KVM side of the comparison: run rpi-net-port (net_qemu-virt.img) on QEMU/KVM on Pi 5, put the guest directly on the LAN via macvtap
# (bridge mode), and measure with compare-client.sh
#
#   bash build.sh qemu-virt && bash run-kvm.sh [image]
#   CLIENT_HOST=pi5b bash run-kvm.sh       measure from the wired client (see compare-client.sh)
#   RESOURCE=1 bash run-kvm.sh [image]            also print QEMU resident memory and CPU time (as ../rpi-nginx-port)
#   WAIT_GUEST_END=1 bash run-kvm.sh <image>      wait for the end lines of a build that stops by itself (qemu-virt-stats)
#
# Create a temporary macvtap on the Pi (mvt-uk0, MAC 02:75:6b:00:00:03) and pass it to QEMU with vhost-net (1 vCPU, taskset -c 1,
# -m 512M, governor performance). The guest gets an address from the LAN DHCP, which is read from the guest log.
# With macvtap, the host (Pi Linux) cannot reach the guest, but other machines on the LAN can.
# When done (even if interrupted), stop QEMU, delete the macvtap and restore the governor. The sink time uses the line the guest prints
# (P4: sink ...). Log: evidence/compare-kvm-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
IMG="${1:-build-artifacts/net_qemu-virt.img}"
O="evidence/compare-kvm-$(date +%Y%m%d-%H%M).txt"
# VNET_OPTS adds options to the virtio-net-pci device, e.g. VNET_OPTS=,disable-legacy=on for a modern-only device
# (the MSI-X build, qemu-virt-msix, uses MSI-X only with a modern device)
scp -q "$IMG" "$PI":/tmp/net_kvm.img || { echo "scp failed"; exit 1; }
# Cleanup: stop QEMU (only if the pid is qemu), delete the macvtap, restore the governor to the saved value
cleanup() {
    cond_restore
    ssh "$PI" 'p=$(cat /tmp/kvm.pid 2>/dev/null); [ -n "$p" ] && grep -q qemu /proc/$p/comm 2>/dev/null && sudo kill $p && sleep 1
sudo rm -f /tmp/kvm.pid
ip link show mvt-uk0 >/dev/null 2>&1 && sudo ip link del mvt-uk0
[ -f /tmp/kvm.gov ] && sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor < /tmp/kvm.gov >/dev/null && rm -f /tmp/kvm.gov
true'
}
trap cleanup EXIT
trap 'exit 130' INT TERM
. ../rpi-baremetal-port/tools/pi-cond.sh	# ONECORE=1, SETTLE=<s> (ARM_NATIVE_BENCHMARK §5.5)
{
echo "# rpi-net-port on Unikraft QEMU/KVM (Pi 5, macvtap + vhost-net, 1 vCPU, taskset -c 1${VNET_OPTS:+, device options $VNET_OPTS}), $(date '+%Y-%m-%d %H:%M'), $PI ($(ssh "$PI" uname -r)), $IMG ($(shasum -a 256 "$IMG" | cut -c1-12)), client ${CLIENT_HOST:-Mac}${RESOURCE:+, RESOURCE}${ONECORE:+, ONECORE (eth0 interrupt on core 1)}${SETTLE:+, SETTLE=$SETTLE}"
cond_setup || exit 1
ssh "$PI" 'set -e
trap "echo kvm setup failed at line \$LINENO" ERR
# save the governor only if no saved value from a previous run remains (so performance is not saved after an abnormal exit)
[ -f /tmp/kvm.gov ] || cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor > /tmp/kvm.gov
echo performance | sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor >/dev/null
if ip link show mvt-uk0 >/dev/null 2>&1; then sudo ip link del mvt-uk0; fi
sudo ip link add link eth0 name mvt-uk0 type macvtap mode bridge
sudo ip link set mvt-uk0 address 02:75:6b:00:00:03 up
TAP=/dev/tap$(cat /sys/class/net/mvt-uk0/ifindex)
sudo rm -f /tmp/kvm.log /tmp/kvm.qemu.log /tmp/kvm.pid
sudo sh -c "nohup taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 512M -display none -monitor none \
  -no-reboot -serial file:/tmp/kvm.log -netdev tap,id=n0,fd=3,vhost=on -device virtio-net-pci,netdev=n0,mac=02:75:6b:00:00:03'"${VNET_OPTS:-}"' \
  -kernel /tmp/net_kvm.img -append rpinet 3<>$TAP > /tmp/kvm.qemu.log 2>&1 & echo \$! > /tmp/kvm.pid"' || exit 1
IP=""
for _ in $(seq 30); do
    sleep 1
    # only a complete address followed by another character: the log may be read while the line is being written
    IP=$(ssh "$PI" 'tr -d "\r\0" < /tmp/kvm.log 2>/dev/null' | sed -n 's/.*Set IPv4 address \([0-9]*\.[0-9]*\.[0-9]*\.[0-9]*\)[^0-9.].*/\1/p' | head -1)
    [ -n "$IP" ] && ssh "$PI" 'grep -aq "P4: listening" /tmp/kvm.log' && break
done
echo "guest IP: ${IP:-none}"
# RESOURCE=1: before and after the client measurement, print QEMU resident memory (VmRSS, peak VmHWM), CPU time of the QEMU and vhost threads,
# and CPU time of the whole Pi (non-idle in /proc/stat) (as ../rpi-nginx-port/run-kvm.sh)
res() { printf '%s ' "$1"; ssh "$PI" 'p=$(sudo cat /tmp/kvm.pid); v=$(pgrep -x "vhost-$p" | head -1)
echo "qemu $(sudo grep -E "VmRSS|VmHWM" /proc/$p/status | tr -s " \t" " " | tr "\n" " ")qemu_ticks=$(sudo awk "{print \$14+\$15}" /proc/$p/stat) vhost_ticks=$([ -n "$v" ] && sudo awk "{print \$14+\$15}" /proc/$v/stat) pi_busy_ticks=$(awk "/^cpu /{print \$2+\$3+\$4+\$7+\$8}" /proc/stat)"'; }
[ -n "$IP" ] && [ -n "${RESOURCE:-}" ] && res before
[ -n "$IP" ] && bash compare-client.sh "$IP"
[ -n "$IP" ] && [ -n "${RESOURCE:-}" ] && res after
sleep 1
# WAIT_GUEST_END=1: a build with RUN_SECONDS prints its end lines (P4: done, P4: tlsf) only when it finishes; wait for them (up to 150 s)
if [ -n "${WAIT_GUEST_END:-}" ]; then
    for _ in $(seq 150); do ssh "$PI" 'grep -aq "P4: done" /tmp/kvm.log' && break; sleep 1; done
fi
ssh "$PI" 'tr -d "\r\0" < /tmp/kvm.log | grep -a "P4: s\|P4: tlsf\|P4: done"; head -3 /tmp/kvm.qemu.log'
} | tee "$O"
