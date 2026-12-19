#!/usr/bin/env python3
# gap-pairs.py — send UDP datagrams in pairs, the second a set time after the first, and see whether the second is taken late by the
# receiver (left in the receive ring without an interrupt, ARM_NATIVE_BENCHMARK §1.7)
#
#   python3 gap-pairs.py send <ip> <port> <gaps_us,...> <pairs per gap> <spacing_us>
#       first of a pair from local port 40001, second from 40002 (not connected), payload "<gap> <index> <0|1>"; busy-waits between the two
#       (time.perf_counter_ns) and between pairs. Prints the actual gaps measured around the two sendto calls (median, p90 per gap)
#   python3 gap-pairs.py recv <port> <seconds>
#       on the server (Linux): receive with kernel timestamps (SO_TIMESTAMPNS) and print, per gap, how many seconds-of-pair arrived
#       and how many second datagrams came more than 1 ms after their first (late), with the delivered gaps
import socket, struct, sys, time, collections

def spin_until(t):
    while time.perf_counter_ns() < t:
        pass

if sys.argv[1] == "send":
    ip, port, gaps, n, spacing = sys.argv[2], int(sys.argv[3]), [int(g) for g in sys.argv[4].split(",")], int(sys.argv[5]), int(sys.argv[6])
    a = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); a.bind(("", 40001))
    b = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); b.bind(("", 40002))
    dst = (ip, port)
    def tx(sock, m):	# not connected: a receiver without a socket on the port (bare metal) answers ICMP port unreachable,
        try:		# which makes a connected UDP socket fail its next send
            sock.sendto(m, dst)
        except OSError:
            pass
    t = time.perf_counter_ns()
    for g in gaps:
        real = []
        for i in range(n):
            t += spacing * 1000
            spin_until(t)
            t0 = time.perf_counter_ns()
            tx(a, b"%d %d 0" % (g, i))
            t1 = time.perf_counter_ns()
            spin_until(t0 + g * 1000)
            tx(b, b"%d %d 1" % (g, i))
            real.append((time.perf_counter_ns() - t1) / 1000)
        real.sort()
        print("sent gap %d us: %d pairs, measured between the sends p50 %.1f p90 %.1f us" % (g, n, real[len(real) // 2], real[int(len(real) * .9)]))
        sys.stdout.flush()
else:
    port, secs = int(sys.argv[2]), float(sys.argv[3])
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8 << 20)
    s.setsockopt(socket.SOL_SOCKET, 35, 1)	# SO_TIMESTAMPNS
    s.bind(("", port)); s.settimeout(0.5)
    end = time.time() + secs
    first = {}; res = collections.defaultdict(list); got = collections.Counter()
    while time.time() < end:
        try:
            d, anc, _, _ = s.recvmsg(64, 64)
        except socket.timeout:
            continue
        ts = next((struct.unpack("qq", x[2][:16]) for x in anc if x[1] == 35), (0, 0))
        t = ts[0] * 1e9 + ts[1]
        g, i, w = (int(v) for v in d.split())
        got[g] += 1
        if w == 0:
            first[(g, i)] = t
        elif (g, i) in first:
            res[g].append((t - first.pop((g, i))) / 1000)
    for g in sorted(set(got) | set(res)):
        v = sorted(res[g])
        late = sum(1 for x in v if x > 1000)
        print("recv gap %d us: datagrams %d, pairs %d, late (> 1 ms) %d, delivered gap p50 %.1f p99 %.1f max %.1f us" % (
            g, got[g], len(v), late, v[len(v) // 2] if v else 0, v[int(len(v) * .99)] if v else 0, v[-1] if v else 0))
