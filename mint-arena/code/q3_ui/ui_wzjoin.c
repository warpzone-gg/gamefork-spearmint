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

WARPZONE JOIN SCREEN

Controller-first: every controller presses START to join, picks its
Warpzone account (one of this machine's, a new one, or none), a name, a
model and a colour with the d-pad, and presses A when ready. An account
brings back its own name, model and colour (synced through Warpzone, see
net_warpzone.c "Accounts per seat"); X spells a name letter by letter. When all
joined players are ready, START goes on to the map and match settings
with exactly the joined players as humans.

The keyboard drives player 1 (arrows, Enter = A, Backspace = B, Space = START,
Escape goes back).

=======================================================================
*/

#include "ui_local.h"

#define WZJ_MAX_MODELS		256
#define WZJ_ROWS			4	// account, name, model, colour

enum { ROW_ACCOUNT, ROW_NAME, ROW_MODEL, ROW_COLOR };

#define ACCT_GUEST			-1	// wzjSeat_t.acct: no account; numAccounts = link code, +1 new account
#define ACCT_LINK			( s_wzj.numAccounts )
#define ACCT_NEW			( s_wzj.numAccounts + 1 )
#define WZJ_CODE_CHARS		"ABCDEFGHJKMNPQRSTUVWXYZ23456789"	// link codes: no 0 O 1 I L
#define WZJ_CODE_LEN		8
#define WZJ_NAME_CHARS		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-"
#define WZJ_NAME_MAX		16

static const char *wzj_names[] = {
	"Ace", "Blaze", "Comet", "Dash", "Echo", "Flux", "Ghost", "Hex", "Ion", "Jinx",
	"Kilo", "Lynx", "Mako", "Nova", "Onyx", "Pike", "Quill", "Rex", "Sable", "Tango",
	"Vex", "Wolf", "Yeti", "Zed"
};
#define WZJ_NUM_NAMES ARRAY_LEN( wzj_names )

// colour effects in the order the player settings menu shows them
static const int wzj_colors[] = { 4, 8, 6, 9, 2, 10, 3, 11, 1, 12, 5, 13, 7 };
#define WZJ_NUM_COLORS ARRAY_LEN( wzj_colors )

typedef struct {
	qboolean	joined;
	qboolean	ready;
	int			row;
	int			name;		// -1: own name, else index into wzj_names
	char		ownName[MAX_NAME_LENGTH];
	int			model;
	int			color;
	int			acct;		// ACCT_GUEST, index into wz_acctId<i>, ACCT_LINK or ACCT_NEW
	char		code[WZJ_CODE_LEN + 1];
	qboolean	spelling;	// X on the name row: letter by letter
	int			linkError;	// time the link code was refused
	int			cursor;
	qhandle_t	icon;
	int			iconModel;
} wzjSeat_t;

typedef struct {
	menuframework_s	menu;
	wzjSeat_t		seat[MAX_SPLITVIEW];

	int				numModels;
	char			models[WZJ_MAX_MODELS][MAX_QPATH];	// "model/skin"

	int				numAccounts;

	qhandle_t		glyphA, glyphB, glyphX, glyphStart, glyphDpadUD, glyphDpadLR, glyphLB, glyphRB;
	int				startMsgTime;
} wzjoin_t;

static wzjoin_t s_wzj;

/*
=================
WZJ_BuildModelList
=================
*/
static void WZJ_BuildModelList( void ) {
	char	dirlist[4096];
	char	filelist[4096];
	char	skin[MAX_QPATH];
	char	*dirptr, *fileptr;
	int		numdirs, numfiles, i, j, dirlen, filelen;

	s_wzj.numModels = 0;

	numdirs = trap_FS_GetFileList( "models/players", "/", dirlist, sizeof( dirlist ) );
	dirptr = dirlist;
	for ( i = 0; i < numdirs && s_wzj.numModels < WZJ_MAX_MODELS; i++, dirptr += dirlen + 1 ) {
		dirlen = strlen( dirptr );
		if ( dirlen && dirptr[dirlen-1] == '/' ) {
			dirptr[dirlen-1] = '\0';
		}
		if ( !strcmp( dirptr, "." ) || !strcmp( dirptr, ".." ) || !dirptr[0] ) {
			continue;
		}

		numfiles = trap_FS_GetFileList( va( "models/players/%s", dirptr ), "$images", filelist, sizeof( filelist ) );
		fileptr = filelist;
		for ( j = 0; j < numfiles && s_wzj.numModels < WZJ_MAX_MODELS; j++, fileptr += filelen + 1 ) {
			filelen = strlen( fileptr );
			COM_StripExtension( fileptr, skin, sizeof( skin ) );
			if ( Q_stricmpn( skin, "icon_", 5 ) ) {
				continue;
			}
			if ( !Q_stricmp( skin + 5, "default" ) ) {
				Q_strncpyz( s_wzj.models[s_wzj.numModels++], dirptr, MAX_QPATH );
			} else {
				Com_sprintf( s_wzj.models[s_wzj.numModels++], MAX_QPATH, "%s/%s", dirptr, skin + 5 );
			}
		}
	}
}

/*
=================
WZJ_FindModel
=================
*/
static int WZJ_FindModel( const char *model ) {
	char	m[MAX_QPATH];
	int		i, len;

	Q_strncpyz( m, model, sizeof( m ) );
	len = strlen( m );
	if ( len > 8 && !Q_stricmp( m + len - 8, "/default" ) ) {
		m[len - 8] = '\0';
	}

	for ( i = 0; i < s_wzj.numModels; i++ ) {
		if ( !Q_stricmp( s_wzj.models[i], m ) ) {
			return i;
		}
	}
	// "model" without skin matches "model/..." only as a fallback
	for ( i = 0; i < s_wzj.numModels; i++ ) {
		if ( !Q_stricmpn( s_wzj.models[i], m, strlen( m ) ) ) {
			return i;
		}
	}
	return 0;
}

/*
=================
WZJ_SeatName
=================
*/
static const char *WZJ_AcctCvar( const char *what, int i ) {
	static char buf[2][MAX_CVAR_VALUE_STRING];
	static int which;

	which ^= 1;
	trap_Cvar_VariableStringBuffer( va( "wz_acct%s%d", what, i ), buf[which], sizeof( buf[which] ) );
	return buf[which];
}

static qboolean WZJ_IsAccount( wzjSeat_t *s ) {
	return s->acct >= 0 && s->acct < s_wzj.numAccounts;
}

// registered accounts keep their name; new and unclaimed ones may pick one
static qboolean WZJ_NameFixed( wzjSeat_t *s ) {
	return WZJ_IsAccount( s ) && strchr( WZJ_AcctCvar( "Flags", s->acct ), 'r' );
}

static const char *WZJ_SeatName( int n ) {
	wzjSeat_t *s = &s_wzj.seat[n];

	if ( WZJ_NameFixed( s ) ) {
		return WZJ_AcctCvar( "Name", s->acct );
	}
	if ( s->name < 0 ) {
		return s->ownName;
	}
	return wzj_names[s->name % WZJ_NUM_NAMES];
}

/*
=================
WZJ_ColorTaken
=================
*/
static qboolean WZJ_ColorTaken( int n, int color ) {
	int i;

	for ( i = 0; i < MAX_SPLITVIEW; i++ ) {
		if ( i != n && s_wzj.seat[i].joined && s_wzj.seat[i].color == color ) {
			return qtrue;
		}
	}
	return qfalse;
}

/*
=================
WZJ_InitSeat
=================
*/
static qboolean WZJ_AcctTaken( int n, int acct ) {
	int i;

	for ( i = 0; i < MAX_SPLITVIEW; i++ ) {
		if ( i != n && s_wzj.seat[i].joined && s_wzj.seat[i].acct == acct ) {
			return qtrue;
		}
	}
	return qfalse;
}

static int WZJ_FindAccount( const char *id ) {
	int i;

	if ( !id[0] ) {
		return ACCT_GUEST;
	}
	for ( i = 0; i < s_wzj.numAccounts; i++ ) {
		if ( !strcmp( WZJ_AcctCvar( "Id", i ), id ) ) {
			return i;
		}
	}
	return ACCT_GUEST;
}

static void WZJ_RefreshAccounts( void ) {
	s_wzj.numAccounts = Com_Clamp( 0, 32, (int)trap_Cvar_VariableValue( "wz_accounts" ) );
}

static void WZJ_LoadSeat( int n ) {
	wzjSeat_t	*s = &s_wzj.seat[n];
	char		buf[MAX_QPATH];
	int			c, i;

	trap_Cvar_VariableStringBuffer( Com_LocalPlayerCvarName( n, "name" ), buf, sizeof( buf ) );
	Q_CleanStr( buf );
	if ( !buf[0] || !Q_stricmpn( buf, "UnnamedPlayer", 13 ) || !Q_stricmpn( buf, "Player", 6 ) ) {
		Com_sprintf( s->ownName, sizeof( s->ownName ), "Player %d", n + 1 );
	} else {
		Q_strncpyz( s->ownName, buf, sizeof( s->ownName ) );
	}
	s->name = -1;

	trap_Cvar_VariableStringBuffer( Com_LocalPlayerCvarName( n, "model" ), buf, sizeof( buf ) );
	s->model = WZJ_FindModel( buf );

	// own colour, unless another player who joined already has it
	c = (int)trap_Cvar_VariableValue( Com_LocalPlayerCvarName( n, "color1" ) );
	s->color = n % WZJ_NUM_COLORS;
	for ( i = 0; i < WZJ_NUM_COLORS; i++ ) {
		if ( wzj_colors[i] == c ) {
			s->color = i;
		}
	}
	for ( i = 0; i < WZJ_NUM_COLORS && WZJ_ColorTaken( n, s->color ); i++ ) {
		s->color = ( s->color + 1 ) % WZJ_NUM_COLORS;
	}
}

/*
=================
WZJ_SetAccount

The seat plays as account acct: the engine puts its settings into the seat's cvars.
=================
*/
static void WZJ_SetAccount( int n, int acct ) {
	wzjSeat_t *s = &s_wzj.seat[n];

	s->acct = acct;
	s->spelling = qfalse;
	if ( WZJ_IsAccount( s ) ) {
		trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_acctseat %d %s\n", n + 1, WZJ_AcctCvar( "Id", acct ) ) );
		WZJ_LoadSeat( n );
	} else if ( acct == ACCT_GUEST ) {
		trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_acctseat %d\n", n + 1 ) );
	} else if ( acct == ACCT_LINK ) {
		// the code is spelled on the name row
		s->code[0] = '\0';
		s->row = ROW_NAME;
	} else {
		// new account: start from a name of the list, X spells another
		s->name = ( n * 7 + uis.realtime / 16 ) % WZJ_NUM_NAMES;
	}
}

static void WZJ_InitSeat( int n ) {
	wzjSeat_t	*s = &s_wzj.seat[n];
	char		id[MAX_CVAR_VALUE_STRING];
	int			acct;

	memset( s, 0, sizeof( *s ) );
	s->iconModel = -1;
	s->acct = ACCT_GUEST;
	WZJ_LoadSeat( n );

	// the account this seat had last time; seat 1: the machine's current player
	WZJ_RefreshAccounts();
	trap_Cvar_VariableStringBuffer( n == 0 ? "wz_acctActive" : va( "wz_seatAcct%d", n + 1 ), id, sizeof( id ) );
	acct = WZJ_FindAccount( id );
	if ( acct != ACCT_GUEST && !WZJ_AcctTaken( n, acct ) ) {
		WZJ_SetAccount( n, acct );
	}
}

/*
=================
WZJ_SaveSeat
=================
*/
static void WZJ_SaveSeat( int n ) {
	wzjSeat_t	*s = &s_wzj.seat[n];
	const char	*model;

	trap_Cvar_Set( Com_LocalPlayerCvarName( n, "name" ), WZJ_SeatName( n ) );
	if ( s_wzj.numModels > 0 ) {
		model = s_wzj.models[s->model];
		trap_Cvar_Set( Com_LocalPlayerCvarName( n, "model" ), model );
		trap_Cvar_Set( Com_LocalPlayerCvarName( n, "headmodel" ), model );
		trap_Cvar_Set( Com_LocalPlayerCvarName( n, "team_model" ), model );
		trap_Cvar_Set( Com_LocalPlayerCvarName( n, "team_headmodel" ), model );
	}
	trap_Cvar_SetValue( Com_LocalPlayerCvarName( n, "color1" ), wzj_colors[s->color] );
}

/*
=================
WZJ_ConfirmAccount

Ready: a new account is made, an unclaimed name changed, the settings stored.
=================
*/
static void WZJ_ConfirmAccount( int n ) {
	wzjSeat_t	*s = &s_wzj.seat[n];
	char		id[MAX_CVAR_VALUE_STRING];

	if ( s_wzj.numAccounts <= 0 || s->acct == ACCT_GUEST ) {
		return;
	}
	if ( s->acct == ACCT_NEW ) {
		trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_acctnew %d %s\n", n + 1, WZJ_SeatName( n ) ) );
		WZJ_RefreshAccounts();
		trap_Cvar_VariableStringBuffer( va( "wz_seatAcct%d", n + 1 ), id, sizeof( id ) );
		s->acct = WZJ_FindAccount( id );
	} else {
		// an account without any name (this device's own identity) keeps none: the launcher names it
		if ( !WZJ_NameFixed( s ) && !strchr( WZJ_AcctCvar( "Flags", s->acct ), 'n' )
			&& Q_stricmp( WZJ_SeatName( n ), WZJ_AcctCvar( "Name", s->acct ) ) ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_acctrename %d %s\n", n + 1, WZJ_SeatName( n ) ) );
		}
		trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_acctsave %d\n", n + 1 ) );
	}
	// the engine cleans names up ("Player 1" -> "Player1"): show what it kept
	if ( s->acct >= 0 && !WZJ_NameFixed( s ) ) {
		trap_Cvar_VariableStringBuffer( Com_LocalPlayerCvarName( n, "name" ), s->ownName, sizeof( s->ownName ) );
		s->name = -1;
	}
}

/*
=================
WZJ_NumSeats

Cards on screen: every connected controller, at least one.
=================
*/
static int WZJ_NumSeats( void ) {
	int n = (int)trap_Cvar_VariableValue( "in_numControllers" );
	int i;

	for ( i = 0; i < UI_MaxSplitView(); i++ ) {
		if ( s_wzj.seat[i].joined && i + 1 > n ) {
			n = i + 1;
		}
	}
	return Com_Clamp( 1, UI_MaxSplitView(), n );
}

/*
=================
WZJ_AllReady
=================
*/
static qboolean WZJ_AllReady( void ) {
	int i, joined = 0;

	for ( i = 0; i < UI_MaxSplitView(); i++ ) {
		if ( !s_wzj.seat[i].joined ) {
			continue;
		}
		joined++;
		if ( !s_wzj.seat[i].ready ) {
			return qfalse;
		}
	}
	return joined > 0;
}

/*
=================
WZJ_Start
=================
*/
static void WZJ_Start( void ) {
	int i, mask = 0;

	// player 1 is always in the match (the engine's first local player)
	if ( !s_wzj.seat[0].joined ) {
		WZJ_InitSeat( 0 );
		s_wzj.seat[0].joined = qtrue;
		s_wzj.seat[0].ready = qtrue;
	}

	for ( i = 0; i < UI_MaxSplitView(); i++ ) {
		if ( s_wzj.seat[i].joined ) {
			WZJ_SaveSeat( i );
			mask |= 1 << i;
		}
	}
	trap_Cvar_SetValue( "ui_wzJoined", mask );
	UI_WzStartServerMenu( mask );
}

/*
=================
WZJ_Change
=================
*/
static void WZJ_Change( int n, int dir ) {
	wzjSeat_t *s = &s_wzj.seat[n];

	switch ( s->row ) {
	case ROW_ACCOUNT: {
		// guest, the accounts on this machine (not those of other seats), new account
		int i, a = s->acct;

		if ( s_wzj.numAccounts <= 0 ) {
			break;
		}
		for ( i = 0; i < s_wzj.numAccounts + 3; i++ ) {
			a += dir;
			if ( a < ACCT_GUEST ) {
				a = ACCT_NEW;
			} else if ( a > ACCT_NEW ) {
				a = ACCT_GUEST;
			}
			if ( a == ACCT_GUEST || a >= ACCT_LINK || !WZJ_AcctTaken( n, a ) ) {
				break;
			}
		}
		WZJ_SetAccount( n, a );
		break;
	}
	case ROW_NAME:
		if ( WZJ_NameFixed( s ) || s->acct == ACCT_LINK ) {
			break;
		}
		// -1 is the player's own name, then the list
		s->name += dir;
		if ( s->name < -1 ) {
			s->name = WZJ_NUM_NAMES - 1;
		} else if ( s->name >= (int)WZJ_NUM_NAMES ) {
			s->name = -1;
		}
		break;
	case ROW_MODEL:
		if ( s_wzj.numModels > 0 ) {
			s->model = ( s->model + dir + s_wzj.numModels ) % s_wzj.numModels;
		}
		break;
	case ROW_COLOR:
		s->color = ( s->color + dir + WZJ_NUM_COLORS ) % WZJ_NUM_COLORS;
		break;
	}
}

/*
=================
WZJ_Key
=================
*/
static sfxHandle_t WZJ_Key( int key ) {
	int			n, base;
	wzjSeat_t	*s;

	// Escape (keyboard) always goes back
	if ( key == K_ESCAPE ) {
		UI_PopMenu();
		return menu_out_sound;
	}

	n = Key_JoyPlayer( key );
	base = Key_JoyBase( key );

	if ( n < 0 ) {
		// keyboard and mouse drive player 1
		n = 0;
		switch ( key ) {
		case K_ENTER: case K_KP_ENTER: base = K_JOY_A; break;
		case K_BACKSPACE: case K_MOUSE2: base = K_JOY_B; break;
		case K_UPARROW: case K_KP_UPARROW: base = K_JOY_DPAD_UP; break;
		case K_DOWNARROW: case K_KP_DOWNARROW: base = K_JOY_DPAD_DOWN; break;
		case K_LEFTARROW: case K_KP_LEFTARROW: base = K_JOY_DPAD_LEFT; break;
		case K_RIGHTARROW: case K_KP_RIGHTARROW: base = K_JOY_DPAD_RIGHT; break;
		case K_SPACE: base = K_JOY_START; break;
		default: return 0;
		}
	}
	if ( n >= UI_MaxSplitView() ) {
		return 0;
	}
	s = &s_wzj.seat[n];

	if ( !s->joined ) {
		if ( base == K_JOY_START || base == K_JOY_A ) {
			WZJ_InitSeat( n );
			s->joined = qtrue;
			return menu_in_sound;
		}
		if ( base == K_JOY_B && n == 0 ) {
			UI_PopMenu();
			return menu_out_sound;
		}
		return 0;
	}

	if ( s->ready ) {
		switch ( base ) {
		case K_JOY_START:
		case K_JOY_A:
			if ( WZJ_AllReady() ) {
				WZJ_Start();
				return menu_in_sound;
			}
			s_wzj.startMsgTime = uis.realtime;
			return menu_buzz_sound;
		case K_JOY_B:
			s->ready = qfalse;
			return menu_out_sound;
		}
		return 0;
	}

	if ( s->spelling ) {
		// a name (account names: 3-16 of A-Z a-z 0-9 _ -) or a link code
		qboolean	link = ( s->acct == ACCT_LINK );
		const char	*chars = link ? WZJ_CODE_CHARS : WZJ_NAME_CHARS;
		char		*buf = link ? s->code : s->ownName;
		int			max = link ? WZJ_CODE_LEN : WZJ_NAME_MAX;
		int			len = strlen( buf ), nc = strlen( chars ), c;
		const char	*p;

		switch ( base ) {
		case K_JOY_DPAD_UP: case K_JOY_LEFTSTICK_UP:
		case K_JOY_DPAD_DOWN: case K_JOY_LEFTSTICK_DOWN:
			if ( s->cursor >= len ) {
				buf[len] = chars[0];
				buf[len + 1] = '\0';
				if ( base == K_JOY_DPAD_UP || base == K_JOY_LEFTSTICK_UP ) {
					return menu_move_sound;
				}
			}
			p = strchr( chars, buf[s->cursor] );
			c = p ? p - chars : 0;
			c = ( c + ( ( base == K_JOY_DPAD_UP || base == K_JOY_LEFTSTICK_UP ) ? 1 : -1 ) + nc ) % nc;
			buf[s->cursor] = chars[c];
			return menu_move_sound;
		case K_JOY_DPAD_RIGHT: case K_JOY_LEFTSTICK_RIGHT:
			if ( s->cursor < len && s->cursor < max - 1 ) {
				s->cursor++;
			}
			return menu_move_sound;
		case K_JOY_DPAD_LEFT: case K_JOY_LEFTSTICK_LEFT:
			if ( s->cursor > 0 ) {
				s->cursor--;
			}
			return menu_move_sound;
		case K_JOY_Y:
		case K_JOY_B:
			// delete the letter under the cursor (B on an empty one: stop)
			if ( len == 0 ) {
				s->spelling = qfalse;
				return menu_out_sound;
			}
			if ( s->cursor < len ) {
				memmove( buf + s->cursor, buf + s->cursor + 1, len - s->cursor );
			} else {
				buf[--s->cursor] = '\0';
			}
			return menu_move_sound;
		case K_JOY_A:
		case K_JOY_X:
		case K_JOY_START:
			if ( len < ( link ? WZJ_CODE_LEN : 3 ) ) {
				return menu_buzz_sound;
			}
			s->spelling = qfalse;
			if ( link ) {
				char id[MAX_CVAR_VALUE_STRING];

				trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_acctlink %d %s\n", n + 1, s->code ) );
				WZJ_RefreshAccounts();
				trap_Cvar_VariableStringBuffer( "wz_acctError", id, sizeof( id ) );
				if ( id[0] ) {
					s->linkError = uis.realtime;
					return menu_buzz_sound;
				}
				trap_Cvar_VariableStringBuffer( va( "wz_seatAcct%d", n + 1 ), id, sizeof( id ) );
				s->acct = WZJ_FindAccount( id );
				WZJ_LoadSeat( n );
				s->row = ROW_ACCOUNT;
			}
			return menu_in_sound;
		}
		return 0;
	}

	switch ( base ) {
	case K_JOY_X:
		if ( s->row == ROW_NAME && s->acct == ACCT_LINK ) {
			s->spelling = qtrue;
			s->cursor = strlen( s->code );
			if ( s->cursor >= WZJ_CODE_LEN ) {
				s->cursor = WZJ_CODE_LEN - 1;
			}
			return menu_in_sound;
		}
		if ( s->row == ROW_NAME && !WZJ_NameFixed( s ) ) {
			// spell a name: start from the one shown
			Q_strncpyz( s->ownName, WZJ_SeatName( n ), sizeof( s->ownName ) );
			Q_CleanStr( s->ownName );
			if ( strlen( s->ownName ) > WZJ_NAME_MAX ) {
				s->ownName[WZJ_NAME_MAX] = '\0';
			}
			s->name = -1;
			s->spelling = qtrue;
			s->cursor = strlen( s->ownName );
			if ( s->cursor >= WZJ_NAME_MAX ) {
				s->cursor = WZJ_NAME_MAX - 1;
			}
			return menu_in_sound;
		}
		return menu_buzz_sound;
	case K_JOY_DPAD_UP:
	case K_JOY_LEFTSTICK_UP:
		s->row = ( s->row + WZJ_ROWS - 1 ) % WZJ_ROWS;
		return menu_move_sound;
	case K_JOY_DPAD_DOWN:
	case K_JOY_LEFTSTICK_DOWN:
		s->row = ( s->row + 1 ) % WZJ_ROWS;
		return menu_move_sound;
	case K_JOY_DPAD_LEFT:
	case K_JOY_LEFTSTICK_LEFT:
		WZJ_Change( n, -1 );
		return menu_move_sound;
	case K_JOY_DPAD_RIGHT:
	case K_JOY_LEFTSTICK_RIGHT:
		WZJ_Change( n, 1 );
		return menu_move_sound;
	case K_JOY_LEFTSHOULDER:
		s->row = ROW_MODEL;
		WZJ_Change( n, -1 );
		return menu_move_sound;
	case K_JOY_RIGHTSHOULDER:
		s->row = ROW_MODEL;
		WZJ_Change( n, 1 );
		return menu_move_sound;
	case K_JOY_A:
	case K_JOY_START:
		if ( s->acct == ACCT_LINK ) {
			// no account yet: spell the code first
			s->row = ROW_NAME;
			s->spelling = qtrue;
			s->cursor = strlen( s->code );
			if ( s->cursor >= WZJ_CODE_LEN ) {
				s->cursor = WZJ_CODE_LEN - 1;
			}
			return menu_in_sound;
		}
		s->ready = qtrue;
		WZJ_SaveSeat( n );
		WZJ_ConfirmAccount( n );
		if ( base == K_JOY_START && WZJ_AllReady() ) {
			WZJ_Start();
		}
		return menu_in_sound;
	case K_JOY_B:
		s->joined = qfalse;
		return menu_out_sound;
	}
	return 0;
}

/*
=================
WZJ_Text / WZJ_TextWidth

Small font text at a given height (the UI's tiny font style is not small).
=================
*/
static void WZJ_Text( float x, float y, const char *str, int style, vec4_t color, float h ) {
	CG_DrawStringCommon( x, y, str, style | UI_SMALLFONT, &uis.smallFont, color, h / 48.0f, 0, 0, 0, -1, -1, 0 );
}

static float WZJ_TextWidth( const char *str, float h ) {
	return CG_DrawStrlenCommon( str, UI_SMALLFONT, &uis.smallFont, 0 ) * h / ( uis.smallFont.pointSize > 0 ? uis.smallFont.pointSize : 16 );
}

/*
=================
WZJ_Glyph

Draw a button glyph followed by its label; returns the width used.
=================
*/
static int WZJ_Glyph( float x, float y, float size, qhandle_t glyph, const char *label, float th, vec4_t color ) {
	float w = size;

	trap_R_SetColor( NULL );
	CG_DrawPic( x, y, size, size, glyph );
	if ( label && label[0] ) {
		WZJ_Text( x + size + 3, y + ( size - th ) / 2, label, UI_LEFT | UI_DROPSHADOW, color, th );
		w += 3 + WZJ_TextWidth( label, th );
	}
	return w;
}

/*
=================
WZJ_UpdateIcon
=================
*/
static void WZJ_UpdateIcon( wzjSeat_t *s ) {
	char		path[MAX_QPATH], skin[MAX_QPATH];
	char		*slash;

	if ( s_wzj.numModels <= 0 || s->iconModel == s->model ) {
		return;
	}
	Q_strncpyz( path, s_wzj.models[s->model], sizeof( path ) );
	slash = strchr( path, '/' );
	if ( slash ) {
		Q_strncpyz( skin, slash + 1, sizeof( skin ) );
		*slash = '\0';
	} else {
		Q_strncpyz( skin, "default", sizeof( skin ) );
	}
	s->icon = trap_R_RegisterShaderNoMip( va( "models/players/%s/icon_%s", path, skin ) );
	s->iconModel = s->model;
}

/*
=================
WZJ_DrawSeat
=================
*/
static void WZJ_DrawSeat( int n, float x, float y, float w, float h ) {
	static vec4_t	cardColor = { 0.0f, 0.0f, 0.0f, 0.65f };
	static vec4_t	rowColor = { 1.0f, 1.0f, 1.0f, 0.12f };
	static vec4_t	readyColor = { 0.1f, 0.9f, 0.2f, 1.0f };
	static vec4_t	labelColor = { 0.7f, 0.7f, 0.7f, 1.0f };
	wzjSeat_t		*s = &s_wzj.seat[n];
	vec4_t			pc;
	float			ry, icon, th, rh, vx, gs;
	int				i;

	// everything scales with the card (4 cards are big, 12 are small)
	th = h < 110 ? 9 : 11;			// text height
	rh = th + 5;					// row height
	gs = th + 5;					// glyph size
	icon = h * 0.36f;
	if ( icon > 52 ) {
		icon = 52;
	}
	if ( icon > h - WZJ_ROWS * rh - gs - 18 ) {
		icon = h - WZJ_ROWS * rh - gs - 18;
	}

	CG_FillRect( x, y, w, h, cardColor );

	if ( s->joined ) {
		CG_PlayerColorFromIndex( wzj_colors[s->color], pc );
	} else {
		VectorSet( pc, 0.4f, 0.4f, 0.4f );
	}
	pc[3] = 1.0f;
	CG_FillRect( x, y, w, 3, pc );
	CG_DrawRect( x, y, w, h, 1, s->ready ? readyColor : ( s->joined ? pc : menu_dim_color ) );

	WZJ_Text( x + 4, y + 6, va( "P%d", n + 1 ), UI_LEFT | UI_DROPSHADOW, s->joined ? color_white : menu_dim_color, th + 2 );

	if ( !s->joined ) {
		float tw = gs * 1.4f + 3 + WZJ_TextWidth( WZ_T( "q3-join-to-join", "to join" ), th + 2 );

		WZJ_Glyph( x + ( w - tw ) / 2, y + h / 2 - gs * 0.7f, gs * 1.4f, s_wzj.glyphStart, WZ_T( "q3-join-to-join", "to join" ), th + 2,
			( uis.realtime / 500 ) & 1 ? color_white : menu_text_color );
		return;
	}

	// model icon, top right
	WZJ_UpdateIcon( s );
	if ( s_wzj.numModels > 0 ) {
		trap_R_SetColor( NULL );
		CG_DrawPic( x + w - 4 - icon, y + 6, icon, icon, s->icon );
	}

	// rows: name, model, colour
	{
		// the widest label in this language
		const char *labels[5];
		labels[0] = WZ_T( "q3-join-account", "Account" );
		labels[1] = WZ_T( "q3-join-name", "Name" );
		labels[2] = WZ_T( "q3-join-model", "Model" );
		labels[3] = WZ_T( "q3-join-color", "Color" );
		labels[4] = WZ_T( "q3-join-code", "Code" );
		vx = 0;
		for ( i = 0; i < 5; i++ ) {
			float lw = WZJ_TextWidth( labels[i], th );
			if ( lw > vx ) {
				vx = lw;
			}
		}
		vx += x + 4 + 12;
	}
	ry = y + 8 + icon + 4;
	if ( ry + WZJ_ROWS * rh + gs + 6 > y + h ) {
		ry = y + h - WZJ_ROWS * rh - gs - 6;
	}
	for ( i = 0; i < WZJ_ROWS; i++, ry += rh ) {
		const char *label, *value;
		vec4_t *tc = &color_white;
		qboolean sel = ( i == s->row && !s->ready );

		if ( sel ) {
			CG_FillRect( x + 2, ry - 1, w - 4, rh - 1, rowColor );
			tc = &text_color_highlight;
		}

		switch ( i ) {
		case ROW_ACCOUNT:
			label = WZ_T( "q3-join-account", "Account" );
			if ( s_wzj.numAccounts <= 0 || s->acct == ACCT_GUEST ) {
				value = WZ_T( "q3-join-guest", "Guest" );
			} else if ( s->acct == ACCT_LINK ) {
				value = WZ_T( "q3-join-link", "+ Enter link code" );
			} else if ( s->acct >= ACCT_NEW ) {
				value = WZ_T( "q3-join-new", "+ New account" );
			} else if ( strchr( WZJ_AcctCvar( "Flags", s->acct ), 'c' ) ) {
				value = va( WZ_T( "q3-join-name-taken", "%s (name taken)" ), WZJ_AcctCvar( "Name", s->acct ) );
			} else if ( strchr( WZJ_AcctCvar( "Flags", s->acct ), 'n' ) ) {
				value = WZ_T( "q3-join-this-device", "This device" );
			} else {
				value = WZJ_AcctCvar( "Name", s->acct );
			}
			break;
		case ROW_NAME:
			if ( s->acct == ACCT_LINK ) {
				label = WZ_T( "q3-join-code", "Code" );
				value = s->linkError && uis.realtime - s->linkError < 2500 ? WZ_T( "q3-join-not-accepted", "not accepted" ) : ( s->code[0] || s->spelling ? s->code : WZ_T( "q3-join-spell-it", "X: spell it" ) );
			} else {
				label = WZ_T( "q3-join-name", "Name" );
				value = WZJ_SeatName( n );
			}
			break;
		case ROW_MODEL: label = WZ_T( "q3-join-model", "Model" ); value = s_wzj.numModels > 0 ? s_wzj.models[s->model] : "-"; break;
		default:        label = WZ_T( "q3-join-color", "Color" ); value = ""; break;
		}

		WZJ_Text( x + 5, ry + 2, label, UI_LEFT, labelColor, th );
		if ( i == ROW_COLOR ) {
			CG_FillRect( vx + 2, ry + 2, w * 0.3f, rh - 5, pc );
		} else {
			WZJ_Text( vx + 2, ry + 2, value, UI_LEFT | UI_DROPSHADOW, *tc, th );
		}
		if ( i == ROW_NAME && s->spelling ) {
			char pre[MAX_NAME_LENGTH];
			Q_strncpyz( pre, s->acct == ACCT_LINK ? s->code : s->ownName, s->cursor + 1 < (int)sizeof( pre ) ? s->cursor + 1 : sizeof( pre ) );
			if ( ( uis.realtime / 250 ) & 1 ) {
				WZJ_Text( vx + 2 + WZJ_TextWidth( pre, th ), ry + 4, "_", UI_LEFT, text_color_highlight, th );
			}
		}
		if ( sel ) {
			WZJ_Text( vx - 8, ry + 2, "<", UI_LEFT, *tc, th );
			WZJ_Text( x + w - 10, ry + 2, ">", UI_LEFT, *tc, th );
		}
	}

	// status line
	ry = y + h - gs - 4;
	if ( s->ready ) {
		WZJ_Text( x + w / 2, ry + ( gs - th - 2 ) / 2, WZ_T( "q3-join-ready-big", "READY" ), UI_CENTER | UI_DROPSHADOW, readyColor, th + 2 );
	} else if ( s->spelling ) {
		float gx = x + 5;
		gx += WZJ_Glyph( gx, ry, gs, s_wzj.glyphDpadUD, WZ_T( "q3-hint-letter", "letter" ), th, color_white ) + 8;
		gx += WZJ_Glyph( gx, ry, gs, s_wzj.glyphB, WZ_T( "q3-hint-delete", "delete" ), th, color_white ) + 8;
		WZJ_Glyph( gx, ry, gs, s_wzj.glyphA, WZ_T( "q3-hint-done", "done" ), th, color_white );
	} else {
		float gx = x + 5;
		gx += WZJ_Glyph( gx, ry, gs, s_wzj.glyphA, WZ_T( "q3-hint-ready", "ready" ), th, color_white ) + 8;
		if ( s->row == ROW_NAME && ( !WZJ_NameFixed( s ) || s->acct == ACCT_LINK ) ) {
			gx += WZJ_Glyph( gx, ry, gs, s_wzj.glyphX, WZ_T( "q3-hint-spell", "spell" ), th, color_white ) + 8;
		}
		WZJ_Glyph( gx, ry, gs, s_wzj.glyphB, WZ_T( "q3-hint-leave", "leave" ), th, color_white );
	}
}

/*
=================
WZJ_Draw
=================
*/
static void WZJ_Draw( void ) {
	static vec4_t barColor = { 0.0f, 0.0f, 0.0f, 0.7f };
	int		n, cols, rows, i;
	float	cw, ch, x0, y0, gap = 6, x;

	UI_DrawBannerString( 320, 10, WZ_T( "q3-join-players", "PLAYERS" ), UI_CENTER, color_white );

	n = WZJ_NumSeats();
	cols = n <= 1 ? 1 : n <= 2 ? 2 : n <= 3 ? 3 : n <= 4 ? 2 : n <= 6 ? 3 : n <= 9 ? 3 : 4;
	rows = ( n + cols - 1 ) / cols;

	cw = ( 620 - gap * ( cols - 1 ) ) / cols;
	if ( cw > 240 ) {
		cw = 240;
	}
	ch = ( 388 - gap * ( rows - 1 ) ) / rows;
	if ( ch > 170 ) {
		ch = 170;
	}
	x0 = 320 - ( cols * cw + ( cols - 1 ) * gap ) / 2;
	y0 = 52 + ( 388 - ( rows * ch + ( rows - 1 ) * gap ) ) / 2;

	for ( i = 0; i < n; i++ ) {
		WZJ_DrawSeat( i, x0 + ( i % cols ) * ( cw + gap ), y0 + ( i / cols ) * ( ch + gap ), cw, ch );
	}

	// hint bar
	CG_FillRect( 0, 446, 640, 34, barColor );
	x = 10;
	x += WZJ_Glyph( x, 452, 22, s_wzj.glyphStart, WZ_T( "q3-hint-join", "join" ), 12, color_white ) + 12;
	x += WZJ_Glyph( x, 452, 22, s_wzj.glyphDpadUD, WZ_T( "q3-hint-choose", "choose" ), 12, color_white ) + 12;
	x += WZJ_Glyph( x, 452, 22, s_wzj.glyphDpadLR, WZ_T( "q3-hint-change", "change" ), 12, color_white ) + 12;
	x += WZJ_Glyph( x, 452, 22, s_wzj.glyphA, WZ_T( "q3-hint-ready", "ready" ), 12, color_white ) + 12;
	x += WZJ_Glyph( x, 452, 22, s_wzj.glyphB, WZ_T( "q3-hint-leave", "leave" ), 12, color_white ) + 12;

	if ( WZJ_AllReady() ) {
		WZJ_Glyph( 630 - 22 - 3 - WZJ_TextWidth( WZ_T( "q3-join-start-match", "START MATCH" ), 14 ), 452, 22, s_wzj.glyphStart,
			WZ_T( "q3-join-start-match", "START MATCH" ), 14, ( uis.realtime / 300 ) & 1 ? text_color_highlight : color_white );
	} else if ( s_wzj.startMsgTime && uis.realtime - s_wzj.startMsgTime < 1500 ) {
		WZJ_Text( 630, 456, WZ_T( "q3-join-waiting", "Waiting for everyone" ), UI_RIGHT | UI_DROPSHADOW, color_yellow, 14 );
	}
}

/*
=================
UI_WzJoinMenu_Cache
=================
*/
void UI_WzJoinMenu_Cache( void ) {
	s_wzj.glyphA = trap_R_RegisterShaderNoMip( "gfx/wz/pad_a" );
	s_wzj.glyphB = trap_R_RegisterShaderNoMip( "gfx/wz/pad_b" );
	s_wzj.glyphX = trap_R_RegisterShaderNoMip( "gfx/wz/pad_x" );
	s_wzj.glyphStart = trap_R_RegisterShaderNoMip( "gfx/wz/pad_start" );
	s_wzj.glyphDpadUD = trap_R_RegisterShaderNoMip( "gfx/wz/pad_dpad_ud" );
	s_wzj.glyphDpadLR = trap_R_RegisterShaderNoMip( "gfx/wz/pad_dpad_lr" );
	s_wzj.glyphLB = trap_R_RegisterShaderNoMip( "gfx/wz/pad_lb" );
	s_wzj.glyphRB = trap_R_RegisterShaderNoMip( "gfx/wz/pad_rb" );
}

/*
=================
UI_WzJoinMenu

joinPlayer: local player who opened it with START (joins right away), -1 for none.
=================
*/
void UI_WzJoinMenu( int joinPlayer ) {
	int i;

	memset( &s_wzj, 0, sizeof( s_wzj ) );
	UI_WzJoinMenu_Cache();
	WZJ_BuildModelList();
	trap_Cmd_ExecuteText( EXEC_NOW, "wz_acctlist\n" );
	WZJ_RefreshAccounts();

	for ( i = 0; i < MAX_SPLITVIEW; i++ ) {
		s_wzj.seat[i].iconModel = -1;
	}
	if ( joinPlayer >= 0 && joinPlayer < UI_MaxSplitView() ) {
		WZJ_InitSeat( joinPlayer );
		s_wzj.seat[joinPlayer].joined = qtrue;
	}

	s_wzj.menu.draw = WZJ_Draw;
	s_wzj.menu.key = WZJ_Key;
	s_wzj.menu.fullscreen = qtrue;
	s_wzj.menu.wrapAround = qtrue;
	s_wzj.menu.wzNoCursor = qtrue;

	UI_PushMenu( &s_wzj.menu );
}

/*
=================
UI_WzDrawPadHints

Button hints at the bottom of the other menus when a controller is connected.
=================
*/
void UI_WzDrawPadHints( void ) {
	static vec4_t hintColor = { 1.0f, 1.0f, 1.0f, 0.85f };
	const char *start;
	float w, x;

	if ( !uis.activemenu || uis.activemenu == &s_wzj.menu || !uis.activemenu->fullscreen
		|| trap_Cvar_VariableValue( "in_numControllers" ) < 1 ) {
		return;
	}
	if ( !s_wzj.glyphA ) {
		UI_WzJoinMenu_Cache();
	}

	// top right corner: the one place the q3_ui menus leave free
	start = uis.activemenu->wzStartHint;
	w = 16 + 3 + WZJ_TextWidth( WZ_T( "q3-hint-select", "select" ), 11 ) + 12 + 16 + 3 + WZJ_TextWidth( WZ_T( "q3-hint-back", "back" ), 11 );
	if ( start ) {
		w += 12 + 16 + 3 + WZJ_TextWidth( start, 11 );
	}
	x = 634 - w;
	x += WZJ_Glyph( x, 4, 16, s_wzj.glyphA, WZ_T( "q3-hint-select", "select" ), 11, hintColor ) + 12;
	x += WZJ_Glyph( x, 4, 16, s_wzj.glyphB, WZ_T( "q3-hint-back", "back" ), 11, hintColor ) + 12;
	if ( start ) {
		WZJ_Glyph( x, 4, 16, s_wzj.glyphStart, start, 11, hintColor );
	}
}
