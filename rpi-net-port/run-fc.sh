#!/usr/bin/env bash
# run-fc.sh — boot rpi-net-port on Firecracker on Pi 5 (pi5) and check it from the Pi side
#
#   bash run-fc.sh [image (default build-artifacts/net_fc.img)]
#
# Create a temporary tap device on the Pi (tap-uk0, 172.30.0.1/24) and give the guest a static IP address
# (netdev.ip=172.30.0.2/24:172.30.0.1) (there is no DHCP behind the tap). The random seed is also passed
# on the command line. Firecracker boot_args need console=ttyS0 at the start, and that becomes argv[0].
# Try HTTP, source (256 MiB) and sink (256 MiB) once each, then delete the tap (it also disappears on reboot).
# Firecracker is ~/fc/release-v1.17.0-aarch64 (prepared in P3). Default is 1 core (taskset -c 1, vCPU and VMM
# threads on the same core). Can be changed with CPUS=1,2 etc. (the VMM thread handles virtio-net TX, so it affects TX bandwidth).
# Log: evidence/fc-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
IMG="${1:-build-artifacts/net_fc.img}"
SEED=$(od -An -tx4 -N32 /dev/urandom | tr -s ' \n' ' ' | sed 's/^ //; s/ $//; s/\([0-9a-f]\{8\}\)/0x\1/g')
O="evidence/fc-$(date +%Y%m%d-%H%M).txt"
scp -q "$IMG" "$PI":fc/net_fc.img || { echo "scp failed"; exit 1; }
{
echo "# rpi-net-port on Firecracker v1.17.0 (Pi 5, tap, taskset -c ${CPUS:-1}), $(date '+%Y-%m-%d %H:%M'), $PI, $IMG ($(shasum -a 256 "$IMG" | cut -c1-12))"
ssh "$PI" "bash -s" <<EOF
set -u
cd ~/fc
FC=\$(ls -d release-v1.17.0-aarch64)/firecracker-v1.17.0-aarch64
trap 'kill \$P 2>/dev/null; sudo ip link del tap-uk0 2>/dev/null' EXIT
P=
sudo ip tuntap add tap-uk0 mode tap user \$(id -un) 2>/dev/null
sudo ip addr add 172.30.0.1/24 dev tap-uk0 2>/dev/null
sudo ip link set tap-uk0 up
cat > net.json <<J
{
  "boot-source": { "kernel_image_path": "\$HOME/fc/net_fc.img",
                   "boot_args": "console=ttyS0 netdev.ip=172.30.0.2/24:172.30.0.1 random.seed=[$SEED] -- run" },
  "drives": [],
  "network-interfaces": [ { "iface_id": "eth0", "host_dev_name": "tap-uk0", "guest_mac": "02:75:6b:00:00:02" } ],
  "machine-config": { "vcpu_count": 1, "mem_size_mib": 512 }
}
J
rm -f /tmp/fc-net.sock
taskset -c ${CPUS:-1} timeout ${TIMEOUT:-60} \$FC --api-sock /tmp/fc-net.sock --config-file net.json > net.log 2>&1 &
P=\$!
for _ in \$(seq 20); do sleep 1; grep -aq "P4: listening" net.log && break; done
echo "http: \$(curl -s -m 5 http://172.30.0.2:8080/ | head -c 8)"
echo "source: \$(timeout 30 nc -w 10 172.30.0.2 5002 < /dev/null | wc -c) bytes"
# OpenBSD nc: -N closes the sending side at end of input (sink then prints the amount)
head -c 268435456 /dev/zero | timeout 30 nc -N 172.30.0.2 5001
sleep 2
tr -d '\r\0' < net.log | grep -a "P4\|refused\|CRIT\|ERR" | head -8
EOF
} | tee "$O"
