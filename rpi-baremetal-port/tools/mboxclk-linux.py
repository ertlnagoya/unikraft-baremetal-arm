# mboxclk-linux.py — under Linux, read the same mailbox tags as the bare-metal mboxclk.c via /dev/vcio (read only)
#
#   ssh pi5 sudo python3 - < tools/mboxclk-linux.py
#
# The output is in the same "name=value" form as pi-result.py, to compare side by side with the bare-metal results
import array, fcntl, os

IOCTL_MBOX_PROPERTY = 0xC0086400	# _IOWR(100, 0, char *) (64-bit)
f = os.open("/dev/vcio", os.O_RDWR)


def get(tag, ident):
    b = array.array("I", [32, 0, tag, 8, 0, ident, 0, 0])
    fcntl.ioctl(f, IOCTL_MBOX_PROPERTY, b, True)
    if b[1] != 0x80000000 or not (b[4] & 0x80000000):
        return 0xffffffff
    return b[6]


out = []
for ident, name in [(3, "arm"), (4, "core"), (5, "v3d"), (7, "isp"), (8, "sdram"), (2, "uart"), (12, "emmc2")]:
    out.append("clk_%s=%d" % (name, get(0x00030002, ident)))
    out.append("clkm_%s=%d" % (name, get(0x00030047, ident)))
    out.append("clkmax_%s=%d" % (name, get(0x00030004, ident)))
    out.append("clkmin_%s=%d" % (name, get(0x00030007, ident)))
for ident, name in [(1, "core"), (2, "sdram_c"), (3, "sdram_p"), (4, "sdram_i")]:
    out.append("uv_%s=%d" % (name, get(0x00030003, ident)))
out.append("temp_mc=%d" % get(0x00030006, 0))
out.append("throttled=%d" % get(0x00030046, 0))
print(" ".join(out))
