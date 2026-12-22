#!/bin/bash
# make for PortMaster (aarch64 Linux, glibc 2.27, the device's SDL2/GLES) with zig from .toolchain:
#   scripts/pm-make.sh [engine|game] [make args]       (used by scripts/build-portmaster.sh)
# Links against a link-only SDL2 in build/pm/sdl (never shipped; the device has SDL2).
set -euo pipefail
cd "$(dirname "$0")/.."
export ZIG_GLOBAL_CACHE_DIR=$PWD/.toolchain/zig-cache ZIG_LOCAL_CACHE_DIR=$PWD/.toolchain/zig-cache
CC=$PWD/.toolchain/bin/zcc-aarch64
WHAT=$1; shift
if [ "$WHAT" = engine ]; then
	make -j"$(nproc)" release PLATFORM=linux ARCH=aarch64 CC=$CC BUILD_DIR=build/pm \
		BUILD_CLIENT=1 BUILD_SERVER=0 BUILD_GAME_SO=0 BUILD_GAME_QVM=0 BUILD_RENDERER_OPENGL1=1 \
		USE_LOCAL_HEADERS=1 USE_INTERNAL_LIBS=1 USE_CURL=0 USE_OPENAL=0 USE_MUMBLE=0 USE_AUTOUPDATER=0 \
		WARPZONE_NATIVE_LIBS="-lpthread -ldl -lm -lrt -lutil -lunwind" \
		SDL_CFLAGS="-I$PWD/code/SDL2/include" SDL_LIBS="-L$PWD/build/pm/sdl -lSDL2-2.0" "$@"
else
	make -C mint-arena -j"$(nproc)" release PLATFORM=linux ARCH=aarch64 CC=$CC BUILD_DIR=build/pm BUILD_GAME_QVM=0 LDFLAGS="-Wl,--no-as-needed -lm" "$@"
fi
