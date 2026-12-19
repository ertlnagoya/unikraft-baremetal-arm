#!/usr/bin/env python3
# apps-3way-compare.py — does a new amp-pin record of apps-3way.sh reproduce an earlier one?
#
#   python3 apps-3way-compare.py <earlier record> <new record> [<sqlite-bm record>]
#
# The limits were fixed before the first use (2026-12-19). Relative difference of the means of the rounds:
#   native after the transmit, KVM, bare metal, and the ratios of the last two to native after the transmit: 5%
#   native right after a boot (the low state, which varies): 10%
#   SQLite against the means of 2026-10-31 (native 19.895 s, KVM 19.756 s, bare metal 19.525 s): 1%, 2%, 1%
# and the order of bare metal and native must be the same, unless both ratios are within 5% of 1.
# Prints every row, outside the limits or not, and the number of rounds behind each mean. Exit 1 if a row is outside
# or missing.
import os, re, subprocess, sys
from pathlib import Path

ROWS = [("net", "c1 req/s"), ("net", "c8 req/s"), ("net", "close req/s"),
        ("nginx", "c1 req/s"), ("nginx", "c8 req/s"), ("nginx", "close req/s"),
        ("redis", "c1 GET req/s"), ("redis", "c8 GET req/s"), ("redis", "c8 P16 GET req/s"),
        ("memcached", "c1 get req/s"), ("memcached", "c8 get req/s"),
        ("lighttpd", "c1 req/s"), ("lighttpd", "c8 req/s"), ("lighttpd", "close req/s"),
        ("haproxy", "c1 req/s"), ("haproxy", "c8 req/s"), ("dnsmasq", "queries/s (one at a time)")]
ENVS = ["native-cold", "native-warm", "kvm-warm", "baremetal"]
LIMIT = {"native-cold": 10, "native-warm": 5, "kvm-warm": 5, "baremetal": 5}
SQLITE = {"native": (19.895, 1), "kvm": (19.756, 2), "baremetal": (19.525, 1)}


def read(path, envs):
    """The means of apps-3way-summary.py: {(app, metric, env): (mean, lowest, highest, rounds)}"""
    out = subprocess.run([sys.executable, str(Path(__file__).with_name("apps-3way-summary.py")), path], check=True, text=True,
                         capture_output=True, env=dict(os.environ, ENVS=",".join(envs))).stdout
    vals, app = {}, None
    for l in out.splitlines():
        if l.startswith("## "):
            app = l[3:].strip()
        c = [x.strip() for x in l.strip("|").split("|")]
        if not l.startswith("|") or c[0] in ("metric", "---"):
            continue
        for e, v in zip(envs, c[1:]):
            m = re.match(r"([\d.]+)(?: \(([\d.]+)–([\d.]+), n=(\d+)\))?$", v)
            if m:
                x = float(m.group(1))
                vals[(app, c[0], e)] = (x, float(m.group(2) or x), float(m.group(3) or x), int(m.group(4) or 1))
    return vals


old, new = read(sys.argv[1], ENVS), read(sys.argv[2], ENVS)
bad = n = 0


def judge(d, limit):
    global bad, n
    n += 1
    if abs(d) > limit:
        bad += 1
        return "%+.1f%% **outside**" % d
    return "%+.1f%%" % d


print("| App, test | " + " | ".join(ENVS) + " | KVM / native-warm | Bare metal / native-warm |")
print("|---|" + "---|" * 6)
for app, metric in ROWS:
    cells, r = [], {}
    for e in ENVS:
        a, b = old.get((app, metric, e)), new.get((app, metric, e))
        if not a or not b:
            bad += 1
            cells.append("**missing**")
            continue
        r[e] = (a[0], b[0])
        cells.append("%g → %g (%g–%g, n=%d), %s" % (a[0], b[0], b[1], b[2], b[3], judge((b[0] / a[0] - 1) * 100, LIMIT[e])))
    for e in ("kvm-warm", "baremetal"):
        if e not in r or "native-warm" not in r:
            cells.append("**missing**")
            continue
        q = [r[e][i] / r["native-warm"][i] for i in (0, 1)]
        t = "%.3f → %.3f, %s" % (q[0], q[1], judge((q[1] / q[0] - 1) * 100, 5))
        if (q[0] - 1) * (q[1] - 1) < 0 and max(abs(q[0] - 1), abs(q[1] - 1)) > 0.05:
            bad += 1
            t += " **order changed**"
        cells.append(t)
    print("| %s, %s | %s |" % (app, metric, " | ".join(cells)))
if len(sys.argv) > 3:
    s = read(sys.argv[3], list(SQLITE))
    print("\n| SQLite speedtest1 size 400 (s) | 2026-10-31 | new (lowest–highest, rounds) | difference |\n|---|---|---|---|")
    for e, (ref, limit) in SQLITE.items():
        v = s.get(("sqlite", "speedtest1 s", e))
        if not v:
            bad += 1
            print("| %s | %s | **missing** | |" % (e, ref))
            continue
        print("| %s | %g | %g (%g–%g, n=%d) | %s |" % (e, ref, v[0], v[1], v[2], v[3], judge((v[0] / ref - 1) * 100, limit)))
print("\n%d comparisons, %d outside the limits or missing" % (n, bad))
sys.exit(1 if bad else 0)
