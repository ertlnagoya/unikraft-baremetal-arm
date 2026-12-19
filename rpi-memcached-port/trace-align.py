#!/usr/bin/env python3
# trace-align.py — put the server's per-frame trace (rp1gem.c, trace.bin) and the client's capture (capture.out) of the same run side by
# side, per connection and request, and split each round trip into: request leaves the client -> server takes it from the ring (up),
# server takes it -> hands the answer to the GEM (server), handed -> the client's kernel has the answer (down), answer -> next request
# (client). The two clocks differ (server: ns since boot, client: realtime) and drift, so the offset is taken per 50 ms window from
# the minimum of up + its mirror: up and down are reported above their own minimum in the window (the fixed part of each is unknown).
#   python3 trace-align.py <dir with trace.bin and capture.out>
#   python3 trace-align.py --at-irq <dir>    take the server's receive point as the interrupt that brought the request (the last kind 1
#       within 200 us before it) and, where the trace has them (native FTRACE=1, kind 10), the send point as the return of the driver's
#       transmit after it. Both sides then have the same points, so the round trip splits into "interrupt -> answer handed to the NIC"
#       (server clock only, absolute) and the rest (client, wires, the two NICs; absolute: round trip minus the server part)
import sys, struct, collections, bisect

at_irq = "--at-irq" in sys.argv
d = [a for a in sys.argv[1:] if not a.startswith("--")][0]
irqs, xmits = [], []
srv = collections.defaultdict(lambda: {"rx": [], "tx": []})
hi, prev = 0, None
for t, port, kind, x in struct.iter_unpack("<IHBB", open(d + "/trace.bin", "rb").read()):
    if kind >= 11:	# the GEM's time stamps and the clock pairs (RP1GEM_HWTS): another clock or out of order, read by hwts-align.py
        continue
    if prev is not None and t < prev:
        hi += 1 << 32
    prev = t
    if kind == 3:
        srv[port]["rx"].append(hi + t)
    elif kind == 5:
        srv[port]["tx"].append(hi + t)
    elif kind == 1:
        irqs.append(hi + t)
    elif kind == 10:
        xmits.append(hi + t)
if at_irq:	# move the server's points to the interrupt before each request and the driver return after each answer
    print("--at-irq: %d interrupts, %d driver transmit returns in the trace" % (len(irqs), len(xmits)))
    for v in srv.values():
        rx = []
        for r in v["rx"]:
            i = bisect.bisect_right(irqs, r) - 1
            rx.append(irqs[i] if i >= 0 and r - irqs[i] < 200000 else None)
        tx = []
        for x in v["tx"]:
            i = bisect.bisect_left(xmits, x)
            tx.append(xmits[i] if xmits and i < len(xmits) and xmits[i] - x < 50000 else (None if xmits else x))
        v["rx"] = [a for a in rx if a is not None]
        v["tx"] = [b for b in tx if b is not None]
cli = collections.defaultdict(lambda: {"o": [], "i": []})
for l in open(d + "/capture.out"):
    s, k, p = l.split()
    a, b = s.split(".")
    cli[int(p)][k].append(int(a) * 10**9 + int(b.ljust(9, "0")[:9]))
ports = [p for p in cli if p in srv and len(cli[p]["o"]) > 1000]
by_n = collections.defaultdict(list)
# phase of each port: the 1-connection port carries far more requests than each 8-connection port; group by start time
starts = sorted((cli[p]["o"][0], p) for p in ports)
print("ports seen on both sides: %d" % len(ports))

def pct(v, q):
    v = sorted(v); return v[min(len(v) - 1, int(q * len(v)))] if v else float("nan")
def show(name, v):
    print("  %-62s n=%d p10 %.1f p50 %.1f p90 %.1f p99 %.1f us" % (name, len(v), pct(v, .1) / 1e3, pct(v, .5) / 1e3, pct(v, .9) / 1e3, pct(v, .99) / 1e3))

groups = [[starts[0][1]]] if starts else []
for t, p in starts[1:]:
    if t - cli[groups[-1][0]]["o"][0] < 1e9:
        groups[-1].append(p)
    else:
        groups.append([p])
for g in groups:
    label = "%d connection(s)" % len(g)
    recs = []	# (client out, server rx, server tx, client in, next client out)
    for p in g:
        co, ci, sr, st = cli[p]["o"], cli[p]["i"], srv[p]["rx"], srv[p]["tx"]
        # pair each side's own request and answer (alternating on one connection), dropping a frame either capture missed
        def pairs(req, ans):
            out, j = [], 0
            for i, r in enumerate(req):
                nxt = req[i + 1] if i + 1 < len(req) else None
                while j < len(ans) and ans[j] < r:
                    j += 1
                if j < len(ans) and (nxt is None or ans[j] < nxt):
                    out.append((r, ans[j])); j += 1
            return out
        cp, sp = pairs(co, ci), pairs(sr, st)
        if not cp or not sp:
            continue
        # match by time: the server takes a request a near-constant offset (+ up delay) after the client sends it. Start from the
        # first request of the connection and follow the offset as the running minimum of the last 64 matches (the clocks drift)
        base = sp[0][0] - cp[0][0]; hist = []; j = 0
        for i, (o, n) in enumerate(cp):
            while j < len(sp) and sp[j][0] - o < base - 20000:
                j += 1
            if j < len(sp) and sp[j][0] - o < base + 400000 and (i + 1 >= len(cp) or sp[j][0] - cp[i + 1][0] < base - 20000):
                hist.append(sp[j][0] - o); hist = hist[-64:]; base = min(hist)
                nxt = cp[i + 1][0] if i + 1 < len(cp) else None
                if nxt is not None:
                    recs.append((o, sp[j][0], sp[j][1], n, nxt, p))
                j += 1
    if not recs:
        continue
    recs.sort()
    # keep only the middle 60%
    a, b = recs[0][0], recs[-1][0]
    recs = [r for r in recs if a + .2 * (b - a) <= r[0] <= a + .8 * (b - a)]
    # sanity: server time between rx and tx must be small and positive
    bad = sum(1 for r in recs if not (0 < r[2] - r[1] < 1e6))
    win = collections.defaultdict(list)
    for r in recs:
        win[r[0] // 50_000_000].append(r)
    up, down, server, client, rt = [], [], [], [], []
    for k, rs in win.items():
        u = [r[1] - r[0] for r in rs]      # offset + up delay
        dn = [r[3] - r[2] for r in rs]     # -offset + down delay
        mu, md = min(u), min(dn)
        for r in rs:
            up.append(r[1] - r[0] - mu)
            down.append(r[3] - r[2] - md)
            server.append(r[2] - r[1])
            client.append(r[4] - r[3])
            rt.append(r[3] - r[0])
    print("== %s: %d requests (mismatched %d); minimum up + down in the windows (fixed part of the two directions) p50 %.1f us" % (
        label, len(recs), bad, pct([min(r[1] - r[0] for r in rs) + min(r[3] - r[2] for r in rs) for rs in win.values()], .5) / 1e3))
    show("round trip seen by the client (out -> in)", rt)
    if at_irq:
        show("outside the server: round trip - (interrupt -> handed), absolute", [a - b for a, b in zip(rt, server)])
    show("up: client out -> server takes it (above the window minimum)", up)
    show("server: %s -> hands the answer to the %s" % ("interrupt" if at_irq else "takes it", "NIC (driver returned)" if at_irq and xmits else "GEM / driver"), server)
    show("down: handed -> client kernel has it (above the window minimum)", down)
    show("client: answer -> next request", client)
