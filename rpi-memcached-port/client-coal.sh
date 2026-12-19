#!/usr/bin/env bash
# client-coal.sh — does memcached on 8 connections stay at 0.59x native on bare metal when the client's own receive interrupt
# moderation is lowered (ARM_NATIVE_BENCHMARK §1.7)? The 2026-11-05 morning capture showed bare metal's 8 answers reaching the client in one
# receive interrupt (the client's eth0 at rx-usecs 49) and the 8 connections moving in step. Here the client's eth0 rx-usecs is set to
# CLI_RX (default 1: one 800 ns step) and native and bare metal are measured in turn (ORDER, default "native baremetal native baremetal").
#   native: ONECORE=1 SETTLE=180, the Pi's eth0 rx-usecs/tx-usecs set to 1 (as the morning runs), put back to 49 after the run
#   bare metal: run-baremetal.sh with IMG (default build-artifacts/memcached_rpi.img), TRYBOOT_EXTRA as the morning runs
# CLI_TX sets the client's tx-usecs for the run too (default 49). The client's rx-usecs (and tx-usecs) are put back to 49 at the end, even if interrupted. CAPTURE=1 is passed on.
# Summary: evidence/client-coal-<datetime>.txt (one line per run; the per-run logs are the usual native-/baremetal-<datetime>.txt)
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
CLIENT_HOST="${CLIENT_HOST:-pi5b}"
CLI_RX="${CLI_RX:-1}"
ORDER="${ORDER:-native baremetal native baremetal}"
IMG="${IMG:-build-artifacts/memcached_rpi.img}"
O="evidence/client-coal-$(date +%Y%m%d-%H%M).txt"
cli() { ssh "$CLIENT_HOST" "sudo ethtool -C eth0 $* && sudo ethtool -c eth0 | grep -E '^(rx|tx)-usecs:' | tr -s '\t ' ' ' | tr '\n' ' '"; }
# CLI_NAPI="<napi_defer_hard_irqs> <gro_flush_timeout ns>" sets the client's eth0 NAPI deferral for the run (Pi OS: "1 20000"; put back at the end)
napi() { ssh "$CLIENT_HOST" "echo $1 | sudo tee /sys/class/net/eth0/napi_defer_hard_irqs >/dev/null; echo $2 | sudo tee /sys/class/net/eth0/gro_flush_timeout >/dev/null;
    echo napi_defer_hard_irqs \$(cat /sys/class/net/eth0/napi_defer_hard_irqs) gro_flush_timeout \$(cat /sys/class/net/eth0/gro_flush_timeout)"; }
cleanup() {
    echo "# restored client: $(cli rx-usecs 49 tx-usecs 49)${CLI_NAPI:+ $(napi 1 20000)}" | tee -a "$O"
    ssh -o ConnectTimeout=8 "$PI" 'sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49 2>/dev/null; true'
}
trap cleanup EXIT
trap 'exit 130' INT TERM
echo "# memcached, client $CLIENT_HOST eth0 rx-usecs $CLI_RX tx-usecs ${CLI_TX:-49}, $(date '+%F %T'), server $PI, ORDER=$ORDER, IMG=$IMG ($(shasum -a 256 "$IMG" | cut -c1-12))" | tee "$O"
echo "# client set: $(cli rx-usecs "$CLI_RX" tx-usecs "${CLI_TX:-49}")${CLI_NAPI:+ $(napi $CLI_NAPI)}" | tee -a "$O"
for e in $ORDER; do
    if [ "$e" = native ]; then
        ssh "$PI" 'u=$(cut -d. -f1 /proc/uptime); [ $u -lt 180 ] && sleep $((180 - u)); sudo ethtool -C eth0 rx-usecs 1 tx-usecs 1'
        ONECORE=1 SETTLE=180 bash run-native.sh > /dev/null 2>&1
        ssh "$PI" 'sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49'
        l=$(ls -t evidence/native-2*.txt | head -1)
    else
        TRYBOOT_EXTRA="${TRYBOOT_EXTRA:-pciex4_reset=0 arm_freq_min=2400}" bash run-baremetal.sh "$IMG" > /dev/null 2>&1
        l=$(ls -t evidence/baremetal-2*.txt | head -1)
    fi
    echo "$e | $(grep -a -o 'c[18] get: req_per_s=[0-9]*\|frames c[18]: rx_per_req=[0-9.]* tx_per_req=[0-9.]*' "$l" | tr '\n' ' ')| client now: $(ssh "$CLIENT_HOST" "sudo ethtool -c eth0 | grep -E '^rx-usecs:' | tr -s '\t ' ' '") | $l" | tee -a "$O"
done
