#!/usr/bin/env python3
# gap-pairs-trace.py — from the rp1gem.c per-frame trace of a bare-metal run of the two-datagram gap test (gap-pairs.py send), per gap:
# how many second datagrams (from port 40002) were taken from the ring more than 1 ms after their first (from 40001), and the gaps
# between taking the two (ARM_NATIVE_BENCHMARK §1.7)
#   python3 gap-pairs-trace.py <trace.bin> <gaps_us,...> <pairs per gap>
import sys, struct

raw = open(sys.argv[1], "rb").read()
gaps = [int(g) for g in sys.argv[2].split(",")]
n = int(sys.argv[3])
hi, prev, rx = 0, None, []
for t, port, kind, x in struct.iter_unpack("<IHBB", raw):
    if prev is not None and t < prev:
        hi += 1 << 32
    prev = t
    if kind == 3 and port in (40001, 40002):
        rx.append((hi + t, port))
pairs, a = [], None
for t, p in rx:
    if p == 40001:
        if a is not None:
            pairs.append((a, None))	# the second of the previous pair did not come before the next first
        a = t
    elif a is not None:
        pairs.append((a, t)); a = None
print("first datagrams %d, second %d, pairs %d (expected %d)" % (sum(1 for _, p in rx if p == 40001), sum(1 for _, p in rx if p == 40002), len(pairs), n * len(gaps)))
for i, g in enumerate(gaps):
    ps = pairs[i * n:(i + 1) * n]
    v = sorted((b - a) / 1e3 for a, b in ps if b is not None)
    late = sum(1 for x in v if x > 1000) + sum(1 for _, b in ps if b is None)
    print("gap %d us: pairs %d, late (> 1 ms or after the next first) %d, taken gap p50 %.1f p99 %.1f max %.1f us" % (
        g, len(ps), late, v[len(v) // 2] if v else 0, v[int(len(v) * .99)] if v else 0, v[-1] if v else 0))
