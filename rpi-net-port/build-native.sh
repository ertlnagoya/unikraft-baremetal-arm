#!/usr/bin/env bash
# build-native.sh — build main.c (the rpi-net-port server) for Linux on the Pi (native side of the comparison)
#
#   bash build-native.sh        -> native/rpinet (aarch64, statically linked)
#
# Uses native/compat/ instead of the Unikraft headers. Flags are the same as the Unikraft build: -O2 -mcpu=cortex-a72.
# The feature that finishes after a fixed number of seconds is not used (CONFIG_APPRPINET_RUN_SECONDS=0)
set -eu
cd "$(dirname "$0")"
docker run --rm -v "$PWD":/w -w /w uk-build:trixie bash -euc '
gcc -O2 -fno-omit-frame-pointer -mcpu=cortex-a72 -static -I native/compat \
    -DCONFIG_APPRPINET_RUN_SECONDS=0 -DRPINET_NATIVE -o native/rpinet main.c
gcc --version | head -1'
ls -l native/rpinet
