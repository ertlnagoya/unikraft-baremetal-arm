#!/usr/bin/env bash
# pi-tryboot.sh — prepare and clean up a one-time bare-metal boot of rpihello on the Raspberry Pi 5 (P1)
#
# Uses the Pi 5 tryboot: when rebooting with `reboot '0 tryboot'`, the firmware, **for that one boot only**,
# reads tryboot.txt instead of config.txt. Nothing is written to config.txt, cmdline.txt or the original kernel.
#
#   (Mac)  bash build.sh rpi && scp build-artifacts/rpihello_rpi.img pi-tryboot.sh <pi>:~/
#   (Pi)   sudo bash pi-tryboot.sh prepare ~/rpihello_rpi.img
#          sudo reboot '0 tryboot'
#   (Pi)   sudo bash pi-tryboot.sh clean        after returning to the original Linux
#   Arguments from the 3rd onward to prepare are appended to the end of tryboot.txt, one per line (e.g. pciex4_reset=0)
#
# How it returns: rpihello_rpi.img calls PSCI SYSTEM_RESET after three 1-second waits (CONFIG_APPRPIHELLO_REBOOT).
#   tryboot is one-time only, so the next boot returns to Linux with the original config.txt.
#   If it halts midway, a person power-cycles it (a power cut clears the tryboot request, and it boots with the original settings).
#
# Observation: output goes to the debug UART connector (3 pins, 115200 8N1). Even without a USB serial adapter (Raspberry Pi Debug Probe
#   etc.), "returned to Linux within 1-2 minutes without human intervention" is evidence that it reached main, that timer interrupts
#   arrived, and that it could reboot via PSCI (if it halts, it does not return).
set -eu
FW=/boot/firmware
IMG=uk-rpihello.img

case "${1:-}" in
prepare)
    SRC="${2:?usage: prepare <rpihello_rpi.img> [config line ...]}"
    shift 2
    [ -f "$FW/tryboot.txt" ] && { echo "$FW/tryboot.txt already exists — check its contents, then run clean"; exit 1; }
    head -c 64 "$SRC" | tail -c 8 | grep -q 'ARMd' || { echo "$SRC is not a Linux arm64 Image"; exit 1; }
    cp "$SRC" "$FW/$IMG"
    cat > "$FW/tryboot.txt" <<TXT
# P1: Unikraft bare-metal boot (tryboot, one time only) $(date -Is)
[all]
arm_64bit=1
kernel=$IMG
# Do not reject images other than Linux
os_check=0
# Enable the debug UART (uart10), and send the firmware's own log there too
enable_uart=1
uart_2ndstage=1
auto_initramfs=0
TXT
    for l in "$@"; do echo "$l" >> "$FW/tryboot.txt"; done
    sha256sum "$FW/config.txt" "$FW/cmdline.txt" "$FW/tryboot.txt" "$FW/$IMG"
    echo "Prepared. sudo reboot '0 tryboot' boots Unikraft once" ;;
clean)
    rm -f "$FW/tryboot.txt" "$FW/$IMG"
    echo "Cleaned up"
    sha256sum "$FW/config.txt" "$FW/cmdline.txt" ;;
*) echo "usage: $0 prepare <img> | clean"; exit 2 ;;
esac
