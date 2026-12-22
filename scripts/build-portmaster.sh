#!/bin/bash
# Build the PortMaster port (aarch64, glibc 2.27+, the device's SDL2 and OpenGL ES 2).
#   output: dist/<version>/quake-iii-arena-<version>-portmaster.zip  (Quake III Arena.sh + quake3wz/)
# Called by `scripts/build-release.sh portmaster` (Makefile.local first). zig: .toolchain/zig, with the
# wrappers .toolchain/bin/zcc-aarch64 (zig cc -target aarch64-linux-gnu.2.27), zar, zranlib; SDL2 source
# in .toolchain/src/SDL2-2.30.9.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
V=$(cat VERSION)
ARCH=aarch64
OUT=dist/$V
export ZIG_GLOBAL_CACHE_DIR=$ROOT/.toolchain/zig-cache ZIG_LOCAL_CACHE_DIR=$ROOT/.toolchain/zig-cache

# link-only SDL2 (the device brings its own)
if [ ! -f build/pm/sdl/libSDL2-2.0.so ]; then
	mkdir -p build/pm/sdl
	(cd build/pm/sdl && cmake -G Ninja "$ROOT/.toolchain/src/SDL2-2.30.9" -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
		-DCMAKE_C_COMPILER="$ROOT/.toolchain/bin/zcc-aarch64" -DCMAKE_AR="$ROOT/.toolchain/bin/zar" \
		-DCMAKE_RANLIB="$ROOT/.toolchain/bin/zranlib" -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=ON -DSDL_STATIC=OFF \
		-DSDL_TEST=OFF -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF \
		-DSDL_VULKAN=OFF -DSDL_PULSEAUDIO=OFF -DSDL_ALSA=OFF -DSDL_PIPEWIRE=OFF -DSDL_JACK=OFF -DSDL_SNDIO=OFF \
		-DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_HIDAPI=OFF -DSDL_LIBUDEV=OFF -DSDL_OSS=OFF -DSDL_OFFSCREEN=OFF >/dev/null && ninja >/dev/null)
fi
scripts/fetch-libwarpzone.sh $ARCH-linux-gnu
WZL=.deps/libwarpzone/$ARCH-linux-gnu
B=build/pm/release-linux-$ARCH
rm -f $B/client/net_warpzone.o $B/client/sys_warpzone.o $B/client/sys_main.o
scripts/pm-make.sh engine >/dev/null 2>&1
scripts/pm-make.sh game >/dev/null 2>&1
GB=mint-arena/build/pm/release-linux-$ARCH
NM=${LLVM_NM:-$ROOT/.toolchain/android/ndk/27.2.12479018/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm}
STRIP=${LLVM_STRIP:-$ROOT/.toolchain/android/ndk/27.2.12479018/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip}
$NM $B/quake-iii-arena_$ARCH | grep " T wz_create$" >/dev/null || { echo "libwarpzone not linked" >&2; exit 1; }

S=$OUT/stage-pm
G=$S/quake3wz
rm -rf $S
mkdir -p $G/libs.$ARCH $G/conf
cp $B/quake-iii-arena_$ARCH $G/quake-iii-arena.$ARCH
cp $B/spearmint-renderer-opengl1_$ARCH.so $B/spearmint-renderer-opengl2_$ARCH.so $G/
cp -r patch-data/baseoa patch-data/baseq3 patch-data/missionpack patch-data/missionpackoa \
	patch-data/fallback-data patch-data/fonts patch-data/i18n patch-data/spearmint-gamelist.txt $G/
for g in baseoa baseq3; do cp $GB/baseq3/mint-game_$ARCH.so $GB/baseq3/mint-cgame_$ARCH.so $G/$g/; done
for g in missionpack missionpackoa; do cp $GB/missionpack/mint-game_$ARCH.so $GB/missionpack/mint-cgame_$ARCH.so $G/$g/; done
$STRIP $G/quake-iii-arena.$ARCH $G/*.so $G/base*/*.so $G/missionpack*/*.so
cp COPYING.txt $G/LICENSE.txt
mkdir -p $G/licenses/libwarpzone
cp $WZL/LICENSE-MIT $WZL/LICENSE-APACHE $WZL/THIRD-PARTY-NOTICES.html $G/licenses/libwarpzone/
cp packaging/portmaster/port.json packaging/portmaster/README.md $G/
cp "packaging/portmaster/Quake III Arena.sh" $S/
chmod +x "$S/Quake III Arena.sh" $G/quake-iii-arena.$ARCH
rm -f $OUT/quake-iii-arena-$V-portmaster.zip
(cd $S && 7z a -tzip -mx=9 "../quake-iii-arena-$V-portmaster.zip" "Quake III Arena.sh" quake3wz >/dev/null)
rm -rf $S
ls -la $OUT/quake-iii-arena-$V-portmaster.zip
