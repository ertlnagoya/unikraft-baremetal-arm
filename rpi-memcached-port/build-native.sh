#!/usr/bin/env bash
# build-native.sh — native side of the comparison: the same memcached sources, source list, include paths and app flags as
# ../app-ports/memcached-port, for Linux (glibc, statically linked, -O2 -mcpu=cortex-a72), with ../rpi-baremetal-port/tools/build-native-port.sh
#
#   bash build-native.sh        → native/memcached
#   EPOLL=1 bash build-native.sh → native/memcached-epoll (libevent on epoll, the counterpart of defconfigs/rpi-epoll, ARM_NATIVE_BENCHMARK §1.6)
# Adjustment: glibc has arc4random_buf, which the bundled libevent would otherwise define again (as it does for musl)
set -eu
cd "$(dirname "$0")"
if [ "${EPOLL:-0}" = 1 ]; then
    EXTRA_SRCS="/xp/src/libevent/epoll.c" \
    EXTRA_CFLAGS="-DEVENT__HAVE_ARC4RANDOM=1 -DEVENT__HAVE_ARC4RANDOM_BUF=1 -DEVENT__HAVE_EPOLL=1 -DEVENT__HAVE_EPOLL_CTL=1 -DEVENT__HAVE_EPOLL_CREATE1=1" \
        bash ../rpi-baremetal-port/tools/build-native-port.sh memcached "$PWD/native/memcached-epoll"
else
    EXTRA_CFLAGS="-DEVENT__HAVE_ARC4RANDOM=1 -DEVENT__HAVE_ARC4RANDOM_BUF=1" bash ../rpi-baremetal-port/tools/build-native-port.sh memcached "$PWD/native/memcached"
fi
