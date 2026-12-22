/*
===========================================================================
Copyright (C) 1999-2010 id Software LLC, a ZeniMax Media company.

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

In addition, Spearmint Source Code is also subject to certain additional terms.
You should have received a copy of these additional terms immediately following
the terms and conditions of the GNU General Public License.  If not, please
request a copy in writing from id Software at the address below.

If you have questions concerning this license or the applicable additional
terms, you may contact in writing id Software LLC, c/o ZeniMax Media Inc.,
Suite 120, Rockville, Maryland 20850 USA.
===========================================================================
*/

#ifdef USE_LOCAL_HEADERS
#	include "SDL.h"
#else
#	include <SDL.h>
#endif

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "../client/client.h"
#include "../sys/sys_local.h"

#if !SDL_VERSION_ATLEAST(2, 0, 17)
#define KMOD_SCROLL KMOD_RESERVED
#endif

static cvar_t *in_keyboardDebug     = NULL;
static cvar_t *in_utf8              = NULL;

static SDL_Joystick *stick[CL_MAX_SPLITVIEW] = {NULL};

static qboolean mouseAvailable = qfalse;
static qboolean mouseActive = qfalse;

static cvar_t *in_mouse             = NULL;
static cvar_t *in_nograb;

static cvar_t *in_joystick[CL_MAX_SPLITVIEW] 			= {NULL};
static cvar_t *in_joystickThreshold[CL_MAX_SPLITVIEW]	= {NULL};
static cvar_t *in_joystickNo[CL_MAX_SPLITVIEW]			= {NULL};
// Warpzone: every controller gets the next free local player, kept across hot-plugging
static cvar_t *in_joystickAuto = NULL;
static SDL_JoystickID in_autoJoyId[CL_MAX_SPLITVIEW];
static qboolean in_autoJoyIdInit = qfalse;
// Warpzone: players whose controller was unplugged, oldest first (they get the next controller back)
static int in_padLostList[CL_MAX_SPLITVIEW];
static int in_numPadLost;

static qboolean IN_TouchEvent( const SDL_Event *e );
static void IN_TouchUpdate( void );
static int numVjoys;

static void IN_PadLostRemove( int player ) {
	int i, j;

	for ( i = j = 0; i < in_numPadLost; i++ ) {
		if ( in_padLostList[i] != player ) {
			in_padLostList[j++] = in_padLostList[i];
		}
	}
	in_numPadLost = j;
}

static void IN_PadLostAdd( int player ) {
	IN_PadLostRemove( player );
	if ( in_numPadLost < CL_MAX_SPLITVIEW ) {
		in_padLostList[in_numPadLost++] = player;
	}
}

// in_padLost "3 7" (1-based, oldest first), in_padPlayers = bit mask of players with a controller
static void IN_PadUpdateCvars( void ) {
	char	buf[64] = "";
	int		i, mask = 0;

	for ( i = 0; i < in_numPadLost; i++ ) {
		Q_strcat( buf, sizeof( buf ), va( i ? " %d" : "%d", in_padLostList[i] + 1 ) );
	}
	for ( i = 0; i < CL_MAX_SPLITVIEW; i++ ) {
		if ( in_autoJoyIdInit && in_autoJoyId[i] != -1 ) {
			mask |= 1 << i;
		}
	}
	Cvar_Set( "in_padLost", buf );
	Cvar_Set( "in_padPlayers", va( "%d", mask ) );
}

static int vidRestartTime = 0;

static int in_eventTime = 0;

static SDL_Window *SDL_window = NULL;

#define CTRL(a) ((a)-'a'+1)

/*
===============
IN_PrintKey
===============
*/
static void IN_PrintKey( const SDL_Keysym *keysym, keyNum_t key, qboolean down )
{
	if( down )
		Com_Printf( "+ " );
	else
		Com_Printf( "  " );

	Com_Printf( "Scancode: 0x%02x(%s) Sym: 0x%02x(%s)",
			keysym->scancode, SDL_GetScancodeName( keysym->scancode ),
			keysym->sym, SDL_GetKeyName( keysym->sym ) );

	if( keysym->mod & KMOD_LSHIFT )   Com_Printf( " KMOD_LSHIFT" );
	if( keysym->mod & KMOD_RSHIFT )   Com_Printf( " KMOD_RSHIFT" );
	if( keysym->mod & KMOD_LCTRL )    Com_Printf( " KMOD_LCTRL" );
	if( keysym->mod & KMOD_RCTRL )    Com_Printf( " KMOD_RCTRL" );
	if( keysym->mod & KMOD_LALT )     Com_Printf( " KMOD_LALT" );
	if( keysym->mod & KMOD_RALT )     Com_Printf( " KMOD_RALT" );
	if( keysym->mod & KMOD_LGUI )     Com_Printf( " KMOD_LGUI" );
	if( keysym->mod & KMOD_RGUI )     Com_Printf( " KMOD_RGUI" );
	if( keysym->mod & KMOD_NUM )      Com_Printf( " KMOD_NUM" );
	if( keysym->mod & KMOD_CAPS )     Com_Printf( " KMOD_CAPS" );
	if( keysym->mod & KMOD_MODE )     Com_Printf( " KMOD_MODE" );
	if( keysym->mod & KMOD_SCROLL )   Com_Printf( " KMOD_SCROLL" );

	Com_Printf( " Q:0x%02x(%s)\n", key, Key_KeynumToString( key ) );
}

#define MAX_CONSOLE_KEYS 16

/*
===============
IN_IsConsoleKey

TODO: If the SDL_Scancode situation improves, use it instead of
      both of these methods
===============
*/
static qboolean IN_IsConsoleKey( keyNum_t key, int character )
{
	typedef struct consoleKey_s
	{
		enum
		{
			QUAKE_KEY,
			CHARACTER
		} type;

		union
		{
			keyNum_t key;
			int character;
		} u;
	} consoleKey_t;

	static consoleKey_t consoleKeys[ MAX_CONSOLE_KEYS ];
	static int numConsoleKeys = 0;
	int i;

	// Only parse the variable when it changes
	if( cl_consoleKeys->modified )
	{
		char *text_p, *token;

		cl_consoleKeys->modified = qfalse;
		text_p = cl_consoleKeys->string;
		numConsoleKeys = 0;

		while( numConsoleKeys < MAX_CONSOLE_KEYS )
		{
			consoleKey_t *c;
			int charCode = 0;
			int keynums[KEYNUMS_PER_STRING];

			token = COM_Parse( &text_p );
			if( !token[ 0 ] )
				break;

			charCode = Com_HexStrToInt( token );

			if( charCode > 0 )
			{
				c = &consoleKeys[ numConsoleKeys ];
				c->type = CHARACTER;
				c->u.character = charCode;
				numConsoleKeys++;
			}
			else if( Key_StringToKeynum( token, keynums ) )
			{
				for ( i = 0; i < KEYNUMS_PER_STRING; i++ )
				{
					if ( keynums[i] == -1 )
						break;
	
					c = &consoleKeys[ numConsoleKeys ];
					c->type = QUAKE_KEY;
					c->u.key = keynums[i];
					numConsoleKeys++;

					if ( numConsoleKeys == MAX_CONSOLE_KEYS )
						break;
				}
			}
		}
	}

	// If the character is the same as the key, prefer the character
	if( key == character )
		key = 0;

	for( i = 0; i < numConsoleKeys; i++ )
	{
		consoleKey_t *c = &consoleKeys[ i ];

		switch( c->type )
		{
			case QUAKE_KEY:
				if( key && c->u.key == key )
					return qtrue;
				break;

			case CHARACTER:
				if( c->u.character == character )
					return qtrue;
				break;
		}
	}

	return qfalse;
}

/*
===============
IN_TranslateSDLToQ3Key
===============
*/
static keyNum_t IN_TranslateSDLToQ3Key( SDL_Keysym *keysym, qboolean down )
{
	keyNum_t key = 0;

	if( keysym->scancode >= SDL_SCANCODE_1 && keysym->scancode <= SDL_SCANCODE_0 )
	{
		// Always map the number keys as such even if they actually map
		// to other characters (eg, "1" is "&" on an AZERTY keyboard).
		// This is required for SDL before 2.0.6, except on Windows
		// which already had this behavior.
		if( keysym->scancode == SDL_SCANCODE_0 )
			key = '0';
		else
			key = '1' + keysym->scancode - SDL_SCANCODE_1;
	}
	else if( keysym->sym >= SDLK_SPACE && keysym->sym < SDLK_DELETE )
	{
		// These happen to match the ASCII chars
		key = (int)keysym->sym;
	}
	else
	{
		switch( keysym->sym )
		{
			case SDLK_PAGEUP:       key = K_PGUP;          break;
			case SDLK_KP_9:         key = K_KP_PGUP;       break;
			case SDLK_PAGEDOWN:     key = K_PGDN;          break;
			case SDLK_KP_3:         key = K_KP_PGDN;       break;
			case SDLK_KP_7:         key = K_KP_HOME;       break;
			case SDLK_HOME:         key = K_HOME;          break;
			case SDLK_KP_1:         key = K_KP_END;        break;
			case SDLK_END:          key = K_END;           break;
			case SDLK_KP_4:         key = K_KP_LEFTARROW;  break;
			case SDLK_LEFT:         key = K_LEFTARROW;     break;
			case SDLK_KP_6:         key = K_KP_RIGHTARROW; break;
			case SDLK_RIGHT:        key = K_RIGHTARROW;    break;
			case SDLK_KP_2:         key = K_KP_DOWNARROW;  break;
			case SDLK_DOWN:         key = K_DOWNARROW;     break;
			case SDLK_KP_8:         key = K_KP_UPARROW;    break;
			case SDLK_UP:           key = K_UPARROW;       break;
			case SDLK_ESCAPE:       key = K_ESCAPE;        break;
			case SDLK_AC_BACK:      key = K_ESCAPE;        break;	// Android back
			case SDLK_KP_ENTER:     key = K_KP_ENTER;      break;
			case SDLK_RETURN:       key = K_ENTER;         break;
			case SDLK_TAB:          key = K_TAB;           break;
			case SDLK_F1:           key = K_F1;            break;
			case SDLK_F2:           key = K_F2;            break;
			case SDLK_F3:           key = K_F3;            break;
			case SDLK_F4:           key = K_F4;            break;
			case SDLK_F5:           key = K_F5;            break;
			case SDLK_F6:           key = K_F6;            break;
			case SDLK_F7:           key = K_F7;            break;
			case SDLK_F8:           key = K_F8;            break;
			case SDLK_F9:           key = K_F9;            break;
			case SDLK_F10:          key = K_F10;           break;
			case SDLK_F11:          key = K_F11;           break;
			case SDLK_F12:          key = K_F12;           break;
			case SDLK_F13:          key = K_F13;           break;
			case SDLK_F14:          key = K_F14;           break;
			case SDLK_F15:          key = K_F15;           break;

			case SDLK_BACKSPACE:    key = K_BACKSPACE;     break;
			case SDLK_KP_PERIOD:    key = K_KP_DEL;        break;
			case SDLK_DELETE:       key = K_DEL;           break;
			case SDLK_PAUSE:        key = K_PAUSE;         break;

			case SDLK_LSHIFT:       key = K_LEFTSHIFT;     break;
			case SDLK_RSHIFT:       key = K_RIGHTSHIFT;    break;

			case SDLK_LCTRL:        key = K_LEFTCTRL;      break;
			case SDLK_RCTRL:        key = K_RIGHTCTRL;     break;

#ifdef __APPLE__

			case SDLK_LGUI:         key = K_LEFTCOMMAND;   break;
			case SDLK_RGUI:         key = K_RIGHTCOMMAND;  break;
#else

			case SDLK_LGUI:         key = K_LEFTSUPER;     break;
			case SDLK_RGUI:         key = K_RIGHTSUPER;    break;
#endif

			case SDLK_LALT:         key = K_LEFTALT;       break;
			case SDLK_RALT:         key = K_RIGHTALT;      break;

			case SDLK_KP_5:         key = K_KP_5;          break;
			case SDLK_INSERT:       key = K_INS;           break;
			case SDLK_KP_0:         key = K_KP_INS;        break;
			case SDLK_KP_MULTIPLY:  key = K_KP_STAR;       break;
			case SDLK_KP_PLUS:      key = K_KP_PLUS;       break;
			case SDLK_KP_MINUS:     key = K_KP_MINUS;      break;
			case SDLK_KP_DIVIDE:    key = K_KP_SLASH;      break;

			case SDLK_MODE:         key = K_MODE;          break;
			case SDLK_HELP:         key = K_HELP;          break;
			case SDLK_PRINTSCREEN:  key = K_PRINT;         break;
			case SDLK_SYSREQ:       key = K_SYSREQ;        break;
			case SDLK_MENU:         key = K_MENU;          break;
			case SDLK_APPLICATION:	key = K_MENU;          break;
			case SDLK_POWER:        key = K_POWER;         break;
			case SDLK_UNDO:         key = K_UNDO;          break;
			case SDLK_SCROLLLOCK:   key = K_SCROLLOCK;     break;
			case SDLK_NUMLOCKCLEAR: key = K_KP_NUMLOCK;    break;
			case SDLK_CAPSLOCK:     key = K_CAPSLOCK;      break;

			default:
				if( !( keysym->sym & SDLK_SCANCODE_MASK ) && keysym->scancode <= 255 )
				{
					// Map Unicode characters to 255 world keys using the key's scan code.
					// TODO: Maybe create a map of scancode to quake key at start up and on
					// key map change; allocate world key numbers as needed similar
					// to SDL 1.2.
					key = K_WORLD_0 + (int)keysym->scancode;
				}
				break;
		}
	}

	if( in_keyboardDebug->integer )
		IN_PrintKey( keysym, key, down );

	if( IN_IsConsoleKey( key, 0 ) )
	{
		// Console keys can't be bound or generate characters
		key = K_CONSOLE;
	}

	return key;
}

/*
===============
IN_GobbleMotionEvents
===============
*/
static void IN_GobbleMotionEvents( void )
{
	SDL_Event dummy[ 1 ];
	int val = 0;

	// Gobble any mouse motion events
	SDL_PumpEvents( );
	while( ( val = SDL_PeepEvents( dummy, 1, SDL_GETEVENT,
		SDL_MOUSEMOTION, SDL_MOUSEMOTION ) ) > 0 ) { }

	if ( val < 0 )
		Com_Printf( "IN_GobbleMotionEvents failed: %s\n", SDL_GetError( ) );
}

/*
===============
IN_GetUIMousePosition
===============
*/
static void IN_GetUIMousePosition( int localPlayerNum, int *x, int *y )
{
	if( cgvm )
	{
		int pos = VM_Call( cgvm, CG_MOUSE_POSITION, localPlayerNum );
		*x = Com_Clamp(0, cls.glconfig.vidWidth - 1, pos & 0xFFFF);
		*y = Com_Clamp(0, cls.glconfig.vidHeight - 1, ( pos >> 16 ) & 0xFFFF);
	}
	else
	{
		*x = cls.glconfig.vidWidth / 2;
		*y = cls.glconfig.vidHeight / 2;
	}
}

/*
===============
IN_SetUIMousePosition
===============
*/
static void IN_SetUIMousePosition( int localPlayerNum, int x, int y )
{
	if( cgvm )
	{
		VM_Call( cgvm, CG_SET_MOUSE_POSITION, localPlayerNum, x, y );
	}
}

/*
===============
IN_ActivateMouse
===============
*/
static void IN_ActivateMouse( qboolean isFullscreen )
{
	if (!mouseAvailable || !SDL_WasInit( SDL_INIT_VIDEO ) )
		return;

	if( !mouseActive )
	{
		SDL_SetRelativeMouseMode( SDL_TRUE );
		SDL_SetWindowGrab( SDL_window, SDL_TRUE );

		IN_GobbleMotionEvents( );
	}

	// in_nograb makes no sense in fullscreen mode
	if( !isFullscreen )
	{
		if( in_nograb->modified || !mouseActive )
		{
			if( in_nograb->integer ) {
				SDL_SetRelativeMouseMode( SDL_FALSE );
				SDL_SetWindowGrab( SDL_window, SDL_FALSE );
			} else {
				SDL_SetRelativeMouseMode( SDL_TRUE );
				SDL_SetWindowGrab( SDL_window, SDL_TRUE );
			}

			in_nograb->modified = qfalse;
		}
	}

	mouseActive = qtrue;
}

/*
===============
IN_DeactivateMouse
===============
*/
static void IN_DeactivateMouse( qboolean isFullscreen, qboolean showSystemCursor )
{
	if( !SDL_WasInit( SDL_INIT_VIDEO ) )
		return;

	// Show the cursor when the mouse is disabled and not drawing UI cursor,
	// but not when fullscreen
	if( isFullscreen )
		SDL_ShowCursor( SDL_FALSE );
	else
		SDL_ShowCursor( showSystemCursor );

	if( !mouseAvailable )
		return;

	if( mouseActive )
	{
		IN_GobbleMotionEvents( );

		SDL_SetWindowGrab( SDL_window, SDL_FALSE );
		SDL_SetRelativeMouseMode( SDL_FALSE );

		// Don't warp the mouse unless the cursor is within the window
		if( SDL_GetWindowFlags( SDL_window ) & SDL_WINDOW_MOUSE_FOCUS )
		{
			int x, y;
			IN_GetUIMousePosition( 0, &x, &y );
			SDL_WarpMouseInWindow( SDL_window, x, y );
		}

		mouseActive = qfalse;
	}
}

/*
===============
IN_SetGameControllerDefaults
===============
*/
static qboolean IN_SetGameControllerDefaults( int localPlayerNum, int joystickNum ) {
	struct {
		int sdlAxis;
		int negKey;
		int posKey;
	} axisRemap[] = {
		{ SDL_CONTROLLER_AXIS_LEFTX, K_JOY_LEFTSTICK_LEFT, K_JOY_LEFTSTICK_RIGHT },
		{ SDL_CONTROLLER_AXIS_LEFTY, K_JOY_LEFTSTICK_UP, K_JOY_LEFTSTICK_DOWN },
		{ SDL_CONTROLLER_AXIS_RIGHTX, K_JOY_RIGHTSTICK_LEFT, K_JOY_RIGHTSTICK_RIGHT },
		{ SDL_CONTROLLER_AXIS_RIGHTY, K_JOY_RIGHTSTICK_UP, K_JOY_RIGHTSTICK_DOWN },
		{ SDL_CONTROLLER_AXIS_TRIGGERLEFT, -1, K_JOY_LEFTTRIGGER },
		{ SDL_CONTROLLER_AXIS_TRIGGERRIGHT, -1, K_JOY_RIGHTTRIGGER }
	};
	struct {
		int sdlButton;
		int key;
	} buttonRemap[] = {
		{ SDL_CONTROLLER_BUTTON_A, K_JOY_A },
		{ SDL_CONTROLLER_BUTTON_B, K_JOY_B },
		{ SDL_CONTROLLER_BUTTON_X, K_JOY_X },
		{ SDL_CONTROLLER_BUTTON_Y, K_JOY_Y },
		{ SDL_CONTROLLER_BUTTON_BACK, K_JOY_BACK },
		{ SDL_CONTROLLER_BUTTON_GUIDE, K_JOY_GUIDE },
		{ SDL_CONTROLLER_BUTTON_START, K_JOY_START },
		{ SDL_CONTROLLER_BUTTON_LEFTSTICK, K_JOY_LEFTSTICK },
		{ SDL_CONTROLLER_BUTTON_RIGHTSTICK, K_JOY_RIGHTSTICK },
		{ SDL_CONTROLLER_BUTTON_LEFTSHOULDER, K_JOY_LEFTSHOULDER },
		{ SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, K_JOY_RIGHTSHOULDER },
		{ SDL_CONTROLLER_BUTTON_DPAD_UP, K_JOY_DPAD_UP },
		{ SDL_CONTROLLER_BUTTON_DPAD_DOWN, K_JOY_DPAD_DOWN },
		{ SDL_CONTROLLER_BUTTON_DPAD_LEFT, K_JOY_DPAD_LEFT },
		{ SDL_CONTROLLER_BUTTON_DPAD_RIGHT, K_JOY_DPAD_RIGHT },
#if SDL_VERSION_ATLEAST( 2, 0, 14 )
		{ SDL_CONTROLLER_BUTTON_MISC1, K_JOY_MISC1 },
		{ SDL_CONTROLLER_BUTTON_PADDLE1, K_JOY_PADDLE1 },
		{ SDL_CONTROLLER_BUTTON_PADDLE2, K_JOY_PADDLE2 },
		{ SDL_CONTROLLER_BUTTON_PADDLE3, K_JOY_PADDLE3 },
		{ SDL_CONTROLLER_BUTTON_PADDLE4, K_JOY_PADDLE4 },
		{ SDL_CONTROLLER_BUTTON_TOUCHPAD, K_JOY_TOUCHPAD }
#endif
	};

	SDL_GameControllerButtonBind bind;
	int b;
	joyevent_t event;
	SDL_GameController *controller;

	controller = SDL_GameControllerOpen( joystickNum );

	if ( !controller ) {
		return qfalse;
	}

	for ( b = 0; b < ARRAY_LEN( axisRemap ); b++ ) {
		bind = SDL_GameControllerGetBindForAxis( controller, axisRemap[b].sdlAxis );

		if ( bind.bindType == SDL_CONTROLLER_BINDTYPE_AXIS ) {
			event.type = JOYEVENT_AXIS;
			event.value.axis.num = bind.value.axis;
			event.value.axis.sign = 1;
			CL_SetKeyForJoyEvent( localPlayerNum, &event, axisRemap[b].posKey );

			if ( axisRemap[b].negKey != -1 ) {
				event.value.axis.sign = -1;
				CL_SetKeyForJoyEvent( localPlayerNum, &event, axisRemap[b].negKey );
			}
			continue;
		}

		switch ( bind.bindType ) {
			case SDL_CONTROLLER_BINDTYPE_BUTTON:
				event.type = JOYEVENT_BUTTON;
				event.value.button = bind.value.button;
				break;
			case SDL_CONTROLLER_BINDTYPE_HAT:
				event.type = JOYEVENT_HAT;
				event.value.hat.num = bind.value.hat.hat;

				switch( bind.value.hat.hat_mask )
				{
					case SDL_HAT_UP:
						event.value.hat.mask = HAT_UP;
						break;
					case SDL_HAT_RIGHT:
						event.value.hat.mask = HAT_RIGHT;
						break;
					case SDL_HAT_DOWN:
						event.value.hat.mask = HAT_DOWN;
						break;
					case SDL_HAT_LEFT:
						event.value.hat.mask = HAT_LEFT;
						break;
					case SDL_HAT_RIGHTUP:
						event.value.hat.mask = HAT_RIGHTUP;
						break;
					case SDL_HAT_RIGHTDOWN:
						event.value.hat.mask = HAT_RIGHTDOWN;
						break;
					case SDL_HAT_LEFTUP:
						event.value.hat.mask = HAT_LEFTUP;
						break;
					case SDL_HAT_LEFTDOWN:
						event.value.hat.mask = HAT_LEFTDOWN;
						break;
					case SDL_HAT_CENTERED:
					default:
						event.value.hat.mask = HAT_CENTERED;
						break;
				}
				break;
			case SDL_CONTROLLER_BINDTYPE_NONE:
			default:
				continue;
		}

		// buttons and hats only handle positive axis key (works for triggers, but not left/right sticks)
		CL_SetKeyForJoyEvent( localPlayerNum, &event, axisRemap[b].posKey );
	}

	for ( b = 0; b < ARRAY_LEN( buttonRemap ); b++ ) {
		bind = SDL_GameControllerGetBindForButton( controller, buttonRemap[b].sdlButton );
		switch ( bind.bindType ) {
			case SDL_CONTROLLER_BINDTYPE_BUTTON:
				event.type = JOYEVENT_BUTTON;
				event.value.button = bind.value.button;
				break;
			case SDL_CONTROLLER_BINDTYPE_HAT:
				event.type = JOYEVENT_HAT;
				event.value.hat.num = bind.value.hat.hat;

				switch( bind.value.hat.hat_mask )
				{
					case SDL_HAT_UP:
						event.value.hat.mask = HAT_UP;
						break;
					case SDL_HAT_RIGHT:
						event.value.hat.mask = HAT_RIGHT;
						break;
					case SDL_HAT_DOWN:
						event.value.hat.mask = HAT_DOWN;
						break;
					case SDL_HAT_LEFT:
						event.value.hat.mask = HAT_LEFT;
						break;
					case SDL_HAT_RIGHTUP:
						event.value.hat.mask = HAT_RIGHTUP;
						break;
					case SDL_HAT_RIGHTDOWN:
						event.value.hat.mask = HAT_RIGHTDOWN;
						break;
					case SDL_HAT_LEFTUP:
						event.value.hat.mask = HAT_LEFTUP;
						break;
					case SDL_HAT_LEFTDOWN:
						event.value.hat.mask = HAT_LEFTDOWN;
						break;
					case SDL_HAT_CENTERED:
					default:
						event.value.hat.mask = HAT_CENTERED;
						break;
				}
				break;
			case SDL_CONTROLLER_BINDTYPE_AXIS:
				event.type = JOYEVENT_AXIS;
				event.value.axis.num = bind.value.axis;
				event.value.axis.sign = 1;
				// no negative axis event.
				break;
			case SDL_CONTROLLER_BINDTYPE_NONE:
			default:
				continue;
		}

		CL_SetKeyForJoyEvent( localPlayerNum, &event, buttonRemap[b].key );
	}

	// don't archive these
	CL_SetAutoJoyRemap( localPlayerNum );

	SDL_GameControllerClose( controller );
	return qtrue;
}


struct
{
	qboolean buttons[MAX_JOYSTICK_BUTTONS];
	int oldaaxes[MAX_JOYSTICK_AXIS];
	Uint8 oldhats[MAX_JOYSTICK_HATS];
} stick_state[CL_MAX_SPLITVIEW];


/*
===============
IN_InitJoystick
===============
*/
static void IN_InitJoystick( void )
{
	int i = 0, j;
	int total = 0;
	char buf[16384] = "";
	qboolean joyEnabled = qfalse;
	char guid[64];

	for (i = 0; i < CL_MAX_SPLITVIEW; i++) {
		if (stick[i] != NULL) {
			CL_CloseJoystickRemap( i );
			SDL_JoystickClose(stick[i]);
		}

		stick[i] = NULL;
		memset(&stick_state[i], '\0', sizeof (stick_state[i]));

		if( in_joystick[i]->integer ) {
			joyEnabled = qtrue;
		}
	}

	// SDL 2.0.4 requires SDL_INIT_JOYSTICK to be initialized separately from
	// SDL_INIT_GAMECONTROLLER for SDL_JoystickOpen() to work correctly,
	// despite https://wiki.libsdl.org/SDL_Init (retrieved 2016-08-16)
	// indicating SDL_INIT_JOYSTICK should be initialized automatically.
	if (!SDL_WasInit(SDL_INIT_JOYSTICK))
	{
		Com_DPrintf("Calling SDL_Init(SDL_INIT_JOYSTICK)...\n");
		if (SDL_Init(SDL_INIT_JOYSTICK) != 0)
		{
			Com_DPrintf("SDL_Init(SDL_INIT_JOYSTICK) failed: %s\n", SDL_GetError());
			return;
		}
		Com_DPrintf("SDL_Init(SDL_INIT_JOYSTICK) passed.\n");
	}

	total = SDL_NumJoysticks();
	Com_DPrintf("%d possible joysticks\n", total);

	// Print list and build cvar to allow ui to select joystick.
	for (i = 0; i < total; i++)
	{
		Q_strcat(buf, sizeof(buf), SDL_JoystickNameForIndex(i));
		Q_strcat(buf, sizeof(buf), "\n");
	}

	Cvar_Get( "in_availableJoysticks", "", CVAR_ROM );

	// Update cvar on in_restart or controller add/remove.
	Cvar_Set( "in_availableJoysticks", buf );

	if ( in_joystickAuto && in_joystickAuto->integer ) {
		joyEnabled = qtrue;
	}

	if ( !joyEnabled ) {
		Com_DPrintf( "Joystick is not active.\n" );
		return;
	}

	if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER))
	{
		Com_DPrintf("Calling SDL_Init(SDL_INIT_GAMECONTROLLER)...\n");
		if (SDL_Init(SDL_INIT_GAMECONTROLLER) == -1)
		{
			Com_DPrintf("SDL_Init(SDL_INIT_GAMECONTROLLER) failed: %s\n", SDL_GetError());
		}
		else
		{
			Com_DPrintf("SDL_Init(SDL_INIT_GAMECONTROLLER) passed.\n");

#if SDL_VERSION_ATLEAST( 2, 0, 2 )
			{
				static qboolean firstTime = qtrue;
				const char *homePath = Cvar_VariableString("fs_homepath");
				const char *basePath = Cvar_VariableString("fs_basepath");
				char *testpath;
				int numMappings;

				// check if mappings file is in home path, else try basepath
				testpath = FS_BuildOSPath( homePath, "gamecontrollerdb.txt", "");
				testpath[strlen(testpath)-1] = '\0';

				if ( !FS_FileInPathExists(testpath) ) {
					testpath = FS_BuildOSPath( basePath, "gamecontrollerdb.txt", "");
					testpath[strlen(testpath)-1] = '\0';
				}

				numMappings = SDL_GameControllerAddMappingsFromFile(testpath);
				if ( numMappings < 0 ) {
					Com_DPrintf("WARNING: Couldn't load gamecontrollerdb.txt\n" );
				} else if ( firstTime || com_developer->integer ) {
					firstTime = qfalse;
					Com_Printf("Loaded %d controller mappings from %s\n", numMappings, testpath );
				}
			}
#endif
		}
	}

	if ( in_joystickAuto && in_joystickAuto->integer ) {
		int devForPlayer[CL_MAX_SPLITVIEW];
		qboolean devTaken[256];

		if ( !in_autoJoyIdInit ) {
			for ( i = 0; i < CL_MAX_SPLITVIEW; i++ ) {
				in_autoJoyId[i] = -1;
			}
			in_autoJoyIdInit = qtrue;
		}

		Com_Memset( devTaken, 0, sizeof( devTaken ) );

		// players keep the controller they had
		for ( i = 0; i < CL_MAX_SPLITVIEW; i++ ) {
			devForPlayer[i] = -1;
			if ( in_autoJoyId[i] == -1 ) {
				continue;
			}
			for ( j = 0; j < total && j < 256; j++ ) {
				if ( SDL_JoystickGetDeviceInstanceID( j ) == in_autoJoyId[i] ) {
					devForPlayer[i] = j;
					devTaken[j] = qtrue;
					break;
				}
			}
			if ( devForPlayer[i] == -1 ) {
				Com_Printf( "Controller of player %d disconnected.\n", i + 1 );
				in_autoJoyId[i] = -1;
				IN_PadLostAdd( i );
			}
		}

		// new controllers take the first free player; players who lost theirs come first
		for ( j = 0; j < total && j < 256; j++ ) {
			if ( devTaken[j] ) {
				continue;
			}
			while ( in_numPadLost > 0 && devForPlayer[in_padLostList[0]] != -1 ) {
				IN_PadLostRemove( in_padLostList[0] );
			}
			if ( in_numPadLost > 0 ) {
				i = in_padLostList[0];
				IN_PadLostRemove( i );
				devForPlayer[i] = j;
				in_autoJoyId[i] = SDL_JoystickGetDeviceInstanceID( j );
				Com_Printf( "Controller %s is player %d again.\n", SDL_JoystickNameForIndex( j ), i + 1 );
				continue;
			}
			for ( i = 0; i < CL_MAX_SPLITVIEW; i++ ) {
				if ( devForPlayer[i] == -1 ) {
					devForPlayer[i] = j;
					in_autoJoyId[i] = SDL_JoystickGetDeviceInstanceID( j );
					Com_Printf( "Controller %s is player %d.\n", SDL_JoystickNameForIndex( j ), i + 1 );
					break;
				}
			}
		}

		for ( i = 0; i < CL_MAX_SPLITVIEW; i++ ) {
			if ( devForPlayer[i] == -1 ) {
				continue;
			}

			stick[i] = SDL_JoystickOpen( devForPlayer[i] );
			if ( stick[i] == NULL ) {
				Com_DPrintf( "Opening joystick for player %d failed.\n", i+1 );
				continue;
			}

			SDL_JoystickGetGUIDString( SDL_JoystickGetGUID(stick[i]), guid, sizeof ( guid ) );

			if ( !CL_OpenJoystickRemap( i, SDL_JoystickNameForIndex(devForPlayer[i]), guid ) ) {
				if ( !IN_SetGameControllerDefaults( i, devForPlayer[i] ) ) {
					Com_Printf( "No joystick remap found for %s (GUID: %s)\n",
							SDL_JoystickNameForIndex(devForPlayer[i]), guid );
				}
			}
		}

		Cvar_Set( "in_numControllers", va( "%d", total ) );
		IN_PadUpdateCvars();
	}

	for (i = 0; i < CL_MAX_SPLITVIEW; i++) {
		if( !in_joystick[i]->integer || ( in_joystickAuto && in_joystickAuto->integer ) ) {
			continue;
		}

		in_joystickNo[i] = Cvar_Get( Com_LocalPlayerCvarName(i, "in_joystickNo"), "0", CVAR_ARCHIVE );
		if( in_joystickNo[i]->integer < 0 || in_joystickNo[i]->integer >= total )
			Cvar_Set( Com_LocalPlayerCvarName(i, "in_joystickNo"), "0" );

		// don't allow multiple players to use the same joystick
		for (j = 0; j < i; j++) {
			if ( in_joystick[j]->integer && in_joystickNo[j]->integer == in_joystickNo[i]->integer ) {
				break;
			}
		}

		if ( j != i ) {
			Com_DPrintf( "Joystick for player %d already in use by player %d.\n", i+1, j+1 );
			continue;
		}

		stick[i] = SDL_JoystickOpen( in_joystickNo[i]->integer );

		if (stick[i] == NULL) {
			Com_DPrintf( "Opening joystick for player %d failed.\n", i+1 );
			continue;
		}

		SDL_JoystickGetGUIDString( SDL_JoystickGetGUID(stick[i]), guid, sizeof ( guid ) );

		Com_DPrintf( "Joystick %d opened for player %d\n", in_joystickNo[i]->integer, i+1 );
		Com_DPrintf( "Name:       %s\n", SDL_JoystickNameForIndex(in_joystickNo[i]->integer) );
		Com_DPrintf( "GUID:       %s\n", guid );
		Com_DPrintf( "Axes:       %d\n", SDL_JoystickNumAxes(stick[i]) );
		Com_DPrintf( "Hats:       %d\n", SDL_JoystickNumHats(stick[i]) );
		Com_DPrintf( "Buttons:    %d\n", SDL_JoystickNumButtons(stick[i]) );
		Com_DPrintf( "Balls:      %d\n", SDL_JoystickNumBalls(stick[i]) );

		if ( !CL_OpenJoystickRemap( i, SDL_JoystickNameForIndex(in_joystickNo[i]->integer), guid ) ) {
			if ( !IN_SetGameControllerDefaults( i, in_joystickNo[i]->integer ) ) {
				Com_Printf( "No joystick remap found for %s (GUID: %s)\n",
						SDL_JoystickNameForIndex(in_joystickNo[i]->integer), guid );
			}
		}
	}

	if ( SDL_WasInit( SDL_INIT_GAMECONTROLLER ) )
	{
		SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
	}

	SDL_JoystickEventState(SDL_QUERY);
}

/*
===============
IN_ShutdownJoystick
===============
*/
static void IN_ShutdownJoystick( void )
{
	int		i;

	if ( SDL_WasInit( SDL_INIT_GAMECONTROLLER ) )
	{
		SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
	}

	if ( !SDL_WasInit( SDL_INIT_JOYSTICK ) )
		return;

	for (i = 0; i < CL_MAX_SPLITVIEW; i++) {
		if (stick[i]) {
			CL_CloseJoystickRemap( i );
			SDL_JoystickClose(stick[i]);
			stick[i] = NULL;
		}
	}

	SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
}

/*
===============
IN_JoyMove
===============
*/
static void IN_JoyMove( void )
{
	int total = 0;
	int i = 0;
	int joy;

	for (joy = 0; joy < CL_MAX_SPLITVIEW; joy++) {
		if (stick[joy]) {
			break;
		}
	}

	if (joy == CL_MAX_SPLITVIEW) {
		return;
	}

	SDL_JoystickUpdate();

	for (joy = 0; joy < CL_MAX_SPLITVIEW; joy++) {
		// update the ball state.
		total = SDL_JoystickNumBalls(stick[joy]);
		if (total > 0)
		{
			int balldx = 0;
			int balldy = 0;
			for (i = 0; i < total; i++)
			{
				int dx = 0;
				int dy = 0;
				SDL_JoystickGetBall(stick[joy], i, &dx, &dy);
				balldx += dx;
				balldy += dy;
			}
			if (balldx || balldy)
			{
				// !!! FIXME: is this good for stick balls, or just mice?
				// Scale like the mouse input...
				if (abs(balldx) > 1)
					balldx *= 2;
				if (abs(balldy) > 1)
					balldy *= 2;
				Com_QueueEvent( in_eventTime, SE_MOUSE + joy, balldx, balldy, 0, NULL );
			}
		}

		// now query the stick buttons...
		total = SDL_JoystickNumButtons(stick[joy]);
		if (total > 0)
		{
			if (total > ARRAY_LEN(stick_state[joy].buttons))
				total = ARRAY_LEN(stick_state[joy].buttons);
			for (i = 0; i < total; i++)
			{
				qboolean pressed = (SDL_JoystickGetButton(stick[joy], i) != 0);
				if (pressed != stick_state[joy].buttons[i])
				{
					Com_QueueEvent( in_eventTime, SE_JOYSTICK_BUTTON+joy, i, pressed, 0, NULL );
					stick_state[joy].buttons[i] = pressed;
				}
			}
		}

		// look at the hats...
		total = SDL_JoystickNumHats(stick[joy]);
		if (total > 0)
		{
			if (total > ARRAY_LEN(stick_state[joy].oldhats))
				total = ARRAY_LEN(stick_state[joy].oldhats);
			for (i = 0; i < total; i++)
			{
				Uint8 state = SDL_JoystickGetHat(stick[joy], i), value;
				if ( state != stick_state[joy].oldhats[i] )
				{
					switch( state )
					{
						case SDL_HAT_UP:
							value = HAT_UP;
							break;
						case SDL_HAT_RIGHT:
							value = HAT_RIGHT;
							break;
						case SDL_HAT_DOWN:
							value = HAT_DOWN;
							break;
						case SDL_HAT_LEFT:
							value = HAT_LEFT;
							break;
						case SDL_HAT_RIGHTUP:
							value = HAT_RIGHTUP;
							break;
						case SDL_HAT_RIGHTDOWN:
							value = HAT_RIGHTDOWN;
							break;
						case SDL_HAT_LEFTUP:
							value = HAT_LEFTUP;
							break;
						case SDL_HAT_LEFTDOWN:
							value = HAT_LEFTDOWN;
							break;
						case SDL_HAT_CENTERED:
						default:
							value = HAT_CENTERED;
							break;
					}

					Com_QueueEvent( in_eventTime, SE_JOYSTICK_HAT+joy, i, value, 0, NULL );
					stick_state[joy].oldhats[i] = state;
				}
			}
		}

		// finally, look at the axes...
		total = SDL_JoystickNumAxes(stick[joy]);
		if (total > 0)
		{
			if (total > MAX_JOYSTICK_AXIS) total = MAX_JOYSTICK_AXIS;
			for (i = 0; i < total; i++)
			{
				Sint16 axis = SDL_JoystickGetAxis(stick[joy], i);
				float f = ( (float) abs(axis) ) / 32767.0f;
				
				if( f < in_joystickThreshold[joy]->value ) axis = 0;

				if ( axis != stick_state[joy].oldaaxes[i] )
				{
					Com_QueueEvent( in_eventTime, SE_JOYSTICK_AXIS + joy, i, axis, 0, NULL );
					stick_state[joy].oldaaxes[i] = axis;
				}
			}
		}
	}
}

/*
===============
IN_ProcessEvents
===============
*/
static void IN_ProcessEvents( void )
{
	SDL_Event e;
	keyNum_t key = 0;
	static keyNum_t lastKeyDown = 0;

	if( !SDL_WasInit( SDL_INIT_VIDEO ) )
			return;

	while( SDL_PollEvent( &e ) )
	{
		if ( IN_TouchEvent( &e ) )
			continue;

		switch( e.type )
		{
			case SDL_KEYDOWN:
				if ( e.key.repeat && Key_GetRepeat( ) == qfalse )
					break;

				if( ( key = IN_TranslateSDLToQ3Key( &e.key.keysym, qtrue ) ) )
					Com_QueueEvent( in_eventTime, SE_KEY, key, qtrue, 0, NULL );

				if( key == K_BACKSPACE )
					Com_QueueEvent( in_eventTime, SE_CHAR, CTRL('h'), 0, 0, NULL );
				else if( ( keys[K_LEFTCTRL].down || keys[K_RIGHTCTRL].down ) && key >= 'a' && key <= 'z' )
					Com_QueueEvent( in_eventTime, SE_CHAR, CTRL(key), 0, 0, NULL );

				lastKeyDown = key;
				break;

			case SDL_KEYUP:
				if( ( key = IN_TranslateSDLToQ3Key( &e.key.keysym, qfalse ) ) )
					Com_QueueEvent( in_eventTime, SE_KEY, key, qfalse, 0, NULL );

				lastKeyDown = 0;
				break;

			case SDL_TEXTINPUT:
				if( lastKeyDown != K_CONSOLE )
				{
					char *c = e.text.text;

					// Quick and dirty UTF-8 to UTF-32 conversion
					while( *c )
					{
						int utf32 = 0;
						char utf8[5];

						Q_strncpyz( utf8, c, sizeof( utf8 ) );

						if( ( *c & 0x80 ) == 0 )
						{
							utf32 = *c++;
							utf8[1] = '\0';
						}
						else if( ( *c & 0xE0 ) == 0xC0 ) // 110x xxxx
						{
							utf32 |= ( *c++ & 0x1F ) << 6;
							utf32 |= ( *c++ & 0x3F );
							utf8[2] = '\0';
						}
						else if( ( *c & 0xF0 ) == 0xE0 ) // 1110 xxxx
						{
							utf32 |= ( *c++ & 0x0F ) << 12;
							utf32 |= ( *c++ & 0x3F ) << 6;
							utf32 |= ( *c++ & 0x3F );
							utf8[3] = '\0';
						}
						else if( ( *c & 0xF8 ) == 0xF0 ) // 1111 0xxx
						{
							utf32 |= ( *c++ & 0x07 ) << 18;
							utf32 |= ( *c++ & 0x3F ) << 12;
							utf32 |= ( *c++ & 0x3F ) << 6;
							utf32 |= ( *c++ & 0x3F );
							utf8[4] = '\0';
						}
						else
						{
							Com_DPrintf( "Unrecognised UTF-8 lead byte: 0x%x\n", (unsigned int)*c );
							c++;
						}

						if( utf32 != 0 )
						{
							if( IN_IsConsoleKey( 0, utf32 ) )
							{
								Com_QueueEvent( in_eventTime, SE_KEY, K_CONSOLE, qtrue, 0, NULL );
								Com_QueueEvent( in_eventTime, SE_KEY, K_CONSOLE, qfalse, 0, NULL );
							}
							// Convert Latin-1 to ASCII
							else if ( !in_utf8->integer && utf32 >= 0xA0 && utf32 <= 0xFF )
							{
								static char *latin1[96] = {
									" ", // U+00A0 	  	Non-breaking space 	NBSP
									"!", // U+00A1 	¡ 	Inverted exclamation mark
									"c", // U+00A2 	¢ 	Cent sign
									"P", // U+00A3 	£ 	Pound sign
									"$", // U+00A4 	¤ 	Currency sign
									"Y", // U+00A5 	¥ 	Yen sign
									"|", // U+00A6 	¦ 	Broken bar
									"S", // U+00A7 	§ 	Section sign
									"..", // U+00A8 	¨ 	Diaeresis
									"(C)", // U+00A9 	© 	Copyright sign
									"a", // U+00AA 	ª 	Feminine ordinal indicator
									"<<", // U+00AB 	« 	Left-pointing double angle quotation mark
									"~", // U+00AC 	¬ 	Not sign
									"", // U+00AD 		Soft hyphen
									"(R)", // U+00AE 	® 	Registered sign
									"-", // U+00AF 	¯ 	Macron
									"o", //U+00B0 	° 	Degree symbol
									"+/-", // U+00B1 	± 	Plus-minus sign
									"2", // U+00B2 	² 	Superscript two
									"3", // U+00B3 	³ 	Superscript three
									"'", // U+00B4 	´ 	Acute accent
									"u", // U+00B5 	µ 	Micro sign
									"|P", // U+00B6 	¶ 	Pilcrow sign
									"-", // U+00B7 	· 	Middle dot
									",", // U+00B8 	¸ 	Cedilla
									"1", // U+00B9 	¹ 	Superscript one
									"o", // U+00BA 	º 	Masculine ordinal indicator
									">>", // U+00BB 	» 	Right-pointing double angle quotation mark
									"1/4", // U+00BC 	¼ 	Vulgar fraction one quarter
									"1/2", // U+00BD 	½ 	Vulgar fraction one half
									"3/4", // U+00BE 	¾ 	Vulgar fraction three quarters
									"?", // U+00BF 	¿ 	Inverted question mark
									"A", // U+00C0 	À 	Latin Capital Letter A with grave
									"A", // U+00C1 	Á 	Latin Capital letter A with acute
									"A", // U+00C2 	Â 	Latin Capital letter A with circumflex
									"A", // U+00C3 	Ã 	Latin Capital letter A with tilde
									"A", // U+00C4 	Ä 	Latin Capital letter A with diaeresis
									"A", // U+00C5 	Å 	Latin Capital letter A with ring above
									"AE", // U+00C6 	Æ 	Latin Capital letter AE
									"C", // U+00C7 	Ç 	Latin Capital letter C with cedilla
									"E", // U+00C8 	È 	Latin Capital letter E with grave
									"E", // U+00C9 	É 	Latin Capital letter E with acute
									"E", // U+00CA 	Ê 	Latin Capital letter E with circumflex
									"E", // U+00CB 	Ë 	Latin Capital letter E with diaeresis
									"I", // U+00CC 	Ì 	Latin Capital letter I with grave
									"I", // U+00CD 	Í 	Latin Capital letter I with acute
									"I", // U+00CE 	Î 	Latin Capital letter I with circumflex
									"I", // U+00CF 	Ï 	Latin Capital letter I with diaeresis
									"D", // U+00D0 	Ð 	Latin Capital letter Eth
									"N", // U+00D1 	Ñ 	Latin Capital letter N with tilde
									"O", // U+00D2 	Ò 	Latin Capital letter O with grave
									"O", // U+00D3 	Ó 	Latin Capital letter O with acute
									"O", // U+00D4 	Ô 	Latin Capital letter O with circumflex
									"O", // U+00D5 	Õ 	Latin Capital letter O with tilde
									"O", // U+00D6 	Ö 	Latin Capital letter O with diaeresis
									"*", // U+00D7 	× 	Multiplication sign
									"O", // U+00D8 	Ø 	Latin Capital letter O with stroke
									"U", // U+00D9 	Ù 	Latin Capital letter U with grave
									"U", // U+00DA 	Ú 	Latin Capital letter U with acute
									"U", // U+00DB 	Û 	Latin Capital Letter U with circumflex
									"U", // U+00DC 	Ü 	Latin Capital Letter U with diaeresis
									"Y", // U+00DD 	Ý 	Latin Capital Letter Y with acute
									"Th", // U+00DE 	Þ 	Latin Capital Letter Thorn
									"ss", // U+00DF 	ß 	Latin Small Letter sharp S
									"a", // U+00E0 	à 	Latin Small Letter A with grave
									"a", // U+00E1 	á 	Latin Small Letter A with acute
									"a", // U+00E2 	â 	Latin Small Letter A with circumflex
									"a", // U+00E3 	ã 	Latin Small Letter A with tilde
									"a", // U+00E4 	ä 	Latin Small Letter A with diaeresis
									"a", // U+00E5 	å 	Latin Small Letter A with ring above
									"ae", // U+00E6 	æ 	Latin Small Letter AE
									"c", // U+00E7 	ç 	Latin Small Letter C with cedilla
									"e", // U+00E8 	è 	Latin Small Letter E with grave
									"e", // U+00E9 	é 	Latin Small Letter E with acute
									"e", // U+00EA 	ê 	Latin Small Letter E with circumflex
									"e", // U+00EB 	ë 	Latin Small Letter E with diaeresis
									"i", // U+00EC 	ì 	Latin Small Letter I with grave
									"i", // U+00ED 	í 	Latin Small Letter I with acute
									"i", // U+00EE 	î 	Latin Small Letter I with circumflex
									"i", // U+00EF 	ï 	Latin Small Letter I with diaeresis
									"d", // U+00F0 	ð 	Latin Small Letter Eth
									"n", // U+00F1 	ñ 	Latin Small Letter N with tilde
									"o", // U+00F2 	ò 	Latin Small Letter O with grave
									"o", // U+00F3 	ó 	Latin Small Letter O with acute
									"o", // U+00F4 	ô 	Latin Small Letter O with circumflex
									"o", // U+00F5 	õ 	Latin Small Letter O with tilde
									"o", // U+00F6 	ö 	Latin Small Letter O with diaeresis
									"/", // U+00F7 	÷ 	Division sign
									"o", // U+00F8 	ø 	Latin Small Letter O with stroke
									"u", // U+00F9 	ù 	Latin Small Letter U with grave
									"u", // U+00FA 	ú 	Latin Small Letter U with acute
									"u", // U+00FB 	û 	Latin Small Letter U with circumflex
									"u", // U+00FC 	ü 	Latin Small Letter U with diaeresis
									"y", // U+00FD 	ý 	Latin Small Letter Y with acute
									"th", // U+00FE 	þ 	Latin Small Letter Thorn
									"y" // U+00FF 	ÿ 	Latin Small Letter Y with diaeresis
								};

								const char *p = latin1[utf32 - 0xA0];

								while ( *p ) {
									Com_QueueEvent( in_eventTime, SE_CHAR, *p, 0, 0, NULL );
									p++;
								}
							}
							else if ( !in_utf8->integer && utf32 >= 0x80 )
							{
								Com_QueueEvent( in_eventTime, SE_CHAR, '.', 0, 0, NULL );
							}
							else
							{
								Com_QueueEvent( in_eventTime, SE_CHAR, utf32, 0, 0, NULL );
							}
						}
          }
        }
				break;

			case SDL_MOUSEMOTION:
				if( mouseActive )
				{
					if( !e.motion.xrel && !e.motion.yrel )
						break;
					Com_QueueEvent( in_eventTime, SE_MOUSE, e.motion.xrel, e.motion.yrel, 0, NULL );
				}
				break;

			case SDL_MOUSEBUTTONDOWN:
			case SDL_MOUSEBUTTONUP:
				{
					int b;
					switch( e.button.button )
					{
						case SDL_BUTTON_LEFT:   b = K_MOUSE1;     break;
						case SDL_BUTTON_MIDDLE: b = K_MOUSE3;     break;
						case SDL_BUTTON_RIGHT:  b = K_MOUSE2;     break;
						case SDL_BUTTON_X1:     b = K_MOUSE4;     break;
						case SDL_BUTTON_X2:     b = K_MOUSE5;     break;

						// ZTM: HACK around incorrect SDL2 code
						// SDL X11 passes the button value directly from X11 instead of remapping to SDL_BUTTON_*
						// Other than that, SDL does not use buttons aside from the above 5, so.. ignore how this would affect AUX
						case 8:                 b = K_MOUSE4;     break;
						case 9:                 b = K_MOUSE5;     break;

						default:                b = K_AUX1 + ( e.button.button - SDL_BUTTON_X2 + 1 ) % 16; break;
					}
					Com_QueueEvent( in_eventTime, SE_KEY, b,
						( e.type == SDL_MOUSEBUTTONDOWN ? qtrue : qfalse ), 0, NULL );
				}
				break;

			case SDL_MOUSEWHEEL:
				if( e.wheel.y > 0 )
				{
					Com_QueueEvent( in_eventTime, SE_KEY, K_MWHEELUP, qtrue, 0, NULL );
					Com_QueueEvent( in_eventTime, SE_KEY, K_MWHEELUP, qfalse, 0, NULL );
				}
				else if( e.wheel.y < 0 )
				{
					Com_QueueEvent( in_eventTime, SE_KEY, K_MWHEELDOWN, qtrue, 0, NULL );
					Com_QueueEvent( in_eventTime, SE_KEY, K_MWHEELDOWN, qfalse, 0, NULL );
				}

				if( e.wheel.x > 0 )
				{
					Com_QueueEvent( in_eventTime, SE_KEY, K_MWHEELRIGHT, qtrue, 0, NULL );
					Com_QueueEvent( in_eventTime, SE_KEY, K_MWHEELRIGHT, qfalse, 0, NULL );
				}
				else if( e.wheel.x < 0 )
				{
					Com_QueueEvent( in_eventTime, SE_KEY, K_MWHEELLEFT, qtrue, 0, NULL );
					Com_QueueEvent( in_eventTime, SE_KEY, K_MWHEELLEFT, qfalse, 0, NULL );
				}
				break;

			case SDL_CONTROLLERDEVICEADDED:
			case SDL_CONTROLLERDEVICEREMOVED:
				break;

			// Warpzone: controllers come and go while playing
			case SDL_JOYDEVICEADDED:
			case SDL_JOYDEVICEREMOVED:
				if ( in_joystickAuto && in_joystickAuto->integer ) {
					IN_InitJoystick();
				}
				break;

			case SDL_QUIT:
				Cbuf_ExecuteText(EXEC_NOW, "quit Closed window\n");
				break;

			case SDL_WINDOWEVENT:
				switch( e.window.event )
				{
					case SDL_WINDOWEVENT_RESIZED:
						{
							int width, height;

							width = e.window.data1;
							height = e.window.data2;

							// check if size actually changed
							if( cls.glconfig.vidWidth == width && cls.glconfig.vidHeight == height )
							{
								break;
							}

							Cvar_SetValue( "r_customwidth", width );
							Cvar_SetValue( "r_customheight", height );
							Cvar_Set( "r_mode", "-1" );

							if( !re.ResizeWindow( width, height ) )
							{
								// Wait until user stops dragging for 1 second, so
								// we aren't constantly recreating the GL context while
								// he tries to drag...
								vidRestartTime = Sys_Milliseconds( ) + 1000;
							}
						}
						break;

					case SDL_WINDOWEVENT_MINIMIZED:    Cvar_SetValue( "com_minimized", 1 ); break;
					case SDL_WINDOWEVENT_RESTORED:
					case SDL_WINDOWEVENT_MAXIMIZED:    Cvar_SetValue( "com_minimized", 0 ); break;
					case SDL_WINDOWEVENT_FOCUS_LOST:   Cvar_SetValue( "com_unfocused", 1 ); break;
					case SDL_WINDOWEVENT_FOCUS_GAINED: Cvar_SetValue( "com_unfocused", 0 ); break;
				}
				break;

			case SDL_DROPFILE:
				{
					char *filename = e.drop.file;

#if defined(PROTOCOL_HANDLER) && defined(__APPLE__)
					// Handle macOS open URL event. URL protocol scheme must be set in Info.plist.
					if( !Q_strncmp( filename, PROTOCOL_HANDLER ":", strlen( PROTOCOL_HANDLER ":" ) ) )
					{
						char *protocolCommand = Sys_ParseProtocolUri( filename );

						if( protocolCommand )
						{
							Cbuf_ExecuteText( EXEC_APPEND, va( "%s\n", protocolCommand ) );
							free( protocolCommand );
						}
					}
					else
#endif
					// ZTM: TODO: Open file and check for DEMO_MAGIC so it work with any demo extension?
					if ( FS_IsDemoExt( filename, strlen( filename ) ) ) {
						CL_PlayDemo( filename );
					} else {
						Com_Printf( "Ignoring unknown file: %s\n", filename );
					}

					SDL_free( filename );
				}
				break;

			default:
				break;
		}
	}
}

/*
===============
IN_Frame
===============
*/
void IN_Frame( void )
{
	qboolean loading;
	qboolean mouseGrab;
	qboolean systemCursor;
	int x, y;

	// Warpzone: the display's refresh rate for com_frameSmooth (it can change while
	// running, e.g. when Android switches the phone's screen to the 60 Hz we asked for)
	{
		static int nextCheck;
		SDL_DisplayMode dm;

		if ( SDL_window && Sys_Milliseconds() >= nextCheck ) {
			int display = SDL_GetWindowDisplayIndex( SDL_window );

			nextCheck = Sys_Milliseconds() + 2000;

			if ( SDL_GetCurrentDisplayMode( display < 0 ? 0 : display, &dm ) == 0 ) {
				com_refreshRate = dm.refresh_rate;
			}
		}
	}

	IN_JoyMove( );

	// If not DISCONNECTED (main menu) or ACTIVE (in game), we're loading
	loading = ( clc.state != CA_DISCONNECTED && clc.state != CA_ACTIVE );
	mouseGrab = ( Mouse_GetState( 0 ) & MOUSE_CLIENT );
	systemCursor = ( Mouse_GetState( 0 ) & MOUSE_SYSTEMCURSOR );

	if( !cls.glconfig.isFullscreen && !mouseGrab && systemCursor )
	{
		// Loading in windowed mode
		IN_DeactivateMouse( cls.glconfig.isFullscreen, qtrue );
	}
	else if( !cls.glconfig.isFullscreen && loading )
	{
		// Loading in windowed mode
		IN_DeactivateMouse( cls.glconfig.isFullscreen, qtrue );
	}
	else if( !cls.glconfig.isFullscreen && !mouseGrab )
	{
		// Showing cursor in windowed mode
		IN_DeactivateMouse( cls.glconfig.isFullscreen, qfalse );
	}
	else if( !( SDL_GetWindowFlags( SDL_window ) & SDL_WINDOW_INPUT_FOCUS ) )
	{
		// Window not got focus
		IN_DeactivateMouse( cls.glconfig.isFullscreen, qtrue );
	}
	else
		IN_ActivateMouse( cls.glconfig.isFullscreen );

	IN_TouchUpdate( );
	IN_ProcessEvents( );

	// Set event time for next frame to earliest possible time an event could happen
	in_eventTime = Sys_Milliseconds( );

	if( !mouseActive )
	{
		SDL_GetMouseState( &x, &y );
		IN_SetUIMousePosition( 0, x, y );
	}

	// In case we had to delay actual restart of video system
	if( ( vidRestartTime != 0 ) && ( vidRestartTime < Sys_Milliseconds( ) ) )
	{
		vidRestartTime = 0;
		Cbuf_AddText( "vid_restart\n" );
	}
}

/*
===============
IN_PadSeat_f

Warpzone: in_padseat <from> <to> (1-based) hands player <from>'s controller to player <to>,
who has none (a free controller takes over the seat of a player whose controller was lost).
in_padforget <n>: player <n> no longer waits for a controller.
===============
*/
static void IN_PadSeat_f( void ) {
	int from = atoi( Cmd_Argv( 1 ) ) - 1, to = atoi( Cmd_Argv( 2 ) ) - 1;

	if ( Cmd_Argc() < 3 || from < 0 || to < 0 || from >= CL_MAX_SPLITVIEW || to >= CL_MAX_SPLITVIEW
		|| from == to || !in_autoJoyIdInit ) {
		Com_Printf( "usage: in_padseat <from player> <to player>\n" );
		return;
	}
	if ( in_autoJoyId[from] == -1 || in_autoJoyId[to] != -1 ) {
		Com_Printf( "in_padseat: player %d has no controller or player %d has one\n", from + 1, to + 1 );
		return;
	}
	in_autoJoyId[to] = in_autoJoyId[from];
	in_autoJoyId[from] = -1;
	IN_PadLostRemove( to );
	Com_Printf( "Controller of player %d takes over player %d.\n", from + 1, to + 1 );
	IN_InitJoystick();
	IN_PadUpdateCvars();
}

static void IN_PadForget_f( void ) {
	IN_PadLostRemove( atoi( Cmd_Argv( 1 ) ) - 1 );
	IN_PadUpdateCvars();
}

#if SDL_VERSION_ATLEAST( 2, 0, 14 )
/*
===============
Warpzone: virtual controllers for automated tests (in_vjoy_add, in_vjoy_button, in_vjoy_axis)
===============
*/
#define MAX_VJOYS 16
static SDL_Joystick *vjoy[MAX_VJOYS];

static void IN_VJoyAdd_f( void ) {
	int n = Cmd_Argc() > 1 ? atoi( Cmd_Argv( 1 ) ) : 1;

	SDL_InitSubSystem( SDL_INIT_JOYSTICK );

	while ( n-- > 0 && numVjoys < MAX_VJOYS ) {
		int dev = SDL_JoystickAttachVirtual( SDL_JOYSTICK_TYPE_GAMECONTROLLER,
			SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0 );
		if ( dev < 0 ) {
			Com_Printf( "in_vjoy_add: %s\n", SDL_GetError() );
			return;
		}
		vjoy[numVjoys] = SDL_JoystickOpen( dev );
		Com_Printf( "Virtual controller %d attached (device %d)\n", numVjoys, dev );
		numVjoys++;
	}
}

static void IN_VJoyButton_f( void ) {
	int i = atoi( Cmd_Argv( 1 ) );

	if ( Cmd_Argc() < 4 || i < 0 || i >= numVjoys || !vjoy[i] ) {
		Com_Printf( "usage: in_vjoy_button <controller> <SDL button> <0|1>\n" );
		return;
	}
	SDL_JoystickSetVirtualButton( vjoy[i], atoi( Cmd_Argv( 2 ) ), atoi( Cmd_Argv( 3 ) ) );
}

static void IN_VJoyAxis_f( void ) {
	int i = atoi( Cmd_Argv( 1 ) );

	if ( Cmd_Argc() < 4 || i < 0 || i >= numVjoys || !vjoy[i] ) {
		Com_Printf( "usage: in_vjoy_axis <controller> <SDL axis> <-32768..32767>\n" );
		return;
	}
	SDL_JoystickSetVirtualAxis( vjoy[i], atoi( Cmd_Argv( 2 ) ), atoi( Cmd_Argv( 3 ) ) );
}

// in_vjoy_remove <controller>: unplug a virtual controller (in_vjoy_add plugs a new one in)
static void IN_VJoyRemove_f( void ) {
	int i = atoi( Cmd_Argv( 1 ) ), d;
	SDL_JoystickID id;

	if ( Cmd_Argc() < 2 || i < 0 || i >= numVjoys || !vjoy[i] ) {
		Com_Printf( "usage: in_vjoy_remove <controller>\n" );
		return;
	}
	id = SDL_JoystickInstanceID( vjoy[i] );
	SDL_JoystickClose( vjoy[i] );
	vjoy[i] = NULL;
	for ( d = 0; d < SDL_NumJoysticks(); d++ ) {
		if ( SDL_JoystickGetDeviceInstanceID( d ) == id ) {
			SDL_JoystickDetachVirtual( d );
			Com_Printf( "Virtual controller %d detached\n", i );
			return;
		}
	}
}
#endif

/*
===============
Warpzone: on-screen touch controls (Android)

In a match on a touchscreen with no controller, the screen is a controller of its own: a virtual
game controller (so the player's pad binds apply, START drops in, the menus see one more pad)
plus drag-to-look as that player's mouse. Left side: a floating move stick. Right side: buttons,
and dragging anywhere else (or on FIRE) turns the view. In the menus touch stays the mouse.
in_touch 0 off, 1 on a touchscreen (default on Android), 2 always (tests: in_touch_sim).
===============
*/
#if SDL_VERSION_ATLEAST( 2, 0, 14 )
#define TOUCH_FINGERS 10

typedef enum { TB_BUTTON, TB_AXIS } touchKind_t;

typedef struct {
	const char *image;
	touchKind_t kind;
	int id;				// SDL_GameControllerButton or SDL_GameControllerAxis
	float x, y, r;		// centre in units from the left/top (>= 0) or right/bottom (< 0), radius
	qhandle_t shader;
	int fingers;		// how many fingers hold it
	qboolean fresh;		// pressed since the last frame: a quick tap is let go one frame later
	qboolean release;	// that late release
} touchButton_t;

static touchButton_t touchButtons[] = {
	{ "gfx/wz/touch_fire",   TB_AXIS,   SDL_CONTROLLER_AXIS_TRIGGERRIGHT,   -2.0f, -3.2f, 1.0f },
	{ "gfx/wz/touch_jump",   TB_BUTTON, SDL_CONTROLLER_BUTTON_A,            -1.0f, -1.3f, 0.75f },
	{ "gfx/wz/touch_crouch", TB_BUTTON, SDL_CONTROLLER_BUTTON_B,            -2.8f, -0.9f, 0.6f },
	{ "gfx/wz/touch_next",   TB_BUTTON, SDL_CONTROLLER_BUTTON_Y,            -3.6f, -2.5f, 0.55f },
	{ "gfx/wz/touch_prev",   TB_BUTTON, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, -4.3f, -1.1f, 0.5f },
	{ "gfx/wz/touch_zoom",   TB_AXIS,   SDL_CONTROLLER_AXIS_TRIGGERLEFT,    -0.9f, -4.9f, 0.5f },
	{ "gfx/wz/touch_use",    TB_BUTTON, SDL_CONTROLLER_BUTTON_X,            -2.4f, -5.0f, 0.5f },
	{ "gfx/wz/touch_menu",   TB_BUTTON, SDL_CONTROLLER_BUTTON_START,         0.7f,  0.7f, 0.45f },
	{ "gfx/wz/touch_scores", TB_BUTTON, SDL_CONTROLLER_BUTTON_BACK,          1.8f,  0.7f, 0.45f },
};

typedef enum { TF_NONE, TF_STICK, TF_LOOK, TF_BUTTON, TF_DEAD } touchFingerUse_t;

typedef struct {
	SDL_FingerID id;
	touchFingerUse_t use;
	int button;			// TF_BUTTON
	float x, y;			// pixels
} touchFinger_t;

static cvar_t *in_touch, *in_touchAlpha, *in_touchSize, *in_touchLook;
static SDL_Joystick *touchJoy;
static touchFinger_t touchFinger[TOUCH_FINGERS];
static qboolean touchStickOn;
static float touchStickX, touchStickY, touchKnobX, touchKnobY;	// pixels
static float touchLookRestX, touchLookRestY;
static qhandle_t touchRingShader, touchKnobShader;
static qboolean touchWasActive;

static float IN_TouchUnit( void ) {
	int w = cls.glconfig.vidWidth, h = cls.glconfig.vidHeight;
	float s = in_touchSize ? Com_Clamp( 0.5f, 2.0f, in_touchSize->value ) : 1.0f;

	return ( w < h ? w : h ) / 7.0f * s;
}

static void IN_TouchButtonPos( const touchButton_t *b, float *x, float *y, float *r ) {
	float u = IN_TouchUnit();

	*x = b->x >= 0 ? b->x * u : cls.glconfig.vidWidth + b->x * u;
	*y = b->y >= 0 ? b->y * u : cls.glconfig.vidHeight + b->y * u;
	*r = b->r * u;
}

static void IN_TouchStickHome( float *x, float *y ) {
	float u = IN_TouchUnit();

	*x = 2.0f * u;
	*y = cls.glconfig.vidHeight - 2.0f * u;
}

// local player the touch controller plays, -1 before it has one
static int IN_TouchPlayer( void ) {
	SDL_JoystickID id;
	int i;

	if ( !touchJoy || !in_autoJoyIdInit ) {
		return -1;
	}
	id = SDL_JoystickInstanceID( touchJoy );
	for ( i = 0; i < CL_MAX_SPLITVIEW; i++ ) {
		if ( in_autoJoyId[i] == id ) {
			return i;
		}
	}
	return -1;
}

// controllers other than the touch one (and the test pads)
static int IN_TouchRealPads( void ) {
	int n = SDL_NumJoysticks() - numVjoys - ( touchJoy ? 1 : 0 );

	return n > 0 ? n : 0;
}

// the overlay is up: in a match, not in a menu, on a touchscreen, and the screen is (or would be) a pad
static qboolean IN_TouchActive( void ) {
	if ( !in_touch || !in_touch->integer || clc.state != CA_ACTIVE || ( Mouse_GetState( 0 ) & MOUSE_CGAME ) ) {
		return qfalse;
	}
	if ( in_touch->integer < 2 && SDL_GetNumTouchDevices() <= 0 ) {
		return qfalse;
	}
	return touchJoy != NULL || IN_TouchRealPads() == 0;
}

static void IN_TouchApplyButton( touchButton_t *tb ) {
	if ( !touchJoy ) {
		return;
	}
	if ( tb->kind == TB_AXIS ) {
		SDL_JoystickSetVirtualAxis( touchJoy, tb->id, tb->fingers ? 32767 : 0 );
	} else {
		SDL_JoystickSetVirtualButton( touchJoy, tb->id, tb->fingers ? 1 : 0 );
	}
}

static void IN_TouchSetButton( int b, qboolean down ) {
	touchButton_t *tb = &touchButtons[b];

	tb->fingers += down ? 1 : -1;
	if ( tb->fingers < 0 ) {
		tb->fingers = 0;
	}
	if ( down ) {
		tb->fresh = qtrue;
		tb->release = qfalse;
	} else if ( !tb->fingers && tb->fresh ) {
		// the controller is read once a frame: keep a quick tap down until it has been seen
		tb->release = qtrue;
		return;
	}
	IN_TouchApplyButton( tb );
}

static void IN_TouchSetStick( void ) {
	float r = IN_TouchUnit() * 1.2f, dx = 0, dy = 0, len;

	if ( touchStickOn ) {
		dx = touchKnobX - touchStickX;
		dy = touchKnobY - touchStickY;
		len = sqrt( dx * dx + dy * dy );
		if ( len > r ) {
			dx *= r / len;
			dy *= r / len;
		}
		touchKnobX = touchStickX + dx;
		touchKnobY = touchStickY + dy;
	}
	if ( touchJoy ) {
		SDL_JoystickSetVirtualAxis( touchJoy, SDL_CONTROLLER_AXIS_LEFTX, (Sint16)( 32767 * dx / r ) );
		SDL_JoystickSetVirtualAxis( touchJoy, SDL_CONTROLLER_AXIS_LEFTY, (Sint16)( 32767 * dy / r ) );
	}
}

static void IN_TouchReleaseAll( void ) {
	int i;

	for ( i = 0; i < TOUCH_FINGERS; i++ ) {
		if ( touchFinger[i].use != TF_NONE ) {
			touchFinger[i].use = TF_DEAD;	// ignored until lifted
		}
	}
	for ( i = 0; i < ARRAY_LEN( touchButtons ); i++ ) {
		touchButtons[i].fingers = 0;
		touchButtons[i].fresh = touchButtons[i].release = qfalse;
		IN_TouchApplyButton( &touchButtons[i] );
	}
	touchStickOn = qfalse;
	IN_TouchSetStick();
}

static void IN_TouchAttach( void ) {
	SDL_VirtualJoystickDesc desc;
	int dev;

	if ( touchJoy ) {
		return;
	}
	SDL_InitSubSystem( SDL_INIT_JOYSTICK );
	Com_Memset( &desc, 0, sizeof( desc ) );
	desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
	desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
	desc.naxes = SDL_CONTROLLER_AXIS_MAX;
	desc.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
	desc.name = "Touchscreen";
	dev = SDL_JoystickAttachVirtualEx( &desc );
	if ( dev < 0 ) {
		Com_Printf( "Touch controls: %s\n", SDL_GetError() );
		return;
	}
	touchJoy = SDL_JoystickOpen( dev );
	Com_Printf( "Touch controls on.\n" );
}

static touchFinger_t *IN_TouchFinger( SDL_FingerID id, qboolean add ) {
	int i;

	for ( i = 0; i < TOUCH_FINGERS; i++ ) {
		if ( touchFinger[i].use != TF_NONE && touchFinger[i].id == id ) {
			return &touchFinger[i];
		}
	}
	if ( !add ) {
		return NULL;
	}
	for ( i = 0; i < TOUCH_FINGERS; i++ ) {
		if ( touchFinger[i].use == TF_NONE ) {
			touchFinger[i].id = id;
			return &touchFinger[i];
		}
	}
	return NULL;
}

static void IN_TouchLook( float dx, float dy ) {
	float s = 1600.0f / ( cls.glconfig.vidWidth > 0 ? cls.glconfig.vidWidth : 1600 ) * in_touchLook->value;
	int p = IN_TouchPlayer(), ix, iy;

	touchLookRestX += dx * s;
	touchLookRestY += dy * s;
	ix = (int)touchLookRestX;
	iy = (int)touchLookRestY;
	touchLookRestX -= ix;
	touchLookRestY -= iy;
	if ( ix || iy ) {
		Com_QueueEvent( in_eventTime, SE_MOUSE + ( p < 0 ? 0 : p ), ix, iy, 0, NULL );
	}
}

// type: SDL_FINGERDOWN / MOTION / UP; x, y in pixels
static void IN_TouchFingerEvent( int type, SDL_FingerID id, float x, float y ) {
	touchFinger_t *f = IN_TouchFinger( id, type == SDL_FINGERDOWN );
	int i;


	if ( !f ) {
		return;
	}

	if ( type == SDL_FINGERDOWN ) {
		float u = IN_TouchUnit();

		f->x = x;
		f->y = y;
		f->use = TF_LOOK;
		for ( i = 0; i < ARRAY_LEN( touchButtons ); i++ ) {
			float bx, by, br;

			IN_TouchButtonPos( &touchButtons[i], &bx, &by, &br );
			br *= 1.15f;
			if ( ( x - bx ) * ( x - bx ) + ( y - by ) * ( y - by ) <= br * br ) {
				f->use = TF_BUTTON;
				f->button = i;
				IN_TouchSetButton( i, qtrue );
				return;
			}
		}
		if ( x < cls.glconfig.vidWidth * 0.45f && y > 1.4f * u && !touchStickOn ) {
			f->use = TF_STICK;
			touchStickOn = qtrue;
			touchStickX = touchKnobX = x;
			touchStickY = touchKnobY = y;
			IN_TouchSetStick();
		}
		return;
	}

	if ( type == SDL_FINGERMOTION ) {
		float dx = x - f->x, dy = y - f->y;

		f->x = x;
		f->y = y;
		if ( f->use == TF_STICK ) {
			touchKnobX = x;
			touchKnobY = y;
			IN_TouchSetStick();
		} else if ( f->use == TF_LOOK || ( f->use == TF_BUTTON && touchButtons[f->button].id == SDL_CONTROLLER_AXIS_TRIGGERRIGHT
				&& touchButtons[f->button].kind == TB_AXIS ) ) {
			IN_TouchLook( dx, dy );
		}
		return;
	}

	// up
	if ( f->use == TF_STICK ) {
		touchStickOn = qfalse;
		IN_TouchSetStick();
	} else if ( f->use == TF_BUTTON ) {
		IN_TouchSetButton( f->button, qfalse );
	}
	f->use = TF_NONE;
}

static qboolean IN_TouchOwnsFingers( void ) {
	int i;

	for ( i = 0; i < TOUCH_FINGERS; i++ ) {
		if ( touchFinger[i].use != TF_NONE ) {
			return qtrue;
		}
	}
	return qfalse;
}

static void IN_TouchCheckActive( void ) {
	qboolean active = IN_TouchActive();

	if ( active != touchWasActive ) {
		if ( !active ) {
			IN_TouchReleaseAll();
		} else {
			// plugged in when the controls appear, so it has a player before the first touch
			IN_TouchAttach();
		}
		touchWasActive = active;
	}
}

/*
===============
IN_TouchEvent

Finger events, and the mouse events SDL makes from them; qtrue when the touch controls took it.
===============
*/
static qboolean IN_TouchEvent( const SDL_Event *e ) {
	static SDL_FingerID menuFinger;
	static qboolean menuFingerDown;
	qboolean active, menuTouch;

	IN_TouchCheckActive();
	active = touchWasActive;
	// a finger in the menus points and clicks where it touches (the mouse is relative there)
	menuTouch = in_touch && in_touch->integer;

	switch ( e->type ) {
	case SDL_FINGERDOWN:
	case SDL_FINGERMOTION:
	case SDL_FINGERUP:
		if ( menuFingerDown && e->tfinger.fingerId == menuFinger ) {
			if ( !active ) {
				IN_SetUIMousePosition( 0, e->tfinger.x * cls.glconfig.vidWidth, e->tfinger.y * cls.glconfig.vidHeight );
			}
			if ( e->type == SDL_FINGERUP ) {	// always, also when a match started meanwhile
				Com_QueueEvent( in_eventTime, SE_KEY, K_MOUSE1, qfalse, 0, NULL );
				menuFingerDown = qfalse;
			}
			return qtrue;
		}
		if ( !active && IN_TouchFinger( e->tfinger.fingerId, qfalse ) ) {
			// a finger from before a menu opened: forget it when lifted
			if ( e->type == SDL_FINGERUP ) {
				IN_TouchFinger( e->tfinger.fingerId, qfalse )->use = TF_NONE;
			}
			return qtrue;
		}
		if ( !active ) {
			if ( !menuTouch ) {
				return qfalse;
			}
			if ( e->type == SDL_FINGERDOWN && !menuFingerDown ) {
				menuFinger = e->tfinger.fingerId;
				menuFingerDown = qtrue;
				IN_SetUIMousePosition( 0, e->tfinger.x * cls.glconfig.vidWidth, e->tfinger.y * cls.glconfig.vidHeight );
				Com_QueueEvent( in_eventTime, SE_KEY, K_MOUSE1, qtrue, 0, NULL );
			}
			return qtrue;
		}
		IN_TouchFingerEvent( e->type, e->tfinger.fingerId, e->tfinger.x * cls.glconfig.vidWidth,
			e->tfinger.y * cls.glconfig.vidHeight );
		return qtrue;
	case SDL_MOUSEMOTION:
		return e->motion.which == SDL_TOUCH_MOUSEID && ( menuTouch || active || IN_TouchOwnsFingers() );
	case SDL_MOUSEBUTTONDOWN:
	case SDL_MOUSEBUTTONUP:
		return e->button.which == SDL_TOUCH_MOUSEID && ( menuTouch || active || IN_TouchOwnsFingers() );
	default:
		return qfalse;
	}
}

// in_touch_sim <finger> <down|move|up> <x 0..1> <y 0..1>: a finger for tests without a touchscreen
static void IN_TouchSim_f( void ) {
	const char *t = Cmd_Argv( 2 );
	SDL_Event e;

	if ( Cmd_Argc() < 5 ) {
		Com_Printf( "usage: in_touch_sim <finger> <down|move|up> <x 0..1> <y 0..1>\n" );
		return;
	}
	Com_Memset( &e, 0, sizeof( e ) );
	e.type = !Q_stricmp( t, "down" ) ? SDL_FINGERDOWN : !Q_stricmp( t, "up" ) ? SDL_FINGERUP : SDL_FINGERMOTION;
	e.tfinger.fingerId = 1000 + atoi( Cmd_Argv( 1 ) );
	e.tfinger.x = atof( Cmd_Argv( 3 ) );
	e.tfinger.y = atof( Cmd_Argv( 4 ) );
	SDL_PushEvent( &e );
}

static void IN_TouchInit( void ) {
#ifdef __ANDROID__
	in_touch = Cvar_Get( "in_touch", "1", CVAR_ARCHIVE );
#else
	in_touch = Cvar_Get( "in_touch", "0", CVAR_ARCHIVE );
#endif
	in_touchAlpha = Cvar_Get( "in_touchAlpha", "0.6", CVAR_ARCHIVE );
	in_touchSize = Cvar_Get( "in_touchSize", "1", CVAR_ARCHIVE );
	in_touchLook = Cvar_Get( "in_touchLook", "1", CVAR_ARCHIVE );
	Cmd_AddCommand( "in_touch_sim", IN_TouchSim_f );
}

// the images; looked up every frame drawn (a hash lookup), the handles change when a map loads
static void IN_TouchRegister( void ) {
	int i;

	const char *lang = Cvar_VariableString( "wz_lang" );

	for ( i = 0; i < ARRAY_LEN( touchButtons ); i++ ) {
		// labelled buttons come in the player's language: gfx/wz/<lang>/touch_*.png
		touchButtons[i].shader = 0;
		if ( lang[0] && Q_stricmp( lang, "en" ) ) {
			touchButtons[i].shader = re.RegisterShaderNoMip( va( "gfx/wz/%s/%s", lang, touchButtons[i].image + 7 ) );
		}
		if ( !touchButtons[i].shader ) {
			touchButtons[i].shader = re.RegisterShaderNoMip( touchButtons[i].image );
		}
	}
	touchRingShader = re.RegisterShaderNoMip( "gfx/wz/touch_ring" );
	touchKnobShader = re.RegisterShaderNoMip( "gfx/wz/touch_knob" );
}

// every frame: menus opening or the match ending let go of everything
static void IN_TouchUpdate( void ) {
	int i;

	// called after IN_JoyMove: what was pressed has been seen now
	for ( i = 0; i < ARRAY_LEN( touchButtons ); i++ ) {
		touchButtons[i].fresh = qfalse;
		if ( touchButtons[i].release ) {
			touchButtons[i].release = qfalse;
			IN_TouchApplyButton( &touchButtons[i] );
		}
	}

	IN_TouchCheckActive();
}

/*
===============
IN_TouchDraw

Called by the client after the game view and HUD are drawn.
===============
*/
void IN_TouchDraw( void ) {
	float a, u, x, y, r;
	vec4_t c;
	int i;

	if ( !touchWasActive || !in_touchAlpha ) {
		return;
	}
	IN_TouchRegister();
	a = Com_Clamp( 0.1f, 1.0f, in_touchAlpha->value );
	u = IN_TouchUnit();

	for ( i = 0; i < ARRAY_LEN( touchButtons ); i++ ) {
		IN_TouchButtonPos( &touchButtons[i], &x, &y, &r );
		c[0] = c[1] = c[2] = 1; c[3] = touchButtons[i].fingers ? 1.0f : a;
		re.SetColor( c );
		if ( touchButtons[i].fingers ) {
			r *= 1.1f;
		}
		re.DrawStretchPic( x - r, y - r, 2 * r, 2 * r, 0, 0, 1, 1, touchButtons[i].shader );
	}

	if ( touchStickOn ) {
		x = touchStickX;
		y = touchStickY;
	} else {
		IN_TouchStickHome( &x, &y );
	}
	r = 1.3f * u;
	c[0] = c[1] = c[2] = 1; c[3] = touchStickOn ? 1.0f : a;
	re.SetColor( c );
	re.DrawStretchPic( x - r, y - r, 2 * r, 2 * r, 0, 0, 1, 1, touchRingShader );
	if ( touchStickOn ) {
		x = touchKnobX;
		y = touchKnobY;
	}
	r = 0.55f * u;
	re.DrawStretchPic( x - r, y - r, 2 * r, 2 * r, 0, 0, 1, 1, touchKnobShader );
	re.SetColor( NULL );
}
#else
static qboolean IN_TouchEvent( const SDL_Event *e ) { return qfalse; }
static void IN_TouchInit( void ) { }
static void IN_TouchUpdate( void ) { }
void IN_TouchDraw( void ) { }
#endif

/*
===============
IN_Init
===============
*/
void IN_Init( void *windowData )
{
	int appState;
	int i;

	if( !SDL_WasInit( SDL_INIT_VIDEO ) )
	{
		Com_Error( ERR_FATAL, "IN_Init called before SDL_Init( SDL_INIT_VIDEO )" );
		return;
	}

	SDL_window = (SDL_Window *)windowData;

	Com_DPrintf( "\n------- Input Initialization -------\n" );

	in_keyboardDebug = Cvar_Get( "in_keyboardDebug", "0", CVAR_ARCHIVE );
	in_utf8 = Cvar_Get( "in_utf8", "1", CVAR_ARCHIVE );

	// mouse variables
	in_mouse = Cvar_Get( "in_mouse", "1", CVAR_ARCHIVE );
	in_nograb = Cvar_Get( "in_nograb", "0", CVAR_ARCHIVE );

	in_joystickAuto = Cvar_Get( "in_joystickAuto", "1", CVAR_ARCHIVE );
	// Warpzone: Android reports the accelerometer as a joystick, which would take player 1
	SDL_SetHint( SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0" );
#if SDL_VERSION_ATLEAST( 2, 0, 14 )
	Cmd_AddCommand( "in_vjoy_add", IN_VJoyAdd_f );
	Cmd_AddCommand( "in_vjoy_button", IN_VJoyButton_f );
	Cmd_AddCommand( "in_vjoy_axis", IN_VJoyAxis_f );
	Cmd_AddCommand( "in_vjoy_remove", IN_VJoyRemove_f );
#endif
	IN_TouchInit( );
	Cmd_AddCommand( "in_padseat", IN_PadSeat_f );
	Cmd_AddCommand( "in_padforget", IN_PadForget_f );
	Cvar_Get( "in_numControllers", "0", CVAR_ROM );
	Cvar_Get( "in_padLost", "", CVAR_ROM );
	Cvar_Get( "in_padPlayers", "0", CVAR_ROM );

	for (i = 0; i < CL_MAX_SPLITVIEW; i++) {
		in_joystick[i] = Cvar_Get( Com_LocalPlayerCvarName(i, "in_joystick"), "0", CVAR_ARCHIVE|CVAR_LATCH );
		in_joystickThreshold[i] = Cvar_Get( Com_LocalPlayerCvarName(i, "in_joystickThreshold"), "0.15", CVAR_ARCHIVE );
		Cvar_CheckRange(in_joystickThreshold[i], 0, 0.9f, qfalse);
	}

	SDL_EventState( SDL_DROPFILE, SDL_ENABLE );

#ifndef __ANDROID__
	// on Android this opens the on-screen keyboard over the game
	SDL_StartTextInput( );
#endif

	mouseAvailable = ( in_mouse->value != 0 );
	IN_DeactivateMouse( Cvar_VariableIntegerValue( "r_fullscreen" ) != 0, qtrue );

	appState = SDL_GetWindowFlags( SDL_window );
	Cvar_SetValue( "com_unfocused",	!( appState & SDL_WINDOW_INPUT_FOCUS ) );
	Cvar_SetValue( "com_minimized", appState & SDL_WINDOW_MINIMIZED );

	IN_InitJoystick( );
	Com_DPrintf( "------------------------------------\n" );
}

/*
===============
IN_Shutdown
===============
*/
void IN_Shutdown( void )
{
	SDL_StopTextInput( );

	IN_DeactivateMouse( Cvar_VariableIntegerValue( "r_fullscreen" ) != 0, qtrue );
	mouseAvailable = qfalse;

	IN_ShutdownJoystick( );

	SDL_window = NULL;
}

/*
===============
IN_Restart
===============
*/
void IN_Restart( void )
{
	IN_ShutdownJoystick( );
	IN_Init( SDL_window );
}

/*
===============
IN_WzPlayerDevice

Warpzone: the device a local player uses, as Warpzone names it
("pad:<SDL GUID>#<instance>", or "keyboard" for player 1 without a controller).
===============
*/
void IN_WzPlayerDevice( int localPlayerNum, char *buf, int size ) {
	char guid[64], other[64];
	int i, instance = 0;

	buf[0] = '\0';
	if ( localPlayerNum < 0 || localPlayerNum >= CL_MAX_SPLITVIEW || !stick[localPlayerNum] ) {
		if ( localPlayerNum == 0 ) {
			Q_strncpyz( buf, "keyboard", size );
		}
		return;
	}
	SDL_JoystickGetGUIDString( SDL_JoystickGetGUID( stick[localPlayerNum] ), guid, sizeof( guid ) );
	for ( i = 0; i < localPlayerNum; i++ ) {
		if ( !stick[i] ) {
			continue;
		}
		SDL_JoystickGetGUIDString( SDL_JoystickGetGUID( stick[i] ), other, sizeof( other ) );
		if ( !strcmp( guid, other ) ) {
			instance++;
		}
	}
	Com_sprintf( buf, size, "pad:%s#%d", guid, instance );
}
