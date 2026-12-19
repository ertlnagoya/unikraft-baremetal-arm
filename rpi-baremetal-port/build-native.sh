#!/usr/bin/env bash
# build-native.sh — build bench-native.c for Linux on the Pi (Docker arm64 Debian trixie, gcc 14)
#
#   native/bench-native-ukflags  same flags as rpihello (Unikraft arm64 uses -mgeneral-regs-only so it
#                                does not use NEON, and -fno-tree-loop-distribute-patterns so loops are not
#                                replaced with memcpy). The main one for the 3-way comparison
#   native/bench-native-default  flags close to the Linux default (for reference: the effect of NEON and memcpy replacement)
#   native/pmurun                counts PMU events of a child process (instead of perf; same sets as pmucount.h)
#   native/parwork4-native       rpihello's parwork test on 1 or 4 cores (same flags as bench-native-ukflags)
#   native/gaps-native           rpihello's gap test (gaps.h) on cores 0-3
set -eu
cd "$(dirname "$0")"
mkdir -p native
docker run --rm -v "$PWD":/w -w /w uk-build:trixie bash -euc '
    UK="-O2 -fno-omit-frame-pointer -mcpu=cortex-a72 -mgeneral-regs-only -fno-tree-loop-distribute-patterns -fno-tree-sra"
    gcc $UK -o native/bench-native-ukflags bench-native.c
    gcc -O2 -fno-omit-frame-pointer -mcpu=cortex-a72 -o native/bench-native-default bench-native.c
    gcc -O2 -o native/pmurun pmurun.c
    gcc $UK -pthread -o native/parwork4-native parwork4-native.c
    gcc $UK -pthread -o native/gaps-native gaps-native.c
    gcc --version | head -1
'
ls -l native/
