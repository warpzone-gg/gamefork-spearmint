/*
===========================================================================
Warpzone online play for Spearmint (GPLv3 or later, like Spearmint).

The engine's own UDP protocol is tunnelled through a Warpzone room
(libwarpzone: rooms, NAT traversal, relay fallback, encrypted peer channels).
A Warpzone peer is a netadr_t of type NA_WARPZONE ("wz:<peer>"), so the
client and server code work unchanged:

  host  : a normal listen server (any number of local split screen players);
          `wz_host` opens a room, guests' packets arrive from wz:<peer>.
  guest : `wz_join <code | room | invite link>`; once the path to the host
          works the client runs `connect wz:<host>` with all its local players.

Warpzone datagrams carry at most WZ_MAX_DATAGRAM bytes, Quake packets up to
1400 (out-of-band connect packets more), so every packet is cut into pieces
with a 4 byte header [id lo, id hi, index, count] and put together again on
the other side; a packet with a lost piece is lost, as with plain UDP.
===========================================================================
*/

#include "q_shared.h"
#include "qcommon.h"

#if defined( USE_WARPZONE ) && !defined( DEDICATED )

#include "warpzone.h"
#include <stdlib.h>

#define WZ_GAME_ID		"quake-iii-arena"
#ifndef WZ_VERSION
#define WZ_VERSION		"dev"
#endif

#define WZ_CHANNEL		0
#define WZ_HEADER		4
#define WZ_CHUNK		( WZ_MAX_DATAGRAM - WZ_HEADER )
#define WZ_MAX_PIECES	( ( MAX_MSGLEN * 2 ) / WZ_CHUNK + 1 )
#define WZ_SLOTS		64		// pieces being put together (all peers)

typedef struct wzPacket_s {
	struct wzPacket_s	*next;
	wz_peer				peer;
	int					length;
	byte				data[1];
} wzPacket_t;

typedef struct {
	qboolean	used;
	wz_peer		peer;
	int			id;
	int			count;
	int			have;			// pieces received
	int			length;			// bytes so far
	int			lastLength;		// size of the last piece (-1: not yet)
	int			time;
	byte		got[WZ_MAX_PIECES];
	byte		data[WZ_MAX_PIECES * WZ_CHUNK];
} wzSlot_t;

static wz_client	*wz;
static char			wzClientAcct[64];	// the account the client runs as ("" = primary): friends are its
static int WZ_AcctIndex( const char *id );
static qboolean		wzInRoom;
static qboolean		wzHosting;
static qboolean		wzSpectating;		// in the room only to watch (wz_watch, the launcher's Watch)
static qboolean		wzConnected;	// guest: connect sent
static qboolean		wzHostKnown;
static wz_peer		wzHostPeer;
static int			wzNextId;
static int			wzServerDownTime;
static int			wzHostRequested;
static char			wzLastMap[MAX_QPATH];
static wzSlot_t		*wzSlots;
static wzPacket_t	*wzQueueHead, *wzQueueTail;

static cvar_t		*wz_room;
static cvar_t		*wz_code;
static cvar_t		*wz_invite;
static cvar_t		*wz_autohost;
static cvar_t		*wz_visibility;
static cvar_t		*wz_maxPlayers;
static cvar_t		*wz_debug;
static cvar_t		*wz_state;

#define WZ_LIST_MAX		8

#define WZ_MAX_MODS		64
#define WZ_RESULT_CHANNEL	1
#define WZ_STAND_MAX	12
#define WZ_MAX_ACCTPEERS	64

static char			wzModPath[WZ_MAX_MODS][MAX_OSPATH];
static char			wzModName[WZ_MAX_MODS][64];
static int			wzNumMods;
static char			wzModHash[128];		// hash of the loaded set ("" = stock)
static qboolean		wzModsRead;
static qboolean		wzModSyncing;		// guest: waiting for the room's mods
static qboolean		wzConnectPending;	// guest: the host is there, connect after the sync
static wz_peer		wzPendingPeer;
static char			wzActiveHash[128];	// the launcher's active set

static int64_t		wzOwnAccount = -1;
static char			wzMatchId[128];		// ranked match being played
static char			wzMatchQueue[32];
static qboolean		wzMatchStarted;		// host: the ranked map was started
static qboolean		wzQueued;
static int			wzMatchEndTime;		// host: when to end the ranked match after the results
static char			wzReported[128];	// match id already reported

static cvar_t		*wz_mods;
static qboolean		wzLoggedIn;
static wz_peer		wzAcctPeer[WZ_MAX_ACCTPEERS];
static int64_t		wzAcctPeerId[WZ_MAX_ACCTPEERS];
static int			wzNumAcctPeers;
static qboolean		wzModRestart;		// restart the file system with the new mod set next frame
static char			wzQueuePending[32];

static void WZ_NameLocalPlayers( void );
static void WZ_RoomWho( int n, const char *obj, const char *id );
static void WZ_FriendsPublish( void );
static int			wzNumRoomWho;
static void WZ_SyncFrame( void );
static cvar_t *WZ_SeatCvar( int seat );
static void WZ_SettingsFrame( qboolean force );
static void WZ_ReplayFrame( void );
static void WZ_ReplayFinish( void );
static void WZ_ReplayInit( void );

#define T( key, english )	NET_WZ_T( key, english )

static int			wzArgc;
static char			**wzArgv;

/*
====================
JSON helpers: the library hands out small JSON objects, we need a few strings.
====================
*/
static qboolean WZ_JsonString( const char *json, const char *key, char *out, int outSize ) {
	char		pattern[64];
	const char	*p;
	int			n = 0;

	out[0] = '\0';
	if ( !json ) {
		return qfalse;
	}
	Com_sprintf( pattern, sizeof( pattern ), "\"%s\":", key );
	p = strstr( json, pattern );
	if ( !p ) {
		return qfalse;
	}
	p += strlen( pattern );
	while ( *p == ' ' ) {
		p++;
	}
	if ( *p != '"' ) {
		return qfalse;
	}
	p++;
	while ( *p && *p != '"' && n < outSize - 1 ) {
		if ( *p == '\\' && p[1] ) {
			p++;
		}
		out[n++] = *p++;
	}
	out[n] = '\0';
	return qtrue;
}

static int WZ_JsonInt( const char *json, const char *key, int def ) {
	char		pattern[64];
	const char	*p;

	if ( !json ) {
		return def;
	}
	Com_sprintf( pattern, sizeof( pattern ), "\"%s\":", key );
	p = strstr( json, pattern );
	if ( !p ) {
		return def;
	}
	return atoi( p + strlen( pattern ) );
}

static void WZ_JsonEscape( char *out, int outSize, const char *s ) {
	int n = strlen( out );

	for ( ; *s && n < outSize - 3; s++ ) {
		if ( *s == '"' || *s == '\\' ) {
			out[n++] = '\\';
		}
		if ( (unsigned char)*s < 32 ) {
			continue;
		}
		out[n++] = *s;
	}
	out[n] = '\0';
}

/*
====================
Addresses
====================
*/
void NET_WZ_PeerToAdr( unsigned int peer, netadr_t *a ) {
	Com_Memset( a, 0, sizeof( *a ) );
	a->type = NA_WARPZONE;
	Com_Memcpy( a->ip, &peer, 4 );
}

static wz_peer WZ_AdrToPeer( netadr_t a ) {
	wz_peer peer;
	Com_Memcpy( &peer, a.ip, 4 );
	return peer;
}

/*
====================
Client
====================
*/
static qboolean WZ_Start( void ) {
	wz_config cfg;

	if ( wz ) {
		return qtrue;
	}
	Com_Memset( &cfg, 0, sizeof( cfg ) );
	cfg.abi = WZ_ABI_VERSION;
	cfg.server = NULL;
	cfg.game = WZ_GAME_ID;
	cfg.game_version = WZ_VERSION;
	cfg.home = NULL;
	cfg.auto_join_matches = 1;
	{
		// seat 1's account is this machine's voice in the room (registered ones only)
		const char *own = WZ_SeatCvar( 1 )->string;
		int idx = WZ_AcctIndex( own );

		if ( own[0] && strcmp( own, "primary" ) && idx >= 0 && strchr( Cvar_VariableString( va( "wz_acctFlags%d", idx ) ), 'r' ) ) {
			wz = wz_create_as( &cfg, own );
			if ( wz ) {
				Q_strncpyz( wzClientAcct, own, sizeof( wzClientAcct ) );
			}
		}
	}
	if ( !wz ) {
		wz = wz_create( &cfg );
	}
	if ( !wz ) {
		Com_Printf( S_COLOR_YELLOW "Warpzone: %s\n", wz_last_error() );
		return qfalse;
	}
	{
		// spectators connect to the host as engine clients (their players are made spectators)
		const uint8_t ch = WZ_CHANNEL;
		wz_accept_spectator_data( wz, &ch, 1 );
	}
	if ( !wzSlots ) {
		wzSlots = calloc( WZ_SLOTS, sizeof( wzSlot_t ) );
	}
	Com_Printf( "Warpzone %s: online play ready\n", wz_version() );
	return qtrue;
}

static void WZ_State( const char *text ) {
	Cvar_Set( "wz_state", text );
}

/*
====================
WZ_RoomList

[RoomInfo, ...] -> wz_roomid<n> / wz_roomtext<n> for the ONLINE menu
====================
*/
static void WZ_RoomList( const char *json ) {
	char		obj[4096], id[128], name[128], map[64], version[32], server[128], text[256], data[64], lock[128];
	const char	*ours;
	const char	*p = json, *start = NULL;
	int			depth = 0, n = 0, len, i;
	qboolean	inString = qfalse;

	for ( ; p && *p && n < WZ_LIST_MAX; p++ ) {
		if ( inString ) {
			if ( *p == '\\' && p[1] ) {
				p++;
			} else if ( *p == '"' ) {
				inString = qfalse;
			}
			continue;
		}
		if ( *p == '"' ) {
			inString = qtrue;
		} else if ( *p == '{' ) {
			if ( depth == 1 ) {
				start = p;
			}
			depth++;
		} else if ( *p == '}' ) {
			depth--;
			if ( depth == 1 && start ) {
				len = p - start + 1;
				if ( len >= (int)sizeof( obj ) ) {
					len = sizeof( obj ) - 1;
				}
				Com_Memcpy( obj, start, len );
				obj[len] = '\0';
				start = NULL;
				WZ_JsonString( obj, "id", id, sizeof( id ) );
				WZ_JsonString( obj, "name", name, sizeof( name ) );
				WZ_JsonString( obj, "map", map, sizeof( map ) );
				WZ_JsonString( obj, "game_version", version, sizeof( version ) );
				WZ_JsonString( obj, "server", server, sizeof( server ) );
				if ( !id[0] ) {
					continue;
				}
				WZ_JsonString( obj, "data", data, sizeof( data ) );
				WZ_JsonString( obj, "lockfile", lock, sizeof( lock ) );
				ours = Cvar_VariableString( "fs_game" );
				if ( !*ours ) {
					ours = Cvar_VariableString( "com_basegame" );
				}
				Com_sprintf( text, sizeof( text ), "%s%s%s  %i/%i  %s%s%s%s%s", name,
					server[0] ? " @ " : "", server, WZ_JsonInt( obj, "players", 0 ),
					WZ_JsonInt( obj, "max_players", 0 ), map,
					Q_stricmp( version, WZ_VERSION ) ? "  v" : "", Q_stricmp( version, WZ_VERSION ) ? version : "",
					data[0] && Q_stricmp( data, ours ) ? ( !Q_stricmp( data, "baseq3" ) ? T( "q3-room-q3data", "  (Quake III data)" ) : T( "q3-room-oadata", "  (OpenArena data)" ) ) : "",
					lock[0] ? T( "q3-room-mods", "  (mods)" ) : "" );
				WZ_JsonString( obj, "visibility", data, sizeof( data ) );
				if ( !Q_stricmp( data, "friends" ) ) {
					Q_strcat( text, sizeof( text ), T( "q3-room-friends", "  (friends)" ) );
				}
				WZ_RoomWho( n, obj, id );
				n++;
				WZ_JsonString( obj, "spectators", data, sizeof( data ) );
				Cvar_Set( va( "wz_roomwatch%i", n ), data[0] && Q_stricmp( data, "nobody" ) ? "1" : "0" );
				Cvar_Set( va( "wz_roomid%i", n ), id );
				Cvar_Set( va( "wz_roomtext%i", n ), text );
			}
		} else if ( *p == '[' ) {
			if ( depth == 0 ) {
				depth = 1;
			} else {
				depth++;
			}
		} else if ( *p == ']' ) {
			depth--;
		}
	}
	for ( i = n + 1; i <= WZ_LIST_MAX; i++ ) {
		Cvar_Set( va( "wz_roomid%i", i ), "" );
		Cvar_Set( va( "wz_roomtext%i", i ), "" );
		Cvar_Set( va( "wz_roomwatch%i", i ), "0" );
	}
	Cvar_Set( "wz_rooms", va( "%i", n ) );
	wzNumRoomWho = n;
	WZ_FriendsPublish();
}

static void WZ_ResetRoom( void ) {
	wzInRoom = qfalse;
	wzHosting = qfalse;
	wzConnected = qfalse;
	wzHostKnown = qfalse;
	wzHostRequested = 0;
	wzLastMap[0] = '\0';
	wzMatchId[0] = '\0';
	wzMatchStarted = qfalse;
	wzMatchEndTime = 0;
	wzConnectPending = qfalse;
	wzSpectating = qfalse;
	Cvar_Set( "wz_watching", "0" );
	Cvar_Set( "wz_match", "" );
	Cvar_Set( "wz_room", "" );
	Cvar_Set( "wz_code", "" );
	Cvar_Set( "wz_invite", "" );
	WZ_State( wz_autohost && wz_autohost->integer ? T( "q3-state-start-match", "Start a match: the online room opens with it" ) : "" );
}

/*
====================
Sending: cut into pieces
====================
*/
void NET_WZ_Send( int length, const void *data, netadr_t to ) {
	byte		buf[WZ_MAX_DATAGRAM];
	const byte	*src = data;
	int			count, i, len;
	wz_peer		peer;

	if ( !wz || length <= 0 ) {
		return;
	}
	count = ( length + WZ_CHUNK - 1 ) / WZ_CHUNK;
	if ( count > 255 || count > WZ_MAX_PIECES ) {
		Com_DPrintf( "Warpzone: packet of %i bytes too large\n", length );
		return;
	}
	peer = WZ_AdrToPeer( to );
	wzNextId = ( wzNextId + 1 ) & 0xffff;
	for ( i = 0; i < count; i++ ) {
		len = length - i * WZ_CHUNK;
		if ( len > WZ_CHUNK ) {
			len = WZ_CHUNK;
		}
		buf[0] = wzNextId & 0xff;
		buf[1] = ( wzNextId >> 8 ) & 0xff;
		buf[2] = i;
		buf[3] = count;
		Com_Memcpy( buf + WZ_HEADER, src + i * WZ_CHUNK, len );
		wz_send( wz, peer, WZ_CHANNEL, buf, len + WZ_HEADER, 0 );
	}
}

/*
====================
Receiving: put pieces together
====================
*/
static void WZ_Queue( wz_peer peer, const byte *data, int length ) {
	wzPacket_t *p;

	if ( length <= 0 || length > MAX_MSGLEN ) {
		return;
	}
	p = malloc( sizeof( *p ) + length );
	if ( !p ) {
		return;
	}
	p->next = NULL;
	p->peer = peer;
	p->length = length;
	Com_Memcpy( p->data, data, length );
	if ( wzQueueTail ) {
		wzQueueTail->next = p;
	} else {
		wzQueueHead = p;
	}
	wzQueueTail = p;
}

static void WZ_Receive( wz_peer peer, const byte *data, int len ) {
	int			id, index, count, i, oldest;
	wzSlot_t	*s, *free = NULL;

	if ( len < WZ_HEADER ) {
		return;
	}
	id = data[0] | ( data[1] << 8 );
	index = data[2];
	count = data[3];
	data += WZ_HEADER;
	len -= WZ_HEADER;
	if ( count < 1 || index >= count || count > WZ_MAX_PIECES || len > WZ_CHUNK ) {
		return;
	}
	if ( count == 1 ) {
		WZ_Queue( peer, data, len );
		return;
	}
	// find the slot of this packet, else a free one, else the oldest
	oldest = -1;
	for ( i = 0; i < WZ_SLOTS; i++ ) {
		s = &wzSlots[i];
		if ( s->used && s->peer == peer && s->id == id ) {
			break;
		}
		if ( !s->used && !free ) {
			free = s;
		}
		if ( s->used && ( oldest < 0 || s->time < wzSlots[oldest].time ) ) {
			oldest = i;
		}
	}
	if ( i == WZ_SLOTS ) {
		s = free ? free : &wzSlots[oldest];
		s->used = qtrue;
		s->peer = peer;
		s->id = id;
		s->count = count;
		s->have = 0;
		s->length = 0;
		s->lastLength = -1;
		Com_Memset( s->got, 0, sizeof( s->got ) );
	} else {
		s = &wzSlots[i];
	}
	s->time = Sys_Milliseconds();
	if ( s->count != count || s->got[index] ) {
		return;
	}
	if ( index < count - 1 && len != WZ_CHUNK ) {
		s->used = qfalse;		// broken
		return;
	}
	s->got[index] = 1;
	s->have++;
	Com_Memcpy( s->data + index * WZ_CHUNK, data, len );
	if ( index == count - 1 ) {
		s->lastLength = len;
	}
	if ( s->have == count ) {
		WZ_Queue( peer, s->data, ( count - 1 ) * WZ_CHUNK + s->lastLength );
		s->used = qfalse;
	}
}

qboolean NET_WZ_GetPacket( netadr_t *from, msg_t *msg ) {
	wzPacket_t *p = wzQueueHead;

	if ( !p ) {
		return qfalse;
	}
	wzQueueHead = p->next;
	if ( !wzQueueHead ) {
		wzQueueTail = NULL;
	}
	if ( p->length > msg->maxsize ) {
		free( p );
		return qfalse;
	}
	NET_WZ_PeerToAdr( p->peer, from );
	Com_Memcpy( msg->data, p->data, p->length );
	msg->cursize = p->length;
	msg->readcount = 0;
	msg->bit = 0;
	free( p );
	return qtrue;
}

/*
====================
Hosting
====================
*/
static void WZ_Metadata( char *out, int outSize ) {
	char		map[MAX_QPATH];
	const char	*data;

	Q_strncpyz( map, Cvar_VariableString( "mapname" ), sizeof( map ) );
	data = Cvar_VariableString( "fs_game" );
	if ( !*data ) {
		data = Cvar_VariableString( "com_basegame" );
	}
	Q_strncpyz( out, "{\"map\":\"", outSize );
	WZ_JsonEscape( out, outSize, map );
	Q_strcat( out, outSize, "\",\"data\":\"" );
	WZ_JsonEscape( out, outSize, data );
	Q_strcat( out, outSize, "\",\"mode\":\"" );
	WZ_JsonEscape( out, outSize, Cvar_VariableString( "g_gametype" ) );
	Q_strcat( out, outSize, "\"}" );
}

/*
Who may watch the room: the launcher's choice (WARPZONE_HOST_OPTIONS), else
wz_spectators; "auto" = everyone in public rooms, friends in the others (they
need no code to watch).
*/
static const char *WZ_SpectatorsFor( void ) {
	static char	who[32];
	const char	*env = getenv( "WARPZONE_HOST_OPTIONS" );

	if ( env && WZ_JsonString( env, "spectators", who, sizeof( who ) ) && who[0] ) {
		return who;
	}
	Q_strncpyz( who, Cvar_VariableString( "wz_spectators" ), sizeof( who ) );
	if ( !Q_stricmp( who, "everyone" ) || !Q_stricmp( who, "friends" ) || !Q_stricmp( who, "nobody" ) ) {
		return who;
	}
	return !Q_stricmp( wz_visibility->string, "public" ) ? "everyone" : "friends";
}

qboolean NET_WZ_IsSpectator( netadr_t a ) {
	return wz && wzHosting && a.type == NA_WARPZONE && wz_is_spectator( wz, WZ_AdrToPeer( a ) ) == 1;
}

static void WZ_Host( void ) {
	char opts[1024], meta[512];

	if ( !WZ_Start() ) {
		return;
	}
	if ( wzInRoom ) {
		Com_Printf( "Warpzone: already in a room (%s); wz_leave first\n", wz_room->string );
		return;
	}
	if ( !com_sv_running->integer ) {
		Com_Printf( "Warpzone: start a match first, then the room opens for it\n" );
		WZ_State( T( "q3-state-start-match", "Start a match: the online room opens with it" ) );
		Cvar_Set( "wz_autohost", "1" );
		return;
	}
	WZ_Metadata( meta, sizeof( meta ) );
	Com_sprintf( opts, sizeof( opts ),
		"{\"max_players\":%i,\"visibility\":\"%s\",\"entry\":\"open\",\"preset\":\"ffa\",\"spectators\":\"%s\",\"spectator_delay_s\":0,\"metadata\":%s%s%s%s}",
		wz_maxPlayers->integer, wz_visibility->string, WZ_SpectatorsFor(), meta,
		wzModHash[0] ? ",\"lockfile\":\"" : "", wzModHash, wzModHash[0] ? "\"" : "" );
	WZ_NameLocalPlayers();
	wz_host( wz, opts );
	wzHostRequested = Sys_Milliseconds();
	Q_strncpyz( wzLastMap, Cvar_VariableString( "mapname" ), sizeof( wzLastMap ) );
	Com_Printf( "Warpzone: opening a room...\n" );
	WZ_State( T( "q3-state-opening", "Opening the online room..." ) );
}

static void WZ_Host_f( void ) {
	Cvar_Set( "wz_autohost", "1" );
	WZ_Host();
}

/*
====================
Joining
====================
*/
static void WZ_Join_f( void ) {
	char		arg[512], room[256], *hash, *p;
	int			i;

	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "usage: wz_join <code | room id | warpzone://join/... invite link>\n" );
		return;
	}
	if ( !WZ_Start() ) {
		return;
	}
	if ( wzInRoom ) {
		wz_leave( wz );
		WZ_ResetRoom();
	}
	WZ_NameLocalPlayers();
	Q_strncpyz( arg, Cmd_Args(), sizeof( arg ) );
	if ( !Q_stricmpn( arg, "warpzone://join/", 16 ) ) {
		Q_strncpyz( room, arg + 16, sizeof( room ) );
		hash = strchr( room, '#' );
		if ( hash ) {
			*hash++ = '\0';
		}
		wz_join( wz, room, NULL, hash );
	} else {
		// codes are 6 letters/digits; room ids are longer
		for ( p = arg, i = 0; *p && *p != ' '; p++ ) {
			i++;
		}
		*p = '\0';
		if ( i == 6 ) {
			wz_join_code( wz, arg );
		} else {
			wz_join( wz, arg, NULL, NULL );
		}
	}
	Com_Printf( "Warpzone: joining %s...\n", arg );
	WZ_State( va( T( "q3-state-joining", "Joining %s..." ), arg ) );
}

/*
wz_watch <code | room id>: watch a running match as a spectator (no seat; ATTACK
follows the next player).
*/
static void WZ_Watch_f( void ) {
	char	arg[256];

	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "usage: wz_watch <code | room id>\n" );
		return;
	}
	if ( !WZ_Start() ) {
		return;
	}
	if ( wzInRoom ) {
		wz_leave( wz );
		if ( CL_ServerIsWarpzone() ) {
			Cbuf_ExecuteText( EXEC_APPEND, "disconnect\n" );
		}
		WZ_ResetRoom();
	}
	Q_strncpyz( arg, Cmd_Argv( 1 ), sizeof( arg ) );
	if ( strlen( arg ) == 6 ) {
		wz_join_code_spectator( wz, arg );
	} else {
		wz_join_spectator( wz, arg, NULL, NULL );
	}
	Com_Printf( "Warpzone: watching %s...\n", arg );
	WZ_State( va( T( "q3-state-watching", "Watching %s..." ), arg ) );
}

static void WZ_Leave_f( void ) {
	if ( !wz || !wzInRoom ) {
		Com_Printf( "Warpzone: not in a room\n" );
		Cvar_Set( "wz_autohost", "0" );
		return;
	}
	Cvar_Set( "wz_autohost", "0" );
	wz_leave( wz );
	if ( !wzHosting && CL_ServerIsWarpzone() ) {
		Cbuf_ExecuteText( EXEC_APPEND, "disconnect\n" );
	}
	WZ_ResetRoom();
	Com_Printf( "Warpzone: left the room\n" );
}

static void WZ_Rooms_f( void ) {
	if ( !WZ_Start() ) {
		return;
	}
	wz_list_rooms( wz, 0 );
	Com_Printf( "Warpzone: asking for the room list...\n" );
}

static void WZ_Register_f( void ) {
	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "usage: wz_register <name>  (3-16 letters, digits, _ or -)\n" );
		return;
	}
	if ( !WZ_Start() ) {
		return;
	}
	wz_register( wz, Cmd_Argv( 1 ) );
}

static void WZ_Status_f( void ) {
	char name[64];

	if ( !wz ) {
		Com_Printf( "Warpzone: not started\n" );
		return;
	}
	wz_username( wz, name, sizeof( name ) );
	Com_Printf( "Warpzone %s, player %s\n", wz_version(), name[0] ? name : "(no name yet)" );
	if ( !wzInRoom ) {
		Com_Printf( "not in a room\n" );
		return;
	}
	Com_Printf( "%s room %s code %s\n", wzHosting ? "hosting" : "guest in", wz_room->string, wz_code->string );
	if ( wzHostKnown ) {
		wz_peer_name( wz, wzHostPeer, name, sizeof( name ) );
		Com_Printf( "host %s (wz:%u): %i ms%s\n", name, wzHostPeer, wz_peer_rtt_ms( wz, wzHostPeer ),
			wz_peer_relayed( wz, wzHostPeer ) == 1 ? ", relayed" : "" );
	}
}

/*
====================
Mods (docs/mods.md) and ranked play (docs/ladder.md)

Mods: the launcher's Mods tab keeps the active set of this game in
<data>/mods/quake-iii-arena/active.lock.json; each mod is a pk3 (a zip of
maps/, models/, textures/ ...) in <data>/mods/<game>/<name>/<version>/.
files.c puts them on top of the search path in load order. A host's room
carries the set's hash; a guest joining a room with another set syncs it
(wz_sync_mods), restarts the file system with the room's paths and only then
connects. `+set wz_mods 0` starts without mods.

Ranked: `wz_ranked duel|ffa` queues (one player per machine, the seat 1
account), the server makes a room; its strongest player hosts and starts the
match, the others connect. At the intermission the game runs
`wz_matchend <gametype> <player>:<score> ...`; the host maps players to
accounts, reports the placements and sends them to every guest, which
reports the same. Everybody's frags also go to the "frags" leaderboard after
every online match. `wz_standings <queue>` / `wz_board frags` fill
wz_standTitle / wz_stand<n> for the STANDINGS menu.
====================
*/

static const char *WZ_DataDir( void ) {
	static char	dir[MAX_OSPATH];
	const char	*e = getenv( "WARPZONE_HOME" );

	if ( e && *e ) {
		Q_strncpyz( dir, e, sizeof( dir ) );
		return dir;
	}
#ifdef _WIN32
	e = getenv( "APPDATA" );
	Com_sprintf( dir, sizeof( dir ), "%s\\warpzone", e ? e : "." );
#else
	e = getenv( "XDG_DATA_HOME" );
	if ( e && *e ) {
		Com_sprintf( dir, sizeof( dir ), "%s/warpzone", e );
	} else {
		e = getenv( "HOME" );
		Com_sprintf( dir, sizeof( dir ), "%s/.local/share/warpzone", e ? e : "." );
	}
#endif
	return dir;
}

/*
WZ_JsonArray: the next element of a JSON array as text (strings without their
quotes). *p points into the array (at '[' or after a previous element).
*/
static qboolean WZ_JsonArrayNext( const char **pp, char *out, int outSize ) {
	const char	*p = *pp, *start;
	int			depth = 0, len;
	qboolean	inString = qfalse;

	if ( !p ) {
		return qfalse;
	}
	while ( *p == '[' || *p == ',' || *p == ' ' || *p == '\n' || *p == '\r' || *p == '\t' ) {
		p++;
	}
	if ( !*p || *p == ']' ) {
		return qfalse;
	}
	start = p;
	for ( ; *p; p++ ) {
		if ( inString ) {
			if ( *p == '\\' && p[1] ) {
				p++;
			} else if ( *p == '"' ) {
				inString = qfalse;
				if ( depth == 0 ) {
					p++;
					break;
				}
			}
			continue;
		}
		if ( *p == '"' ) {
			inString = qtrue;
		} else if ( *p == '{' || *p == '[' ) {
			depth++;
		} else if ( *p == '}' || *p == ']' ) {
			if ( depth == 0 ) {
				break;
			}
			if ( --depth == 0 ) {
				p++;
				break;
			}
		} else if ( *p == ',' && depth == 0 ) {
			break;
		}
	}
	len = p - start;
	if ( *start == '"' && len >= 2 ) {
		start++;
		len -= 2;
	}
	if ( len >= outSize ) {
		len = outSize - 1;
	}
	Com_Memcpy( out, start, len );
	out[len] = '\0';
	// unescape \\ and \/ in strings (paths)
	{
		char *r = out, *w = out;
		for ( ; *r; r++ ) {
			if ( *r == '\\' && ( r[1] == '\\' || r[1] == '/' || r[1] == '"' ) ) {
				r++;
			}
			*w++ = *r;
		}
		*w = '\0';
	}
	*pp = p;
	return qtrue;
}

static const char *WZ_JsonFind( const char *json, const char *key ) {
	char		pattern[64];
	const char	*p;

	if ( !json ) {
		return NULL;
	}
	Com_sprintf( pattern, sizeof( pattern ), "\"%s\":", key );
	p = strstr( json, pattern );
	if ( !p ) {
		return NULL;
	}
	p += strlen( pattern );
	while ( *p == ' ' ) {
		p++;
	}
	return p;
}

static char *WZ_ReadFile( const char *path ) {
	FILE	*f = Sys_FOpen( path, "rb" );
	long	len;
	char	*buf;

	if ( !f ) {
		return NULL;
	}
	fseek( f, 0, SEEK_END );
	len = ftell( f );
	fseek( f, 0, SEEK_SET );
	if ( len <= 0 || len > 1024 * 1024 ) {
		fclose( f );
		return NULL;
	}
	buf = malloc( len + 1 );
	if ( fread( buf, 1, len, f ) != (size_t)len ) {
		len = 0;
	}
	buf[len] = '\0';
	fclose( f );
	return buf;
}

// the archive of an installed mod version: the file in its folder that is not ours
static qboolean WZ_ModArchive( const char *name, const char *version, char *out, int outSize ) {
	char	dir[MAX_OSPATH];
	char	**files;
	int		n, i;
	qboolean found = qfalse;

	Com_sprintf( dir, sizeof( dir ), "%s%c" "mods%c" WZ_GAME_ID "%c%s%c%s", WZ_DataDir(), PATH_SEP, PATH_SEP, PATH_SEP,
		name, PATH_SEP, version );
	files = Sys_ListFiles( dir, NULL, NULL, &n, qfalse );
	for ( i = 0; i < n && !found; i++ ) {
		if ( files[i][0] == '.' || !Q_stricmp( files[i], "warpzone-installed.json" ) || !Q_stricmp( files[i], "files" ) ) {
			continue;
		}
		Com_sprintf( out, outSize, "%s%c%s", dir, PATH_SEP, files[i] );
		found = qtrue;
	}
	Sys_FreeFileList( files );
	return found;
}

// active.lock.json -> wzModPath/Name in load order
static void WZ_ReadActiveMods( void ) {
	char		path[MAX_OSPATH], name[64], obj[1024], oname[64], version[64];
	char		*json;
	const char	*order, *mods;

	wzModsRead = qtrue;
	wzNumMods = 0;
	wzModHash[0] = wzActiveHash[0] = '\0';
	wz_mods = Cvar_Get( "wz_mods", "1", 0 );
	Cvar_SetDescription( wz_mods, "Load the Warpzone mods chosen in the launcher (0: start without mods)" );
	if ( !wz_mods->integer ) {
		return;
	}
	Com_sprintf( path, sizeof( path ), "%s%cmods%c" WZ_GAME_ID "%cactive.lock.json", WZ_DataDir(), PATH_SEP, PATH_SEP, PATH_SEP );
	json = WZ_ReadFile( path );
	if ( !json ) {
		return;
	}
	order = WZ_JsonFind( json, "order" );
	while ( order && wzNumMods < WZ_MAX_MODS && WZ_JsonArrayNext( &order, name, sizeof( name ) ) ) {
		version[0] = '\0';
		mods = WZ_JsonFind( json, "mods" );
		while ( mods && WZ_JsonArrayNext( &mods, obj, sizeof( obj ) ) ) {
			if ( WZ_JsonString( obj, "name", oname, sizeof( oname ) ) && !strcmp( oname, name ) ) {
				WZ_JsonString( obj, "version", version, sizeof( version ) );
				break;
			}
		}
		if ( !version[0] || !WZ_ModArchive( name, version, wzModPath[wzNumMods], sizeof( wzModPath[0] ) ) ) {
			Com_Printf( S_COLOR_YELLOW "Warpzone mod %s %s is not installed: open the Mods tab in the launcher\n", name, version );
			continue;
		}
		Com_sprintf( wzModName[wzNumMods], sizeof( wzModName[0] ), "%s-%s", name, version );
		wzNumMods++;
	}
	// mods with no files stay unnamed: no hash, the room stays stock
	if ( wzNumMods ) {
		WZ_JsonString( json, "hash", wzActiveHash, sizeof( wzActiveHash ) );
		Q_strncpyz( wzModHash, wzActiveHash, sizeof( wzModHash ) );
	}
	free( json );
}

int NET_WZ_NumModPaks( void ) {
	if ( !wzModsRead ) {
		WZ_ReadActiveMods();
	}
	Cvar_Set( "wz_modCount", va( "%i", wzNumMods ) );
	return wzNumMods;
}

const char *NET_WZ_ModPak( int i, const char **name ) {
	if ( i < 0 || i >= wzNumMods ) {
		return NULL;
	}
	*name = wzModName[i];
	return wzModPath[i];
}

static void WZ_ModList_f( void ) {
	int i;

	Com_Printf( "%i Warpzone mod%s%s%s\n", wzNumMods, wzNumMods == 1 ? "" : "s",
		wzModHash[0] ? ", set " : "", wzModHash );
	for ( i = 0; i < wzNumMods; i++ ) {
		Com_Printf( "  %s  %s\n", wzModName[i], wzModPath[i] );
	}
}

/*
Guest: the room runs the mod set `hash` ("" = none). qtrue when it has to be
synced first (connect waits for WZ_EVENT_MODS_SYNCED and the restart).
*/
static qboolean WZ_RoomMods( const char *hash ) {
	if ( !Q_stricmp( hash, wzModHash ) ) {
		return qfalse;
	}
	if ( !hash[0] ) {
		Com_Printf( "Warpzone: the room plays without mods, unloading ours\n" );
		wzNumMods = 0;
		wzModHash[0] = '\0';
		wzModRestart = qtrue;
		wzModSyncing = qtrue;
		return qtrue;
	}
	Com_Printf( "Warpzone: the room plays with mods, getting them...\n" );
	WZ_State( T( "q3-state-mods", "Getting the room's mods..." ) );
	wzModSyncing = qtrue;
	wz_sync_mods( wz, hash );
	return qtrue;
}

static void WZ_ModsSynced( const char *json ) {
	char		path[MAX_OSPATH], obj[1024], name[64], version[64];
	const char	*paths, *mods;
	int			n = 0;

	paths = WZ_JsonFind( json, "paths" );
	while ( paths && n < WZ_MAX_MODS && WZ_JsonArrayNext( &paths, path, sizeof( path ) ) ) {
		Q_strncpyz( wzModPath[n], path, sizeof( wzModPath[0] ) );
		Q_strncpyz( wzModName[n], COM_SkipPath( path ), sizeof( wzModName[0] ) );
		n++;
	}
	// names from the lockfile, in its load order (the paths come in that order)
	{
		const char *order = WZ_JsonFind( json, "order" );
		int i = 0;

		while ( order && i < n && WZ_JsonArrayNext( &order, name, sizeof( name ) ) ) {
			version[0] = '\0';
			mods = WZ_JsonFind( json, "mods" );
			while ( mods && WZ_JsonArrayNext( &mods, obj, sizeof( obj ) ) ) {
				WZ_JsonString( obj, "name", path, sizeof( path ) );
				if ( !strcmp( path, name ) ) {
					WZ_JsonString( obj, "version", version, sizeof( version ) );
					break;
				}
			}
			Com_sprintf( wzModName[i], sizeof( wzModName[0] ), "%s%s%s", name, version[0] ? "-" : "", version );
			i++;
		}
	}
	wzNumMods = n;
	{
		const char *lock = WZ_JsonFind( json, "lockfile" );
		WZ_JsonString( lock, "hash", wzModHash, sizeof( wzModHash ) );
	}
	Com_Printf( "Warpzone: %i mod%s ready\n", n, n == 1 ? "" : "s" );
	wzModRestart = qtrue;
}

static void WZ_ModRestart_f( void ) {
	Com_GameRestart( qfalse );
	wzModSyncing = qfalse;
	if ( wzConnectPending && wzInRoom ) {
		wzConnectPending = qfalse;
		wzConnected = qtrue;
		Cbuf_ExecuteText( EXEC_NOW, va( "connect wz:%u", wzPendingPeer ) );
	}
}

/*
====================
Ranked
====================
*/
static void WZ_RankedQueue( const char *queue ) {
	char name[64];

	if ( !wz_username( wz, name, sizeof( name ) ) ) {
		if ( !wzLoggedIn ) {
			// not logged in yet: queue once WZ_EVENT_LOGGED_IN is there
			Q_strncpyz( wzQueuePending, queue, sizeof( wzQueuePending ) );
			WZ_State( T( "q3-state-connecting", "Connecting to Warpzone..." ) );
			return;
		}
		Com_Printf( "Warpzone: ranked play needs a player name: pick one in the Warpzone launcher\n" );
		WZ_State( T( "q3-state-ranked-name", "Ranked play needs a Warpzone player name (pick one in the launcher)" ) );
		return;
	}
	if ( wzInRoom ) {
		Com_Printf( "Warpzone: leave the online room first\n" );
		WZ_State( T( "q3-state-leave-first", "Leave the online room first" ) );
		return;
	}
	wzQueuePending[0] = '\0';
	Q_strncpyz( wzMatchQueue, queue, sizeof( wzMatchQueue ) );
	wz_queue( wz, queue, wzModHash[0] ? wzModHash : NULL );
	wzQueued = qtrue;
	Cvar_Set( "wz_queued", queue );
	WZ_State( !Q_stricmp( queue, "duel" ) ? T( "q3-state-looking-duel", "Looking for a duel..." ) : T( "q3-state-looking-ffa", "Looking for a free-for-all match..." ) );
	Com_Printf( "Warpzone: in the %s queue\n", queue );
}

static void WZ_Ranked_f( void ) {
	if ( !WZ_Start() ) {
		WZ_State( T( "q3-unreachable", "Warpzone is not reachable" ) );
		return;
	}
	WZ_RankedQueue( Cmd_Argc() > 1 ? Cmd_Argv( 1 ) : "duel" );
}

static void WZ_Unranked_f( void ) {
	wzQueuePending[0] = '\0';
	if ( wz && wzQueued ) {
		wz_leave_queue( wz );
	}
	wzQueued = qfalse;
	Cvar_Set( "wz_queued", "" );
	WZ_State( "" );
}

// host: start the map of a ranked match (no bots, the queue's rules)
static void WZ_RankedStart( void ) {
	const char	*data = Cvar_VariableString( "fs_game" );
	const char	*map;
	qboolean	duel = !Q_stricmp( wzMatchQueue, "duel" );
	static const char *q3duel[] = { "q3tourney2", "q3tourney4", "q3dm6" };
	static const char *q3ffa[] = { "q3dm17", "q3dm6", "q3dm7" };
	static const char *oaduel[] = { "oa_dm1", "oa_ctf4ish", "oa_dm4" };
	static const char *oaffa[] = { "oa_dm4", "oa_dm1", "oa_ctf4ish" };
	int			r = rand() % 3;

	if ( !*data ) {
		data = Cvar_VariableString( "com_basegame" );
	}
	if ( !Q_stricmp( data, "baseq3" ) ) {
		map = duel ? q3duel[r] : q3ffa[r];
	} else {
		map = duel ? oaduel[r] : oaffa[r];
	}
	if ( Cvar_VariableString( "wz_rankedMap" )[0] ) {
		map = Cvar_VariableString( "wz_rankedMap" );
	}
	wzMatchStarted = qtrue;
	WZ_State( T( "q3-state-ranked-start", "Ranked match: starting the map..." ) );
	// directly, not through the command buffer: a running cfg's `wait` must not hold it up
	Cvar_Set( "g_gametype", duel ? "1" : "0" );
	Cvar_Set( "fraglimit", duel ? "10" : "20" );
	Cvar_Set( "timelimit", va( "%i", Cvar_VariableIntegerValue( "wz_rankedTime" ) > 0 ? Cvar_VariableIntegerValue( "wz_rankedTime" ) : 10 ) );
	Cvar_Set( "bot_minplayers", "0" );
	Cvar_Set( "sv_maxclients", "8" );
	Cvar_Set( "g_doWarmup", "1" );
	Cvar_Set( "g_warmup", "10" );
	Cbuf_ExecuteText( EXEC_NOW, va( "map %s", map ) );
}

// "R <placements json>\n<account>:<score> ..." from the host (or ourselves)
static void WZ_Results( const char *msg ) {
	const char	*scores = strchr( msg, '\n' );
	char		placements[1024];
	int			len;

	if ( strncmp( msg, "R ", 2 ) || !scores ) {
		return;
	}
	len = scores - ( msg + 2 );
	if ( len >= (int)sizeof( placements ) ) {
		return;
	}
	Com_Memcpy( placements, msg + 2, len );
	placements[len] = '\0';
	if ( wzMatchId[0] && Q_stricmp( wzReported, wzMatchId ) ) {
		Q_strncpyz( wzReported, wzMatchId, sizeof( wzReported ) );
		wz_report_match( wz, wzMatchId, placements );
		Com_Printf( "Warpzone: ranked result reported %s\n", placements );
		WZ_State( T( "q3-state-ranked-reported", "Ranked match over: result reported" ) );
	}
	// our own frags to the leaderboard
	if ( wzOwnAccount >= 0 ) {
		const char *p = scores + 1;
		while ( *p ) {
			int acct = atoi( p );
			const char *c = strchr( p, ':' );
			if ( !c ) {
				break;
			}
			if ( acct == wzOwnAccount ) {
				int frags = atoi( c + 1 );
				if ( frags > 0 ) {
					wz_submit_score( wz, "frags", frags, wzModHash[0] ? wzModHash : NULL, NULL );
				}
				break;
			}
			p = strchr( c, ' ' );
			if ( !p ) {
				break;
			}
			p++;
		}
	}
}

// account of a room member: the library's, else what WZ_EVENT_PEER_JOINED said
static int64_t WZ_PeerAccount( wz_peer peer ) {
	int64_t	acct = wz_peer_account( wz, peer );
	int		i;

	for ( i = 0; acct < 0 && i < wzNumAcctPeers; i++ ) {
		if ( wzAcctPeer[i] == peer ) {
			acct = wzAcctPeerId[i];
		}
	}
	return acct;
}

/*
wz_matchend <gametype> <player>:<score> ...  (the game module, at the intermission, best first)
*/
static void WZ_MatchEnd_f( void ) {
	char		placements[1024], scores[1024], msg[2200];
	int			i, n, lastScore = 0, groups = 0;
	int64_t		acct, seen[MAX_CLIENTS];
	int			numSeen = 0, j;
	netadr_t	adr;
	qboolean	first;

	if ( !wz || !wzInRoom || !wzHosting ) {
		return;
	}
	Q_strncpyz( placements, "{\"placements\":[", sizeof( placements ) );
	scores[0] = '\0';
	n = Cmd_Argc();
	for ( i = 2; i < n; i++ ) {
		const char	*arg = Cmd_Argv( i );
		const char	*c = strchr( arg, ':' );
		int			pn = atoi( arg ), score = c ? atoi( c + 1 ) : 0;

		if ( !SV_WarpzonePlayer( pn, &adr, &first ) ) {
			continue;
		}
		if ( adr.type == NA_LOOPBACK ) {
			acct = wzOwnAccount;
		} else if ( adr.type == NA_WARPZONE ) {
			acct = WZ_PeerAccount( WZ_AdrToPeer( adr ) );
		} else {
			acct = -1;
		}
		if ( acct < 0 ) {
			Com_Printf( S_COLOR_YELLOW "Warpzone: player %i (%s) has no account\n", pn, NET_AdrToString( adr ) );
			continue;
		}
		// one result per machine (its account): its best player, the list is sorted
		for ( j = 0; j < numSeen && seen[j] != acct; j++ ) {
		}
		if ( j < numSeen ) {
			continue;
		}
		seen[numSeen++] = acct;
		if ( groups && score == lastScore ) {
			Q_strcat( placements, sizeof( placements ), va( ",%i", (int)acct ) );
		} else {
			Q_strcat( placements, sizeof( placements ), va( "%s[%i", groups ? "],": "", (int)acct ) );
			groups++;
		}
		lastScore = score;
		Q_strcat( scores, sizeof( scores ), va( "%s%i:%i", scores[0] ? " " : "", (int)acct, score ) );
	}
	Q_strcat( placements, sizeof( placements ), groups ? "]]}" : "]}" );
	Com_sprintf( msg, sizeof( msg ), "R %s\n%s", placements, scores );
	if ( wz_debug->integer ) {
		Com_Printf( "Warpzone match end: %s\n", msg );
	}
	if ( strlen( msg ) < WZ_MAX_DATAGRAM ) {
		wz_broadcast( wz, WZ_RESULT_CHANNEL, msg, strlen( msg ), 1 );
	}
	if ( wzMatchId[0] && numSeen < 2 ) {
		Com_Printf( "Warpzone: fewer than two players at the end, the ranked match is not reported\n" );
		wzMatchEndTime = Sys_Milliseconds() + 10000;
		return;
	}
	WZ_Results( msg );
	if ( wzMatchId[0] ) {
		wzMatchEndTime = Sys_Milliseconds() + 10000;	// show the scores, then back to the menu
	}
}

/*
====================
Standings: wz_standings <queue> [season], wz_board <board> [season]
====================
*/
static void WZ_StandLines( const char *title, const char *json, const char *listKey, const char *valueKey ) {
	const char	*p = WZ_JsonFind( json, listKey );
	char		obj[1024], user[64];
	int			n = 0, i;

	Cvar_Set( "wz_standTitle", title );
	while ( p && *p == '[' && n < WZ_STAND_MAX && WZ_JsonArrayNext( &p, obj, sizeof( obj ) ) ) {
		WZ_JsonString( obj, "username", user, sizeof( user ) );
		if ( !user[0] ) {
			WZ_JsonString( obj, "name", user, sizeof( user ) );
		}
		n++;
		if ( !Q_stricmp( valueKey, "rating" ) ) {
			Cvar_Set( va( "wz_stand%i", n ), va( T( "q3-stand-rating", "%2i. %-16s %5i  %i games, %i wins" ), WZ_JsonInt( obj, "rank", n ), user,
				WZ_JsonInt( obj, "rating", 0 ), WZ_JsonInt( obj, "games", 0 ), WZ_JsonInt( obj, "wins", 0 ) ) );
		} else {
			Cvar_Set( va( "wz_stand%i", n ), va( T( "q3-stand-frags", "%2i. %-16s %5i frags" ), WZ_JsonInt( obj, "rank", n ), user,
				WZ_JsonInt( obj, valueKey, 0 ) ) );
		}
	}
	for ( i = n + 1; i <= WZ_STAND_MAX; i++ ) {
		Cvar_Set( va( "wz_stand%i", i ), "" );
	}
	if ( !n ) {
		int placing = WZ_JsonInt( json, "placing", 0 );
		Cvar_Set( "wz_stand1", placing > 0 ? va( "Nobody ranked yet: %i player%s still placing", placing, placing == 1 ? "" : "s" )
			: "Nobody yet: be the first!" );
		Cvar_Set( "wz_stand2", placing > 0 ? "(a player is ranked after 5 matches in a season)" : "" );
	}
	Cvar_Set( "wz_standCount", va( "%i", n ) );
}

static void WZ_Standings_f( void ) {
	if ( !WZ_Start() ) {
		Cvar_Set( "wz_standTitle", T( "q3-unreachable", "Warpzone is not reachable" ) );
		return;
	}
	Cvar_Set( "wz_standTitle", T( "q3-loading", "Loading..." ) );
	wz_request_standings( wz, Cmd_Argc() > 1 ? Cmd_Argv( 1 ) : "duel", Cmd_Argc() > 2 ? Cmd_Argv( 2 ) : NULL );
}

static void WZ_Board_f( void ) {
	if ( !WZ_Start() ) {
		Cvar_Set( "wz_standTitle", T( "q3-unreachable", "Warpzone is not reachable" ) );
		return;
	}
	Cvar_Set( "wz_standTitle", T( "q3-loading", "Loading..." ) );
	wz_request_board( wz, Cmd_Argc() > 1 ? Cmd_Argv( 1 ) : "frags", wzModHash[0] ? wzModHash : "stock",
		Cmd_Argc() > 2 ? Cmd_Argv( 2 ) : "all" );
}

/*
====================
wz_at <seconds> <command>: run a command that many seconds from now, past the
command buffer (headless tests: a cfg's `wait` holds up everything appended
behind it, including the game's own map_restart after the warmup)
====================
*/
#define WZ_AT_MAX	32
static int	wzAtTime[WZ_AT_MAX];
static char	wzAtCmd[WZ_AT_MAX][256];

static void WZ_At_f( void ) {
	int i;

	if ( Cmd_Argc() < 3 ) {
		Com_Printf( "usage: wz_at <seconds> <command>\n" );
		return;
	}
	for ( i = 0; i < WZ_AT_MAX && wzAtTime[i]; i++ ) {
	}
	if ( i == WZ_AT_MAX ) {
		return;
	}
	wzAtTime[i] = Sys_Milliseconds() + (int)( atof( Cmd_Argv( 1 ) ) * 1000 );
	if ( !wzAtTime[i] ) {
		wzAtTime[i] = 1;
	}
	Q_strncpyz( wzAtCmd[i], Cmd_ArgsFrom( 2 ), sizeof( wzAtCmd[i] ) );
}

static void WZ_AtFrame( void ) {
	int i, now = Sys_Milliseconds();

	for ( i = 0; i < WZ_AT_MAX; i++ ) {
		if ( wzAtTime[i] && now >= wzAtTime[i] ) {
			wzAtTime[i] = 0;
			Cmd_ExecuteString( wzAtCmd[i] );
		}
	}
}

/*
====================
Languages (docs/kit.md "Languages")

Our own UI text comes from Fluent catalogs in <basepath>/i18n/<lang>.ftl, loaded into
libwarpzone's i18n next to the kit's own "wz-" keys. The language is the launcher's
(settings.json "language"), then the system's, then English; `wz_language` (archived,
"auto") picks another. wz_lang (ROM) is the one shown; the UI re-reads its text when
it changes. A translation whose printf conversions differ from the English text is
not used (it would crash va()).
====================
*/
static cvar_t	*wz_language;
static qboolean	wzI18nReady;

static qboolean WZ_FormatsMatch( const char *a, const char *b ) {
	for ( ;; ) {
		while ( *a && *a != '%' ) {
			a++;
		}
		while ( *b && *b != '%' ) {
			b++;
		}
		if ( !*a || !*b ) {
			return !*a && !*b;
		}
		a++;
		b++;
		while ( *a && strchr( "0123456789.-+ #", *a ) ) {
			a++;
		}
		while ( *b && strchr( "0123456789.-+ #", *b ) ) {
			b++;
		}
		if ( *a != *b ) {
			return qfalse;
		}
		if ( *a ) {
			a++;
			b++;
		}
	}
}

static void WZ_I18nLanguage( void ) {
	char lang[32];

	wz_i18n_set_language( wz_language->string[0] ? wz_language->string : "auto" );
	lang[0] = '\0';
	wz_i18n_language( lang, sizeof( lang ) );
	Cvar_Set( "wz_lang", lang[0] ? lang : "en" );
	wz_language->modified = qfalse;
}

static void WZ_I18nInit( void ) {
	const char	*dir;
	int			n;

	if ( wzI18nReady ) {
		return;
	}
	wzI18nReady = qtrue;
	wz_language = Cvar_Get( "wz_language", "auto", CVAR_ARCHIVE );
	Cvar_Get( "wz_lang", "en", CVAR_ROM );
	dir = FS_BuildOSPath( Cvar_VariableString( "fs_basepath" ), "i18n", "" );
	n = wz_i18n_add_dir( dir );
	if ( n <= 0 ) {
		// dev tree: the catalogs are in the source tree's patch-data
		n = wz_i18n_add_dir( FS_BuildOSPath( Cvar_VariableString( "fs_basepath" ), "../../patch-data/i18n", "" ) );
	}
	Com_DPrintf( "Warpzone: %d language catalogs\n", n );
	WZ_I18nLanguage();
}

qboolean NET_WZ_Text( const char *key, char *buf, int bufSize ) {
	if ( !key || !buf || bufSize < 2 ) {
		return qfalse;
	}
	WZ_I18nInit();
	buf[0] = '\0';
	wz_i18n_text( key, NULL, buf, bufSize );
	if ( !buf[0] || !strcmp( buf, key ) ) {
		buf[0] = '\0';
		return qfalse;
	}
	return qtrue;
}

const char *NET_WZ_T( const char *key, const char *english ) {
	static char	bufs[4][512];
	static int	next;
	char		*buf = bufs[next++ & 3];

	if ( NET_WZ_Text( key, buf, sizeof( bufs[0] ) ) && WZ_FormatsMatch( buf, english ) ) {
		return buf;
	}
	return english;
}

/*
====================
Common settings (docs/kit.md "Common settings")

The launcher's settings.json (display mode, resolution, vsync, volumes) is the
default: at start, when it differs from what we applied last time
(wz_commonSettings, archived), it is applied to r_fullscreen/r_noborder/r_mode/
r_customwidth/r_customheight/r_swapInterval/s_volume/s_musicvolume. Changes made
in the game's own menus stay until the launcher's settings change again.
`+set wz_common 0` turns it off. Runs after the config, before the command line.
====================
*/
void NET_WZ_CommonSettings( void ) {
	char		json[1024], mode[32], seen[64];
	const char	*p;
	int			w = 0, h = 0;
	unsigned	hash = 5381;
	cvar_t		*common = Cvar_Get( "wz_common", "1", 0 );
	cvar_t		*applied = Cvar_Get( "wz_commonSettings", "", CVAR_ARCHIVE );

	if ( !common->integer ) {
		return;
	}
	json[0] = '\0';
	if ( !wz_settings_json( json, sizeof( json ) ) || !json[0] ) {
		return;
	}
	for ( p = json; *p; p++ ) {
		hash = hash * 33 + (unsigned char)*p;
	}
	Com_sprintf( seen, sizeof( seen ), "%08x", hash );
	if ( !strcmp( applied->string, seen ) ) {
		return;
	}
	Cvar_Set( "wz_commonSettings", seen );

	WZ_JsonString( json, "display", mode, sizeof( mode ) );
	if ( !Q_stricmp( mode, "fullscreen" ) ) {
		Cvar_Set( "r_fullscreen", "1" );
		Cvar_Set( "r_noborder", "0" );
	} else if ( !Q_stricmp( mode, "windowed" ) ) {
		Cvar_Set( "r_fullscreen", "0" );
		Cvar_Set( "r_noborder", "0" );
	} else {
		// borderless: a window without decorations, at the desktop size unless a size is given
		Cvar_Set( "r_fullscreen", "0" );
		Cvar_Set( "r_noborder", "1" );
	}
	p = WZ_JsonFind( json, "resolution" );
	if ( p && *p == '[' ) {
		w = atoi( p + 1 );
		p = strchr( p, ',' );
		h = p ? atoi( p + 1 ) : 0;
	}
	if ( w >= 320 && h >= 200 ) {
		Cvar_Set( "r_mode", "-1" );
		Cvar_Set( "r_customwidth", va( "%d", w ) );
		Cvar_Set( "r_customheight", va( "%d", h ) );
	} else {
		Cvar_Set( "r_mode", "-2" );
	}
	p = WZ_JsonFind( json, "vsync" );
#ifdef __ANDROID__
	p = NULL;	// Android always paces frames with vsync (no tearing to trade for latency there)
#endif
	if ( p ) {
		Cvar_Set( "r_swapInterval", !Q_stricmpn( p, "false", 5 ) ? "0" : "1" );
	}
	Cvar_Set( "s_volume", va( "%.3f", wz_settings_effects_gain() ) );
	Cvar_Set( "s_musicvolume", va( "%.3f", wz_settings_music_gain() ) );
	Com_Printf( "Warpzone: launcher settings applied (%s, %dx%d, effects %.2f, music %.2f)\n",
		mode[0] ? mode : "borderless", w, h, wz_settings_effects_gain(), wz_settings_music_gain() );
}

/*
====================
Friends (docs/integration.md "Friends and presence")

Friends belong to the account the client runs as (seat 1's registered account, else
this device's). Presence: once logged in we tell friends we play this game; the
list comes with WZ_EVENT_FRIENDS and is kept current by the FRIEND_* events.
For the ONLINE -> FRIENDS screen:
  wz_friends N, wz_friend<n> name, wz_friendState<n> offline|online|game|room
  (room: in a room of this game we can join, wz_friendRoom<n> its id)
  wz_friendReqs N, wz_friendReq<n> "<id> <name>" (incoming), wz_friendOut N
  wz_friendCode (ours, for others to add us), wz_friendMsg (last result)
Commands: wz_friends (refresh), wz_friendadd <name | code>, wz_friendanswer <id> <0|1>,
wz_friendremove <name>, wz_friendjoin <n>, wz_friendcode [rotate].
Hosting for friends only: wz_visibility friends (no code; friends see it in their list).
====================
*/
#define WZ_FRIENDS_MAX	32
#define WZ_FREQ_MAX		8

typedef struct {
	char		name[64];
	char		server[128];
	qboolean	online;
	char		game[64];
} wzFriend_t;

static wzFriend_t	wzFriends[WZ_FRIENDS_MAX];
static int			wzNumFriends;
static char			wzRoomWho[WZ_LIST_MAX][512];	// ",host,member,...," of the listed rooms
static char			wzRoomIds[WZ_LIST_MAX][128];
static int			wzFriendsAsked;

static const char *WZ_FriendAcct( void ) {
	return wzClientAcct[0] ? wzClientAcct : NULL;
}

static qboolean WZ_JsonBool( const char *json, const char *key ) {
	const char *p = WZ_JsonFind( json, key );
	return p && !Q_stricmpn( p, "true", 4 );
}

static void WZ_FriendsPublish( void ) {
	int		i, j;
	char	who[80];

	Cvar_Set( "wz_friends", va( "%d", wzNumFriends ) );
	for ( i = 0; i < wzNumFriends; i++ ) {
		wzFriend_t	*f = &wzFriends[i];
		const char	*state = !f->online ? "offline" : !Q_stricmp( f->game, WZ_GAME_ID ) ? "game" : "online";
		const char	*room = "";

		Com_sprintf( who, sizeof( who ), ",%s,", f->name );
		for ( j = 0; j < wzNumRoomWho; j++ ) {
			if ( Q_stristr( wzRoomWho[j], who ) ) {
				state = "room";
				room = wzRoomIds[j];
				break;
			}
		}
		Cvar_Set( va( "wz_friend%d", i + 1 ), f->name );
		Cvar_Set( va( "wz_friendState%d", i + 1 ), state );
		Cvar_Set( va( "wz_friendRoom%d", i + 1 ), room );
		Cvar_Set( va( "wz_friendGame%d", i + 1 ), f->online ? f->game : "" );
	}
}

static void WZ_FriendList( const char *json ) {
	const char	*p;
	char		obj[1024], id[32], name[64];
	int			n = 0;

	wzNumFriends = 0;
	p = WZ_JsonFind( json, "friends" );
	while ( p && wzNumFriends < WZ_FRIENDS_MAX && WZ_JsonArrayNext( &p, obj, sizeof( obj ) ) ) {
		wzFriend_t *f = &wzFriends[wzNumFriends];

		Com_Memset( f, 0, sizeof( *f ) );
		WZ_JsonString( obj, "username", f->name, sizeof( f->name ) );
		WZ_JsonString( obj, "server", f->server, sizeof( f->server ) );
		WZ_JsonString( obj, "game", f->game, sizeof( f->game ) );
		f->online = WZ_JsonBool( obj, "online" );
		if ( f->name[0] ) {
			wzNumFriends++;
		}
	}
	// online friends first, those in this game before the others
	{
		int i, j;
		for ( i = 1; i < wzNumFriends; i++ ) {
			for ( j = i; j > 0; j-- ) {
				wzFriend_t *a = &wzFriends[j - 1], *b = &wzFriends[j], t;
				int ka = a->online * 2 + !Q_stricmp( a->game, WZ_GAME_ID );
				int kb = b->online * 2 + !Q_stricmp( b->game, WZ_GAME_ID );
				if ( ka >= kb ) {
					break;
				}
				t = *a; *a = *b; *b = t;
			}
		}
	}
	p = WZ_JsonFind( json, "incoming" );
	while ( p && n < WZ_FREQ_MAX && WZ_JsonArrayNext( &p, obj, sizeof( obj ) ) ) {
		Q_strncpyz( id, va( "%d", WZ_JsonInt( obj, "id", 0 ) ), sizeof( id ) );
		WZ_JsonString( obj, "username", name, sizeof( name ) );
		if ( name[0] ) {
			n++;
			Cvar_Set( va( "wz_friendReq%d", n ), va( "%s %s", id, name ) );
		}
	}
	Cvar_Set( "wz_friendReqs", va( "%d", n ) );
	n = 0;
	p = WZ_JsonFind( json, "outgoing" );
	while ( p && n < WZ_FREQ_MAX && WZ_JsonArrayNext( &p, obj, sizeof( obj ) ) ) {
		WZ_JsonString( obj, "username", name, sizeof( name ) );
		if ( name[0] ) {
			n++;
			Cvar_Set( va( "wz_friendOut%d", n ), name );
		}
	}
	Cvar_Set( "wz_friendOut", va( "%d", n ) );
	WZ_FriendsPublish();
}

static void WZ_FriendPresence( const char *json ) {
	char	name[64];
	int		i;

	WZ_JsonString( json, "username", name, sizeof( name ) );
	for ( i = 0; i < wzNumFriends; i++ ) {
		if ( !Q_stricmp( wzFriends[i].name, name ) ) {
			wzFriends[i].online = WZ_JsonBool( json, "online" );
			WZ_JsonString( json, "game", wzFriends[i].game, sizeof( wzFriends[i].game ) );
			WZ_FriendsPublish();
			return;
		}
	}
	if ( wz ) {
		wz_request_friends( wz );
	}
}

// remember who is in the listed rooms (RoomInfo host and members)
static void WZ_RoomWho( int n, const char *obj, const char *id ) {
	char		name[64];
	const char	*p;

	if ( n < 0 || n >= WZ_LIST_MAX ) {
		return;
	}
	Q_strncpyz( wzRoomIds[n], id, sizeof( wzRoomIds[n] ) );
	WZ_JsonString( obj, "host", name, sizeof( name ) );
	Com_sprintf( wzRoomWho[n], sizeof( wzRoomWho[n] ), ",%s,", name );
	p = WZ_JsonFind( obj, "members" );
	while ( p && *p == '[' && WZ_JsonArrayNext( &p, name, sizeof( name ) ) ) {
		Q_strcat( wzRoomWho[n], sizeof( wzRoomWho[n] ), va( "%s,", name ) );
	}
	wzNumRoomWho = n + 1;
}

static void WZ_FriendMsg( const char *text ) {
	Cvar_Set( "wz_friendMsg", text );
	Com_Printf( "Warpzone: %s\n", text );
}

static void WZ_Friends_f( void ) {
	if ( !WZ_Start() ) {
		WZ_FriendMsg( T( "q3-unreachable", "Warpzone is not reachable" ) );
		return;
	}
	wz_request_friends( wz );
	wz_list_rooms( wz, 0 );
	wzFriendsAsked = Sys_Milliseconds();
}

static void WZ_FriendCode_f( void ) {
	char	*json, code[64];

	json = wz_friends_code( WZ_FriendAcct(), Cmd_Argc() > 1 && !Q_stricmp( Cmd_Argv( 1 ), "rotate" ), NULL );
	if ( !json ) {
		Cvar_Set( "wz_friendCode", "" );
		Com_DPrintf( "Warpzone: no friend code: %s\n", wz_last_error() );
		return;
	}
	WZ_JsonString( json, "code", code, sizeof( code ) );
	wz_string_free( json );
	Cvar_Set( "wz_friendCode", code );
	Com_Printf( "Warpzone: your friend code is %s\n", code );
}

static void WZ_FriendAdd_f( void ) {
	char		arg[64], status[32];
	char		*json = NULL;
	const char	*p;
	qboolean	codeLike;
	int			len;

	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "usage: wz_friendadd <player name | friend code>\n" );
		return;
	}
	Q_strncpyz( arg, Cmd_Argv( 1 ), sizeof( arg ) );
	len = strlen( arg );
	codeLike = len == 12;
	for ( p = arg; *p; p++ ) {
		if ( !( ( *p >= 'A' && *p <= 'Z' ) || ( *p >= '0' && *p <= '9' ) ) ) {
			codeLike = qfalse;
		}
	}
	// a 12-character code first, else a player name (and a name that fails as a code)
	if ( codeLike ) {
		json = wz_friends_request( WZ_FriendAcct(), NULL, arg, NULL );
	}
	if ( !json ) {
		json = wz_friends_request( WZ_FriendAcct(), arg, NULL, NULL );
	}
	if ( !json ) {
		WZ_FriendMsg( va( T( "q3-friend-add-failed", "Could not ask %s: %s" ), arg, wz_last_error() ) );
		return;
	}
	WZ_JsonString( json, "status", status, sizeof( status ) );
	wz_string_free( json );
	WZ_FriendMsg( !Q_stricmp( status, "friends" ) ? va( T( "q3-friend-now", "You and %s are friends" ), arg )
		: va( T( "q3-friend-sent", "Friend request sent to %s" ), arg ) );
	if ( wz ) {
		wz_request_friends( wz );
	}
}

static void WZ_FriendAnswer_f( void ) {
	int		accept;
	char	id[64];

	if ( Cmd_Argc() < 3 ) {
		Com_Printf( "usage: wz_friendanswer <request id | name> <1 accept | 0 decline>\n" );
		return;
	}
	accept = atoi( Cmd_Argv( 2 ) );
	Q_strncpyz( id, Cmd_Argv( 1 ), sizeof( id ) );
	if ( !( id[0] >= '0' && id[0] <= '9' ) ) {
		// by the asker's name
		int i, n = (int)Cvar_VariableValue( "wz_friendReqs" );
		const char *req, *sp;

		for ( i = 1; i <= n; i++ ) {
			req = Cvar_VariableString( va( "wz_friendReq%d", i ) );
			sp = strchr( req, ' ' );
			if ( sp && !Q_stricmp( sp + 1, Cmd_Argv( 1 ) ) ) {
				Q_strncpyz( id, req, sizeof( id ) );
				*strchr( id, ' ' ) = '\0';
				break;
			}
		}
	}
	if ( wz_friends_answer( WZ_FriendAcct(), (int64_t)atoll( id ), accept, NULL ) < 0 ) {
		WZ_FriendMsg( wz_last_error() );
	} else {
		WZ_FriendMsg( accept ? T( "q3-friend-accepted", "Friend request accepted" ) : T( "q3-friend-declined", "Friend request declined" ) );
	}
	if ( wz ) {
		wz_request_friends( wz );
	}
}

static void WZ_FriendRemove_f( void ) {
	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "usage: wz_friendremove <name>\n" );
		return;
	}
	if ( wz_friends_remove( WZ_FriendAcct(), Cmd_Argv( 1 ), NULL ) < 0 ) {
		WZ_FriendMsg( wz_last_error() );
	} else {
		WZ_FriendMsg( va( T( "q3-friend-removed", "%s is no longer your friend" ), Cmd_Argv( 1 ) ) );
	}
	if ( wz ) {
		wz_request_friends( wz );
	}
}

static void WZ_FriendJoin_f( void ) {
	int		n = atoi( Cmd_Argv( 1 ) );
	char	room[128];

	if ( n < 1 || n > wzNumFriends ) {
		Com_Printf( "usage: wz_friendjoin <n>  (1..wz_friends)\n" );
		return;
	}
	Q_strncpyz( room, Cvar_VariableString( va( "wz_friendRoom%d", n ) ), sizeof( room ) );
	if ( !room[0] ) {
		WZ_FriendMsg( va( T( "q3-friend-no-room", "%s is not in a match you can join" ), wzFriends[n - 1].name ) );
		return;
	}
	Cbuf_ExecuteText( EXEC_NOW, va( "wz_join %s\n", room ) );
}

static void WZ_FriendsInit( void ) {
	Cvar_Get( "wz_friends", "0", CVAR_ROM );
	Cvar_Get( "wz_friendReqs", "0", CVAR_ROM );
	Cvar_Get( "wz_friendOut", "0", CVAR_ROM );
	Cvar_Get( "wz_friendCode", "", CVAR_ROM );
	Cvar_Get( "wz_friendMsg", "", 0 );
	Cmd_AddCommand( "wz_friends", WZ_Friends_f );
	Cmd_AddCommand( "wz_friendadd", WZ_FriendAdd_f );
	Cmd_AddCommand( "wz_friendanswer", WZ_FriendAnswer_f );
	Cmd_AddCommand( "wz_friendremove", WZ_FriendRemove_f );
	Cmd_AddCommand( "wz_friendjoin", WZ_FriendJoin_f );
	Cmd_AddCommand( "wz_friendcode", WZ_FriendCode_f );
}

/*
====================
Events
====================
*/
static void WZ_HandleEvent( const wz_event *e ) {
	char		buf[256], name[64];
	netadr_t	adr;

	if ( wz_debug->integer && e->type != WZ_EVENT_PEER_DATA ) {
		Com_Printf( "Warpzone event %i peer %u: %s\n", e->type, e->peer, e->json ? e->json : "" );
	}

	switch ( e->type ) {
	case WZ_EVENT_LOGGED_IN:
		wzLoggedIn = qtrue;
		// friends see that we play this game; our list with their presence
		wz_set_presence( wz, WZ_GAME_ID );
		wz_request_friends( wz );
		if ( e->json && strstr( e->json, "\"account\":null" ) ) {
			Com_Printf( "Warpzone: this device has no player name yet. Pick one in the Warpzone launcher, or type wz_register <name>\n" );
		} else if ( e->json && strstr( e->json, "\"account\":{" ) ) {
			wzOwnAccount = WZ_JsonInt( strstr( e->json, "\"account\":{" ) + 10, "id", -1 );
		}
		if ( wzQueuePending[0] ) {
			Q_strncpyz( buf, wzQueuePending, sizeof( buf ) );
			WZ_RankedQueue( buf );
		}
		break;

	case WZ_EVENT_REGISTERED:
		WZ_JsonString( e->json, "username", name, sizeof( name ) );
		wzOwnAccount = WZ_JsonInt( e->json, "id", wzOwnAccount );
		Com_Printf( "Warpzone: you are %s\n", name );
		break;

	case WZ_EVENT_ROOM_HOSTED:
		wzInRoom = qtrue;
		wzHosting = qtrue;
		WZ_JsonString( e->json, "id", buf, sizeof( buf ) );
		Cvar_Set( "wz_room", buf );
		WZ_JsonString( e->json, "code", buf, sizeof( buf ) );
		Cvar_Set( "wz_code", buf );
		WZ_JsonString( e->json, "invite", buf, sizeof( buf ) );
		Cvar_Set( "wz_invite", buf );
		Com_Printf( "^2Warpzone: room open%s%s. Friends join with the Warpzone launcher or wz_join %s\n",
			wz_code->string[0] ? ", code " : "", wz_code->string,
			wz_code->string[0] ? wz_code->string : wz_room->string );
		WZ_State( wz_code->string[0] ? va( T( "q3-state-open-code", "Online room open, code %s" ), wz_code->string ) : T( "q3-state-open-friends", "Online room open for your friends" ) );
		break;

	case WZ_EVENT_ROOM_JOINED:
		wzInRoom = qtrue;
		wzHosting = WZ_JsonInt( e->json, "host", 0 ) || ( e->json && strstr( e->json, "\"host\":true" ) );
		wzSpectating = !wzHosting && wz_is_spectating( wz ) == 1;
		Cvar_Set( "wz_watching", wzSpectating ? "1" : "0" );
		WZ_JsonString( e->json, "id", buf, sizeof( buf ) );
		Cvar_Set( "wz_room", buf );
		WZ_JsonString( e->json, "name", buf, sizeof( buf ) );
		if ( !wzHosting ) {
			Com_Printf( "^2Warpzone: joined %s, connecting to the host...\n", buf );
			WZ_State( va( T( "q3-state-joined", "Joined %s, connecting..." ), buf ) );
			WZ_JsonString( e->json, "lockfile", buf, sizeof( buf ) );
			WZ_RoomMods( buf );
		} else if ( wzMatchId[0] && !wzMatchStarted ) {
			WZ_RankedStart();
		}
		break;

	case WZ_EVENT_KNOCKING:
		Com_Printf( "Warpzone: waiting for the host to let you in...\n" );
		break;

	case WZ_EVENT_KNOCK_DENIED:
		Com_Printf( "Warpzone: the host did not let you in\n" );
		WZ_ResetRoom();
		WZ_State( T( "q3-state-denied", "The host did not let you in" ) );
		break;

	case WZ_EVENT_KNOCK:
		// rooms are opened with entry "open"; let everybody in who knocks anyway
		WZ_JsonString( e->json, "knock", buf, sizeof( buf ) );
		wz_answer_knock( wz, buf, 1 );
		break;

	case WZ_EVENT_PEER_JOINED:
		WZ_JsonString( e->json, "username", name, sizeof( name ) );
		if ( WZ_JsonInt( e->json, "account", -1 ) >= 0 ) {
			int i;
			for ( i = 0; i < wzNumAcctPeers && wzAcctPeer[i] != e->peer; i++ ) {
			}
			if ( i < WZ_MAX_ACCTPEERS ) {
				wzAcctPeer[i] = e->peer;
				wzAcctPeerId[i] = WZ_JsonInt( e->json, "account", -1 );
				if ( i == wzNumAcctPeers ) {
					wzNumAcctPeers++;
				}
			}
		}
		if ( wzHosting ) {
			Com_Printf( "Warpzone: %s is joining\n", name );
		}
		break;

	case WZ_EVENT_PEER_CONNECTED:
		if ( !wzHosting ) {
			// a guest is connected to the host only: this is the host
			wzHostKnown = qtrue;
			wzHostPeer = e->peer;
			if ( !wzConnected && wzModSyncing ) {
				wzConnectPending = qtrue;
				wzPendingPeer = e->peer;
			} else if ( !wzConnected ) {
				wzConnected = qtrue;
				Com_Printf( "Warpzone: path to the host works%s\n",
					e->json && strstr( e->json, "\"relayed\":true" ) ? " (relayed)" : "" );
				Cbuf_ExecuteText( EXEC_NOW, va( "connect wz:%u", e->peer ) );
			}
		}
		break;

	case WZ_EVENT_PEER_DATA:
		if ( e->channel == WZ_CHANNEL ) {
			WZ_Receive( e->peer, e->data, (int)e->len );
		} else if ( e->channel == WZ_RESULT_CHANNEL && !wzHosting && wzHostKnown && e->peer == wzHostPeer
			&& e->len > 2 && e->len < 2048 ) {
			char msg[2048];
			Com_Memcpy( msg, e->data, e->len );
			msg[e->len] = '\0';
			WZ_Results( msg );
		}
		break;

	case WZ_EVENT_SPECTATOR_JOINED:
		WZ_JsonString( e->json, "username", name, sizeof( name ) );
		Com_Printf( "Warpzone: %s is watching\n", name[0] ? name : "somebody" );
		break;

	case WZ_EVENT_SPECTATOR_LEFT:
	case WZ_EVENT_PEER_LEFT:
		if ( wzHosting ) {
			NET_WZ_PeerToAdr( e->peer, &adr );
			SV_WarpzonePeerLeft( adr );
		} else if ( wzHostKnown && e->peer == wzHostPeer ) {
			Com_Printf( "Warpzone: the host left\n" );
			if ( CL_ServerIsWarpzone() ) {
				Cbuf_ExecuteText( EXEC_APPEND, "disconnect\n" );
			}
			WZ_ResetRoom();
			WZ_State( T( "q3-state-host-left", "The host left" ) );
		}
		break;

	case WZ_EVENT_ROOM_CLOSED:
	case WZ_EVENT_KICKED:
		Com_Printf( "Warpzone: the room was closed\n" );
		if ( !wzHosting && CL_ServerIsWarpzone() ) {
			Cbuf_ExecuteText( EXEC_APPEND, "disconnect\n" );
		}
		WZ_ResetRoom();
		WZ_State( T( "q3-state-closed", "The room was closed" ) );
		break;

	case WZ_EVENT_FRIENDS:
		WZ_FriendList( e->json );
		break;
	case WZ_EVENT_FRIEND_PRESENCE:
		WZ_FriendPresence( e->json );
		break;
	case WZ_EVENT_FRIEND_REQUEST:
		WZ_JsonString( e->json, "username", name, sizeof( name ) );
		WZ_FriendMsg( va( T( "q3-friend-request", "%s wants to be your friend" ), name ) );
		wz_request_friends( wz );
		break;
	case WZ_EVENT_FRIEND_ACCEPTED:
		WZ_JsonString( e->json, "username", name, sizeof( name ) );
		WZ_FriendMsg( va( T( "q3-friend-now", "You and %s are friends" ), name ) );
		wz_request_friends( wz );
		break;

	case WZ_EVENT_ROOM_LIST:
		if ( wz_debug->integer ) {
			Com_Printf( "Warpzone rooms: %s\n", e->json ? e->json : "[]" );
		}
		WZ_RoomList( e->json );
		break;

	case WZ_EVENT_QUEUED:
		if ( e->json && strstr( e->json, "\"queued\":false" ) ) {
			wzQueued = qfalse;
			Cvar_Set( "wz_queued", "" );
			break;
		}
		WZ_State( va( !Q_stricmp( wzMatchQueue, "duel" ) ? T( "q3-state-waiting-duel", "Looking for a duel: %i waiting" )
			: T( "q3-state-waiting-ffa", "Looking for a free-for-all match: %i waiting" ), WZ_JsonInt( e->json, "waiting", 1 ) ) );
		break;

	case WZ_EVENT_MATCH_FOUND:
		WZ_JsonString( e->json, "match_id", wzMatchId, sizeof( wzMatchId ) );
		WZ_JsonString( e->json, "queue", buf, sizeof( buf ) );
		if ( buf[0] ) {
			Q_strncpyz( wzMatchQueue, buf, sizeof( wzMatchQueue ) );
		}
		wzQueued = qfalse;
		wzMatchStarted = qfalse;
		Cvar_Set( "wz_queued", "" );
		Cvar_Set( "wz_autohost", "0" );
		Cvar_Set( "wz_match", wzMatchId );
		Com_Printf( "^2Warpzone: ranked %s match found\n", wzMatchQueue );
		WZ_State( T( "q3-state-found", "Match found! Joining..." ) );
		if ( wzInRoom && wzHosting && !wzMatchStarted ) {
			WZ_RankedStart();
		}
		break;

	case WZ_EVENT_MATCH_FINISHED:
		WZ_JsonString( e->json, "state", buf, sizeof( buf ) );
		Com_Printf( "^2Warpzone: ranked match %s\n", buf );
		WZ_State( !Q_stricmp( buf, "rated" ) ? T( "q3-state-rated", "Ranked match rated: see STANDINGS" ) : va( T( "q3-state-not-rated", "Ranked match %s (not rated)" ), buf ) );
		Cvar_Set( "wz_matchState", buf );
		break;

	case WZ_EVENT_SCORE:
		if ( WZ_JsonFind( e->json, "improved" ) && !strncmp( WZ_JsonFind( e->json, "improved" ), "true", 4 ) ) {
			Com_Printf( "^2Warpzone: new best on the frags leaderboard, rank %i\n", WZ_JsonInt( e->json, "rank", 0 ) );
		}
		break;

	case WZ_EVENT_STANDINGS:
		WZ_StandLines( "Ladder", e->json, "standings", "rating" );
		break;

	case WZ_EVENT_BOARD:
		WZ_StandLines( "Most frags in one match", e->json, "entries", "value" );
		break;

	case WZ_EVENT_MODS_PROGRESS:
		WZ_State( va( T( "q3-state-mods-progress", "Getting the room's mods: %i of %i KB" ), WZ_JsonInt( e->json, "done", 0 ) / 1024,
			WZ_JsonInt( e->json, "total", 0 ) / 1024 ) );
		break;

	case WZ_EVENT_MODS_SYNCED:
		WZ_ModsSynced( e->json );
		break;

	case WZ_EVENT_ERROR:
		WZ_JsonString( e->json, "message", buf, sizeof( buf ) );
		WZ_JsonString( e->json, "op", name, sizeof( name ) );
		if ( !Q_stricmpn( name, "mod", 3 ) && wzModSyncing ) {
			// without the room's mods the match cannot be played
			wzModSyncing = qfalse;
			wzConnectPending = qfalse;
			wz_leave( wz );
			WZ_ResetRoom();
			WZ_State( va( T( "q3-state-mods-failed", "Could not get the room's mods: %s" ), buf ) );
		}
		if ( !Q_stricmpn( name, "queue", 5 ) || !Q_stricmpn( name, "ladder", 6 ) ) {
			wzQueued = qfalse;
			Cvar_Set( "wz_queued", "" );
			WZ_State( buf );
		}
		if ( !Q_stricmp( name, "standings" ) || !Q_stricmp( name, "board" ) ) {
			Cvar_Set( "wz_standTitle", buf );
		}
		if ( !Q_stricmp( name, "login" ) && !wzInRoom && !wzHostRequested ) {
			Com_DPrintf( "Warpzone: offline (%s)\n", buf );
		} else {
			Com_Printf( S_COLOR_YELLOW "Warpzone (%s): %s\n", name, buf );
			if ( !Q_stricmp( name, "host" ) || !Q_stricmpn( name, "join", 4 ) ) {
				WZ_State( buf );
			}
		}
		if ( !Q_stricmp( name, "host" ) ) {
			wzHostRequested = 0;
			Cvar_Set( "wz_autohost", "0" );
		}
		break;

	default:
		break;
	}
}

/*
====================
NET_WZ_Frame

Called every frame from the event loop, before the packets are taken.
====================
*/
void NET_WZ_Frame( void ) {
	wz_event	e;
	char		meta[512];

	WZ_SyncFrame();
	WZ_SettingsFrame( qfalse );
	WZ_ReplayFrame();
	WZ_AtFrame();
	if ( wz_language && wz_language->modified ) {
		WZ_I18nLanguage();
	}

	if ( wzModRestart ) {
		wzModRestart = qfalse;
		WZ_ModRestart_f();
	}

	if ( !wz ) {
		// ONLINE -> HOST A MATCH (or `set wz_autohost 1`) and the match is running
		if ( !( wz_autohost && wz_autohost->integer && com_sv_running->integer ) || !WZ_Start() ) {
			return;
		}
	}
	wz_poll( wz );
	while ( wz_next_event( wz, &e ) ) {
		WZ_HandleEvent( &e );
	}

	// host: a room for the local match, closed when the match is over
	if ( wz_autohost->integer && com_sv_running->integer && !wzInRoom && !wzHostRequested ) {
		WZ_Host();
	}
	if ( wzMatchEndTime && Sys_Milliseconds() > wzMatchEndTime ) {
		wzMatchEndTime = 0;
		if ( wzHosting && com_sv_running->integer ) {
			Com_Printf( "Warpzone: ranked match over\n" );
			Cbuf_ExecuteText( EXEC_NOW, "killserver" );
		}
	}
	if ( wzHosting && !( wzMatchId[0] && !wzMatchStarted ) ) {
		if ( !com_sv_running->integer ) {
			if ( !wzServerDownTime ) {
				wzServerDownTime = Sys_Milliseconds();
			} else if ( Sys_Milliseconds() - wzServerDownTime > 3000 ) {
				Com_Printf( "Warpzone: match over, room closed\n" );
				wz_leave( wz );
				WZ_ResetRoom();
				Cvar_Set( "wz_autohost", "0" );
			}
		} else {
			wzServerDownTime = 0;
			if ( Q_stricmp( wzLastMap, Cvar_VariableString( "mapname" ) ) ) {
				Q_strncpyz( wzLastMap, Cvar_VariableString( "mapname" ), sizeof( wzLastMap ) );
				WZ_Metadata( meta, sizeof( meta ) );
				wz_set_metadata( wz, meta );
			}
		}
	}
}

/*
====================
Warp mode (docs/kit.md "Warp mode, the warp menu, switching games")

wz_warpLaunch 1: started in warp mode (--warpzone-warp from the launcher or
another game, or "Start games in warp mode"); the UI starts a match with last
time's settings and shows the warp menu instead of the in-game menu.
wz_warpPlayers: how many players a hand-off brought (0: not a hand-off).
wz_warpgames fills wz_warpGames / wz_warpGameId<n> / wz_warpGameName<n> /
wz_warpGameInst<n> with the games the players can switch to; wz_warpswitch
<game> hands the local players over to it and quits.
====================
*/
#define WZ_WARP_MAX		32

static void WZ_WarpLaunch( void ) {
	static char	buf[16384];
	const char	*p;
	int			players = 0;

	if ( wz_warp_launch_json( wzArgc, (const char *const *)wzArgv, buf, sizeof( buf ) ) >= sizeof( buf ) ) {
		return;
	}
	if ( !strstr( buf, "\"warp\":true" ) ) {
		return;
	}
	p = strstr( buf, "\"handoff\":{" );
	if ( p ) {
		for ( p = strstr( p, "\"seat\":" ); p; p = strstr( p + 7, "\"seat\":" ) ) {
			players++;
		}
	}
	Com_Printf( "Warpzone: warp mode%s\n", players ? va( " (%d players handed over)", players ) : "" );
	Cvar_Set( "wz_warpLaunch", "1" );
	Cvar_Set( "wz_warpPlayers", va( "%d", players ) );
}

static void WZ_WarpGames_f( void ) {
	static char	buf[65536];
	char		obj[2048], id[64], name[128];
	const char	*p, *end;
	int			n = 0;
	size_t		len;

	len = wz_warp_switchable_json( WZ_GAME_ID, NULL, buf, sizeof( buf ) );
	if ( len >= sizeof( buf ) ) {
		buf[0] = '\0';
	}
	for ( p = strchr( buf, '{' ); p && n < WZ_WARP_MAX; p = strchr( end, '{' ) ) {
		end = strchr( p, '}' );
		if ( !end ) {
			break;
		}
		len = end - p + 1;
		if ( len >= sizeof( obj ) ) {
			continue;
		}
		Com_Memcpy( obj, p, len );
		obj[len] = '\0';
		if ( !WZ_JsonString( obj, "id", id, sizeof( id ) ) || !Q_stricmp( id, WZ_GAME_ID ) ) {
			continue;
		}
		if ( !WZ_JsonString( obj, "name", name, sizeof( name ) ) ) {
			Q_strncpyz( name, id, sizeof( name ) );
		}
		Cvar_Set( va( "wz_warpGameId%d", n ), id );
		Cvar_Set( va( "wz_warpGameName%d", n ), name );
		Cvar_Set( va( "wz_warpGameInst%d", n ), strstr( obj, "\"installed\":true" ) ? "1" : "0" );
		n++;
	}
	Cvar_Set( "wz_warpGames", va( "%d", n ) );
	if ( Cmd_Argc() < 2 ) {
		int i;
		for ( i = 0; i < n; i++ ) {
			Com_Printf( "%s  %s%s\n", Cvar_VariableString( va( "wz_warpGameId%d", i ) ),
				Cvar_VariableString( va( "wz_warpGameName%d", i ) ),
				Cvar_VariableIntegerValue( va( "wz_warpGameInst%d", i ) ) ? "" : " (not installed)" );
		}
		Com_Printf( "%d games to switch to\n", n );
	}
}

static void WZ_WarpSwitch_f( void ) {
	char	players[4096], device[96];
	int		i, seat = 0;

	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "usage: wz_warpswitch <game id>\n" );
		return;
	}
	if ( wzInRoom ) {
		// online switching needs the seamless group hand-over (docs/kit.md); not yet
		Cvar_Set( "wz_warpError", T( "q3-warp-leave-room", "Leave the online room to switch games" ) );
		Com_Printf( "Warpzone: %s\n", Cvar_VariableString( "wz_warpError" ) );
		return;
	}
	Q_strncpyz( players, "[", sizeof( players ) );
	for ( i = 0; i < MAX_SPLITVIEW; i++ ) {
		if ( !CL_WzLocalPlayerActive( i ) ) {
			continue;
		}
		IN_WzPlayerDevice( i, device, sizeof( device ) );
		{
			const char *acct = Cvar_VariableString( va( "wz_seatAcct%d", i + 1 ) );
			if ( !acct[0] && i == 0 ) {
				acct = "primary";
			}
			Q_strcat( players, sizeof( players ), va( "%s{\"account\":\"%s\",\"device\":\"", seat ? "," : "", acct ) );
		}
		WZ_JsonEscape( players, sizeof( players ), device );
		Q_strcat( players, sizeof( players ), va( "\",\"seat\":%d}", seat ) );
		seat++;
	}
	Q_strcat( players, sizeof( players ), "]" );

	Com_Printf( "Warpzone: switching to %s with %d players\n", Cmd_Argv( 1 ), seat );
	if ( wz_warp_switch( WZ_GAME_ID, Cmd_Argv( 1 ), players, NULL ) != 0 ) {
		Cvar_Set( "wz_warpError", wz_last_error() );
		Com_Printf( S_COLOR_YELLOW "Warpzone: switch failed: %s\n", wz_last_error() );
		return;
	}
	Cvar_Set( "wz_warpError", "" );
	Cbuf_ExecuteText( EXEC_APPEND, "quit\n" );
}

/*
====================
Accounts per seat (docs/integration.md "Accounts per seat", "Sync")

Every seat of the join screen picks one of the Warpzone accounts on this
machine (or makes a new one); the account brings its own name, model and
colour (wz_accounts_settings, synced to the account as _wz.player).

  wz_accounts / wz_acctId<i> / wz_acctName<i> / wz_acctFlags<i>   the list (ROM)
      flags: r registered, p pending name, c name taken, n no name yet, a active player
  wz_acctActive        the machine's current player (seat 1's default)
  wz_seatAcct<n>       account of seat n (1-based; archived), "" = guest
  wz_acctlist          refresh the list
  wz_acctseat <n> <id> seat n plays as <id> ("" guest): its settings go to
                       the seat's name/model/color1 cvars
  wz_acctsave <n>      store seat n's name/model/color1 in its account
  wz_acctnew <n> <name> new account for seat n (offline is fine)
  wz_acctrename <n> <name> another name for seat n's unregistered account
  wz_acctlink <n> <code>   add the account of a link code, seat n plays as it
  wz_acctlinkcode <n>      a link code for seat n's account (wz_acctLinkCode)

A background thread claims new names (reconcile), fetches every account's
settings from the server once and sends the journals whenever a seat saved.
====================
*/
#define WZ_ACCT_MAX		32

#include <pthread.h>
#include <unistd.h>

static char				wzAcctIds[WZ_ACCT_MAX][64];
static int				wzNumAccts;
static pthread_t		wzSyncThread;
static qboolean			wzSyncStarted;
static volatile int		wzSyncFlush;	// a seat saved: send the journals
static volatile int		wzSyncNames;	// a new or renamed account: claim its name
static volatile int		wzSyncBusy;
static char				wzSyncFetchId[64];
static volatile int		wzSyncFetch;	// a seat picked an account: get its copy from the server
static volatile int		wzAchFlush;		// an achievement was earned: send it
static volatile int		wzSyncChanged;	// thread changed accounts: refresh the list
static volatile int		wzSyncQuit;
static volatile int		wzSyncOnline = -1;

static cvar_t *WZ_SeatCvar( int seat ) {
	return Cvar_Get( va( "wz_seatAcct%d", seat ), "", CVAR_ARCHIVE );
}

static void WZ_AcctName( const char *json, char *out, int outSize ) {
	if ( !WZ_JsonString( json, "username", out, outSize ) || !out[0] ) {
		if ( !WZ_JsonString( json, "pending_name", out, outSize ) || !out[0] ) {
			Q_strncpyz( out, "Player", outSize );
		}
	}
}

static void WZ_AcctList_f( void ) {
	char	*json, *active, id[64], name[64], user[64], flags[8];
	int		i, n;

	active = wz_accounts_active();
	Cvar_Set( "wz_acctActive", active ? active : "primary" );
	n = wz_accounts_count();
	if ( n < 0 ) {
		n = 0;
	}
	if ( n > WZ_ACCT_MAX ) {
		n = WZ_ACCT_MAX;
	}
	for ( i = 0; i < n; i++ ) {
		json = wz_accounts_get( i );
		WZ_JsonString( json, "id", id, sizeof( id ) );
		WZ_AcctName( json, name, sizeof( name ) );
		flags[0] = '\0';
		if ( json && WZ_JsonString( json, "username", user, sizeof( user ) ) && user[0] ) {
			Q_strcat( flags, sizeof( flags ), "r" );
		} else if ( json && strstr( json, "\"name_conflict\":true" ) ) {
			Q_strcat( flags, sizeof( flags ), "c" );
		} else {
			Q_strcat( flags, sizeof( flags ), "p" );
		}
		if ( flags[0] != 'r' && !( json && WZ_JsonString( json, "pending_name", user, sizeof( user ) ) && user[0] ) ) {
			Q_strcat( flags, sizeof( flags ), "n" );	// no name at all (a device identity)
		}
		if ( active && !strcmp( active, id ) ) {
			Q_strcat( flags, sizeof( flags ), "a" );
		}
		Q_strncpyz( wzAcctIds[i], id, sizeof( wzAcctIds[i] ) );
		Cvar_Set( va( "wz_acctId%d", i ), id );
		Cvar_Set( va( "wz_acctName%d", i ), name );
		Cvar_Set( va( "wz_acctFlags%d", i ), flags );
		if ( json ) {
			wz_string_free( json );
		}
	}
	wzNumAccts = n;
	Cvar_Set( "wz_accounts", va( "%d", n ) );
	if ( active ) {
		wz_string_free( active );
	}
}

static int WZ_AcctIndex( const char *id ) {
	int i;

	for ( i = 0; i < wzNumAccts; i++ ) {
		if ( !strcmp( wzAcctIds[i], id ) ) {
			return i;
		}
	}
	return -1;
}

// "Player 1" -> "Player1": account names are 3-16 letters, digits, _ or -
static void WZ_AcctCleanName( const char *in, char *out, int outSize ) {
	char	clean[MAX_NAME_LENGTH * 2];
	int		n = 0;

	Q_strncpyz( clean, in, sizeof( clean ) );
	Q_CleanStr( clean );
	for ( in = clean; *in && n < outSize - 1 && n < 16; in++ ) {
		if ( ( *in >= 'a' && *in <= 'z' ) || ( *in >= 'A' && *in <= 'Z' ) || ( *in >= '0' && *in <= '9' ) || *in == '_' || *in == '-' ) {
			out[n++] = *in;
		}
	}
	while ( n < 3 && n < outSize - 1 ) {
		out[n++] = '_';
	}
	out[n] = '\0';
}

static void WZ_SyncKick( void ) {
	wzSyncFlush = 1;
}

/*
seat n (1-based) plays as account id: its stored settings to the seat's cvars
*/
static void WZ_AcctApply( int seat, const char *id ) {
	char	*json, buf[MAX_QPATH];
	int		idx = WZ_AcctIndex( id ), c;

	WZ_SeatCvar( seat );
	WZ_SettingsFrame( qtrue );	// what the seat changed goes to its old account first
	Cvar_Set( va( "wz_seatAcct%d", seat ), id );
	if ( idx < 0 ) {
		return;
	}
	json = wz_accounts_settings( id, WZ_GAME_ID );
	if ( !strchr( Cvar_VariableString( va( "wz_acctFlags%d", idx ) ), 'n' ) ) {
		Cvar_Set( Com_LocalPlayerCvarName( seat - 1, "name" ), Cvar_VariableString( va( "wz_acctName%d", idx ) ) );
	} else if ( json && WZ_JsonString( json, "name", buf, sizeof( buf ) ) && buf[0] ) {
		// a device identity without a name: the in-game name it had last time
		Cvar_Set( Com_LocalPlayerCvarName( seat - 1, "name" ), buf );
	}
	if ( json && strcmp( json, "null" ) ) {
		if ( WZ_JsonString( json, "model", buf, sizeof( buf ) ) && buf[0] ) {
			Cvar_Set( Com_LocalPlayerCvarName( seat - 1, "model" ), buf );
			Cvar_Set( Com_LocalPlayerCvarName( seat - 1, "headmodel" ), buf );
			Cvar_Set( Com_LocalPlayerCvarName( seat - 1, "team_model" ), buf );
			Cvar_Set( Com_LocalPlayerCvarName( seat - 1, "team_headmodel" ), buf );
		}
		c = WZ_JsonInt( json, "color1", -1 );
		if ( c >= 0 ) {
			Cvar_Set( Com_LocalPlayerCvarName( seat - 1, "color1" ), va( "%d", c ) );
		}
	}
	if ( json ) {
		wz_string_free( json );
	}
	wz_accounts_touch( id );
	if ( seat == 1 ) {
		wz_accounts_set_active( id );
		Cvar_Set( "wz_acctActive", id );
	}
	// its options and binds: the copy here now, the server's when the sync thread has it
	WZ_SettingsFrame( qtrue );
	if ( !wzSyncFetch ) {
		Q_strncpyz( wzSyncFetchId, id, sizeof( wzSyncFetchId ) );
		wzSyncFetch = 1;
	}
}

static int WZ_SeatArg( void ) {
	int seat = atoi( Cmd_Argv( 1 ) );

	if ( seat < 1 || seat > MAX_SPLITVIEW ) {
		Com_Printf( "seat must be 1..%d\n", MAX_SPLITVIEW );
		return 0;
	}
	return seat;
}

static void WZ_AcctSeat_f( void ) {
	int seat;

	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "usage: wz_acctseat <seat 1..%d> [account id]\n", MAX_SPLITVIEW );
		return;
	}
	if ( !( seat = WZ_SeatArg() ) ) {
		return;
	}
	if ( !wzNumAccts ) {
		WZ_AcctList_f();
	}
	WZ_AcctApply( seat, Cmd_Argv( 2 ) );
}

static void WZ_AcctSave( int seat ) {
	char		json[512], name[MAX_NAME_LENGTH * 2];
	const char	*id;

	id = WZ_SeatCvar( seat )->string;
	if ( !id[0] ) {
		return;
	}
	Q_strncpyz( name, Cvar_VariableString( Com_LocalPlayerCvarName( seat - 1, "name" ) ), sizeof( name ) );
	Q_strncpyz( json, "{\"name\":\"", sizeof( json ) );
	WZ_JsonEscape( json, sizeof( json ), name );
	Q_strcat( json, sizeof( json ), "\",\"model\":\"" );
	WZ_JsonEscape( json, sizeof( json ), Cvar_VariableString( Com_LocalPlayerCvarName( seat - 1, "model" ) ) );
	Q_strcat( json, sizeof( json ), va( "\",\"color1\":%d}", (int)Cvar_VariableValue( Com_LocalPlayerCvarName( seat - 1, "color1" ) ) ) );
	if ( wz_accounts_set_settings( id, WZ_GAME_ID, json ) != 0 ) {
		Com_Printf( S_COLOR_YELLOW "Warpzone: could not save the settings of %s: %s\n", id, wz_last_error() );
		return;
	}
	wz_accounts_touch( id );
	WZ_SyncKick();
}

static void WZ_AcctSave_f( void ) {
	int seat;

	if ( Cmd_Argc() < 2 || !( seat = WZ_SeatArg() ) ) {
		return;
	}
	WZ_AcctSave( seat );
}

static void WZ_AcctNew_f( void ) {
	char	name[32], id[64], *json;
	int		seat;

	if ( Cmd_Argc() < 3 || !( seat = WZ_SeatArg() ) ) {
		Com_Printf( "usage: wz_acctnew <seat> <name>\n" );
		return;
	}
	WZ_AcctCleanName( Cmd_ArgsFrom( 2 ), name, sizeof( name ) );
	json = wz_accounts_create( name );
	if ( !json ) {
		Com_Printf( S_COLOR_YELLOW "Warpzone: no new account: %s\n", wz_last_error() );
		return;
	}
	WZ_JsonString( json, "id", id, sizeof( id ) );
	wz_string_free( json );
	Com_Printf( "Warpzone: new account %s for player %d\n", name, seat );
	WZ_AcctList_f();
	// keep the model and colour the seat picked, then store them in the account
	Cvar_Set( va( "wz_seatAcct%d", seat ), id );
	Cvar_Set( Com_LocalPlayerCvarName( seat - 1, "name" ), name );
	wz_accounts_touch( id );
	if ( seat == 1 ) {
		wz_accounts_set_active( id );
		WZ_AcctList_f();
	}
	wzSyncNames = 1;
	WZ_AcctSave( seat );
}

static void WZ_AcctRename_f( void ) {
	char	name[32], *json;
	int		seat;

	if ( Cmd_Argc() < 3 || !( seat = WZ_SeatArg() ) ) {
		Com_Printf( "usage: wz_acctrename <seat> <name>\n" );
		return;
	}
	WZ_AcctCleanName( Cmd_ArgsFrom( 2 ), name, sizeof( name ) );
	json = wz_accounts_rename( WZ_SeatCvar( seat )->string, name );
	if ( !json ) {
		Com_Printf( S_COLOR_YELLOW "Warpzone: could not rename: %s\n", wz_last_error() );
		return;
	}
	wz_string_free( json );
	WZ_AcctList_f();
	Cvar_Set( Com_LocalPlayerCvarName( seat - 1, "name" ), name );
	wzSyncNames = 1;
	WZ_SyncKick();
}

/*
an account made on another device: its link code adds it here (BLOCKS a moment)
*/
static void WZ_AcctLink_f( void ) {
	char	id[64], *json;
	int		seat;

	if ( Cmd_Argc() < 3 || !( seat = WZ_SeatArg() ) ) {
		Com_Printf( "usage: wz_acctlink <seat> <link code>\n" );
		return;
	}
	Cvar_Set( "wz_acctError", "" );
	json = wz_accounts_link( Cmd_Argv( 2 ), NULL );
	if ( !json ) {
		Cvar_Set( "wz_acctError", wz_last_error() );
		Com_Printf( S_COLOR_YELLOW "Warpzone: link code not accepted: %s\n", wz_last_error() );
		return;
	}
	WZ_JsonString( json, "id", id, sizeof( id ) );
	wz_string_free( json );
	WZ_AcctList_f();
	Com_Printf( "Warpzone: account %s linked for player %d\n", Cvar_VariableString( va( "wz_acctName%d", WZ_AcctIndex( id ) ) ), seat );
	// its settings from the server, then onto the seat
	json = wz_sync_fetch( id, WZ_GAME_ID, NULL );
	if ( json ) {
		wz_string_free( json );
	}
	WZ_AcctApply( seat, id );
}

static void WZ_AcctLinkCode_f( void ) {
	char	*json, code[32];
	int		seat;

	if ( Cmd_Argc() < 2 || !( seat = WZ_SeatArg() ) ) {
		Com_Printf( "usage: wz_acctlinkcode <seat>\n" );
		return;
	}
	json = wz_accounts_link_code( WZ_SeatCvar( seat )->string[0] ? WZ_SeatCvar( seat )->string : "primary", NULL );
	if ( !json ) {
		Com_Printf( S_COLOR_YELLOW "Warpzone: no link code: %s\n", wz_last_error() );
		return;
	}
	WZ_JsonString( json, "code", code, sizeof( code ) );
	wz_string_free( json );
	Cvar_Set( "wz_acctLinkCode", code );
	Com_Printf( "Link code for player %d: %s (10 minutes)\n", seat, code );
}

/*
online: the accounts of the other seats, named to the room
*/
static void WZ_NameLocalPlayers( void ) {
	char		ids[1024], seen[1024];
	const char	*id, *own;
	int			i, idx, n = 0;

	if ( !wz ) {
		return;
	}
	own = WZ_SeatCvar( 1 )->string;
	Q_strncpyz( ids, "[", sizeof( ids ) );
	seen[0] = '\0';
	for ( i = 1; i < MAX_SPLITVIEW; i++ ) {
		if ( !CL_WzLocalPlayerActive( i ) && !( com_sv_running->integer && ( Cvar_VariableIntegerValue( "ui_wzJoined" ) & ( 1 << i ) ) ) ) {
			continue;
		}
		id = WZ_SeatCvar( i + 1 )->string;
		idx = WZ_AcctIndex( id );
		if ( !id[0] || idx < 0 || !strcmp( id, own ) || !strchr( Cvar_VariableString( va( "wz_acctFlags%d", idx ) ), 'r' )
			|| strstr( seen, va( "|%s|", id ) ) ) {
			continue;
		}
		Q_strcat( seen, sizeof( seen ), va( "|%s|", id ) );
		Q_strcat( ids, sizeof( ids ), va( "%s\"%s\"", n ? "," : "", id ) );
		n++;
	}
	Q_strcat( ids, sizeof( ids ), "]" );
	wz_set_local_players( wz, ids );
	if ( wz_debug && wz_debug->integer ) {
		Com_Printf( "Warpzone: local players %s\n", ids );
	}
}

/*
background: names, settings from the server, journals to the server
*/
static void *WZ_SyncThread( void *arg ) {
	char	*s, *list, id[64];
	int		i, ok;
	const char *p;

	(void)arg;
	s = wz_accounts_reconcile( NULL );
	ok = s != NULL;
	if ( s ) {
		wz_string_free( s );
	}
	list = wz_accounts_list();
	for ( p = list; p && ( p = strstr( p, "\"id\":" ) ) && !wzSyncQuit; p += 5 ) {
		WZ_JsonString( p, "id", id, sizeof( id ) );
		// the core keeps the newest of each settings value; nothing to ask here
		s = wz_sync_fetch( id, WZ_GAME_ID, NULL );
		if ( s ) {
			if ( strstr( s, "\"needs_prompt\":true" ) ) {
				wz_sync_resolve( id, WZ_GAME_ID, "newest", NULL );
			}
			wz_string_free( s );
		} else {
			ok = 0;
		}
	}
	if ( list ) {
		wz_string_free( list );
	}
	wzSyncFlush = 1;
	wzSyncChanged = 1;

	while ( !wzSyncQuit ) {
		if ( wzSyncFetch ) {
			// a seat picked this account: the server's copy of its settings
			Q_strncpyz( id, wzSyncFetchId, sizeof( id ) );
			wzSyncFetch = 0;
			wzSyncBusy = 1;
			s = wz_sync_fetch( id, WZ_GAME_ID, NULL );
			if ( s ) {
				if ( strstr( s, "\"needs_prompt\":true" ) ) {
					wz_sync_resolve( id, WZ_GAME_ID, "newest", NULL );
				}
				wz_string_free( s );
			}
			wzSyncBusy = 0;
		}
		if ( wzAchFlush ) {
			wzAchFlush = 0;
			wzSyncBusy = 1;
			wz_achievements_flush( WZ_GAME_ID, NULL );
			wzSyncBusy = 0;
		}
		if ( wzSyncFlush ) {
			wzSyncFlush = 0;
			wzSyncBusy = 1;
			if ( wzSyncNames || wzSyncOnline == 0 ) {
				// claim new names first: a journal goes to the server once its account is there
				wzSyncNames = 0;
				s = wz_accounts_reconcile( NULL );
				if ( s ) {
					wz_string_free( s );
				}
			}
			s = wz_sync_flush_all( NULL );
			ok = s != NULL;
			if ( s ) {
				wz_string_free( s );
			}
			wzSyncOnline = ok;
			wzSyncBusy = 0;
			wzSyncChanged = 1;
		}
		for ( i = 0; i < 10 && !wzSyncQuit && !wzSyncFlush && !wzSyncFetch && !wzAchFlush; i++ ) {
			usleep( 100000 );
		}
	}
	return NULL;
}

static void WZ_SyncFrame( void ) {
	static int	lastMask;
	int			i, mask = 0;

	// a seat dropped in or out while in a room: name the new list
	for ( i = 0; i < MAX_SPLITVIEW; i++ ) {
		if ( CL_WzLocalPlayerActive( i ) ) {
			mask |= 1 << i;
		}
	}
	if ( mask != lastMask ) {
		lastMask = mask;
		if ( wzInRoom ) {
			WZ_NameLocalPlayers();
		}
	}
	if ( wzSyncChanged ) {
		wzSyncChanged = 0;
		WZ_AcctList_f();
		if ( wzSyncOnline >= 0 ) {
			Cvar_Set( "wz_acctSync", wzSyncOnline ? "synced" : "offline" );
		}
		if ( wzInRoom ) {
			WZ_NameLocalPlayers();
		}
	}
}

/*
====================
Settings per account (docs/integration.md "Sync")

Each seat's game options and binds live in its account's sync store under
"settings" (queued at once, like the name/model/colour in _wz.player), so
they follow the player to every machine. Seat 1 also owns the keyboard and
mouse binds and the options that are not per player (fov, crosshair, mouse);
other seats carry those along untouched. Pad binds are stored as player 1's
keys ("JOY_A"), commands of the seat's own player marked with '@' ("+@attack").
Every two seconds: the account's stored copy changed (another machine, a new
account on the seat) -> onto the seat; the seat's settings changed -> stored.
====================
*/
#include "../client/keycodes.h"
char		*Key_GetBinding( int keynum );
void		Key_SetBinding( int keynum, const char *binding );
qboolean	Key_StringToKeynum( char *str, int keynums[2] );
char		*Key_KeynumToString( int keynum );

#define WZ_SETTINGS_MAX		24000

// per player (the seat's own copy: "2cl_run")
static const char *wzSeatOptions[] = {
	"cl_run", "cg_autoswitch", "cg_cyclePastGauntlet", "cg_drawGun", "cg_thirdPerson", "handicap", "color2",
	"cg_yawspeed", "cg_pitchspeed", "cg_yawspeedanalog", "cg_pitchspeedanalog",
	"in_joystickUseAnalog", "in_joystickThreshold", NULL
};
// seat 1's account only
static const char *wzGlobalOptions[] = {
	"sensitivity", "m_pitch", "m_yaw", "cl_freelook", "cg_fov", "cg_zoomFov", "cg_drawCrosshair",
	"cg_crosshairSize", "cg_drawCrosshairNames", "cg_simpleItems", "cg_marks", "cg_brassTime",
	"cg_forceModel", "cg_drawTeamOverlay", "cg_drawFPS", "cg_drawTimer", "cg_splitviewLayout", NULL
};

static char		wzSetAcct[MAX_SPLITVIEW + 1][64];	// the account the seat's state below belongs to
static unsigned	wzSetLocal[MAX_SPLITVIEW + 1];		// hash of the seat's settings when last stored/applied
static unsigned	wzSetStored[MAX_SPLITVIEW + 1];		// hash of the account's copy then
static int		wzSetNext;

static unsigned WZ_Hash( const char *s ) {
	unsigned h = 2166136261u;

	for ( ; s && *s; s++ ) {
		h = ( h ^ (byte)*s ) * 16777619u;
	}
	return h;
}

/*
the account of seat n: its own; seat 1 without one plays as the machine's current player
*/
static qboolean WZ_SeatAccount( int seat, char *out, int outSize ) {
	Q_strncpyz( out, WZ_SeatCvar( seat )->string, outSize );
	if ( !out[0] && seat == 1 ) {
		Q_strncpyz( out, Cvar_VariableString( "wz_acctActive" ), outSize );
		if ( !out[0] ) {
			Q_strncpyz( out, "primary", outSize );
		}
	}
	return out[0] != '\0';
}

// a JSON string (at its opening quote) into out, unescaped; returns the text after it
static const char *WZ_JsonReadString( const char *p, char *out, int outSize ) {
	int n = 0;

	out[0] = '\0';
	if ( *p != '"' ) {
		return NULL;
	}
	for ( p++; *p && *p != '"'; p++ ) {
		char c = *p;
		if ( c == '\\' && p[1] ) {
			p++;
			c = *p;
			if ( c == 'n' ) {
				c = '\n';
			} else if ( c == 't' ) {
				c = '\t';
			} else if ( c == 'u' ) {
				// only ASCII is ever written here
				c = (char)strtol( va( "%.4s", p + 1 ), NULL, 16 );
				p += 4;
			}
		}
		if ( n < outSize - 1 ) {
			out[n++] = c;
		}
	}
	out[n] = '\0';
	return *p ? p + 1 : p;
}

// next "key":"value" of a flat JSON object of strings; *pp starts at its '{'
static qboolean WZ_JsonObjectNext( const char **pp, char *key, int keySize, char *val, int valSize ) {
	const char *p = *pp;

	if ( !p ) {
		return qfalse;
	}
	while ( *p == '{' || *p == ',' || *p == ' ' || *p == '\n' || *p == '\r' || *p == '\t' ) {
		p++;
	}
	if ( *p != '"' ) {
		return qfalse;
	}
	p = WZ_JsonReadString( p, key, keySize );
	while ( p && ( *p == ' ' || *p == ':' ) ) {
		p++;
	}
	if ( !p || *p != '"' ) {
		return qfalse;
	}
	p = WZ_JsonReadString( p, val, valSize );
	*pp = p;
	return p != NULL;
}

// the length of the JSON object or array at p
static int WZ_JsonSpan( const char *p ) {
	const char	*s = p;
	int			depth = 0;
	qboolean	inString = qfalse;

	for ( ; *p; p++ ) {
		if ( inString ) {
			if ( *p == '\\' && p[1] ) {
				p++;
			} else if ( *p == '"' ) {
				inString = qfalse;
			}
		} else if ( *p == '"' ) {
			inString = qtrue;
		} else if ( *p == '{' || *p == '[' ) {
			depth++;
		} else if ( ( *p == '}' || *p == ']' ) && --depth == 0 ) {
			return p - s + 1;
		}
	}
	return 0;
}

static void WZ_JsonMember( char *out, int outSize, qboolean *first, const char *key, const char *value ) {
	Q_strcat( out, outSize, *first ? "\"" : ",\"" );
	WZ_JsonEscape( out, outSize, key );
	Q_strcat( out, outSize, "\":\"" );
	WZ_JsonEscape( out, outSize, value );
	Q_strcat( out, outSize, "\"" );
	*first = qfalse;
}

/*
is cmd ("+attack") one of every player's own commands ("+2attack")? Remembered, so that
the answer holds after the cgame is gone (the last save at quit)
*/
static qboolean WZ_PerPlayerCommand( const char *cmd ) {
	static char	known[256][32];
	static int	numKnown;
	int			i;

	for ( i = 0; i < numKnown; i++ ) {
		if ( !Q_stricmp( known[i], cmd ) ) {
			return qtrue;
		}
	}
	if ( !Cmd_Exists( Com_LocalPlayerCvarName( 1, cmd ) ) ) {
		return qfalse;
	}
	if ( numKnown < 256 && strlen( cmd ) < sizeof( known[0] ) ) {
		Q_strncpyz( known[numKnown++], cmd, sizeof( known[0] ) );
	}
	return qtrue;
}

/*
a bind of player p in its stored form: the player's own commands as "+@cmd" / "@cmd"
*/
static void WZ_BindStore( int p, const char *bind, char *out, int outSize ) {
	char		word[MAX_STRING_CHARS], *w, sign[2];
	const char	*s = bind, *body;
	int			n, pl;

	out[0] = '\0';
	while ( *s ) {
		// copy separators, then one command word
		while ( *s == ';' || *s == ' ' ) {
			Q_strcat( out, outSize, va( "%c", *s ) );
			s++;
		}
		for ( n = 0; s[n] && s[n] != ' ' && s[n] != ';' && n < (int)sizeof( word ) - 1; n++ ) {
			word[n] = s[n];
		}
		word[n] = '\0';
		if ( !n ) {
			break;
		}
		w = word;
		sign[0] = ( *w == '+' || *w == '-' ) ? *w : '\0';
		sign[1] = '\0';
		body = sign[0] ? w + 1 : w;
		pl = Com_LocalPlayerForCvarName( word );
		if ( p > 0 && pl == p ) {
			// "+5attack" of seat 5 -> "+@attack"
			body += ( p + 1 >= 10 ) ? 2 : 1;
			Q_strcat( out, outSize, va( "%s@%s", sign, body ) );
		} else if ( p == 0 && Com_LocalPlayerForCvarName( word ) == 0 && WZ_PerPlayerCommand( word ) ) {
			Q_strcat( out, outSize, va( "%s@%s", sign, body ) );
		} else {
			Q_strcat( out, outSize, word );
		}
		s += n;
		// the rest of this command (its arguments) as it is
		while ( *s && *s != ';' ) {
			Q_strcat( out, outSize, va( "%c", *s ) );
			s++;
		}
	}
}

static void WZ_BindLoad( int p, const char *stored, char *out, int outSize ) {
	const char *s;

	out[0] = '\0';
	for ( s = stored; *s; s++ ) {
		if ( *s == '@' ) {
			// "+@attack" -> "+5attack" (the '+' is already copied)
			if ( p > 0 ) {
				Q_strcat( out, outSize, va( "%d", p + 1 ) );
			}
			continue;
		}
		Q_strcat( out, outSize, va( "%c", *s ) );
	}
}

static qboolean WZ_IsSeatKey( int k, int p, qboolean pad ) {
	if ( pad ) {
		return Key_JoyPlayer( k ) == p;
	}
	return Key_JoyPlayer( k ) < 0 && k != K_ESCAPE && k != K_CONSOLE;
}

static void WZ_BindsJson( int p, qboolean pad, char *out, int outSize ) {
	char		bind[MAX_STRING_CHARS], name[64];
	const char	*b;
	qboolean	first = qtrue;
	int			k;

	Q_strcat( out, outSize, "{" );
	for ( k = 0; k < MAX_KEYS; k++ ) {
		if ( !WZ_IsSeatKey( k, p, pad ) ) {
			continue;
		}
		b = Key_GetBinding( k );
		if ( !b || !b[0] || !Q_stricmp( b, "toggleconsole" ) ) {
			continue;
		}
		WZ_BindStore( p, b, bind, sizeof( bind ) );
		Q_strncpyz( name, Key_KeynumToString( pad ? Key_JoyBase( k ) : k ), sizeof( name ) );
		WZ_JsonMember( out, outSize, &first, name, bind );
	}
	Q_strcat( out, outSize, "}" );
}

static void WZ_BindsApply( int p, qboolean pad, const char *obj ) {
	static qboolean	set[MAX_KEYS];
	char			name[64], stored[MAX_STRING_CHARS], bind[MAX_STRING_CHARS];
	const char		*q = obj, *b;
	int				keys[2], k, n = 0;

	Com_Memset( set, 0, sizeof( set ) );
	while ( WZ_JsonObjectNext( &q, name, sizeof( name ), stored, sizeof( stored ) ) ) {
		if ( !Key_StringToKeynum( name, keys ) || keys[0] < 0 ) {
			continue;
		}
		k = pad ? Key_JoyForPlayer( keys[0], p ) : keys[0];
		if ( k < 0 || k >= MAX_KEYS || !WZ_IsSeatKey( k, p, pad ) ) {
			continue;
		}
		WZ_BindLoad( p, stored, bind, sizeof( bind ) );
		b = Key_GetBinding( k );
		if ( !b || strcmp( b, bind ) ) {
			Key_SetBinding( k, bind );
		}
		set[k] = qtrue;
		n++;
	}
	if ( !n ) {
		return;	// nothing stored: leave the seat's binds alone
	}
	// the account's binds are all of them: unbind the rest
	for ( k = 0; k < MAX_KEYS; k++ ) {
		if ( set[k] || !WZ_IsSeatKey( k, p, pad ) ) {
			continue;
		}
		b = Key_GetBinding( k );
		if ( b && b[0] && Q_stricmp( b, "toggleconsole" ) ) {
			Key_SetBinding( k, "" );
		}
	}
}

static void WZ_OptionsJson( int p, const char **names, char *out, int outSize ) {
	qboolean	first = qtrue;
	const char	*cv;
	int			i;

	Q_strcat( out, outSize, "{" );
	for ( i = 0; names[i]; i++ ) {
		cv = Com_LocalPlayerCvarName( p, names[i] );
		if ( Cvar_Flags( cv ) & CVAR_NONEXISTENT ) {
			continue;
		}
		WZ_JsonMember( out, outSize, &first, names[i], Cvar_VariableString( cv ) );
	}
	Q_strcat( out, outSize, "}" );
}

static void WZ_OptionsApply( int p, const char **names, const char *obj ) {
	char		name[64], value[MAX_CVAR_VALUE_STRING];
	const char	*q = obj, *cv;
	int			i;

	while ( WZ_JsonObjectNext( &q, name, sizeof( name ), value, sizeof( value ) ) ) {
		for ( i = 0; names[i] && Q_stricmp( names[i], name ); i++ ) {
		}
		if ( !names[i] ) {
			continue;	// only what we store ourselves
		}
		cv = Com_LocalPlayerCvarName( p, names[i] );
		if ( strcmp( Cvar_VariableString( cv ), value ) ) {
			Cvar_Set( cv, value );
		}
	}
}

/*
the seat's settings as stored for its account; other seats than 1 keep the
account's keyboard binds and global options from the stored copy
*/
static void WZ_SettingsBuild( int seat, const char *stored, char *out, int outSize ) {
	const char	*q;
	int			p = seat - 1, len;

	Q_strncpyz( out, "{\"v\":1,\"opt\":", outSize );
	WZ_OptionsJson( p, wzSeatOptions, out, outSize );
	Q_strcat( out, outSize, ",\"pad\":" );
	WZ_BindsJson( p, qtrue, out, outSize );
	if ( seat == 1 ) {
		Q_strcat( out, outSize, ",\"global\":" );
		WZ_OptionsJson( 0, wzGlobalOptions, out, outSize );
		Q_strcat( out, outSize, ",\"keys\":" );
		WZ_BindsJson( 0, qfalse, out, outSize );
	} else {
		static const char *carry[] = { "global", "keys" };
		int i;
		for ( i = 0; i < 2; i++ ) {
			q = WZ_JsonFind( stored, carry[i] );
			if ( q && *q == '{' && ( len = WZ_JsonSpan( q ) ) > 0 && (int)strlen( out ) + len + 16 < outSize ) {
				Q_strcat( out, outSize, va( ",\"%s\":", carry[i] ) );
				strncat( out, q, len );
			}
		}
	}
	Q_strcat( out, outSize, "}" );
}

static void WZ_SettingsApply( int seat, const char *stored ) {
	const char *q;

	if ( ( q = WZ_JsonFind( stored, "opt" ) ) != NULL && *q == '{' ) {
		WZ_OptionsApply( seat - 1, wzSeatOptions, q );
	}
	if ( ( q = WZ_JsonFind( stored, "pad" ) ) != NULL && *q == '{' ) {
		WZ_BindsApply( seat - 1, qtrue, q );
	}
	if ( seat == 1 ) {
		if ( ( q = WZ_JsonFind( stored, "global" ) ) != NULL && *q == '{' ) {
			WZ_OptionsApply( 0, wzGlobalOptions, q );
		}
		if ( ( q = WZ_JsonFind( stored, "keys" ) ) != NULL && *q == '{' ) {
			WZ_BindsApply( 0, qfalse, q );
		}
	}
}

static void WZ_SettingsStore( int seat, const char *acct, const char *json ) {
	char *s;

	if ( wz_sync_set( acct, WZ_GAME_ID, "settings", json, 1 ) != 0 ) {
		Com_Printf( S_COLOR_YELLOW "Warpzone: could not store the settings of player %d: %s\n", seat, wz_last_error() );
		return;
	}
	wzSetLocal[seat] = WZ_Hash( json );
	s = wz_sync_get( acct, WZ_GAME_ID, "settings" );
	wzSetStored[seat] = WZ_Hash( s );
	if ( s ) {
		wz_string_free( s );
	}
	if ( wz_debug && wz_debug->integer ) {
		Com_Printf( "Warpzone: settings of player %d stored for %s (%d bytes)\n", seat, acct, (int)strlen( json ) );
	}
	wzSyncFlush = 1;
}

static void WZ_SettingsFrame( qboolean force ) {
	static char	cur[WZ_SETTINGS_MAX];
	char		acct[64], seen[MAX_SPLITVIEW + 1][64];
	char		*stored;
	unsigned	hs;
	int			seat, i;
	qboolean	fresh, dup;

	if ( !force && Sys_Milliseconds() < wzSetNext ) {
		return;
	}
	wzSetNext = Sys_Milliseconds() + 2000;
	if ( Cvar_VariableIntegerValue( "wz_settingsSync" ) == 0 ) {
		return;
	}
	for ( seat = 1; seat <= MAX_SPLITVIEW; seat++ ) {
		seen[seat][0] = '\0';
		if ( !WZ_SeatAccount( seat, acct, sizeof( acct ) ) ) {
			wzSetAcct[seat][0] = '\0';
			continue;
		}
		for ( dup = qfalse, i = 1; i < seat; i++ ) {
			dup |= !strcmp( seen[i], acct );
		}
		if ( dup ) {
			continue;	// one account on two seats: the first one's
		}
		Q_strncpyz( seen[seat], acct, sizeof( seen[seat] ) );
		stored = wz_sync_get( acct, WZ_GAME_ID, "settings" );
		if ( !stored ) {
			continue;
		}
		hs = WZ_Hash( stored );
		fresh = strcmp( wzSetAcct[seat], acct ) != 0;
		if ( fresh || hs != wzSetStored[seat] ) {
			// a new account on the seat, or its copy changed elsewhere: onto the seat
			Q_strncpyz( wzSetAcct[seat], acct, sizeof( wzSetAcct[seat] ) );
			if ( stored[0] == '{' ) {
				WZ_SettingsApply( seat, stored );
				WZ_SettingsBuild( seat, stored, cur, sizeof( cur ) );
				wzSetLocal[seat] = WZ_Hash( cur );
				wzSetStored[seat] = hs;
				if ( wz_debug && wz_debug->integer ) {
					Com_Printf( "Warpzone: settings of %s applied to player %d\n", acct, seat );
				}
			} else {
				// nothing stored yet: what the seat has now becomes the account's
				WZ_SettingsBuild( seat, stored, cur, sizeof( cur ) );
				WZ_SettingsStore( seat, acct, cur );
			}
		} else {
			WZ_SettingsBuild( seat, stored, cur, sizeof( cur ) );
			if ( WZ_Hash( cur ) != wzSetLocal[seat] ) {
				WZ_SettingsStore( seat, acct, cur );
			}
		}
		wz_string_free( stored );
	}
}

// console: wz_settings [seat] - what the seat's account has stored
static void WZ_Settings_f( void ) {
	char	acct[64], *s;
	int		seat = Cmd_Argc() > 1 ? atoi( Cmd_Argv( 1 ) ) : 1;

	if ( seat < 1 || seat > MAX_SPLITVIEW || !WZ_SeatAccount( seat, acct, sizeof( acct ) ) ) {
		Com_Printf( "player %d has no account\n", seat );
		return;
	}
	WZ_SettingsFrame( qtrue );
	s = wz_sync_get( acct, WZ_GAME_ID, "settings" );
	Com_Printf( "%s: %s\n", acct, s ? s : wz_last_error() );
	if ( s ) {
		wz_string_free( s );
	}
}

/*
====================
Replays (docs/kit.md "Replays")

Every match this machine plays is recorded as an engine demo; at its end the
demo goes into <home>/replays/quake-iii-arena/<started>.<demo ext> next to a
.wzreplay of the same name, which the launcher lists and charts. The
.wzreplay's game is the scoreboard (frags per seat, 10 ticks a second):
inputs are frag deltas, events the frags ("frag": seat, victim, weapon) and
the final scoreboard ("result" per seat), stats "frags.p<n>". It holds no
names but the header's participants; the demo stays on this machine.
`--warpzone-replay <file>` plays the demo next to the file.
The cgame reports what it sees (CG_WZ_EVENT), so guests record too.
====================
*/
#define WZ_RP_MAX		64		// seats in one replay
#define WZ_RP_TICK		100		// ms
#define WZ_RP_RESULTS	9

typedef struct {
	int		client;
	int		team;
	int		bot;			// skill, 0 = human
	int		seat;			// local seat 1..12, 0 = another machine
	char	name[64];
	int		result[WZ_RP_RESULTS];	// score place accuracy impressive excellent gauntlet defend assist captures
	int		perfect;
	qboolean hasResult;
} wzRpPlayer_t;

typedef struct {
	int		ms;
	int		killer, victim, mod;	// replay seats, -1 = the world
} wzRpFrag_t;

static struct {
	qboolean		active;
	qboolean		ended;
	int				startMs, endMs, stopAt;
	int64_t			started;
	char			demo[MAX_QPATH];
	char			map[MAX_QPATH];
	int				gametype;
	int				numPlayers;
	wzRpPlayer_t	players[WZ_RP_MAX];
	int				clientSeat[WZ_RP_MAX];
	wzRpFrag_t		*frags;
	int				numFrags, maxFrags;
	qboolean		recordPending;
} wzRp;

static struct {
	int		n;
	int		score[WZ_RP_MAX];
} wzRpSim;

static char		wzWatchFile[MAX_OSPATH];	// --warpzone-replay
static int		wzWatchState;				// 1: start the demo, 2: playing
static cvar_t	*wz_replays;

static const char *wzRpWeapons[] = {
	"unknown", "shotgun", "gauntlet", "machinegun", "grenade", "grenade-splash", "rocket", "rocket-splash",
	"plasma", "plasma-splash", "railgun", "lightning", "bfg", "bfg-splash", "water", "slime", "lava", "crush",
	"telefrag", "falling", "suicide", "target-laser", "trigger-hurt", "nail", "chaingun", "proximity-mine",
	"kamikaze", "juiced", "grapple"
};

static size_t WZ_RpSnapshot( void *user, uint8_t *buf, size_t cap ) {
	size_t	size = 4 + wzRpSim.n * 4;
	int		i;

	(void)user;
	if ( buf && cap >= size ) {
		for ( i = -1; i < wzRpSim.n; i++ ) {
			int v = i < 0 ? wzRpSim.n : wzRpSim.score[i];
			uint8_t *b = buf + 4 + i * 4;
			b[0] = v & 255; b[1] = ( v >> 8 ) & 255; b[2] = ( v >> 16 ) & 255; b[3] = ( v >> 24 ) & 255;
		}
	}
	return size;
}

static int WZ_RpGet( const uint8_t *b ) {
	return (int)( b[0] | ( b[1] << 8 ) | ( b[2] << 16 ) | ( (unsigned)b[3] << 24 ) );
}

static int WZ_RpRestore( void *user, const uint8_t *state, size_t len ) {
	int i, n;

	(void)user;
	if ( len < 4 || ( n = WZ_RpGet( state ) ) < 0 || n > WZ_RP_MAX || len < (size_t)( 4 + n * 4 ) ) {
		return -1;
	}
	wzRpSim.n = n;
	for ( i = 0; i < n; i++ ) {
		wzRpSim.score[i] = WZ_RpGet( state + 4 + i * 4 );
	}
	return 0;
}

static void WZ_RpStep( void *user, uint64_t tick, const wz_replay_input *inputs, size_t n ) {
	size_t i;

	(void)user; (void)tick;
	for ( i = 0; i < n; i++ ) {
		if ( inputs[i].seat < (uint32_t)wzRpSim.n && inputs[i].len >= 2 ) {
			wzRpSim.score[inputs[i].seat] += (short)( inputs[i].data[0] | ( inputs[i].data[1] << 8 ) );
		}
	}
}

static uint64_t WZ_RpChecksum( void *user ) {
	uint8_t		buf[4 + WZ_RP_MAX * 4];
	uint64_t	h = 1469598103934665603ULL;
	size_t		i, n = WZ_RpSnapshot( user, buf, sizeof( buf ) );

	for ( i = 0; i < n; i++ ) {
		h = ( h ^ buf[i] ) * 1099511628211ULL;
	}
	return h;
}

static const wz_replay_game wzRpGame = { NULL, WZ_RpSnapshot, WZ_RpRestore, WZ_RpStep, WZ_RpChecksum, NULL };

static void WZ_MkdirP( const char *path ) {
	char	buf[MAX_OSPATH], *s;

	Q_strncpyz( buf, path, sizeof( buf ) );
	for ( s = buf + 1; *s; s++ ) {
		if ( *s == '/' || *s == '\\' ) {
			char c = *s;
			*s = '\0';
			Sys_Mkdir( buf );
			*s = c;
		}
	}
	Sys_Mkdir( buf );
}

static qboolean WZ_MoveFile( const char *from, const char *to ) {
	FILE	*in, *out;
	char	buf[16384];
	size_t	n;
	qboolean ok = qtrue;

	if ( rename( from, to ) == 0 ) {
		return qtrue;
	}
	in = Sys_FOpen( from, "rb" );
	if ( !in ) {
		return qfalse;
	}
	out = Sys_FOpen( to, "wb" );
	if ( !out ) {
		fclose( in );
		return qfalse;
	}
	while ( ( n = fread( buf, 1, sizeof( buf ), in ) ) > 0 ) {
		ok &= fwrite( buf, 1, n, out ) == n;
	}
	fclose( in );
	ok &= fclose( out ) == 0;
	if ( ok ) {
		remove( from );
	}
	return ok;
}

static const char *WZ_DemoPath( const char *name ) {
	return FS_BuildOSPath( Cvar_VariableString( "fs_homepath" ), FS_GetCurrentGameDir(),
		va( "demos/%s.%s", name, Cvar_VariableString( "com_demoext" ) ) );
}

// an int64 as text (mingw's printf may not know %lld)
static const char *WZ_I64( int64_t v ) {
	static char	buf[4][24];
	static int	which;
	char		tmp[24], *out = buf[which++ & 3];
	int			n = 0, i = 0;
	uint64_t	u = v < 0 ? (uint64_t)( -v ) : (uint64_t)v;

	do {
		tmp[n++] = '0' + (int)( u % 10 );
		u /= 10;
	} while ( u && n < 22 );
	if ( v < 0 ) {
		out[i++] = '-';
	}
	while ( n ) {
		out[i++] = tmp[--n];
	}
	out[i] = '\0';
	return out;
}

static int WZ_RpSeat( int client ) {
	if ( client < 0 || client >= WZ_RP_MAX ) {
		return -1;
	}
	return wzRp.clientSeat[client];
}

static void WZ_ReplayReset( void ) {
	int i;

	wzRp.active = qfalse;
	wzRp.ended = qfalse;
	wzRp.stopAt = 0;
	wzRp.endMs = 0;
	wzRp.numPlayers = 0;
	wzRp.numFrags = 0;
	wzRp.recordPending = qfalse;
	for ( i = 0; i < WZ_RP_MAX; i++ ) {
		wzRp.clientSeat[i] = -1;
	}
}

// up to max integers from s; *rest: what follows them
static int WZ_Ints( const char *s, int *out, int max, const char **rest ) {
	char	*end;
	int		n = 0;

	while ( n < max ) {
		long v = strtol( s, &end, 10 );
		if ( end == s ) {
			break;
		}
		out[n++] = (int)v;
		s = end;
	}
	while ( *s == ' ' ) {
		s++;
	}
	if ( rest ) {
		*rest = s;
	}
	return n;
}

static void WZ_ReplayStart( const char *args ) {
	char	map[MAX_QPATH];
	qtime_t now;

	WZ_ReplayReset();
	if ( wz_replays && !wz_replays->integer ) {
		return;
	}
	if ( sscanf( args, "%63s %d", map, &wzRp.gametype ) != 2 ) {
		return;
	}
	COM_StripExtension( COM_SkipPath( map ), wzRp.map, sizeof( wzRp.map ) );
	wzRp.active = qtrue;
	wzRp.startMs = Sys_Milliseconds();
	wzRp.started = (int64_t)time( NULL );
	Com_RealTime( &now );
	Com_sprintf( wzRp.demo, sizeof( wzRp.demo ), "wz-%04d%02d%02d-%02d%02d%02d-%s", 1900 + now.tm_year, 1 + now.tm_mon,
		now.tm_mday, now.tm_hour, now.tm_min, now.tm_sec, wzRp.map );
	wzRp.recordPending = qtrue;	// next frame, outside the cgame call

	// recordings of matches that never ended here (the game was killed): gone
	{
		char	dir[MAX_OSPATH], **list;
		int		n, i;
		Q_strncpyz( dir, FS_BuildOSPath( Cvar_VariableString( "fs_homepath" ), FS_GetCurrentGameDir(), "demos" ), sizeof( dir ) );
		if ( ( list = Sys_ListFiles( dir, Cvar_VariableString( "com_demoext" ), NULL, &n, qfalse ) ) != NULL ) {
			for ( i = 0; i < n; i++ ) {
				if ( !Q_stricmpn( list[i], "wz-", 3 ) ) {
					remove( va( "%s/%s", dir, list[i] ) );
				}
			}
			Sys_FreeFileList( list );
		}
	}
}

// player <client> <team> <bot skill> <local player 0..11 or -1> <name>
static void WZ_ReplayPlayer( const char *args ) {
	wzRpPlayer_t	*pl;
	const char		*name;
	int				v[4], client, seat;

	if ( WZ_Ints( args, v, 4, &name ) != 4 ) {
		return;
	}
	client = v[0];
	if ( !wzRp.active || client < 0 || client >= WZ_RP_MAX ) {
		return;
	}
	seat = wzRp.clientSeat[client];
	if ( seat < 0 ) {
		if ( wzRp.numPlayers >= WZ_RP_MAX ) {
			return;
		}
		seat = wzRp.clientSeat[client] = wzRp.numPlayers++;
		Com_Memset( &wzRp.players[seat], 0, sizeof( wzRp.players[seat] ) );
	}
	pl = &wzRp.players[seat];
	pl->client = client;
	pl->team = v[1];
	pl->bot = v[2];
	pl->seat = v[3] + 1;
	Q_strncpyz( pl->name, name, sizeof( pl->name ) );
	Q_CleanStr( pl->name );
}

static void WZ_ReplayFrag( const char *args ) {
	wzRpFrag_t	*f;
	int			v[3];

	if ( !wzRp.active || wzRp.ended || WZ_Ints( args, v, 3, NULL ) != 3 ) {
		return;
	}
	if ( wzRp.numFrags >= wzRp.maxFrags ) {
		wzRp.maxFrags = wzRp.maxFrags ? wzRp.maxFrags * 2 : 256;
		wzRp.frags = realloc( wzRp.frags, wzRp.maxFrags * sizeof( *wzRp.frags ) );
		if ( !wzRp.frags ) {
			wzRp.maxFrags = wzRp.numFrags = 0;
			return;
		}
	}
	f = &wzRp.frags[wzRp.numFrags];
	f->ms = Sys_Milliseconds() - wzRp.startMs;
	f->killer = WZ_RpSeat( v[0] );
	f->victim = WZ_RpSeat( v[1] );
	f->mod = v[2];
	if ( f->victim >= 0 ) {
		wzRp.numFrags++;
	}
}

// result <client> <score> <place> <accuracy> <impressive> <excellent> <gauntlet> <defend> <assist> <captures> <perfect>
static void WZ_ReplayResult( const char *args ) {
	wzRpPlayer_t	*pl;
	int				v[WZ_RP_RESULTS + 2], seat, i;

	if ( WZ_Ints( args, v, WZ_RP_RESULTS + 2, NULL ) != WZ_RP_RESULTS + 2 ) {
		return;
	}
	seat = WZ_RpSeat( v[0] );
	if ( !wzRp.active || seat < 0 ) {
		return;
	}
	pl = &wzRp.players[seat];
	for ( i = 0; i < WZ_RP_RESULTS; i++ ) {
		pl->result[i] = v[1 + i];
	}
	pl->perfect = v[1 + WZ_RP_RESULTS];
	pl->hasResult = qtrue;
}

// the server account id of a local account, 0 if it has none
static int64_t WZ_ServerAccountId( const char *acct ) {
	char	*json;
	int64_t	id = 0;
	int		idx = WZ_AcctIndex( acct );

	if ( idx < 0 && !Q_stricmp( acct, "primary" ) ) {
		idx = 0;
	}
	if ( idx < 0 || !( json = wz_accounts_get( idx ) ) ) {
		return 0;
	}
	if ( WZ_JsonFind( json, "account_id" ) ) {
		id = strtoll( WZ_JsonFind( json, "account_id" ), NULL, 10 );
	}
	wz_string_free( json );
	return id;
}

static void WZ_ReplayWrite( const char *file, int durationMs ) {
	static char			header[32768];
	char				path[MAX_OSPATH];
	char				acct[64], ev[512];
	wz_replay_writer	*w;
	wzRpPlayer_t		*pl;
	char				*done;
	int					i, t, ticks, f = 0, frags[WZ_RP_MAX];
	short				delta[WZ_RP_MAX];
	int64_t				aid;
	qboolean			team = wzRp.gametype >= 3;

	Q_strncpyz( path, file, sizeof( path ) );	// va() is used below

	Com_sprintf( header, sizeof( header ), "{\"game\":\"%s\",\"game_version\":\"%s\",\"build\":\"%s\",", WZ_GAME_ID, WZ_VERSION, WZ_VERSION );
	if ( wzModHash[0] ) {
		Q_strcat( header, sizeof( header ), va( "\"lockfile\":\"%s\",", wzModHash ) );
	}
	Q_strcat( header, sizeof( header ), va( "\"seed\":0,\"tick_rate\":%d,\"started\":%s,\"seats\":[", 1000 / WZ_RP_TICK, WZ_I64( wzRp.started ) ) );
	for ( i = 0; i < wzRp.numPlayers; i++ ) {
		pl = &wzRp.players[i];
		Q_strcat( header, sizeof( header ), va( "%s{\"seat\":%d,", i ? "," : "", i ) );
		if ( team && ( pl->team == 1 || pl->team == 2 ) ) {
			Q_strcat( header, sizeof( header ), va( "\"team\":%d,", pl->team ) );
		}
		Q_strcat( header, sizeof( header ), va( "\"bot\":%s}", pl->bot ? "true" : "false" ) );
	}
	Q_strcat( header, sizeof( header ), "],\"participants\":[" );
	for ( i = 0; i < wzRp.numPlayers; i++ ) {
		pl = &wzRp.players[i];
		Q_strcat( header, sizeof( header ), va( "%s{\"seat\":%d,", i ? "," : "", i ) );
		if ( pl->seat > 0 && !pl->bot && WZ_SeatAccount( pl->seat, acct, sizeof( acct ) ) && ( aid = WZ_ServerAccountId( acct ) ) > 0 ) {
			Q_strcat( header, sizeof( header ), va( "\"account\":%s,", WZ_I64( aid ) ) );
		}
		Q_strcat( header, sizeof( header ), "\"name\":\"" );
		WZ_JsonEscape( header, sizeof( header ), pl->name[0] ? pl->name : "Player" );
		Q_strcat( header, sizeof( header ), "\"}" );
	}
	Q_strcat( header, sizeof( header ), "],\"stats\":[" );
	for ( i = 0; i < wzRp.numPlayers; i++ ) {
		Q_strcat( header, sizeof( header ), va( "%s{\"key\":\"frags.p%d\"}", i ? "," : "", i + 1 ) );
	}
	Q_strcat( header, sizeof( header ), "]}" );

	Com_Memset( &wzRpSim, 0, sizeof( wzRpSim ) );
	wzRpSim.n = wzRp.numPlayers;
	w = wz_replay_writer_create( path, header, NULL, &wzRpGame, NULL );
	if ( !w ) {
		Com_Printf( S_COLOR_YELLOW "Warpzone: no replay: %s\n", wz_last_error() );
		return;
	}
	ticks = durationMs / WZ_RP_TICK + 1;
	Com_Memset( frags, 0, sizeof( frags ) );
	for ( t = 0; t < ticks; t++ ) {
		wz_replay_input	in[WZ_RP_MAX];
		uint8_t			bytes[WZ_RP_MAX][2];
		int				n = 0;

		if ( t == 0 ) {
			Com_sprintf( ev, sizeof( ev ), "{\"map\":\"%s\",\"gametype\":%d,\"players\":%d}", wzRp.map, wzRp.gametype, wzRp.numPlayers );
			if ( wz_replay_writer_event( w, "match", ev ) != 0 ) {
				// a map name that is not an id
				wz_replay_writer_event( w, "match", va( "{\"gametype\":%d,\"players\":%d}", wzRp.gametype, wzRp.numPlayers ) );
			}
		}
		Com_Memset( delta, 0, sizeof( delta ) );
		for ( ; f < wzRp.numFrags && wzRp.frags[f].ms < ( t + 1 ) * WZ_RP_TICK; f++ ) {
			wzRpFrag_t *fr = &wzRp.frags[f];
			const char *weapon = ( fr->mod >= 0 && fr->mod < (int)ARRAY_LEN( wzRpWeapons ) ) ? wzRpWeapons[fr->mod] : "unknown";
			if ( fr->killer >= 0 && fr->killer != fr->victim ) {
				delta[fr->killer]++;
				Com_sprintf( ev, sizeof( ev ), "{\"seat\":%d,\"victim\":%d,\"weapon\":\"%s\"}", fr->killer, fr->victim, weapon );
			} else {
				delta[fr->victim]--;
				Com_sprintf( ev, sizeof( ev ), "{\"victim\":%d,\"weapon\":\"%s\"}", fr->victim, weapon );
			}
			wz_replay_writer_event( w, "frag", ev );
		}
		for ( i = 0; i < wzRp.numPlayers; i++ ) {
			if ( delta[i] ) {
				bytes[n][0] = delta[i] & 255;
				bytes[n][1] = ( delta[i] >> 8 ) & 255;
				in[n].seat = i;
				in[n].data = bytes[n];
				in[n].len = 2;
				wz_replay_writer_input( w, i, bytes[n], 2 );
				n++;
			}
		}
		WZ_RpStep( NULL, t, in, n );
		for ( i = 0; i < wzRp.numPlayers; i++ ) {
			if ( t == 0 || wzRpSim.score[i] != frags[i] ) {
				frags[i] = wzRpSim.score[i];
				wz_replay_writer_stat( w, va( "frags.p%d", i + 1 ), frags[i] );
			}
		}
		if ( t == ticks - 1 ) {
			for ( i = 0; i < wzRp.numPlayers; i++ ) {
				pl = &wzRp.players[i];
				if ( !pl->hasResult ) {
					continue;
				}
				Com_sprintf( ev, sizeof( ev ), "{\"seat\":%d,\"score\":%d,\"place\":%d,\"accuracy\":%d,\"impressive\":%d,\"excellent\":%d,"
					"\"gauntlet\":%d,\"defend\":%d,\"assist\":%d,\"captures\":%d,\"perfect\":%s}", i, pl->result[0], pl->result[1],
					pl->result[2], pl->result[3], pl->result[4], pl->result[5], pl->result[6], pl->result[7], pl->result[8],
					pl->perfect ? "true" : "false" );
				wz_replay_writer_event( w, "result", ev );
			}
		}
		wz_replay_writer_end_tick( w, &wzRpGame, NULL );
	}
	done = wz_replay_writer_finish( w );
	Com_Printf( "Warpzone: replay %s (%s)\n", path, done ? done : wz_last_error() );
	if ( done ) {
		wz_string_free( done );
	}
}

/*
only the newest wz_replayKeep replays stay (with their demos)
*/
static int WZ_CompareNames( const void *a, const void *b ) {
	const char *x = *(const char **)a, *y = *(const char **)b;
	size_t lx = strlen( x ), ly = strlen( y );

	return lx != ly ? ( lx < ly ? -1 : 1 ) : strcmp( x, y );	// timestamps: shorter is older
}

static void WZ_ReplayPrune( const char *dir ) {
	char	**list, base[MAX_OSPATH];
	int		n, i, keep = Cvar_VariableIntegerValue( "wz_replayKeep" );

	if ( keep <= 0 || !( list = Sys_ListFiles( dir, ".wzreplay", NULL, &n, qfalse ) ) ) {
		return;
	}
	qsort( list, n, sizeof( char * ), WZ_CompareNames );
	for ( i = 0; i < n - keep; i++ ) {
		COM_StripExtension( list[i], base, sizeof( base ) );
		remove( va( "%s/%s.wzreplay", dir, base ) );
		remove( va( "%s/%s.%s", dir, base, Cvar_VariableString( "com_demoext" ) ) );
	}
	Sys_FreeFileList( list );
}

static void WZ_ReplayFinish( void ) {
	char	name[MAX_QPATH], demo[MAX_OSPATH], dir[MAX_OSPATH], base[MAX_OSPATH], to[MAX_OSPATH];
	int		duration, n;
	FILE	*f;

	if ( !wzRp.active ) {
		return;
	}
	wzRp.active = qfalse;
	if ( CL_WzDemoRecording( name, sizeof( name ) ) && !strcmp( name, wzRp.demo ) ) {
		Cbuf_ExecuteText( EXEC_NOW, "stoprecord\n" );
	}
	duration = ( wzRp.endMs ? wzRp.endMs : Sys_Milliseconds() ) - wzRp.startMs;
	Q_strncpyz( demo, WZ_DemoPath( wzRp.demo ), sizeof( demo ) );
	if ( !( f = Sys_FOpen( demo, "rb" ) ) ) {
		return;	// never recorded (a demo was being recorded already)
	}
	fclose( f );
	if ( duration < 15000 || !wzRp.numPlayers ) {
		remove( demo );	// a map loaded and left at once: no replay
		return;
	}
	Com_sprintf( dir, sizeof( dir ), "%s/replays/%s", WZ_DataDir(), WZ_GAME_ID );
	WZ_MkdirP( dir );
	Com_sprintf( base, sizeof( base ), "%s/%s", dir, WZ_I64( wzRp.started ) );
	for ( n = 1; ( f = Sys_FOpen( va( "%s.wzreplay", base ), "rb" ) ) != NULL && n < 100; n++ ) {
		fclose( f );
		Com_sprintf( base, sizeof( base ), "%s/%s-%d", dir, WZ_I64( wzRp.started ), n );
	}
	Com_sprintf( to, sizeof( to ), "%s.%s", base, Cvar_VariableString( "com_demoext" ) );
	if ( !WZ_MoveFile( demo, to ) ) {
		Com_Printf( S_COLOR_YELLOW "Warpzone: could not move the demo to %s\n", to );
		return;
	}
	WZ_ReplayWrite( va( "%s.wzreplay", base ), duration );
	WZ_ReplayPrune( dir );
}

static void WZ_ReplayFrame( void ) {
	char	map[MAX_QPATH], name[MAX_QPATH];
	int		st = CL_WzMatchState( map, sizeof( map ) );

	// --warpzone-replay: the demo next to the file, once the game is up
	if ( wzWatchState == 1 && Sys_Milliseconds() > 500 ) {
		char demo[MAX_OSPATH], *dot;
		FILE *f;
		wzWatchState = 2;
		Q_strncpyz( demo, wzWatchFile, sizeof( demo ) );
		dot = strrchr( demo, '.' );
		if ( dot && dot > strrchr( demo, '/' ) ) {
			*dot = '\0';
		}
		Q_strcat( demo, sizeof( demo ), va( ".%s", Cvar_VariableString( "com_demoext" ) ) );
		if ( !( f = Sys_FOpen( demo, "rb" ) ) ) {
			Com_Error( ERR_DROP, "%s", T( "q3-replay-missing", "The recording of this replay is only on the device that played it." ) );
		}
		fclose( f );
		Com_Printf( "Warpzone: watching %s\n", demo );
		Cbuf_ExecuteText( EXEC_APPEND, va( "demo \"%s\"\n", demo ) );
		return;
	}
	if ( !wzRp.active ) {
		return;
	}
	if ( wzRp.recordPending && st == 1 ) {
		wzRp.recordPending = qfalse;
		if ( CL_WzDemoRecording( name, sizeof( name ) ) ) {
			wzRp.active = qfalse;	// the player records a demo themselves
			return;
		}
		Cbuf_ExecuteText( EXEC_NOW, va( "record %s\n", wzRp.demo ) );
		if ( !CL_WzDemoRecording( NULL, 0 ) ) {
			wzRp.active = qfalse;
		}
		return;
	}
	if ( st != 1 || Q_stricmp( COM_SkipPath( map ), va( "%s.bsp", wzRp.map ) ) ) {
		WZ_ReplayFinish();	// left or another map: what there is
	} else if ( wzRp.stopAt && Sys_Milliseconds() > wzRp.stopAt ) {
		WZ_ReplayFinish();
	}
}

/*
the cgame's match events and achievements
*/
int NET_WZ_Event( int localPlayerNum, const char *kind, const char *args ) {
	char	acct[64];
	int		r;

	if ( !kind || !args || CL_WzMatchState( NULL, 0 ) == 2 || wzWatchFile[0] || wzSpectating ) {
		return 0;	// watching a replay or a match online earns and records nothing
	}
	if ( !strcmp( kind, "start" ) ) {
		WZ_ReplayFinish();
		WZ_ReplayStart( args );
	} else if ( !strcmp( kind, "player" ) ) {
		WZ_ReplayPlayer( args );
	} else if ( !strcmp( kind, "frag" ) ) {
		WZ_ReplayFrag( args );
	} else if ( !strcmp( kind, "result" ) ) {
		WZ_ReplayResult( args );
	} else if ( !strcmp( kind, "restart" ) ) {
		wzRp.numFrags = 0;	// warmup over: the match starts again
	} else if ( !strcmp( kind, "end" ) ) {
		if ( wzRp.active && !wzRp.ended ) {
			wzRp.ended = qtrue;
			wzRp.endMs = Sys_Milliseconds();
			wzRp.stopAt = wzRp.endMs + 6000;	// the scoreboard a moment longer in the demo
		}
		return wzInRoom ? 1 : 0;	// online
	} else if ( !strcmp( kind, "ach" ) ) {
		if ( localPlayerNum < 0 || localPlayerNum >= MAX_SPLITVIEW || !WZ_SeatAccount( localPlayerNum + 1, acct, sizeof( acct ) ) ) {
			return 0;	// guests earn nothing
		}
		r = wz_achievement_unlock( WZ_GAME_ID, acct, args );
		if ( r < 0 ) {
			Com_Printf( S_COLOR_YELLOW "Warpzone: achievement %s: %s\n", args, wz_last_error() );
			return 0;
		}
		if ( r == 1 ) {
			Com_Printf( "Warpzone: player %d earned %s\n", localPlayerNum + 1, args );
			wzAchFlush = 1;
		}
		return r == 1;
	}
	return 0;
}

static void WZ_ReplayInit( void ) {
	char	buf[MAX_OSPATH * 2];

	WZ_ReplayReset();
	wz_replays = Cvar_Get( "wz_replays", "1", CVAR_ARCHIVE );
	Cvar_Get( "wz_replayKeep", "100", CVAR_ARCHIVE );
	Cvar_Get( "wz_settingsSync", "1", CVAR_ARCHIVE );
	Cmd_AddCommand( "wz_settings", WZ_Settings_f );
	if ( wz_replay_launch_json( wzArgc, (const char *const *)wzArgv, buf, sizeof( buf ) ) > 0 && strstr( buf, "\"watch\"" )
		&& WZ_JsonString( buf, "file", wzWatchFile, sizeof( wzWatchFile ) ) && wzWatchFile[0] ) {
		Com_Printf( "Warpzone: replay %s\n", wzWatchFile );
		wz_achievements_mute( WZ_GAME_ID, 1 );
		wzWatchState = 1;
	}
}

static void WZ_AcctStatus_f( void ) {
	int i;

	WZ_AcctList_f();
	Com_Printf( "%d accounts, active %s, sync %s\n", wzNumAccts, Cvar_VariableString( "wz_acctActive" ), Cvar_VariableString( "wz_acctSync" ) );
	for ( i = 0; i < wzNumAccts; i++ ) {
		Com_Printf( "%2d %-24s %-16s %s\n", i, wzAcctIds[i], Cvar_VariableString( va( "wz_acctName%d", i ) ), Cvar_VariableString( va( "wz_acctFlags%d", i ) ) );
	}
	for ( i = 1; i <= MAX_SPLITVIEW; i++ ) {
		if ( WZ_SeatCvar( i )->string[0] ) {
			Com_Printf( "seat %d: %s\n", i, WZ_SeatCvar( i )->string );
		}
	}
}

static void WZ_AcctInit( void ) {
	int i;

	Cvar_Get( "wz_accounts", "0", CVAR_ROM );
	Cvar_Get( "wz_acctActive", "primary", CVAR_ROM );
	Cvar_Get( "wz_acctSync", "", CVAR_ROM );
	for ( i = 1; i <= MAX_SPLITVIEW; i++ ) {
		WZ_SeatCvar( i );
	}
	Cmd_AddCommand( "wz_acctlist", WZ_AcctStatus_f );
	Cmd_AddCommand( "wz_acctseat", WZ_AcctSeat_f );
	Cmd_AddCommand( "wz_acctsave", WZ_AcctSave_f );
	Cmd_AddCommand( "wz_acctnew", WZ_AcctNew_f );
	Cmd_AddCommand( "wz_acctrename", WZ_AcctRename_f );
	Cmd_AddCommand( "wz_acctlink", WZ_AcctLink_f );
	Cmd_AddCommand( "wz_acctlinkcode", WZ_AcctLinkCode_f );
	Cvar_Get( "wz_acctError", "", CVAR_ROM );
	Cvar_Get( "wz_acctLinkCode", "", CVAR_ROM );
	WZ_AcctList_f();

	if ( !getenv( "WARPZONE_OFFLINE" ) && pthread_create( &wzSyncThread, NULL, WZ_SyncThread, NULL ) == 0 ) {
		wzSyncStarted = qtrue;
	}
}

static void WZ_AcctShutdown( void ) {
	int i;

	WZ_SettingsFrame( qtrue );
	if ( !wzSyncStarted ) {
		return;
	}
	// a seat saved just now: give its journal a moment to reach the server
	for ( i = 0; i < 30 && ( wzSyncFlush || wzSyncBusy || wzAchFlush ); i++ ) {
		usleep( 100000 );
	}
	wzSyncQuit = 1;
	pthread_detach( wzSyncThread );
	wzSyncStarted = qfalse;
}

/*
====================
NET_WZ_Init / Shutdown
====================
*/
void NET_WZ_SetArgs( int argc, char **argv ) {
	wzArgc = argc;
	wzArgv = argv;
}

void NET_WZ_Init( void ) {
	int		intent;
	char	*env;

	wz_room = Cvar_Get( "wz_room", "", CVAR_ROM );
	wz_code = Cvar_Get( "wz_code", "", CVAR_ROM );
	wz_invite = Cvar_Get( "wz_invite", "", CVAR_ROM );
	wz_autohost = Cvar_Get( "wz_autohost", "0", 0 );
	wz_visibility = Cvar_Get( "wz_visibility", "public", CVAR_ARCHIVE );
	wz_maxPlayers = Cvar_Get( "wz_maxPlayers", "16", CVAR_ARCHIVE );
	wz_debug = Cvar_Get( "wz_debug", "0", 0 );
	wz_state = Cvar_Get( "wz_state", "", CVAR_ROM );
	Cvar_Get( "wz_rooms", "0", CVAR_ROM );
	Cvar_Get( "wz_queued", "", CVAR_ROM );
	Cvar_Get( "wz_match", "", CVAR_ROM );
	Cvar_Get( "wz_matchState", "", CVAR_ROM );
	Cvar_Get( "wz_standTitle", "", CVAR_ROM );
	Cvar_Get( "wz_standCount", "0", CVAR_ROM );
	Cvar_Get( "wz_rankedMap", "", 0 );

	Cmd_AddCommand( "wz_host", WZ_Host_f );
	Cmd_AddCommand( "wz_join", WZ_Join_f );
	Cmd_AddCommand( "wz_leave", WZ_Leave_f );
	Cmd_AddCommand( "wz_watch", WZ_Watch_f );
	Cvar_Get( "wz_watching", "0", CVAR_ROM );
	Cvar_Get( "wz_spectators", "auto", CVAR_ARCHIVE );
	Cmd_AddCommand( "wz_rooms", WZ_Rooms_f );
	Cmd_AddCommand( "wz_register", WZ_Register_f );
	Cmd_AddCommand( "wz_status", WZ_Status_f );
	Cmd_AddCommand( "wz_warpgames", WZ_WarpGames_f );
	Cmd_AddCommand( "wz_warpswitch", WZ_WarpSwitch_f );
	Cmd_AddCommand( "wz_modlist", WZ_ModList_f );
	Cmd_AddCommand( "wz_modrestart", WZ_ModRestart_f );
	Cmd_AddCommand( "wz_ranked", WZ_Ranked_f );
	Cmd_AddCommand( "wz_unranked", WZ_Unranked_f );
	Cmd_AddCommand( "wz_matchend", WZ_MatchEnd_f );
	Cmd_AddCommand( "wz_standings", WZ_Standings_f );
	Cmd_AddCommand( "wz_board", WZ_Board_f );
	Cmd_AddCommand( "wz_at", WZ_At_f );
	WZ_I18nInit();
	WZ_FriendsInit();
	Cvar_Get( "wz_warpLaunch", "0", CVAR_ROM );
	Cvar_Get( "wz_warpPlayers", "0", CVAR_ROM );
	Cvar_Get( "wz_warpGames", "0", CVAR_ROM );
	Cvar_Get( "wz_warpError", "", CVAR_ROM );
	// Android: the launcher's players / identity arrive as intent extras, which
	// GameActivity puts into the environment before the engine starts
	env = getenv( "WZ_LAUNCHER_PLAYERS" );
	if ( env && *env ) {
		Com_Printf( "Warpzone: launcher players adopted (%d)\n", wz_adopt_players( env ) );
	} else if ( ( env = getenv( "WZ_LAUNCHER_IDENTITY" ) ) != NULL && *env ) {
		Com_Printf( "Warpzone: launcher identity adopted (%d)\n", wz_adopt_identity( env ) );
	}
	WZ_AcctInit();
	WZ_WarpLaunch();
	WZ_ReplayInit();
	if ( wzWatchFile[0] ) {
		return;	// --warpzone-replay: only the demo
	}

	// started by the Warpzone launcher to join or host a room?
	env = getenv( "WARPZONE_JOIN" );
	if ( !( env && *env ) ) {
		env = getenv( "WARPZONE_HOST" );
	}
	if ( !( env && *env ) ) {
		int i;
		for ( i = 1; i < wzArgc; i++ ) {
			if ( !Q_stricmpn( wzArgv[i], "--warpzone-", 11 ) || !Q_stricmpn( wzArgv[i], "warpzone://", 11 ) ) {
				env = wzArgv[i];
				break;
			}
		}
	}
	if ( !( env && *env ) ) {
		return;
	}
	if ( !WZ_Start() ) {
		return;
	}
	intent = wz_handle_launch( wz, wzArgc, (const char *const *)wzArgv );
	if ( intent == 1 ) {
		Com_Printf( "Warpzone: joining the room from the launcher...\n" );
	} else if ( intent == 2 ) {
		Com_Printf( "Warpzone: start a match; the room opens with it\n" );
		Cvar_Set( "wz_autohost", "1" );
	}
}

void NET_WZ_Shutdown( void ) {
	wzPacket_t *p;

	WZ_ReplayFinish();
	WZ_AcctShutdown();

	if ( wz ) {
		wz_destroy( wz );
		wz = NULL;
	}
	while ( wzQueueHead ) {
		p = wzQueueHead;
		wzQueueHead = p->next;
		free( p );
	}
	wzQueueTail = NULL;
}

#else // no Warpzone (dedicated server or built without libwarpzone)

static void NET_WZ_Ignore_f( void ) { }
void NET_WZ_SetArgs( int argc, char **argv ) { }
void NET_WZ_Init( void ) { Cmd_AddCommand( "wz_matchend", NET_WZ_Ignore_f ); }
qboolean NET_WZ_Text( const char *key, char *buf, int bufSize ) { if ( buf && bufSize > 0 ) buf[0] = '\0'; return qfalse; }
const char *NET_WZ_T( const char *key, const char *english ) { return english; }
int NET_WZ_Event( int localPlayerNum, const char *kind, const char *args ) { return 0; }
void NET_WZ_CommonSettings( void ) { }
int NET_WZ_NumModPaks( void ) { return 0; }
const char *NET_WZ_ModPak( int i, const char **name ) { return NULL; }
void NET_WZ_Frame( void ) { }
void NET_WZ_Shutdown( void ) { }
void NET_WZ_Send( int length, const void *data, netadr_t to ) { }
qboolean NET_WZ_GetPacket( netadr_t *from, msg_t *msg ) { return qfalse; }
qboolean NET_WZ_IsSpectator( netadr_t a ) { return qfalse; }
void NET_WZ_PeerToAdr( unsigned int peer, netadr_t *a ) {
	Com_Memset( a, 0, sizeof( *a ) );
	a->type = NA_WARPZONE;
	Com_Memcpy( a->ip, &peer, 4 );
}

#endif
