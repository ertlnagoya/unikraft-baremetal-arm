#!/usr/bin/env bash
# build-native.sh — native side of the comparison: build the same nginx 1.28.3 sources as app-ports/nginx-port (same import,
# same hand-written autoconf output, same set of modules) for Linux (glibc, statically linked)
#
#   bash build-native.sh        → native/nginx
#
# The source list and nginx CFLAGS are taken from nginx-port/Makefile.uk. The C library (glibc) and the flags Unikraft adds globally
# (-fno-stack-protector, -fPIE, -mno-outline-atomics, etc.) are not used (-O2 -mcpu=cortex-a72 is the same).
# Events use poll (epoll stays disabled). Prerequisite: ../app-ports/nginx-port exists
set -eu
cd "$(dirname "$0")"
NP="${NGINX_PORT:-$PWD/../app-ports/nginx-port}"
[ -f "$NP/Makefile.uk" ] || { echo "no $NP/Makefile.uk"; exit 1; }
SRCS=$(sed -n 's/^APPNGINX_SRCS-y += \$(NGX_DIR)\//src\//p' "$NP/Makefile.uk" | tr '\n' ' ')
INCS=$(sed -n 's/^APPNGINX_CINCLUDES-y += -I\$(NGX_DIR)\//-Isrc\//p' "$NP/Makefile.uk" | tr '\n' ' ')
CFL=$(sed -n 's/^APPNGINX_CFLAGS-y += //p' "$NP/Makefile.uk" | tr '\n' ' ')
mkdir -p native
docker run --rm -v "$NP":/np:ro -v "$PWD":/w -w /np uk-build:trixie bash -euc "
set -o pipefail
gcc -O2 -fno-omit-frame-pointer -mcpu=cortex-a72 -static $CFL $INCS -o /w/native/nginx $SRCS -lcrypt 2>&1 | { grep -E 'error|undefined|cannot' || true; } | head -20
gcc --version | head -1"
ls -l native/nginx
