#!/bin/sh
# Stage a runnable dev tree in scratch/run from the current build (OpenArena data from .toolchain).
set -e
cd "$(dirname "$0")/.."
R=scratch/run
mkdir -p $R/baseoa
for f in .toolchain/openarena/openarena-0.8.8/baseoa/*.pk3; do ln -sf "$(realpath "$f")" $R/baseoa/; done
cp $(ls build/release-linux-x86_64/spearmint_x86_64 build/release-linux-x86_64/quake-iii-arena_x86_64 build/release-linux-x86_64/quake-iii-arena-server_x86_64 2>/dev/null) build/release-linux-x86_64/spearmint-renderer-*.so $R/
cp mint-arena/build/release-linux-x86_64/baseq3/*.so $R/baseoa/
printf 'tryGameDir baseq3 pak0.pk3\ntryGameDir baseoa pak0.pk3\n' > $R/spearmint-gamelist.txt
# Warpzone art (button glyphs) from patch-data
mkdir -p $R/baseoa/gfx && ln -sfn "$(realpath patch-data/baseoa/gfx/wz)" $R/baseoa/gfx/wz
# fonts (fallback font for other scripts) and the language catalogs
ln -sfn "$(realpath patch-data/fonts)" $R/fonts
ln -sfn "$(realpath patch-data/i18n)" $R/i18n
