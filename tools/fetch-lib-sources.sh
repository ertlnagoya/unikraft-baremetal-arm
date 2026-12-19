#!/usr/bin/env bash
# fetch-lib-sources.sh — download the release archives of musl, lwIP and TLSF once and put them into the lib-* directories
#
#   bash tools/fetch-lib-sources.sh <libs directory>...      (its musl/, lwip/ and tlsf/, those that exist)
#
# Called by the setup-workdir.sh scripts. lib-musl, lib-lwip and lib-tlsf themselves download their archive into every build
# directory, so each port's first build depended on those sites being up (2026-12-19: musl-libc.org was down and four builds
# failed). The archives are kept in downloads/ (not in git) and copied from there. With patches-musl/0005, patches-lwip/0006
# (../rpi-baremetal-port) and patches-tlsf/0004 (../rpi-sqlite-port) the libraries use the archive in their own directory, and
# download one only when there is none.
# lwIP: lib-lwip takes the head of the branch UNIKRAFT-2_1_x of fork-lwip; here it is the commit the measurements used.
# The sha256 is checked for the kept copy as well as for a new download, so the second sources need not be trusted
set -eu
DL="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/downloads"
LWIP=bef26c44236a078d4352e76392ef16f019bea501
ok() { [ -f "$1" ] && [ "$(shasum -a 256 "$1" | cut -d' ' -f1)" = "$2" ]; }	# ok <file> <sha256>

fetch() {	# fetch <file> <sha256> <url>...
    local t="$DL/$1" sha=$2 u
    shift 2
    ok "$t" "$sha" && return 0
    mkdir -p "$DL"
    for u in "$@"; do
        echo "[fetch] $u"
        if curl -fsSL --connect-timeout 15 --max-time 120 -o "$t.part" "$u" && ok "$t.part" "$sha"; then
            mv "$t.part" "$t"
            return 0
        fi
        echo "[warn] download failed or sha256 differs: $u"
        rm -f "$t.part"
    done
    echo "[FAIL] no $(basename "$t") with sha256 $sha; put one at $t and run again"
    exit 1
}
put() {		# put <lib directory> <file> <sha256> <url>...
    local d=$1 f=$2 sha=$3
    shift
    [ -d "$d" ] || return 0
    fetch "$@"
    ok "$d/$f" "$sha" || { cp "$DL/$f" "$d/"; echo "[copy] $f -> $d"; }
    # An archive newer than an existing build directory makes the build unpack and patch it again. For musl and TLSF that would
    # patch the same directory twice, so give them an old date. lwIP is unpacked into a directory with a new name, so it must be
    # unpacked again: keep the date of the copy
    case "$f" in fork-lwip-*) ;; *) touch -t 200001010000 "$d/$f" ;; esac
    grep -q '_ARCHIVE:=' "$d/Makefile.uk" ||
        echo "[warn] $d does not have the patch that uses $f; its builds download their own copy (to change that, remove $d and prepare it again)"
}

[ $# -gt 0 ] || { echo "usage: $0 <libs directory>..."; exit 2; }
for l in "$@"; do
    put "$l/musl" musl-1.2.3.tar.gz 7d5b0b6062521e4627e099e4c9dc8248d32a30285e959b7eecaa780cf8cfd4a4 \
        https://www.musl-libc.org/releases/musl-1.2.3.tar.gz https://sources.buildroot.net/musl/musl-1.2.3.tar.gz
    put "$l/lwip" "fork-lwip-$LWIP.zip" 0e7de8cd81d29194b6eb587968d11b9d30f74f0230351e63a4178a72cd307cac \
        "https://github.com/unikraft/fork-lwip/archive/$LWIP.zip"
    put "$l/tlsf" TLSF-2.4.6.tbz2 43fa1f8e468d39723616b2954dc35c4cc7860fcb05565906fbe6887423a18c74 \
        http://wks.gii.upv.es/tlsf/files/src/TLSF-2.4.6.tbz2 \
        https://web.archive.org/web/2023id_/http://wks.gii.upv.es/tlsf/files/src/TLSF-2.4.6.tbz2
done
