#!/usr/bin/env bash
# native-idle.sh — native memcached on 8 connections (ARM_NATIVE_BENCHMARK §1.6): why moving the Ethernet interrupt to the server's core
# (ONECORE=1) costs 42% although the core is not used up. Four cases, REPS rounds, SETTLE=180, client pi5b:
#   onecore         eth0 interrupt on core 1 with memcached (as in the 3-way comparison)
#   onecore-spin1   the same, with core 1 kept out of idle by a SCHED_IDLE busy loop
#   irq0            eth0 interrupt on core 0 (the Pi's default), memcached on core 1
#   irq0-spin01     the same, with cores 0 and 1 kept out of idle
# Summary: evidence/native-idle-<datetime>.txt
set -u
cd "$(dirname "$0")"
REPS="${REPS:-2}"
export SETTLE="${SETTLE:-180}" RESOURCE=1
O="evidence/native-idle-$(date +%Y%m%d-%H%M).txt"
log() { echo "$*" | tee -a "$O"; }
log "# native memcached, interrupt placement and idle, $(date '+%F %T'), pi5, client pi5b, REPS=$REPS, SETTLE=$SETTLE, native/memcached $(shasum -a 256 native/memcached | cut -c1-12)"
for r in $(seq "$REPS"); do
    for c in onecore onecore-spin1 irq0 irq0-spin01; do
        case $c in
        onecore) ONECORE=1 bash run-native.sh ;;
        onecore-spin1) ONECORE=1 SPIN=1 bash run-native.sh ;;
        irq0) bash run-native.sh ;;
        irq0-spin01) SPIN=0,1 bash run-native.sh ;;
        esac > /dev/null 2>&1
        l=$(ls -t evidence/native-2*.txt | head -1)
        log "### $c rep=$r $l"
        grep -a -E '^c[18] get|^cond:|^spin:|^stat_|cpu_ticks' "$l" | tee -a "$O"
    done
done
log "# done $(date '+%F %T')"
