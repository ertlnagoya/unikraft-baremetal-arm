#!/usr/bin/env bash
# run-qemu.sh — run an application of mcu-m4-port on QEMU mps2-an386
#
#   bash run-qemu.sh [defconfig] [app]     (defaults: mps2-an386, hello)
#
# The image exits QEMU through semihosting, so the exit status is the one
# Unikraft shuts down with (0 after main() returns 0, 1 on a crash, 255 on an
# unexpected exception). If QEMU is still running after TIMEOUT seconds
# (default 20) it is stopped and the script exits with 124.
# Environment variables: TIMEOUT, QEMU (default qemu-system-arm), QEMU_ARGS (added to the command line,
# e.g. -nic user,hostfwd=tcp:127.0.0.1:18080-:8080 for app-net)
set -u
cd "$(dirname "$0")"
NAME="${1:-mps2-an386}"
APP="${2:-hello}"
ELF="build-artifacts/${APP}_$NAME.elf"
[ -f "$ELF" ] || { echo "no $ELF (run bash build.sh $NAME $APP first)"; exit 1; }
"${QEMU:-qemu-system-arm}" -M mps2-an386 -nographic \
    -semihosting-config enable=on,target=native -kernel "$ELF" ${QEMU_ARGS:-} &
QP=$!
# macOS has no timeout(1), and QEMU ignores SIGALRM; watch it from here
( sleep "${TIMEOUT:-20}"; kill "$QP" 2>/dev/null && echo "run-qemu: stopped after ${TIMEOUT:-20}s" >&2 ) &
WP=$!
wait "$QP"; RC=$?
kill "$WP" 2>/dev/null
[ "$RC" -eq 143 ] && RC=124
exit "$RC"
