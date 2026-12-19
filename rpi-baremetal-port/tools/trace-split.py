#!/usr/bin/env python3
# trace-split.py — split a trace of tools/native-txubr-mask.sh (step maskmid) at its trace_marker lines: writes <trace>.before
# (up to "txubr-mask") and <trace>.after (from "txubr-masked") for napitrace-summary.py / napisched-summary.py, and prints eth0
# interrupts and responses (net_dev_xmit, len >= 200) per 20 ms around the write.
#   python3 tools/trace-split.py napitrace-maskmid.txt
import re, sys

for path in sys.argv[1:]:
    lines = open(path, errors='replace').readlines()
    ts = lambda l: float(m.group(1)) if (m := re.search(r'\s(\d+\.\d+): ', l)) else None
    i0 = next(i for i, l in enumerate(lines) if 'txubr-mask\n' in l or l.rstrip().endswith('txubr-mask'))
    i1 = next(i for i, l in enumerate(lines) if 'txubr-masked' in l)
    t0, t1 = ts(lines[i0]), ts(lines[i1])
    head = [l for l in lines if l.startswith('#')]
    open(path + '.before', 'w').writelines(head + lines[:i0])
    open(path + '.after', 'w').writelines(head + lines[i1 + 1:])
    print(f'## {path}: devmem write between marks {(t1 - t0) * 1e3:.2f} ms long')
    bins = {}
    for l in lines:
        t = ts(l)
        if t is None:
            continue
        b = int((t - t0) // 0.02)
        c = bins.setdefault(b, [0, 0])
        if 'irq_handler_entry' in l and 'eth0' in l:
            c[0] += 1
        elif 'net_dev_xmit' in l and (m := re.search(r'len=(\d+)', l)) and int(m.group(1)) >= 200:
            c[1] += 1
    for b in sorted(bins):
        print(f'  {b * 20:+5d} ms  eth0 irq {bins[b][0]:5d}  responses {bins[b][1]:5d}')
