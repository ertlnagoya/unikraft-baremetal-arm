# rp1dump.py — read RP1 registers under Linux (mmap of the PCI resource1). Read only
#
#   ssh pi5 sudo python3 - < tools/rp1dump.py
#
# Same ranges as copied by the bare-metal rp1probe.c (clocks, GPIO bank 1, GEM, Ethernet settings). The GEM MAC
# registers (SA1B, SA1T) are machine identifiers, so they are not read. On 2026-10-24 this was compared with the bare-metal copy,
# and the differences in pad output disable and the Ethernet clock were found
import mmap, os, struct, sys
f = os.open("/sys/bus/pci/devices/0002:01:00.0/resource1", os.O_RDONLY | os.O_SYNC)
m = mmap.mmap(f, 4 << 20, mmap.MAP_SHARED, mmap.PROT_READ)
mv = memoryview(m).cast("I")
def rd(off): return mv[off // 4]
def dump(name, base, n):
    print("## %s 0x%05x" % (name, base))
    for o in range(0, n, 16):
        print("%05x: %s" % (base + o, " ".join("%08x" % rd(base + o + i) for i in range(0, 16, 4))))
dump("sysinfo", 0x00000, 0x10)
dump("clocks", 0x18000, 0x400)
# GPIO bank1 (GPIO 28-33): io_bank1 0xd4000 (STATUS/CTRL per pin), rio_bank1 0xe4000, pads_bank1 0xf4000
dump("io_bank1", 0xd4000, 0x30)
dump("rio_bank1", 0xe4000, 0x10)
dump("pads_bank1", 0xf4000, 0x20)
# GEM: control/config registers only (no data/statistics FIFOs)
for off, nm in [(0x000,"NCR"),(0x004,"NCFGR"),(0x008,"NSR"),(0x00c,"USRIO"),(0x010,"DMACFG"),(0x014,"TSR"),(0x018,"RBQP"),(0x01c,"TBQP"),(0x020,"RSR"),(0x030,"IMR"),(0x0fc,"MID"),(0x280,"DCFG1"),(0x284,"DCFG2"),(0x4c8,"TBQPH"),(0x4d4,"RBQPH")]:
    print("GEM %-6s 0x%03x = 0x%08x" % (nm, off, rd(0x100000 + off)))
dump("eth_cfg?", 0x104000, 0x40)
