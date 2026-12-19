#!/usr/bin/env bash
# busy-run.sh — bare-metal memcached with APPRPIMEMCACHED_BUSY (CPU busy time in the busiest second, by thread; ARM_NATIVE_BENCHMARK §1.6),
# poll and epoll builds, REPS rounds. Same conditions as epoll-compare.sh. Summary: evidence/busy-<datetime>.txt
#
#   bash build.sh rpi-busy && bash build.sh rpi-epoll-busy && REPS=2 bash busy-run.sh
#   IMGS="build-artifacts/memcached_rpi-lat.img build-artifacts/memcached_rpi-epoll-lat.img" bash busy-run.sh
#                     the same with the driver's counters of where a request's time goes (APPRPINET_RP1GEM_LAT; c1_* and c8_* in the summary)
set -u
cd "$(dirname "$0")"
REPS="${REPS:-2}"
BMT="${BM_TRYBOOT:-pciex4_reset=0 force_turbo=1}"
O="evidence/busy-$(date +%Y%m%d-%H%M).txt"
log() { echo "$*" | tee -a "$O"; }
log "# memcached bare metal, CPU busy time by thread, $(date '+%F %T'), pi5, client pi5b, REPS=$REPS, tryboot.txt + $BMT"
for r in $(seq "$REPS"); do
    for m in ${IMGS:-build-artifacts/memcached_rpi-busy.img build-artifacts/memcached_rpi-epoll-busy.img}; do
        ssh pi5 '[ ! -e /boot/firmware/tryboot.txt ]' || { log "tryboot.txt left on pi5; stopping"; exit 1; }
        TRYBOOT_EXTRA="$BMT" bash run-baremetal.sh "$m" > /dev/null 2>&1; l=$(ls -t evidence/baremetal-*.txt | head -1)
        log "### $m $(shasum -a 256 "$m" | cut -c1-12) rep=$r $l"
        grep -a -E '^c[18] get' "$l" | tee -a "$O"
        grep -a '^result:' "$l" | tr ' ' '\n' | grep -E '^(busy_|th[0-9]|c[18]_)' | tr '\n' ' ' | tee -a "$O"; echo | tee -a "$O"
    done
done
log "# done $(date '+%F %T')"
