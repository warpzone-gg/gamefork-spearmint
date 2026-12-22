#!/bin/sh
# Quake III Arena (Warpzone) launcher script: starts the engine from its own folder.
# Launcher arguments (--warpzone-join <room>, --warpzone-host, ...) go to the engine,
# which reads them itself (code/qcommon/net_warpzone.c) and keeps them off the console.
DIR=$(dirname "$(readlink -f "$0")")
cd "$DIR" || exit 1
exec "$DIR/quake-iii-arena.bin" +set fs_basepath "$DIR" "$@"
