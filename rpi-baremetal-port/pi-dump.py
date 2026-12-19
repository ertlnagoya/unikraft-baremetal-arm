#!/usr/bin/env python3
# pi-dump.py — read the register copies left in RAM by bare-metal Unikraft (ukdump in include/ukresult.h)
#
#   ssh pi5 sudo python3 - < pi-dump.py          prints "address: value" in hex and clears the marker
#   ssh pi5 sudo python3 - --keep < pi-dump.py   does not clear the marker
#
# As with pi-result.py, this range of /dev/mem is Device memory, so read in aligned 8-byte units
import mmap, os, sys

ADDR = 0x1fff00000 + 0x10000
MAGIC = 0x31304d5550444b55          # "UKDUMP01"
MAX = 8192
fd = os.open("/dev/mem", os.O_RDWR)
m = mmap.mmap(fd, (2 + MAX) * 8 + 4096 & ~4095, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE,
              offset=ADDR)
q = memoryview(m).cast("Q")
magic, count = q[0], q[1]
if magic != MAGIC or count > MAX:
    print("no dump (magic=0x%016x count=%d)" % (magic, count))
    sys.exit(1)
for i in range(count):
    v = q[2 + i]
    print("%05x: %08x" % (v >> 32, v & 0xffffffff))
if "--keep" not in sys.argv:
    q[0] = 0
