#!/usr/bin/env python3
# pi-result.py — read the results left at the top of RAM by bare-metal Unikraft (include/ukresult.h)
#
#   ssh pi5 sudo python3 - < pi-result.py          prints the results as "key=value" and clears the marker
#   ssh pi5 sudo python3 - --keep < pi-result.py   does not clear the marker
#
# Prerequisite: mem=8176M is passed to Linux on the Pi to free 0x1ff400000-8 GiB. The pi5 kernel has
# no CONFIG_STRICT_DEVMEM (it is outside System RAM, so it should be readable even with STRICT_DEVMEM; not verified).
# It is outside Linux RAM, so the /dev/mem mapping is Device memory and can only be read and written in aligned 8-byte units
# (struct.unpack_from and the like read with different widths or alignment and cause a Bus error). Read a memoryview as Q
import mmap, os, sys

ADDR = 0x1fff00000
MAGIC = 0x544c555345524b55          # "UKRESULT"
MAX = 96
fd = os.open("/dev/mem", os.O_RDWR)
m = mmap.mmap(fd, 4096, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=ADDR)
q = memoryview(m).cast("Q")
magic, count = q[0], q[1]
if magic != MAGIC or count > MAX:
    print("no result (magic=0x%016x count=%d)" % (magic, count))
    sys.exit(1)
for i in range(count):
    base = 2 + i * 4                 # struct ukresult_item is 32 bytes: key[24] + value
    key = b"".join(q[base + j].to_bytes(8, "little") for j in range(3)).split(b"\0")[0]
    print("%s=%d" % (key.decode(), q[base + 3]))
if "--keep" not in sys.argv:
    q[0] = 0
