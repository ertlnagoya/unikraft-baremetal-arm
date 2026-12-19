#!/usr/bin/env python3
# client-irq.py — where the client's receive waits (ARM_NATIVE_BENCHMARK §1.7): put the client's ftrace of the 1-connection phase
# (/tmp/mc-cftrace.txt: eth0 interrupt entry/exit, NAPI polls, frames entering the stack, sends) next to the per-request times of the C
# client (/tmp/mc-dump-c1.txt: write, TX software stamp, request on the wire, answer off the wire, RX software stamp, read returned, all
# CLOCK_REALTIME ns; the trace clock is tai, the same as CLOCK_REALTIME on these Pis). Both come from memcached-client.sh with
# HWTS=1 CLOAD=1 CFTRACE=1. ftrace prints microseconds, so trace times are +-0.5 us.
#   python3 client-irq.py <dir with mc-dump-c1.txt and mc-cftrace.txt>
import sys, re, bisect, collections

d = sys.argv[1]
reqs = [tuple(map(int, l.split())) for l in open(d + "/mc-dump-c1.txt") if l.strip()]
ev = collections.defaultdict(list)	# kind -> [(t ns, detail)]
pat = re.compile(r"\[(\d+)\].*?\s(\d+)\.(\d+): (\w+): (.*)")
for l in open(d + "/mc-cftrace.txt"):
    m = pat.search(l)
    if not m:
        continue
    cpu, s, us, kind, rest = m.groups()
    t = int(s) * 10**9 + int(us.ljust(6, "0")[:6]) * 1000
    if kind == "napi_poll":
        n = re.search(r"napi struct (\S+) .*work (\d+)", rest)
        ev[kind].append((t, (n.group(1), int(n.group(2))) if n else None))
    else:
        ev[kind].append((t, rest))
for k in ev:
    ev[k].sort()
# the trace clock (tai) and CLOCK_REALTIME may differ (by the kernel's TAI offset): take the offset from the sends, since the TX software
# stamp is taken inside the driver's transmit and net_dev_xmit follows it within a microsecond or two
xs = [e[0] for e in ev["net_dev_xmit"]]
# every (send - TX software stamp) within 2 s, in 1-us bins: the most common bin is the offset (the other sends are other requests)
h = collections.Counter()
for r in reqs[len(reqs) // 3:len(reqs) // 3 + 3000]:
    i = bisect.bisect_left(xs, r[1] - 2 * 10**9)
    while i < len(xs) and xs[i] < r[1] + 2 * 10**9:
        h[(xs[i] - r[1]) // 1000] += 1
        i += 1
mode = h.most_common(1)[0][0] * 1000
dd = []
for r in reqs:
    i = bisect.bisect_left(xs, r[1] + mode - 3000)
    if i < len(xs) and xs[i] <= r[1] + mode + 3000:
        dd.append(xs[i] - r[1])
dd.sort()
off = dd[len(dd) // 2]
print("trace clock - CLOCK_REALTIME: %.6f s (net_dev_xmit - TX software stamp: median of %d within 3 us of the most common; p10-p90 %.1f us)" % (
    off / 1e9, len(dd), (dd[len(dd) * 9 // 10] - dd[len(dd) // 10]) / 1e3))
for k in ev:
    ev[k] = [(t - off, x) for t, x in ev[k]]
T = {k: [e[0] for e in v] for k, v in ev.items()}
print("requests %d; trace: %s" % (len(reqs), ", ".join("%s %d" % (k, len(v)) for k, v in sorted(ev.items()))))
napis = collections.Counter(e[1][0] for e in ev["napi_poll"] if e[1])
print("NAPI instances (polls): %s" % ", ".join("%s %d" % kv for kv in napis.most_common()))

def nxt(kind, t):
    a = T.get(kind, [])
    i = bisect.bisect_left(a, t)
    return a[i] if i < len(a) else None
def prv(kind, t):
    a = T.get(kind, [])
    i = bisect.bisect_right(a, t) - 1
    return a[i] if i >= 0 else None
def between(kind, a, b):
    x = T.get(kind, [])
    return x[bisect.bisect_left(x, a):bisect.bisect_right(x, b)]

rows = collections.defaultdict(list)
busy = 0
n = 0
lo, hi = len(reqs) // 5, len(reqs) * 4 // 5	# the middle 60%
for u0, txsw, txhw, rxhw, rxsw, u1 in reqs[lo:hi]:
    ie = nxt("irq_handler_entry", rxhw - 500)	# the interrupt that brought the answer (0.5 us for the trace's resolution)
    g = nxt("napi_gro_receive_entry", ie)	# the answer entering the stack (after the interrupt that brought it)
    if ie is None or g is None or ie > rxsw + 500:
        continue
    n += 1
    tx_irqs = between("irq_handler_entry", txhw - 500, rxhw - 500)	# interrupts after the request left (its TX completion) and before the answer
    rows["request on the wire -> first interrupt after it (TX completion)"].append((tx_irqs[0] - txhw) if tx_irqs else None)
    rows["interrupts between the request on the wire and the answer"].append(len(tx_irqs) * 1000)
    rows["answer off the wire -> interrupt entry"].append(ie - rxhw)
    rows["interrupt entry -> answer enters the stack (napi_gro_receive)"].append(g - ie)
    rows["answer enters the stack -> RX software stamp"].append(rxsw - g)
    p = between("napi_poll", g, rxsw + 500)
    rows["NAPI polls from the answer entering the stack to its RX stamp"].append(len(p) * 1000)
    # was the client still handling the TX completion (an interrupt or a NAPI poll since it) when the answer came off the wire?
    if tx_irqs:
        polls = between("napi_poll", tx_irqs[-1], rxhw)
        rows["last TX interrupt entry -> answer off the wire"].append(rxhw - tx_irqs[-1])
        rows["NAPI polls between the TX interrupt and the answer"].append(len(polls) * 1000)
        last_poll = prv("napi_poll", rxhw)
        rows["last NAPI poll before the answer -> answer off the wire"].append(rxhw - last_poll if last_poll else None)

def pct(v, q):
    v = sorted(x for x in v if x is not None)
    return v[min(len(v) - 1, int(q * len(v)))] if v else float("nan")
print("requests matched: %d (middle 60%%)" % n)
for k, v in rows.items():
    w = [x for x in v if x is not None]
    print("  %-66s n=%d p10 %.1f p50 %.1f p90 %.1f us" % (k, len(w), pct(w, .1) / 1e3, pct(w, .5) / 1e3, pct(w, .9) / 1e3))
