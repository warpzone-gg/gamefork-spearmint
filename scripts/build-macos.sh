#!/bin/bash
# Build the macOS release (one app for Apple Silicon and Intel, macOS 11+). Runs on macOS with Xcode's
# command line tools; called by `scripts/build-release.sh macos` (which writes Makefile.local first).
#   output: dist/<version>/quake-iii-arena-<version>-macos-universal.tar.gz  (Warpzone Arena.app)
# The app's executable is a small script that starts the engine in Contents/Resources, laid out like
# the Linux build (engine, renderers, game modules per architecture, the game's own data). Ad-hoc signed.
set -euo pipefail
cd "$(dirname "$0")/.."
V=$(cat VERSION)
J=$(sysctl -n hw.ncpu 2>/dev/null || nproc)
MIN=11.0
scripts/fetch-libwarpzone.sh universal-apple-darwin
WZL=.deps/libwarpzone/universal-apple-darwin

for A in x86_64 arm64; do
	B=build/release-darwin-$A
	rm -f $B/client/net_warpzone.o $B/client/sys_warpzone.o $B/ded/sys_warpzone.o $B/client/sys_main.o $B/ded/sys_main.o
	make -j"$J" release PLATFORM=darwin ARCH=$A MACOSX_VERSION_MIN=$MIN \
		BUILD_CLIENT=1 BUILD_SERVER=1 BUILD_GAME_SO=0 BUILD_GAME_QVM=0
	make -C mint-arena -j"$J" release PLATFORM=darwin ARCH=$A MACOSX_VERSION_MIN=$MIN BUILD_GAME_QVM=0
	nm build/release-darwin-$A/quake-iii-arena_$A | grep " T _wz_create$" >/dev/null || { echo "libwarpzone not linked ($A)" >&2; exit 1; }
done

OUT=dist/$V
S=$OUT/stage-macos
APP="$S/Warpzone Arena.app"
R="$APP/Contents/Resources"
rm -rf "$S"
mkdir -p "$APP/Contents/MacOS" "$R"
lipo -create build/release-darwin-x86_64/quake-iii-arena_x86_64 build/release-darwin-arm64/quake-iii-arena_arm64 \
	-output "$R/quake-iii-arena.bin"
lipo -create build/release-darwin-x86_64/quake-iii-arena-server_x86_64 build/release-darwin-arm64/quake-iii-arena-server_arm64 \
	-output "$R/quake-iii-arena-server"
cp code/libs/macosx-ub2/libSDL2-2.0.0.dylib "$R/"
cp -r patch-data/baseoa patch-data/baseq3 patch-data/missionpack patch-data/missionpackoa \
	patch-data/fallback-data patch-data/fonts patch-data/i18n patch-data/spearmint-gamelist.txt "$R/"
for A in x86_64 arm64; do
	B=build/release-darwin-$A
	GB=mint-arena/build/release-darwin-$A
	cp $B/spearmint-renderer-opengl1_$A.dylib $B/spearmint-renderer-opengl2_$A.dylib "$R/"
	for g in baseoa baseq3; do cp $GB/baseq3/mint-game_$A.dylib $GB/baseq3/mint-cgame_$A.dylib "$R/$g/"; done
	for g in missionpack missionpackoa; do cp $GB/missionpack/mint-game_$A.dylib $GB/missionpack/mint-cgame_$A.dylib "$R/$g/"; done
done
cp COPYING.txt "$R/COPYING.txt"
mkdir -p "$R/licenses/libwarpzone"
cp $WZL/LICENSE-MIT $WZL/LICENSE-APACHE $WZL/THIRD-PARTY-NOTICES.html "$R/licenses/libwarpzone/"
cp packaging/README-release.txt "$R/README.txt"
cp misc/spearmint.icns "$R/quake-iii-arena.icns" 2>/dev/null || true

cat > "$APP/Contents/MacOS/quake-iii-arena" <<'SH'
#!/bin/sh
# Starts the engine from the app's Resources; launcher arguments (--warpzone-*) go to the engine.
R="$(cd "$(dirname "$0")/../Resources" && pwd)" || exit 1
cd "$R" || exit 1
exec "$R/quake-iii-arena.bin" +set fs_basepath "$R" "$@"
SH
chmod +x "$APP/Contents/MacOS/quake-iii-arena" "$R/quake-iii-arena.bin" "$R/quake-iii-arena-server"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleDevelopmentRegion</key><string>en</string>
	<key>CFBundleExecutable</key><string>quake-iii-arena</string>
	<key>CFBundleIconFile</key><string>quake-iii-arena.icns</string>
	<key>CFBundleIdentifier</key><string>gg.warpzone.arena</string>
	<key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
	<key>CFBundleName</key><string>Warpzone Arena</string>
	<key>CFBundleDisplayName</key><string>Warpzone Arena</string>
	<key>CFBundlePackageType</key><string>APPL</string>
	<key>CFBundleShortVersionString</key><string>$V</string>
	<key>CFBundleVersion</key><string>$V</string>
	<key>LSMinimumSystemVersion</key><string>$MIN</string>
	<key>LSApplicationCategoryType</key><string>public.app-category.action-games</string>
	<key>NSHighResolutionCapable</key><false/>
	<key>NSHumanReadableCopyright</key><string>GPLv3+: id Software, ioquake3 contributors, Spearmint and mint-arena contributors, Warpzone</string>
</dict>
</plist>
PLIST

strip -x "$R/quake-iii-arena.bin" "$R/quake-iii-arena-server" 2>/dev/null || true
find "$R" -name '*.dylib' -exec strip -x {} \; 2>/dev/null || true
# ad-hoc signatures (no Apple developer account: not notarized)
find "$R" \( -name '*.dylib' -o -name 'quake-iii-arena.bin' -o -name 'quake-iii-arena-server' \) -exec codesign --force -s - {} \;
codesign --force -s - "$APP"
codesign --verify --verbose "$APP"
rm -f "$OUT/quake-iii-arena-$V-macos-universal.tar.gz"
tar -C "$S" -czf "$OUT/quake-iii-arena-$V-macos-universal.tar.gz" "Warpzone Arena.app"
rm -rf "$S"
ls -la "$OUT/quake-iii-arena-$V-macos-universal.tar.gz"
