#!/usr/bin/env bash
# build.sh — build rpi-lighttpd-port images per defconfig (arm64 Debian in Docker)
#
#   bash build.sh rpi          Pi 5 bare metal (rp1gem.c, interrupts, DHCP. Reboots after CONFIG_APPRPINET_RUN_SECONDS)
#   bash build.sh qemu-virt    for QEMU/KVM (virtio-net-pci)
#
# The lighttpd sources are app-ports/lighttpd-port (liblighttpd/ uses its source list as is and replaces only
# Config.uk. lighttpd-port itself is not modified).
# Prerequisite: bash setup-workdir.sh has been run in ../rpi-baremetal-port. ../app-ports/lighttpd-port
# Output: build-artifacts/lighttpd_<defconfig>.img and .dbg
set -eu
cd "$(dirname "$0")"
NAME="${1:?usage: build.sh <defconfig>}"
[ -f "defconfigs/$NAME" ] || { echo "no defconfigs/$NAME"; exit 1; }
XP="$(cd ../app-ports/lighttpd-port && pwd)"
[ -f "$XP/Makefile.uk" ] || { echo "no $XP/Makefile.uk"; exit 1; }
mkdir -p build-artifacts
# The files of lighttpd-port/initrd (configuration, pages) are embedded in the image (bare metal cannot be given an initrd; KVM does the
# same). If root-<defconfig>/ exists, its contents are laid over them (e.g. the HAProxy backend on the LAN)
rm -rf build/initrd && mkdir -p build/initrd
cp -R "$XP/initrd/." build/initrd/
if [ -d "root-$NAME" ]; then cp -R "root-$NAME/." build/initrd/; fi
(cd build/initrd && find . | LC_ALL=C sort | cpio -o -H newc --quiet) > initrd.cpio
ln -sfn /xp/src liblighttpd/src		# points to lighttpd-port/src inside Docker (a broken link outside)
ln -sfn /xp/src-glue liblighttpd/src-glue		# points to lighttpd-port/src-glue inside Docker (a broken link outside)
# External libraries: musl, lwIP and the lighttpd wrapper always. TLSF only when the defconfig uses it (same as ../rpi-net-port/build.sh)
LIBS=/w/rpi-baremetal-port/workdir/libs/musl:/w/rpi-baremetal-port/workdir/libs/lwip:/w/rpi-lighttpd-port/liblighttpd
if grep -q '^CONFIG_LIBTLSF=y' "defconfigs/$NAME"; then
    [ -d ../rpi-baremetal-port/workdir/libs/tlsf ] || { echo "no ../rpi-baremetal-port/workdir/libs/tlsf (clone unikraft/lib-tlsf and apply patches-tlsf/)"; exit 1; }
    LIBS=$LIBS:/w/rpi-baremetal-port/workdir/libs/tlsf
fi
docker run --rm -v "$PWD/..":/w -v "$XP":/xp:ro -w /w/rpi-lighttpd-port uk-build:trixie bash -euc "
    git config --global --add safe.directory '*'
    B=/w/rpi-lighttpd-port/build/$NAME
    mkdir -p \$B
    UKMAKE=\"make -C /w/rpi-baremetal-port/workdir/unikraft A=/w/rpi-lighttpd-port L=$LIBS O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=/w/rpi-lighttpd-port/defconfigs/$NAME >/dev/null
    \$UKMAKE -j\$(nproc)
"
B="build/$NAME"
IMG=$(ls "$B"/*_rpi-arm64 "$B"/*_qemu-arm64 2>/dev/null | grep -v '\.dbg$' | head -1)
cp "$IMG" "build-artifacts/lighttpd_$NAME.img"
cp "$IMG.dbg" "build-artifacts/lighttpd_$NAME.dbg"
ls -l "build-artifacts/lighttpd_$NAME.img"
