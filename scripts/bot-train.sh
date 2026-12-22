#!/bin/sh
# Headless bot training: id's bot interbreeding (genetic item weights), made to work.
#
# A dedicated server runs one endless free for all of BOTS copies of one bot character
# (fast with timescale). Every GENTIME seconds of game time the two best bots (2 x kills - deaths)
# breed a child that replaces the worst, everyone mutates a little, and the best bot's item
# weights are written to <home>/baseoa/botfiles/trained/bots/<char>_i.c. Bots load trained
# weights from there instead of the stock ones (cvar bot_trained 1, the default), and a new
# training run continues from them.
#
# usage: scripts/bot-train.sh [character]     (from the repo; runs the staged dev tree)
#   env: TREE (scratch/run) HOMEDIR (TREE/home) BOTS (8) GENS (10) GENTIME (120)
#        MAP (oa_dm4) TIMESCALE (8) RANGE (0.5: weights may move +-50 %) GAMEDIR (baseoa)
set -e
cd "$(dirname "$0")/.."
CHAR=${1:-sarge}
TREE=${TREE:-scratch/run}
HOMEDIR=${HOMEDIR:-$PWD/$TREE/home}
BOTS=${BOTS:-8}
GENS=${GENS:-10}
GENTIME=${GENTIME:-120}
MAP=${MAP:-oa_dm4}
TIMESCALE=${TIMESCALE:-8}
RANGE=${RANGE:-0.5}
GAMEDIR=${GAMEDIR:-baseoa}
BIN=$(ls "$TREE"/quake-iii-arena-server_x86_64 "$TREE"/quake-iii-arena-server "$TREE"/spearmint-server_x86_64 2>/dev/null | head -1)
[ -n "$BIN" ] || { echo "no dedicated server in $TREE (scripts/stage-dev.sh copies it)"; exit 1; }
LOG=$HOMEDIR/bot-train-$CHAR.log
mkdir -p "$HOMEDIR"
echo "training $BOTS x $CHAR on $MAP: $GENS generations of ${GENTIME}s game time (timescale $TIMESCALE), log $LOG"
# game seconds / timescale = real seconds, plus slack for loading and slow frames
LIMIT=$(( GENS * GENTIME / TIMESCALE * 4 + 120 ))
cd "$TREE"
timeout "$LIMIT" "./$(basename "$BIN")" +set fs_basepath "$PWD" +set fs_homepath "$HOMEDIR" +set fs_game "$GAMEDIR" \
	+set dedicated 1 +set sv_maxclients $(( BOTS + 2 )) +set g_gametype 0 +set fraglimit 0 +set timelimit 0 \
	+set bot_interbreedbots "$BOTS" +set bot_interbreedtime "$GENTIME" +set bot_interbreedgens "$GENS" \
	+set bot_trainrange "$RANGE" +set bot_interbreedchar "$CHAR" +devmap "$MAP" +set timescale "$TIMESCALE" \
	> "$LOG" 2>&1 || true
grep "bot training" "$LOG" || true
OUT=$HOMEDIR/$GAMEDIR/botfiles/trained/bots/${CHAR}_i.c
if grep -q "bot training: done" "$LOG" && [ -f "$OUT" ]; then
	echo "trained weights: $OUT"
else
	echo "training did not finish (see $LOG)"
	exit 1
fi
