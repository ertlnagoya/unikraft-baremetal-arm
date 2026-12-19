#!/usr/bin/env bash
# sdprobe-check.sh — run the read-only SD probe on Pi 5 bare metal and compare what it read with Linux (README §5.0.7)
#
#   bash build.sh rpi-sdprobe && bash sdprobe-check.sh
#   IMG=build-artifacts/rpihello_rpi-rpisd.img bash sdprobe-check.sh      the ukblkdev driver (rpisd.c), also 64 MiB
#
# tryboots rpihello_rpi-sdprobe.img (sdprobe.c) while the serial console records UART0, reads its result table and register copies from Linux after it
# comes back, then has Linux read the same sectors (dd from /dev/mmcblk0, read only) and compares the CRC32 values
# and the MBR. Log: evidence/sdprobe-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
IMG="${IMG:-build-artifacts/rpihello_rpi-sdprobe.img}"	# also rpihello_rpi-rpisd*.img (rpisd.c through ukblkdev, README §5.0.8)
O="evidence/sdprobe-$(date +%Y%m%d-%H%M).txt"
D=$(mktemp); LX=$(mktemp)	# the register and sector copies, and what Linux reads
{
echo "# sdprobe (read only) on $PI, $(date '+%F %H:%M'), $IMG ($(shasum -a 256 "$IMG" | cut -c1-12))"
# UART0 (the serial console) during the run: the probe prints its steps there (rpiuart0.c needs pciex4_reset=0)
U=$(mktemp)
ssh "${KVM_SERIAL:-serial-console}" python3 - /dev/ttyS1 240 < uart-stamp.py > "$U" &
CAP=$!
sleep 2
TRYBOOT_EXTRA=pciex4_reset=0 WAIT=600 bash pi-checkpoints.sh "$IMG" > /dev/null 2>&1
tail -1 evidence/pi-checkpoints.log | cut -c1-140
res=""
for _ in $(seq 40); do
    res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 - --keep" < pi-result.py 2>/dev/null) && [ -n "$res" ] && break
    sleep 15
done
wait $CAP
echo "## UART0 (the probe's lines)"
tr -d '\000' < "$U" | grep -a "SDPROBE\|RPISD\|rpisd\|rpiuart0\|rpiwdt\|reboot:" | sed -E 's/([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}/<mac>/g'
rm -f "$U"
echo "## bare metal"
echo "$res"
echo "## register copies (01xxx host, 02xxx cfg; the MBR copy at 1xxxx is compared by CRC below)"
ssh "$PI" "sudo python3 -" < pi-dump.py > "$D" 2>&1
grep -v "^[123]" "$D" | tr '\n' ' ' | fold -w 160; echo
ssh "$PI" "sudo python3 -" < pi-result.py > /dev/null 2>&1	# clear the marker
get() { echo "$res" | sed -n "s/^$1=//p"; }
echo "## Linux, the same sectors (dd, read only)"
[ -n "$(get sd_p2_start)" ] && ssh "$PI" "sudo python3 - $(get sd_p1_start) $(get sd_p2_start)" > "$LX" <<'PY'
import sys, zlib
p1, p2 = int(sys.argv[1]), int(sys.argv[2])
f = open("/dev/mmcblk0", "rb")
def crc(lba, n):
    f.seek(lba * 512)
    return zlib.crc32(f.read(n * 512))
f.seek(0); m = f.read(512)
print("linux_mbr_sig=%d" % (m[510] | m[511] << 8))
print("linux_crc_lba0_8=%d" % crc(0, 8))
print("linux_crc_p1_8=%d" % crc(p1, 8))
print("linux_crc_p2_2048=%d" % crc(p2, 2048))
for i in range(64):	# per MiB, as rpisd-test.c leaves them in ukdump at 0x40000 + 4 * i
    print("linux_sector p2mib %05x %08x" % (0x40000 + 4 * i, crc(p2 + (i << 11), 1 << 11)))
print("linux_sectors=%d" % (int(open("/sys/block/mmcblk0/size").read())))
for name, lba, n, base in (("lba0", 0, 8, 0x20000), ("p1", p1, 8, 0x21000), ("p2", p2, 2048, 0x30000)):
    for i in range(n):
        f.seek((lba + i) * 512)
        print("linux_sector %s %05x %08x" % (name, base + 4 * i, zlib.crc32(f.read(512))))
PY
grep -v "^linux_sector " "$LX"
} | tee "$O"
echo "## comparison" | tee -a "$O"
for k in mbr_sig crc_lba0_8 crc_p1_8 crc_p2_2048 sectors; do
    b=$(sed -n "s/^sd_$k=//p" "$O"); l=$(sed -n "s/^linux_$k=//p" "$O")
    echo "$k: bare metal ${b:-none}, Linux ${l:-none} -> $([ -n "$b" ] && [ "$b" = "$l" ] && echo same || echo DIFFERENT)"
done | tee -a "$O"
# sector by sector: the dump has "<address>: <crc>" for each sector the probe read, Linux "linux_sector <range> <address> <crc>"
python3 - "$LX" "$D" <<'PY' | tee -a "$O"
import sys
base = {"lba0": 0x20000, "p1": 0x21000, "p2": 0x30000, "p2mib": 0x40000}
lx = {}
for line in open(sys.argv[1]):
    w = line.split()
    if w and w[0] == "linux_sector":
        lx[int(w[2], 16)] = (w[1], w[3])
bm = {}
for line in open(sys.argv[2]):
    w = line.split()
    if len(w) == 2 and w[0].endswith(":"):
        bm[int(w[0][:-1], 16)] = w[1]
for r in ("lba0", "p1", "p2", "p2mib"):
    keys = sorted(a for a, (rr, _) in lx.items() if rr == r and a in bm)
    diff = [(a - base[r]) // 4 for a in keys if bm[a] != lx[a][1]]
    if not keys:
        continue
    print("%s %s: %d compared, %d differ%s" % ("MiB" if r == "p2mib" else "sectors", r, len(keys), len(diff),
          " (sector index in the range: %s%s)" % (" ".join(map(str, diff[:30])), " ..." if len(diff) > 30 else "") if diff else ""))
PY
rm -f "$D" "$LX"
