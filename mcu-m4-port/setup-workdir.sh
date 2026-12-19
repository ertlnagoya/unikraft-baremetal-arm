#!/usr/bin/env bash
# setup-workdir.sh — prepare the Unikraft dedicated to the Cortex-M prototype
#
#   bash setup-workdir.sh
#
# Copies base/unikraft (made by ../tools/setup-base.sh) (the same base as rpi-baremetal-port)
# to workdir/unikraft and applies patches-unikraft/ in order. The copy is kept apart from
# rpi-baremetal-port/workdir, so these changes never reach the Raspberry Pi builds.
# If workdir/unikraft already exists, it is not recopied (delete it to start over).
# Also clones lib-tlsf (the allocator app-sqlite uses) to workdir/libs/tlsf at the commit
# GETTING_STARTED.md uses, with ../rpi-sqlite-port/patches-tlsf/ applied. The sources of
# TLSF 2.4.6, musl and lwIP themselves come from ../tools/fetch-lib-sources.sh, which downloads each once.
# lib-lwip (app-net) is copied from the same place as Unikraft (../base/libs/lwip), with
# ../rpi-baremetal-port/patches-lwip/ applied, as rpi-baremetal-port/setup-workdir.sh does.
# lib-musl (app-*-musl defconfigs) is copied from ../base/libs/musl, with patches-musl/ applied.
# Environment variables: WORKDIR (default ./workdir), BASE (default ../base/unikraft)
set -eu
cd "$(dirname "$0")"
WORKDIR="${WORKDIR:-$PWD/workdir}"
BASE="${BASE:-$PWD/../base/unikraft}"
[ -f "$BASE/Makefile" ] || { echo "no Unikraft at $BASE (run tools/setup-base.sh first, or set BASE)"; exit 1; }
HERE="$PWD"
if [ ! -d "$WORKDIR/libs/tlsf" ]; then
    mkdir -p "$WORKDIR/libs"
    git clone -q https://github.com/unikraft/lib-tlsf "$WORKDIR/libs/tlsf"
    git -C "$WORKDIR/libs/tlsf" checkout -q 8f00ced
    for p in "$HERE"/../rpi-sqlite-port/patches-tlsf/*.patch; do
        echo "[apply] lib-tlsf $(basename "$p")"
        git -C "$WORKDIR/libs/tlsf" apply "$p"
    done
fi
LWIP_BASE="$(dirname "$BASE")/libs/lwip"
if [ ! -d "$WORKDIR/libs/lwip" ] && [ -d "$LWIP_BASE" ]; then
    mkdir -p "$WORKDIR/libs"
    cp -a "$LWIP_BASE" "$WORKDIR/libs/lwip"
    for p in "$HERE"/../rpi-baremetal-port/patches-lwip/*.patch; do
        echo "[apply] lib-lwip $(basename "$p")"
        patch -p1 -N -f -s -d "$WORKDIR/libs/lwip" < "$p"
    done
fi
# lib-musl (the C library of app-*-musl) is copied from the same place, with patches-musl/ (32-bit Arm glue) applied.
# Patch 0005 of ../rpi-baremetal-port makes it use the archive of ../tools/fetch-lib-sources.sh
MUSL_BASE="$(dirname "$BASE")/libs/musl"
if [ ! -d "$WORKDIR/libs/musl" ] && [ -d "$MUSL_BASE" ]; then
    mkdir -p "$WORKDIR/libs"
    cp -a "$MUSL_BASE" "$WORKDIR/libs/musl"
    for p in "$HERE"/patches-musl/*.patch "$HERE"/../rpi-baremetal-port/patches-musl/0005-*.patch; do
        [ -f "$p" ] || continue
        echo "[apply] lib-musl $(basename "$p")"
        patch -p1 -N -f -s -d "$WORKDIR/libs/musl" < "$p"
    done
fi
# The sources of musl, lwIP and TLSF: one verified archive each, used by all builds
bash "$HERE/../tools/fetch-lib-sources.sh" "$WORKDIR/libs"
if [ -d "$WORKDIR/unikraft" ]; then
    echo "[skip] $WORKDIR/unikraft already exists (remove it to start over)"
    exit 0
fi
mkdir -p "$WORKDIR"
cp -a "$BASE" "$WORKDIR/unikraft"
cd "$WORKDIR/unikraft"
git init -q && git add -A && git -c user.name=base -c user.email=base@local commit -q --allow-empty -m "base: base/unikraft"
for p in "$HERE"/patches-unikraft/*.diff; do
    if git apply --check "$p" 2>/dev/null; then
        echo "[apply] $(basename "$p")"
        git apply "$p"
    elif git apply --reverse --check "$p" 2>/dev/null; then
        echo "[skip] $(basename "$p") (already in the base)"
    else
        echo "[FAIL] $(basename "$p") does not apply to the base"; exit 1
    fi
done
git status --short | wc -l | xargs echo "files changed:"
