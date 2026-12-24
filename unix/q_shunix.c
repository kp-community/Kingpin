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
 * q_shunix.c: the Linux side of win32/q_shwin.c: the millisecond clock, folders, file truncation, the file search
 * (Sys_FindFirst / Sys_FindNext / Sys_FindClose), names without regard to case (Sys_CasePath) and the home folder
 * (Sys_HomeDir).
 */
#include <sys/stat.h>
#include <sys/types.h>
#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <pthread.h>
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

qboolean Sys_FileExists (const char *path)
{
	return access (path, F_OK) == 0;
}

// a second name made first, so that a file already at to is never replaced, as on Windows
int Sys_Rename (const char *from, const char *to)
{
	if (link (from, to))
		return -1;
	unlink (from);
	return 0;
}

int Sys_TruncateFile (FILE *f, long length)
{
	return ftruncate (fileno (f), (off_t)length);
}

FILE *Sys_FOpenShared (const char *path, const char *mode)
{
	return fopen (path, mode);	// a file opened for reading is shared here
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
	const char		*pattern, *slash;
	DIR				*dir;
	struct dirent	*d;
	ptrdiff_t		len;
	int				max = 0;

	if (findopen)
		Sys_Error ("Sys_BeginFind without close");
	findopen = true;

	slash = strrchr (path, '/');
	len = slash ? slash - path : 0;
	if (len >= MAX_OSPATH)
		return NULL;
	memcpy (findbase, path, len);
	findbase[len] = 0;
	pattern = slash ? slash + 1 : path;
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

//============================================

/*
Names without regard to case (FS_CasePath). Each folder's names are read once and kept, sorted as the file search sorts
them; a folder is read again when its modification time or inode changes, so files the engine, the game library or
anything else creates or removes are seen. A folder changed within the last two seconds is read again on every lookup:
a file system with a coarse clock could change it again within the same tick. The sound loader thread looks names up
too (FS_LoadFileThread), so one lookup runs at a time.
*/

#define CASEDIR_HASH	256

typedef struct casedir_s
{
	struct casedir_s	*next;
	char				*path;
	dev_t				dev;
	ino_t				ino;
	struct timespec		mtime;
	qboolean			recent;		// changed shortly before it was read: read again next time
	int					count;
	char				**names;	// sorted by their upper-case form; one block with the strings after the pointers
} casedir_t;

static casedir_t	*casedirs[CASEDIR_HASH];
static pthread_mutex_t	casedirs_lock = PTHREAD_MUTEX_INITIALIZER;

static unsigned Sys_HashPath (const char *s)
{
	unsigned	h = 2166136261u;

	while (*s)
		h = (h ^ (unsigned char)*s++) * 16777619u;
	return h % CASEDIR_HASH;
}

// reads the names of folder cd->path into cd (none if it cannot be read)
static void Sys_ReadCaseDir (casedir_t *cd, const struct stat *st)
{
	DIR				*dir;
	struct dirent	*d;
	int				count = 0, bytes = 0, i;
	char			*text;

	free (cd->names);
	cd->names = NULL;
	cd->count = 0;
	cd->dev = st->st_dev;
	cd->ino = st->st_ino;
	cd->mtime = st->st_mtim;
	cd->recent = st->st_mtim.tv_sec >= time (NULL) - 2;

	// two passes: count, then copy (a name made between them is left for the next read)
	dir = opendir (cd->path);
	if (!dir)
		return;
	while ((d = readdir (dir)) != NULL)
	{
		count++;
		bytes += (int)strlen (d->d_name) + 1;
	}
	if (!count)
	{
		closedir (dir);
		return;
	}
	cd->names = malloc (count * sizeof(char *) + bytes);
	if (!cd->names)
	{
		closedir (dir);
		return;
	}
	text = (char *)(cd->names + count);
	rewinddir (dir);
	for (i = 0; i < count && (d = readdir (dir)) != NULL; )
	{
		int		len = (int)strlen (d->d_name) + 1;

		if (text + len > (char *)(cd->names + count) + bytes)
			break;
		memcpy (text, d->d_name, len);
		cd->names[i++] = text;
		text += len;
	}
	closedir (dir);
	cd->count = i;
	qsort (cd->names, cd->count, sizeof(char *), Sys_CompareNames);
}

// the names of folder path, read again if it has changed; NULL if it is not a folder
static casedir_t *Sys_CaseDir (const char *path)
{
	struct stat	st;
	casedir_t	*cd;
	unsigned	h;

	if (stat (path, &st) == -1 || !S_ISDIR (st.st_mode))
		return NULL;

	h = Sys_HashPath (path);
	for (cd = casedirs[h]; cd; cd = cd->next)
		if (!strcmp (cd->path, path))
			break;
	if (!cd)
	{
		cd = calloc (1, sizeof(*cd));
		if (!cd || !(cd->path = strdup (path)))
		{
			free (cd);
			return NULL;
		}
		cd->next = casedirs[h];
		casedirs[h] = cd;
		Sys_ReadCaseDir (cd, &st);
	}
	else if (cd->recent || cd->dev != st.st_dev || cd->ino != st.st_ino || cd->mtime.tv_sec != st.st_mtim.tv_sec
		|| cd->mtime.tv_nsec != st.st_mtim.tv_nsec)
		Sys_ReadCaseDir (cd, &st);
	return cd;
}

// name (one part of a path, changed in place) in folder dir: true if it is there in this case or another
static qboolean Sys_CaseNameLocked (const char *dir, char *name)
{
	casedir_t	*cd = Sys_CaseDir (dir);
	char		**found;
	int			first, i;

	if (!cd || !cd->count)
		return false;
	found = bsearch (&name, cd->names, cd->count, sizeof(char *), Sys_CompareNames);
	if (!found)
		return false;
	// the names equal without regard to case are next to each other: the one in this case if it is there, else the first
	first = (int)(found - cd->names);
	while (first > 0 && !Sys_CompareNames (&cd->names[first - 1], &name))
		first--;
	for (i = first; i < cd->count && !Sys_CompareNames (&cd->names[i], &name); i++)
		if (!strcmp (cd->names[i], name))
			return true;
	memcpy (name, cd->names[first], strlen (name));		// same length: only ASCII letters fold
	return true;
}

static qboolean Sys_CaseName (const char *dir, char *name)
{
	qboolean	found;

	pthread_mutex_lock (&casedirs_lock);
	found = Sys_CaseNameLocked (dir, name);
	pthread_mutex_unlock (&casedirs_lock);
	return found;
}

/*
================
Sys_CasePath

A '\' in path is a '/'. The parts of path after its first keep characters (all of them when keep is 0: a relative path)
are looked up in their folders without regard to case and replaced by the names on disk, from the first part on, as
far as they exist; keep -1 leaves the names as they are. True: the whole path exists.
================
*/
qboolean Sys_CasePath (char *path, int keep)
{
	char		*part, *end;
	qboolean	found;

	for (part = path; *part; part++)
		if (*part == '\\')
			*part = '/';
	if (keep < 0 || keep >= (int)strlen (path))
		return access (path, F_OK) == 0;

	for (part = path + keep; ; part = end + 1)
	{
		while (*part == '/')
			part++;
		if (!*part)
			return true;
		end = strchr (part, '/');
		if (end)
			*end = 0;
		if (part == path)
			found = Sys_CaseName (".", part);
		else
		{
			part[-1] = 0;			// the folder: path up to the part
			found = Sys_CaseName (path[0] ? path : "/", part);
			part[-1] = '/';
		}
		if (end)
			*end = '/';
		if (!found || !end)
			return found;
	}
}

//============================================

#define HOMEDIRNAME		".kingpin"

/*
================
Sys_HomeDir

The folder HOMEDIRNAME in $HOME, "" when $HOME is not set
================
*/
const char *Sys_HomeDir (void)
{
	static char	dir[PATH_MAX];
	const char	*home;

	if (!dir[0])
	{
		home = getenv ("HOME");
		if (home && home[0])
			Com_sprintf (dir, sizeof(dir), "%s/" HOMEDIRNAME, home);
	}
	return dir;
}

/*
================
Sys_LogDir

The home folder, or the executable's folder when there is none
================
*/
const char *Sys_LogDir (void)
{
	static char	dir[PATH_MAX];
	ssize_t		n;
	char		*slash;

	if (Sys_HomeDir ()[0])
		return Sys_HomeDir ();
	if (!dir[0])
	{
		n = readlink ("/proc/self/exe", dir, sizeof(dir) - 1);
		dir[n > 0 ? n : 0] = 0;
		slash = strrchr (dir, '/');
		if (slash)
			*slash = 0;
		else
			strcpy (dir, ".");
	}
	return dir;
}
