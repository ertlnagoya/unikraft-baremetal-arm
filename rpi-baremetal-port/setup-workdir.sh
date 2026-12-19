#!/usr/bin/env bash
# setup-workdir.sh — prepare the Unikraft dedicated to this port
#
# Copy base/unikraft (v0.21.0 + upstream-patches/unikraft, made by ../tools/setup-base.sh) to
# workdir/unikraft and apply patches-unikraft/ in order. The copy source is not modified
# (mcu-m4-port copies it too). Run the two scripts in this order:
#
#   bash ../tools/setup-base.sh
#   bash setup-workdir.sh
#
# If workdir/unikraft already exists, it is not recopied; only the lib-musl and lib-lwip steps (copying them and applying patches-musl/ and patches-lwip/
# to them) are run (to apply to an existing workdir after adding patches). To recreate Unikraft,
# delete workdir/unikraft before running
#
# Environment variables: WORKDIR (default ./workdir), BASE (default ../base/unikraft)
set -eu
cd "$(dirname "$0")"
WORKDIR="${WORKDIR:-$PWD/workdir}"
BASE="${BASE:-$PWD/../base/unikraft}"
[ -f "$BASE/Makefile" ] || { echo "no Unikraft at $BASE (run tools/setup-base.sh first, or set BASE)"; exit 1; }
HERE="$PWD"
if [ -d "$WORKDIR/unikraft" ]; then
    echo "[skip] $WORKDIR/unikraft already exists (remove it to start over); doing lib-musl and lib-lwip only"
else
    mkdir -p "$WORKDIR"
    cp -a "$BASE" "$WORKDIR/unikraft"
    cd "$WORKDIR/unikraft"
    # Make the state right after copying the git base, so the applied patches can be inspected later
    git init -q && git add -A && git -c user.name=base -c user.email=base@local commit -q --allow-empty -m "base: base/unikraft"
    for p in "$HERE"/patches-unikraft/*.diff; do
        # A patch may already be in the base, if BASE points at another tree. git apply does not reverse patches on its own,
        # so --reverse --check is a reliable "already applied" test (BSD patch is not, see README)
        if git apply --check "$p" 2>/dev/null; then
            echo "[apply] $(basename "$p")"
            git apply "$p"
        elif git apply --reverse --check "$p" 2>/dev/null; then
            echo "[skip] $(basename "$p") (already in the base)"
        else
            echo "[FAIL] $(basename "$p") does not apply to the base"; exit 1
        fi
    done
    git status --short
    cd "$HERE"
fi
# The C library (lib-musl) is also copied from the same source. For apps that use musl, such as rpi-sqlite-port
MUSL_BASE="$(dirname "$BASE")/libs/musl"
if [ -d "$MUSL_BASE" ] && [ ! -d "$WORKDIR/libs/musl" ]; then
    mkdir -p "$WORKDIR/libs" && cp -a "$MUSL_BASE" "$WORKDIR/libs/musl" && echo "[copy] libs/musl"
fi
# lib-tlsf (prepared with its patches by ../tools/setup-base.sh) is copied too. For the defconfigs that use TLSF
TLSF_BASE="$(dirname "$BASE")/libs/tlsf"
if [ -d "$TLSF_BASE" ] && [ ! -d "$WORKDIR/libs/tlsf" ]; then
    mkdir -p "$WORKDIR/libs" && cp -a "$TLSF_BASE" "$WORKDIR/libs/tlsf" && echo "[copy] libs/tlsf"
fi
# lwIP (lib-lwip) is also copied from the same source. For rpi-net-port (applies patches-lwip/)
LWIP_BASE="$(dirname "$BASE")/libs/lwip"
if [ -d "$LWIP_BASE" ] && [ ! -d "$WORKDIR/libs/lwip" ]; then
    mkdir -p "$WORKDIR/libs" && cp -a "$LWIP_BASE" "$WORKDIR/libs/lwip" && echo "[copy] libs/lwip"
fi
# Patches to lib-musl (patches-musl/; e.g. making the aarch64 assembly memcpy and memset selectable) and patches to lib-lwip
# (patches-lwip/; making the TCP window selectable). Applied patches are recorded by name and sha256 of the contents in
# workdir/libs/<lib>/.patches-<lib>-applied, and skipped if already recorded.
# If a name is recorded but the contents differ (the patch was fixed later), stop (so that old contents do not silently remain;
# delete workdir/libs/musl and redo). Even without a record, if it applies in reverse (the 1st one, applied before recording started),
# record it as already applied. If it applies forward, apply and record it; if neither, stop (continuing without it applied would
# have the defconfig settings silently dropped by Kconfig, and we would end up measuring something else). When patches are stacked, the reverse check
# of an earlier patch is unreliable because later patches interfere, so the record is used to decide. -f does not prompt, and no reverse guessing
# is done either (BSD patch -t re-applies a reversed patch forward, so it cannot be used for the check)
apply_patches() {	# apply_patches <lib name (musl, lwip)>
    local lib=$1 dir="$WORKDIR/libs/$1" mark p n h
    [ -d "$dir" ] || { echo "no $dir (expected a copy from $(dirname "$BASE")/libs/$lib)"; exit 1; }
    mark="$dir/.patches-$lib-applied"
    touch "$mark"
    for p in "$HERE"/patches-$lib/*.patch; do
        [ -f "$p" ] || continue
        n=$(basename "$p")
        h=$(shasum -a 256 "$p" | cut -d' ' -f1)
        if grep -qx "$n $h" "$mark"; then
            echo "[skip] $n (recorded as applied)"
        elif grep -q "^$n\( \|\$\)" "$mark"; then
            echo "[FAIL] $n was applied with different contents; remove $dir and re-run"; exit 1
        elif patch -p1 -R -f -s -d "$dir" --dry-run < "$p" >/dev/null 2>&1; then
            echo "[skip] $n (already applied; recorded)"
            echo "$n $h" >> "$mark"
        elif patch -p1 -N -f -s -d "$dir" --dry-run < "$p" >/dev/null 2>&1; then
            echo "[apply] $n"
            patch -p1 -N -f -s -d "$dir" < "$p"
            echo "$n $h" >> "$mark"
        else
            echo "[FAIL] $n does not apply to $dir"; exit 1
        fi
    done
}
apply_patches musl
[ -d "$WORKDIR/libs/lwip" ] && apply_patches lwip	# the lwIP copy is optional (for rpi-net-port)
# The sources of musl, lwIP and TLSF: one verified archive each, used by the builds of all ports
bash "$HERE/../tools/fetch-lib-sources.sh" "$WORKDIR/libs"
# Record the version of the lwIP copy source (for reproducibility)
[ -d "$WORKDIR/libs/lwip/.git" ] && git -C "$WORKDIR/libs/lwip" log -1 --format="[lwip] %h %cs %s" 2>/dev/null || true
