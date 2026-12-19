#!/usr/bin/env bash
# pi-checkpoints.sh — diagnose where it halts (without UART). tryboot images that do a PSCI reboot immediately at stage N
# in order from the earliest stage, and stop at the first stage that does not come back.
#
#   for n in 1 2 3 4 5 6 7; do bash build.sh rpi-cp$n; done   # build the images first
#   bash pi-checkpoints.sh 1 2 3 4 5 6 7                   # list the stages to try in order (default 1-7)
#   bash pi-checkpoints.sh 21 22 23                        # between cp2 and cp3 (cache, relocation, VBAR)
#   bash pi-checkpoints.sh 22 23 3 4 5 6 7 full            # full is the complete image
#   bash pi-checkpoints.sh ../rpi-sqlite-port/build-artifacts/sqlite_rpi-size400.img   # any image
#
# Returned at stage N = progressed to stage N and could reboot via PSCI. If it does not return, a person power-cycles it,
# and cleans up with `ssh <pi> sudo bash pi-tryboot.sh clean`. Records go to evidence/pi-checkpoints.log
# TRYBOOT_EXTRA can pass lines to add to tryboot.txt, separated by spaces (e.g. TRYBOOT_EXTRA=pciex4_reset=0)
set -u
cd "$(dirname "$0")"
# The default is the development-only Pi 5 (pi5, wired only). The 2026-10-23 diagnosis was done on the shared pi5b
# with PI=pi5b PI_ADDRS=192.0.2.12 (eth0 and wlan0 were on the same subnet and ssh was delayed)
PI="${PI:-pi5}"
WAIT="${WAIT:-300}"
PI_ADDRS="${PI_ADDRS:-192.0.2.10}"
LOG=evidence/pi-checkpoints.log
CPS="${*:-1 2 3 4 5 6 7}"
PREV="(none)"
log() { echo "$(date '+%F %T') $*" | tee -a "$LOG"; }

scp -q pi-tryboot.sh "$PI":~/ || { log "scp failed"; exit 1; }
for n in $CPS; do
    IMG=build-artifacts/rpihello_rpi-cp$n.img
    # full = complete version (rpihello_rpi.img: reboots via PSCI after three 1-second waits)
    [ "$n" = full ] && IMG=build-artifacts/rpihello_rpi.img
    # An argument ending in .img uses that image (e.g. ../rpi-sqlite-port/build-artifacts/sqlite_rpi-size400.img)
    case "$n" in *.img) IMG="$n"; n=$(basename "$n" .img) ;; esac
    [ -f "$IMG" ] || { log "cp$n: $IMG not found"; exit 1; }
    OLD=$(ssh "$PI" cat /proc/sys/kernel/random/boot_id)
    # Clear a result an earlier bare-metal run left at the top of RAM (pi-result.py clears it only when it is read), so a
    # run whose preparation fails cannot be mistaken for one that ran (2026-11-04: an interrupted apps-3way.sh left both a
    # result and tryboot.txt, and the next run read the old SQLite result as new)
    ssh "$PI" "sudo python3 - > /dev/null" < pi-result.py || true
    scp -q "$IMG" "$PI":~/rpihello_rpi-cp$n.img
    ssh "$PI" "sudo bash ~/pi-tryboot.sh prepare ~/rpihello_rpi-cp$n.img ${TRYBOOT_EXTRA:-} >/dev/null && rm ~/rpihello_rpi-cp$n.img && sudo systemd-run --on-active=2 /usr/sbin/reboot '0 tryboot' >/dev/null 2>&1" \
        || { log "cp$n: preparation failed"; exit 1; }
    log "cp$n: tryboot ($(shasum -a 256 "$IMG" | cut -c1-12))"
    # Time is measured with the Pi's own boot time (btime in /proc/stat). On a reboot without power-off the Pi's RTC and
    # NTP time are kept, so the interval "reboot request → new kernel boot" appears directly.
    # ssh is used only for monitoring, cut off at 10 s per attempt (if the peer disappears while connected it does not return for minutes.
    # The "402 s" of the first cp2 was inflated by this). ping is not used: replies kept coming even during reboot
    # (2026-10-23 08:00, apparently the wireless LAN repeater was answering in its place)
    TRIG=$(( $(date +%s) + 2 )); T0=$(date +%s); back=""
    # If queries continue while the Pi is down, macOS remembers the address as "unreachable", and even after the Pi came back
    # it could not connect for a while (6-10 minutes on 2026-10-23). Start asking after the usual return time of 25-35 s has passed
    sleep "${FIRST_POLL:-45}"
    while [ $(( $(date +%s) - T0 )) -lt "$WAIT" ]; do
        # The Pi has eth0 and wlan0 on the same /22, and after a reboot the Mac's ARP may point to the stale side for a while
        # (2026-10-23: eth0 got .62 14 s after boot, but ssh to .62 did not get through until +458 s).
        # If several are written in PI_ADDRS, they are tried in order
        for A in $PI_ADDRS; do
            NEW=$(perl -e 'alarm 10; exec @ARGV' ssh -o ConnectTimeout=4 -o BatchMode=yes -o HostName="$A" "$PI" cat /proc/sys/kernel/random/boot_id 2>/dev/null)
            if [ -n "$NEW" ] && [ "$NEW" != "$OLD" ]; then back=$(( $(date +%s) - T0 )); PI_UP="$A"; break 2; fi
        done
        sleep 5
    done
    if [ -z "$back" ]; then
        # ssh from the Mac to the Pi sometimes fails to connect for minutes (it recurred at 08:16 on 2026-10-24; the Pi had
        # returned in 34 s, but the 300 s monitoring missed it). Before giving up, keep querying every 30 s until LATE s.
        # If it connects, btime decides "whether it returned" and "when it returned", so monitoring delay does not enter the result
        while [ $(( $(date +%s) - T0 )) -lt "${LATE:-900}" ]; do
            sleep 30
            for A in $PI_ADDRS; do
                NEW=$(perl -e 'alarm 10; exec @ARGV' ssh -o ConnectTimeout=4 -o BatchMode=yes -o HostName="$A" "$PI" cat /proc/sys/kernel/random/boot_id 2>/dev/null)
                if [ -n "$NEW" ] && [ "$NEW" != "$OLD" ]; then back=$(( $(date +%s) - T0 )); PI_UP="$A"; break 2; fi
            done
        done
    fi
    if [ -n "$back" ]; then
        BT0=$(ssh -o HostName="$PI_UP" "$PI" "awk '/^btime/{print \$2}' /proc/stat")
        if [ $(( BT0 - TRIG )) -gt "$WAIT" ]; then
            log "cp$n: did not return (the Pi booted $(( BT0 - TRIG )) s after the reboot request, exceeding ${WAIT} s; assuming a person power-cycled it)"
            ssh -o HostName="$PI_UP" "$PI" "sudo bash ~/pi-tryboot.sh clean >/dev/null"
            exit 2
        fi
    fi
    if [ -z "$back" ]; then
        log "cp$n: did not return (no connection for ${LATE:-900} s). The last stage that returned is cp$PREV. It halted before cp$n"
        exit 2
    fi
    TB=$(ssh -o HostName="$PI_UP" "$PI" "od -An -tx4 --endian=big /proc/device-tree/chosen/bootloader/tryboot" | tr -d ' ')
    ssh -o HostName="$PI_UP" "$PI" "sudo bash ~/pi-tryboot.sh clean >/dev/null"
    BT=$(ssh -o HostName="$PI_UP" "$PI" "awk '/^btime/{print \$2}' /proc/stat")
    log "cp$n: returned ($(( BT - TRIG )) s from the reboot request to the new kernel boot, confirmed via ssh ($PI_UP) +${back}s, tryboot=$TB). Progressed to cp$n"
    PREV=$n
done
ssh "$PI" "rm -f ~/pi-tryboot.sh"
log "cp $CPS all returned"
