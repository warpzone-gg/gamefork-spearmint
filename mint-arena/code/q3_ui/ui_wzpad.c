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

WARPZONE RESILIENT MULTIPLAYER: CONTROLLERS THAT DROP OUT

The engine (sdl_input.c) keeps a list of players whose controller was
unplugged (in_padLost "3 7", oldest first) and a mask of players that have a
controller (in_padPlayers). A controller plugged in gets the oldest lost seat
back; in_padseat <from> <to> hands a controller to another seat.

When a player in a local match loses their controller, the match pauses and
this overlay asks what to do:

  plug the controller back in       the player is back, the match goes on
  START on a free controller        that controller takes over the seat
  (A) / Enter   a bot plays for the player until a controller comes back
  (B) / Del     the player leaves the match
  (Y) / Esc     keep playing, the seat waits for a controller

A seat a bot fills in for (ui_wzFill<n> = the bot's name) is handed back as
soon as it has a controller again: the bot is kicked, the player drops in.
In online matches nothing pauses; the player gets a notice and the seat
waits (or is taken over with START).

=======================================================================
*/

#include "ui_local.h"

typedef struct {
	menuframework_s	menu;
	int				seat;		// local player whose controller is gone
	qhandle_t		glyphA, glyphB, glyphY, glyphStart;
} padLostMenu_t;

static padLostMenu_t	s_padLost;
static qboolean			padDismissed[MAX_SPLITVIEW];

static int Pad_LostMask( void ) {
	char	buf[64], *p = buf;
	int		mask = 0, n;

	trap_Cvar_VariableStringBuffer( "in_padLost", buf, sizeof( buf ) );
	while ( *p ) {
		n = atoi( p ) - 1;
		if ( n >= 0 && n < MAX_SPLITVIEW ) {
			mask |= 1 << n;
		}
		while ( *p && *p != ' ' ) {
			p++;
		}
		while ( *p == ' ' ) {
			p++;
		}
	}
	return mask;
}

static int Pad_PlayerMask( void ) {
	return (int)trap_Cvar_VariableValue( "in_padPlayers" );
}

static const char *Pad_FillCvar( int seat ) {
	return va( "ui_wzFill%d", seat + 1 );
}

static qboolean Pad_InMatch( int seat ) {
	return cg.localPlayers[seat].playerNum != -1;
}

/*
=================
Pad_LocalOnly

A local match: we run the server and every human in it is ours.
=================
*/
static qboolean Pad_LocalOnly( void ) {
	int i, j;

	if ( !trap_Cvar_VariableValue( "sv_running" ) ) {
		return qfalse;
	}
	for ( i = 0; i < MAX_CLIENTS; i++ ) {
		if ( !cgs.playerinfo[i].infoValid || cgs.playerinfo[i].botSkill > 0 ) {
			continue;
		}
		for ( j = 0; j < MAX_SPLITVIEW; j++ ) {
			if ( cg.localPlayers[j].playerNum == i ) {
				break;
			}
		}
		if ( j == MAX_SPLITVIEW ) {
			return qfalse;
		}
	}
	return qtrue;
}

static const char *Pad_SeatName( int seat ) {
	static char name[MAX_NAME_LENGTH];
	int pn = cg.localPlayers[seat].playerNum;

	if ( pn >= 0 && pn < MAX_CLIENTS && cgs.playerinfo[pn].infoValid ) {
		Q_strncpyz( name, cgs.playerinfo[pn].name, sizeof( name ) );
	} else {
		trap_Cvar_VariableStringBuffer( Com_LocalPlayerCvarName( seat, "name" ), name, sizeof( name ) );
	}
	Q_CleanStr( name );
	if ( !name[0] ) {
		Com_sprintf( name, sizeof( name ), "Player %d", seat + 1 );
	}
	return name;
}

/*
=================
Pad_BotFill

A bot plays for the seat: the player drops out, a bot named after them joins their team.
=================
*/
static void Pad_BotFill( int seat ) {
	char	bot[MAX_NAME_LENGTH], *team = "free";
	int		pn = cg.localPlayers[seat].playerNum, skill;

	if ( seat == 0 || !trap_Cvar_VariableValue( "sv_running" ) ) {
		return;
	}
	if ( cgs.gametype >= GT_TEAM && pn >= 0 ) {
		team = cgs.playerinfo[pn].team == TEAM_BLUE ? "blue" : "red";
	}
	skill = (int)trap_Cvar_VariableValue( "ui_warpSkill" );
	if ( skill < 1 || skill > 5 ) {
		skill = 3;
	}
	Com_sprintf( bot, sizeof( bot ), "%.24s (bot)", Pad_SeatName( seat ) );
	trap_Cvar_Set( Pad_FillCvar( seat ), bot );
	Com_Printf( "Controller lost: a bot plays for player %d (%s)\n", seat + 1, bot );
	trap_Cmd_ExecuteText( EXEC_INSERT, va( "%s ; addbot random %d %s 0 \"%s\"\n",
		Com_LocalPlayerCvarName( seat, "dropout" ), skill, team, bot ) );
}

/*
=================
UI_WzPadTakeOver

START on the controller of a player who is not in the match: if a seat waits for a
controller (or a bot fills in for it), this controller takes it over.
=================
*/
qboolean UI_WzPadTakeOver( int localPlayerNum ) {
	int		lost = Pad_LostMask(), pads = Pad_PlayerMask(), i;
	char	fill[MAX_NAME_LENGTH];

	if ( localPlayerNum < 0 || localPlayerNum >= MAX_SPLITVIEW || Pad_InMatch( localPlayerNum ) ) {
		return qfalse;
	}
	for ( i = 0; i < UI_MaxSplitView(); i++ ) {
		if ( i == localPlayerNum || ( pads & ( 1 << i ) ) ) {
			continue;
		}
		fill[0] = '\0';
		if ( !Pad_InMatch( i ) ) {
			trap_Cvar_VariableStringBuffer( Pad_FillCvar( i ), fill, sizeof( fill ) );
		}
		if ( ( Pad_InMatch( i ) && ( lost & ( 1 << i ) ) ) || fill[0] ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "in_padseat %d %d\n", localPlayerNum + 1, i + 1 ) );
			return qtrue;
		}
	}
	return qfalse;
}

/*
=================
PadLost_Draw
=================
*/
static void PadLost_Text( float x, float y, const char *str, int style, vec4_t color, float h ) {
	CG_DrawStringCommon( x, y, str, style | UI_SMALLFONT, &uis.smallFont, color, h / 48.0f, 0, 0, 0, -1, -1, 0 );
}

static float PadLost_TextWidth( const char *str, float h ) {
	return CG_DrawStrlenCommon( str, UI_SMALLFONT, &uis.smallFont, 0 ) * h / ( uis.smallFont.pointSize > 0 ? uis.smallFont.pointSize : 16 );
}

static float PadLost_Hint( float x, float y, qhandle_t glyph, const char *label ) {
	trap_R_SetColor( NULL );
	CG_DrawPic( x, y, 20, 20, glyph );
	PadLost_Text( x + 24, y + 4, label, UI_LEFT | UI_DROPSHADOW, color_white, 12 );
	return 24 + PadLost_TextWidth( label, 12 ) + 22;
}

static void PadLost_Draw( void ) {
	static vec4_t	dim = { 0.0f, 0.0f, 0.0f, 0.6f };
	static vec4_t	box = { 0.05f, 0.05f, 0.08f, 0.9f };
	static vec4_t	warn = { 1.0f, 0.55f, 0.1f, 1.0f };
	int				seat = s_padLost.seat;
	float			x, w;
	const char		*s;

	// the controller came back, someone took the seat over or the player left
	if ( ( Pad_PlayerMask() & ( 1 << seat ) ) || !Pad_InMatch( seat ) ) {
		UI_PopMenu();
		return;
	}

	CG_FillRect( 0, 0, 640, 480, dim );
	CG_FillRect( 70, 150, 500, 180, box );
	CG_FillRect( 70, 150, 500, 3, warn );
	PadLost_Text( 320, 166, WZ_T( "q3-pad-lost-title", "CONTROLLER DISCONNECTED" ), UI_CENTER | UI_DROPSHADOW, warn, 20 );
	s = Pad_SeatName( seat );
	if ( Q_stricmp( s, va( "Player %d", seat + 1 ) ) ) {
		s = va( "%s (P%d)", s, seat + 1 );
	}
	PadLost_Text( 320, 198, va( WZ_T( "q3-pad-lost-paused", "%s lost their controller - the match is paused." ), s ),
		UI_CENTER | UI_DROPSHADOW, color_white, 13 );
	PadLost_Text( 320, 220, WZ_T( "q3-pad-lost-help", "Plug it back in, or press START on a free controller to take over." ),
		UI_CENTER | UI_DROPSHADOW, color_white, 12 );

	// the hints, centred
	if ( seat > 0 ) {
		w = 3 * 46 + PadLost_TextWidth( WZ_T( "q3-pad-bot", "a bot plays" ), 12 ) + PadLost_TextWidth( va( WZ_T( "q3-pad-leaves", "P%d leaves" ), seat + 1 ), 12 )
			+ PadLost_TextWidth( WZ_T( "q3-pad-wait", "wait" ), 12 );
	} else {
		w = 46 + PadLost_TextWidth( WZ_T( "q3-pad-wait", "wait" ), 12 );
	}
	x = 320 - w / 2 + 11;
	if ( seat > 0 ) {
		x += PadLost_Hint( x, 280, s_padLost.glyphA, WZ_T( "q3-pad-bot", "a bot plays" ) );
		s = va( WZ_T( "q3-pad-leaves", "P%d leaves" ), seat + 1 );
		x += PadLost_Hint( x, 280, s_padLost.glyphB, s );
	}
	PadLost_Hint( x, 280, s_padLost.glyphY, WZ_T( "q3-pad-wait", "wait" ) );
}

/*
=================
PadLost_Key
=================
*/
static sfxHandle_t PadLost_Key( int key ) {
	int base = Key_JoyBase( key ), from = Key_JoyPlayer( key ), seat = s_padLost.seat;

	if ( from < 0 ) {
		switch ( key ) {
		case K_ENTER: case K_KP_ENTER: base = K_JOY_A; break;
		case K_DEL: case K_BACKSPACE: base = K_JOY_B; break;
		case K_ESCAPE: base = K_JOY_Y; break;
		default: return 0;
		}
	}

	// START on a controller that is not playing takes the seat over
	if ( base == K_JOY_START && from >= 0 && from != seat && !Pad_InMatch( from ) ) {
		trap_Cmd_ExecuteText( EXEC_NOW, va( "in_padseat %d %d\n", from + 1, seat + 1 ) );
		return menu_in_sound;
	}

	switch ( base ) {
	case K_JOY_A:
		if ( seat == 0 ) {
			return menu_buzz_sound;
		}
		padDismissed[seat] = qtrue;
		Pad_BotFill( seat );
		UI_PopMenu();
		return 0;
	case K_JOY_B:
		if ( seat == 0 ) {
			return menu_buzz_sound;
		}
		padDismissed[seat] = qtrue;
		trap_Cmd_ExecuteText( EXEC_NOW, va( "in_padforget %d\n", seat + 1 ) );
		trap_Cmd_ExecuteText( EXEC_INSERT, va( "%s\n", Com_LocalPlayerCvarName( seat, "dropout" ) ) );
		UI_PopMenu();
		return 0;
	case K_JOY_Y:
	case K_JOY_START:
		padDismissed[seat] = qtrue;
		UI_PopMenu();
		return 0;
	}
	return 0;
}

static void UI_WzPadLostMenu( int seat ) {
	memset( &s_padLost, 0, sizeof( s_padLost ) );
	s_padLost.seat = seat;
	s_padLost.glyphA = trap_R_RegisterShaderNoMip( "gfx/wz/pad_a" );
	s_padLost.glyphB = trap_R_RegisterShaderNoMip( "gfx/wz/pad_b" );
	s_padLost.glyphY = trap_R_RegisterShaderNoMip( "gfx/wz/pad_y" );
	s_padLost.glyphStart = trap_R_RegisterShaderNoMip( "gfx/wz/pad_start" );

	s_padLost.menu.draw = PadLost_Draw;
	s_padLost.menu.key = PadLost_Key;
	s_padLost.menu.fullscreen = qfalse;
	s_padLost.menu.wzNoCursor = qtrue;

	uis.menusp = 0;
	UI_PushMenu( &s_padLost.menu );
	trap_Cvar_SetValue( "cl_paused", 1 );
	Com_Printf( "Controller of player %d lost: match paused\n", seat + 1 );
}

/*
=================
UI_WzPadFrame

Every frame in a match: hand seats back from the bots, pause for lost controllers.
=================
*/
void UI_WzPadFrame( void ) {
	char	fill[MAX_NAME_LENGTH];
	int		lost, pads, i;

	if ( cg.connState != CA_ACTIVE || !cg.connected || trap_GetDemoState() == DS_PLAYBACK ) {
		return;
	}
	lost = Pad_LostMask();
	pads = Pad_PlayerMask();

	for ( i = 0; i < UI_MaxSplitView(); i++ ) {
		if ( !( pads & ( 1 << i ) ) ) {
			continue;
		}
		padDismissed[i] = qfalse;
		if ( Pad_InMatch( i ) ) {
			continue;
		}
		trap_Cvar_VariableStringBuffer( Pad_FillCvar( i ), fill, sizeof( fill ) );
		if ( fill[0] ) {
			// the seat has a controller again: the bot goes, the player comes back
			Com_Printf( "Player %d is back, %s leaves\n", i + 1, fill );
			trap_Cvar_Set( Pad_FillCvar( i ), "" );
			trap_Cmd_ExecuteText( EXEC_INSERT, va( "kick \"%s\" ; %s\n", fill, Com_LocalPlayerCvarName( i, "dropin" ) ) );
		}
	}

	if ( Key_GetCatcher() & ( KEYCATCH_UI | KEYCATCH_CONSOLE ) ) {
		return;
	}
	for ( i = 0; i < UI_MaxSplitView(); i++ ) {
		if ( !( lost & ( 1 << i ) ) || ( pads & ( 1 << i ) ) || !Pad_InMatch( i ) || padDismissed[i] ) {
			continue;
		}
		if ( Pad_LocalOnly() ) {
			UI_WzPadLostMenu( i );
		} else {
			padDismissed[i] = qtrue;
			CG_CenterPrint( i, WZ_T( "q3-pad-lost-online", "Controller disconnected:\nplug it back in or press START\non a free controller" ), SCREEN_HEIGHT * 0.30, 0.5 );
		}
		return;
	}
}

/*
=================
UI_WzPadClear

A new match or the main menu: no bots fill in any more.
=================
*/
void UI_WzPadClear( void ) {
	int i;

	for ( i = 0; i < MAX_SPLITVIEW; i++ ) {
		trap_Cvar_Set( Pad_FillCvar( i ), "" );
		padDismissed[i] = qfalse;
	}
}
