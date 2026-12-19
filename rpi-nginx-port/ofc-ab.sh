#!/usr/bin/env bash
# ofc-ab.sh — nginx on 8 connections (wrk -t2 -c8, 5 runs of 8 s, MODE=c8) with and without open_file_cache, on bare metal and
# native, with the client's tools on its cores 1-3 (README §9 again, 2026-11-06, after PSH and AMP became the defaults and the
# client was pinned: is the per-request file open still the whole gap on 8 connections?)
#   bash ofc-ab.sh       needs build-artifacts/nginx_rpi.img and nginx_rpi-ofc.img (build.sh rpi, build.sh rpi-ofc)
# Native: ONECORE=1 (eth0 interrupt on core 1), SETTLE=180, eth0 coalescing 1 us as in apps-3way.sh, measured after 64 MiB sent from the Pi (the high state,
# ARM_NATIVE_BENCHMARK §1.7); bare metal with tryboot.txt + pciex4_reset=0 force_turbo=1. Logs go to evidence/ as usual.
set -u
cd "$(dirname "$0")"
export CLIENT_HOST="${CLIENT_HOST:-pi5b}" CLIENT_CPUS="${CLIENT_CPUS:-1-3}" MODE=c8 REPEAT=5
PI=pi5
OUT=evidence/ofc-ab-$(date +%Y%m%d-%H%M).txt
log() { echo "$*" | tee -a "$OUT"; }
pick() { grep -a "keep-alive / (" "$1" | sed -E 's/.*req_per_s=([0-9.]+).*/\1/' | tr '\n' ' '; }
log "# ofc-ab $(date '+%F %T'), client $CLIENT_HOST tools on cores $CLIENT_CPUS, wrk -t2 -c8 -d8s x5"
for b in rpi rpi-ofc; do
    TRYBOOT_EXTRA="pciex4_reset=0 force_turbo=1" bash run-baremetal.sh build-artifacts/nginx_$b.img > /dev/null 2>&1
    f=$(ls -t evidence/baremetal-*.txt | head -1)
    log "baremetal $b ($f): $(pick "$f")"
done
for c in "" root-rpi-ofc/conf; do
    ssh $PI 'sudo ethtool -C eth0 rx-usecs 1 tx-usecs 1'	# as apps-3way.sh for native (Pi OS default 49)
    ssh $PI 'head -c 67108864 /dev/zero' | wc -c > /dev/null
    ONECORE=1 SETTLE=180 CONF_DIR=$c bash run-native.sh > /dev/null 2>&1
    f=$(ls -t evidence/native-*.txt | head -1)
    log "native ${c:-default} ($f): $(pick "$f")"
done
ssh $PI 'sudo ethtool -C eth0 rx-usecs 49 tx-usecs 49'
log "# done $(date +%T)"
