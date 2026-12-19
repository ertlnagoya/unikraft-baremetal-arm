#!/usr/bin/env bash
# build-native.sh — native side of the comparison: build the same Redis 7.4.5 sources as app-ports/redis-port
# (same source list, same flags, libc malloc) for Linux (glibc, statically linked)
#
#   bash build-native.sh        → native/redis-server
#
# The source list and the Redis CFLAGS are taken from redis-port/Makefile.uk (as ../rpi-nginx-port/build-native.sh does for
# nginx). The C library (glibc) and the flags Unikraft adds globally are not used (-O2 -mcpu=cortex-a72 is the same).
# Prerequisite: ../app-ports/redis-port exists
set -eu
cd "$(dirname "$0")"
RP="${REDIS_PORT:-$PWD/../app-ports/redis-port}"
[ -f "$RP/Makefile.uk" ] || { echo "no $RP/Makefile.uk"; exit 1; }
map='s/\$(REDIS_DIR)/src/; s/\$(LUA_DIR)/src\/deps\/lua\/src/; s/\$(HIREDIS_DIR)/src\/deps\/hiredis/; s/\$(HDR_DIR)/src\/deps\/hdr_histogram/; s/\$(FPCONV_DIR)/src\/deps\/fpconv/'
SRCS=$(sed -n 's/^APPREDIS_SRCS-y += //p' "$RP/Makefile.uk" | sed "$map" | tr '\n' ' ')
INCS=$(sed -n 's/^APPREDIS_CINCLUDES-y += //p' "$RP/Makefile.uk" | sed "$map" | tr '\n' ' ')
CFL=$(sed -n 's/^APPREDIS_CFLAGS-y += //p' "$RP/Makefile.uk" | tr '\n' ' ')
mkdir -p native
docker run --rm -v "$RP":/rp:ro -v "$PWD":/w -w /rp uk-build:trixie bash -euc "
set -o pipefail
gcc -O2 -fno-omit-frame-pointer -mcpu=cortex-a72 -static $CFL $INCS -o /w/native/redis-server $SRCS -lm -lpthread 2>&1 | { grep -E 'error|undefined|cannot' || true; } | head -20
gcc --version | head -1"
ls -l native/redis-server
