#!/usr/bin/env python3
# capture-groups.py — from a capture of memcached-client.sh (CAPTURE=1, /tmp/mc-capture.out on the client), in the 8-connection phase:
# how many answers reach the client together (kernel timestamps within 2 or 5 us of each other: one receive interrupt of the client),
# how requests leave it, and how many of the 8 connections wait for an answer when one arrives (ARM_NATIVE_BENCHMARK §1.7)
#   python3 capture-groups.py <capture file>
import sys, collections
ev=[l.split() for l in open(sys.argv[1]) if l.strip()]
ev=[(float(t),d,p) for t,d,p in ev]
# c8 window: ports seen; the 8 c8 ports are the last 8 distinct ports to appear
first={}
for t,d,p in ev: first.setdefault(p,t)
ports=sorted(first,key=first.get)[-8:]
a=max(first[p] for p in ports)+0.5
b=max(t for t,d,p in ev if p in ports)-0.5
w=[e for e in ev if a<=e[0]<=b and e[2] in ports]
def clusters(ts,gap):
    out=[];cur=[ts[0]]
    for x in ts[1:]:
        if x-cur[-1]<=gap: cur.append(x)
        else: out.append(cur);cur=[x]
    out.append(cur);return out
for d in "io":
    ts=[t for t,dd,p in w if dd==d]
    for gap in (2e-6,5e-6):
        c=clusters(ts,gap); n=collections.Counter(min(len(x),8) for x in c)
        print("%s gap<=%gus: frames=%d groups=%d mean_size=%.2f sizes=%s"%("answers in" if d=="i" else "requests out",gap*1e6,len(ts),len(c),len(ts)/len(c),dict(sorted(n.items()))))
# in-flight at server: how many of the 8 connections have an outstanding request when an answer arrives
last={};out=0;hist=collections.Counter()
for t,d,p in w:
    if d=="o": last[p]=t
    else:
        hist[sum(1 for q in last.values() if q is not None)]+=1
        last[p]=None
print("outstanding requests (incl. this one) when an answer arrives:",dict(sorted(hist.items())))
print("window %.2f s, answers/s %.0f"%(b-a,len([1 for e in w if e[1]=='i'])/(b-a)))
# for the answers that arrive together (gap <= 5 us): when were their requests sent? spread = last request - first request,
# last->answer = first answer of the group - last of those requests (server + network for the latest request), first->answer likewise
# for the earliest. If the server answered each request on its own, last->answer would stay near the 1-connection round trip and the
# spread would show in the answers too (2026-11-05: the client's own moderation lowered, rx-usecs 1)
req={};grp=[];cur=[];prev=None
for t,d,p in w:
    if d=="o": req[p]=t; continue
    if prev is not None and t-prev>5e-6 and cur: grp.append(cur); cur=[]
    if p in req: cur.append((t,req.pop(p)))
    prev=t
if cur: grp.append(cur)
def pct(v,q): v=sorted(v); return v[min(len(v)-1,int(q*len(v)))]
for k in (1,2,4,8):
    g=[x for x in grp if (len(x)==k if k<8 else len(x)>=8)]
    if not g: continue
    sp=[(max(r for _,r in x)-min(r for _,r in x))*1e6 for x in g]
    la=[(x[0][0]-max(r for _,r in x))*1e6 for x in g]
    fa=[(x[0][0]-min(r for _,r in x))*1e6 for x in g]
    print("groups of %s%d: n=%d request spread us p50=%.1f p90=%.1f | last request->first answer us p50=%.1f p10=%.1f p90=%.1f | first request->first answer us p50=%.1f p90=%.1f"%(
        "" if k<8 else ">=",k,len(g),pct(sp,.5),pct(sp,.9),pct(la,.5),pct(la,.1),pct(la,.9),pct(fa,.5),pct(fa,.9)))
