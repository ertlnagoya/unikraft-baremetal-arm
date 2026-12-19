#!/usr/bin/env bash
# run-vz.sh — boot and check rpi-net-port on Virtualization.framework (vzboot --net, macOS NAT)
#
#   bash run-vz.sh [image (default build-artifacts/net_vz.img)]
#
# The VZ DTB has no rng-seed, so the random seed is passed on the command line (random.seed=[8 words]. lwIP
# needs randomness at boot). The first word of the command line is treated as the program name (argv[0]), and a word is also needed
# after the library argument separator "--". The IP address is looked up in the macOS DHCP records (/var/db/dhcpd_leases)
# by the fixed MAC address. Try HTTP, source (256 MiB) and sink (256 MiB) once each.
# Log: evidence/vz-<datetime>.txt (includes the P4 lines from the guest console and the lines for features VZ rejected)
set -u
cd "$(dirname "$0")"
IMG="${1:-build-artifacts/net_vz.img}"
MAC="${MAC:-02:75:6b:00:00:01}"
S="${TMPDIR:-/tmp}/run-vz.$$"
mkdir -p "$S"
L="$S/console.log"
O="evidence/vz-$(date +%Y%m%d-%H%M).txt"
P=
trap 'kill $P 2>/dev/null; rm -f "$L"; rmdir "$S" 2>/dev/null' EXIT
SEED=$(od -An -tx4 -N32 /dev/urandom | tr -s ' \n' ' ' | sed 's/^ //; s/ $//; s/\([0-9a-f]\{8\}\)/0x\1/g')
../mac-vz-port/bin/vzboot "$IMG" --net --mac "$MAC" --mem 512 --cmdline "rpinet random.seed=[$SEED] -- run" \
    --timeout "${TIMEOUT:-120}" > "$L" 2>&1 &
P=$!
for _ in $(seq 40); do sleep 1; grep -aq "P4: listening\|guest stopped" "$L" && break; done
# hw_address in dhcpd_leases is "1," followed by each byte written without leading zeros
M=$(echo "$MAC" | awk -F: '{for(i=1;i<=NF;i++){v=$i; sub(/^0/,"",v); printf "%s%s", (i>1?":":"1,"), v}}')
IP=""
for _ in $(seq 10); do
    IP=$(awk -v m="$M" '/ip_address=/{ip=$0; sub(/.*=/,"",ip)} /hw_address=/{if ($0 ~ "="m"$") print ip}' /var/db/dhcpd_leases | tail -1)
    [ -n "$IP" ] && break
    sleep 1
done
{
echo "# rpi-net-port on Virtualization.framework (vzboot --net, NAT), $(date '+%Y-%m-%d %H:%M'), $(sw_vers -productName) $(sw_vers -productVersion), $IMG ($(shasum -a 256 "$IMG" | cut -c1-12))"
echo "IP=${IP:-none}"
if [ -n "$IP" ]; then
    echo "http: $(curl -s -m 5 http://$IP:8080/ | head -1)"
    echo "source: $(nc -w 10 "$IP" 5002 < /dev/null | wc -c | tr -d ' ') bytes"
    dd if=/dev/zero bs=1m count=256 2>/dev/null | nc -w 3 "$IP" 5001
    sleep 2
fi
tr -d '\r\0' < "$L" | grep -a "P4\|Timed out\|CRIT\|refused\|accept" | head -8
} | tee "$O"
