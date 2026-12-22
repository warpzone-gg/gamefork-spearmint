#!/bin/bash
# Quake III Arena for Warpzone (Spearmint) - PortMaster launch script
XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi

source $controlfolder/control.txt
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR="/$directory/ports/quake3wz"
cd "$GAMEDIR" || exit 1
> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1

# settings, OpenArena data (downloaded once, about 400 MB) and saves live in conf/warpzone-q3a
mkdir -p "$GAMEDIR/conf"
export XDG_DATA_HOME="$GAMEDIR/conf"
export LD_LIBRARY_PATH="$GAMEDIR/libs.${DEVICE_ARCH}:$LD_LIBRARY_PATH"
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
# your own Quake III Arena: copy baseq3/pak0.pk3 (and pak1-8) into ports/quake3wz/baseq3
[ -f "$GAMEDIR/baseq3/pak0.pk3" ] && export WARPZONE_DATA_Q3="$GAMEDIR"

W=${DISPLAY_WIDTH:-640}
H=${DISPLAY_HEIGHT:-480}

$GPTOKEYB "quake-iii-arena.${DEVICE_ARCH}" &
pm_platform_helper "$GAMEDIR/quake-iii-arena.${DEVICE_ARCH}"
./quake-iii-arena.${DEVICE_ARCH} +set fs_basepath "$GAMEDIR" +set com_renderer opengl2 +set r_preferOpenGLES 1 \
  +set r_mode -1 +set r_customwidth "$W" +set r_customheight "$H" +set r_fullscreen 1 "$@"

pm_finish
