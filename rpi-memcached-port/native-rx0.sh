#!/usr/bin/env bash
# native-rx0.sh — why does native memcached stall about 200 ms when the RP1 Ethernet's receive interrupt moderation is 0
# (ARM_NATIVE_BENCHMARK §1.7)? For each setting, one run-native.sh (ONECORE=1), and around it the deltas of
#   - the server's TCP counters (nstat): a request that arrives late and again as a retransmission is a duplicate (TCPDSACKOldSent),
#     one that never arrives is not
#   - the driver counters (ethtool -S eth0, non-zero deltas) and the eth0 interrupt count (/proc/interrupts)
# Settings of eth0 on the Pi, changed for the run and put back to the Pi OS values at the end (a reboot also resets them):
#   napi_defer_hard_irqs / gro_flush_timeout (ns) (Pi OS: 1 / 20000), rx-usecs (Pi OS: 49; 0 = moderation off, 1 = one 800 ns step)
# Summary: evidence/native-rx0-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
REPS="${REPS:-1}"
SETTINGS="${SETTINGS:-1 20000 0;0 0 0;1 20000 1;0 0 1}"
export ONECORE=1
O="evidence/native-rx0-$(date +%Y%m%d-%H%M).txt"
net() {	# <napi_defer_hard_irqs> <gro_flush_timeout> <rx-usecs>
    ssh "$PI" "echo $1 | sudo tee /sys/class/net/eth0/napi_defer_hard_irqs >/dev/null && echo $2 | sudo tee /sys/class/net/eth0/gro_flush_timeout >/dev/null && sudo ethtool -C eth0 rx-usecs $3 &&
echo \"napi_defer_hard_irqs=\$(cat /sys/class/net/eth0/napi_defer_hard_irqs) gro_flush_timeout=\$(cat /sys/class/net/eth0/gro_flush_timeout) \$(sudo ethtool -c eth0 | grep -E '^(rx|tx)-usecs:' | tr -s '\t ' ' ' | tr '\n' ' ')\""
}
snap() {	# counters on the Pi, one "name value" per line
    ssh "$PI" 'nstat -az 2>/dev/null | awk "NR>1 && /^(Tcp|TcpExt|Ip)/{print \$1, \$2}"
sudo ethtool -S eth0 | awk -F: "NF==2{gsub(/ /,\"\",\$1); print \"eth0_\" \$1, \$2+0}"
awk "/ eth0\$/{s=0; for(i=2;i<=5;i++) s+=\$i; print \"irq_eth0\", s}" /proc/interrupts'
}
delta() {	# <before> <after>: non-zero differences of the counters that matter here
    awk 'NR==FNR{b[$1]=$2; next} {d=$2-b[$1]; if (d != 0) printf "%s=%d ", $1, d}' "$1" "$2" |
        tr ' ' '\n' | grep -E '^(TcpRetransSegs|TcpExtTCPDSACK|TcpExtTCPDSACKOld|TcpExtTCPLossProbes|TcpExtTCPTimeouts|TcpExtTCPSpuriousRTOs|TcpExtTCPOFO|TcpExtTCPLostRetransmit|TcpExtDelayedACK|TcpExtTCPSACKRecovery|TcpExtTCPFastRetrans|TcpInSegs|TcpOutSegs|eth0_.*(err|drop|over|miss|resource|unused|crc|short|long|excess|late|collision|lpi)|eth0_(rx|tx)_frames|eth0_q0_(rx|tx)_packets|irq_eth0)' | tr '\n' ' '
}
T=$(mktemp -d)
trap 'net 1 20000 49 > /dev/null; rm -rf "$T"' EXIT
echo "# native memcached, receive moderation 0 vs 1, $(date '+%F %T'), $PI ($(ssh "$PI" uname -r)), client pi5b, ONECORE=1, REPS=$REPS, native/memcached $(shasum -a 256 native/memcached | cut -c1-12)" | tee "$O"
for r in $(seq "$REPS"); do
    IFS=';' read -ra SS <<< "$SETTINGS"
    for v in "${SS[@]}"; do
        n=$(net $v) || { echo "could not set $v" | tee -a "$O"; exit 1; }
        snap > "$T/b"
        bash run-native.sh > /dev/null 2>&1
        snap > "$T/a"
        l=$(ls -t evidence/native-2*.txt | head -1)
        echo "r$r $n| $(grep -a -o 'c[18] get: req_per_s=[0-9]*' "$l" | tr '\n' ' ')$l" | tee -a "$O"
        echo "   counters: $(delta "$T/b" "$T/a")" | tee -a "$O"
    done
done
echo "# restored: $(net 1 20000 49)" | tee -a "$O"
