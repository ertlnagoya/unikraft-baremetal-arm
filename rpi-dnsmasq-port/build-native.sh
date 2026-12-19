#!/usr/bin/env bash
# build-native.sh — native side of the comparison: the same dnsmasq sources, source list, include paths and app flags as
# ../app-ports/dnsmasq-port, for Linux (glibc, statically linked, -O2 -mcpu=cortex-a72), with ../rpi-baremetal-port/tools/build-native-port.sh
#
#   bash build-native.sh        → native/dnsmasq
# Adjustments: on Linux the upstream netlink.c replaces shim/netlink_shim.c (which reads lwIP's interface list) and its
# headers (shim/include), and native-shim.c gives the uk_netif_indextoname() that port patch 0002 calls, with if_indextoname()
set -eu
cd "$(dirname "$0")"
DROP='netlink_shim\.c' DROP_INC='shim/include' EXTRA_SRCS="/xp/src/netlink.c /port/native-shim.c" bash ../rpi-baremetal-port/tools/build-native-port.sh dnsmasq "$PWD/native/dnsmasq"
