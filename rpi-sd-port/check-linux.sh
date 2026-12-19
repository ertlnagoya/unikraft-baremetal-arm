#!/usr/bin/env bash
# check-linux.sh — run rpi-sd-port on Pi 5 bare metal, then compare the files it read from the SD card's boot partition
# (fatro.c through rpisd.c, read only) with what Linux reads from /boot/firmware
#
#   bash build.sh rpi && bash check-linux.sh
#
# tryboots build-artifacts/sd_rpi.img (pciex4_reset=0 for UART0) while the serial console records UART0, reads the result table after
# it comes back, and compares the size and CRC32 of each file. Log: evidence/check-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
BP=../rpi-baremetal-port
IMG=build-artifacts/sd_rpi.img
FILES="config.txt cmdline.txt kernel_2712.img bcm2712-rpi-5-b.dtb"	# main.c's defaults, in the same order
O="evidence/check-$(date +%Y%m%d-%H%M).txt"
U=$(mktemp)
{
echo "# rpi-sd-port on $PI, $(date '+%F %H:%M'), $IMG ($(shasum -a 256 "$IMG" | cut -c1-12))"
ssh "${KVM_SERIAL:-serial-console}" python3 - /dev/ttyS1 300 < $BP/uart-stamp.py > "$U" &
CAP=$!
sleep 2
(cd $BP && TRYBOOT_EXTRA=pciex4_reset=0 WAIT=600 bash pi-checkpoints.sh "../rpi-sd-port/$IMG" > /dev/null 2>&1)
tail -1 $BP/evidence/pi-checkpoints.log | cut -c1-140
wait $CAP
echo "## UART0"
tr -d '\000' < "$U" | grep -a "SD:\|fatro\|rpisd\|ERR\|CRIT" | sed -E 's/([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}/<mac>/g'
rm -f "$U"
res=""
for _ in $(seq 40); do
    res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < $BP/pi-result.py 2>/dev/null) && [ -n "$res" ] && break
    sleep 15
done
echo "## bare metal"
echo "${res:-none}"
echo "## Linux (/boot/firmware)"
ssh "$PI" "python3 - $FILES" <<'PY'
import sys, zlib
for i, f in enumerate(sys.argv[1:]):
    d = open("/boot/firmware/" + f, "rb").read()
    print("linux_f%d_size=%d" % (i, len(d)))
    print("linux_f%d_crc=%d" % (i, zlib.crc32(d)))
PY
} | tee "$O"
echo "## comparison" | tee -a "$O"
i=0
for f in $FILES; do
    for k in size crc; do
        b=$(sed -n "s/^fat_f${i}_$k=//p" "$O"); l=$(sed -n "s/^linux_f${i}_$k=//p" "$O")
        echo "$f $k: bare metal ${b:-none}, Linux ${l:-none} -> $([ -n "$b" ] && [ "$b" = "$l" ] && echo same || echo DIFFERENT)"
    done
    i=$((i + 1))
done | tee -a "$O"
