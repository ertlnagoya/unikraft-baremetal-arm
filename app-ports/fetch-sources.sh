#!/usr/bin/env bash
# fetch-sources.sh — download the application sources the ports build, at pinned versions
#
#   bash app-ports/fetch-sources.sh            all six
#   bash app-ports/fetch-sources.sh nginx      only the ones named
#
# The repository keeps only what the ports add to each application: Makefile.uk (source list and flags),
# a few hand-written or modified files under src/ (autoconf output, configuration headers), glue headers
# and source patches. This script downloads the release tarball named in <app>-port/src/SOURCES.pin,
# checks its sha256, applies <app>-port/patches/*.patch (where the port keeps its changes as patches)
# and copies the files into src/ without overwriting the files the repository already has there.
# Already fetched ports are skipped; FORCE=1 fetches again (files from the repository are kept).
set -eu
set -o pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
HERE="$PWD"
FORCE="${FORCE:-0}"

pin() { grep -m1 "^$2=" "$1" | cut -d= -f2- | tr -d '\r'; }

sha256() { if command -v shasum >/dev/null; then shasum -a 256 "$1"; else sha256sum "$1"; fi | cut -d' ' -f1; }

# get <url> <sha256> <dir>: download into <dir> and check the checksum
get() {
    local url="$1" want="$2" dir="$3" f
    f="$dir/$(basename "$url")"
    echo "  download $url"
    curl -fsSL -o "$f" "$url"
    [ "$(sha256 "$f")" = "$want" ] || { echo "  sha256 of $(basename "$url") does not match the pin"; exit 1; }
    tar -xzf "$f" -C "$dir"
    rm -f "$f"
}

# place <from> <to>: copy files that are not already there (the repository's own files win). The releases'
# own .gitignore files are left out: they would re-include files that this repository's .gitignore excludes
place() {
    local from="$1" to="$2"
    (cd "$from" && find . -type f ! -name .gitignore) | while read -r f; do
        if [ ! -e "$to/$f" ]; then
            mkdir -p "$to/$(dirname "$f")"
            cp -p "$from/$f" "$to/$f"
        fi
    done
}

# patch_tree <port dir> <tree>: apply the port's patches in C collation order
patch_tree() {
    local p
    for p in $(LC_ALL=C ls -1 "$1"/patches/*.patch 2>/dev/null); do
        echo "  patch $(basename "$p")"
        patch -p1 -d "$2" --batch --silent -N -f < "$p"
    done
}

# done_marker <dir>: skip ports that were already fetched
fetched() { [ "$FORCE" != 1 ] && [ -f "$1/.fetched" ]; }

fetch() {
    local app="$1" P="$HERE/$1-port" T v
    T=$(mktemp -d)
    trap 'rm -rf "$T"' RETURN
    case "$app" in
    nginx)	# src/{core,event,http,misc,os}; mail and stream are not built. The modified files are in the repository
        fetched "$P/src" && { echo "[nginx] already fetched"; return; }
        v=$(pin "$P/src/SOURCES.pin" NGINX_VERSION)
        get "https://nginx.org/download/nginx-$v.tar.gz" "$(pin "$P/src/SOURCES.pin" tarball.sha256)" "$T"
        for d in core event http misc os; do place "$T/nginx-$v/src/$d" "$P/src/$d"; done
        touch "$P/src/.fetched" ;;
    redis)	# src/ is redis-<v>/src, src/deps is redis-<v>/deps
        fetched "$P/src" && { echo "[redis] already fetched"; return; }
        v=$(pin "$P/src/SOURCES.pin" REDIS_VERSION)
        get "https://download.redis.io/releases/redis-$v.tar.gz" "$(pin "$P/src/SOURCES.pin" tarball.sha256)" "$T"
        patch_tree "$P" "$T/redis-$v"
        place "$T/redis-$v/src" "$P/src"
        # hiredis under the object names the source list uses (redis has its own sds.c and dict.c)
        for f in sds dict; do cp "$T/redis-$v/deps/hiredis/$f.c" "$T/redis-$v/deps/hiredis/hi_$f.c"; done
        place "$T/redis-$v/deps" "$P/src/deps"
        touch "$P/src/.fetched" ;;
    memcached)	# src/memcached and src/libevent, each from its own tarball
        fetched "$P/src" && { echo "[memcached] already fetched"; return; }
        v=$(pin "$P/src/memcached/SOURCES.pin" MEMCACHED_VERSION)
        get "https://github.com/memcached/memcached/archive/refs/tags/$v.tar.gz" \
            "$(pin "$P/src/memcached/SOURCES.pin" tarball.sha256)" "$T"
        place "$T/memcached-$v" "$P/src/memcached"
        v=$(pin "$P/src/libevent/SOURCES.pin" LIBEVENT_VERSION)
        get "https://github.com/libevent/libevent/releases/download/release-$v/libevent-$v.tar.gz" \
            "$(pin "$P/src/libevent/SOURCES.pin" tarball.sha256)" "$T"
        place "$T/libevent-$v" "$P/src/libevent"
        touch "$P/src/.fetched" ;;
    lighttpd|haproxy)	# the whole tarball goes to src/<app>/
        fetched "$P/src" && { echo "[$app] already fetched"; return; }
        get "$(pin "$P/src/SOURCES.pin" source_url)" "$(pin "$P/src/SOURCES.pin" tarball.sha256)" "$T"
        v=$(cd "$T" && ls -d "$app"-*)
        patch_tree "$P" "$T/$v"
        place "$T/$v" "$P/src/$app"
        touch "$P/src/.fetched" ;;
    dnsmasq)	# the tarball's src/ goes to src/
        fetched "$P/src" && { echo "[dnsmasq] already fetched"; return; }
        get "$(pin "$P/src/SOURCES.pin" source_url)" "$(pin "$P/src/SOURCES.pin" tarball.sha256)" "$T"
        v=$(cd "$T" && ls -d dnsmasq-*)
        patch_tree "$P" "$T/$v"
        place "$T/$v/src" "$P/src"
        touch "$P/src/.fetched" ;;
    *) echo "unknown application: $app (nginx redis memcached lighttpd haproxy dnsmasq)"; exit 2 ;;
    esac
    echo "[$app] sources are in $app-port/src"
}

[ $# -gt 0 ] || set -- nginx redis memcached lighttpd haproxy dnsmasq
for a in "$@"; do echo "[$a]"; fetch "$a"; done
