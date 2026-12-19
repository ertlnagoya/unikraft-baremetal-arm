#!/usr/bin/env bash
# build.sh — build rpihello for each defconfig (Docker arm64 Debian, native gcc)
#
#   bash build.sh rpi            for real hardware (reboots when finished)
#   bash build.sh rpi-noreboot   for QEMU raspi4b
#   bash build.sh qemu-virt      for QEMU virt (to check the EL2→EL1 drop)
#
# Prerequisite: workdir/unikraft has been prepared with bash setup-workdir.sh
# Output: build-artifacts/rpihello_<defconfig>.img (Linux arm64 Image format) and .dbg
set -eu
cd "$(dirname "$0")"
NAME="${1:?usage: build.sh <defconfig>}"
# Generated defconfigs (e.g. for diagnosing where it halts) are placed in workdir/defconfigs
if [ -f "defconfigs/$NAME" ]; then DEFC="defconfigs/$NAME"
elif [ -f "workdir/defconfigs/$NAME" ]; then DEFC="workdir/defconfigs/$NAME"
else echo "no defconfigs/$NAME"; exit 1; fi
docker image inspect uk-build:trixie >/dev/null 2>&1 || docker build -q -t uk-build:trixie -f Dockerfile.build .
mkdir -p build-artifacts
docker run --rm -v "$PWD":/w -v "$PWD/../rpi-net-port":/net:ro -w /w uk-build:trixie bash -euc "
    git config --global --add safe.directory '*'
    B=/w/workdir/build-$NAME
    mkdir -p \$B
    # .config is kept separate per defconfig (C=). A single one in the app directory would get mixed up
    UKMAKE=\"make -C /w/workdir/unikraft A=/w L= O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=/w/$DEFC >/dev/null
    \$UKMAKE -j\$(nproc)
"
B="workdir/build-$NAME"
IMG=$(ls "$B"/*_kvm-arm64 "$B"/*_rpi-arm64 "$B"/*_qemu-arm64 "$B"/*_fc-arm64 "$B"/*_vz-arm64 2>/dev/null | grep -v '\.dbg$' | head -1)
cp "$IMG" "build-artifacts/rpihello_$NAME.img"
cp "$IMG.dbg" "build-artifacts/rpihello_$NAME.dbg"
ls -la "build-artifacts/rpihello_$NAME.img"
