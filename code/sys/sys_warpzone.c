/*
===========================================================================
Warpzone edition helpers for Spearmint (GPLv3 or later, like Spearmint).

- Game data: the player's own Quake III Arena (the launcher's [[data]] "q3",
  WARPZONE_DATA_Q3, or a Steam/GOG install) is used when it is there;
  otherwise OpenArena, which is free. OpenArena's data is downloaded once
  into the home directory (a small progress window shows it), so releases
  stay small and updates do not download it again.
- Crash and fatal error reports go to the Warpzone server's problem reports
  (libwarpzone wz_report_problem) from a background thread; a crash is noted
  in the home directory when it happens and reported on the next start.
===========================================================================
*/

#include "../qcommon/q_shared.h"
#include "../qcommon/qcommon.h"
#include "sys_local.h"
#include "sys_warpzone.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <time.h>
#include <ctype.h>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#else
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <signal.h>
#if defined(__GLIBC__)
#include <execinfo.h>
#endif
#endif

#ifndef DEDICATED
#ifdef USE_LOCAL_HEADERS
#	include "SDL.h"
#else
#	include <SDL.h>
#endif
#endif

#include <zlib.h>

#ifndef WZ_VERSION
#define WZ_VERSION "dev"
#endif

#define WZ_GAME "quake-iii-arena"

#if defined(USE_WARPZONE) && !defined(DEDICATED)
#define WZ_REPORTS 1
#include "warpzone.h"
#ifndef _WIN32
#include <pthread.h>
#endif
#endif

/* OpenArena 0.8.8, the last full release (GPLv2 data) */
#define OA_ZIP_SIZE 425189255LL
static const char *oaUrls[] = {
	"https://download.tuxfamily.org/openarena/rel/088/openarena-0.8.8.zip",
	"https://sourceforge.net/projects/oarena/files/openarena-0.8.8.zip/download",
	NULL
};
static const char *oaPaks[] = {
	"pak0.pk3", "pak1-maps.pk3", "pak2-players.pk3", "pak2-players-mature.pk3",
	"pak4-textures.pk3", "pak5-TA.pk3", "pak6-misc.pk3", "pak6-patch085.pk3",
	"pak6-patch088.pk3", NULL
};

static int WZ_FileExists( const char *path ) {
	FILE *f = fopen( path, "rb" );
	if ( !f ) {
		return 0;
	}
	fclose( f );
	return 1;
}

static long long WZ_FileSize( const char *path ) {
	struct stat st;
	if ( stat( path, &st ) != 0 ) {
		return -1;
	}
	return (long long)st.st_size;
}

static void WZ_MkdirP( const char *path ) {
	char tmp[MAX_OSPATH];
	char *p;

	Q_strncpyz( tmp, path, sizeof( tmp ) );
	for ( p = tmp + 1; *p; p++ ) {
		if ( *p == '/' || *p == '\\' ) {
			char c = *p;
			*p = 0;
#ifdef _WIN32
			_mkdir( tmp );
#else
			mkdir( tmp, 0755 );
#endif
			*p = c;
		}
	}
#ifdef _WIN32
	_mkdir( tmp );
#else
	mkdir( tmp, 0755 );
#endif
}

/*
==================
Quake III Arena data
==================
*/

// dir holds baseq3/pak0.pk3, or is baseq3 itself
static int WZ_TryQ3( const char *dir, char *out, int outSize ) {
	char test[MAX_OSPATH];

	if ( !dir || !dir[0] ) {
		return 0;
	}

	Com_sprintf( test, sizeof( test ), "%s/baseq3/pak0.pk3", dir );
	if ( WZ_FileExists( test ) ) {
		Q_strncpyz( out, dir, outSize );
		return 1;
	}
	Com_sprintf( test, sizeof( test ), "%s/BASEQ3/PAK0.PK3", dir );
	if ( WZ_FileExists( test ) ) {
		Q_strncpyz( out, dir, outSize );
		return 1;
	}
	Com_sprintf( test, sizeof( test ), "%s/pak0.pk3", dir );
	if ( WZ_FileExists( test ) && strlen( dir ) > 7 ) {
		const char *tail = dir + strlen( dir ) - 6;
		if ( !Q_stricmp( tail, "baseq3" ) ) {
			Q_strncpyz( out, dir, outSize );
			out[strlen( out ) - 7] = 0;
			return 1;
		}
	}
	return 0;
}

const char *Sys_WarpzoneQ3Path( void ) {
	static char found[MAX_OSPATH];
	char guess[MAX_OSPATH];
	int i;

	if ( WZ_TryQ3( getenv( "WARPZONE_DATA_Q3" ), found, sizeof( found ) ) ) {
		return found;
	}
	if ( WZ_TryQ3( getenv( "Q3_DATA" ), found, sizeof( found ) ) ) {
		return found;
	}

#ifdef _WIN32
	{
		static const char *roots[] = {
			"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Quake 3 Arena",
			"C:\\Program Files\\Steam\\steamapps\\common\\Quake 3 Arena",
			"C:\\GOG Games\\Quake III Arena",
			"C:\\Program Files (x86)\\GOG Galaxy\\Games\\Quake III Arena",
			"C:\\Program Files (x86)\\Quake III Arena",
			NULL
		};
		for ( i = 0; roots[i]; i++ ) {
			if ( WZ_TryQ3( roots[i], found, sizeof( found ) ) ) {
				return found;
			}
		}
	}
#else
	{
		const char *home = getenv( "HOME" );
		static const char *rel[] = {
			".local/share/Steam/steamapps/common/Quake 3 Arena",
			".steam/steam/steamapps/common/Quake 3 Arena",
			".steam/debian-installation/steamapps/common/Quake 3 Arena",
			".var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/common/Quake 3 Arena",
			"GOG Games/Quake III Arena",
			"Games/quake-iii-arena/drive_c/GOG Games/Quake III Arena",
			NULL
		};
		if ( home ) {
			for ( i = 0; rel[i]; i++ ) {
				Com_sprintf( guess, sizeof( guess ), "%s/%s", home, rel[i] );
				if ( WZ_TryQ3( guess, found, sizeof( found ) ) ) {
					return found;
				}
			}
		}
	}
#endif
	return NULL;
}

/*
==================
OpenArena data
==================
*/

static int WZ_HaveOpenArena( const char *dir ) {
	char test[MAX_OSPATH];
	int i;

	for ( i = 0; oaPaks[i]; i++ ) {
		Com_sprintf( test, sizeof( test ), "%s/baseoa/%s", dir, oaPaks[i] );
		if ( !WZ_FileExists( test ) ) {
			return 0;
		}
	}
	return 1;
}

#ifndef DEDICATED
static SDL_Window *wzWindow;
static SDL_Renderer *wzRenderer;

static void WZ_ProgressOpen( void ) {
	if ( SDL_InitSubSystem( SDL_INIT_VIDEO ) != 0 ) {
		return;
	}
	wzWindow = SDL_CreateWindow( "Quake III Arena - getting OpenArena game data",
		SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 640, 120, 0 );
	if ( wzWindow ) {
		wzRenderer = SDL_CreateRenderer( wzWindow, -1, SDL_RENDERER_SOFTWARE );
	}
}

// returns qfalse when the player closed the window
static qboolean WZ_ProgressDraw( const char *what, double fraction ) {
	SDL_Event ev;
	SDL_Rect r;
	char title[256];

	if ( !wzWindow || !wzRenderer ) {
		return qtrue;
	}
	while ( SDL_PollEvent( &ev ) ) {
		if ( ev.type == SDL_QUIT ) {
			return qfalse;
		}
	}
	if ( fraction < 0 ) fraction = 0;
	if ( fraction > 1 ) fraction = 1;

	Com_sprintf( title, sizeof( title ), "Quake III Arena - %s %d%%", what, (int)( fraction * 100 ) );
	SDL_SetWindowTitle( wzWindow, title );

	SDL_SetRenderDrawColor( wzRenderer, 16, 16, 20, 255 );
	SDL_RenderClear( wzRenderer );
	r.x = 20; r.y = 45; r.w = 600; r.h = 30;
	SDL_SetRenderDrawColor( wzRenderer, 60, 60, 70, 255 );
	SDL_RenderFillRect( wzRenderer, &r );
	r.w = (int)( 600 * fraction );
	SDL_SetRenderDrawColor( wzRenderer, 200, 40, 30, 255 );
	SDL_RenderFillRect( wzRenderer, &r );
	SDL_RenderPresent( wzRenderer );
	return qtrue;
}

static void WZ_ProgressClose( void ) {
	if ( wzRenderer ) SDL_DestroyRenderer( wzRenderer );
	if ( wzWindow ) SDL_DestroyWindow( wzWindow );
	wzRenderer = NULL;
	wzWindow = NULL;
	SDL_QuitSubSystem( SDL_INIT_VIDEO );
}
#else
static void WZ_ProgressOpen( void ) { }
static qboolean WZ_ProgressDraw( const char *what, double fraction ) {
	static int last = -1;
	int pct = (int)( fraction * 100 );
	if ( pct / 10 != last ) {
		last = pct / 10;
		fprintf( stderr, "%s %d%%\n", what, pct );
	}
	return qtrue;
}
static void WZ_ProgressClose( void ) { }
#endif

static void WZ_Sleep( int msec ) {
#ifdef _WIN32
	Sleep( msec );
#else
	usleep( msec * 1000 );
#endif
}

// runs curl to download url into path, drawing progress; qtrue when complete
static qboolean WZ_Download( const char *url, const char *path ) {
#ifdef _WIN32
	char cmd[MAX_OSPATH * 3];
	STARTUPINFOA si;
	PROCESS_INFORMATION pi;
	DWORD code = 1;

	Com_sprintf( cmd, sizeof( cmd ), "curl.exe -f -L -sS --retry 3 -o \"%s\" \"%s\"", path, url );
	memset( &si, 0, sizeof( si ) );
	si.cb = sizeof( si );
	memset( &pi, 0, sizeof( pi ) );
	if ( !CreateProcessA( NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi ) ) {
		return qfalse;
	}
	while ( WaitForSingleObject( pi.hProcess, 100 ) == WAIT_TIMEOUT ) {
		if ( !WZ_ProgressDraw( "downloading OpenArena game data", (double)WZ_FileSize( path ) / OA_ZIP_SIZE ) ) {
			TerminateProcess( pi.hProcess, 1 );
		}
	}
	GetExitCodeProcess( pi.hProcess, &code );
	CloseHandle( pi.hThread );
	CloseHandle( pi.hProcess );
	return code == 0 && WZ_FileSize( path ) == OA_ZIP_SIZE;
#else
	pid_t pid = fork();
	int status = 0;

	if ( pid < 0 ) {
		return qfalse;
	}
	if ( pid == 0 ) {
		int devnull = open( "/dev/null", O_RDWR );
		if ( devnull >= 0 ) {
			dup2( devnull, 0 );
			dup2( devnull, 1 );
		}
		execlp( "curl", "curl", "-f", "-L", "-sS", "--retry", "3", "-o", path, url, (char *)NULL );
		// no curl: try wget
		execlp( "wget", "wget", "-q", "-O", path, url, (char *)NULL );
		_exit( 127 );
	}
	while ( waitpid( pid, &status, WNOHANG ) == 0 ) {
		if ( !WZ_ProgressDraw( "downloading OpenArena game data", (double)WZ_FileSize( path ) / OA_ZIP_SIZE ) ) {
			kill( pid, SIGTERM );
		}
		WZ_Sleep( 100 );
	}
	return WIFEXITED( status ) && WEXITSTATUS( status ) == 0 && WZ_FileSize( path ) == OA_ZIP_SIZE;
#endif
}

// A small zip reader (zlib inflate): the engine's unzip needs its memory
// pools, which do not exist yet before Com_Init. The OpenArena zip is < 4 GB.
static unsigned WZ_U16( const unsigned char *p ) { return p[0] | ( p[1] << 8 ); }
static unsigned WZ_U32( const unsigned char *p ) { return p[0] | ( p[1] << 8 ) | ( p[2] << 16 ) | ( (unsigned)p[3] << 24 ); }

static qboolean WZ_ExtractEntry( FILE *zip, unsigned localOffset, unsigned method, unsigned compSize,
		unsigned size, const char *outPath, int index, int total ) {
	static unsigned char in[1 << 16], out[1 << 16];
	unsigned char lh[30];
	char part[MAX_OSPATH];
	FILE *f;
	z_stream zs;
	unsigned left = compSize, written = 0;
	int ret = Z_OK;

	if ( fseek( zip, (long)localOffset, SEEK_SET ) != 0 || fread( lh, 1, 30, zip ) != 30 || WZ_U32( lh ) != 0x04034b50 ) {
		return qfalse;
	}
	if ( fseek( zip, (long)( WZ_U16( lh + 26 ) + WZ_U16( lh + 28 ) ), SEEK_CUR ) != 0 ) {
		return qfalse;
	}
	Com_sprintf( part, sizeof( part ), "%s.part", outPath );
	f = fopen( part, "wb" );
	if ( !f ) {
		return qfalse;
	}

	memset( &zs, 0, sizeof( zs ) );
	if ( method == 8 && inflateInit2( &zs, -MAX_WBITS ) != Z_OK ) {
		fclose( f );
		return qfalse;
	}

	while ( left > 0 && ret != Z_STREAM_END ) {
		size_t n = fread( in, 1, left < sizeof( in ) ? left : sizeof( in ), zip );
		if ( n == 0 ) {
			break;
		}
		left -= (unsigned)n;
		if ( method == 0 ) {
			fwrite( in, 1, n, f );
			written += (unsigned)n;
		} else {
			zs.next_in = in;
			zs.avail_in = (uInt)n;
			do {
				zs.next_out = out;
				zs.avail_out = sizeof( out );
				ret = inflate( &zs, Z_NO_FLUSH );
				if ( ret != Z_OK && ret != Z_STREAM_END && ret != Z_BUF_ERROR ) { // BUF_ERROR: needs more input
					inflateEnd( &zs );
					fclose( f );
					remove( part );
					return qfalse;
				}
				fwrite( out, 1, sizeof( out ) - zs.avail_out, f );
				written += (unsigned)( sizeof( out ) - zs.avail_out );
			} while ( zs.avail_out == 0 && ret != Z_STREAM_END );
		}
		WZ_ProgressDraw( "unpacking OpenArena game data", ( index + (double)written / ( size ? size : 1 ) ) / total );
	}
	if ( method == 8 ) {
		inflateEnd( &zs );
	}
	fclose( f );
	if ( written != size ) {
		fprintf( stderr, "WZ extract %s: wrote %u of %u (left %u, ret %d)\n", outPath, written, size, left, ret );
		remove( part );
		return qfalse;
	}
	remove( outPath );
	return rename( part, outPath ) == 0;
}

static qboolean WZ_ExtractOpenArena( const char *zipPath, const char *destDir ) {
	FILE *zip;
	static unsigned char tail[65536 + 22];
	unsigned char *cd = NULL;
	long size, tailLen, i;
	unsigned cdSize, cdOffset, entries, e, pos;
	int found = 0, total = 0;

	for ( i = 0; oaPaks[i]; i++ ) {
		total++;
	}

	zip = fopen( zipPath, "rb" );
	if ( !zip ) {
		return qfalse;
	}
	fseek( zip, 0, SEEK_END );
	size = ftell( zip );
	tailLen = size < (long)sizeof( tail ) ? size : (long)sizeof( tail );
	fseek( zip, size - tailLen, SEEK_SET );
	if ( fread( tail, 1, tailLen, zip ) != (size_t)tailLen ) {
		fclose( zip );
		return qfalse;
	}
	for ( i = tailLen - 22; i >= 0; i-- ) {
		if ( WZ_U32( tail + i ) == 0x06054b50 ) {
			break;
		}
	}
	if ( i < 0 ) {
		fclose( zip );
		return qfalse;
	}
	entries = WZ_U16( tail + i + 10 );
	cdSize = WZ_U32( tail + i + 12 );
	cdOffset = WZ_U32( tail + i + 16 );

	cd = malloc( cdSize );
	if ( !cd || fseek( zip, (long)cdOffset, SEEK_SET ) != 0 || fread( cd, 1, cdSize, zip ) != cdSize ) {
		free( cd );
		fclose( zip );
		return qfalse;
	}

	for ( e = 0, pos = 0; e < entries && pos + 46 <= cdSize; e++ ) {
		unsigned nameLen = WZ_U16( cd + pos + 28 );
		unsigned extraLen = WZ_U16( cd + pos + 30 );
		unsigned commentLen = WZ_U16( cd + pos + 32 );
		char name[MAX_OSPATH];
		int k;

		if ( WZ_U32( cd + pos ) != 0x02014b50 || pos + 46 + nameLen > cdSize ) {
			break;
		}
		Q_strncpyz( name, (const char *)cd + pos + 46, nameLen + 1 < sizeof( name ) ? nameLen + 1 : sizeof( name ) );

		for ( k = 0; oaPaks[k]; k++ ) {
			char want[MAX_OSPATH], outPath[MAX_OSPATH];
			Com_sprintf( want, sizeof( want ), "openarena-0.8.8/baseoa/%s", oaPaks[k] );
			if ( strcmp( name, want ) ) {
				continue;
			}
			Com_sprintf( outPath, sizeof( outPath ), "%s/baseoa/%s", destDir, oaPaks[k] );
			if ( !WZ_ExtractEntry( zip, WZ_U32( cd + pos + 42 ), WZ_U16( cd + pos + 10 ),
					WZ_U32( cd + pos + 20 ), WZ_U32( cd + pos + 24 ), outPath, found, total ) ) {
				free( cd );
				fclose( zip );
				return qfalse;
			}
			found++;
		}
		pos += 46 + nameLen + extraLen + commentLen;
	}
	free( cd );
	fclose( zip );
	return found == total;
}

/*
==================
Sys_WarpzoneEnsureData

Called before Com_Init. Adds "+set fs_cdpath <Quake III Arena>" to the command
line when the player has Quake III Arena; otherwise makes sure OpenArena's data
is in the home directory. Returns qfalse when there is no data and none could be
fetched (the engine then shows its usual "missing data" error).
==================
*/
// the home directory before Com_Init (Sys_DefaultHomePath needs the cvars)
static const char *WZ_EarlyHomePath( int argc, char **argv ) {
	static char path[MAX_OSPATH];
	char name[MAX_OSPATH];
	const char *p;
	char *s;
	int i;

	for ( i = 1; i + 1 < argc; i++ ) {
		if ( !Q_stricmp( argv[i], "fs_homepath" ) ) {
			Q_strncpyz( path, argv[i + 1], sizeof( path ) );
			return path;
		}
	}

	Q_strncpyz( name, HOMEPATH_NAME, sizeof( name ) );
#ifdef _WIN32
	p = getenv( "APPDATA" );
	if ( !p || !*p ) {
		return NULL;
	}
	Com_sprintf( path, sizeof( path ), "%s\\%s", p, name );
#elif defined(__APPLE__)
	p = getenv( "HOME" );
	if ( !p || !*p ) {
		return NULL;
	}
	Com_sprintf( path, sizeof( path ), "%s/Library/Application Support/%s", p, name );
#else
	for ( s = name; *s; s++ ) {
		*s = ( *s == ' ' ) ? '-' : tolower( *s );
	}
	if ( ( p = getenv( "XDG_DATA_HOME" ) ) != NULL && *p ) {
		Com_sprintf( path, sizeof( path ), "%s/%s", p, name );
	} else if ( ( p = getenv( "HOME" ) ) != NULL && *p ) {
		Com_sprintf( path, sizeof( path ), "%s/.local/share/%s", p, name );
	} else {
		return NULL;
	}
#endif
	(void)s;
	return path;
}

qboolean Sys_WarpzoneEnsureData( int argc, char **argv, char *commandLine, int size ) {
	const char *q3 = Sys_WarpzoneQ3Path();
	const char *home;
	char dir[MAX_OSPATH], zipPath[MAX_OSPATH];
	int i;

	for ( i = 1; i < argc; i++ ) {
		if ( !Q_stricmp( argv[i], "fs_cdpath" ) ) {
			return qtrue;	// the player knows best
		}
	}

	if ( q3 ) {
		char prefix[MAX_OSPATH + 32];
		Com_sprintf( prefix, sizeof( prefix ), "+set fs_cdpath \"%s\" ", q3 );
		if ( strlen( prefix ) + strlen( commandLine ) + 1 < (size_t)size ) {
			memmove( commandLine + strlen( prefix ), commandLine, strlen( commandLine ) + 1 );
			memcpy( commandLine, prefix, strlen( prefix ) );
		}
		return qtrue;
	}

	// OpenArena next to the binary (a full package) or already fetched
	if ( WZ_HaveOpenArena( Sys_DefaultInstallPath() ) ) {
		return qtrue;
	}
	home = WZ_EarlyHomePath( argc, argv );
	if ( !home || !home[0] ) {
		return qfalse;
	}
	if ( WZ_HaveOpenArena( home ) ) {
		return qtrue;
	}

	Com_sprintf( dir, sizeof( dir ), "%s/baseoa", home );
	WZ_MkdirP( dir );
	Com_sprintf( zipPath, sizeof( zipPath ), "%s/openarena-0.8.8.zip", home );

	WZ_ProgressOpen();
	for ( i = 0; oaUrls[i]; i++ ) {
		if ( WZ_FileSize( zipPath ) != OA_ZIP_SIZE ) {
			remove( zipPath );
			if ( !WZ_Download( oaUrls[i], zipPath ) ) {
				continue;
			}
		}
		if ( WZ_ExtractOpenArena( zipPath, home ) ) {
			break;
		}
		remove( zipPath );
	}
	WZ_ProgressClose();
	remove( zipPath );

	if ( !WZ_HaveOpenArena( home ) ) {
		Sys_WarpzoneReport( "OpenArena data could not be downloaded",
			"First start: neither the player's Quake III Arena nor the OpenArena download was available." );
		return qfalse;
	}
	return qtrue;
}

/*
==================
Reports
==================
*/

#ifdef WZ_REPORTS
typedef struct {
	char kind[8];
	char title[160];
	char detail[16000];
} wzReport_t;

static
#ifdef _WIN32
DWORD WINAPI
#else
void *
#endif
WZ_ReportThread( void *arg ) {
	wzReport_t *r = arg;
	wz_report_problem( NULL, WZ_GAME, WZ_VERSION " " PLATFORM_STRING, r->kind, r->title, r->detail );
	free( r );
	return 0;
}

// fire and forget: wz_report_problem blocks until the server answered
static void WZ_Send( const char *kind, const char *title, const char *detail ) {
	wzReport_t *r = calloc( 1, sizeof( *r ) );
	if ( !r ) {
		return;
	}
	Q_strncpyz( r->kind, kind, sizeof( r->kind ) );
	Q_strncpyz( r->title, title, sizeof( r->title ) );
	Q_strncpyz( r->detail, detail, sizeof( r->detail ) );
#ifdef _WIN32
	{
		HANDLE t = CreateThread( NULL, 0, WZ_ReportThread, r, 0, NULL );
		if ( t ) CloseHandle( t ); else free( r );
	}
#else
	{
		pthread_t t;
		if ( pthread_create( &t, NULL, WZ_ReportThread, r ) == 0 ) pthread_detach( t ); else free( r );
	}
#endif
}
#endif

void Sys_WarpzoneReport( const char *title, const char *detail ) {
#ifdef WZ_REPORTS
	static int sent;
	if ( sent >= 3 ) {
		return;
	}
	sent++;
	WZ_Send( "bug", title, detail );
#else
	(void)title; (void)detail;
#endif
}

// strip what could identify the player: lines with home directories
static void WZ_Sanitize( char *text ) {
	const char *home = getenv( "HOME" );
	char *line = text, *next, *out = text;

	while ( line && *line ) {
		size_t len;
		next = strchr( line, '\n' );
		len = next ? (size_t)( next - line + 1 ) : strlen( line );
		if ( !( ( home && home[0] && strstr( line, home ) && ( !next || strstr( line, home ) < next ) ) ) ) {
			memmove( out, line, len );
			out += len;
		}
		line = next ? next + 1 : NULL;
	}
	*out = 0;
}

/*
==================
Sys_WarpzoneCrashed

Called from the signal handler and Sys_Error: writes a crash note into the
home directory; it is reported on the next start (nothing slow happens here).
==================
*/
void Sys_WarpzoneCrashed( const char *what ) {
	const char *home = Sys_DefaultHomePath();
	char path[MAX_OSPATH];
	FILE *f;

	if ( !home || !home[0] ) {
		return;
	}
	Com_sprintf( path, sizeof( path ), "%s/wzcrash-%ld.txt", home, (long)time( NULL ) );
	f = fopen( path, "wb" );
	if ( !f ) {
		return;
	}
	fprintf( f, "%s\n%s %s %s\n", what, WZ_GAME, WZ_VERSION, PLATFORM_STRING );
#if !defined(_WIN32) && defined(__GLIBC__)
	{
		void *frames[48];
		int n = backtrace( frames, 48 );
		fflush( f );
		backtrace_symbols_fd( frames, n, fileno( f ) );
	}
#endif
	fclose( f );
}

void Sys_WarpzoneReportCrashes( void ) {
#ifdef WZ_REPORTS
	const char *home = Sys_DefaultHomePath();
	char **files;
	int numFiles = 0, i;

	if ( !home || !home[0] ) {
		return;
	}
	files = Sys_ListFiles( home, ".txt", NULL, &numFiles, qfalse );
	if ( !files ) {
		return;
	}
	for ( i = 0; i < numFiles; i++ ) {
		char path[MAX_OSPATH], done[MAX_OSPATH], title[256];
		static char text[16000];
		FILE *f;
		size_t n;

		if ( Q_stricmpn( files[i], "wzcrash-", 8 ) ) {
			continue;
		}
		Com_sprintf( path, sizeof( path ), "%s/%s", home, files[i] );
		f = fopen( path, "rb" );
		if ( !f ) {
			continue;
		}
		n = fread( text, 1, sizeof( text ) - 1, f );
		text[n] = 0;
		fclose( f );
		Com_sprintf( done, sizeof( done ), "%s.reported", path );
		rename( path, done );

		WZ_Sanitize( text );
		Com_sprintf( title, sizeof( title ), "crashed: " );
		{
			char first[128];
			const char *nl = strchr( text, '\n' );
			Q_strncpyz( first, text, nl && nl - text < (int)sizeof( first ) ? (int)( nl - text + 1 ) : (int)sizeof( first ) );
			Q_strcat( title, sizeof( title ), first );
		}
		WZ_Send( "crash", title, text );
		break;	// one per start
	}
	Sys_FreeFileList( files );
#endif
}
