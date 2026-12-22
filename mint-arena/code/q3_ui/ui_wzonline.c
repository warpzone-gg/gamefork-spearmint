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
ONLINE: play through a Warpzone room (the engine's net_warpzone.c does the work).

RANKED DUEL / RANKED FFA  queue for a Warpzone ladder match (CANCEL SEARCH);
              the match starts by itself when opponents are found.
STANDINGS     the ladders and the frags leaderboard (ui_wzstand.c).
HOST A MATCH  sets wz_autohost and opens the join screen: when the match starts,
              its room opens; friends join from the Warpzone launcher, this
              list or the room code.
ROOM FOR      who sees the room we host: everyone (public), friends only
              (wz_visibility friends: no code, listed for our friends) or
              only who has the code (unlisted).
FRIENDS       the friend list with presence, requests, our friend code and
              joining a friend's match (ui_wzfriends.c).
JOIN          a room from the list (public rooms of this game) or by its code.
Every local player comes along: the guest machine connects with its players,
more drop in with START as usual.
*/
#include "ui_local.h"

#define WZO_BACK0		"menu/art/back_0"
#define WZO_BACK1		"menu/art/back_1"

#define WZO_ROOMS		8

#define ID_WZO_HOST		10
#define ID_WZO_CODE		11
#define ID_WZO_JOIN		12
#define ID_WZO_REFRESH	13
#define ID_WZO_LEAVE	14
#define ID_WZO_BACK		15
#define ID_WZO_RDUEL	16
#define ID_WZO_RFFA		17
#define ID_WZO_STAND	18
#define ID_WZO_VIS		19
#define ID_WZO_FRIENDS	30
#define ID_WZO_ROOM		20
#define ID_WZO_WATCH	40		// + room

typedef struct {
	menuframework_s	menu;
	menutext_s		banner;
	menutext_s		host;
	menutext_s		rduel;
	menutext_s		rffa;
	menutext_s		stand;
	menutext_s		vis;
	menutext_s		friends;
	char			rduelText[64];
	char			rffaText[64];
	char			visText[96];
	char			friendsText[96];
	menufield_s		code;
	menutext_s		join;
	menutext_s		refresh;
	menutext_s		leave;
	menutext_s		rooms[WZO_ROOMS];
	menutext_s		watch[WZO_ROOMS];
	char			roomText[WZO_ROOMS][128];
	menubitmap_s	back;
	int				nextRefresh;
} wzonline_t;

static wzonline_t s_wzo;

static void WZO_Refresh( void ) {
	trap_Cmd_ExecuteText( EXEC_NOW, "wz_rooms" );
	s_wzo.nextRefresh = uis.realtime + 5000;
}

static void WZO_Event( void *ptr, int event ) {
	int		id = ( (menucommon_s *)ptr )->id;
	char	buf[128];

	if ( event != QM_ACTIVATED ) {
		return;
	}
	if ( id >= ID_WZO_ROOM && id < ID_WZO_ROOM + WZO_ROOMS ) {
		trap_Cvar_VariableStringBuffer( va( "wz_roomid%i", id - ID_WZO_ROOM + 1 ), buf, sizeof( buf ) );
		if ( buf[0] ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_join %s", buf ) );
		}
		return;
	}
	if ( id >= ID_WZO_WATCH && id < ID_WZO_WATCH + WZO_ROOMS ) {
		trap_Cvar_VariableStringBuffer( va( "wz_roomid%i", id - ID_WZO_WATCH + 1 ), buf, sizeof( buf ) );
		if ( buf[0] ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_watch %s", buf ) );
		}
		return;
	}
	switch ( id ) {
	case ID_WZO_HOST:
		trap_Cvar_Set( "wz_autohost", "1" );
		if ( trap_Cvar_VariableValue( "sv_running" ) ) {
			trap_Cmd_ExecuteText( EXEC_NOW, "wz_host" );
		} else {
			UI_WzJoinMenu( -1 );
		}
		break;
	case ID_WZO_CODE:
	case ID_WZO_JOIN:
		Q_strncpyz( buf, MField_Buffer( &s_wzo.code.field ), sizeof( buf ) );
		if ( buf[0] ) {
			trap_Cmd_ExecuteText( EXEC_NOW, va( "wz_join %s", buf ) );
		}
		break;
	case ID_WZO_RDUEL:
	case ID_WZO_RFFA:
		trap_Cvar_VariableStringBuffer( "wz_queued", buf, sizeof( buf ) );
		if ( buf[0] ) {
			trap_Cmd_ExecuteText( EXEC_NOW, "wz_unranked" );
		} else {
			trap_Cmd_ExecuteText( EXEC_NOW, id == ID_WZO_RDUEL ? "wz_ranked duel" : "wz_ranked ffa" );
		}
		break;
	case ID_WZO_STAND:
		UI_WzStandingsMenu();
		break;
	case ID_WZO_VIS:
		trap_Cvar_VariableStringBuffer( "wz_visibility", buf, sizeof( buf ) );
		trap_Cvar_Set( "wz_visibility", !Q_stricmp( buf, "public" ) ? "friends" : !Q_stricmp( buf, "friends" ) ? "unlisted" : "public" );
		break;
	case ID_WZO_FRIENDS:
		UI_WzFriendsMenu();
		break;
	case ID_WZO_REFRESH:
		WZO_Refresh();
		break;
	case ID_WZO_LEAVE:
		trap_Cmd_ExecuteText( EXEC_NOW, "wz_leave" );
		break;
	case ID_WZO_BACK:
		UI_PopMenu();
		break;
	}
}

static void WZO_Draw( void ) {
	char	state[256], room[64];
	int		i, n;

	if ( uis.realtime > s_wzo.nextRefresh ) {
		WZO_Refresh();
	}

	n = (int)trap_Cvar_VariableValue( "wz_rooms" );
	for ( i = 0; i < WZO_ROOMS; i++ ) {
		trap_Cvar_VariableStringBuffer( va( "wz_roomtext%i", i + 1 ), s_wzo.roomText[i], sizeof( s_wzo.roomText[i] ) );
		if ( i < n && s_wzo.roomText[i][0] ) {
			s_wzo.rooms[i].generic.flags &= ~( QMF_HIDDEN | QMF_INACTIVE );
		} else {
			s_wzo.rooms[i].generic.flags |= QMF_HIDDEN | QMF_INACTIVE;
		}
		// rooms that let spectators in: WATCH next to them
		// (the room's line moves left and shrinks to fit beside it)
		if ( i < n && s_wzo.roomText[i][0] && trap_Cvar_VariableValue( va( "wz_roomwatch%i", i + 1 ) ) ) {
			s_wzo.watch[i].generic.flags &= ~( QMF_HIDDEN | QMF_INACTIVE );
			s_wzo.rooms[i].generic.x = 272;
		} else {
			s_wzo.watch[i].generic.flags |= QMF_HIDDEN | QMF_INACTIVE;
			s_wzo.rooms[i].generic.x = 320;
		}
	}
	trap_Cvar_VariableStringBuffer( "wz_queued", state, sizeof( state ) );
	Q_strncpyz( s_wzo.rduelText, !Q_stricmp( state, "duel" ) ? WZ_T( "q3-online-cancel", "CANCEL SEARCH" ) : WZ_T( "q3-online-rduel", "RANKED DUEL" ), sizeof( s_wzo.rduelText ) );
	Q_strncpyz( s_wzo.rffaText, !Q_stricmp( state, "ffa" ) ? WZ_T( "q3-online-cancel", "CANCEL SEARCH" ) : WZ_T( "q3-online-rffa", "RANKED FFA" ), sizeof( s_wzo.rffaText ) );
	trap_Cvar_VariableStringBuffer( "wz_visibility", state, sizeof( state ) );
	Q_strncpyz( s_wzo.visText, !Q_stricmp( state, "friends" ) ? WZ_T( "q3-online-vis-friends", "ROOM FOR: FRIENDS ONLY" )
		: !Q_stricmp( state, "unlisted" ) ? WZ_T( "q3-online-vis-code", "ROOM FOR: WHO HAS THE CODE" )
		: WZ_T( "q3-online-vis-public", "ROOM FOR: EVERYONE" ), sizeof( s_wzo.visText ) );
	{
		int f = (int)trap_Cvar_VariableValue( "wz_friends" ), on = 0, req = (int)trap_Cvar_VariableValue( "wz_friendReqs" ), i2;
		char st[16];

		for ( i2 = 1; i2 <= f; i2++ ) {
			trap_Cvar_VariableStringBuffer( va( "wz_friendState%d", i2 ), st, sizeof( st ) );
			if ( Q_stricmp( st, "offline" ) ) {
				on++;
			}
		}
		if ( req > 0 ) {
			Com_sprintf( s_wzo.friendsText, sizeof( s_wzo.friendsText ), WZ_T( "q3-online-friends-req", "FRIENDS (%d new requests)" ), req );
		} else if ( on > 0 ) {
			Com_sprintf( s_wzo.friendsText, sizeof( s_wzo.friendsText ), WZ_T( "q3-online-friends-on", "FRIENDS (%d online)" ), on );
		} else {
			Q_strncpyz( s_wzo.friendsText, WZ_T( "q3-online-friends", "FRIENDS" ), sizeof( s_wzo.friendsText ) );
		}
	}
	trap_Cvar_VariableStringBuffer( "wz_room", room, sizeof( room ) );
	if ( room[0] ) {
		s_wzo.leave.generic.flags &= ~( QMF_HIDDEN | QMF_INACTIVE );
	} else {
		s_wzo.leave.generic.flags |= QMF_HIDDEN | QMF_INACTIVE;
	}

	Menu_Draw( &s_wzo.menu );

	trap_Cvar_VariableStringBuffer( "wz_state", state, sizeof( state ) );
	if ( state[0] ) {
		UI_DrawProportionalString( 320, 84, state, UI_CENTER | UI_SMALLFONT, color_white );
	}
	UI_DrawProportionalString( 320, 262, n ? WZ_T( "q3-online-rooms", "ROOMS" ) : WZ_T( "q3-online-no-rooms", "NO ROOMS OPEN RIGHT NOW" ), UI_CENTER | UI_SMALLFONT, text_banner_color );
	UI_WzDrawPadHints();
}

static void WZO_Text( menutext_s *t, int id, int y, const char *str, int style ) {
	t->generic.type = MTYPE_PTEXT;
	t->generic.flags = QMF_CENTER_JUSTIFY | QMF_PULSEIFFOCUS;
	t->generic.x = 320;
	t->generic.y = y;
	t->generic.id = id;
	t->generic.callback = WZO_Event;
	t->string = (char *)str;
	t->color = text_big_color;
	t->style = style;
}

void UI_WzOnlineMenu( void ) {
	int i;

	memset( &s_wzo, 0, sizeof( s_wzo ) );
	trap_R_RegisterShaderNoMip( WZO_BACK0 );
	trap_R_RegisterShaderNoMip( WZO_BACK1 );

	s_wzo.menu.wrapAround = qtrue;
	s_wzo.menu.fullscreen = qtrue;
	s_wzo.menu.draw = WZO_Draw;

	s_wzo.banner.generic.type = MTYPE_BTEXT;
	s_wzo.banner.generic.x = 320;
	s_wzo.banner.generic.y = 16;
	s_wzo.banner.string = (char *)WZ_T( "q3-online-title", "ONLINE" );
	s_wzo.banner.color = text_banner_color;
	s_wzo.banner.style = UI_CENTER;

	WZO_Text( &s_wzo.host, ID_WZO_HOST, 102, WZ_T( "q3-online-host", "HOST A MATCH" ), UI_CENTER );
	WZO_Text( &s_wzo.vis, ID_WZO_VIS, 130, s_wzo.visText, UI_CENTER | UI_SMALLFONT );
	Q_strncpyz( s_wzo.rduelText, WZ_T( "q3-online-rduel", "RANKED DUEL" ), sizeof( s_wzo.rduelText ) );
	Q_strncpyz( s_wzo.rffaText, WZ_T( "q3-online-rffa", "RANKED FFA" ), sizeof( s_wzo.rffaText ) );
	WZO_Text( &s_wzo.rduel, ID_WZO_RDUEL, 154, s_wzo.rduelText, UI_CENTER | UI_SMALLFONT );
	s_wzo.rduel.generic.x = 140;
	WZO_Text( &s_wzo.rffa, ID_WZO_RFFA, 154, s_wzo.rffaText, UI_CENTER | UI_SMALLFONT );
	WZO_Text( &s_wzo.stand, ID_WZO_STAND, 154, WZ_T( "q3-online-standings", "STANDINGS" ), UI_CENTER | UI_SMALLFONT );
	s_wzo.stand.generic.x = 500;
	Q_strncpyz( s_wzo.friendsText, WZ_T( "q3-online-friends", "FRIENDS" ), sizeof( s_wzo.friendsText ) );
	WZO_Text( &s_wzo.friends, ID_WZO_FRIENDS, 178, s_wzo.friendsText, UI_CENTER | UI_SMALLFONT );

	s_wzo.code.generic.type = MTYPE_FIELD;
	s_wzo.code.generic.name = WZ_T( "q3-online-code", "Room code:" );
	s_wzo.code.generic.flags = QMF_PULSEIFFOCUS | QMF_SMALLFONT | QMF_UPPERCASE;
	s_wzo.code.generic.x = 300;
	s_wzo.code.generic.y = 202;
	s_wzo.code.generic.id = ID_WZO_CODE;
	s_wzo.code.generic.callback = WZO_Event;
	s_wzo.code.field.widthInChars = 8;
	s_wzo.code.field.maxchars = 6;

	WZO_Text( &s_wzo.join, ID_WZO_JOIN, 220, WZ_T( "q3-online-join-code", "JOIN BY CODE" ), UI_CENTER | UI_SMALLFONT );

	for ( i = 0; i < WZO_ROOMS; i++ ) {
		WZO_Text( &s_wzo.rooms[i], ID_WZO_ROOM + i, 280 + i * 16, s_wzo.roomText[i], UI_CENTER | UI_SMALLFONT );
		s_wzo.rooms[i].generic.flags |= QMF_HIDDEN | QMF_INACTIVE;
		WZO_Text( &s_wzo.watch[i], ID_WZO_WATCH + i, 280 + i * 16, WZ_T( "q3-online-watch", "WATCH" ), UI_RIGHT | UI_SMALLFONT );
		s_wzo.watch[i].generic.flags = QMF_RIGHT_JUSTIFY | QMF_PULSEIFFOCUS | QMF_HIDDEN | QMF_INACTIVE;
		s_wzo.watch[i].generic.x = 636;
	}
	WZO_Text( &s_wzo.refresh, ID_WZO_REFRESH, 420, WZ_T( "q3-online-refresh", "REFRESH" ), UI_CENTER | UI_SMALLFONT );
	WZO_Text( &s_wzo.leave, ID_WZO_LEAVE, 240, WZ_T( "q3-online-leave", "LEAVE THE ROOM" ), UI_CENTER | UI_SMALLFONT );
	s_wzo.leave.generic.flags |= QMF_HIDDEN | QMF_INACTIVE;

	s_wzo.back.generic.type = MTYPE_BITMAP;
	s_wzo.back.generic.name = WZO_BACK0;
	s_wzo.back.generic.flags = QMF_LEFT_JUSTIFY | QMF_PULSEIFFOCUS;
	s_wzo.back.generic.callback = WZO_Event;
	s_wzo.back.generic.id = ID_WZO_BACK;
	s_wzo.back.generic.x = 0;
	s_wzo.back.generic.y = 480 - 64;
	s_wzo.back.width = 128;
	s_wzo.back.height = 64;
	s_wzo.back.focuspic = WZO_BACK1;

	Menu_AddItem( &s_wzo.menu, &s_wzo.banner );
	Menu_AddItem( &s_wzo.menu, &s_wzo.host );
	Menu_AddItem( &s_wzo.menu, &s_wzo.vis );
	Menu_AddItem( &s_wzo.menu, &s_wzo.rduel );
	Menu_AddItem( &s_wzo.menu, &s_wzo.rffa );
	Menu_AddItem( &s_wzo.menu, &s_wzo.stand );
	Menu_AddItem( &s_wzo.menu, &s_wzo.friends );
	Menu_AddItem( &s_wzo.menu, &s_wzo.code );
	Menu_AddItem( &s_wzo.menu, &s_wzo.join );
	Menu_AddItem( &s_wzo.menu, &s_wzo.leave );
	for ( i = 0; i < WZO_ROOMS; i++ ) {
		Menu_AddItem( &s_wzo.menu, &s_wzo.rooms[i] );
		Menu_AddItem( &s_wzo.menu, &s_wzo.watch[i] );
	}
	Menu_AddItem( &s_wzo.menu, &s_wzo.refresh );
	Menu_AddItem( &s_wzo.menu, &s_wzo.back );

	WZO_Refresh();
	trap_Cmd_ExecuteText( EXEC_NOW, "wz_friends" );
	UI_PushMenu( &s_wzo.menu );
}
