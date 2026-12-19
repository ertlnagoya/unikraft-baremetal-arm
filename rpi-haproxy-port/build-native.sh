#!/usr/bin/env bash
# build-native.sh — native side of the comparison: the same haproxy sources, source list, include paths and app flags as
# ../app-ports/haproxy-port, for Linux (glibc, statically linked, -O2 -mcpu=cortex-a72), with ../rpi-baremetal-port/tools/build-native-port.sh
#
#   bash build-native.sh        → native/haproxy
# No adjustment
set -eu
cd "$(dirname "$0")"
bash ../rpi-baremetal-port/tools/build-native-port.sh haproxy "$PWD/native/haproxy"
