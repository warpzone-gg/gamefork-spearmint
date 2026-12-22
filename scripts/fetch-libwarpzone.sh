#!/bin/bash
# Download libwarpzone for one target from the Warpzone platform's public releases, at the version
# pinned in packaging/warpzone/libwarpzone-version, checked against the release's SHA256SUMS.
#   scripts/fetch-libwarpzone.sh <target>     e.g. x86_64-linux-gnu, x86_64-windows-gnu,
#                                             aarch64-linux-android, universal-apple-darwin
# Unpacks to .deps/libwarpzone/<target> (the Makefile's default WARPZONE_DIR); a no-op when it is there.
set -euo pipefail
cd "$(dirname "$0")/.."
T=$1
V=$(tr -d ' \n' < packaging/warpzone/libwarpzone-version)
URL=https://github.com/warpzone-gg/warpzone/releases/download/v$V
D=.deps/libwarpzone/$T
if [ -f "$D/lib/libwarpzone.a" ] && [ "$(cat "$D/VERSION.txt" 2>/dev/null)" = "$V" ]; then exit 0; fi
case "$T" in *windows*) F=libwarpzone-$V-$T.zip ;; *) F=libwarpzone-$V-$T.tar.gz ;; esac
DL=.deps/dl
mkdir -p "$DL"
if [ ! -f "$DL/$F" ]; then curl -fsSL -o "$DL/$F.part" "$URL/$F"; mv "$DL/$F.part" "$DL/$F"; fi
curl -fsSL -o "$DL/SHA256SUMS-$V" "$URL/SHA256SUMS"
(cd "$DL" && grep " $F\$" "SHA256SUMS-$V" | shasum -a 256 -c --quiet -) || { rm -f "$DL/$F"; echo "checksum of $F does not match" >&2; exit 1; }
rm -rf "$D" "$D.tmp"
mkdir -p "$D.tmp"
case "$F" in *.zip) python3 -m zipfile -e "$DL/$F" "$D.tmp" ;; *) tar -xzf "$DL/$F" -C "$D.tmp" ;; esac
mv "$D.tmp/libwarpzone-$V-$T" "$D"
rm -rf "$D.tmp"
echo "$V" > "$D/VERSION.txt"
echo "libwarpzone $V ($T) in $D"
