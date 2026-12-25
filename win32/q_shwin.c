/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

#include "../qcommon/qcommon.h"
#include "winquake.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <direct.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#include <conio.h>
#include "../client/cl_sys.h"

//===============================================================================


/*
================
Sys_Milliseconds
================
*/
int	curtime;
int Sys_Milliseconds (void)
{
	static int		base;
	static qboolean	initialized = false;

	if (!initialized)
	{	// let base retain 16 bits of effectively random data
		base = timeGetTime() & 0xffff0000;
		initialized = true;
	}
	curtime = timeGetTime() - base;

	return curtime;
}

void Sys_Mkdir (char *path)
{
	_mkdir (path);
}

// Windows matches names without regard to case itself
qboolean Sys_CasePath (char *path, int keep)
{
	return true;
}

// no home folder: the player's files are in the install's game directories
const char *Sys_HomeDir (void)
{
	return "";
}

// the folder of kingpin.exe
const char *Sys_LogDir (void)
{
	static char	dir[MAX_PATH];
	char		*slash;

	if (!dir[0])
	{
		slash = GetModuleFileNameA (NULL, dir, sizeof(dir)) ? strrchr (dir, '\\') : NULL;
		if (slash)
			*slash = 0;
		else
			strcpy (dir, ".");
	}
	return dir;
}

qboolean Sys_FileExists (const char *path)
{
	return _access (path, 0) == 0;
}

qboolean Sys_FileIsRegular (FILE *f)
{
	struct _stat64	st;

	return !_fstat64 (_fileno (f), &st) && (st.st_mode & _S_IFMT) == _S_IFREG;
}

// rename here never replaces a file
int Sys_Rename (const char *from, const char *to)
{
	return rename (from, to);
}

int Sys_TruncateFile (FILE *f, long length)
{
	return _chsize (_fileno (f), length);
}

FILE *Sys_FOpenShared (const char *path, const char *mode)
{
	return _fsopen (path, mode, _SH_DENYWR);
}

//============================================

char	findbase[MAX_OSPATH];
char	findpath[MAX_OSPATH];
intptr_t	findhandle;		// _findfirst returns an intptr_t

static qboolean CompareAttributes( unsigned found, unsigned musthave, unsigned canthave )
{
	if ( ( found & _A_RDONLY ) && ( canthave & SFF_RDONLY ) )
		return false;
	if ( ( found & _A_HIDDEN ) && ( canthave & SFF_HIDDEN ) )
		return false;
	if ( ( found & _A_SYSTEM ) && ( canthave & SFF_SYSTEM ) )
		return false;
	if ( ( found & _A_SUBDIR ) && ( canthave & SFF_SUBDIR ) )
		return false;
	if ( ( found & _A_ARCH ) && ( canthave & SFF_ARCH ) )
		return false;

	if ( ( musthave & SFF_RDONLY ) && !( found & _A_RDONLY ) )
		return false;
	if ( ( musthave & SFF_HIDDEN ) && !( found & _A_HIDDEN ) )
		return false;
	if ( ( musthave & SFF_SYSTEM ) && !( found & _A_SYSTEM ) )
		return false;
	if ( ( musthave & SFF_SUBDIR ) && !( found & _A_SUBDIR ) )
		return false;
	if ( ( musthave & SFF_ARCH ) && !( found & _A_ARCH ) )
		return false;

	return true;
}

char *Sys_FindFirst (char *path, unsigned musthave, unsigned canthave )
{
	struct _finddata_t findinfo;
	char	*slash;
	ptrdiff_t	len;

	if (findhandle)
		Sys_Error ("Sys_BeginFind without close");
	findhandle = -1;

	slash = strrchr (path, '/');
	len = slash ? slash - path : 0;
	if (len >= MAX_OSPATH)
		return NULL;
	memcpy (findbase, path, len);
	findbase[len] = 0;

	findhandle = _findfirst (path, &findinfo);
	if (findhandle == -1)
		return NULL;
	// an entry that fails the attribute test is skipped, not the end of the search
	while ( !CompareAttributes( findinfo.attrib, musthave, canthave ) )
		if (_findnext (findhandle, &findinfo) == -1)
			return NULL;
	Com_sprintf (findpath, sizeof(findpath), "%s/%s", findbase, findinfo.name);
	return findpath;
}

char *Sys_FindNext ( unsigned musthave, unsigned canthave )
{
	struct _finddata_t findinfo;

	if (findhandle == -1)
		return NULL;
	do
		if (_findnext (findhandle, &findinfo) == -1)
			return NULL;
	while ( !CompareAttributes( findinfo.attrib, musthave, canthave ) );

	Com_sprintf (findpath, sizeof(findpath), "%s/%s", findbase, findinfo.name);
	return findpath;
}

void Sys_FindClose (void)
{
	if (findhandle != -1)
		_findclose (findhandle);
	findhandle = 0;
}


//============================================

