#!/usr/bin/env bash
# native-napi.sh — native memcached on 8 connections (ARM_NATIVE_BENCHMARK §1.6): does the Pi's receive batching explain why the
# eth0 interrupt on the server's core costs 42%? For each setting, ONECORE=1 and the default placement (interrupt on core 0), REPS rounds.
# Settings of eth0 on the Pi, changed for the run and put back to the Pi OS values at the end (a reboot also resets them):
#   napi_defer_hard_irqs / gro_flush_timeout (ns) (Pi OS: 1 / 20000), rx-usecs of the RP1 Ethernet (Pi OS: 49)
# Summary: evidence/native-napi-<datetime>.txt
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
REPS="${REPS:-2}"
export SETTLE="${SETTLE:-180}" RESOURCE=1
O="evidence/native-napi-$(date +%Y%m%d-%H%M).txt"
net() {	# <napi_defer_hard_irqs> <gro_flush_timeout> <rx-usecs>
    ssh "$PI" "echo $1 | sudo tee /sys/class/net/eth0/napi_defer_hard_irqs >/dev/null && echo $2 | sudo tee /sys/class/net/eth0/gro_flush_timeout >/dev/null && sudo ethtool -C eth0 rx-usecs $3 &&
echo \"napi_defer_hard_irqs=\$(cat /sys/class/net/eth0/napi_defer_hard_irqs) gro_flush_timeout=\$(cat /sys/class/net/eth0/gro_flush_timeout) \$(sudo ethtool -c eth0 | grep -E '^(rx|tx)-usecs:' | tr -s '\t ' ' ' | tr '\n' ' ')\""
}
trap 'net 1 20000 49 > /dev/null' EXIT
echo "# native memcached, receive batching on the Pi, $(date '+%F %T'), $PI, client pi5b, REPS=$REPS, SETTLE=$SETTLE, native/memcached $(shasum -a 256 native/memcached | cut -c1-12)" | tee "$O"
for r in $(seq "$REPS"); do
    for v in "1 20000 49" "0 0 49" "1 20000 8" "0 0 8"; do
        for oc in 1 0; do
            n=$(net $v) || { echo "could not set $v" | tee -a "$O"; exit 1; }
            if [ $oc = 1 ]; then ONECORE=1 bash run-native.sh; else bash run-native.sh; fi > /dev/null 2>&1
            l=$(ls -t evidence/native-2*.txt | head -1)
            echo "r$r onecore=$oc $n| $(grep -a -o 'c[18] get: req_per_s=[0-9]*' "$l" | tr '\n' ' ')$l" | tee -a "$O"
        done
    done
done
echo "# restored: $(net 1 20000 49)" | tee -a "$O"
