#!/usr/bin/env python3
# napitrace-summary.py — summarise the traces of tools/native-napitrace.sh (one file per state)
#   python3 tools/napitrace-summary.py /tmp/native-napitrace/napitrace-*.txt
# For each trace: packets in and out, eth0 interrupts, NAPI polls of the RX and TX NAPI (macb has one of each) by work done,
# how often napi_complete_done returned true (the driver re-enables its interrupt) per NAPI, napi_watchdog timer expiries,
# swiotlb bounces, and what each interrupt led to (which NAPIs polled before the next interrupt).
import re, sys, collections

LINE = re.compile(r'^\s*(?P<task>.+?)-(?P<pid>\d+)\s+\[(?P<cpu>\d+)\]\s+\S+\s+(?P<ts>\d+\.\d+): (?P<ev>\w+): (?P<rest>.*)$')

def summarise(path):
    ev = []
    for l in open(path, errors='replace'):
        m = LINE.match(l)
        if m:
            ev.append((float(m['ts']), m['ev'], m['rest'], m['task']))
    if not ev:
        print(f'{path}: no events'); return
    dur = ev[-1][0] - ev[0][0]
    # RX NAPI: the napi_poll right after netif_receive_skb events
    napi_of = lambda r: re.search(r'napi struct (\S+)', r).group(1)
    seen_rx = False; rxnapi = collections.Counter()
    for t, e, r, _ in ev:
        if e == 'netif_receive_skb': seen_rx = True
        elif e == 'napi_poll':
            if seen_rx: rxnapi[napi_of(r)] += 1
            seen_rx = False
    rx = rxnapi.most_common(1)[0][0] if rxnapi else None
    name = lambda p: 'rx' if p == rx else 'tx'
    c = collections.Counter(); work = collections.defaultdict(collections.Counter)
    pending_ncd = None; follow = collections.Counter(); cur = None; ctx = collections.Counter()
    xmit_len = collections.Counter()
    for t, e, r, task in ev:
        if e == 'irq_handler_entry' and 'eth0' in r:
            c['irq'] += 1
            if cur is not None: follow[tuple(sorted(cur))] += 1
            cur = set()
        elif e == 'napi_poll':
            p = name(napi_of(r)); w = int(re.search(r'work (\d+)', r).group(1))
            c['poll_' + p] += 1; work[p][min(w, 3)] += 1
            ctx[(p, 'ksoftirqd' if task.startswith('ksoftirqd') else 'other')] += 1
            if pending_ncd is not None:
                c[f'ncd_{p}_{"irq_on" if pending_ncd else "deferred"}'] += 1
                pending_ncd = None
            if cur is not None: cur.add(p)
        elif e == 'ncdr':
            pending_ncd = int(re.search(r'ret=(\S+)', r).group(1), 16) & 1
        elif e == 'hrtimer_expire_entry' and 'napi_watchdog' in r:
            c['napi_watchdog'] += 1
        elif e == 'net_dev_xmit':
            c['xmit'] += 1; xmit_len[int(re.search(r'len=(\d+)', r).group(1)) // 100 * 100] += 1
        elif e == 'netif_receive_skb':
            c['rx_pkt'] += 1
        elif e == 'swiotlb_bounced':
            c['swiotlb'] += 1
    if cur is not None: follow[tuple(sorted(cur))] += 1
    resp = sum(v for k, v in xmit_len.items() if k >= 200) or 1
    print(f'## {path}: {dur*1e3:.1f} ms, {len(ev)} events, responses (xmit len>=200) {resp}, per response:')
    for k in ['rx_pkt', 'xmit', 'irq', 'poll_rx', 'poll_tx', 'napi_watchdog', 'ncd_rx_irq_on', 'ncd_rx_deferred',
              'ncd_tx_irq_on', 'ncd_tx_deferred', 'swiotlb']:
        print(f'  {k:18s} {c[k]/resp:7.3f}  ({c[k]})')
    for p in ('rx', 'tx'):
        tot = sum(work[p].values()) or 1
        print(f'  {p} polls by work done: ' + ', '.join(f'{"3+" if w == 3 else w}: {work[p][w]*100/tot:.0f}%' for w in range(4)))
    print('  polls by context: ' + ', '.join(f'{p}/{x}: {v}' for (p, x), v in sorted(ctx.items())))
    tot = sum(follow.values()) or 1
    print('  NAPIs polled between one interrupt and the next: ' + ', '.join(f'{"+".join(k) or "none"}: {v*100/tot:.0f}%' for k, v in follow.most_common()))
    print('  xmit lengths (100-byte bins): ' + ', '.join(f'{k}: {v}' for k, v in sorted(xmit_len.items())))

for f in sys.argv[1:]:
    summarise(f)
