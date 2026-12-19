#!/usr/bin/env bash
# fetch-sources.sh — prepare the SQLite amalgamation and speedtest1.c in src/
#
# The version and the sha256 are in src/SOURCES.pin. Fetches from sqlite.org, or copies from INV if it is set.
# Either way the sha256 is verified. src/*.c and *.h are large and are not committed to the repository.
set -eu
cd "$(dirname "$0")/src"
INV="${INV:-/nonexistent}"   # set INV to copy from a local tree instead of downloading
pin() { grep "^$1=" SOURCES.pin | cut -d= -f2; }
SQLITE_VERSION=$(pin SQLITE_VERSION); SQLITE_YEAR=$(pin SQLITE_YEAR); SPEEDTEST1_GIT=$(pin SPEEDTEST1_GIT)
check() {
    shasum -a 256 -c - >/dev/null 2>&1 <<SUM
$sqlite3_c_sha256  sqlite3.c
$sqlite3_h_sha256  sqlite3.h
$speedtest1_c_sha256  speedtest1.c
SUM
}
sqlite3_c_sha256=$(pin sqlite3.c.sha256)
sqlite3_h_sha256=$(pin sqlite3.h.sha256)
speedtest1_c_sha256=$(pin speedtest1.c.sha256)
if check; then echo "src/ is already in place"; exit 0; fi
if [ -f "$INV/sqlite3.c" ]; then
    cp "$INV/sqlite3.c" "$INV/sqlite3.h" "$INV/speedtest1.c" .
else
    T=$(mktemp -d)
    curl -fsSL -o "$T/a.zip" "https://www.sqlite.org/${SQLITE_YEAR}/sqlite-amalgamation-${SQLITE_VERSION}.zip"
    (cd "$T" && unzip -q a.zip)
    cp "$T"/sqlite-amalgamation-*/sqlite3.c "$T"/sqlite-amalgamation-*/sqlite3.h .
    # speedtest1.c is not in the amalgamation; take the pinned commit from the GitHub mirror of the SQLite repository
    curl -fsSL -o speedtest1.c "https://raw.githubusercontent.com/sqlite/sqlite/${SPEEDTEST1_GIT}/test/speedtest1.c"
    rm -rf "$T"
fi
check || { echo "sha256 does not match SOURCES.pin"; exit 1; }
echo "src/ prepared"
