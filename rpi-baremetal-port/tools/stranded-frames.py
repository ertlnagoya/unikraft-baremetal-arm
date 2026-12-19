#!/usr/bin/env python3
# stranded-frames.py — from two captures of the same TCP traffic (the client's and the Pi's, in the line format of the AF_PACKET capture
# in tools/rx0-close.sh, ports given to it as a comma list), find the frames the client sent twice more than 50 ms apart (retransmissions),
# how often the Pi saw each and what the Pi did around it, and which frames the client sent just before the first copy
# (ARM_NATIVE_BENCHMARK §1.7). Looks at the first 9 s after the first frame of port 8404 (native HAProxy's 1-connection test).
#   python3 stranded-frames.py <client capture> <pi capture>
import sys, collections, bisect
def load(f):
    r=[]
    for l in open(f):
        p=l.split()
        if len(p)<7: continue
        t=float(p[0]); sp,dp=p[2].split(">")
        r.append((t,p[1],int(sp),int(dp),p[3],int(p[4][4:]),int(p[5][4:]),int(p[6][4:])))
    return r
cl=load(sys.argv[1]); pi=load(sys.argv[2])
# first 9 s of client capture after the first 8404 frame = c1 phase roughly
t0=min(x[0] for x in cl if 8404 in (x[2],x[3]))
def key(x): return (x[2],x[3],x[5],x[4],x[7])
seen={}; dups=[]
for x in cl:
    if x[0]>t0+9: break
    if x[3]==9000 and x[2]>30000 and False: pass
    k=key(x)
    if (x[7]>0 or "F" in x[4] or "S" in x[4]) and k in seen and x[0]-seen[k][0]>0.05:
        dups.append((seen[k],x))
    seen.setdefault(k,x)
print("retransmissions seen on the client in the c1 phase:",len(dups))
c=collections.Counter(("client->pi" if d[1][3] in (8404,) or d[1][2]==9000 else "pi->client", "port9000" if 9000 in (d[1][2],d[1][3]) else "port8404", d[1][4], d[1][7]>0) for d in dups)
for k,v in c.most_common(): print(" ",k,v)
pik=collections.defaultdict(list)
for x in pi: pik[key(x)].append(x[0])
for a,b in dups[:6]:
    k=key(a)
    print("dup %s>%s %s seq=%d len=%d: client sent at +0 and +%.1f ms; the pi saw it %d time(s), gaps %s"%(a[2],a[3],a[4],a[5],a[7],(b[0]-a[0])*1e3,len(pik[k]),["%.1f"%((t-pik[k][0])*1e3) for t in pik[k]]))
    # what else did the pi see on that connection around then
    conn={a[2],a[3]}
    ev=[x for x in pi if {x[2],x[3]}==conn and pik[k] and abs(x[0]-pik[k][0])<0.25]
    for x in ev[:14]: print("     pi %+8.3f ms %s %d>%d %s seq=%d len=%d"%((x[0]-pik[k][0])*1e3,x[1],x[2],x[3],x[4],x[5],x[7]))

print()
outs=[x for x in cl if x[1]=="out"]
ts=[x[0] for x in outs]
pat=collections.Counter(); gaps=[]
for n,(a,b) in enumerate(dups):
    i=bisect.bisect_left(ts,a[0])
    prev=outs[max(0,i-3):i]
    g=(a[0]-prev[-1][0])*1e6 if prev else -1
    gaps.append(g)
    pat[tuple(("9000" if 9000 in (x[2],x[3]) else "8404")+":"+x[4]+("+d" if x[7] else "") for x in prev[-2:])+("->LEFT "+("9000" if 9000 in (a[2],a[3]) else "8404")+":"+a[4],)]+=1
    if n<5:
        print("left-behind %d>%d %s len=%d"%(a[2],a[3],a[4],a[7]))
        for x in outs[max(0,i-4):i+1]+[y for y in cl if y[1]=="in" and a[0]-300e-6<y[0]<a[0]+5e-6][:6]:
            print("   %+8.1f us %s %d>%d %s len=%d"%((x[0]-a[0])*1e6,x[1],x[2],x[3],x[4],x[7]))
print("pattern of the 2 frames the client sent before the left-behind one:")
for k,v in pat.most_common(): print("  ",v,k)
gaps.sort(); print("gap from the previous frame the client sent to the left-behind one (us): min %.1f median %.1f max %.1f"%(gaps[0],gaps[len(gaps)//2],gaps[-1]))
