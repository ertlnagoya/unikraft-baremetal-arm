#!/usr/bin/env bash
# build.sh — build rpi-dnsmasq-port images per defconfig (arm64 Debian in Docker)
#
#   bash build.sh rpi          Pi 5 bare metal (rp1gem.c, interrupts, DHCP. Reboots after CONFIG_APPRPINET_RUN_SECONDS)
#   bash build.sh qemu-virt    for QEMU/KVM (virtio-net-pci)
#
# The dnsmasq sources are app-ports/dnsmasq-port (libdnsmasq/ uses its source list as is and replaces only
# Config.uk. dnsmasq-port itself is not modified).
# Prerequisite: bash setup-workdir.sh has been run in ../rpi-baremetal-port. ../app-ports/dnsmasq-port
# Output: build-artifacts/dnsmasq_<defconfig>.img and .dbg
set -eu
cd "$(dirname "$0")"
NAME="${1:?usage: build.sh <defconfig>}"
[ -f "defconfigs/$NAME" ] || { echo "no defconfigs/$NAME"; exit 1; }
XP="$(cd ../app-ports/dnsmasq-port && pwd)"
[ -f "$XP/Makefile.uk" ] || { echo "no $XP/Makefile.uk"; exit 1; }
mkdir -p build-artifacts
ln -sfn /xp/src libdnsmasq/src		# points to dnsmasq-port/src inside Docker (a broken link outside)
ln -sfn /xp/shim libdnsmasq/shim		# points to dnsmasq-port/shim inside Docker (a broken link outside)
# External libraries: musl, lwIP and the dnsmasq wrapper always. TLSF only when the defconfig uses it (same as ../rpi-net-port/build.sh)
LIBS=/w/rpi-baremetal-port/workdir/libs/musl:/w/rpi-baremetal-port/workdir/libs/lwip:/w/rpi-dnsmasq-port/libdnsmasq
if grep -q '^CONFIG_LIBTLSF=y' "defconfigs/$NAME"; then
    [ -d ../rpi-baremetal-port/workdir/libs/tlsf ] || { echo "no ../rpi-baremetal-port/workdir/libs/tlsf (clone unikraft/lib-tlsf and apply patches-tlsf/)"; exit 1; }
    LIBS=$LIBS:/w/rpi-baremetal-port/workdir/libs/tlsf
fi
docker run --rm -v "$PWD/..":/w -v "$XP":/xp:ro -w /w/rpi-dnsmasq-port uk-build:trixie bash -euc "
    git config --global --add safe.directory '*'
    B=/w/rpi-dnsmasq-port/build/$NAME
    mkdir -p \$B
    UKMAKE=\"make -C /w/rpi-baremetal-port/workdir/unikraft A=/w/rpi-dnsmasq-port L=$LIBS O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=/w/rpi-dnsmasq-port/defconfigs/$NAME >/dev/null
    \$UKMAKE -j\$(nproc)
"
B="build/$NAME"
IMG=$(ls "$B"/*_rpi-arm64 "$B"/*_qemu-arm64 2>/dev/null | grep -v '\.dbg$' | head -1)
cp "$IMG" "build-artifacts/dnsmasq_$NAME.img"
cp "$IMG.dbg" "build-artifacts/dnsmasq_$NAME.dbg"
ls -l "build-artifacts/dnsmasq_$NAME.img"
