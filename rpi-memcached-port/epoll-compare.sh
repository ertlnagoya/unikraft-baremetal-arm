#!/usr/bin/env bash
# epoll-compare.sh — memcached at 8 connections: libevent on poll (as in the 3-way comparison) and on epoll, on native, KVM and bare metal
# (ARM_NATIVE_BENCHMARK §1.6). Unikraft's poll creates an epoll file and registers every fd on each call (lib/posix-poll/poll.c).
#
#   bash build.sh rpi-epoll && bash build.sh qemu-virt-epoll && EPOLL=1 bash build-native.sh
#   REPS=3 bash epoll-compare.sh
#
# Same conditions as the 3-way comparison (ARM_NATIVE_BENCHMARK §5.5): ONECORE=1, SETTLE=180, bare metal with force_turbo=1.
# Each round runs the six in order; the summary goes to evidence/epoll-compare-<datetime>.txt, each run's log to evidence/ as usual.
set -u
cd "$(dirname "$0")"
REPS="${REPS:-3}"
export ONECORE=1 SETTLE="${SETTLE:-180}" RESOURCE=1
BMT="${BM_TRYBOOT:-pciex4_reset=0 force_turbo=1}"
O="evidence/epoll-compare-$(date +%Y%m%d-%H%M).txt"
log() { echo "$*" | tee -a "$O"; }
log "# memcached poll vs epoll (libevent backend), $(date '+%F %T'), pi5, client pi5b, REPS=$REPS, ONECORE, SETTLE=$SETTLE, bare metal tryboot.txt + $BMT"
for f in native/memcached native/memcached-epoll build-artifacts/memcached_qemu-virt.img build-artifacts/memcached_qemu-virt-epoll.img build-artifacts/memcached_rpi.img build-artifacts/memcached_rpi-epoll.img; do
    log "# $f $(shasum -a 256 "$f" | cut -c1-12)"
done
pick() { grep -a -E '^c[18] get|^memcached up|^result:|cpu_ticks' "$1" | sed 's/gem_rx_ucast_other.*//' ; }
for r in $(seq "$REPS"); do
    for v in poll epoll; do
        if [ $v = poll ]; then b=native/memcached; k=build-artifacts/memcached_qemu-virt.img; m=build-artifacts/memcached_rpi.img
        else b=native/memcached-epoll; k=build-artifacts/memcached_qemu-virt-epoll.img; m=build-artifacts/memcached_rpi-epoll.img; fi
        BIN=$b bash run-native.sh > /dev/null 2>&1; l=$(ls -t evidence/native-2*.txt | head -1)
        log "### native $v rep=$r $l"; pick "$l" | tee -a "$O"
        bash run-kvm.sh "$k" > /dev/null 2>&1; l=$(ls -t evidence/kvm-2*.txt | head -1)
        log "### kvm $v rep=$r $l"; pick "$l" | tee -a "$O"
        ssh pi5 '[ ! -e /boot/firmware/tryboot.txt ]' || { log "tryboot.txt left on pi5; stopping"; exit 1; }
        TRYBOOT_EXTRA="$BMT" bash run-baremetal.sh "$m" > /dev/null 2>&1; l=$(ls -t evidence/baremetal-*.txt | head -1)
        log "### baremetal $v rep=$r $l"; pick "$l" | tee -a "$O"
    done
done
log "# done $(date '+%F %T')"
