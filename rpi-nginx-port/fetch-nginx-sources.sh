#!/usr/bin/env bash
# fetch-nginx-sources.sh — put the nginx sources into app-ports/nginx-port/src
#
#   bash fetch-nginx-sources.sh
#
# The same as ../app-ports/fetch-sources.sh nginx. Only a few files of nginx-port/src are in git: SOURCES.pin (version and tarball
# sha256), the hand-written autoconf output, and the three source files it patched. The rest of the
# nginx sources are not, so a fresh clone cannot build. This script downloads the pinned
# tarball, checks its sha256, and copies the directories the port uses (core, event, http, misc, os;
# not mail or stream). Files that already exist are never overwritten, so the patched files stay.
# Environment variable: NP (default ../app-ports/nginx-port)
set -eu
cd "$(dirname "$0")"
NP="${NP:-$PWD/../app-ports/nginx-port}"
PIN="$NP/src/SOURCES.pin"
[ -f "$PIN" ] || { echo "no $PIN (set NP to the nginx port)"; exit 1; }
if [ -f "$NP/src/core/nginx.c" ]; then echo "nginx sources are already in $NP/src"; exit 0; fi
VER=$(sed -n 's/^NGINX_VERSION=//p' "$PIN")
SUM=$(sed -n 's/^tarball.sha256=//p' "$PIN")
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
curl -fsSL -o "$T/nginx.tar.gz" "https://nginx.org/download/nginx-$VER.tar.gz"
echo "$SUM  $T/nginx.tar.gz" | shasum -a 256 -c - >/dev/null || { echo "sha256 of nginx-$VER.tar.gz does not match $PIN"; exit 1; }
tar -xzf "$T/nginx.tar.gz" -C "$T"
for d in core event http misc os; do
    (cd "$T/nginx-$VER/src" && find "$d" -type f) | while read -r f; do
        if [ ! -e "$NP/src/$f" ]; then
            mkdir -p "$NP/src/$(dirname "$f")"
            cp "$T/nginx-$VER/src/$f" "$NP/src/$f"
        fi
    done
done
n=$(cd "$NP/src" && find core event http misc os -type f | wc -l | tr -d ' ')
echo "nginx $VER sources are in $NP/src ($n files)"
