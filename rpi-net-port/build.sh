#!/usr/bin/env bash
# build.sh — build rpi-net-port (lwIP server) images per defconfig (arm64 Debian in Docker)
#
#   bash build.sh qemu-virt      for QEMU virt (virtio-net-pci)
#   bash build.sh fc             for Firecracker (virtio-mmio)
#   bash build.sh vz             for macOS Virtualization.framework (modern virtio-net-pci, console is virtio console)
#   bash build.sh rpi            Pi 5 bare metal (RP1 Ethernet, rp1gem.c, DHCP. Reboots after 120 seconds)
#   bash build.sh rpi-static     same, with a static address (edit 192.0.2.10/24 in defconfigs/rpi-static for your network)
#
# Prerequisite: bash setup-workdir.sh has been run in ../rpi-baremetal-port (Unikraft, lib-musl, lib-lwip).
# lib-lwip fetches the lwIP tarball at build time (first time only)
# Output: build-artifacts/net_<defconfig>.img (Linux arm64 Image format) and .dbg
set -eu
cd "$(dirname "$0")"
NAME="${1:?usage: build.sh <defconfig>}"
[ -f "defconfigs/$NAME" ] || { echo "no defconfigs/$NAME"; exit 1; }
[ -f ../rpi-baremetal-port/workdir/unikraft/Makefile ] || { echo "run ../rpi-baremetal-port/setup-workdir.sh first"; exit 1; }
[ -d ../rpi-baremetal-port/workdir/libs/musl ] && [ -d ../rpi-baremetal-port/workdir/libs/lwip ] || { echo "no lib-musl or lib-lwip in ../rpi-baremetal-port/workdir/libs (re-run setup-workdir.sh)"; exit 1; }
docker image inspect uk-build:trixie >/dev/null 2>&1 || docker build -q -t uk-build:trixie -f ../rpi-baremetal-port/Dockerfile.build ../rpi-baremetal-port
mkdir -p build-artifacts
# Mount the repository root at /w (the Unikraft copy is in the neighboring rpi-baremetal-port)
# External libraries: musl always. TLSF only when the defconfig uses it (../rpi-baremetal-port/workdir/libs/tlsf,
# unikraft/lib-tlsf with patches-tlsf/ applied. The TLSF 2.4.6 core comes from ../tools/fetch-lib-sources.sh)
LIBS=/w/rpi-baremetal-port/workdir/libs/musl:/w/rpi-baremetal-port/workdir/libs/lwip
if grep -q '^CONFIG_LIBTLSF=y' "defconfigs/$NAME"; then
    [ -d ../rpi-baremetal-port/workdir/libs/tlsf ] || { echo "no ../rpi-baremetal-port/workdir/libs/tlsf (clone unikraft/lib-tlsf and apply patches-tlsf/)"; exit 1; }
    LIBS=$LIBS:/w/rpi-baremetal-port/workdir/libs/tlsf
fi
docker run --rm -v "$PWD/..":/w -w /w/rpi-net-port uk-build:trixie bash -euc "
    git config --global --add safe.directory '*'
    B=/w/rpi-net-port/build/$NAME
    mkdir -p \$B
    UKMAKE=\"make -C /w/rpi-baremetal-port/workdir/unikraft A=/w/rpi-net-port L=$LIBS O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=/w/rpi-net-port/defconfigs/$NAME >/dev/null
    \$UKMAKE -j\$(nproc)
"
B="build/$NAME"
# lwIP sources are extracted and patched at the first build, so patches added later (patches-lwip/0004, TIME_WAIT limit) are not
# applied to existing build dirs. Prevent the setting from silently having no effect (as ../rpi-nginx-port/build.sh)
if grep -q '^CONFIG_LWIP_TCP_TIMEWAIT_MAX=[1-9]' "$B/.config" &&
   ! grep -q LWIP_TCP_TIMEWAIT_MAX "$B"/liblwip/origin/fork-lwip-*/src/core/tcp.c; then
    echo "lwIP in $B lacks patches-lwip/0004 (TIME_WAIT limit); remove $B/liblwip and build again"; exit 1
fi
IMG=$(ls "$B"/*_rpi-arm64 "$B"/*_qemu-arm64 "$B"/*_fc-arm64 "$B"/*_vz-arm64 2>/dev/null | grep -v '\.dbg$' | head -1)
cp "$IMG" "build-artifacts/net_$NAME.img"
cp "$IMG.dbg" "build-artifacts/net_$NAME.dbg"
ls -la "build-artifacts/net_$NAME.img"
