#!/usr/bin/env bash
# run-tap-compare.sh — diagnosing why Firecracker TX is slower than RX: with the same tap and the same client (nc on the Pi Linux itself),
# measure QEMU/KVM virtio-net with and without vhost, on 1 and 2 cores (Firecracker is measured separately with run-fc.sh)
#
#   bash build.sh qemu-virt && bash run-tap-compare.sh
#   CFGS="on 1" DEVOPT=",guest_tso4=off,guest_tso6=off" bash run-tap-compare.sh   change the combinations and virtio-net options
#
# Create a temporary tap device on the Pi (tap-uk1, 172.31.0.1/24) and give the guest a static IP address (netdev.ip).
# For each combination, source (256 MiB) and sink (256 MiB) once each. Keep the P4 lines the guest prints (server-side time).
# The client nc runs on core 3 (separate from QEMU cores 1 and 2). If tap-uk1 already exists, abort (do not delete it).
# When done (even if interrupted), stop QEMU and delete the tap. Log: evidence/tapcmp-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
IMG="${1:-build-artifacts/net_qemu-virt.img}"
O="evidence/tapcmp-$(date +%Y%m%d-%H%M).txt"
scp -q "$IMG" "$PI":/tmp/net_tap.img || { echo "scp failed"; exit 1; }
{
echo "# rpi-net-port on QEMU/KVM (Pi 5, tap, client is the Pi Linux itself), $(date '+%Y-%m-%d %H:%M'), $PI, $IMG ($(shasum -a 256 "$IMG" | cut -c1-12))"
echo "# CFGS=${CFGS:-default} DEVOPT=${DEVOPT:-}"
ssh "$PI" "CFGS='${CFGS:-on 1;on 1,2;off 1;off 1,2}' DEVOPT='${DEVOPT:-}' bash -s" <<'EOF'
set -u
if ip link show tap-uk1 >/dev/null 2>&1; then echo "tap-uk1 already exists; not touching it"; exit 1; fi
trap 'sudo pkill -f "qemu-system-aarch64.*net_tap.img" 2>/dev/null; sudo ip link del tap-uk1 2>/dev/null' EXIT
sudo ip tuntap add tap-uk1 mode tap user $(id -un)
sudo ip addr add 172.31.0.1/24 dev tap-uk1 2>/dev/null
sudo ip link set tap-uk1 up
IFS=';' read -ra CFGL <<< "$CFGS"
for cfg in "${CFGL[@]}"; do
    set -- $cfg
    rm -f /tmp/tap.log
    taskset -c $2 qemu-system-aarch64 -accel kvm -cpu host -M virt -smp 1 -m 512M -display none -monitor none \
        -no-reboot -serial file:/tmp/tap.log -netdev tap,id=n0,ifname=tap-uk1,script=no,downscript=no,vhost=$1 \
        -device virtio-net-pci,netdev=n0,mac=02:75:6b:00:00:04$DEVOPT -kernel /tmp/net_tap.img \
        -append "rpinet netdev.ip=172.31.0.2/24:172.31.0.1 --" > /tmp/tap.qemu.log 2>&1 &
    P=$!
    up=""
    for _ in $(seq 20); do sleep 1; grep -aq "P4: listening" /tmp/tap.log 2>/dev/null && { up=1; break; }; done
    if [ -z "$up" ]; then echo "== vhost=$1 taskset -c $2: guest did not come up"; kill $P; wait $P 2>/dev/null; continue; fi
    timeout 30 taskset -c 3 nc -w 10 172.31.0.2 5002 < /dev/null > /dev/null
    head -c 268435456 /dev/zero | timeout 30 taskset -c 3 nc -N 172.31.0.2 5001
    sleep 2
    echo "== vhost=$1 taskset -c $2${DEVOPT:+ $DEVOPT}: $(tr -d '\r\0' < /tmp/tap.log | grep -a 'P4: s' | tr '\n' ' ')"
    kill $P; wait $P 2>/dev/null
done
EOF
} | tee "$O"
