# gem-regs.py — read the RP1 GEM's control and configuration registers under Linux (mmap of the PCI resource1), read only
#
#   ssh pi5 sudo python3 - < tools/gem-regs.py
#
# 0x000-0x084 and 0x0a8-0x0fc (the MAC address registers 0x088-0x0a4 are machine identifiers and are skipped; the statistics from
# 0x100 are left alone) and 0x280-0x2ac (design configuration). Same list as the bare-metal copy of rp1gem.c (CONFIG_APPRPINET_RP1GEM_TRACE,
# read with pi-dump.py), for ARM_NATIVE_BENCHMARK §1.7
import mmap, os
f = os.open("/sys/bus/pci/devices/0002:01:00.0/resource1", os.O_RDONLY | os.O_SYNC)
m = mmap.mmap(f, 4 << 20, mmap.MAP_SHARED, mmap.PROT_READ)
mv = memoryview(m).cast("I")
offs = list(range(0x000, 0x088, 4)) + list(range(0x0a8, 0x100, 4)) + list(range(0x280, 0x2b0, 4))
for o in offs:
    print("0x%03x 0x%08x" % (o, mv[(0x100000 + o) // 4]))
