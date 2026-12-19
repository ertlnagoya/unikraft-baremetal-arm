#!/usr/bin/env bash
# build.sh — build rpi-sd-port images per defconfig (arm64 Debian in Docker)
#
#   bash build.sh qemu-virt      for QEMU virt (virtio-blk-pci; give it a disk image with a FAT32 partition, run-qemu.sh)
#   bash build.sh rpi            Pi 5 bare metal (the SD card through rpisd.c; reboots when done)
#
# Prerequisite: bash setup-workdir.sh has been run in ../rpi-baremetal-port (Unikraft, lib-musl, lib-tlsf).
# Output: build-artifacts/sd_<defconfig>.img and .dbg
set -eu
cd "$(dirname "$0")"
NAME="${1:?usage: build.sh <defconfig>}"
[ -f "defconfigs/$NAME" ] || { echo "no defconfigs/$NAME"; exit 1; }
[ -f ../rpi-baremetal-port/workdir/unikraft/Makefile ] || { echo "run ../rpi-baremetal-port/setup-workdir.sh first"; exit 1; }
mkdir -p build-artifacts
LIBS=/w/rpi-baremetal-port/workdir/libs/musl
if grep -q '^CONFIG_LIBTLSF=y' "defconfigs/$NAME"; then
    LIBS=$LIBS:/w/rpi-baremetal-port/workdir/libs/tlsf
fi
docker run --rm -v "$PWD/..":/w -w /w/rpi-sd-port uk-build:trixie bash -euc "
    git config --global --add safe.directory '*'
    B=/w/rpi-sd-port/build/$NAME
    mkdir -p \$B
    UKMAKE=\"make -C /w/rpi-baremetal-port/workdir/unikraft A=/w/rpi-sd-port L=$LIBS O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=/w/rpi-sd-port/defconfigs/$NAME >/dev/null
    \$UKMAKE -j\$(nproc)
"
B="build/$NAME"
IMG=$(ls "$B"/*_rpi-arm64 "$B"/*_qemu-arm64 2>/dev/null | grep -v '\.dbg$' | head -1)
cp "$IMG" "build-artifacts/sd_$NAME.img"
cp "$IMG.dbg" "build-artifacts/sd_$NAME.dbg"
ls -l "build-artifacts/sd_$NAME.img"
