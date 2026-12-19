#!/usr/bin/env bash
# build.sh — build the speedtest1 image for each defconfig (arm64 Debian in Docker)
#
#   bash build.sh rpi            for real hardware (reboots via PSCI when finished)
#   bash build.sh rpi-noreboot   for QEMU raspi4b
#   bash build.sh qemu-virt      for QEMU virt
#
# Prerequisites: bash setup-workdir.sh has been run in ../rpi-baremetal-port (Unikraft and lib-musl),
#       and bash fetch-sources.sh has been run here
# Unikraft shares the copy in rpi-baremetal-port (with diffs 01-09 applied). The musl-1.2.3
# tarball was fetched once by setup-workdir.sh (../tools/fetch-lib-sources.sh)
# Output: build-artifacts/sqlite_<defconfig>.img (Linux arm64 Image format) and .dbg
set -eu
cd "$(dirname "$0")"
NAME="${1:?usage: build.sh <defconfig>}"
[ -f "defconfigs/$NAME" ] || { echo "no defconfigs/$NAME"; exit 1; }
[ -f ../rpi-baremetal-port/workdir/unikraft/Makefile ] || { echo "run ../rpi-baremetal-port/setup-workdir.sh first"; exit 1; }
[ -d ../rpi-baremetal-port/workdir/libs/musl ] || { echo "no ../rpi-baremetal-port/workdir/libs/musl (re-run setup-workdir.sh)"; exit 1; }
[ -f src/sqlite3.c ] || { echo "run fetch-sources.sh first"; exit 1; }
docker image inspect uk-build:trixie >/dev/null 2>&1 || docker build -q -t uk-build:trixie -f ../rpi-baremetal-port/Dockerfile.build ../rpi-baremetal-port
mkdir -p build-artifacts
# Mount the repository root at /w (the Unikraft copy is in the neighboring rpi-baremetal-port)
# External libraries: musl always. TLSF only when the defconfig uses it (../rpi-baremetal-port/workdir/libs/tlsf,
# unikraft/lib-tlsf with patches-tlsf/ applied. The TLSF 2.4.6 core comes from ../tools/fetch-lib-sources.sh)
LIBS=/w/rpi-baremetal-port/workdir/libs/musl
if grep -q '^CONFIG_LIBTLSF=y' "defconfigs/$NAME"; then
    [ -d ../rpi-baremetal-port/workdir/libs/tlsf ] || { echo "no ../rpi-baremetal-port/workdir/libs/tlsf (clone unikraft/lib-tlsf and apply patches-tlsf/)"; exit 1; }
    LIBS=$LIBS:/w/rpi-baremetal-port/workdir/libs/tlsf
fi
docker run --rm -v "$PWD/..":/w -w /w/rpi-sqlite-port uk-build:trixie bash -euc "
    git config --global --add safe.directory '*'
    B=/w/rpi-sqlite-port/build/$NAME
    mkdir -p \$B
    UKMAKE=\"make -C /w/rpi-baremetal-port/workdir/unikraft A=/w/rpi-sqlite-port L=$LIBS O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=/w/rpi-sqlite-port/defconfigs/$NAME >/dev/null
    \$UKMAKE -j\$(nproc)
"
B="build/$NAME"
IMG=$(ls "$B"/*_rpi-arm64 "$B"/*_qemu-arm64 "$B"/*_fc-arm64 "$B"/*_vz-arm64 2>/dev/null | grep -v '\.dbg$' | head -1)
cp "$IMG" "build-artifacts/sqlite_$NAME.img"
cp "$IMG.dbg" "build-artifacts/sqlite_$NAME.dbg"
ls -la "build-artifacts/sqlite_$NAME.img"
