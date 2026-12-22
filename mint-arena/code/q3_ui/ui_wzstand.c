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
STANDINGS (ONLINE menu): the Warpzone ladders (ranked duel, ranked
free-for-all: rating, games, wins, this season) and the "frags" leaderboard
(most frags in one online match, all time). The engine fetches them
(wz_standings / wz_board) into wz_standTitle / wz_stand<n>.
*/
#include "ui_local.h"

#define WZS_BACK0		"menu/art/back_0"
#define WZS_BACK1		"menu/art/back_1"
#define WZS_LINES		12

#define ID_WZS_DUEL		10
#define ID_WZS_FFA		11
#define ID_WZS_FRAGS	12
#define ID_WZS_BACK		13

typedef struct {
	menuframework_s	menu;
	menutext_s		banner;
	menutext_s		tabs[3];
	menubitmap_s	back;
	int				tab;
	char			lines[WZS_LINES][128];
} wzstand_t;

static wzstand_t s_wzs;


static void WZS_Load( int tab ) {
	s_wzs.tab = tab;
	trap_Cvar_Set( "wz_stand1", "" );
	trap_Cmd_ExecuteText( EXEC_NOW, tab == 0 ? "wz_standings duel" : tab == 1 ? "wz_standings ffa" : "wz_board frags" );
}

static void WZS_Event( void *ptr, int event ) {
	int id = ( (menucommon_s *)ptr )->id;

	if ( event != QM_ACTIVATED ) {
		return;
	}
	switch ( id ) {
	case ID_WZS_DUEL:
	case ID_WZS_FFA:
	case ID_WZS_FRAGS:
		WZS_Load( id - ID_WZS_DUEL );
		break;
	case ID_WZS_BACK:
		UI_PopMenu();
		break;
	}
}

static void WZS_Draw( void ) {
	char	title[128];
	int		i;

	for ( i = 0; i < 3; i++ ) {
		s_wzs.tabs[i].color = ( i == s_wzs.tab ) ? text_banner_color : text_big_color;
	}
	Menu_Draw( &s_wzs.menu );

	trap_Cvar_VariableStringBuffer( "wz_standTitle", title, sizeof( title ) );
	UI_DrawProportionalString( 320, 108, s_wzs.tab == 2 ? WZ_T( "q3-stand-frags-title", "Most frags in one online match" ) :
		( !Q_stricmp( title, "Ladder" ) ? ( s_wzs.tab ? WZ_T( "q3-stand-ffa-title", "Ranked free-for-all, this season" ) : WZ_T( "q3-stand-duel-title", "Ranked duel, this season" ) ) : title ),
		UI_CENTER | UI_SMALLFONT, text_banner_color );
	for ( i = 0; i < WZS_LINES; i++ ) {
		trap_Cvar_VariableStringBuffer( va( "wz_stand%i", i + 1 ), s_wzs.lines[i], sizeof( s_wzs.lines[i] ) );
		if ( s_wzs.lines[i][0] ) {
			UI_DrawProportionalString( 320, 136 + i * 20, s_wzs.lines[i], UI_CENTER | UI_SMALLFONT, color_white );
		}
	}
	UI_WzDrawPadHints();
}

void UI_WzStandingsMenu( void ) {
	int i;

	memset( &s_wzs, 0, sizeof( s_wzs ) );
	trap_R_RegisterShaderNoMip( WZS_BACK0 );
	trap_R_RegisterShaderNoMip( WZS_BACK1 );

	s_wzs.menu.wrapAround = qtrue;
	s_wzs.menu.fullscreen = qtrue;
	s_wzs.menu.draw = WZS_Draw;

	s_wzs.banner.generic.type = MTYPE_BTEXT;
	s_wzs.banner.generic.x = 320;
	s_wzs.banner.generic.y = 16;
	s_wzs.banner.string = (char *)WZ_T( "q3-stand-title", "STANDINGS" );
	s_wzs.banner.color = text_banner_color;
	s_wzs.banner.style = UI_CENTER;
	Menu_AddItem( &s_wzs.menu, &s_wzs.banner );

	for ( i = 0; i < 3; i++ ) {
		s_wzs.tabs[i].generic.type = MTYPE_PTEXT;
		s_wzs.tabs[i].generic.flags = QMF_CENTER_JUSTIFY | QMF_PULSEIFFOCUS;
		s_wzs.tabs[i].generic.x = 110 + i * 210;
		s_wzs.tabs[i].generic.y = 72;
		s_wzs.tabs[i].generic.id = ID_WZS_DUEL + i;
		s_wzs.tabs[i].generic.callback = WZS_Event;
		s_wzs.tabs[i].string = (char *)( i == 0 ? WZ_T( "q3-stand-tab-duel", "DUEL" ) : i == 1 ? WZ_T( "q3-stand-tab-ffa", "FREE-FOR-ALL" )
			: WZ_T( "q3-stand-tab-frags", "MOST FRAGS" ) );
		s_wzs.tabs[i].color = text_big_color;
		s_wzs.tabs[i].style = UI_CENTER | UI_SMALLFONT;
		Menu_AddItem( &s_wzs.menu, &s_wzs.tabs[i] );
	}

	s_wzs.back.generic.type = MTYPE_BITMAP;
	s_wzs.back.generic.name = WZS_BACK0;
	s_wzs.back.generic.flags = QMF_LEFT_JUSTIFY | QMF_PULSEIFFOCUS;
	s_wzs.back.generic.callback = WZS_Event;
	s_wzs.back.generic.id = ID_WZS_BACK;
	s_wzs.back.generic.x = 0;
	s_wzs.back.generic.y = 480 - 64;
	s_wzs.back.width = 128;
	s_wzs.back.height = 64;
	s_wzs.back.focuspic = WZS_BACK1;
	Menu_AddItem( &s_wzs.menu, &s_wzs.back );

	UI_PushMenu( &s_wzs.menu );
	WZS_Load( 0 );
}
