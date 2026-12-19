#!/usr/bin/env python3
# trace-analyze.py — read the rp1gem.c per-frame trace of a memcached run (trace-run.sh) and say where a request's time goes on the server
# (ARM_NATIVE_BENCHMARK §1.7)
#   python3 trace-analyze.py <dir with trace.bin>
# Kinds (rp1gem.c): 1 RX interrupt (detail: 1 head descriptor visible, 2+ became visible after (detail-2)*100 ns, 0 not within 5 us),
# 2 other interrupt (TX), 3 RX frame with TCP payload (peer port), 4 other RX frame, 5 TX frame with TCP payload, 6 other TX frame,
# 7 RX interrupt re-enabled (ring empty), 8 TX re-kick, 9 kicker found an RX frame (detail 1: with the RX interrupt open)
# Phases: the 1-connection phase is where one port carries the requests, the 8-connection phase where 8 ports do; the middle of each is used.
import sys, struct, collections

d = sys.argv[1]
raw = open(d + "/trace.bin", "rb").read()
ev = []
hi, prev = 0, None
for t, port, kind, x in struct.iter_unpack("<IHBB", raw):
    if prev is not None and t < prev:
        hi += 1 << 32
    prev = t
    ev.append((hi + t, port, kind, x))
print("events %d, %.2f s" % (len(ev), (ev[-1][0] - ev[0][0]) / 1e9))

# phases from RX data frames per 100 ms: number of distinct ports
slots = collections.defaultdict(set)
for t, p, k, x in ev:
    if k == 3:
        slots[t // 100_000_000].add(p)
def phase(nports):
    s = sorted(k for k, v in slots.items() if len(v) == nports)
    if not s:
        return None
    # longest run of consecutive slots
    best, cur = [], [s[0]]
    for a in s[1:]:
        if a == cur[-1] + 1:
            cur.append(a)
        else:
            best = max(best, cur, key=len); cur = [a]
    best = max(best, cur, key=len)
    if len(best) < 5:
        return None
    return ((best[0] + 1) * 100_000_000, best[-1] * 100_000_000)  # drop the edge slots

def pct(v, q):
    v = sorted(v)
    return v[min(len(v) - 1, int(q * len(v)))] if v else float("nan")

def show(name, v, unit="us", scale=1e-3):
    if not v:
        print("  %s: none" % name); return
    print("  %s: n=%d mean %.1f p10 %.1f p50 %.1f p90 %.1f p99 %.1f %s" % (name, len(v), sum(v) / len(v) * scale,
          pct(v, .1) * scale, pct(v, .5) * scale, pct(v, .9) * scale, pct(v, .99) * scale, unit))

for nports, label in ((1, "1 connection"), (8, "8 connections")):
    w = phase(nports)
    if not w:
        print("%s: phase not found" % label); continue
    a, b = w
    e = [x for x in ev if a <= x[0] <= b]
    secs = (b - a) / 1e9
    kinds = collections.Counter(k for _, _, k, _ in e)
    print("== %s: %.1f s, requests %d (%.0f/s), RX interrupts %d, re-enables %d, TX re-kicks %d, other interrupts %d, kicker finds %d" % (
        label, secs, kinds[3], kinds[3] / secs, kinds[1], kinds[7], kinds[8], kinds[2], kinds[9]))
    # per request: RX interrupt (the latest before it) -> RX frame -> TX answer (same port, next) -> next other interrupt (TX done)
    last_irq = None; pend = {}; irq2rx = []; rx2tx = []; tx2done = []; irq2tx = []; open_tx = []
    batch = 0; batches = []
    for t, p, k, x in e:
        if k == 1:
            last_irq = t
            if batch: batches.append(batch)
            batch = 0
        elif k == 3:
            if last_irq is not None:
                irq2rx.append(t - last_irq)
            pend[p] = (t, last_irq)
            batch += 1
        elif k == 5 and p in pend:
            r, irq = pend.pop(p)
            rx2tx.append(t - r)
            if irq is not None:
                irq2tx.append(t - irq)
            open_tx.append(t)
        elif k == 2 and open_tx:
            for s in open_tx:
                tx2done.append(t - s)
            open_tx = []
    show("RX interrupt -> RX frame taken", irq2rx)
    show("RX frame taken -> answer handed to the GEM", rx2tx)
    show("RX interrupt -> answer handed to the GEM", irq2tx)
    show("answer handed -> next TX interrupt", tx2done)
    print("  requests taken per RX interrupt: mean %.2f, %s" % (sum(batches) / max(1, len(batches)),
          dict(sorted(collections.Counter(min(x, 8) for x in batches).items()))))
    # cycle per connection: time between successive requests on the same port (= one round trip seen from the server)
    lastp = {}; cyc = []
    for t, p, k, x in e:
        if k == 3:
            if p in lastp:
                cyc.append(t - lastp[p])
            lastp[p] = t
    show("request -> next request on the same connection (server side)", cyc)
    if nports == 8:
        # rounds: answers handed to the GEM within 5 us of each other; for each round, when were its requests taken?
        rx_t = {}; groups = []; cur = []; lt = None
        for t, p, k, x in e:
            if k == 3:
                rx_t[p] = t
            elif k == 5 and p in rx_t:
                if lt is not None and t - lt > 5000 and cur:
                    groups.append(cur); cur = []
                cur.append((t, rx_t.pop(p))); lt = t
        if cur: groups.append(cur)
        sz = collections.Counter(min(len(g), 8) for g in groups)
        print("  answers handed to the GEM together (<= 5 us apart): mean %.2f, %s" % (sum(len(g) for g in groups) / len(groups), dict(sorted(sz.items()))))
        # requests taken together (<= 5 us apart)
        ts = [t for t, p, k, x in e if k == 3]; gr = []; c = 1
        for i in range(1, len(ts)):
            if ts[i] - ts[i - 1] <= 5000: c += 1
            else: gr.append(c); c = 1
        gr.append(c)
        print("  requests taken from the ring together (<= 5 us apart): mean %.2f, %s" % (sum(gr) / len(gr), dict(sorted(collections.Counter(min(x, 8) for x in gr).items()))))
        g8 = [g for g in groups if len(g) >= 8]
        if g8:
            show("groups of 8 answers: spread of their requests taken (last - first)", [max(r for _, r in g) - min(r for _, r in g) for g in g8])
            show("groups of 8 answers: latest request taken -> first answer handed", [g[0][0] - max(r for _, r in g) for g in g8])
    # each answer handed to the GEM -> the first TX interrupt at which the last frame handed is sent (an upper bound for when this
    # answer left the GEM; a TX stall that waits for a re-kick shows up here), and TX re-kicks per answer
    wait = []; pend = []
    for t, p, k, x in e:
        if k == 5:
            pend.append(t)
        elif k == 2 and x == 1 and pend:
            wait.extend(t - s for s in pend); pend = []
    show("answer handed -> TX interrupt with everything handed sent", wait)
    tx = collections.Counter(x for t, p, k, x in e if k == 2)
    print("  other (TX) interrupts: last frame handed already sent %d, not yet sent %d, none handed %d" % (tx[1], tx[2], tx[3]))
    rc = collections.Counter(0 if x == 0 else (1 if x == 1 else 2) for t, p, k, x in e if k == 1)
    late = [(x - 2) * 100 for t, p, k, x in e if k == 1 and x >= 2]
    print("  RX interrupt: head descriptor visible %d, became visible later %d (wait p50 %s ns, max %s ns), not within 5 us %d" % (
        rc[1], rc[2], pct(late, .5) if late else "-", max(late) if late else "-", rc[0]))
