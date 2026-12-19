#!/usr/bin/env bash
# pwsteps-kick.sh — the speed-step experiment of ARM_NATIVE_BENCHMARK §4.11 on bare metal: for each listed kick variant, tryboot
# build-artifacts/rpihello_rpi-pwsteps-kick<n>.img once and read its 48 unit times (pi-result.py). Summary: evidence/pwsteps-kick-<datetime>-baremetal.txt
#
#   for n in 9 10 11 12 13; do bash build.sh rpi-pwsteps-kick$n; done
#   bash pwsteps-kick.sh 9 10 11 12 13
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
O="evidence/pwsteps-kick-$(date +%Y%m%d-%H%M)-baremetal.txt"
echo "# bare metal, the same parwork unit (250 M iterations) 24 times plain, then 24 times with IC IALLU, counter ticks at 54 MHz; rpi-pwsteps-kick$*: 250 slices with the operation of APPRPIHELLO_PWSTEPS_KICK (main.c) between them, $(date '+%F %H:%M'), $PI" > "$O"
for n in "$@"; do
    img=build-artifacts/rpihello_rpi-pwsteps-kick$n.img
    ssh "$PI" '[ ! -e /boot/firmware/tryboot.txt ]' || { echo "tryboot.txt left on $PI; stopping" | tee -a "$O"; exit 1; }
    bash pi-checkpoints.sh "$img" > /dev/null 2>&1 || { echo "pwsteps-kick$n FAILED (pi-checkpoints.sh: $(tail -1 evidence/pi-checkpoints.log | cut -d' ' -f3-))" | tee -a "$O"; continue; }
    res=""
    for _ in $(seq 40); do
        res=$(ssh -o ConnectTimeout=8 -o BatchMode=yes "$PI" "sudo python3 -" < pi-result.py 2>/dev/null) && [ -n "$res" ] && break
        sleep 15
    done
    echo "pwsteps-kick$n $(shasum -a 256 "$img" | cut -c1-12) $(echo "${res:-FAILED}" | tr '\n' ' ')" | tee -a "$O"
done
