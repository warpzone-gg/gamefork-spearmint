#!/bin/bash
# Build the Android APK (arm64-v8a) of Quake III Arena for Warpzone. Called by
# `scripts/build-release.sh android` (which writes Makefile.local first).
#   output: dist/<version>/quake-iii-arena-<version>-android.apk
# Tools (default: .toolchain/, fetched once; override with JAVA_HOME, ANDROID_SDK, NDK, SDLSRC):
# JDK 17, Android SDK with build-tools 34, platform 34 and NDK r27c, SDL2 source 2.30.9. No Gradle.
# Signing: ANDROID_KEYSTORE (default .state/android.keystore, git-ignored; made once when missing,
# keep it: updates need the same key), its password ANDROID_KEYSTORE_PASSWORD or <keystore>.pass, alias q3a.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD
V=$(cat VERSION)
T=$ROOT/.toolchain
export JAVA_HOME=${JAVA_HOME:-$T/jdk}
export PATH=$JAVA_HOME/bin:$PATH
SDK=${ANDROID_SDK:-$T/android}
BT=$SDK/build-tools/34.0.0
JAR=$SDK/platforms/android-34/android.jar
export NDK=${NDK:-$SDK/ndk/27.2.12479018}
SDLSRC=${SDLSRC:-$T/src/SDL2-2.30.9}
PKG=gg.warpzone.q3a
ARCH=aarch64
IFS=. read -r MA MI PA <<< "$V"
VCODE=$(( MA * 1000000 + MI * 1000 + PA ))
OUT=dist/$V
W=build/android/apk
mkdir -p "$OUT"

# SDL2 (once)
if [ ! -f build/android/sdl/libs/arm64-v8a/libSDL2.so ]; then
	"$NDK/ndk-build" -C "$SDLSRC" NDK_PROJECT_PATH=. APP_BUILD_SCRIPT=Android.mk APP_ABI=arm64-v8a \
		APP_PLATFORM=android-24 NDK_OUT="$ROOT/build/android/sdl/obj" NDK_LIBS_OUT="$ROOT/build/android/sdl/libs" -j"$(nproc)" >/dev/null
fi

# libwarpzone for Android
scripts/fetch-libwarpzone.sh $ARCH-linux-android
WZL=.deps/libwarpzone/$ARCH-linux-android

# engine + renderer, game modules
B=build/release-linux-$ARCH
rm -f $B/client/net_warpzone.o $B/client/sys_warpzone.o $B/client/sys_main.o
scripts/android-make.sh engine >/dev/null
scripts/android-make.sh game >/dev/null
GB=mint-arena/build/release-linux-$ARCH
NM=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm
STRIP=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip
$NM -D --defined-only $B/quake-iii-arena_$ARCH | grep " T wz_create$" >/dev/null || { echo "libwarpzone not linked" >&2; exit 1; }

rm -rf $W
mkdir -p $W/lib/arm64-v8a $W/assets/base $W/gen/gg/warpzone/q3a $W/classes $W/res
L=$W/lib/arm64-v8a
cp build/android/sdl/libs/arm64-v8a/libSDL2.so $L/
cp $B/quake-iii-arena_$ARCH $L/libmain.so
cp $B/spearmint-renderer-opengl2_$ARCH.so $L/libspearmint-renderer-opengl2.so
cp $GB/baseq3/mint-game_$ARCH.so $L/libmint-game.so
cp $GB/baseq3/mint-cgame_$ARCH.so $L/libmint-cgame.so
cp $GB/missionpack/mint-game_$ARCH.so $L/libmint-game-mp.so
cp $GB/missionpack/mint-cgame_$ARCH.so $L/libmint-cgame-mp.so
$STRIP $L/*.so

# the game's own files; the module files are placeholders (code/sys/sys_main.c Sys_AndroidLibName)
A=$W/assets/base
cp -r patch-data/baseoa patch-data/baseq3 patch-data/missionpack patch-data/missionpackoa \
	patch-data/fallback-data patch-data/fonts patch-data/i18n patch-data/spearmint-gamelist.txt $A/
for g in baseoa baseq3 missionpack missionpackoa; do
	for m in mint-game mint-cgame; do echo "placeholder: lib/arm64-v8a/lib$m*.so" > $A/$g/${m}_$ARCH.so; done
done
cp COPYING.txt $A/COPYING.txt
mkdir -p $A/licenses/libwarpzone
cp $WZL/LICENSE-MIT $WZL/LICENSE-APACHE $WZL/THIRD-PARTY-NOTICES.html $A/licenses/libwarpzone/

# Java: SDL's activity + ours
cat > $W/gen/gg/warpzone/q3a/BuildInfo.java <<EOF
package gg.warpzone.q3a;
final class BuildInfo {
    static final String VERSION = "$V";
    static final String BUILD = "$(date -u +%Y%m%d%H%M%S)";
}
EOF
find "$SDLSRC/android-project/app/src/main/java" android/src $W/gen -name '*.java' > $W/sources.txt
"$JAVA_HOME/bin/javac" -nowarn -source 8 -target 8 -encoding UTF-8 -cp "$JAR" -d $W/classes @$W/sources.txt > $W/javac.log 2>&1 \
	|| { cat $W/javac.log >&2; exit 1; }
"$BT/d8" --release --min-api 24 --lib "$JAR" --output $W $(find $W/classes -name '*.class')

# resources, manifest, package
"$BT/aapt2" compile --dir android/res -o $W/res.zip
"$BT/aapt2" link -o $W/base.apk -I "$JAR" --manifest android/AndroidManifest.xml $W/res.zip \
	--min-sdk-version 24 --target-sdk-version 34 --version-code $VCODE --version-name "$V" \
	--rename-manifest-package $PKG -A $W/assets
(cd $W && cp base.apk unsigned.apk && 7z a -tzip -mx=0 unsigned.apk classes.dex >/dev/null && 7z a -tzip -mx=9 unsigned.apk lib >/dev/null)
"$BT/zipalign" -f -p 4 $W/unsigned.apk $W/aligned.apk

KS=${ANDROID_KEYSTORE:-.state/android.keystore}
# a local key's password: ANDROID_KEYSTORE_PASSWORD, else the git-ignored <keystore>.pass, else "android"
KSPASS=${ANDROID_KEYSTORE_PASSWORD:-}
[ -z "$KSPASS" ] && [ -f "$KS.pass" ] && KSPASS=$(cat "$KS.pass")
export KSPASS=${KSPASS:-android}
if [ ! -f "$KS" ]; then
	mkdir -p "$(dirname "$KS")"
	"$JAVA_HOME/bin/keytool" -genkeypair -keystore "$KS" -storepass:env KSPASS -keypass:env KSPASS -alias q3a \
		-keyalg RSA -keysize 4096 -validity 36500 -dname "CN=Warpzone Arena" >/dev/null 2>&1
fi
APK=$OUT/quake-iii-arena-$V-android.apk
"$BT/apksigner" sign --ks "$KS" --ks-pass env:KSPASS --ks-key-alias q3a --out "$APK" $W/aligned.apk
"$BT/apksigner" verify "$APK"
rm -f "$APK.idsig"
ls -la "$APK"
