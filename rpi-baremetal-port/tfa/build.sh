#!/usr/bin/env bash
# build.sh — build the Pi 5 TF-A (bl31) used in ARM_NATIVE_BENCHMARK §4.9, in the arm64 Debian of Docker
#
#   bash tfa/build.sh            -> build-artifacts/uk-bl31-stock.bin and uk-bl31-actlr.bin
#
# Source: raspberrypi/arm-trusted-firmware, branch bcm2712, commit 96922f8 (2026-09-29).
# uk-bl31-stock.bin is that source unchanged. uk-bl31-actlr.bin adds 01-actlr-ectlren-clusterpmuen.diff, which sets
# ACTLR_EL3 and ACTLR_EL2 bits 1 (ECTLREN) and 12 (CLUSTERPMUEN) in the reset handler, so that EL2 and EL1 can
# write CPUECTLR_EL1 and the DSU PMU. Use on the Pi only through tryboot (one boot):
#   copy the .bin to /boot/firmware, then TRYBOOT_EXTRA="armstub=uk-bl31-actlr.bin" bash pi-checkpoints.sh <img>
# If the stub does not boot, the Pi hangs before Linux and has to be power-cycled (the watchdog is not armed yet).
set -eu
cd "$(dirname "$0")/.."
W=tfa/work
REV=96922f8
[ -d $W/src ] || git clone -q -b bcm2712 https://github.com/raspberrypi/arm-trusted-firmware.git $W/src
git -C $W/src checkout -q $REV
rm -rf $W/actlr && cp -R $W/src $W/actlr && rm -rf $W/actlr/build
git -C $W/actlr apply "$PWD/tfa/01-actlr-ectlren-clusterpmuen.diff"
docker run --rm -v "$PWD/$W":/t uk-build:trixie sh -c \
    'make -s -C /t/src PLAT=rpi5 DEBUG=0 bl31 && make -s -C /t/actlr PLAT=rpi5 DEBUG=0 bl31'
mkdir -p build-artifacts
cp $W/src/build/rpi5/release/bl31.bin build-artifacts/uk-bl31-stock.bin
cp $W/actlr/build/rpi5/release/bl31.bin build-artifacts/uk-bl31-actlr.bin
sha256sum build-artifacts/uk-bl31-stock.bin build-artifacts/uk-bl31-actlr.bin
