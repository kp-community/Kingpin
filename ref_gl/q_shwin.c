/*
Copyright (C) 1997-2001 Id Software, Inc.
Copyright (C) 2026 The Community Kingpin contributors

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

// The renderer's own system functions on Windows: the hunk, the clock in seconds and the loader thread. The ones the
// engine has too (the millisecond clock, folders, the case of a path, the home folder) are ../win32/q_shwin.c, linked
// into both.
#include "gl_local.h"
#include <windows.h>
#include <limits.h>
#include <stdio.h>

//===============================================================================

int		hunkcount;


byte	*membase;
int		hunkmaxsize;
int		cursize;
static qboolean	hunktry;		// begun by Hunk_TryBegin: committed whole, and an allocation past it is NULL

#define	VIRTUAL_ALLOC

void *Hunk_Begin (int maxsize)
{
	// reserve a huge chunk of memory, but don't commit any yet
	cursize = 0;
	hunkmaxsize = maxsize;
	hunktry = false;
#ifdef VIRTUAL_ALLOC
	membase = VirtualAlloc (NULL, maxsize, MEM_RESERVE, PAGE_NOACCESS);
#else
	membase = malloc (maxsize);
	memset (membase, 0, maxsize);
#endif
	if (!membase)
		Sys_Error ("VirtualAlloc reserve failed");
	return (void *)membase;
}

// the hunk of a size read from a file: reserved and committed at once, so that no allocation inside it can fail to commit;
// an allocation past it is NULL, which refuses the load
void *Hunk_TryBegin (int maxsize)
{
	cursize = 0;
	hunktry = true;
	membase = VirtualAlloc (NULL, maxsize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
	hunkmaxsize = membase ? maxsize : 0;		// none: an allocation after a failed begin is NULL too
	return membase;
}

void *Hunk_Alloc (int size)
{
	void	*buf;

	// a size that cannot be rounded to 32, or that does not fit in what is left of the reservation
	if (size < 0 || size > INT_MAX - 31 || ((size+31)&~31) > hunkmaxsize - cursize)
	{
		if (hunktry)
			return NULL;		// past a map's reservation: the map is refused
		Sys_Error ("Hunk_Alloc overflow");
	}

	// round to cacheline
	size = (size+31)&~31;

#ifdef VIRTUAL_ALLOC
	if (!hunktry)
	{
		// commit pages as needed
		buf = cursize + size ? VirtualAlloc (membase, cursize+size, MEM_COMMIT, PAGE_READWRITE) : membase;	// nothing to commit for an empty first block
		if (!buf)
		{
			FormatMessage(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM, NULL, GetLastError(), MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPTSTR) &buf, 0, NULL);
			Sys_Error ("VirtualAlloc commit failed.\n%s", (char *)buf);
		}
	}
#endif
	cursize += size;
	return membase + cursize - size;
}

int Hunk_End (void)
{

	// free the remaining unused virtual memory
#if 0
	void	*buf;

	// write protect it
	buf = VirtualAlloc (membase, cursize, MEM_COMMIT, PAGE_READONLY);
	if (!buf)
		Sys_Error ("VirtualAlloc commit failed");
#endif

	hunkcount++;
//Com_Printf ("hunkcount: %i\n", hunkcount);
	return cursize;
}

void Hunk_Free (void *base)
{
	if ( base )
#ifdef VIRTUAL_ALLOC
		VirtualFree (base, 0, MEM_RELEASE);
#else
		free (base);
#endif

	hunkcount--;
}

//===============================================================================


/*
================
Sys_Seconds

The clock of Sys_Milliseconds in seconds, read from the performance counter: it starts at the millisecond clock's value
and then counts in the counter's own steps (well under a microsecond), so two calls never return the same time.
================
*/
double Sys_Seconds (void)
{
	static LARGE_INTEGER	start;
	static double			start_seconds, seconds_per_count;
	static qboolean			initialized = false;
	LARGE_INTEGER			now;

	if (!initialized)
	{
		LARGE_INTEGER	frequency;

		initialized = true;
		if (QueryPerformanceFrequency (&frequency) && frequency.QuadPart > 0 && QueryPerformanceCounter (&start))
			seconds_per_count = 1.0 / (double)frequency.QuadPart;
		start_seconds = Sys_Milliseconds () * 0.001;
	}
	if (seconds_per_count == 0 || !QueryPerformanceCounter (&now))
		return Sys_Milliseconds () * 0.001;		// no counter: the millisecond clock

	return start_seconds + (double)(now.QuadPart - start.QuadPart) * seconds_per_count;
}

typedef struct
{
	void	(*func) (void);
} threadstart_t;

static DWORD WINAPI ThreadMain (LPVOID p)
{
	threadstart_t	ts = *(threadstart_t *)p;

	free (p);
	ts.func ();
	return 0;
}

void *GL_ThreadStart (void (*func) (void))
{
	threadstart_t	*ts;
	HANDLE			h;

	ts = malloc (sizeof(*ts));
	if (!ts)
		return NULL;
	ts->func = func;
	h = CreateThread (NULL, 0, ThreadMain, ts, 0, NULL);
	if (!h)
		free (ts);
	return h;
}

void GL_ThreadJoin (void *thread)
{
	WaitForSingleObject (thread, INFINITE);
	CloseHandle (thread);
}

//============================================

