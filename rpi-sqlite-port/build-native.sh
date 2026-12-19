#!/usr/bin/env bash
# build-native.sh — build the Linux native version of speedtest1 (Docker uk-build:trixie, gcc 14.2)
#
#   bash build-native.sh
#
#   native/speedtest1          native for the three-way comparison (glibc malloc and memcpy, dynamically linked)
#   native/speedtest1-memsys5  the same with SQLITE_ENABLE_MEMSYS5 (--heap takes the allocator out of the path)
#   native/speedtest1-static   statically linked, no PIE (spare for analysis; insn-profile.sh uses the dynamically linked speedtest1)
#   native/speedtest1-a76      the same as native/speedtest1 with -mcpu=cortex-a76 (Pi 5 only; ARM_NATIVE_BENCHMARK.md §4.7)
# The SQLite settings match the Unikraft version (Makefile.uk); flags are -O2 -fno-omit-frame-pointer -mcpu=cortex-a72.
# Commands typed by hand on 2026-10-24, later turned into a script (speedtest1 and -memsys5 are the same as those built then)
set -eu
cd "$(dirname "$0")"
mkdir -p native
docker run --rm -v "$PWD":/w -w /w uk-build:trixie bash -euc '
F="-O2 -fno-omit-frame-pointer -mcpu=cortex-a72 \
 -D_GNU_SOURCE -DHAVE_USLEEP=1 -DSQLITE_OS_UNIX=1 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_TEMP_STORE=3 \
 -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_OMIT_DEPRECATED -DSQLITE_OMIT_AUTOINIT -DSQLITE_DEFAULT_MMAP_SIZE=0 \
 -DSQLITE_DEFAULT_LOCKING_MODE=1 -DSQLITE_DISABLE_LFS -DSQLITE_OMIT_PROGRESS_CALLBACK -DSQLITE_DQS=0 \
 -DSQLITE_THREADSAFE=0 -Isrc"
gcc $F -o native/speedtest1 src/sqlite3.c src/speedtest1.c -lm
gcc $F -DSQLITE_ENABLE_MEMSYS5 -o native/speedtest1-memsys5 src/sqlite3.c src/speedtest1.c -lm
gcc $F -static -no-pie -o native/speedtest1-static src/sqlite3.c src/speedtest1.c -lm
gcc ${F/cortex-a72/cortex-a76} -o native/speedtest1-a76 src/sqlite3.c src/speedtest1.c -lm
gcc --version | head -1'
ls -l native/speedtest1 native/speedtest1-memsys5 native/speedtest1-static native/speedtest1-a76
