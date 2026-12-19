#!/usr/bin/env bash
# size-variants.sh — build images with size options and print text/data/bss (README §1.8)
#
#   bash size-variants.sh
#
# Each line builds one application with build.sh's VARIANT/EXTRA (the defconfig plus the given
# options) and prints the sizes of build-artifacts/<app>_<defconfig>-<variant>.elf:
#   os     CONFIG_OPTIMIZE_SIZE (-Os instead of -O2)
#   dce    CONFIG_OPTIMIZE_DEADELIM (-ffunction-sections -fdata-sections, --gc-sections)
#   osdce  both
#   osdcelto  both and CONFIG_OPTIMIZE_LTO (experimental in Unikraft)
# The images of the defconfigs themselves (-O2) are the reference; build them with build.sh first.
# Run the results with run-qemu.sh / test-nginx.sh <defconfig>-<variant>.
set -u
cd "$(dirname "$0")"
OS=CONFIG_OPTIMIZE_SIZE=y
DCE=CONFIG_OPTIMIZE_DEADELIM=y
LTO=CONFIG_OPTIMIZE_LTO=y
size() {	# size <elf>
    docker run --rm -v "$PWD":/m uk-build-m:trixie arm-none-eabi-size "/m/$1" | tail -1 | awk '{print $1, $2, $3}'
}
b() {		# b <app> <defconfig> <variant> <options>
    local log=workdir/size-$1-$2-$3.log
    if VARIANT=$3 EXTRA="$4" bash build.sh "$2" "$1" > "$log" 2>&1; then
        echo "$1 $2-$3: $(size "build-artifacts/$1_$2-$3.elf")"
    else
        echo "$1 $2-$3: build failed (see $log)"
    fi
}
for ref in hello_mps2-an386 hello_mps2-an386-musl sqlite_mps2-an386-musl nginx_mps2-an386; do
    [ -f "build-artifacts/$ref.elf" ] && echo "${ref%%_*} ${ref#*_} (-O2): $(size "build-artifacts/$ref.elf")"
done
b hello mps2-an386 osdce "$OS $DCE"
b hello mps2-an386-musl osdce "$OS $DCE"
b hello mps2-an386-musl osdcelto "$OS $DCE $LTO"
b sqlite mps2-an386-musl osdce "$OS $DCE"
b nginx mps2-an386 os "$OS"
b nginx mps2-an386 dce "$DCE"
b nginx mps2-an386 osdce "$OS $DCE"
b nginx mps2-an386 osdcelto "$OS $DCE $LTO"
