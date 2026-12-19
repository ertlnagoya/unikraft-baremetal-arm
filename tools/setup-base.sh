#!/usr/bin/env bash
# setup-base.sh — prepare the shared base tree that every port copies from
#
#   bash tools/setup-base.sh
#
# Clones Unikraft, lib-musl and lib-lwip at the commits the measurements used and applies the common
# Unikraft patches of upstream-patches/unikraft/ (listed in its series file). The result goes to base/:
#
#   base/unikraft     Unikraft v0.21.0 (f6f00b2) + upstream-patches/unikraft/
#   base/libs/musl    lib-musl 5fed64e, unmodified
#   base/libs/lwip    lib-lwip ec55ae1 (RELEASE-0.21.0), unmodified
#   base/libs/tlsf    lib-tlsf 8f00ced + rpi-sqlite-port/patches-tlsf/ (the TLSF 2.4.6 core itself is
#                     added by setup-workdir.sh, with tools/fetch-lib-sources.sh)
#
# Each port's setup-workdir.sh then copies base/ into its own workdir and applies its own patches
# (rpi-baremetal-port/patches-unikraft/, patches-musl/, patches-lwip/). base/ itself is never changed
# after this script, so the ports cannot affect each other.
#
# Idempotent: an existing base/ at the right commits is left alone. Delete base/ to start over.
# Environment variables: BASE_DIR (default ./base), SKIP_PATCHES=1 (pristine upstream, for comparison)
set -eu
set -o pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BASE_DIR="${BASE_DIR:-$ROOT/base}"
SKIP_PATCHES="${SKIP_PATCHES:-0}"

UK_REPO=https://github.com/unikraft/unikraft.git
UK_REF=f6f00b2d9cf4826ed9729bb62738947f82bf1f6e      # v0.21.0
MUSL_REPO=https://github.com/unikraft/lib-musl.git
MUSL_REF=5fed64ecd7f8abb29df444c73df6d797d4efa18f
LWIP_REPO=https://github.com/unikraft/lib-lwip.git
LWIP_REF=ec55ae17618feeb57c8c10109bcf5c42723e8e95    # RELEASE-0.21.0
TLSF_REPO=https://github.com/unikraft/lib-tlsf.git
TLSF_REF=8f00ced

PATCHDIR="$ROOT/upstream-patches/unikraft"

ensure_repo() {	# ensure_repo <url> <commit> <dest>
    local repo="$1" ref="$2" dest="$3"
    if [ -d "$dest/.git" ]; then
        if [ "$(git -C "$dest" rev-list -n1 base-pristine 2>/dev/null || git -C "$dest" rev-parse HEAD)" = "$(git -C "$dest" rev-parse "$ref^{commit}")" ]; then
            echo "[skip] $dest already at ${ref:0:7}"
            return 1
        fi
        echo "[error] $dest exists at a different commit; delete $BASE_DIR and run again"; exit 1
    fi
    echo "[clone] $repo @ ${ref:0:7}"
    mkdir -p "$(dirname "$dest")"
    git clone --quiet "$repo" "$dest"
    git -C "$dest" -c advice.detachedHead=false checkout --quiet "$ref"
    git -C "$dest" tag base-pristine
    return 0
}

if ensure_repo "$UK_REPO" "$UK_REF" "$BASE_DIR/unikraft" && [ "$SKIP_PATCHES" != 1 ]; then
    # The patches were made against a tree at .../unikraft/, so their ---/+++ lines are rewritten to a/ and b/.
    # The order is the series file (not a glob: the order of a glob depends on the locale)
    grep -v '^#' "$PATCHDIR/series" | while read -r p; do
        [ -n "$p" ] || continue
        printf '[apply] %-46s ' "$p"
        sed -e 's|^--- .*/unikraft/|--- a/|' -e 's|^+++ .*/unikraft/|+++ b/|' "$PATCHDIR/$p" \
            | patch -p1 -d "$BASE_DIR/unikraft" --batch --silent -N -f || { echo "FAILED"; exit 1; }
        echo OK
    done
    git -C "$BASE_DIR/unikraft" add -A
    git -C "$BASE_DIR/unikraft" -c user.name=base -c user.email=base@invalid commit -q \
        -m "base: Unikraft v0.21.0 + upstream-patches/unikraft" && echo "[commit] base/unikraft"
fi
ensure_repo "$MUSL_REPO" "$MUSL_REF" "$BASE_DIR/libs/musl" || true
ensure_repo "$LWIP_REPO" "$LWIP_REF" "$BASE_DIR/libs/lwip" || true
if ensure_repo "$TLSF_REPO" "$TLSF_REF" "$BASE_DIR/libs/tlsf"; then
    for p in "$ROOT"/rpi-sqlite-port/patches-tlsf/*.patch; do
        echo "[apply] lib-tlsf $(basename "$p")"
        git -C "$BASE_DIR/libs/tlsf" apply "$p"
    done
fi
echo
echo "base/ is ready. Next: cd rpi-baremetal-port && bash setup-workdir.sh"
