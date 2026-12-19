#!/usr/bin/env bash
# build.sh — build pse51test for QEMU virt (arm64 Debian in Docker, same image as rpi-baremetal-port)
#
#   bash build.sh workdir              Unikraft of this repository (../../../rpi-baremetal-port/workdir/unikraft)
#   bash build.sh upstream <dir>       another Unikraft tree, e.g. a clone of RELEASE-0.21.0
#   bash build.sh <name> [<dir>]       any output name; without <dir>, this repository's Unikraft
#                                      (e.g. DEFCONFIG=qemu-virt-posixmmap bash build.sh posixmmap)
#
# lib-musl is always ../../../rpi-baremetal-port/workdir/libs/musl.
# Output: build/<name>/ and build-artifacts/pse51test_<name>.img
set -eu
cd "$(dirname "$0")"
NAME="${1:?usage: build.sh workdir | upstream <unikraft dir> | <name> [<unikraft dir>]}"
ROOT=$(cd ../../.. && pwd)
DEFCONFIG=${DEFCONFIG:-qemu-virt}   # qemu-virt-upstream for upstream 0.21.0
if [ "$NAME" = upstream ]; then UK=$(cd "${2:?unikraft dir}" && pwd); else UK=$(cd "${2:-$ROOT/rpi-baremetal-port/workdir/unikraft}" && pwd); fi
docker image inspect uk-build:trixie >/dev/null 2>&1 || docker build -q -t uk-build:trixie -f "$ROOT/rpi-baremetal-port/Dockerfile.build" "$ROOT/rpi-baremetal-port"
mkdir -p build-artifacts
docker run --rm -v "$ROOT":/w -v "$UK":/uk -w /w/tools/pse51-check/app uk-build:trixie bash -euc "
    git config --global --add safe.directory '*'
    B=/w/tools/pse51-check/app/build/$NAME
    mkdir -p \$B
    UKMAKE=\"make -C /uk A=/w/tools/pse51-check/app L=/w/rpi-baremetal-port/workdir/libs/musl O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=/w/tools/pse51-check/app/defconfigs/${DEFCONFIG:-qemu-virt} >/dev/null
    \$UKMAKE -j\$(nproc)
"
IMG=$(ls build/$NAME/*_qemu-arm64 build/$NAME/*_kvm-arm64 build/$NAME/*_rpi-arm64 2>/dev/null | grep -v "\.dbg$" | head -1)
cp "$IMG" "build-artifacts/pse51test_$NAME.img"
ls -la "build-artifacts/pse51test_$NAME.img"
