#!/usr/bin/env bash
# mkinitrd.sh — make the initrd embedded in app-nginx (build.sh runs it before building)
#
# The configuration and index.html of ../../rpi-nginx-port/root/ (the same files as the Pi 5) are placed
# under nginx's default prefix /usr/local/nginx/, with an empty logs/. 1m.bin (rpi-nginx-port's
# bandwidth file) is left out: the image must fit in the 4 MB SSRAM1 together with the code.
# Output: ../workdir/initrd-nginx.cpio (defconfigs/mps2-an386 points there)
set -eu
cd "$(dirname "$0")"
R=../../rpi-nginx-port/root
T=../workdir/initrd-nginx
rm -rf "$T"
mkdir -p "$T/usr/local/nginx/conf" "$T/usr/local/nginx/html" "$T/usr/local/nginx/logs"
cp "$R/conf/nginx.conf" "$T/usr/local/nginx/conf/"
cp "$R/html/index.html" "$T/usr/local/nginx/html/"
(cd "$T" && find . | LC_ALL=C sort | cpio -o -H newc --quiet) > ../workdir/initrd-nginx.cpio
