#!/usr/bin/env python3
# pi-ramlog.py — read the output that bare-metal Unikraft copied to RAM (../rpi-net-port/ramlog.c) from the Linux that comes back
#
#   ssh pi5 sudo python3 - < pi-ramlog.py          shows the output and clears the marker
#   ssh pi5 sudo python3 - --keep < pi-ramlog.py   does not clear the marker
#
# As with pi-result.py, read this range of /dev/mem (RAM excluded from Linux with mem=8176M)
import mmap, os, sys

ADDR = 0x1fff00000 + 0x40000
SIZE = 0x20000
MAGIC = 0x31474f4c4d4152            # "RAMLOG1"
fd = os.open("/dev/mem", os.O_RDWR)
m = mmap.mmap(fd, SIZE, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=ADDR)
q = memoryview(m).cast("Q")
magic, n = q[0], q[1]
if magic != MAGIC or n > SIZE - 16:
    print("no ramlog (magic=0x%016x len=%d)" % (magic, n))
    sys.exit(1)
data = b"".join(q[2 + i].to_bytes(8, "little") for i in range((n + 7) // 8))[:n]  # read in 8-byte units
sys.stdout.write(data.decode("utf-8", "replace"))
if "--keep" not in sys.argv:
    q[0] = 0
