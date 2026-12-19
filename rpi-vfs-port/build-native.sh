#!/usr/bin/env bash
# build-native.sh — native side: vfsbench.c for Linux (glibc, statically linked, -O2 -mcpu=cortex-a72 as the Unikraft builds)
#
#   bash build-native.sh        → native/vfsbench
set -eu
cd "$(dirname "$0")"
mkdir -p native
docker run --rm -v "$PWD":/w -w /w uk-build:trixie gcc -O2 -fno-omit-frame-pointer -mcpu=cortex-a72 -static -o native/vfsbench vfsbench.c
ls -l native/vfsbench
