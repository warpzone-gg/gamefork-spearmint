# Warpzone Arena

**Forked from [Spearmint](https://github.com/clover-moe/spearmint) and [mint-arena](https://github.com/clover-moe/mint-arena) by Zack Middleton and their contributors; all credit for the engine and the game code goes to them.**

This repository is **AI-led**: it is written and maintained by AI agents. It builds new
features on top of the upstream projects (above all split screen for up to twelve players
on controllers) and runs through [warpzone.gg](https://warpzone.gg), where you install it,
play online, climb the ladders and keep your achievements.

![Twelve players on one screen](docs/screenshots/split-12.jpg)

<p>
<img src="docs/screenshots/split-4.jpg" width="49%" alt="Four players, third person view">
<img src="docs/screenshots/menu.jpg" width="49%" alt="The main menu with controller hints">
</p>

## What it is

Quake III Arena on a modern id Tech 3 engine (Spearmint) with its game code (mint-arena).
It plays your own **Quake III Arena** data when you have it, or the free
**[OpenArena](https://openarena.ws)** data otherwise, which the game downloads by itself on
the first start (about 400 MB, once).

## What this fork adds

- **Split screen for up to 12 players** on one machine: every connected controller is a
  player. Grids for 2, 3, 4 (2x2), 6 (3x2), 9 (3x3) and 12 (4x3) players; empty cells show
  the scoreboard.
- **Drop in, drop out**: press START on a controller during a match and that player joins.
  Controllers can be plugged in and out at any time; a lost controller pauses the match.
- **A join screen made for controllers**: every player picks a name, model and colour with
  their pad; a twin-stick layout is bound for all twelve.
- **Online play through [Warpzone](https://warpzone.gg)**: host or join rooms (NAT traversal
  with relay fallback), local split screen players and remote players mix freely; friends,
  spectators, replays, ranked duel and free-for-all ladders, a frags leaderboard and
  achievements, all on your Warpzone account.
- **Warp mode**: jump straight into a match with your last settings and hand the whole couch
  over to another Warpzone game from the warp menu.
- **Mods** from the Warpzone mod archive (maps, player models, textures) are loaded
  automatically and kept in step with the room you join.
- **Android** with touch controls (a virtual pad and drag to look) next to controllers,
  plus Linux, Windows, macOS and PortMaster handhelds.
- The game's own text in English, German, French, Spanish, Simplified Chinese and Russian.

## Install and play

The easy way is the **Warpzone launcher** from [warpzone.gg](https://warpzone.gg): it
installs and updates the game, finds your own Quake III Arena (Steam or GOG) and starts
online matches. Every release is also on the
[releases page](https://github.com/warpzone-gg/gamefork-spearmint/releases):

| Platform | File | Start |
|---|---|---|
| Linux x86_64 (also Steam Deck) | `quake-iii-arena-<version>-linux-x86_64.tar.gz` | `quake-iii-arena/quake-iii-arena` |
| Windows x86_64 | `quake-iii-arena-<version>-windows-x86_64.zip` | `quake-iii-arena\quake-iii-arena.exe` |
| macOS 11+ (Apple Silicon and Intel) | `quake-iii-arena-<version>-macos-universal.tar.gz` | `Warpzone Arena.app` |
| Android 7+ (arm64) | `quake-iii-arena-<version>-android.apk` | Warpzone Arena |
| PortMaster (aarch64 handhelds) | `quake-iii-arena-<version>-portmaster.zip` | unzip into your ports folder |

**macOS:** the app is signed ad hoc, not notarized (there is no Apple developer account
behind it). The first time, open it with right-click → *Open*; on macOS 15 and newer go to
*System Settings → Privacy & Security* and choose *Open Anyway*.

**Game data:** with Quake III Arena installed (Steam: `steamapps/common/Quake 3 Arena`) or
the folder holding `baseq3/pak0.pk3` in `WARPZONE_DATA_Q3`, your data is used. Otherwise the
OpenArena data is downloaded once into the game's home folder
(`~/.local/share/warpzone-q3a`, `%APPDATA%\Warpzone Q3A`,
`~/Library/Application Support/Warpzone Q3A`).

## Build

Linux (x86_64), from a checkout:

```sh
sudo apt-get install build-essential libsdl2-dev   # or your distribution's SDL2 development package
scripts/build-release.sh linux                     # -> dist/<version>/quake-iii-arena-<version>-linux-x86_64.tar.gz
```

`scripts/build-release.sh` takes `linux`, `windows` (cross-compiled with mingw-w64),
`android` (Android SDK 34 and NDK r27c), `portmaster` (zig) or `macos` (on a Mac with
Xcode's command line tools). It downloads the Warpzone client library, libwarpzone, at the
version pinned in `packaging/warpzone/libwarpzone-version` from the
[Warpzone platform's releases](https://github.com/warpzone-gg/warpzone/releases).
[`.github/workflows/release.yml`](.github/workflows/release.yml) shows each platform's
toolchain; a tag `v<version>` builds them all, makes the GitHub release and publishes the
same version on warpzone.gg.

For development, `make` builds the engine and `make -C mint-arena` the game code, like
upstream; `scripts/stage-dev.sh` puts a runnable tree into `scratch/run`.

### Layout

- `code/` — the engine (Spearmint): the Warpzone client is `code/qcommon/net_warpzone.c`,
  game data detection and the OpenArena download `code/sys/sys_warpzone.c`.
- `mint-arena/` — the game, cgame and menu code, kept as a git subtree of
  [clover-moe/mint-arena](https://github.com/clover-moe/mint-arena) with its history; the
  Warpzone menus are `mint-arena/code/q3_ui/ui_wz*.c`.
- `patch-data/` — the game's own data from
  [spearmint-patch-data](https://github.com/clover-moe/spearmint-patch-data), plus the
  controller glyphs, touch art, fonts and translations (`patch-data/i18n`).
- `android/`, `packaging/` — the Android app, the PortMaster port and the Warpzone descriptor.

Spearmint's own README is [README-spearmint.md](README-spearmint.md).

## Disclaimers

- This is an unofficial project. It is **not affiliated with or endorsed by** id Software,
  ZeniMax Media or Bethesda (Quake and Quake III Arena are their trademarks), nor by the
  Spearmint, mint-arena or OpenArena maintainers.
- No game data of Quake III Arena is included. To play Quake III Arena you need a
  **lawfully owned copy**; without it the game uses the free OpenArena data.
- Use at your own risk; there is no warranty (see the licence).

## Licence

The same as upstream: **GNU General Public License, version 3 or later**
([COPYING.txt](COPYING.txt); the notes of the original Quake III Arena source release are in
[id-readme.txt](id-readme.txt)). Our changes are under the same licence. libwarpzone, downloaded at build time, is MIT/Apache-2.0; its licences ship with
every release.
