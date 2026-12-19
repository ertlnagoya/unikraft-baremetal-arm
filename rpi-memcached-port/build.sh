#!/usr/bin/env bash
# build.sh — build rpi-memcached-port images per defconfig (arm64 Debian in Docker)
#
#   bash build.sh rpi          Pi 5 bare metal (rp1gem.c, interrupts, DHCP. Reboots after CONFIG_APPRPINET_RUN_SECONDS)
#   bash build.sh qemu-virt    for QEMU/KVM (virtio-net-pci)
#
# The memcached sources are app-ports/memcached-port (libmemcached/ uses its source list as is and replaces only
# Config.uk. memcached-port itself is not modified).
# Prerequisite: bash setup-workdir.sh has been run in ../rpi-baremetal-port. ../app-ports/memcached-port
# Output: build-artifacts/memcached_<defconfig>.img and .dbg
set -eu
cd "$(dirname "$0")"
NAME="${1:?usage: build.sh <defconfig>}"
[ -f "defconfigs/$NAME" ] || { echo "no defconfigs/$NAME"; exit 1; }
XP="$(cd ../app-ports/memcached-port && pwd)"
[ -f "$XP/Makefile.uk" ] || { echo "no $XP/Makefile.uk"; exit 1; }
mkdir -p build-artifacts
ln -sfn /xp/src libmemcached/src		# points to memcached-port/src inside Docker (a broken link outside)
# External libraries: musl, lwIP and the memcached wrapper always. TLSF only when the defconfig uses it (same as ../rpi-net-port/build.sh)
LIBS=/w/rpi-baremetal-port/workdir/libs/musl:/w/rpi-baremetal-port/workdir/libs/lwip:/w/rpi-memcached-port/libmemcached
if grep -q '^CONFIG_LIBTLSF=y' "defconfigs/$NAME"; then
    [ -d ../rpi-baremetal-port/workdir/libs/tlsf ] || { echo "no ../rpi-baremetal-port/workdir/libs/tlsf (clone unikraft/lib-tlsf and apply patches-tlsf/)"; exit 1; }
    LIBS=$LIBS:/w/rpi-baremetal-port/workdir/libs/tlsf
fi
docker run --rm -v "$PWD/..":/w -v "$XP":/xp:ro -w /w/rpi-memcached-port uk-build:trixie bash -euc "
    git config --global --add safe.directory '*'
    B=/w/rpi-memcached-port/build/$NAME
    mkdir -p \$B
    UKMAKE=\"make -C /w/rpi-baremetal-port/workdir/unikraft A=/w/rpi-memcached-port L=$LIBS O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=/w/rpi-memcached-port/defconfigs/$NAME >/dev/null
    \$UKMAKE -j\$(nproc)
"
B="build/$NAME"
IMG=$(ls "$B"/*_rpi-arm64 "$B"/*_qemu-arm64 2>/dev/null | grep -v '\.dbg$' | head -1)
cp "$IMG" "build-artifacts/memcached_$NAME.img"
cp "$IMG.dbg" "build-artifacts/memcached_$NAME.dbg"
ls -l "build-artifacts/memcached_$NAME.img"
