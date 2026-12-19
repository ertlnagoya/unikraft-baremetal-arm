#!/usr/bin/env bash
# build.sh — build rpi-redis-port images per defconfig (arm64 Debian in Docker)
#
#   bash build.sh rpi          Pi 5 bare metal (rp1gem.c, interrupts, DHCP. Reboots after CONFIG_APPRPINET_RUN_SECONDS)
#   bash build.sh qemu-virt    for QEMU/KVM (virtio-net-pci)
#
# The Redis sources are app-ports/redis-port (libredis/ uses its source list as is and replaces only
# Config.uk. redis-port itself is not modified). Redis runs with persistence off, so no files are embedded.
# Prerequisite: bash setup-workdir.sh has been run in ../rpi-baremetal-port. ../app-ports/redis-port
# Output: build-artifacts/redis_<defconfig>.img and .dbg
set -eu
cd "$(dirname "$0")"
NAME="${1:?usage: build.sh <defconfig>}"
[ -f "defconfigs/$NAME" ] || { echo "no defconfigs/$NAME"; exit 1; }
RP="$(cd ../app-ports/redis-port && pwd)"
[ -f "$RP/Makefile.uk" ] || { echo "no $RP/Makefile.uk"; exit 1; }
mkdir -p build-artifacts
ln -sfn /rp/src libredis/src		# points to redis-port/src inside Docker (a broken link outside)
# External libraries: musl, lwIP and the Redis wrapper always. TLSF only when the defconfig uses it (same as ../rpi-net-port/build.sh)
LIBS=/w/rpi-baremetal-port/workdir/libs/musl:/w/rpi-baremetal-port/workdir/libs/lwip:/w/rpi-redis-port/libredis
if grep -q '^CONFIG_LIBTLSF=y' "defconfigs/$NAME"; then
    [ -d ../rpi-baremetal-port/workdir/libs/tlsf ] || { echo "no ../rpi-baremetal-port/workdir/libs/tlsf (clone unikraft/lib-tlsf and apply patches-tlsf/)"; exit 1; }
    LIBS=$LIBS:/w/rpi-baremetal-port/workdir/libs/tlsf
fi
docker run --rm -v "$PWD/..":/w -v "$RP":/rp:ro -w /w/rpi-redis-port uk-build:trixie bash -euc "
    git config --global --add safe.directory '*'
    B=/w/rpi-redis-port/build/$NAME
    mkdir -p \$B
    UKMAKE=\"make -C /w/rpi-baremetal-port/workdir/unikraft A=/w/rpi-redis-port L=$LIBS O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=/w/rpi-redis-port/defconfigs/$NAME >/dev/null
    \$UKMAKE -j\$(nproc)
"
B="build/$NAME"
IMG=$(ls "$B"/*_rpi-arm64 "$B"/*_qemu-arm64 2>/dev/null | grep -v '\.dbg$' | head -1)
cp "$IMG" "build-artifacts/redis_$NAME.img"
cp "$IMG.dbg" "build-artifacts/redis_$NAME.dbg"
ls -l "build-artifacts/redis_$NAME.img"
