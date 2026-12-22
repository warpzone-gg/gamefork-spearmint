/*
===========================================================================
Copyright (C) 2026 Warpzone

This file is part of Spearmint Source Code.

Spearmint Source Code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 3 of the License,
or (at your option) any later version.

Spearmint Source Code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Spearmint Source Code.  If not, see <http://www.gnu.org/licenses/>.
===========================================================================
*/
//
/*
=======================================================================

WARPZONE WARP MODE AND THE WARP MENU

Warp mode drops everyone straight into a match: WARP on the main menu, or a
start in warp mode (the launcher's Warp, another game's switch, "Start games
in warp mode": the engine sets wz_warpLaunch). Every connected controller is
a player; the match has the same settings as the last one (ui_warpGametype,
ui_warpMap, ui_warpSkill, ui_warpBots, written by every match started from the
Start Server menu), or a free for all with three bots the first time.

In warp mode (ui_warp 1) START / Esc opens the warp menu instead of the
in-game menu, with the layout of every Warpzone game:

  the match summary on top        (Y) / M   change mode, map, settings
  a tile per player               (RB) / P  players: add bots  (LB: remove)
  (A) / Enter / START  resume     (X) / G   switch game
  (B) held / Q held    quit to the main menu

Switch game lists every Warpzone game the players can play (the engine's
wz_warpgames) and hands them over (wz_warpswitch <id>), then quits.

=======================================================================
*/

#include "ui_local.h"

#define WARP_HOLD_MS		900
#define WARP_LIST_ROWS		9
#define WARP_MAX_GAMES		32

typedef enum { WARP_PAGE_MAIN, WARP_PAGE_SWITCH } warpPage_t;

typedef struct {
	menuframework_s	menu;
	warpPage_t		page;

	int				holdKey;		// key held for quit (0: none)
	int				holdStart;

	int				numGames;
	int				cursor;
	int				top;
	char			gameId[WARP_MAX_GAMES][64];
	char			gameName[WARP_MAX_GAMES][64];
	qboolean		gameInstalled[WARP_MAX_GAMES];
	int				switchTime;		// switch requested (waiting for quit)

	qhandle_t		glyphA, glyphB, glyphX, glyphY, glyphLB, glyphRB, glyphStart, glyphDpadUD;

	// touch / mouse: the button hints drawn this frame, a tap on one is that button
	int				numHits;
	struct { float x, y, w, h; int key; } hit[12];
} warpMenu_t;

static warpMenu_t s_warp;

/*
=================
Warp_GametypeName
=================
*/
static const char *Warp_GametypeName( int gt ) {
	switch ( gt ) {
	case GT_FFA:			return WZ_T( "q3-gt-ffa", "Free For All" );
	case GT_TOURNAMENT:		return WZ_T( "q3-gt-tourney", "Tournament" );
	case GT_SINGLE_PLAYER:	return WZ_T( "q3-gt-sp", "Single Player" );
	case GT_TEAM:			return WZ_T( "q3-gt-team", "Team Deathmatch" );
	case GT_CTF:			return WZ_T( "q3-gt-ctf", "Capture the Flag" );
#ifdef MISSIONPACK
	case GT_1FCTF:			return WZ_T( "q3-gt-1fctf", "One Flag CTF" );
	case GT_OBELISK:		return WZ_T( "q3-gt-obelisk", "Overload" );
	case GT_HARVESTER:		return WZ_T( "q3-gt-harvester", "Harvester" );
#endif
	}
	return WZ_T( "q3-gt-match", "Match" );
}

static const char *Warp_GametypePrefix( int gt ) {
	switch ( gt ) {
	case GT_TOURNAMENT:	return "tourney";
	case GT_TEAM:		return "team";
	case GT_CTF:		return "ctf";
#ifdef MISSIONPACK
	case GT_1FCTF:		return "1flag";
	case GT_OBELISK:	return "obelisk";
	case GT_HARVESTER:	return "harvester";
#endif
	}
	return "ffa";
}

/*
=================
UI_WarpRemember

Every local match started from the Start Server menu is what warp mode starts next time.
bots: "name/team/skill ..." (team "-" outside team modes; no skill: ui_warpSkill).
=================
*/
static void Warp_RegisterCvars( void ) {
	trap_Cvar_Register( NULL, "ui_warpGametype", "0", CVAR_ARCHIVE );
	trap_Cvar_Register( NULL, "ui_warpMap", "", CVAR_ARCHIVE );
	trap_Cvar_Register( NULL, "ui_warpSkill", "2", CVAR_ARCHIVE );
	trap_Cvar_Register( NULL, "ui_warpBots", "", CVAR_ARCHIVE );
}

void UI_WarpRemember( int gametype, const char *map, int skill, const char *bots ) {
	UI_WzPadClear();	// a new match: no bots fill in for anyone
	Warp_RegisterCvars();
	trap_Cvar_SetValue( "ui_warpGametype", gametype );
	trap_Cvar_Set( "ui_warpMap", map );
	trap_Cvar_SetValue( "ui_warpSkill", skill );
	trap_Cvar_Set( "ui_warpBots", bots );
}

/*
=================
Warp_DefaultMatch

First warp: a free for all on a random map with three random bots.
=================
*/
static void Warp_DefaultMatch( char *map, int mapSize, char *bots, int botsSize ) {
	int			n, i, pick, tries;
	const char	*info;

	map[0] = '\0';
	bots[0] = '\0';

	n = UI_GetNumArenas();
	for ( tries = 0; tries < 64 && n > 0 && !map[0]; tries++ ) {
		pick = rand() % n;
		info = UI_GetArenaInfoByNumber( pick );
		if ( info && Q_stristr( Info_ValueForKey( info, "type" ), "ffa" ) ) {
			Q_strncpyz( map, Info_ValueForKey( info, "map" ), mapSize );
		}
	}
	if ( !map[0] && n > 0 ) {
		Q_strncpyz( map, Info_ValueForKey( UI_GetArenaInfoByNumber( 0 ), "map" ), mapSize );
	}

	n = UI_GetNumBots();
	for ( i = 0, tries = 0; i < 3 && n > 0 && tries < 64; tries++ ) {
		const char *name;

		info = UI_GetBotInfoByNumber( rand() % n );
		name = info ? Info_ValueForKey( info, "name" ) : "";
		if ( !name[0] || Q_stristr( bots, va( "%s/", name ) ) ) {
			continue;
		}
		Q_strcat( bots, botsSize, va( "%s%s/-", bots[0] ? " " : "", name ) );
		i++;
	}
}

/*
=================
UI_WarpStart

Start a match with last time's settings for every connected controller.
=================
*/
void UI_WarpStart( void ) {
	char	map[MAX_QPATH], bots[1024], tok[128], *p, *slash;
	int		gametype, skill, botSkill, players, mask, numBots = 0, maxplayers, i;
	char	pre[16], cmd[2048];

	Warp_RegisterCvars();
	trap_Cvar_VariableStringBuffer( "ui_warpMap", map, sizeof( map ) );
	trap_Cvar_VariableStringBuffer( "ui_warpBots", bots, sizeof( bots ) );
	gametype = (int)trap_Cvar_VariableValue( "ui_warpGametype" );
	skill = (int)trap_Cvar_VariableValue( "ui_warpSkill" );

	if ( !map[0] ) {
		gametype = GT_FFA;
		skill = 2;
		Warp_DefaultMatch( map, sizeof( map ), bots, sizeof( bots ) );
		UI_WarpRemember( gametype, map, skill, bots );
	}
	if ( !map[0] ) {
		Com_Printf( "Warp: no maps found\n" );
		return;
	}
	if ( gametype == GT_SINGLE_PLAYER ) {
		gametype = GT_FFA;
	}
	skill = Com_Clamp( 1, 5, skill );

	// the players: everyone with a controller (or the hand-off's players), at least one
	players = (int)trap_Cvar_VariableValue( "in_numControllers" );
	if ( trap_Cvar_VariableValue( "wz_warpPlayers" ) > players ) {
		players = (int)trap_Cvar_VariableValue( "wz_warpPlayers" );
	}
	players = Com_Clamp( 1, UI_MaxSplitView(), players );
	mask = ( 1 << players ) - 1;

	// players who never picked a name get "Player N"
	for ( i = 0; i < players; i++ ) {
		char name[MAX_NAME_LENGTH];

		trap_Cvar_VariableStringBuffer( Com_LocalPlayerCvarName( i, "name" ), name, sizeof( name ) );
		if ( !name[0] || !Q_stricmpn( name, "UnnamedPlayer", 13 ) ) {
			trap_Cvar_Set( Com_LocalPlayerCvarName( i, "name" ), va( "Player %d", i + 1 ) );
		}
	}
	trap_Cvar_SetValue( "cl_localPlayers", mask );
	trap_Cvar_SetValue( "ui_wzJoined", mask );

	for ( p = bots; *p; ) {
		while ( *p == ' ' ) {
			p++;
		}
		if ( *p ) {
			numBots++;
		}
		while ( *p && *p != ' ' ) {
			p++;
		}
	}

	// room for every local player to drop in, and for guests when hosting online
	maxplayers = numBots + UI_MaxSplitView();
	if ( trap_Cvar_VariableValue( "wz_autohost" ) ) {
		maxplayers += 24;
	}
	trap_Cvar_SetValue( "sv_maxclients", Com_Clamp( 0, 48, maxplayers ) );
	trap_Cvar_SetValue( "dedicated", 0 );
	trap_Cvar_SetValue( "sv_public", 0 );
	trap_Cvar_SetValue( "sv_pure", 0 );	// like the Start Server default: our loose art (button glyphs) loads

	Q_strncpyz( pre, Warp_GametypePrefix( gametype ), sizeof( pre ) );
	if ( gametype >= GT_CTF ) {
		trap_Cvar_SetValue( "capturelimit", trap_Cvar_VariableValue( va( "ui_%s_capturelimit", pre ) ) );
	} else {
		trap_Cvar_SetValue( "fraglimit", trap_Cvar_VariableValue( va( "ui_%s_fraglimit", pre ) ) );
	}
	trap_Cvar_SetValue( "timelimit", trap_Cvar_VariableValue( va( "ui_%s_timelimit", pre ) ) );
	trap_Cvar_SetValue( "g_instagib", trap_Cvar_VariableValue( va( "ui_%s_instagib", pre ) ) );
	if ( gametype >= GT_TEAM ) {
		trap_Cvar_SetValue( "g_friendlyfire", trap_Cvar_VariableValue( va( "ui_%s_friendly", pre ) ) );
	}

	trap_Cvar_Set( "ui_warp", "1" );
	UI_WzPadClear();
	Com_Printf( "Warp: %s on %s, %d players, %d bots\n", Warp_GametypeName( gametype ), map, players, numBots );

	// one inserted line: a start in warp mode goes before any other startup commands
	Com_sprintf( cmd, sizeof( cmd ), "wait ; wait ; g_gametype %d ; map %s ; %swait 3", gametype, map,
		trap_Cvar_VariableValue( "sv_running" ) ? "kickbots ; " : "" );
	for ( p = bots; *p; ) {
		while ( *p == ' ' ) {
			p++;
		}
		for ( i = 0; *p && *p != ' ' && i < (int)sizeof( tok ) - 1; i++ ) {
			tok[i] = *p++;
		}
		tok[i] = '\0';
		if ( !tok[0] ) {
			continue;
		}
		botSkill = skill;
		slash = strchr( tok, '/' );
		if ( slash ) {
			char *s2;

			*slash++ = '\0';
			s2 = strchr( slash, '/' );
			if ( s2 ) {
				*s2++ = '\0';
				if ( atoi( s2 ) >= 1 && atoi( s2 ) <= 5 ) {
					botSkill = atoi( s2 );	// difficulty per seat
				}
			}
		}
		if ( gametype >= GT_TEAM && slash && *slash && *slash != '-' ) {
			Q_strcat( cmd, sizeof( cmd ), va( " ; addbot %s %i %s", tok, botSkill, slash ) );
		} else {
			Q_strcat( cmd, sizeof( cmd ), va( " ; addbot %s %i", tok, botSkill ) );
		}
	}
	Q_strcat( cmd, sizeof( cmd ), "\n" );
	trap_Cmd_ExecuteText( EXEC_INSERT, cmd );
}

/*
=================
UI_WarpAutoStart

Main menu: a start in warp mode goes straight into the match (once).
=================
*/
qboolean UI_WarpAutoStart( void ) {
	if ( !trap_Cvar_VariableValue( "wz_warpLaunch" ) || trap_Cvar_VariableValue( "ui_warpAutoDone" ) ) {
		return qfalse;
	}
	trap_Cvar_Set( "ui_warpAutoDone", "1" );
	UI_WarpStart();
	return qtrue;
}

/*
=================
Warp_LoadGames
=================
*/
static void Warp_LoadGames( void ) {
	int i;

	trap_Cmd_ExecuteText( EXEC_NOW, "wz_warpgames quiet\n" );
	s_warp.numGames = Com_Clamp( 0, WARP_MAX_GAMES, (int)trap_Cvar_VariableValue( "wz_warpGames" ) );
	for ( i = 0; i < s_warp.numGames; i++ ) {
		trap_Cvar_VariableStringBuffer( va( "wz_warpGameId%d", i ), s_warp.gameId[i], sizeof( s_warp.gameId[i] ) );
		trap_Cvar_VariableStringBuffer( va( "wz_warpGameName%d", i ), s_warp.gameName[i], sizeof( s_warp.gameName[i] ) );
		s_warp.gameInstalled[i] = trap_Cvar_VariableValue( va( "wz_warpGameInst%d", i ) ) != 0;
	}
	s_warp.cursor = 0;
	s_warp.top = 0;
}

/*
=================
Warp text helpers (small font at a given height)
=================
*/
static void Warp_Text( float x, float y, const char *str, int style, vec4_t color, float h ) {
	CG_DrawStringCommon( x, y, str, style | UI_SMALLFONT, &uis.smallFont, color, h / 48.0f, 0, 0, 0, -1, -1, 0 );
}

static float Warp_TextWidth( const char *str, float h ) {
	return CG_DrawStrlenCommon( str, UI_SMALLFONT, &uis.smallFont, 0 ) * h / ( uis.smallFont.pointSize > 0 ? uis.smallFont.pointSize : 16 );
}

static float Warp_Glyph( float x, float y, float size, qhandle_t glyph, const char *label, float th, vec4_t color ) {
	float w = size;

	trap_R_SetColor( NULL );
	CG_DrawPic( x, y, size, size, glyph );
	if ( label && label[0] ) {
		Warp_Text( x + size + 3, y + ( size - th ) / 2, label, UI_LEFT | UI_DROPSHADOW, color, th );
		w += 3 + Warp_TextWidth( label, th );
	}
	return w;
}

// a button hint that can also be tapped (or clicked)
static float Warp_Action( float x, float y, float size, qhandle_t glyph, const char *label, float th, vec4_t color, int key ) {
	float w = Warp_Glyph( x, y, size, glyph, label, th, color );

	if ( s_warp.numHits < ARRAY_LEN( s_warp.hit ) ) {
		s_warp.hit[s_warp.numHits].x = x - 4;
		s_warp.hit[s_warp.numHits].y = y - 6;
		s_warp.hit[s_warp.numHits].w = w + 8;
		s_warp.hit[s_warp.numHits].h = size + 12;
		s_warp.hit[s_warp.numHits].key = key;
		s_warp.numHits++;
	}
	return w;
}

static int Warp_HitKey( void ) {
	int i;

	for ( i = 0; i < s_warp.numHits; i++ ) {
		if ( uis.cursorx >= s_warp.hit[i].x && uis.cursorx < s_warp.hit[i].x + s_warp.hit[i].w
			&& uis.cursory >= s_warp.hit[i].y && uis.cursory < s_warp.hit[i].y + s_warp.hit[i].h ) {
			return s_warp.hit[i].key;
		}
	}
	return 0;
}

/*
=================
Warp_Summary
=================
*/
static void Warp_Summary( char *out, int size ) {
	char	info[MAX_INFO_STRING];
	int		gt, limit, tl;

	trap_GetConfigString( CS_SERVERINFO, info, sizeof( info ) );
	gt = atoi( Info_ValueForKey( info, "g_gametype" ) );
	Com_sprintf( out, size, "%s  -  %s", Warp_GametypeName( gt ), Info_ValueForKey( info, "mapname" ) );
	if ( gt >= GT_CTF ) {
		limit = atoi( Info_ValueForKey( info, "capturelimit" ) );
		if ( limit > 0 ) {
			Q_strcat( out, size, va( WZ_T( "q3-warp-captures", "  -  %d captures" ), limit ) );
		}
	} else {
		limit = atoi( Info_ValueForKey( info, "fraglimit" ) );
		if ( limit > 0 ) {
			Q_strcat( out, size, va( WZ_T( "q3-warp-first-to", "  -  first to %d" ), limit ) );
		}
	}
	tl = atoi( Info_ValueForKey( info, "timelimit" ) );
	if ( tl > 0 ) {
		Q_strcat( out, size, va( WZ_T( "q3-warp-minutes", "  -  %d min" ), tl ) );
	}
}

/*
=================
Warp_DrawTile
=================
*/
static void Warp_DrawTile( float x, float y, float w, float h, int playerNum, int localNum ) {
	static vec4_t	tileColor = { 0.0f, 0.0f, 0.0f, 0.7f };
	static vec4_t	labelColor = { 0.75f, 0.75f, 0.75f, 1.0f };
	playerInfo_t	*pi = &cgs.playerinfo[playerNum];
	vec4_t			pc;
	float			th = h < 60 ? 8 : 10, icon = h - 12, tx;
	const char		*who;
	int				score = 0, i;

	if ( icon > 40 ) {
		icon = 40;
	}
	CG_FillRect( x, y, w, h, tileColor );
	VectorCopy( pi->color1, pc );
	pc[3] = 1.0f;
	if ( pc[0] + pc[1] + pc[2] < 0.1f ) {
		VectorSet( pc, 0.6f, 0.6f, 0.6f );
	}
	CG_FillRect( x, y, 3, h, pc );

	trap_R_SetColor( NULL );
	if ( pi->modelIcon ) {
		CG_DrawPic( x + 6, y + 6, icon, icon, pi->modelIcon );
	}
	tx = x + 6 + icon + 6;

	for ( i = 0; i < cg.numScores; i++ ) {
		if ( cg.scores[i].playerNum == playerNum ) {
			score = cg.scores[i].score;
			break;
		}
	}

	Warp_Text( tx, y + 5, pi->name, UI_LEFT | UI_DROPSHADOW, color_white, th + 2 );

	if ( localNum >= 0 ) {
		who = localNum < (int)trap_Cvar_VariableValue( "in_numControllers" ) ? va( WZ_T( "q3-warp-controller", "P%d  -  controller %d" ), localNum + 1, localNum + 1 )
			: ( localNum == 0 ? WZ_T( "q3-warp-keyboard", "P1  -  keyboard & mouse" ) : va( "P%d", localNum + 1 ) );
	} else if ( pi->botSkill > 0 ) {
		who = va( WZ_T( "q3-warp-bot-skill", "bot  -  skill %d" ), pi->botSkill );
	} else {
		who = WZ_T( "q3-warp-online", "online" );
	}
	Warp_Text( tx, y + 7 + th + 2, who, UI_LEFT, labelColor, th );

	if ( cgs.gametype >= GT_TEAM ) {
		Warp_Text( tx, y + 9 + th * 2 + 2, va( pi->team == TEAM_RED ? WZ_T( "q3-warp-team-red", "red team  -  score %d" ) : pi->team == TEAM_BLUE ? WZ_T( "q3-warp-team-blue", "blue team  -  score %d" ) : WZ_T( "q3-warp-team-none", "no team  -  score %d" ),
			score ), UI_LEFT, labelColor, th );
	} else {
		Warp_Text( tx, y + 9 + th * 2 + 2, va( WZ_T( "q3-warp-score", "score %d" ), score ), UI_LEFT, labelColor, th );
	}
}

/*
=================
Warp_DrawMain
=================
*/
static void Warp_DrawMain( void ) {
	static vec4_t	barColor = { 0.0f, 0.0f, 0.0f, 0.75f };
	static vec4_t	holdColor = { 0.9f, 0.2f, 0.1f, 1.0f };
	char			summary[256];
	int				players[MAX_CLIENTS], local[MAX_CLIENTS], n = 0, i, j, cols, rows;
	float			x, y, tw, th, gap = 6, x0, y0;

	// the match on top, (Y) to change it
	Warp_Summary( summary, sizeof( summary ) );
	CG_FillRect( 0, 0, 640, 44, barColor );
	Warp_Text( 12, 6, WZ_T( "q3-warp-title", "WARP" ), UI_LEFT | UI_DROPSHADOW, text_color_highlight, 14 );
	Warp_Text( 12, 24, summary, UI_LEFT | UI_DROPSHADOW, color_white, 13 );
	tw = Warp_TextWidth( WZ_T( "q3-hint-change", "change" ), 11 ) + 22;
	Warp_Action( 628 - tw, 12, 18, s_warp.glyphY, WZ_T( "q3-hint-change", "change" ), 11, color_white, K_JOY_Y );

	// a tile per player: the local ones first, then the others
	for ( i = 0; i < UI_MaxSplitView(); i++ ) {
		if ( cg.localPlayers[i].playerNum >= 0 && cg.localPlayers[i].playerNum < MAX_CLIENTS
			&& cgs.playerinfo[cg.localPlayers[i].playerNum].infoValid ) {
			players[n] = cg.localPlayers[i].playerNum;
			local[n++] = i;
		}
	}
	for ( i = 0; i < MAX_CLIENTS && n < MAX_CLIENTS; i++ ) {
		if ( !cgs.playerinfo[i].infoValid ) {
			continue;
		}
		for ( j = 0; j < n && players[j] != i; j++ ) {
		}
		if ( j < n ) {
			continue;
		}
		players[n] = i;
		local[n++] = -1;
	}

	cols = n <= 4 ? 2 : n <= 9 ? 3 : 4;
	rows = ( n + cols - 1 ) / cols;
	if ( rows < 1 ) {
		rows = 1;
	}
	th = ( 380 - gap * ( rows - 1 ) ) / rows;
	if ( th > 64 ) {
		th = 64;
	}
	tw = ( 600 - gap * ( cols - 1 ) ) / cols;
	x0 = 320 - ( cols * tw + ( cols - 1 ) * gap ) / 2;
	y0 = 52 + ( 388 - ( rows * th + ( rows - 1 ) * gap ) ) / 2;
	for ( i = 0; i < n; i++ ) {
		Warp_DrawTile( x0 + ( i % cols ) * ( tw + gap ), y0 + ( i / cols ) * ( th + gap ), tw, th, players[i], local[i] );
	}

	// actions
	CG_FillRect( 0, 446, 640, 34, barColor );
	x = 10;
	y = 452;
	x += Warp_Action( x, y, 22, s_warp.glyphA, WZ_T( "q3-warp-resume", "resume" ), 12, color_white, K_JOY_A ) + 14;
	x += Warp_Action( x, y, 22, s_warp.glyphX, WZ_T( "q3-warp-switch-game", "switch game" ), 12, color_white, K_JOY_X ) + 14;
	x += Warp_Action( x, y, 22, s_warp.glyphRB, WZ_T( "q3-warp-add-bot", "add bot" ), 12, color_white, K_JOY_RIGHTSHOULDER ) + 6;
	x += Warp_Action( x, y, 22, s_warp.glyphLB, WZ_T( "q3-warp-remove-bot", "remove bot" ), 12, color_white, K_JOY_LEFTSHOULDER ) + 14;
	tw = Warp_Action( x, y, 22, s_warp.glyphB, WZ_T( "q3-warp-hold-quit", "hold: quit to menu" ), 12, color_white, K_JOY_B );
	if ( s_warp.holdKey ) {
		float f = (float)( uis.realtime - s_warp.holdStart ) / WARP_HOLD_MS;
		CG_FillRect( x, y + 24, tw * Com_Clamp( 0, 1, f ), 3, holdColor );
	}
	Warp_Text( 630, 466, WZ_T( "q3-warp-keys", "keys: Esc  M  G  P  Q" ), UI_RIGHT, menu_dim_color, 8 );
}

/*
=================
Warp_DrawSwitch
=================
*/
static void Warp_DrawSwitch( void ) {
	static vec4_t	barColor = { 0.0f, 0.0f, 0.0f, 0.8f };
	static vec4_t	rowColor = { 1.0f, 1.0f, 1.0f, 0.15f };
	static vec4_t	subColor = { 0.7f, 0.7f, 0.7f, 1.0f };
	char			err[256];
	int				i, row;
	float			y;

	CG_FillRect( 120, 40, 400, 400, barColor );
	Warp_Text( 320, 50, WZ_T( "q3-warp-switch-title", "SWITCH GAME" ), UI_CENTER | UI_DROPSHADOW, text_color_highlight, 16 );
	Warp_Text( 320, 72, WZ_T( "q3-warp-switch-sub", "everybody here moves to the game you pick" ), UI_CENTER, subColor, 9 );

	if ( s_warp.numGames == 0 ) {
		Warp_Text( 320, 200, WZ_T( "q3-warp-no-games", "No other Warpzone game to switch to." ), UI_CENTER, color_white, 12 );
		Warp_Text( 320, 220, WZ_T( "q3-warp-no-games-sub", "Games show up here once the launcher knows them." ), UI_CENTER, subColor, 9 );
	}
	for ( row = 0, y = 94; row < WARP_LIST_ROWS && s_warp.top + row < s_warp.numGames; row++, y += 32 ) {
		i = s_warp.top + row;
		if ( i == s_warp.cursor ) {
			CG_FillRect( 130, y - 3, 380, 28, rowColor );
		}
		Warp_Text( 142, y, s_warp.gameName[i], UI_LEFT | UI_DROPSHADOW, i == s_warp.cursor ? text_color_highlight : color_white, 13 );
		Warp_Text( 142, y + 15, s_warp.gameInstalled[i] ? WZ_T( "q3-warp-installed", "installed" ) : WZ_T( "q3-warp-not-installed", "the launcher installs it first" ), UI_LEFT, subColor, 9 );
	}
	if ( s_warp.top > 0 ) {
		Warp_Text( 500, 86, "^", UI_CENTER, color_white, 10 );
	}
	if ( s_warp.top + WARP_LIST_ROWS < s_warp.numGames ) {
		Warp_Text( 500, 386, "v", UI_CENTER, color_white, 10 );
	}

	trap_Cvar_VariableStringBuffer( "wz_warpError", err, sizeof( err ) );
	if ( s_warp.switchTime ) {
		Warp_Text( 320, 400, err[0] ? err : WZ_T( "q3-warp-switching", "Switching ..." ), UI_CENTER | UI_DROPSHADOW, err[0] ? color_red : color_white, 11 );
	}

	CG_FillRect( 0, 446, 640, 34, barColor );
	y = 452;
	{
		float x = 10;
		x += Warp_Glyph( x, y, 22, s_warp.glyphDpadUD, WZ_T( "q3-hint-choose", "choose" ), 12, color_white ) + 14;
		x += Warp_Action( x, y, 22, s_warp.glyphA, WZ_T( "q3-warp-switch", "switch" ), 12, color_white, K_JOY_A ) + 14;
		Warp_Action( x, y, 22, s_warp.glyphB, WZ_T( "q3-hint-back", "back" ), 12, color_white, K_JOY_B );
	}
}

/*
=================
Warp_Draw
=================
*/
static void Warp_Draw( void ) {
	// a held quit completes here (UI_WarpKeyUp ends the hold)
	if ( s_warp.holdKey && uis.activemenu == &s_warp.menu ) {
		if ( uis.realtime - s_warp.holdStart >= WARP_HOLD_MS ) {
			s_warp.holdKey = 0;
			trap_Cvar_Set( "ui_warp", "0" );
			UI_ForceMenuOff();
			trap_Cmd_ExecuteText( EXEC_INSERT, "disconnect\n" );
			return;
		}
	}

	s_warp.numHits = 0;
	if ( s_warp.page == WARP_PAGE_SWITCH ) {
		Warp_DrawSwitch();
	} else {
		Warp_DrawMain();
	}
}

/*
=================
Warp_Key
=================
*/
static sfxHandle_t Warp_Key( int key ) {
	int base = Key_JoyBase( key );

	if ( key == K_MOUSE1 ) {
		// a tap: on a button hint, or on a game in the switch list (once to pick, again to switch)
		base = Warp_HitKey();
		if ( !base && s_warp.page == WARP_PAGE_SWITCH && uis.cursorx >= 130 && uis.cursorx < 510 && uis.cursory >= 91 ) {
			int row = ( uis.cursory - 91 ) / 32;

			if ( row < WARP_LIST_ROWS && s_warp.top + row < s_warp.numGames ) {
				if ( s_warp.top + row != s_warp.cursor ) {
					s_warp.cursor = s_warp.top + row;
					return menu_move_sound;
				}
				base = K_JOY_A;
			}
		}
		if ( !base ) {
			return 0;
		}
	} else if ( Key_JoyPlayer( key ) < 0 ) {
		// keyboard: Esc / Enter resume, M change, G switch, P players, Q held quit
		switch ( key ) {
		case K_ESCAPE:		base = s_warp.page == WARP_PAGE_SWITCH ? K_JOY_B : K_JOY_A; break;
		case K_BACKSPACE:	base = s_warp.page == WARP_PAGE_SWITCH ? K_JOY_B : 0; break;
		case K_ENTER: case K_KP_ENTER: base = K_JOY_A; break;
		case 'm': case 'M':	base = K_JOY_Y; break;
		case 'g': case 'G':	base = K_JOY_X; break;
		case 'p': case 'P':	base = K_JOY_RIGHTSHOULDER; break;
		case 'q': case 'Q':	base = K_JOY_B; break;
		case K_UPARROW: case K_KP_UPARROW: base = K_JOY_DPAD_UP; break;
		case K_DOWNARROW: case K_KP_DOWNARROW: base = K_JOY_DPAD_DOWN; break;
		default: return 0;
		}
	}

	if ( s_warp.page == WARP_PAGE_SWITCH ) {
		switch ( base ) {
		case K_JOY_DPAD_UP:
		case K_JOY_LEFTSTICK_UP:
			if ( s_warp.cursor > 0 ) {
				s_warp.cursor--;
			}
			break;
		case K_JOY_DPAD_DOWN:
		case K_JOY_LEFTSTICK_DOWN:
			if ( s_warp.cursor < s_warp.numGames - 1 ) {
				s_warp.cursor++;
			}
			break;
		case K_JOY_A:
		case K_JOY_START:
			if ( s_warp.cursor < s_warp.numGames ) {
				s_warp.switchTime = uis.realtime;
				trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_warpswitch %s\n", s_warp.gameId[s_warp.cursor] ) );
				return menu_in_sound;
			}
			return menu_buzz_sound;
		case K_JOY_B:
			s_warp.page = WARP_PAGE_MAIN;
			return menu_out_sound;
		default:
			return 0;
		}
		if ( s_warp.cursor < s_warp.top ) {
			s_warp.top = s_warp.cursor;
		} else if ( s_warp.cursor >= s_warp.top + WARP_LIST_ROWS ) {
			s_warp.top = s_warp.cursor - WARP_LIST_ROWS + 1;
		}
		return menu_move_sound;
	}

	switch ( base ) {
	case K_JOY_A:
	case K_JOY_START:
		UI_PopMenu();
		return 0;
	case K_JOY_Y:
		UI_WzStartServerMenu( (int)trap_Cvar_VariableValue( "cl_localPlayers" ) );
		return menu_in_sound;
	case K_JOY_X:
		Warp_LoadGames();
		trap_Cvar_Set( "wz_warpError", "" );
		s_warp.switchTime = 0;
		s_warp.page = WARP_PAGE_SWITCH;
		return menu_in_sound;
	case K_JOY_RIGHTSHOULDER:
		UI_AddBotsMenu();
		return menu_in_sound;
	case K_JOY_LEFTSHOULDER:
		UI_RemoveBotsMenu();
		return menu_in_sound;
	case K_JOY_B:
		if ( !s_warp.holdKey ) {
			s_warp.holdKey = key;
			s_warp.holdStart = uis.realtime;
		}
		return 0;
	}
	return 0;
}

/*
=================
UI_WarpMenu_Cache
=================
*/
static void UI_WarpMenu_Cache( void ) {
	s_warp.glyphA = trap_R_RegisterShaderNoMip( "gfx/wz/pad_a" );
	s_warp.glyphB = trap_R_RegisterShaderNoMip( "gfx/wz/pad_b" );
	s_warp.glyphX = trap_R_RegisterShaderNoMip( "gfx/wz/pad_x" );
	s_warp.glyphY = trap_R_RegisterShaderNoMip( "gfx/wz/pad_y" );
	s_warp.glyphLB = trap_R_RegisterShaderNoMip( "gfx/wz/pad_lb" );
	s_warp.glyphRB = trap_R_RegisterShaderNoMip( "gfx/wz/pad_rb" );
	s_warp.glyphStart = trap_R_RegisterShaderNoMip( "gfx/wz/pad_start" );
	s_warp.glyphDpadUD = trap_R_RegisterShaderNoMip( "gfx/wz/pad_dpad_ud" );
}

/*
=================
UI_WarpMenu

START / Esc in warp mode.
=================
*/
void UI_WarpMenu( void ) {
	memset( &s_warp, 0, sizeof( s_warp ) );
	UI_WarpMenu_Cache();
	trap_SendClientCommand( "score" );	// tiles show the current scores

	s_warp.menu.draw = Warp_Draw;
	s_warp.menu.key = Warp_Key;
	s_warp.menu.fullscreen = qfalse;
	s_warp.menu.wrapAround = qtrue;
	s_warp.menu.wzNoCursor = qtrue;

	uis.menusp = 0;
	UI_PushMenu( &s_warp.menu );
}

/*
=================
UI_WarpKeyUp

Key up events do not reach menus; a held quit ends when its key comes up.
=================
*/
void UI_WarpKeyUp( int key ) {
	if ( uis.activemenu == &s_warp.menu && key == s_warp.holdKey ) {
		s_warp.holdKey = 0;
	}
}

/*
=================
UI_WarpActive
=================
*/
qboolean UI_WarpActive( void ) {
	return trap_Cvar_VariableValue( "ui_warp" ) != 0;
}
