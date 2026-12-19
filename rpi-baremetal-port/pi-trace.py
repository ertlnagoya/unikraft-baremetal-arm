#!/usr/bin/env python3
# pi-trace.py — read the per-frame trace that rp1gem.c (CONFIG_APPRPINET_RP1GEM_TRACE) leaves at 0x1ff400000 before the reboot
#
#   ssh pi5 sudo python3 - < pi-trace.py > trace.bin       writes the entries (8 bytes each, little endian) to stdout and clears the marker
#
# Header: magic "UKTRACE1", count, capacity, 0; then count entries: u32 time (low 32 bits of ns), u16 peer TCP port, u8 kind, u8 detail.
# As pi-result.py, the area is outside Linux RAM (mem=8176M), so it is read in aligned 8-byte units only.
import mmap, os, sys

ADDR = 0x1ff400000
SIZE = 0x1fff00000 - ADDR
MAGIC = 0x3145434152544b55          # "UKTRACE1"
fd = os.open("/dev/mem", os.O_RDWR)
m = mmap.mmap(fd, SIZE, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=ADDR)
q = memoryview(m).cast("Q")
magic, count, cap = q[0], q[1], q[2]
if magic != MAGIC or count > (SIZE - 32) // 8:
    sys.stderr.write("no trace (magic=0x%016x count=%d)\n" % (magic, count))
    sys.exit(1)
sys.stderr.write("trace: %d entries (capacity %d)\n" % (count, cap))
out = sys.stdout.buffer
step = 65536
for i in range(0, count, step):
    n = min(step, count - i)
    out.write(b"".join(q[4 + i + j].to_bytes(8, "little") for j in range(n)))
q[0] = 0
