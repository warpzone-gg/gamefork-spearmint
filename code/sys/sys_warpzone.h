// Warpzone edition helpers (see sys_warpzone.c)
#ifndef SYS_WARPZONE_H
#define SYS_WARPZONE_H

#include "../qcommon/q_shared.h"

const char *Sys_WarpzoneQ3Path( void );
qboolean Sys_WarpzoneEnsureData( int argc, char **argv, char *commandLine, int size );
void Sys_WarpzoneReport( const char *title, const char *detail );
void Sys_WarpzoneCrashed( const char *what );
void Sys_WarpzoneReportCrashes( void );

#endif
