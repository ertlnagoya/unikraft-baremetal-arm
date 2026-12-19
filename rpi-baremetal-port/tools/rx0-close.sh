#!/usr/bin/env bash
# rx0-close.sh — which frame is left behind when the RP1 Ethernet's receive interrupt moderation is 0 (ARM_NATIVE_BENCHMARK §1.7)?
# With rx-usecs 0 on the Pi, tests that open and close a connection per request stall about 200 ms now and then; keep-alive memcached
# does not. Here a small python server on the Pi (core 1, the eth0 interrupt also on core 1) answers one line per connection and closes,
# the client (CLIENT_HOST) connects, sends, reads, closes in a loop, and both sides capture the frames of port 5555 with an AF_PACKET
# socket (kernel timestamps; no tcpdump on either Pi). For every connection that took longer than 20 ms, both sides' frames are printed.
#
#   bash tools/rx0-close.sh            RX="0 1" by default: each moderation value in turn, SECS=8 each
# Puts rx-usecs/tx-usecs back to 49 and the interrupt affinity back at the end. Log: evidence/rx0-close-<datetime>.txt
set -u
cd "$(dirname "$0")/.."
PI="${PI:-pi5}"
IP="${IP:-192.0.2.10}"
CLIENT_HOST="${CLIENT_HOST:-pi5b}"
SECS="${SECS:-8}"
O="evidence/rx0-close-$(date +%Y%m%d-%H%M).txt"
T=$(mktemp -d)
cat > "$T/cap.py" <<'PY'
import socket, struct, sys, time
port, secs = int(sys.argv[1]), float(sys.argv[2])
s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(0x0003))
s.setsockopt(socket.SOL_SOCKET, 35, 1)	# SO_TIMESTAMPNS
s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 64 << 20)
s.settimeout(0.5)
end = time.time() + secs
out = []
while time.time() < end:
    try:
        d, anc, _, addr = s.recvmsg(128, 64)
    except socket.timeout:
        continue
    if len(d) < 54 or d[12:14] != b"\x08\x00" or d[23] != 6:
        continue
    ihl = (d[14] & 15) * 4
    t0 = 14 + ihl
    sp, dp, seq, ack = struct.unpack("!HHII", d[t0:t0 + 12])
    if port not in (sp, dp):
        continue
    flags = d[t0 + 13]
    tot = struct.unpack("!H", d[16:18])[0]
    plen = tot - ihl - (d[t0 + 12] >> 4) * 4
    ts = next((struct.unpack("qq", a[2][:16]) for a in anc if a[1] == 35), (0, 0))
    f = "".join(c for c, b in zip("FSRPAU", (1, 2, 4, 8, 16, 32)) if flags & b)
    out.append("%d.%09d %s %d>%d %s seq=%d ack=%d len=%d" % (ts[0], ts[1], "out" if addr[2] == 4 else "in", sp, dp, f, seq, ack, plen))
print("\n".join(out))
PY
cat > "$T/srv.py" <<'PY'
import socket
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("", 5555)); s.listen(64)
while True:
    c, _ = s.accept()
    c.recv(64); c.sendall(b"ok\n"); c.close()
PY
cat > "$T/cli.py" <<'PY'
import socket, sys, time
ip, secs = sys.argv[1], float(sys.argv[2])
end = time.time() + secs
n, slow = 0, []
while time.time() < end:
    t = time.time()
    c = socket.create_connection((ip, 5555), timeout=3)
    p = c.getsockname()[1]
    c.sendall(b"x\n"); c.recv(64); c.close()
    d = time.time() - t
    n += 1
    if d > 0.02:
        slow.append("%d %.1f" % (p, d * 1e3))
    time.sleep(0.001)
print("connections=%d slow(>20ms)=%d" % (n, len(slow)))
for x in slow:
    print("slow port=%s ms" % x.replace(" ", " ms="))
PY
cleanup() {
    ssh "$PI" 'pkill -f "^python3 /tmp/rx0-srv.py" ; sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49
[ -f /tmp/rx0.irq ] && read i a < /tmp/rx0.irq && echo "$a" | sudo tee /proc/irq/$i/smp_affinity_list > /dev/null && rm -f /tmp/rx0.irq; true'
    rm -rf "$T"
}
trap cleanup EXIT
scp -q "$T/cap.py" "$PI":/tmp/rx0-cap.py && scp -q "$T/srv.py" "$PI":/tmp/rx0-srv.py && scp -q "$T/cap.py" "$CLIENT_HOST":/tmp/rx0-cap.py && scp -q "$T/cli.py" "$CLIENT_HOST":/tmp/rx0-cli.py || exit 1
{
echo "# rx0-close $(date '+%F %T'), server $PI ($(ssh "$PI" uname -r)), client $CLIENT_HOST, SECS=$SECS"
ssh "$PI" 'i=$(awk -F: "/ eth0\$/{print \$1+0}" /proc/interrupts); [ -f /tmp/rx0.irq ] || echo "$i $(cat /proc/irq/$i/smp_affinity_list)" > /tmp/rx0.irq
echo 1 | sudo tee /proc/irq/$i/smp_affinity_list > /dev/null; setsid -f taskset -c 1 python3 /tmp/rx0-srv.py < /dev/null > /dev/null 2>&1; sleep 0.5
echo "server on core 1, eth0 interrupt $i on core $(cat /proc/irq/$i/effective_affinity_list)"'
for rx in ${RX:-0 1}; do
    echo "## rx-usecs $rx: $(ssh "$PI" "sudo ethtool -C eth0 rx-usecs $rx tx-usecs 49 && sudo ethtool -c eth0 | grep -E '^(rx|tx)-usecs:' | tr -s '\t ' ' ' | tr '\n' ' '")"
    ssh "$PI" "sudo python3 /tmp/rx0-cap.py 5555 $((SECS + 2))" > "$T/srv-$rx.cap" &
    ssh "$CLIENT_HOST" "sudo python3 /tmp/rx0-cap.py 5555 $((SECS + 2))" > "$T/cli-$rx.cap" &
    sleep 0.7
    ssh "$CLIENT_HOST" "python3 /tmp/rx0-cli.py $IP $SECS" > "$T/cli-$rx.out"
    wait
    cat "$T/cli-$rx.out" | head -1
    echo "frames captured: server $(wc -l < "$T/srv-$rx.cap"), client $(wc -l < "$T/cli-$rx.cap")"
    # each slow connection, at most 4: the frames on both sides, time from that side's first frame of the connection
    awk '/^slow/{split($2,a,"="); print a[2]}' "$T/cli-$rx.out" | head -4 | while read -r p; do
        echo "### slow connection, client port $p ($(grep "port=$p " "$T/cli-$rx.out" | awk '{print $3}'))"
        for side in cli srv; do
            echo "  [$side]"
            awk -v p="$p" '$3 ~ ("(^|>)" p "(>|$)") {split($1,t,"."); s=t[1]+t[2]/1e9; if (!b) b=s; printf "    %+10.3f ms %s %s %s %s %s %s\n", (s-b)*1e3, $2, $3, $4, $5, $6, $7}' "$T/$side-$rx.cap"
        done
    done
done
} 2>&1 | tee "$O"
