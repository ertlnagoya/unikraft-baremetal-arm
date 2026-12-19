# pi-conncap.py — on the Pi (root): print the TCP packets of the first connections from a guest to the backend (port 9000) on eth0
#
#   ssh <pi> sudo taskset -c 3 python3 - <guest IP> [connections=3] [skip=2000] < pi-conncap.py
#
# Skips the first <skip> new source ports, then prints every packet of the next <connections> ports: time (us), direction, flags,
# sequence and acknowledgement numbers, data length. macvtap frames pass eth0, so they are seen here. Reads only.
import socket, struct, sys, time
guest = sys.argv[1]
want = int(sys.argv[2]) if len(sys.argv) > 2 else 3
skip = int(sys.argv[3]) if len(sys.argv) > 3 else 2000
s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(3))
s.bind(("eth0", 0))
s.settimeout(1)
seen, keep, first, out = set(), [], [], []
end = time.time() + 60
while time.time() < end:
    try:
        p = s.recv(128)
    except socket.timeout:
        continue
    if len(p) < 54 or p[12:14] != b"\x08\x00" or p[23] != 6:
        continue
    ihl = (p[14] & 15) * 4
    src, dst = socket.inet_ntoa(p[26:30]), socket.inet_ntoa(p[30:34])
    t = 14 + ihl
    sp, dp, seq, ack, off, fl = struct.unpack("!HHIIBB", p[t:t + 14])
    if src == guest and dp == 9000:
        port, d = sp, "guest->client"
    elif dst == guest and sp == 9000:
        port, d = dp, "client->guest"
    else:
        continue
    if port not in seen:
        if not seen:
            first.append(port)
        seen.add(port)
        if skip < len(seen) <= skip + want:
            keep.append(port)
        elif len(seen) > skip + want + 3:
            break
    if port in keep:
        n = struct.unpack("!H", p[16:18])[0] - ihl - (off >> 4) * 4
        f = "+".join(x for b, x in ((2, "SYN"), (16, "ACK"), (8, "PSH"), (1, "FIN"), (4, "RST")) if fl & b)
        out.append((time.time(), port, d, f, seq, ack, n))
print("first port seen %s, %d ports" % (first, len(seen)))
for k in keep:
    v = [x for x in out if x[1] == k]
    print("port %d" % k)
    for x in v:
        print("  %6.0f us  %s  %-11s seq=%u ack=%u len=%d" % ((x[0] - v[0][0]) * 1e6, x[2], x[3], x[4], x[5], x[6]))
