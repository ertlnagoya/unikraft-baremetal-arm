#!/usr/bin/env bash
# bench-m1.sh — run speedtest1 (size 400, --memdb) in 3 ways on the same Mac (M1)
#   1 native macOS  2 Unikraft + QEMU/HVF  3 Unikraft + Virtualization.framework (vzboot)
# All 3 read speedtest1's TOTAL. The 2 virtual machines also report host-wall from start to exit
set -u
cd "$(dirname "$0")/.."
REPS="${REPS:-5}"
ARGS="--memdb --size 400 --testset main"
now() { python3 -c 'import time;print("%.3f"%time.time())'; }
[ "${SKIP_NATIVE:-0}" = 1 ] || for r in $(seq "$REPS"); do
    t=$(rpi-sqlite-port/native/speedtest1-macos $ARGS /tmp/st.db 2>&1 | sed -nE 's/.*TOTAL[.]+ *([0-9]+\.[0-9]+)s.*/\1/p')
    echo "native-macos rep=$r total=$t"
done
for r in $(seq "$REPS"); do
    # Stop when "Shutting down" is seen. Before LIBUKBOOT_MAINTHREAD was added, the guest's exit handling hung and
    # QEMU did not exit (reported upstream). Now QEMU exits by itself, but the watcher is kept just in case
    L=$(mktemp); s=$(now)
    qemu-system-aarch64 -accel hvf -cpu host -M virt -smp 1 -m 2G -display none -monitor none -no-reboot -net none \
        -serial file:$L -kernel rpi-sqlite-port/build-artifacts/sqlite_qemu-virt-buddy.img -append "speedtest1 -- $ARGS" 2>/dev/null &
    P=$!
    while ! grep -aq "Shutting down" $L 2>/dev/null; do sleep 0.05; kill -0 $P 2>/dev/null || break; done
    e=$(now); kill $P 2>/dev/null; wait $P 2>/dev/null
    t=$(tr -d '\r\0' < $L | sed -nE 's/.*TOTAL[.]+ *([0-9]+\.[0-9]+)s.*/\1/p')
    w=$(tr -d '\r\0' < $L | grep -ao "rc=[0-9]* wall=[0-9]* ms")
    echo "qemu-hvf rep=$r total=$t $w host-wall=$(python3 -c "print('%.2f'%($e-$s))")"
    rm -f $L
done
# VZ also reads speedtest1's TOTAL printed on the virtio console (diffs 18-20). wall is from vzboot start to exit
for r in $(seq "$REPS"); do
    L=$(mktemp); s=$(now)
    mac-vz-port/bin/vzboot rpi-sqlite-port/build-artifacts/sqlite_vz-buddy.img --cmdline "speedtest1 -- $ARGS" --mem 2048 --timeout 300 < /dev/null > $L 2>&1
    e=$(now)
    t=$(tr -d '\r' < $L | sed -nE 's/.*TOTAL[.]+ *([0-9]+\.[0-9]+)s.*/\1/p')
    w=$(tr -d '\r' < $L | grep -ao "rc=[0-9]* wall=[0-9]* ms")
    echo "vz rep=$r total=$t $w host-wall=$(python3 -c "print('%.2f'%($e-$s))")"
    rm -f $L
done
