#!/usr/bin/env python3
# hwts-align.py — split the Pi side of the path outside the server with the GEM's own time stamps (rp1gem.c RP1GEM_HWTS, trace.bin from
# trace-run.sh with IMG=build-artifacts/memcached_rpi-trace-hwts.img; ARM_NATIVE_BENCHMARK §1.7):
#   MAC in -> MAC out:  the request frame's stamp -> the next frame sent on the connection (the whole Pi, one clock)
#   wire -> interrupt:  the MAC sees the start of a request frame (kind 11) -> the RX interrupt that brought it (kind 1)
#   interrupt -> taken: the RX interrupt -> the driver takes the frame from the ring (kind 3)
#   handed -> wire:     the driver hands an answer to the GEM (kind 5) -> the MAC sends its start (kind 12)
# TSU times are mapped to the CPU clock with the (CPU, TSU) pairs (kinds 13 and 14) around them, interpolated linearly. The pair is read
# over PCIe, so each mapping is uncertain by about half the pair's read width (printed).
#   python3 hwts-align.py <dir with trace.bin> [capture.out also used if present, only for the phase split]
import sys, struct, bisect, collections

d = sys.argv[1]
ev = []          # (cpu ns, kind, port)
hw = []          # (index in ev at the time of recording, kind, port, tsu36)
cal = []         # (cpu ns, tsu36, width ns)
hi, prev, pend = 0, None, None
for t, port, kind, x in struct.iter_unpack("<IHBB", open(d + "/trace.bin", "rb").read()):
    if kind in (11, 12, 14):
        v = x << 32 | t
        if kind == 14:
            if pend is not None:
                cal.append((pend[0], v, pend[1])); pend = None
        else:
            hw.append((prev_full if prev is not None else 0, kind, port, v))
        continue
    # CPU times: unwrap the low 32 bits, allowing small steps back (the clock pair's CPU time is taken before it is recorded)
    if prev is None:
        full = t
    else:
        dt = (t - prev) & 0xffffffff
        if dt >= 1 << 31:
            dt -= 1 << 32
        full = prev_full + dt
    prev, prev_full = t, full
    if kind == 13:
        pend = (full, port)
    else:
        ev.append((full, kind, port))
W = 64 * 10**9
print("events %d, GEM stamps %d (rx %d, tx %d), clock pairs %d, pair read width p50 %d ns max %d ns" % (
    len(ev), len(hw), sum(1 for h in hw if h[1] == 11), sum(1 for h in hw if h[1] == 12), len(cal),
    sorted(c[2] for c in cal)[len(cal) // 2] if cal else -1, max(c[2] for c in cal) if cal else -1))
# unwrap the TSU (64 s) along the pairs and get offset = cpu - tsu at each pair
offs = []
k = 0
for i, (c, v, w) in enumerate(cal):
    tf = v + k * W
    if offs:
        # the TSU moved about as much as the CPU clock since the previous pair
        exp = offs[-1][1] + (c - offs[-1][0])
        while tf < exp - W / 2:
            k += 1; tf += W
    offs.append((c, tf))
cc = [o[0] for o in offs]
if len(offs) > 1:
    a, b = offs[0], offs[-1]
    print("TSU rate against the CPU clock: %+.1f ppm over %.1f s" % (((b[1] - a[1]) / (b[0] - a[0]) - 1) * 1e6, (b[0] - a[0]) / 1e9))

def to_cpu(near, v):
    # the pair just before `near`, then the TSU value unwrapped to the nearest 64 s and moved by the interpolated offset
    i = max(0, min(len(offs) - 2, bisect.bisect_right(cc, near) - 1))
    (c0, t0), (c1, t1) = offs[i], offs[i + 1]
    tf = v + round((t0 + (near - c0) - v) / W) * W
    o = c0 - t0 + ((c1 - t1) - (c0 - t0)) * (tf - t0) / (t1 - t0)
    return tf + o

irqs = [e[0] for e in ev if e[1] == 1]
rxd = collections.defaultdict(list)   # port -> times the driver took a data frame
txd = collections.defaultdict(list)   # port -> times the driver handed a frame (data or not)
for t, kind, port in ev:
    if kind == 3:
        rxd[port].append(t)
    elif kind in (5, 6):
        txd[port].append(t)
rx_rec = collections.defaultdict(list)  # port -> (hw rx in cpu, irq, taken)
tx_rec = collections.defaultdict(list)  # port -> (handed, hw tx in cpu)
noirq = 0
for near, kind, port, v in hw:
    t = to_cpu(near, v)
    if kind == 11:
        # the frame taken at `near` (the RX_DATA just recorded); the interrupt that brought it is the first one after the MAC saw it
        r = rxd.get(port)
        if not r:
            continue
        j = bisect.bisect_left(r, near)
        if j >= len(r) or r[j] != near:
            continue
        i = bisect.bisect_left(irqs, t - 2000)   # allow 2 us of mapping error
        if i < len(irqs) and irqs[i] <= near:
            rx_rec[port].append((t, irqs[i], near))
        else:
            noirq += 1
    else:
        h = txd.get(port)
        if not h:
            continue
        j = bisect.bisect_right(h, t + 2000) - 1
        if j >= 0 and t - h[j] < 1e6:
            tx_rec[port].append((h[j], t))
print("frames: rx with an interrupt %d (taken without one after the stamp: %d), tx %d" % (
    sum(len(v) for v in rx_rec.values()), noirq, sum(len(v) for v in tx_rec.values())))

def pct(v, q):
    v = sorted(v); return v[min(len(v) - 1, int(q * len(v)))] if v else float("nan")
def show(name, v):
    print("  %-46s n=%d p10 %.2f p50 %.2f p90 %.2f p99 %.2f us" % (name, len(v), pct(v, .1) / 1e3, pct(v, .5) / 1e3, pct(v, .9) / 1e3, pct(v, .99) / 1e3))

# phases: ports grouped by the time of their first frame (1 connection, then 8)
ports = sorted((min(x[2] for x in rx_rec[p]), p) for p in rx_rec if len(rx_rec[p]) > 1000)
groups = []
for t0, p in ports:
    if groups and t0 - groups[-1][0] < 1e9:
        groups[-1][1].append(p)
    else:
        groups.append((t0, [p]))
for t0, g in groups:
    rr = [x for p in g for x in rx_rec[p]]
    tt = [x for p in g for x in tx_rec[p]]
    # the middle 60% in time, as trace-align.py
    a, b = min(x[2] for x in rr), max(x[2] for x in rr)
    rr = [x for x in rr if a + .2 * (b - a) <= x[2] <= a + .8 * (b - a)]
    tt = [x for x in tt if a + .2 * (b - a) <= x[0] <= a + .8 * (b - a)]
    print("== %d connection(s)" % len(g))
    show("wire -> interrupt (MAC stamp -> RX interrupt)", [x[1] - x[0] for x in rr])
    show("interrupt -> driver takes the frame", [x[2] - x[1] for x in rr])
    show("wire -> driver takes the frame", [x[2] - x[0] for x in rr])
    show("handed to the GEM -> wire (MAC stamp)", [x[1] - x[0] for x in tt])
    # the whole Pi between its MAC stamps: a request's RX stamp -> the next TX stamp on the same connection (both on the TSU clock)
    m2m = []
    for p in g:
        tx = sorted(x[1] for x in tx_rec[p])
        for x in rx_rec[p]:
            if a + .2 * (b - a) <= x[2] <= a + .8 * (b - a):
                j = bisect.bisect_right(tx, x[0])
                if j < len(tx) and tx[j] - x[0] < 1e6:
                    m2m.append(tx[j] - x[0])
    show("MAC in -> MAC out (request -> next frame sent)", m2m)
