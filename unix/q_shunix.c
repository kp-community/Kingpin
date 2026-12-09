/*
Copyright (C) 2026 The kp-engine contributors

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
 * q_shunix.c: the Linux side of win32/q_shwin.c: the millisecond clock, folders, file truncation and the file search
 * (Sys_FindFirst / Sys_FindNext / Sys_FindClose).
 */
#include <sys/stat.h>
#include <sys/types.h>
#include <ctype.h>
#include <dirent.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include "../qcommon/qcommon.h"
#include "../client/cl_sys.h"

//===============================================================================

/*
================
Sys_Milliseconds

The monotonic clock in milliseconds, kept to 32 bits as Windows' timeGetTime is. As on Windows, the first call keeps the
low 16 bits of the clock, so the value starts somewhere below 65536 rather than at zero.
================
*/
int	curtime;
int Sys_Milliseconds (void)
{
	static unsigned	base;
	static qboolean	initialized = false;
	struct timespec	ts;
	unsigned		now;

	clock_gettime (CLOCK_MONOTONIC, &ts);
	now = (unsigned)((uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000);
	if (!initialized)
	{
		base = now & 0xffff0000;
		initialized = true;
	}
	curtime = (int)(now - base);

	return curtime;
}

void Sys_Mkdir (char *path)
{
	mkdir (path, 0777);
}

int Sys_TruncateFile (FILE *f, long length)
{
	return ftruncate (fileno (f), (off_t)length);
}

//============================================

/*
The file search. The pattern's last part is matched as Windows matches it: '*' and '?' are the only wildcards, letters
match without regard to case, and "*.*" matches every name. The names are returned in the order Windows' NTFS lists
them (sorted by their upper-case form), "." and ".." included, each as "<folder>/<name>".
*/

static char		findbase[MAX_OSPATH];
static char		findpath[MAX_OSPATH];
static qboolean	findopen;
static char		**findnames;		// the folder's matching names, sorted
static int		findcount, findnext;

static qboolean Sys_WildMatch (const char *pattern, const char *name)
{
	for ( ; *pattern; pattern++, name++)
	{
		if (*pattern == '*')
		{
			while (pattern[1] == '*')
				pattern++;
			if (!pattern[1])
				return true;
			for ( ; *name; name++)
				if (Sys_WildMatch (pattern + 1, name))
					return true;
			return false;
		}
		if (!*name)
			return false;
		if (*pattern != '?' && toupper ((unsigned char)*pattern) != toupper ((unsigned char)*name))
			return false;
	}
	return !*name;
}

static int Sys_CompareNames (const void *a, const void *b)
{
	const unsigned char	*s1 = *(const unsigned char * const *)a;
	const unsigned char	*s2 = *(const unsigned char * const *)b;

	while (*s1 && toupper (*s1) == toupper (*s2))
		s1++, s2++;
	return toupper (*s1) - toupper (*s2);
}

static qboolean Sys_CompareAttributes (const char *name, unsigned musthave, unsigned canthave)
{
	struct stat	st;
	unsigned	found = 0;
	char		full[MAX_OSPATH * 2];

	if (!musthave && !canthave)
		return true;

	Com_sprintf (full, sizeof(full), "%s/%s", findbase[0] ? findbase : ".", name);
	if (stat (full, &st) == -1)
		return false;
	if (S_ISDIR (st.st_mode))
		found |= SFF_SUBDIR;
	if (name[0] == '.' && strcmp (name, ".") && strcmp (name, ".."))
		found |= SFF_HIDDEN;
	if (access (full, W_OK) == -1)
		found |= SFF_RDONLY;

	if (found & canthave)
		return false;
	if ((musthave & found) != musthave)
		return false;
	return true;
}

static char *Sys_FindMatch (unsigned musthave, unsigned canthave)
{
	while (findnext < findcount)
	{
		const char	*name = findnames[findnext++];

		if (!Sys_CompareAttributes (name, musthave, canthave))
			continue;
		Com_sprintf (findpath, sizeof(findpath), "%s/%s", findbase, name);
		return findpath;
	}
	return NULL;
}

char *Sys_FindFirst (char *path, unsigned musthave, unsigned canthave)
{
	const char		*pattern;
	DIR				*dir;
	struct dirent	*d;
	int				max = 0;

	if (findopen)
		Sys_Error ("Sys_BeginFind without close");
	findopen = true;

	COM_FilePath (path, findbase);
	pattern = strrchr (path, '/');
	pattern = pattern ? pattern + 1 : path;
	if (!strcmp (pattern, "*.*"))
		pattern = "*";

	dir = opendir (findbase[0] ? findbase : ".");
	if (!dir)
		return NULL;
	while ((d = readdir (dir)) != NULL)
	{
		if (!Sys_WildMatch (pattern, d->d_name))
			continue;
		if (findcount == max)
		{
			char	**grown = realloc (findnames, (max + 64) * sizeof(*findnames));

			if (!grown)
				break;
			findnames = grown;
			max += 64;
		}
		if ((findnames[findcount] = strdup (d->d_name)) != NULL)
			findcount++;
	}
	closedir (dir);
	if (findcount)
		qsort (findnames, findcount, sizeof(*findnames), Sys_CompareNames);

	return Sys_FindMatch (musthave, canthave);
}

char *Sys_FindNext (unsigned musthave, unsigned canthave)
{
	return Sys_FindMatch (musthave, canthave);
}

void Sys_FindClose (void)
{
	int		i;

	for (i = 0; i < findcount; i++)
		free (findnames[i]);
	free (findnames);
	findnames = NULL;
	findcount = findnext = 0;
	findopen = false;
}
