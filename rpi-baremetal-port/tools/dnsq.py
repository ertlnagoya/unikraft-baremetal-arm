#!/usr/bin/env python3
# dnsq.py — one DNS A query over UDP, without dig (pi5b has none): print the first A record, or the rcode
#
#   python3 dnsq.py <server> <name> [count]     with count, send that many queries and print the queries per second
import random, socket, struct, sys, time

server, name = sys.argv[1], sys.argv[2]
count = int(sys.argv[3]) if len(sys.argv) > 3 else 1
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.settimeout(2)
q = b"".join(bytes([len(p)]) + p.encode() for p in name.split(".")) + b"\0" + struct.pack(">HH", 1, 1)
t0, answer = time.time(), "timeout"
for _ in range(count):
    qid = random.randrange(65536)
    s.sendto(struct.pack(">HHHHHH", qid, 0x0100, 1, 0, 0, 0) + q, (server, 53))
    try:
        r, _ = s.recvfrom(512)
    except socket.timeout:
        answer = "timeout"
        continue
    rcode, an = r[3] & 15, struct.unpack(">H", r[6:8])[0]
    answer = "rcode=%d" % rcode
    if rcode == 0 and an:
        i = 12 + len(q)
        while i + 12 <= len(r):			# answer records: name (pointer), type, class, ttl, length, data
            i += 2 if r[i] & 0xc0 else r.index(b"\0", i) + 1 - i
            typ, _, _, ln = struct.unpack(">HHIH", r[i:i + 10])
            if typ == 1 and ln == 4:
                answer = socket.inet_ntoa(r[i + 10:i + 14])
                break
            i += 10 + ln
print(answer if count == 1 else "%s queries_per_s=%.0f" % (answer, count / (time.time() - t0)))
