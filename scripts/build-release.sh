#!/bin/bash
# Build a Warpzone release of Quake III Arena (Spearmint + mint-arena with 12-player split screen).
#   scripts/build-release.sh [linux|windows|android|portmaster|macos]
# Output: dist/<version>/quake-iii-arena-<version>-linux-x86_64.tar.gz (+ SHA256SUMS)
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
V=$(cat VERSION)
J=$(nproc 2>/dev/null || sysctl -n hw.ncpu)
TARGET=${1:-linux}


# Makefile.local is git-ignored; it carries the version into the build
{
	# three backslashes: the Makefile hands its flags through one more shell (like BASEGAME)
	printf '%s\n' "WZ_CFLAGS += -DWZ_VERSION=\\\\\\\"$V\\\\\\\""
	echo "USE_AUTOUPDATER = 0"
	echo "CLIENTBIN = quake-iii-arena"
	echo "SERVERBIN = quake-iii-arena-server"
	echo "BASEGAME = baseoa"
	echo "BUILD_RENDERER_OPENGL2 = 1"
} > Makefile.local

case "$TARGET" in
linux)
	ARCH=x86_64
	B=build/release-linux-$ARCH
	# online play: libwarpzone (scripts/fetch-libwarpzone.sh)
	scripts/fetch-libwarpzone.sh $ARCH-linux-gnu
	WZL=.deps/libwarpzone/$ARCH-linux-gnu
	rm -f $B/client/net_warpzone.o
	# sys_warpzone and sys_main pick up the version: rebuild them every time
	rm -f $B/client/sys_warpzone.o $B/ded/sys_warpzone.o $B/client/sys_main.o $B/ded/sys_main.o
	make -j"$J" release BUILD_CLIENT=1 BUILD_SERVER=1 BUILD_GAME_SO=0 BUILD_GAME_QVM=0 >/dev/null
	make -C mint-arena -j"$J" release BUILD_GAME_QVM=0 >/dev/null
	GB=mint-arena/build/release-linux-$ARCH

	OUT=dist/$V
	STAGE=$OUT/stage-linux/quake-iii-arena
	rm -rf "$OUT/stage-linux"
	mkdir -p "$STAGE"
	cp $B/quake-iii-arena_$ARCH "$STAGE/quake-iii-arena.bin"
	cp $B/quake-iii-arena-server_$ARCH "$STAGE/quake-iii-arena-server"
	cp $B/spearmint-renderer-opengl1_$ARCH.so $B/spearmint-renderer-opengl2_$ARCH.so "$STAGE/"
	cp -r patch-data/baseoa patch-data/baseq3 patch-data/missionpack patch-data/missionpackoa \
		patch-data/fallback-data patch-data/fonts patch-data/i18n patch-data/spearmint-gamelist.txt "$STAGE/"
	for g in baseoa baseq3; do cp $GB/baseq3/mint-game_$ARCH.so $GB/baseq3/mint-cgame_$ARCH.so "$STAGE/$g/"; done
	for g in missionpack missionpackoa; do cp $GB/missionpack/mint-game_$ARCH.so $GB/missionpack/mint-cgame_$ARCH.so "$STAGE/$g/"; done
	cp scripts/run.sh "$STAGE/quake-iii-arena"
	chmod +x "$STAGE/quake-iii-arena" "$STAGE/quake-iii-arena.bin" "$STAGE/quake-iii-arena-server"
	cp COPYING.txt "$STAGE/COPYING.txt"
	mkdir -p "$STAGE/licenses/libwarpzone"
	cp $WZL/LICENSE-MIT $WZL/LICENSE-APACHE $WZL/THIRD-PARTY-NOTICES.html "$STAGE/licenses/libwarpzone/"
	nm $B/quake-iii-arena_$ARCH | grep " T wz_create$" >/dev/null || { echo "libwarpzone not linked" >&2; exit 1; }
	cp packaging/README-release.txt "$STAGE/README.txt"
	strip "$STAGE/quake-iii-arena.bin" "$STAGE/quake-iii-arena-server" "$STAGE"/*.so "$STAGE"/base*/*.so "$STAGE"/missionpack*/*.so
	tar -C "$OUT/stage-linux" -czf "$OUT/quake-iii-arena-$V-linux-x86_64.tar.gz" quake-iii-arena
	rm -rf "$OUT/stage-linux"
	;;
windows)
	ARCH=x86_64
	B=build/release-mingw32-$ARCH
	scripts/fetch-libwarpzone.sh $ARCH-windows-gnu
	WZL=.deps/libwarpzone/$ARCH-windows-gnu
	rm -f $B/client/net_warpzone.o $B/client/sys_warpzone.o $B/ded/sys_warpzone.o $B/client/sys_main.o $B/ded/sys_main.o
	make -j"$J" release PLATFORM=mingw32 ARCH=$ARCH BUILD_CLIENT=1 BUILD_SERVER=1 BUILD_GAME_SO=0 BUILD_GAME_QVM=0 >/dev/null
	make -C mint-arena -j"$J" release PLATFORM=mingw32 ARCH=$ARCH BUILD_GAME_QVM=0 >/dev/null
	GB=mint-arena/build/release-mingw32-$ARCH
	nm $B/quake-iii-arena_$ARCH.exe | grep " T wz_create$" >/dev/null || { echo "libwarpzone not linked" >&2; exit 1; }

	OUT=dist/$V
	STAGE=$OUT/stage-windows/quake-iii-arena
	rm -rf "$OUT/stage-windows"
	mkdir -p "$STAGE"
	cp $B/quake-iii-arena_$ARCH.exe "$STAGE/quake-iii-arena.exe"
	cp $B/quake-iii-arena-server_$ARCH.exe "$STAGE/quake-iii-arena-server.exe"
	cp $B/spearmint-renderer-opengl1_$ARCH.dll $B/spearmint-renderer-opengl2_$ARCH.dll $B/SDL264.dll "$STAGE/"
	cp -r patch-data/baseoa patch-data/baseq3 patch-data/missionpack patch-data/missionpackoa \
		patch-data/fallback-data patch-data/fonts patch-data/i18n patch-data/spearmint-gamelist.txt "$STAGE/"
	for g in baseoa baseq3; do cp $GB/baseq3/mint-game_$ARCH.dll $GB/baseq3/mint-cgame_$ARCH.dll "$STAGE/$g/"; done
	for g in missionpack missionpackoa; do cp $GB/missionpack/mint-game_$ARCH.dll $GB/missionpack/mint-cgame_$ARCH.dll "$STAGE/$g/"; done
	cp COPYING.txt "$STAGE/COPYING.txt"
	mkdir -p "$STAGE/licenses/libwarpzone"
	cp $WZL/LICENSE-MIT $WZL/LICENSE-APACHE $WZL/THIRD-PARTY-NOTICES.html "$STAGE/licenses/libwarpzone/"
	sed 's/$/\r/' packaging/README-release.txt > "$STAGE/README.txt"
	x86_64-w64-mingw32-strip "$STAGE"/*.exe "$STAGE"/spearmint-*.dll "$STAGE"/base*/*.dll "$STAGE"/missionpack*/*.dll
	rm -f "$OUT/quake-iii-arena-$V-windows-x86_64.zip"
	(cd "$OUT/stage-windows" && 7z a -tzip -mx=9 "../quake-iii-arena-$V-windows-x86_64.zip" quake-iii-arena >/dev/null)
	rm -rf "$OUT/stage-windows"
	;;
android)
	scripts/build-android.sh
	;;
portmaster)
	scripts/build-portmaster.sh
	;;
macos)
	scripts/build-macos.sh
	;;
*)
	echo "unknown target $TARGET" >&2; exit 2;;
esac

(cd dist/$V && shasum -a 256 *.tar.gz *.zip *.apk 2>/dev/null > SHA256SUMS || true)
ls -la dist/$V
