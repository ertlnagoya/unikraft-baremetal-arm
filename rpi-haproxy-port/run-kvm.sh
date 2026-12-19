#!/usr/bin/env bash
# run-kvm.sh — KVM side of the comparison: run rpi-haproxy-port (haproxy_qemu-virt.img) on QEMU/KVM on Pi 5, put the guest directly on the
# LAN via macvtap (bridge mode), and measure with haproxy-client.sh from the wired client (CLIENT_HOST). Copied from ../rpi-nginx-port/run-kvm.sh
#
#   bash build.sh qemu-virt && bash run-kvm.sh
#   RESOURCE=1 MEM=64M bash run-kvm.sh [img]   also print QEMU resident memory and CPU time. MEM is the guest RAM (default 512M)
#   WAIT_EXIT=1 bash run-kvm.sh    after the client, wait for the guest to end by itself (a statistics build ends after RUN_SECONDS and prints its last P4 lines)
#   SERIAL=uart0 bash run-kvm.sh   also send the guest serial to UART0 on the Pi GPIO 14/15 (see ../rpi-nginx-port §6)
#   CLIENT_PY=<file> SECS=<s> LOG=<log>   run this python script (arguments: guest IP, seconds) on the client instead of haproxy-client.sh,
#                          and write the log there (place-ab.sh)
#
# Create a temporary macvtap on the Pi (mvt-uk0, MAC 02:75:6b:00:00:03) and pass it to QEMU with vhost-net (1 vCPU, taskset -c 1,
# -m 512M, governor performance). The guest gets an address from the LAN DHCP, which is read from the guest log.
# With macvtap, the host (Pi Linux) cannot reach the guest, but other machines on the LAN can.
# When done (even if interrupted), stop QEMU, delete the macvtap and restore the governor. Log: evidence/kvm-<datetime>.txt
set -u
cd "$(dirname "$0")"
CLIENT_HOST="${CLIENT_HOST:-pi5b}"
PI="${PI:-pi5}"
IMG="${1:-build-artifacts/haproxy_qemu-virt.img}"
O="${LOG:-evidence/kvm-$(date +%Y%m%d-%H%M).txt}"
[ -e "$O" ] && [ -z "${LOG:-}" ] && O="${O%.txt}-$(date +%S).txt"	# do not overwrite the log of a run started in the same minute
scp -q "$IMG" "$PI":/tmp/haproxy_kvm.img || { echo "scp failed"; exit 1; }
# Cleanup: stop QEMU (only if the pid is qemu), delete the macvtap, restore the governor to the saved value
cleanup() {
    cond_restore
    ssh "$PI" 'p=$(cat /tmp/kvm.pid 2>/dev/null); [ -n "$p" ] && grep -q qemu /proc/$p/comm 2>/dev/null && sudo kill $p && sleep 1
sudo rm -f /tmp/kvm.pid
ip link show mvt-uk0 >/dev/null 2>&1 && sudo ip link del mvt-uk0
[ -f /tmp/kvm.gov ] && sudo tee /sys/devices/system/cpu/cpufreq/policy0/scaling_governor < /tmp/kvm.gov >/dev/null && rm -f /tmp/kvm.gov
[ -f /tmp/kvm.printk ] && sudo tee /proc/sys/kernel/printk < /tmp/kvm.printk >/dev/null && rm -f /tmp/kvm.printk && sudo systemctl start serial-getty@ttyAMA0
true'
}
trap cleanup EXIT
trap 'exit 130' INT TERM
. ../rpi-baremetal-port/tools/pi-cond.sh	# ONECORE=1, SETTLE=<s> (ARM_NATIVE_BENCHMARK §5.5)
{
echo "# haproxy (rpi-haproxy-port) on Unikraft QEMU/KVM (Pi 5, macvtap + vhost-net, 1 vCPU, taskset -c 1), $(date '+%Y-%m-%d %H:%M'), $PI ($(ssh "$PI" uname -r)), $IMG ($(shasum -a 256 "$IMG" | cut -c1-12)), client ${CLIENT_HOST:-Mac}${SERIAL:+, SERIAL=$SERIAL}${RESOURCE:+, RESOURCE}, -m ${MEM:-512M}${ONECORE:+, ONECORE (eth0 interrupt on core 1)}${SETTLE:+, SETTLE=$SETTLE}"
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
SER="-serial file:/tmp/kvm.log"
if [ "'"${SERIAL:-}"'" = uart0 ]; then
    # UART0 is also the host Linux console: stop getty and limit kernel output to emergencies only (restored in cleanup)
    [ -f /tmp/kvm.printk ] || cat /proc/sys/kernel/printk > /tmp/kvm.printk
    echo 1 | sudo tee /proc/sys/kernel/printk >/dev/null
    sudo systemctl stop serial-getty@ttyAMA0
    SER="-chardev serial,id=s0,path=/dev/ttyAMA0,logfile=/tmp/kvm.log -serial chardev:s0"
fi
sudo sh -c "nohup taskset -c 1 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m '"${MEM:-512M}"' -display none -monitor none \
  -no-reboot $SER -netdev tap,id=n0,fd=3,vhost=on -device virtio-net-pci,netdev=n0,mac=02:75:6b:00:00:03 \
  -kernel /tmp/haproxy_kvm.img -append \"haproxy -f /etc/haproxy.cfg -db\" 3<>$TAP > /tmp/kvm.qemu.log 2>&1 & echo \$! > /tmp/kvm.pid"
if [ "'"${SERIAL:-}"'" = uart0 ]; then
    # QEMU puts the opened terminal in raw mode (no output translation), so restore only the translation of the guest \n to \r\n
    sleep 1
    sudo stty -F /dev/ttyAMA0 opost onlcr
fi' || exit 1
IP=""
for _ in $(seq 30); do
    sleep 1
    # only a complete address followed by another character: the log may be read while the line is being written
    IP=$(ssh "$PI" 'tr -d "\r\0" < /tmp/kvm.log 2>/dev/null' | sed -n 's/.*Set IPv4 address \([0-9]*\.[0-9]*\.[0-9]*\.[0-9]*\)[^0-9.].*/\1/p' | head -1)
    [ -n "$IP" ] && ssh "$PI" 'grep -aq "Calling main" /tmp/kvm.log' && break
done
echo "guest IP: ${IP:-none}"
# RESOURCE=1: before and after the client measurement, print QEMU resident memory (VmRSS, peak VmHWM), CPU time of the QEMU and vhost threads,
# and CPU time of the whole Pi (non-idle in /proc/stat) (resource comparison, ../rpi-nginx-port/README.md §7)
res() { printf '%s ' "$1"; ssh "$PI" 'p=$(sudo cat /tmp/kvm.pid); v=$(pgrep -x "vhost-$p" | head -1)
echo "qemu $(sudo grep -E "VmRSS|VmHWM" /proc/$p/status | tr -s " \t" " " | tr "\n" " ")qemu_ticks=$(sudo awk "{print \$14+\$15}" /proc/$p/stat) vhost_ticks=$([ -n "$v" ] && sudo awk "{print \$14+\$15}" /proc/$v/stat) pi_busy_ticks=$(awk "/^cpu /{print \$2+\$3+\$4+\$7+\$8}" /proc/stat)"'; }
[ -n "$IP" ] && [ -n "${RESOURCE:-}" ] && res before
if [ -n "$IP" ] && [ -n "${CLIENT_PY:-}" ]; then sleep 2; ssh "$CLIENT_HOST" "python3 - $IP ${SECS:-60}" < "$CLIENT_PY"
elif [ -n "$IP" ]; then sleep 2 && scp -q haproxy-client.sh "$CLIENT_HOST":/tmp/ && ssh "$CLIENT_HOST" ${BACKLOG:+BACKLOG=$BACKLOG} ${CLIENT_CPUS:+taskset -c $CLIENT_CPUS} bash /tmp/haproxy-client.sh "$IP"; fi
[ -n "$IP" ] && [ -n "${RESOURCE:-}" ] && res after
[ -n "${WAIT_EXIT:-}" ] && ssh "$PI" 'for _ in $(seq 120); do p=$(cat /tmp/kvm.pid); grep -q qemu /proc/$p/comm 2>/dev/null || exit 0; sleep 1; done; echo "guest did not end within 120 s"'
sleep 1
ssh "$PI" 'tr -d "\r\0" < /tmp/kvm.log | grep -a "P4: mem\|P4: tlsf" | tail -8; head -3 /tmp/kvm.qemu.log'
} | tee "$O"
