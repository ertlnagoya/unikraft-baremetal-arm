#!/usr/bin/env bash
# gap-pairs.sh — native Linux on the Pi: with receive moderation RX (default "0 1"), is the second of two UDP datagrams sent d us apart
# taken late (ARM_NATIVE_BENCHMARK §1.7)? The receiver (gap-pairs.py recv) runs on core 1 with the eth0 interrupt also on core 1 (as
# ONECORE=1); the client (CLIENT_HOST) sends GAPS (us) with PAIRS pairs each, SPACING us between pairs.
#   bash tools/gap-pairs.sh
# Puts rx-usecs/tx-usecs back to 49 and the interrupt affinity back at the end. Log: evidence/gap-pairs-native-<datetime>.txt
set -u
cd "$(dirname "$0")/.."
PI="${PI:-pi5}"
IP="${IP:-192.0.2.10}"
CLIENT_HOST="${CLIENT_HOST:-pi5b}"
GAPS="${GAPS:-0,5,10,20,30,40,50,60,80}"
PAIRS="${PAIRS:-1000}"
SPACING="${SPACING:-3000}"
O="evidence/gap-pairs-native-$(date +%Y%m%d-%H%M).txt"
secs=$(python3 -c "print(int(len('$GAPS'.split(',')) * $PAIRS * $SPACING / 1e6) + 4)")
cleanup() {
    ssh "$PI" 'sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49
[ -f /tmp/gap.irq ] && read i a < /tmp/gap.irq && echo "$a" | sudo tee /proc/irq/$i/smp_affinity_list > /dev/null && rm -f /tmp/gap.irq; true'
}
trap cleanup EXIT
scp -q tools/gap-pairs.py "$PI":/tmp/gap-pairs.py && scp -q tools/gap-pairs.py "$CLIENT_HOST":/tmp/gap-pairs.py || exit 1
{
echo "# gap-pairs native $(date '+%F %T'), server $PI ($(ssh "$PI" uname -r)), client $CLIENT_HOST (rx-usecs $(ssh "$CLIENT_HOST" "sudo ethtool -c eth0 | awk '/^rx-usecs:/{print \$2}'")), GAPS=$GAPS PAIRS=$PAIRS SPACING=$SPACING us"
ssh "$PI" 'i=$(awk -F: "/ eth0\$/{print \$1+0}" /proc/interrupts); [ -f /tmp/gap.irq ] || echo "$i $(cat /proc/irq/$i/smp_affinity_list)" > /tmp/gap.irq
echo 1 | sudo tee /proc/irq/$i/smp_affinity_list > /dev/null; echo "eth0 interrupt $i on core $(cat /proc/irq/$i/effective_affinity_list)"'
for rx in ${RX:-0 1}; do
    echo "## rx-usecs $rx: $(ssh "$PI" "sudo ethtool -C eth0 rx-usecs $rx tx-usecs 49 && sudo ethtool -c eth0 | grep -E '^(rx|tx)-usecs:' | tr -s '\t ' ' ' | tr '\n' ' '")"
    ssh "$PI" "taskset -c 1 python3 /tmp/gap-pairs.py recv 5555 $secs" > /tmp/gap-recv.$$ &
    sleep 1
    ssh "$CLIENT_HOST" "python3 /tmp/gap-pairs.py send $IP 5555 $GAPS $PAIRS $SPACING"
    wait
    cat /tmp/gap-recv.$$; rm -f /tmp/gap-recv.$$
done
} 2>&1 | tee "$O"
