#!/usr/bin/env bash
# build.sh — build an application of mcu-m4-port for QEMU mps2-an386 (Docker, arm-none-eabi-gcc)
#
#   bash build.sh [defconfig] [app]     (defaults: mps2-an386, hello)
#
# app is a directory app-<app>/ with defconfigs/<defconfig>. The whole repository is mounted,
# so app-sqlite can use the SQLite sources of ../rpi-sqlite-port/src (fetch-sources.sh there).
# Prerequisite: workdir/unikraft has been prepared with bash setup-workdir.sh
# Output: build-artifacts/<app>_<defconfig>.elf (loaded by qemu-system-arm -kernel)
# Variants for comparisons: VARIANT=<name> EXTRA="CONFIG_A=y CONFIG_B=y" builds the defconfig with
# those lines added (a later line wins in Kconfig), into build-artifacts/<app>_<defconfig>-<name>.elf;
# run-qemu.sh and the tests then take <defconfig>-<name> as the defconfig
VARIANT="${VARIANT:-}"
EXTRA="${EXTRA:-}"
set -eu
cd "$(dirname "$0")"
NAME="${1:-mps2-an386}"
APP="${2:-hello}"
DEFC="app-$APP/defconfigs/$NAME"
[ -f "$DEFC" ] || { echo "no $DEFC"; exit 1; }
if [ -n "$VARIANT" ]; then
    mkdir -p workdir/defconfigs
    { cat "$DEFC"; echo "# variant $VARIANT"; for l in $EXTRA; do echo "$l"; done; } > "workdir/defconfigs/$APP-$NAME-$VARIANT"
    DEFC="workdir/defconfigs/$APP-$NAME-$VARIANT"
    NAME="$NAME-$VARIANT"
fi
docker image inspect uk-build-m:trixie >/dev/null 2>&1 || docker build -q -t uk-build-m:trixie -f Dockerfile.build .
# External libraries: lib-tlsf, lib-lwip and lib-musl when the defconfig uses them
# (musl before lwIP, as in rpi-nginx-port: lwIP's include/sys/socket.h is for libcs without one)
LIBS=
grep -q '^CONFIG_LIBMUSL=y' "$DEFC" && LIBS=/r/mcu-m4-port/workdir/libs/musl
grep -q '^CONFIG_LIBTLSF=y' "$DEFC" && LIBS=${LIBS:+$LIBS:}/r/mcu-m4-port/workdir/libs/tlsf
grep -q '^CONFIG_LIBLWIP=y' "$DEFC" && LIBS=${LIBS:+$LIBS:}/r/mcu-m4-port/workdir/libs/lwip
mkdir -p build-artifacts
# Files the application embeds (app-nginx: the initrd with nginx.conf and index.html)
[ -x "app-$APP/mkinitrd.sh" ] && "app-$APP/mkinitrd.sh"
# app-nginx reads ../app-ports/nginx-port, which is inside the mounted tree
UIMOUNT=
docker run --rm -v "$(cd .. && pwd)":/r $UIMOUNT -w /r/mcu-m4-port uk-build-m:trixie bash -euc "
    git config --global --add safe.directory '*'
    W=/r/mcu-m4-port
    B=\$W/workdir/build-$APP-$NAME
    mkdir -p \$B
    UKMAKE=\"make -C \$W/workdir/unikraft A=\$W/app-$APP P=\$W/plat-mps2 L=$LIBS O=\$B C=\$B/.config\"
    \$UKMAKE defconfig UK_DEFCONFIG=\$W/$DEFC >/dev/null
    \$UKMAKE -j\$(nproc) ${V:+V=1} ${K:+-k}
"
B="workdir/build-$APP-$NAME"
cp "$B/$(sed -n 's/^CONFIG_UK_NAME="\(.*\)"/\1/p' "$B/.config")_mps2-arm.dbg" "build-artifacts/${APP}_$NAME.elf"
ls -la "build-artifacts/${APP}_$NAME.elf"
