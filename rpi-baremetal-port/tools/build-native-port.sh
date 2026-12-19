#!/usr/bin/env bash
# build-native-port.sh — native side of the comparison for a port in ../../app-ports: build the same sources with the same
# source list, include paths and app flags as its Makefile.uk, for Linux (glibc, statically linked)
#
#   bash tools/build-native-port.sh <app> <output>       e.g. memcached ../rpi-memcached-port/native/memcached
#
# GNU make reads <app>-port/Makefile.uk with APP<APP>_BASE set to the port and the Unikraft macros made empty, and prints
# APP<APP>_SRCS-y, _CINCLUDES-y and _CFLAGS-y (so variables such as $(MEMCACHED_DIR) are expanded as in the Unikraft
# build). gcc then compiles them with -O2 -fno-omit-frame-pointer -mcpu=cortex-a72, as the Unikraft builds; the flags Unikraft
# adds globally (-fno-stack-protector, -fPIE, ...) and __Unikraft__ are not used, so sources take their Linux paths.
# EXTRA_CFLAGS, EXTRA_LIBS, DROP (a regular expression of sources to leave out), DROP_INC (one of include paths to leave out)
# and EXTRA_SRCS (sources to add: /xp/... in <app>-port, /port/... in the rpi-<app>-port) adjust one app; each port's build-native.sh says which and why. The same scheme as
# ../rpi-redis-port/build-native.sh, which maps the paths by hand.
set -eu
cd "$(dirname "$0")/.."
APP="${1:?usage: build-native-port.sh <app> <output>}"
OUT="${2:?usage: build-native-port.sh <app> <output>}"
U=$(echo "$APP" | tr a-z A-Z)
XP="$(cd ../app-ports/$APP-port && pwd)"
mkdir -p "$(dirname "$OUT")"
OUTD="$(cd "$(dirname "$OUT")" && pwd)"
PORTD="$(cd "$OUTD/.." && pwd)"	# the rpi-<app>-port that called this (its build-native.sh); EXTRA_SRCS may name files there as /port/...
docker run --rm -v "$XP":/xp:ro -v "$OUTD":/out -v "$PORTD":/port:ro -w /xp uk-build:trixie bash -euc "
set -o pipefail
cat > /tmp/print.mk <<'MK'
APP${U}_BASE := /xp
addlib_s :=
addlib :=
include /xp/Makefile.uk
# written with make's file function: through the shell, flags such as -DVERSION='\"2.91\"' (dnsmasq) lost their quotes (2026-11-04)
print:
	\$(file >/tmp/srcs,\$(APP${U}_SRCS-y))
	\$(file >/tmp/incs,\$(APP${U}_CINCLUDES-y))
	\$(file >/tmp/cflags,\$(APP${U}_CFLAGS-y))
	@true
MK
make -s -f /tmp/print.mk print
SRCS=\"\$(tr ' ' '\n' < /tmp/srcs | grep '\.c\$' | grep -Ev '${DROP:-^\$}' | tr '\n' ' ') ${EXTRA_SRCS:-}\"
INCS=\$(tr ' ' '\n' < /tmp/incs | grep -Ev '${DROP_INC:-^\$}' | tr '\n' ' ')
echo \"\$(echo \$SRCS | wc -w) sources\"
eval gcc -O2 -fno-omit-frame-pointer -mcpu=cortex-a72 -static \$(cat /tmp/cflags) \$INCS ${EXTRA_CFLAGS:-} \
    -o /out/$(basename "$OUT") \$SRCS -lm -lpthread ${EXTRA_LIBS:-} 2>&1 | { grep -E 'error|undefined|cannot' || true; } | head -20
gcc --version | head -1"
ls -l "$OUT"
