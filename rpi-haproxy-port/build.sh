#!/usr/bin/env bash
# build.sh — build rpi-haproxy-port images per defconfig (arm64 Debian in Docker)
#
#   bash build.sh rpi          Pi 5 bare metal (rp1gem.c, interrupts, DHCP. Reboots after CONFIG_APPRPINET_RUN_SECONDS)
#   bash build.sh qemu-virt    for QEMU/KVM (virtio-net-pci)
#
# The haproxy sources are app-ports/haproxy-port (libhaproxy/ uses its source list as is and replaces only
# Config.uk. haproxy-port itself is not modified).
# Prerequisite: bash setup-workdir.sh has been run in ../rpi-baremetal-port. ../app-ports/haproxy-port
# Output: build-artifacts/haproxy_<defconfig>.img and .dbg
set -eu
cd "$(dirname "$0")"
NAME="${1:?usage: build.sh <defconfig>}"
[ -f "defconfigs/$NAME" ] || { echo "no defconfigs/$NAME"; exit 1; }
XP="$(cd ../app-ports/haproxy-port && pwd)"
[ -f "$XP/Makefile.uk" ] || { echo "no $XP/Makefile.uk"; exit 1; }
mkdir -p build-artifacts
# The files of haproxy-port/initrd (configuration, pages) are embedded in the image (bare metal cannot be given an initrd; KVM does the
# same). root-lan/ (the HAProxy backend on the LAN, for bare metal and KVM) and then root-<defconfig>/, when they exist, are laid over them
rm -rf build/initrd && mkdir -p build/initrd
cp -R "$XP/initrd/." build/initrd/
for o in root-lan "root-$NAME"; do if [ -d "$o" ]; then cp -R "$o/." build/initrd/; fi; done
(cd build/initrd && find . | LC_ALL=C sort | cpio -o -H newc --quiet) > initrd.cpio
ln -sfn /xp/src libhaproxy/src		# points to haproxy-port/src inside Docker (a broken link outside)
ln -sfn /xp/src-glue libhaproxy/src-glue		# points to haproxy-port/src-glue inside Docker (a broken link outside)
# External libraries: musl, lwIP and the haproxy wrapper always. TLSF only when the defconfig uses it (same as ../rpi-net-port/build.sh)
LIBS=/w/rpi-baremetal-port/workdir/libs/musl:/w/rpi-baremetal-port/workdir/libs/lwip:/w/rpi-haproxy-port/libhaproxy
if grep -q '^CONFIG_LIBTLSF=y' "defconfigs/$NAME"; then
    [ -d ../rpi-baremetal-port/workdir/libs/tlsf ] || { echo "no ../rpi-baremetal-port/workdir/libs/tlsf (clone unikraft/lib-tlsf and apply patches-tlsf/)"; exit 1; }
    LIBS=$LIBS:/w/rpi-baremetal-port/workdir/libs/tlsf
fi
docker run --rm -v "$PWD/..":/w -v "$XP":/xp:ro -w /w/rpi-haproxy-port uk-build:trixie bash -euc "
    git config --global --add safe.directory '*'
    B=/w/rpi-haproxy-port/build/$NAME
    mkdir -p \$B
    UKMAKE=\"make -C /w/rpi-baremetal-port/workdir/unikraft A=/w/rpi-haproxy-port L=$LIBS O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=/w/rpi-haproxy-port/defconfigs/$NAME >/dev/null
    \$UKMAKE -j\$(nproc)
"
B="build/$NAME"
IMG=$(ls "$B"/*_rpi-arm64 "$B"/*_qemu-arm64 2>/dev/null | grep -v '\.dbg$' | head -1)
cp "$IMG" "build-artifacts/haproxy_$NAME.img"
cp "$IMG.dbg" "build-artifacts/haproxy_$NAME.dbg"
ls -l "build-artifacts/haproxy_$NAME.img"
