#!/usr/bin/env bash
# boottime-run.sh — time each stage of a bare-metal boot on the Pi 5 from the UART0 output (ARM_NATIVE_BENCHMARK §2.1)
#
#   bash boottime-run.sh <image> ...      each image once per round, REPS rounds (default 2)
#
# the serial console reads UART0 (GPIO 14/15) with uart-stamp.py while pi-checkpoints.sh tryboots the image. Linux prints its console
# there too, so one clock gives: Linux's "reboot:" line -> first Unikraft line (rpiuart0.c) -> last Unikraft line ->
# login prompt of the Linux that comes back (it boots with "quiet"). The image must print to UART0 (rpi-net-port rpi-boottime*). Before the first
# Unikraft line are the firmware and Unikraft's own start up to its platform initcalls; rpiuart0.c prints the generic
# counter there, and Unikraft's own log carries its clock since ukplat_time_init.
# Records: evidence/boottime-<datetime>.txt (summary) and evidence/boottime-<datetime>-uart.txt (all lines)
set -u
cd "$(dirname "$0")"
PI="${PI:-pi5}"
REPS="${REPS:-2}"
KVM_SERIAL="${KVM_SERIAL:-serial-console}"
STAMP=$(date +%Y%m%d-%H%M)
OUT="evidence/boottime-$STAMP.txt"
RAW="evidence/boottime-$STAMP-uart.txt"
[ $# -gt 0 ] || { echo "usage: boottime-run.sh <image> ..."; exit 1; }
echo "# boottime-run $(date '+%F %T') on $PI, UART0 read on $KVM_SERIAL /dev/ttyS1" | tee "$OUT"
: > "$RAW"
for r in $(seq "$REPS"); do
    for img in "$@"; do
        name=$(basename "$img" .img)
        tmp=$(mktemp)
        ssh "$KVM_SERIAL" python3 - /dev/ttyS1 150 < uart-stamp.py > "$tmp" &
        cap=$!
        sleep 2
        TRYBOOT_EXTRA=pciex4_reset=0 WAIT=600 bash pi-checkpoints.sh "$img" > /dev/null 2>&1
        wait "$cap"
        # drop NULs and terminal escapes; the MAC, the MAC-derived IPv6 address, PARTUUID and the Imager ID are not kept
        perl -pi -e 's/\x00//g; s/\e\[[0-9;?]*[a-zA-Z]|\e\[!p//g; s/([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}/<mac>/g;
                     s/fe80::[0-9a-f:]+/<ipv6-ll>/g; s/PARTUUID=[0-9A-Fa-f-]+/PARTUUID=<x>/g; s/rpi-imager-[0-9]+/rpi-imager-<x>/g' "$tmp"
        { echo "### $name rep=$r ($(shasum -a 256 "$img" | cut -c1-12))"; cat "$tmp"; } >> "$RAW"
        awk -v n="$name" -v r="$r" '
            / reboot: Restarting/ && !rb { rb = $1 }
            /rpiuart0: Unikraft console/ && rb && !uk { uk = $1 }
            /rpiuart0: counter/ && uk && !cnt { cnt = $4; hz = $6 }
            uk && !ln && /P4: done/ { done = $1 }
            # Unikraft clock zero: arrival of its first log line minus the time in it
            uk && !uz && match($0, /^[0-9.]+ \[ *[0-9]+\.[0-9]+\] (Info|Warn)/) { k = $0; sub(/^[0-9.]+ \[ */, "", k); sub(/\].*/, "", k); uz = $1 - k }
            /Calling main/ && uk && !mn { mn = $1 }
            /rp1gem: link up after/ && uk && !lk { lk = $1 }
            # the Linux that comes back boots with "quiet", so its first line on this port is the login prompt
            done && /login: *$/ && !ln { ln = $1 }
            END {
                if (!rb || !uk) { printf "%s rep=%s incomplete (reboot line %s, first Unikraft line %s)\n", n, r, rb, uk; exit }
                c0 = hz ? uk - cnt / hz : 0     # when the generic counter read 0 (from its value at the first rpiuart0 line)
                printf "%s rep=%s reboot_to_counter0_s=%.3f counter0_to_clock0_s=%.3f clock0_to_main_s=%.3f clock0_to_link_s=%.3f main_to_done_s=%.3f done_to_login_s=%.3f\n",
                    n, r, c0 - rb, uz - c0, (mn ? mn - uz : -1), (lk ? lk - uz : -1), (done && mn ? done - mn : -1), (ln ? ln - done : -1)
            }' "$tmp" | tee -a "$OUT"
        rm -f "$tmp"
        sleep 60
    done
done
echo "# done $(date '+%H:%M:%S')" | tee -a "$OUT"
