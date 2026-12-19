#!/usr/bin/env bash
# memfast-test.sh — test memcmp and memmove from patches-musl/0002 on the Mac (arm64) (tools/memfast-test.c)
# Copy the 2 files from lib-musl after patching (workdir/libs/musl/string/aarch64/) under different names and compile them
set -eu
cd "$(dirname "$0")/.."
T=$(mktemp -d)
sed 's/^int memcmp(/int fast_memcmp(/' workdir/libs/musl/string/aarch64/memcmp.c > "$T/memcmp.c"
sed 's/^void \*memmove(/void *fast_memmove(/' workdir/libs/musl/string/aarch64/memmove.c > "$T/memmove.c"
cc -O2 -Wno-attributes -o "$T/t" tools/memfast-test.c "$T/memcmp.c" "$T/memmove.c"
"$T/t"
rm -f "$T/t" "$T/memcmp.c" "$T/memmove.c"
rmdir "$T"
