/*
Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.
*/
/*
** Q_SHUNIX.C
**
** The renderer's own system functions outside Windows: the hunk, the clock in seconds and the loader thread. The ones
** the engine has too (the millisecond clock, folders, the case of a path, the home folder) are ../unix/q_shunix.c,
** linked into both.
*/
#include <sys/mman.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>
#include <time.h>
#include "gl_local.h"

//===============================================================================

/*
The hunk, as on Windows: Hunk_Begin reserves maxsize bytes of address space and Hunk_Alloc hands out blocks rounded to
32 bytes from its page-aligned start, with no header in front. The pages are mapped on first use and read as zero, as
Windows' committed pages do. Hunk_Free gives a reservation back; the sizes are kept in a table because munmap needs
them.
*/

int		hunkcount;

static byte		*membase;
static int		hunkmaxsize;
static int		cursize;
static qboolean	hunktry;		// begun by Hunk_TryBegin: an allocation past it is NULL, which refuses the load

typedef struct
{
	byte	*base;
	size_t	size;
} hunkmap_t;

static hunkmap_t	*hunkmaps;
static int			numhunkmaps, maxhunkmaps;

// the reservation of maxsize bytes, kept in the table; NULL when it cannot be made
void *Hunk_TryBegin (int maxsize)
{
	void	*p;

	cursize = 0;
	hunkmaxsize = 0;		// until the reservation is made: an allocation after a failed begin is NULL too
	hunktry = true;
	membase = NULL;
	if (numhunkmaps == maxhunkmaps)
	{
		hunkmap_t	*grown = realloc (hunkmaps, (maxhunkmaps + 16) * sizeof(*hunkmaps));

		if (!grown)
			return NULL;
		hunkmaps = grown;
		maxhunkmaps += 16;
	}
	p = mmap (NULL, (size_t)maxsize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	if (p == MAP_FAILED)
		return NULL;
	membase = p;
	hunkmaxsize = maxsize;
	hunkmaps[numhunkmaps].base = membase;
	hunkmaps[numhunkmaps].size = (size_t)maxsize;
	numhunkmaps++;
	return membase;
}

void *Hunk_Begin (int maxsize)
{
	if (!Hunk_TryBegin (maxsize))
		Sys_Error ("Hunk_Begin: cannot reserve %i bytes: %s", maxsize, strerror (errno));
	hunktry = false;
	return membase;
}

void *Hunk_Alloc (int size)
{
	// a size that cannot be rounded to 32, or that does not fit in what is left of the reservation
	if (size < 0 || size > INT_MAX - 31 || ((size+31)&~31) > hunkmaxsize - cursize)
	{
		if (hunktry)
			return NULL;
		Sys_Error ("Hunk_Alloc overflow");
	}

	// round to cacheline
	size = (size+31)&~31;
	cursize += size;

	return membase + cursize - size;
}

int Hunk_End (void)
{
	hunkcount++;
	return cursize;
}

void Hunk_Free (void *base)
{
	int		i;

	if (base)
	{
		for (i = 0; i < numhunkmaps; i++)
			if (hunkmaps[i].base == base)
				break;
		if (i == numhunkmaps)
			Sys_Error ("Hunk_Free: %p is not a hunk", base);
		munmap (hunkmaps[i].base, hunkmaps[i].size);
		hunkmaps[i] = hunkmaps[--numhunkmaps];
		if (!numhunkmaps)
		{
			// the last one: the table goes too (the renderer is unloaded on every vid_restart)
			free (hunkmaps);
			hunkmaps = NULL;
			maxhunkmaps = 0;
		}
	}

	hunkcount--;
}

//===============================================================================

/*
================
Sys_Seconds

The clock of Sys_Milliseconds in seconds at the monotonic clock's resolution: it starts at the millisecond clock's value
and then counts in nanoseconds.
================
*/
double Sys_Seconds (void)
{
	static struct timespec	start;
	static double			start_seconds;
	static qboolean			initialized = false;
	struct timespec			now;

	if (!initialized)
	{
		initialized = true;
		clock_gettime (CLOCK_MONOTONIC, &start);
		start_seconds = Sys_Milliseconds () * 0.001;
	}
	clock_gettime (CLOCK_MONOTONIC, &now);

	return start_seconds + (double)(now.tv_sec - start.tv_sec) + (double)(now.tv_nsec - start.tv_nsec) * 1e-9;
}

//===============================================================================

// the loader thread of gl_imgasync.c, as q_shwin.c has it

typedef struct
{
	void		(*func) (void);
	pthread_t	thread;
} threadstart_t;

static void *ThreadMain (void *p)
{
	threadstart_t	*ts = p;

	ts->func ();
	return NULL;
}

void *GL_ThreadStart (void (*func) (void))
{
	threadstart_t	*ts;

	ts = malloc (sizeof(*ts));
	if (!ts)
		return NULL;
	ts->func = func;
	if (pthread_create (&ts->thread, NULL, ThreadMain, ts))
	{
		free (ts);
		return NULL;
	}
	return ts;
}

void GL_ThreadJoin (void *thread)
{
	threadstart_t	*ts = thread;

	pthread_join (ts->thread, NULL);
	free (ts);
}
