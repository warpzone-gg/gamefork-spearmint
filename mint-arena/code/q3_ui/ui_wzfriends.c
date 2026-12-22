/*
===========================================================================
Copyright (C) 2026 Warpzone

This file is part of the Warpzone edition of mint-arena.

mint-arena is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3 of the License,
or (at your option) any later version.
===========================================================================
*/
/*
ONLINE -> FRIENDS: Warpzone friends of the account this machine plays as (seat 1's).

  Your friend code      others add you with it (or with your player name)
  Name or code / ADD    sends a friend request (wz_friendadd)
  requests              "<name> wants to be your friend": ACCEPT / DECLINE
  the list              online friends first: in a match you can join (select it:
                        wz_friendjoin), playing this game, playing another game,
                        online, offline. A friend's friends-only room shows here
                        and in the ONLINE room list.

The engine (net_warpzone.c "Friends") keeps wz_friend<n>/wz_friendState<n>/
wz_friendReq<n>/wz_friendCode/wz_friendMsg current from the Warpzone events.
*/
#include "ui_local.h"

#define WZF_BACK0		"menu/art/back_0"
#define WZF_BACK1		"menu/art/back_1"

#define WZF_ROWS		9
#define WZF_REQS		3

#define ID_WZF_FIELD	10
#define ID_WZF_ADD		11
#define ID_WZF_BACK		12
#define ID_WZF_ACCEPT	20
#define ID_WZF_DECLINE	30
#define ID_WZF_ROW		40

typedef struct {
	menuframework_s	menu;
	menutext_s		banner;
	menufield_s		field;
	menutext_s		add;
	menutext_s		reqText[WZF_REQS];
	menutext_s		accept[WZF_REQS];
	menutext_s		decline[WZF_REQS];
	char			reqString[WZF_REQS][128];
	char			reqId[WZF_REQS][32];
	menutext_s		rows[WZF_ROWS];
	char			rowText[WZF_ROWS][160];
	menubitmap_s	back;
	int				nextRefresh;
} wzfriends_t;

static wzfriends_t s_wzf;

static void WZF_Refresh( void ) {
	trap_Cmd_ExecuteText( EXEC_NOW, "wz_friends" );
	s_wzf.nextRefresh = uis.realtime + 5000;
}

static void WZF_Event( void *ptr, int event ) {
	int		id = ( (menucommon_s *)ptr )->id;
	char	buf[64];

	if ( event != QM_ACTIVATED ) {
		return;
	}
	if ( id >= ID_WZF_ACCEPT && id < ID_WZF_ACCEPT + WZF_REQS ) {
		trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_friendanswer %s 1", s_wzf.reqId[id - ID_WZF_ACCEPT] ) );
		return;
	}
	if ( id >= ID_WZF_DECLINE && id < ID_WZF_DECLINE + WZF_REQS ) {
		trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_friendanswer %s 0", s_wzf.reqId[id - ID_WZF_DECLINE] ) );
		return;
	}
	if ( id >= ID_WZF_ROW && id < ID_WZF_ROW + WZF_ROWS ) {
		trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_friendjoin %d", id - ID_WZF_ROW + 1 ) );
		return;
	}
	switch ( id ) {
	case ID_WZF_FIELD:
	case ID_WZF_ADD:
		Q_strncpyz( buf, MField_Buffer( &s_wzf.field.field ), sizeof( buf ) );
		if ( buf[0] && !strchr( buf, ';' ) && !strchr( buf, '"' ) ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_friendadd \"%s\"", buf ) );
			MField_Clear( &s_wzf.field.field );
		}
		break;
	case ID_WZF_BACK:
		UI_PopMenu();
		break;
	}
}

static void WZF_Draw( void ) {
	char	buf[256], name[64], state[16], game[64];
	int		i, n, reqs, out;

	if ( uis.realtime > s_wzf.nextRefresh ) {
		WZF_Refresh();
	}

	// incoming requests
	reqs = (int)trap_Cvar_VariableValue( "wz_friendReqs" );
	for ( i = 0; i < WZF_REQS; i++ ) {
		qboolean show = i < reqs;
		char *sp;

		if ( show ) {
			trap_Cvar_VariableStringBuffer( va( "wz_friendReq%d", i + 1 ), buf, sizeof( buf ) );
			sp = strchr( buf, ' ' );
			show = sp != NULL;
			if ( show ) {
				*sp = '\0';
				Q_strncpyz( s_wzf.reqId[i], buf, sizeof( s_wzf.reqId[i] ) );
				Com_sprintf( s_wzf.reqString[i], sizeof( s_wzf.reqString[i] ), WZ_T( "q3-friends-wants", "%s wants to be your friend" ), sp + 1 );
			}
		}
		if ( show ) {
			s_wzf.reqText[i].generic.flags &= ~QMF_HIDDEN;
			s_wzf.accept[i].generic.flags &= ~( QMF_HIDDEN | QMF_INACTIVE );
			s_wzf.decline[i].generic.flags &= ~( QMF_HIDDEN | QMF_INACTIVE );
		} else {
			s_wzf.reqText[i].generic.flags |= QMF_HIDDEN;
			s_wzf.accept[i].generic.flags |= QMF_HIDDEN | QMF_INACTIVE;
			s_wzf.decline[i].generic.flags |= QMF_HIDDEN | QMF_INACTIVE;
		}
	}

	// the list
	n = (int)trap_Cvar_VariableValue( "wz_friends" );
	for ( i = 0; i < WZF_ROWS; i++ ) {
		const char *what;

		if ( i >= n ) {
			s_wzf.rows[i].generic.flags |= QMF_HIDDEN | QMF_INACTIVE;
			continue;
		}
		trap_Cvar_VariableStringBuffer( va( "wz_friend%d", i + 1 ), name, sizeof( name ) );
		trap_Cvar_VariableStringBuffer( va( "wz_friendState%d", i + 1 ), state, sizeof( state ) );
		trap_Cvar_VariableStringBuffer( va( "wz_friendGame%d", i + 1 ), game, sizeof( game ) );
		if ( !Q_stricmp( state, "room" ) ) {
			what = WZ_T( "q3-friends-in-match", "in a match: select to join" );
			s_wzf.rows[i].color = text_big_color;
			s_wzf.rows[i].generic.flags &= ~( QMF_HIDDEN | QMF_INACTIVE );
		} else {
			if ( !Q_stricmp( state, "game" ) ) {
				what = WZ_T( "q3-friends-playing-here", "playing Warpzone Arena" );
			} else if ( !Q_stricmp( state, "online" ) ) {
				what = game[0] ? va( WZ_T( "q3-friends-playing", "playing %s" ), game ) : WZ_T( "q3-friends-online", "online" );
			} else {
				what = WZ_T( "q3-friends-offline", "offline" );
			}
			s_wzf.rows[i].color = Q_stricmp( state, "offline" ) ? color_white : text_color_disabled;
			s_wzf.rows[i].generic.flags &= ~QMF_HIDDEN;
			s_wzf.rows[i].generic.flags |= QMF_INACTIVE;
		}
		Com_sprintf( s_wzf.rowText[i], sizeof( s_wzf.rowText[i] ), "%s  -  %s", name, what );
	}

	Menu_Draw( &s_wzf.menu );

	trap_Cvar_VariableStringBuffer( "wz_friendCode", buf, sizeof( buf ) );
	if ( buf[0] ) {
		UI_DrawProportionalString( 320, 60, va( WZ_T( "q3-friends-your-code", "Your friend code: %s" ), buf ), UI_CENTER | UI_SMALLFONT, color_white );
	} else {
		UI_DrawProportionalString( 320, 60, WZ_T( "q3-friends-no-name", "Friends need a Warpzone player name (pick one in the launcher)" ),
			UI_CENTER | UI_SMALLFONT, color_yellow );
	}
	if ( n == 0 ) {
		UI_DrawProportionalString( 320, 230, WZ_T( "q3-friends-none", "No friends yet: add one with their name or friend code" ),
			UI_CENTER | UI_SMALLFONT, text_color_disabled );
	} else {
		UI_DrawProportionalString( 320, 204, WZ_T( "q3-friends-list", "FRIENDS" ), UI_CENTER | UI_SMALLFONT, text_banner_color );
	}
	out = (int)trap_Cvar_VariableValue( "wz_friendOut" );
	if ( out > 0 ) {
		buf[0] = '\0';
		for ( i = 1; i <= out && i <= 4; i++ ) {
			trap_Cvar_VariableStringBuffer( va( "wz_friendOut%d", i ), name, sizeof( name ) );
			Q_strcat( buf, sizeof( buf ), va( "%s%s", i > 1 ? ", " : "", name ) );
		}
		UI_DrawProportionalString( 320, 394, va( WZ_T( "q3-friends-waiting", "Waiting for an answer: %s" ), buf ), UI_CENTER | UI_SMALLFONT, text_color_disabled );
	}
	trap_Cvar_VariableStringBuffer( "wz_friendMsg", buf, sizeof( buf ) );
	if ( buf[0] ) {
		UI_DrawProportionalString( 320, 414, buf, UI_CENTER | UI_SMALLFONT, color_yellow );
	}
	UI_WzDrawPadHints();
}

static void WZF_Text( menutext_s *t, int id, int x, int y, const char *str, int style ) {
	t->generic.type = MTYPE_PTEXT;
	t->generic.flags = QMF_CENTER_JUSTIFY | QMF_PULSEIFFOCUS;
	t->generic.x = x;
	t->generic.y = y;
	t->generic.id = id;
	t->generic.callback = WZF_Event;
	t->string = (char *)str;
	t->color = text_big_color;
	t->style = style;
}

void UI_WzFriendsMenu( void ) {
	int i;

	memset( &s_wzf, 0, sizeof( s_wzf ) );
	trap_R_RegisterShaderNoMip( WZF_BACK0 );
	trap_R_RegisterShaderNoMip( WZF_BACK1 );

	s_wzf.menu.wrapAround = qtrue;
	s_wzf.menu.fullscreen = qtrue;
	s_wzf.menu.draw = WZF_Draw;

	s_wzf.banner.generic.type = MTYPE_BTEXT;
	s_wzf.banner.generic.x = 320;
	s_wzf.banner.generic.y = 16;
	s_wzf.banner.string = (char *)WZ_T( "q3-friends-title", "FRIENDS" );
	s_wzf.banner.color = text_banner_color;
	s_wzf.banner.style = UI_CENTER;

	s_wzf.field.generic.type = MTYPE_FIELD;
	s_wzf.field.generic.name = WZ_T( "q3-friends-field", "Name or code:" );
	s_wzf.field.generic.flags = QMF_PULSEIFFOCUS | QMF_SMALLFONT;
	s_wzf.field.generic.x = 300;
	s_wzf.field.generic.y = 88;
	s_wzf.field.generic.id = ID_WZF_FIELD;
	s_wzf.field.generic.callback = WZF_Event;
	s_wzf.field.field.widthInChars = 16;
	s_wzf.field.field.maxchars = 32;

	WZF_Text( &s_wzf.add, ID_WZF_ADD, 320, 108, WZ_T( "q3-friends-add", "ADD FRIEND" ), UI_CENTER | UI_SMALLFONT );

	for ( i = 0; i < WZF_REQS; i++ ) {
		WZF_Text( &s_wzf.reqText[i], 0, 220, 136 + i * 20, s_wzf.reqString[i], UI_CENTER | UI_SMALLFONT );
		s_wzf.reqText[i].generic.flags |= QMF_INACTIVE | QMF_HIDDEN;
		s_wzf.reqText[i].color = color_white;
		WZF_Text( &s_wzf.accept[i], ID_WZF_ACCEPT + i, 470, 136 + i * 20, WZ_T( "q3-friends-accept", "ACCEPT" ), UI_CENTER | UI_SMALLFONT );
		WZF_Text( &s_wzf.decline[i], ID_WZF_DECLINE + i, 570, 136 + i * 20, WZ_T( "q3-friends-decline", "DECLINE" ), UI_CENTER | UI_SMALLFONT );
		s_wzf.accept[i].generic.flags |= QMF_HIDDEN | QMF_INACTIVE;
		s_wzf.decline[i].generic.flags |= QMF_HIDDEN | QMF_INACTIVE;
	}
	for ( i = 0; i < WZF_ROWS; i++ ) {
		WZF_Text( &s_wzf.rows[i], ID_WZF_ROW + i, 320, 224 + i * 18, s_wzf.rowText[i], UI_CENTER | UI_SMALLFONT );
		s_wzf.rows[i].generic.flags |= QMF_HIDDEN | QMF_INACTIVE;
	}

	s_wzf.back.generic.type = MTYPE_BITMAP;
	s_wzf.back.generic.name = WZF_BACK0;
	s_wzf.back.generic.flags = QMF_LEFT_JUSTIFY | QMF_PULSEIFFOCUS;
	s_wzf.back.generic.callback = WZF_Event;
	s_wzf.back.generic.id = ID_WZF_BACK;
	s_wzf.back.generic.x = 0;
	s_wzf.back.generic.y = 480 - 64;
	s_wzf.back.width = 128;
	s_wzf.back.height = 64;
	s_wzf.back.focuspic = WZF_BACK1;

	Menu_AddItem( &s_wzf.menu, &s_wzf.banner );
	Menu_AddItem( &s_wzf.menu, &s_wzf.field );
	Menu_AddItem( &s_wzf.menu, &s_wzf.add );
	for ( i = 0; i < WZF_REQS; i++ ) {
		Menu_AddItem( &s_wzf.menu, &s_wzf.reqText[i] );
		Menu_AddItem( &s_wzf.menu, &s_wzf.accept[i] );
		Menu_AddItem( &s_wzf.menu, &s_wzf.decline[i] );
	}
	for ( i = 0; i < WZF_ROWS; i++ ) {
		Menu_AddItem( &s_wzf.menu, &s_wzf.rows[i] );
	}
	Menu_AddItem( &s_wzf.menu, &s_wzf.back );

	trap_Cvar_Set( "wz_friendMsg", "" );
	trap_Cmd_ExecuteText( EXEC_NOW, "wz_friendcode" );
	WZF_Refresh();
	UI_PushMenu( &s_wzf.menu );
}
