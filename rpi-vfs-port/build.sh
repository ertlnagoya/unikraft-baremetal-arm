#!/usr/bin/env bash
# build.sh — build rpi-vfs-port images per defconfig (arm64 Debian in Docker)
#
#   bash build.sh qemu-virt      for QEMU/KVM
#   bash build.sh rpi            Pi 5 bare metal (results in RAM, reboots when done)
#
# Prerequisite: bash setup-workdir.sh has been run in ../rpi-baremetal-port (Unikraft, lib-musl, lib-tlsf).
# Output: build-artifacts/vfs_<defconfig>.img and .dbg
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
docker run --rm -v "$PWD/..":/w -w /w/rpi-vfs-port uk-build:trixie bash -euc "
    git config --global --add safe.directory '*'
    B=/w/rpi-vfs-port/build/$NAME
    mkdir -p \$B
    UKMAKE=\"make -C /w/rpi-baremetal-port/workdir/unikraft A=/w/rpi-vfs-port L=$LIBS O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=/w/rpi-vfs-port/defconfigs/$NAME >/dev/null
    \$UKMAKE -j\$(nproc)
"
B="build/$NAME"
IMG=$(ls "$B"/*_rpi-arm64 "$B"/*_qemu-arm64 2>/dev/null | grep -v '\.dbg$' | head -1)
cp "$IMG" "build-artifacts/vfs_$NAME.img"
cp "$IMG.dbg" "build-artifacts/vfs_$NAME.dbg"
ls -l "build-artifacts/vfs_$NAME.img"
