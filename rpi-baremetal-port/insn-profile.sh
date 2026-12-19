#!/usr/bin/env bash
# insn-profile.sh — count executed instructions per function in speedtest1, and compare Unikraft and native
#
#   bash insn-profile.sh [config ...]      (default: qemu-virt-tlsf-asmstr-quiet qemu-virt-quiet)
#
# Unikraft: run on QEMU on the Mac (TCG, -cpu cortex-a76) with the TCG plugin tools/insncount.so attached,
#   counting executed instructions per TB. Assign them to functions using nm symbols (tools/insn-profile.py). The instruction count
#   does not depend on CPU speed, so counting with TCG gives the same as real hardware (including boot processing).
# Native: in Docker arm64 Debian trixie, run native/speedtest1 (../rpi-sqlite-port/build-native.sh)
#   under valgrind --tool=callgrind. Only user-space instructions; the kernel part is not included.
#   glibc memcpy etc. choose the implementation by looking at the CPU (ifunc), so it may be a different implementation from the one on the Pi 5 A76.
# The amount is speedtest1 --size SIZE (default 20). Guest RAM is 512 MiB (3 GiB for the KVM measurements), so the part where TLSF
# fills RAM with 0 at boot (memset) is smaller than on KVM. Records go to evidence/insn-profile-<datetime>/
set -eu
cd "$(dirname "$0")"
SQ=../rpi-sqlite-port
SIZE="${SIZE:-20}"
A="--memdb --size $SIZE --testset main"
O="evidence/insn-profile-$(date +%Y%m%d-%H%M)"
mkdir -p "$O"
[ $# -gt 0 ] || set -- qemu-virt-tlsf-asmstr-quiet qemu-virt-quiet

# Build the plugin (qemu-plugin.h of Homebrew QEMU, and glib)
G=$(ls -d /opt/homebrew/Cellar/glib/*/ | tail -1)
cc -O2 -shared -fPIC -undefined dynamic_lookup -I"${G}include/glib-2.0" -I"${G}lib/glib-2.0/include" \
    -I/opt/homebrew/include -o tools/insncount.so tools/insncount.c -L"${G}lib" -lglib-2.0

echo "# insn-profile size=$SIZE $(date '+%Y-%m-%d %H:%M') $(qemu-system-aarch64 --version | head -1)" > "$O/README.txt"
for c in "$@"; do
    qemu-system-aarch64 -accel tcg -cpu cortex-a76 -M virt -smp 1 -m 512M -display none -monitor none \
        -no-reboot -net none -serial stdio -kernel $SQ/build-artifacts/sqlite_$c.img \
        -append "speedtest1 -- $A" -plugin tools/insncount.so,out="$O/tb-$c.txt" 2>&1 |
        tr -d '\r\0' | grep -a "P2: done" | tee -a "$O/README.txt"
    docker run --rm -v "$PWD/..":/w -w /w uk-build:trixie nm -n "rpi-sqlite-port/build/$c/rpi-sqlite-port_qemu-arm64.dbg" > "$O/nm-$c.txt"
    python3 tools/insn-profile.py uk "$O/tb-$c.txt" "$O/nm-$c.txt" > "$O/func-$c.tsv"
    gzip -9f "$O/tb-$c.txt" "$O/nm-$c.txt"
done

docker run --rm -v "$PWD/$SQ/native":/n:ro -v "$PWD/$O":/o debian:trixie bash -c "
apt-get -qq update >/dev/null && apt-get -qq install -y valgrind >/dev/null 2>&1
cd /tmp && valgrind --tool=callgrind --callgrind-out-file=/o/callgrind.out /n/speedtest1 $A > /o/native-stdout.txt 2>/o/native-valgrind.txt
callgrind_annotate --inclusive=no --threshold=100 /o/callgrind.out > /o/native-annotate.txt
valgrind --version >> /o/README.txt"
python3 tools/insn-profile.py native "$O/native-annotate.txt" > "$O/func-native.tsv"
gzip -9f "$O/callgrind.out"
for c in "$@"; do
    python3 tools/insn-profile.py compare "$O/func-$c.tsv" "$O/func-native.tsv" 40 > "$O/compare-$c.txt"
    echo "== $c"; head -12 "$O/compare-$c.txt"
done
