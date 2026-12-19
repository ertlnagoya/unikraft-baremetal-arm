#!/usr/bin/env bash
# build-native.sh — native side of the comparison: the same lighttpd sources, source list, include paths and app flags as
# ../app-ports/lighttpd-port, for Linux (glibc, statically linked, -O2 -mcpu=cortex-a72), with ../rpi-baremetal-port/tools/build-native-port.sh
#
#   bash build-native.sh        → native/lighttpd
# No adjustment
set -eu
cd "$(dirname "$0")"
bash ../rpi-baremetal-port/tools/build-native-port.sh lighttpd "$PWD/native/lighttpd"
