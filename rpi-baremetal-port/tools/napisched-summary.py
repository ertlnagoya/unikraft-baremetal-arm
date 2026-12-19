#!/usr/bin/env python3
# napisched-summary.py — read the traces of tools/native-napitrace2.sh: what each eth0 interrupt and each napi_watchdog timer
# tried to schedule (napi_schedule_prep on the RX or TX NAPI, and whether that NAPI was already scheduled: return 0 means it
# was, which marks it MISSED and makes it be polled again), and what came before each TX poll that found no work.
#   python3 tools/napisched-summary.py /tmp/native-napitrace2/napitrace-*.txt
import re, sys, collections

LINE = re.compile(r'^\s*(?P<task>.+?)-(?P<pid>\d+)\s+\[(?P<cpu>\d+)\]\s+\S+\s+(?P<ts>\d+\.\d+): (?P<ev>\w+): (?P<rest>.*)$')

def summarise(path):
    ev = [(float(m['ts']), m['ev'], m['rest']) for m in map(LINE.match, open(path, errors='replace')) if m]
    if not ev:
        print(f'{path}: no events'); return
    ptr = lambda r: re.search(r'napi=(0x[0-9a-f]+)', r).group(1)
    tx = {ptr(r) for _, e, r in ev if e == 'txp'}; rx = {ptr(r) for _, e, r in ev if e == 'rxp'}
    name = lambda p: 'tx' if p in tx else 'rx' if p in rx else 'other'
    ctx = None            # 'irq' inside an eth0 handler, 'timer' inside napi_watchdog's hrtimer, else None
    cur = []              # NAPI schedules tried in the current context: (name, ret)
    pend = None           # name of the NAPI of the last nsp, waiting for its return
    per_ctx = collections.Counter(); tries = collections.Counter()
    last_tx_sched = None  # what last tried to schedule the TX NAPI (context, ret) before a TX poll
    tx_empty_before = collections.Counter(); tx_work_before = collections.Counter()
    resp = sum(1 for _, e, r in ev if e == 'net_dev_xmit' and int(re.search(r'len=(\d+)', r).group(1)) >= 200) or 1
    txwork = None; irqn = None
    for t, e, r in ev:
        if e == 'irq_handler_entry' and 'eth0' in r:
            ctx, cur, irqn = 'irq', [], re.search(r'irq=(\d+)', r).group(1)
        elif e == 'hrtimer_expire_entry' and 'napi_watchdog' in r:
            ctx, cur = 'timer', []
        elif e == 'irq_handler_exit' and ctx is not None and (ctx == 'timer' or f'irq={irqn} ' in r + ' '):
            per_ctx[(ctx, tuple(cur))] += 1; ctx = None
        elif e == 'nsp':
            pend = name(ptr(r))
        elif e == 'nspr' and pend is not None:
            ret = int(re.search(r'ret=(0x[0-9a-f]+)', r).group(1), 16) & 1
            where = ctx or 'softirq/task'
            tries[(where, pend, ret)] += 1
            if ctx: cur.append(f'{pend}{"" if ret else "(already)"}')
            if pend == 'tx': last_tx_sched = (where, ret)
            pend = None
        elif e == 'napi_poll' and re.search(r'work (\d+)', r) and txwork is not None:
            w = int(re.search(r'work (\d+)', r).group(1))
            (tx_empty_before if w == 0 else tx_work_before)[last_tx_sched] += 1
            txwork = None
        elif e == 'txp':
            txwork = True
        elif e == 'txr':
            tries[('tx poll', 'macb_tx_restart', 1)] += 1
    if ctx: per_ctx[(ctx, tuple(cur))] += 1
    print(f'## {path}: responses {resp}; TX NAPI {",".join(tx)}, RX NAPI {",".join(rx)}')
    print('  napi_schedule_prep per response (where, NAPI, 1 = newly scheduled / 0 = already scheduled, so MISSED):')
    for k, v in sorted(tries.items()):
        print(f'    {k[0]:13s} {k[1]} {k[2]}: {v/resp:.3f} ({v})')
    tot = sum(per_ctx.values()) or 1
    print('  what each eth0 interrupt / napi_watchdog tried to schedule (share of that kind):')
    for kind in ('irq', 'timer'):
        n = sum(v for (c, _), v in per_ctx.items() if c == kind) or 1
        for (c, s), v in per_ctx.most_common():
            if c == kind and v * 100 / n >= 1:
                print(f'    {kind:5s} {"+".join(s) or "nothing"}: {v*100/n:.0f}% ({v})')
    print('  last napi_schedule_prep on the TX NAPI before a TX poll (where, ret):')
    print('    before polls with no work: ' + ', '.join(f'{k}: {v}' for k, v in tx_empty_before.most_common()))
    print('    before polls with work:    ' + ', '.join(f'{k}: {v}' for k, v in tx_work_before.most_common()))

for f in sys.argv[1:]:
    summarise(f)
