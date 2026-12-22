#!/bin/bash
# make for Android (arm64-v8a) with the NDK in .toolchain/android: scripts/android-make.sh [engine|game] [make args]
# Used by scripts/build-android.sh; SDL2 must be built first (build/android/sdl).
set -euo pipefail
cd "$(dirname "$0")/.."
NDK=${NDK:-$PWD/.toolchain/android/ndk/27.2.12479018}
TC=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
CC=$TC/aarch64-linux-android24-clang
WHAT=$1; shift
if [ "$WHAT" = engine ]; then
	make -j"$(nproc)" release PLATFORM=linux ARCH=aarch64 ANDROID=1 CC=$CC \
		BUILD_CLIENT=1 BUILD_SERVER=0 BUILD_GAME_SO=0 BUILD_GAME_QVM=0 BUILD_RENDERER_OPENGL1=0 USE_RENDERER_DLOPEN=1 \
		USE_LOCAL_HEADERS=1 USE_INTERNAL_LIBS=1 USE_CURL=0 USE_OPENAL=0 USE_MUMBLE=0 USE_AUTOUPDATER=0 \
		SDL_CFLAGS="-I$PWD/code/SDL2/include" SDL_LIBS="-L$PWD/build/android/sdl/libs/arm64-v8a -lSDL2" "$@"
else
	make -C mint-arena -j"$(nproc)" release PLATFORM=linux ARCH=aarch64 ANDROID=1 CC=$CC BUILD_GAME_QVM=0 \
		LDFLAGS="-Wl,--no-as-needed -lm -ldl -Wl,--no-undefined" "$@"
fi
