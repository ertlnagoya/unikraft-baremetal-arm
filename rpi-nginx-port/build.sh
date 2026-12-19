#!/usr/bin/env bash
# build.sh — build rpi-nginx-port images per defconfig (arm64 Debian in Docker)
#
#   bash build.sh rpi          Pi 5 bare metal (rp1gem.c, interrupts, DHCP. Reboots after CONFIG_APPRPINET_RUN_SECONDS)
#   bash build.sh qemu-virt    for QEMU/KVM (virtio-net-pci)
#
# The nginx sources are app-ports/nginx-port (libnginx/ uses its source list as is and replaces only Config.uk.
# nginx-port itself is not modified). The configuration and HTML are
# built into initrd.cpio from root/ and embedded in the image (bare metal cannot be given an initrd, so KVM does the same).
# root/html/1m.bin (1 MiB, for bandwidth measurement) is created here. If root-<defconfig>/ exists, its contents are overlaid on root/.
# Prerequisite: bash setup-workdir.sh has been run in ../rpi-baremetal-port. ../app-ports/nginx-port
# Output: build-artifacts/nginx_<defconfig>.img and .dbg
set -eu
cd "$(dirname "$0")"
NAME="${1:?usage: build.sh <defconfig>}"
[ -f "defconfigs/$NAME" ] || { echo "no defconfigs/$NAME"; exit 1; }
NP="$(cd ../app-ports/nginx-port && pwd)"
[ -f "$NP/Makefile.uk" ] || { echo "no $NP/Makefile.uk"; exit 1; }
head -c 1048576 /dev/zero > root/html/1m.bin
rm -rf build/initrd		# do not keep overlays from the previous defconfig (root-<defconfig>/) or /dev
mkdir -p root/logs build-artifacts build/initrd/usr/local/nginx
rsync -a --delete root/ build/initrd/usr/local/nginx/	# place under nginx's default prefix /usr/local/nginx/
# If root-<defconfig>/ exists, overlay it (rpi-demo: config that logs requests to /dev/stdout, and the demo page). /dev is where devfs is mounted
if [ -d "root-$NAME" ]; then
    rsync -a "root-$NAME/" build/initrd/usr/local/nginx/
    mkdir -p build/initrd/dev
fi
(cd build/initrd && find . | LC_ALL=C sort | cpio -o -H newc --quiet) > initrd.cpio
ln -sfn /np/src libnginx/src		# points to nginx-port/src inside Docker (a broken link outside)
# External libraries: musl, lwIP and the nginx wrapper always. TLSF only when the defconfig uses it (same as ../rpi-net-port/build.sh)
LIBS=/w/rpi-baremetal-port/workdir/libs/musl:/w/rpi-baremetal-port/workdir/libs/lwip:/w/rpi-nginx-port/libnginx
if grep -q '^CONFIG_LIBTLSF=y' "defconfigs/$NAME"; then
    [ -d ../rpi-baremetal-port/workdir/libs/tlsf ] || { echo "no ../rpi-baremetal-port/workdir/libs/tlsf (clone unikraft/lib-tlsf and apply patches-tlsf/)"; exit 1; }
    LIBS=$LIBS:/w/rpi-baremetal-port/workdir/libs/tlsf
fi
docker run --rm -v "$PWD/..":/w -v "$NP":/np:ro -w /w/rpi-nginx-port uk-build:trixie bash -euc "
    git config --global --add safe.directory '*'
    B=/w/rpi-nginx-port/build/$NAME
    mkdir -p \$B
    UKMAKE=\"make -C /w/rpi-baremetal-port/workdir/unikraft A=/w/rpi-nginx-port L=$LIBS O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=/w/rpi-nginx-port/defconfigs/$NAME >/dev/null
    \$UKMAKE -j\$(nproc)
"
B="build/$NAME"
# lwIP sources are extracted and patched at the first build, so patches added later (patches/0015, TIME_WAIT limit) are not applied
# to existing build dirs. Prevent the setting from silently having no effect (if not applied, delete build/<defconfig>/liblwip)
if grep -q '^CONFIG_LWIP_TCP_TIMEWAIT_MAX=[1-9]' "$B/.config" &&
   ! grep -q LWIP_TCP_TIMEWAIT_MAX "$B"/liblwip/origin/fork-lwip-*/src/core/tcp.c; then
    echo "lwIP in $B lacks patches/0015 (TIME_WAIT limit); remove $B/liblwip and build again"; exit 1
fi
IMG=$(ls "$B"/*_rpi-arm64 "$B"/*_qemu-arm64 2>/dev/null | grep -v '\.dbg$' | head -1)
cp "$IMG" "build-artifacts/nginx_$NAME.img"
cp "$IMG.dbg" "build-artifacts/nginx_$NAME.dbg"
ls -l "build-artifacts/nginx_$NAME.img"
