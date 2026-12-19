#!/usr/bin/env bash
# native-trace.sh — the native counterpart of trace-run.sh (ARM_NATIVE_BENCHMARK §1.7): one run-native.sh (ONECORE=1 SETTLE=180, the Pi's
# eth0 rx-usecs/tx-usecs 1 as in the comparison) with the client capture, and on the Pi an AF_PACKET capture of the memcached frames
# with payload on cores 2-3 (kernel timestamps: RX when the stack receives the frame, TX when it is handed to the driver), written in the
# trace.bin layout of rp1gem.c (kind 3 = request received, 5 = answer sent, peer port), so trace-align.py reads both alike.
#   CLI_RX=1 bash native-trace.sh       the client's rx-usecs for the run (default: left as it is)
#   FTRACE=1 bash native-trace.sh       also record with ftrace on the Pi (clock tai, the same as realtime here) the eth0 interrupt
#                                       (irq_handler_entry, kind 1) and the return of the driver's transmit (net_dev_xmit, kind 10), so the
#                                       native side has the points of the bare-metal trace (interrupt, answer handed to the NIC;
#                                       trace-align.py --at-irq). ftrace prints microseconds. Tracing is switched off and reset at the end
# Output: OUT (default /tmp/mc-ntrace-<datetime>) with trace.bin, capture.out and the native-<datetime>.txt log
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
CLIENT_HOST="${CLIENT_HOST:-pi5b}"
OUT="${OUT:-/tmp/mc-ntrace-$(date +%Y%m%d-%H%M)}"
mkdir -p "$OUT"
cat > "$OUT/pcap.py" <<'PY'
import socket, struct, sys, time
secs = float(sys.argv[1])
s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(0x0003))
s.setsockopt(socket.SOL_SOCKET, 35, 1)	# SO_TIMESTAMPNS
s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 64 << 20)
s.settimeout(0.5)
out, end = [], time.time() + secs
while time.time() < end:
    try:
        d, anc, _, addr = s.recvmsg(128, 64)
    except socket.timeout:
        continue
    if len(d) < 54 or d[12:14] != b"\x08\x00" or d[23] != 6:
        continue
    ihl = (d[14] & 15) * 4
    tot = struct.unpack("!H", d[16:18])[0]
    sp, dp = struct.unpack("!HH", d[14 + ihl:18 + ihl])
    if 11211 not in (sp, dp) or tot <= ihl + (d[14 + ihl + 12] >> 4) * 4:
        continue
    ts = next((struct.unpack("qq", a[2][:16]) for a in anc if a[1] == 35), None)
    if ts is None:
        continue
    t = ts[0] * 10**9 + ts[1]
    out.append("%d %d %d" % (t, dp if addr[2] == 4 else sp, 5 if addr[2] == 4 else 3))
print("\n".join(out))
PY
scp -q "$OUT/pcap.py" "$PI":/tmp/mc-pcap.py || exit 1
TR=/sys/kernel/tracing
cleanup() {
    ssh "$PI" 'sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49'
    [ -n "${FTRACE:-}" ] && ssh "$PI" "echo 0 | sudo tee $TR/tracing_on $TR/events/irq/irq_handler_entry/enable $TR/events/net/net_dev_xmit/enable >/dev/null
echo 0 | sudo tee $TR/events/irq/irq_handler_entry/filter $TR/events/net/net_dev_xmit/filter >/dev/null; echo local | sudo tee $TR/trace_clock >/dev/null
echo | sudo tee $TR/trace >/dev/null; echo 1408 | sudo tee $TR/buffer_size_kb >/dev/null; echo 1 | sudo tee $TR/tracing_on >/dev/null"
    [ -n "${CLI_RX:-}" ] && ssh "$CLIENT_HOST" "sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49"
}
trap cleanup EXIT
[ -n "${CLI_RX:-}" ] && ssh "$CLIENT_HOST" "sudo ethtool -C eth0 rx-usecs $CLI_RX tx-usecs 49"
ssh "$PI" 'u=$(cut -d. -f1 /proc/uptime); [ $u -lt 180 ] && sleep $((180 - u)); sudo ethtool -C eth0 rx-usecs 1 tx-usecs 1'
if [ -n "${FTRACE:-}" ]; then
    irq=$(ssh "$PI" "awk '/ eth0\$/{sub(\":\",\"\",\$1); print \$1}' /proc/interrupts")
    ssh "$PI" "echo 0 | sudo tee $TR/tracing_on >/dev/null; echo tai | sudo tee $TR/trace_clock >/dev/null; echo 262144 | sudo tee $TR/buffer_size_kb >/dev/null
echo | sudo tee $TR/trace >/dev/null; echo 'irq == $irq' | sudo tee $TR/events/irq/irq_handler_entry/filter >/dev/null
echo 'name == \"eth0\"' | sudo tee $TR/events/net/net_dev_xmit/filter >/dev/null
echo 1 | sudo tee $TR/events/irq/irq_handler_entry/enable $TR/events/net/net_dev_xmit/enable $TR/tracing_on >/dev/null" || exit 1
fi
ssh "$PI" "sudo taskset -c 2,3 python3 /tmp/mc-pcap.py 40" > "$OUT/pcap.txt" &
P=$!
sleep 2
CAPTURE=1 ONECORE=1 SETTLE=180 bash run-native.sh > /dev/null 2>&1
wait $P
: > "$OUT/ftrace.txt"
if [ -n "${FTRACE:-}" ]; then
    ssh "$PI" "echo 0 | sudo tee $TR/tracing_on >/dev/null; sudo cat $TR/trace" | grep -E 'LOST|irq_handler_entry:|net_dev_xmit:' > "$OUT/ftrace.txt"
    echo "ftrace: $(grep -c irq_handler_entry "$OUT/ftrace.txt") interrupts, $(grep -c net_dev_xmit "$OUT/ftrace.txt") transmits, $(grep -c LOST "$OUT/ftrace.txt") lost-event lines"
fi
python3 - "$OUT/pcap.txt" "$OUT/ftrace.txt" > "$OUT/trace.bin" <<'PY'	# into the trace.bin layout, in time order
import struct, sys
out = [tuple(int(v) for v in l.split()) for l in open(sys.argv[1]) if l.strip()]
for l in open(sys.argv[2], errors="replace"):
    if "irq_handler_entry:" in l or "net_dev_xmit:" in l:
        a, b = l.split(": ", 1)[0].split()[-1].split(".")
        out.append((int(a) * 10**9 + int(b.ljust(9, "0")[:9]), 0, 1 if "irq_handler_entry:" in l else 10))
out.sort()
sys.stdout.buffer.write(b"".join(struct.pack("<IHBB", t & 0xffffffff, p, k, 0) for t, p, k in out))
PY
l=$(ls -t evidence/native-2*.txt | head -1)
scp -q "$CLIENT_HOST":/tmp/mc-capture.out "$OUT/capture.out"
cp "$l" "$OUT/"
echo "$l -> $OUT ($(wc -c < "$OUT/trace.bin") bytes of Pi capture, client rx-usecs ${CLI_RX:-unchanged})"
