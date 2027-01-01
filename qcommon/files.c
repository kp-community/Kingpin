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

#define KPLOG_AREA	LA_FS		// this file's prints are in this log area (qcommon.h, kplog.h)
#include <limits.h>
#include "qcommon.h"
#include "kpassets_fs.h"

// define this to dissalow any data but the demo pak file
//#define	NO_ADDONS

// if a packfile directory differs from this, it is assumed to be hacked
// Full version
#define	PAK0_CHECKSUM	0x40e614e0
// Demo
//#define	PAK0_CHECKSUM	0xb2c6d7ea
// OEM
//#define	PAK0_CHECKSUM	0x78e135c

/*
=============================================================================

QUAKE FILESYSTEM

=============================================================================
*/


//
// in memory
//

typedef struct
{
	char	name[MAX_QPATH];
	int		filepos, filelen;
	qboolean	config;		// a file of a downloaded pak that only exec reads (FS_LoadExecFile); the rest of the engine does not see it
	qboolean	beside;		// a model or file beside one (.glb .md3 .frames .eject) of a downloaded pak: found only while no original of its model is installed
} packfile_t;

typedef struct pack_s
{
	char	filename[MAX_OSPATH];
	FILE	*handle;
	int		numfiles;
	packfile_t	*files;
	qboolean	downloaded;	// the pak arrived by download (its .dl marker): exec runs every file of it as the server's text
} pack_t;

char	fs_gamedir[MAX_OSPATH];
cvar_t	*fs_basedir;
cvar_t	*fs_cddir;
cvar_t	*fs_gamedirvar;

typedef struct filelink_s
{
	struct filelink_s	*next;
	char	*from;
	int		fromlength;
	char	*to;
} filelink_t;

filelink_t	*fs_links;

typedef struct searchpath_s
{
	char	filename[MAX_OSPATH];
	pack_t	*pack;		// only one of filename / pack will be used
	int		gamedir_rank;	// which game directory added this entry (higher = later = higher priority)
	struct searchpath_s *next;
	const char	*root;	// where its game folder is, for FS_FileSource: "install", "home", "cd", or "mount" for one a module named
} searchpath_t;

searchpath_t	*fs_searchpaths;
searchpath_t	*fs_base_searchpaths;	// without gamedirs
int				fs_gamedir_rank;		// rank handed to the last FS_AddGameDirectory
int				fs_base_gamedir_rank;	// fs_gamedir_rank at the end of FS_InitFilesystem (what FS_SetGamedir returns to)
qboolean		fs_gamedir_changed;		// the game directory has changed since the game started

/*
The folders of the game directories (basedir, cddir, the home folder) are matched without regard to case too: the one
path is in takes its spelling, and the names below it are looked up. Any other relative path (below the current folder,
where the game is started) is looked up whole, any other absolute path not at all.
*/
qboolean FS_CasePath (char *path)
{
	const char	*roots[3];
	int			i, len, keep = -1;

	roots[0] = fs_basedir ? fs_basedir->string : "";
	roots[1] = fs_cddir ? fs_cddir->string : "";
	roots[2] = Sys_HomeDir ();
	for (i = 0; i < 3; i++)
	{
		len = (int)strlen (roots[i]);
		if (len > keep && len && !Q_strncasecmp (path, (char *)roots[i], len) && path[len] == '/')
		{
			memcpy (path, roots[i], len);
			keep = len;
		}
	}
	if (keep < 0 && path[0] != '/')
		keep = 0;
	return Sys_CasePath (path, keep);
}

// path with the names on disk, in name (MAX_OSPATH * 2 characters); path itself when it does not fit
static const char *FS_DiskPath (char *name, const char *path)
{
	if (strlen (path) >= MAX_OSPATH * 2)
		return path;
	strcpy (name, path);
	FS_CasePath (name);
	return name;
}

// opens path with openfile, and when that fails, the same path with the names on disk
static FILE *FS_fopenRead (FILE *(*openfile) (const char *, const char *), const char *path, const char *mode)
{
	char		name[MAX_OSPATH * 2];
	const char	*disk;
	FILE		*f;

	f = openfile (path, mode);
	if (f)
		return f;
	disk = FS_DiskPath (name, path);
	return strcmp (disk, path) ? openfile (disk, mode) : NULL;
}

FILE *FS_fopen (const char *path, const char *mode)
{
	char	name[MAX_OSPATH * 2];

	if (mode[0] == 'r')
		return FS_fopenRead (fopen, path, mode);
	return fopen (FS_DiskPath (name, path), mode);
}

int FS_rename (const char *from, const char *to)
{
	char	name1[MAX_OSPATH * 2], name2[MAX_OSPATH * 2];

	return Sys_Rename (FS_DiskPath (name1, from), FS_DiskPath (name2, to));
}

int FS_remove (const char *path)
{
	char	name[MAX_OSPATH * 2];

	return remove (FS_DiskPath (name, path));
}

// path names a file or a folder, as given or with the names on disk
static qboolean FS_FileExists (const char *path)
{
	char		name[MAX_OSPATH * 2];
	const char	*disk;

	if (Sys_FileExists (path))
		return true;
	disk = FS_DiskPath (name, path);
	return strcmp (disk, path) && Sys_FileExists (disk);
}


/*

All of Quake's data access is through a hierchal file system, but the contents of the file system can be transparently merged from several sources.

The "base directory" is the path to the directory holding the quake.exe and all game directories.  The sys_* files pass this to host_init in quakeparms_t->basedir.  This can be overridden with the "-basedir" command line parm to allow code debugging in a different directory.  The base directory is
only used during filesystem initialization.

The "game directory" is the first tree on the search path and directory that all generated files (savegames, screenshots, demos, config files) will be saved to.  This can be overridden with the "-game" command line parameter.  The game directory can never be changed while quake is executing.  This is a precacution against having a malicious server instruct clients to write files over areas they shouldn't.

*/


/*
================
FS_filelength

The length of the open file, or -1 when it cannot be told or does not fit an int (the callers read the whole file into a block
sized by it, and ftell's long is 32 bits on Windows and carries more than an int on 64-bit Unix).
================
*/
int FS_filelength (FILE *f)
{
	long	pos;
	long	end;

	pos = ftell (f);
	fseek (f, 0, SEEK_END);
	end = ftell (f);
	fseek (f, pos, SEEK_SET);

	if (end < 0 || end > INT_MAX)
		return -1;
	return (int)end;
}


/*
============
FS_CreatePath

Creates any directories needed to store the given filename. The folders that exist are given their names on disk in
path first (FS_CasePath).
============
*/
void	FS_CreatePath (char *path)
{
	char	*ofs;
	
	FS_CasePath (path);
	for (ofs = path+1 ; *ofs ; ofs++)
	{
		if (*ofs == '/')
		{	// create the directory
			*ofs = 0;
			Sys_Mkdir (path);
			*ofs = '/';
		}
	}
}


/*
==============
FS_FCloseFile

For some reason, other dll's can't just cal fclose()
on files returned by FS_FOpenFile...
==============
*/
void FS_FCloseFile (FILE *f)
{
	fclose (f);
}


/*
===========
FS_FOpenFile

Finds the file in the search path.
returns filesize and an open FILE *
Used for streaming data out of either a pak file or
a seperate file.
===========
*/
// FS_OpenFile's answer for a file it opened whose length FS_filelength cannot give: the file is closed and not used
static int FS_RefuseFile (FILE **file, char *msg, int msgsize, const char *netpath)
{
	fclose (*file);
	*file = NULL;
	snprintf (msg, msgsize, "WARNING: %s is 2 GB or more, or its length cannot be told: it is not used\n", netpath);
	return -3;
}

typedef struct
{
	int					kind;		// FS_HIT_*
	qboolean			linked;		// the name is a link's, whether its file is there or not
	qboolean			onmain;		// the sound loader thread's search met a module source before a hit: the main thread loads
	qboolean			serverall;	// an entry a module inserted as a server's, a pak that arrived by download
	int					rank;		// the game directory's (0 for a link's file)
	char				path[MAX_OSPATH * 2];	// a link's or a folder's file on disk (a folder's name is up to MAX_OSPATH - 11 and the file's name below it)
	const char			*folder;	// a folder's: the folder
	const searchpath_t	*search;	// a folder's or a pak's: the entry of the path
	const pack_t		*pack;		// a pak's: the pak and the file in it
	const packfile_t	*entry;
	fssourcehit_t		src;		// with an assembled list: the source's own answer (a module's: its length and origin)
} fshit_t;

#define FS_SEARCH_CONFIG	1	// the config files of a downloaded pak, and of a server's module asset, are found too (exec's second search)
#define FS_SEARCH_STREAM	2	// module sources are not asked: the file is opened as a FILE (FS_FOpenFile)
#define FS_SEARCH_THREAD	4	// the sound loader thread's: no module code, no guard, no line

const char *const	fs_original_types[2] = { ".mdx", ".md2" };

static qboolean FS_OriginalInstalled (const char *name);

/*
The name in one entry of the path: a folder's file (the hit's *file is open: the caller closes it) or a pak's file. Prints nothing and
writes no global: the sound loader thread runs it.
*/
static qboolean FS_SearchEntry (const searchpath_t *search, char *filename, qboolean config, fshit_t *hit, FILE **file)
{
	const pack_t	*pak;
	int				i;

	// is the element a pak file?
	if (search->pack)
	{
	// look through all the pak file elements
		pak = search->pack;
		for (i=0 ; i<pak->numfiles ; i++)
			if (!Q_strcasecmp (pak->files[i].name, filename) && (config || !pak->files[i].config)
				&& (!pak->files[i].beside || !FS_OriginalInstalled (filename)))
			{	// found it!
				hit->kind = FS_HIT_PACK;
				hit->rank = search->gamedir_rank;
				hit->search = search;
				hit->pack = pak;
				hit->entry = &pak->files[i];
				return true;
			}
		return false;
	}

	// check a file in the directory tree
	if (snprintf (hit->path, sizeof(hit->path), "%s/%s",search->filename, filename) >= (int)sizeof(hit->path)
		|| !FS_FileExists (hit->path))
		return false;
	*file = FS_fopen (hit->path, "rb");
	if (*file && !Sys_FileIsRegular (*file))
	{	// a folder or a device of that name (a folder opens on Linux) is not the file: the search goes on
		fclose (*file);
		*file = NULL;
	}
	if (!*file)
		return false;
	hit->kind = FS_HIT_FOLDER;
	hit->rank = search->gamedir_rank;
	hit->search = search;
	hit->folder = search->filename;
	return true;
}

/*
An original of the model whose new-format file, or file beside one, is name (name without its type, with .mdx or .md2) is in a folder or pak of the
path, a downloaded pak's included. Each entry of fs_searchpaths is asked directly: no module source, no link, no guard and no line, so
the sound loader thread may run it. It does not see a link's file or a module's source.
*/
static qboolean FS_OriginalInstalled (const char *name)
{
	const searchpath_t	*s;
	const char	*file = strrchr (name, '/'), *type = strrchr (file ? file : name, '.');
	char		original[MAX_QPATH];
	fshit_t		hit;
	FILE		*f;
	int			i;

	if (!type)
		return false;
	for (i = 0 ; i < (int)(sizeof(fs_original_types) / sizeof(fs_original_types[0])) ; i++)
	{
		if (snprintf (original, sizeof(original), "%.*s%s", (int)(type - name), name, fs_original_types[i]) >= (int)sizeof(original))
			continue;
		for (s = fs_searchpaths ; s ; s = s->next)
		{
			f = NULL;
			if (!FS_SearchEntry (s, original, false, &hit, &f))
				continue;
			if (f)
				fclose (f);
			return true;
		}
	}
	return false;
}

/*
The search with an assembled list (kpassets.h): the first source that has the name, a module's source included unless the open is a
streamed one. A folder's or pak's own hit is then made by FS_SearchEntry in the entry the list found.
*/
static qboolean FS_SearchList (char *filename, int flags, fshit_t *hit, FILE **file)
{
	int		found, asked = 0;

	if (flags & FS_SEARCH_CONFIG)
		asked |= FS_SRC_CONFIG;
	if (flags & FS_SEARCH_STREAM)
		asked |= FS_SRC_NOMODULE;
	if (flags & FS_SEARCH_THREAD)
		asked |= FS_SRC_THREAD;
	found = FS_SourcesLookup (filename, asked, &hit->src);
	if (found == FS_SRC_ONMAIN)
		hit->onmain = true;
	if (found != 1)
		return false;
	if (hit->src.kind == KP_ASSETSOURCE_MODULE)
	{
		hit->kind = FS_HIT_MODULE;
		hit->rank = hit->src.rank;
		return true;
	}
	hit->serverall = hit->src.origin == KP_ORIGIN_SERVER;
	if (!FS_SearchEntry (hit->src.entry, filename, (flags & FS_SEARCH_CONFIG) != 0, hit, file))
		return false;
	hit->rank = hit->src.rank;
	return true;
}

/*
The one search of the path by name (FS_OpenFile, FS_FileGamedir), unless the asset sources refuse every name: links first, then
each folder and pak in turn (the assembled list's order when there is one). The hit says which of them has the file. *file is a folder's or link's file, open (the caller closes it), else NULL. flags: FS_SEARCH_*. Prints nothing and writes
no global: the sound loader thread runs it.
*/
static qboolean FS_Search (char *filename, int flags, fshit_t *hit, FILE **file)
{
	searchpath_t	*search;
	filelink_t		*link;

	hit->kind = FS_HIT_NONE;
	hit->linked = false;
	hit->onmain = false;
	hit->serverall = false;
	*file = NULL;

	if (!(flags & FS_SEARCH_THREAD) && FS_SourcesActive () && FS_SourcesRefuse (filename))
		return false;

	// check for links
	for (link = fs_links ; link ; link=link->next)
	{
		if (!strncmp (filename, link->from, link->fromlength))
		{
			hit->linked = true;
			snprintf (hit->path, sizeof(hit->path), "%s%s",link->to, filename+link->fromlength);
			*file = FS_fopen (hit->path, "rb");
			if (*file && !Sys_FileIsRegular (*file))
			{	// a folder or a device: no file
				fclose (*file);
				*file = NULL;
			}
			if (!*file)
				return false;
			hit->kind = FS_HIT_LINK;
			hit->rank = 0;
			return true;
		}
	}

	if (FS_SourcesActive ())
		return FS_SearchList (filename, flags, hit, file);

//
// search through the path, one element at a time
//
	for (search = fs_searchpaths ; search ; search = search->next)
		if (FS_SearchEntry (search, filename, (flags & FS_SEARCH_CONFIG) != 0, hit, file))
			return true;
	return false;
}

/*
The open of FS_FOpenFile and FS_LoadFileThread: *file is the open file (NULL when none), hit says where it was found, and msg
gets the debug line to print ("" for none). flags: see FS_Search. Prints nothing and writes no global: the sound loader thread
runs it. A module source's asset has no file: the length is the source's. -1: not found, -2: the pak file cannot be opened
again (msg is its name), -3: the file is there but cannot be read (msg is the warning), -4: the thread's walk met a module source
before a hit (FS_SEARCH_THREAD).
*/
static int FS_OpenFile (char *filename, FILE **file, fshit_t *hit, char *msg, int msgsize, int flags)
{
	int		len;

	msg[0] = 0;

	if (!FS_Search (filename, flags, hit, file))
	{
		if (hit->onmain)
			return -4;
		if (!hit->linked)
			snprintf (msg, msgsize, "FindFile: can't find %s\n", filename);
		return -1;
	}

	if (hit->kind == FS_HIT_MODULE)
	{
		snprintf (msg, msgsize, "module source: %s\n", filename);
		return hit->src.length;
	}

	if (hit->kind == FS_HIT_PACK)
	{
	// open a new file on the pakfile
		*file = fopen (hit->pack->filename, "rb");
		if (!*file)
		{
			snprintf (msg, msgsize, "%s", hit->pack->filename);
			return -2;
		}
		snprintf (msg, msgsize, "PackFile: %s : %s\n", hit->pack->filename, filename);
		fseek (*file, hit->entry->filepos, SEEK_SET);
		len = hit->entry->filelen;
	}
	else
	{
		if (hit->kind == FS_HIT_LINK)
			snprintf (msg, msgsize, "link file: %s\n", hit->path);
		else
			snprintf (msg, msgsize, "FindFile: %s\n", hit->path);
		len = FS_filelength (*file);
	}
	if (len < 0)
		return FS_RefuseFile (file, msg, msgsize, hit->kind == FS_HIT_PACK ? hit->pack->filename : hit->path);
	return len;
}

// FS_OpenFile with its lines printed and its errors raised
static int FS_OpenFileLogged (char *filename, FILE **file, int warn, int flags, fshit_t *hit)
{
	char	msg[MAX_OSPATH * 3];
	int		len;

	len = FS_OpenFile (filename, file, hit, msg, sizeof(msg), flags);
	if (len == -2)
		Com_Error (ERR_FATAL, "Couldn't reopen %s", msg);
	if (len == -3)
	{
		Com_Printf ("%s", msg);
		return -1;
	}
	if (len >= 0 || warn)
		Com_DPrintf ("%s", msg);
	return len;
}

int FS_FOpenFile (char *filename, FILE **file, int warn)
{
	fshit_t	hit;

	return FS_OpenFileLogged (filename, file, warn, FS_SEARCH_STREAM, &hit);
}

// fills from with where the search found the file; len below 0 means it found none
static void FS_FromHit (int len, const fshit_t *hit, fsfrom_t *from)
{
	from->kind = len < 0 ? FS_HIT_NONE : hit->kind;
	from->rank = len < 0 ? -1 : hit->rank;
}

int FS_FOpenFileFrom (char *filename, FILE **file, fsfrom_t *from)
{
	fshit_t	hit;
	int		len = FS_OpenFileLogged (filename, file, 1, 0, &hit);

	FS_FromHit (len, &hit, from);
	return len;
}


/*
=================
FS_ReadFile

Properly handles partial reads
=================
*/
#define	MAX_READ	0x10000		// read in blocks of 64k
void FS_Read (void *buffer, int len, FILE *f)
{
	int		block, remaining;
	int		read;
	byte	*buf;

	buf = (byte *)buffer;

	// read in chunks for progress bar
	remaining = len;
	while (remaining)
	{
		block = remaining;
		if (block > MAX_READ)
			block = MAX_READ;
		read = fread (buf, 1, block, f);
		if (read != block)
			Com_Error (ERR_FATAL, "FS_Read: %i of %i bytes read", len - remaining + read, len);

		// do some progress bar thing here...

		remaining -= read;
		buf += read;
	}
}

/*
============
FS_LoadFile, FS_LoadFileFrom

Filename are reletive to the quake search path
a null buffer will just return the file length without loading
from (not NULL) says where the file was found: its kind (FS_HIT_*) and rank (-1 when it is not there)
============
*/
// the bytes of a module source's asset, copied once into zone memory (a length-only lookup: its length); -1 when the source cannot give them
static int FS_LoadModuleFile (char *path, const fshit_t *hit, void **buffer)
{
	kpasset_t	asset;

	if (!buffer)
		return hit->src.length;
	*buffer = NULL;
	if (!FS_SourcesLoadModule (&hit->src, path, Z_Malloc, &asset))
		return -1;
	*buffer = (void *)asset.data;
	return asset.length;
}

int FS_LoadFileFrom (char *path, void **buffer, fsfrom_t *from)
{
	byte	*buf;
	FILE	*h;
	fshit_t	hit;
	int		len;

	buf = NULL;	// quiet compiler warning

// look for it in the filesystem or pack files
	len = FS_OpenFileLogged (path, &h, 1, 0, &hit);
	if (from)
		FS_FromHit (len, &hit, from);
	if (hit.kind == FS_HIT_MODULE)
	{
		len = FS_LoadModuleFile (path, &hit, buffer);
		if (from && len < 0)
		{
			from->kind = FS_HIT_NONE;
			from->rank = -1;
		}
		return len;
	}
	if (!h)
	{
		if (buffer)
			*buffer = NULL;
		return -1;
	}
	
	if (!buffer)
	{
		fclose (h);
		return len;
	}

	buf = Z_Malloc(len);
	*buffer = buf;

	FS_Read (buf, len, h);

	fclose (h);

	return len;
}

int FS_LoadFile (char *path, void **buffer)
{
	return FS_LoadFileFrom (path, buffer, NULL);
}

/*
============
FS_LoadGameFolderFile

FS_LoadFile of a loose file in the game folder in play only: never a pak, a link, a module source or another folder of
the search path. -1 (and NULL) when it is not there, cannot be read or is longer than max bytes.
============
*/
int FS_LoadGameFolderFile (const char *path, int max, void **buffer)
{
	char	netpath[MAX_OSPATH * 2];
	FILE	*f;
	byte	*buf;
	int		len;

	*buffer = NULL;
	if (!FS_NameInGame (path) || snprintf (netpath, sizeof(netpath), "%s/%s", fs_gamedir, path) >= (int)sizeof(netpath))
		return -1;
	f = FS_fopen (netpath, "rb");
	if (!f)
		return -1;
	len = FS_filelength (f);
	buf = len >= 0 && len <= max ? Z_Malloc (len) : NULL;
	if (buf && (int)fread (buf, 1, len, f) != len)
	{
		Z_Free (buf);
		buf = NULL;
	}
	fclose (f);
	if (!buf)
		return -1;
	*buffer = buf;
	return len;
}


// name as the file system reads it, in out: the folders split at '/' or '\' and joined with '/', without empty or "."
// folders or the dots and spaces a name ends with (Windows opens the same file without them). false: it does not fit
static qboolean FS_CleanName (const char *name, char *out, int outsize)
{
	const char	*p;
	int			len, keep, n = 0;

	for (p = name ; *p ; p += len + (p[len] != 0))
	{
		len = (int)strcspn (p, "/\\");
		for (keep = len ; keep && (p[keep - 1] == '.' || p[keep - 1] == ' ') ; keep--)
			;
		if (!keep)
			continue;
		if (n + keep + 2 > outsize)
			return false;
		if (n)
			out[n++] = '/';
		memcpy (out + n, p, keep);
		n += keep;
	}
	out[n] = 0;
	return true;
}

// the last part of name (a clean name of a loose file) as the folder the file was found in (the hit's) lists it: Windows also
// opens a file by its short name. false: that name does not fit
static qboolean FS_ListedName (char *name, int size, const fshit_t *hit)
{
	char			netpath[MAX_OSPATH * 2], *file = strrchr (name, '/');
	const char		*found;
	int				room;
	qboolean		fits;

	file = file ? file + 1 : name;
	room = size - (int)(file - name);
	if (hit->kind == FS_HIT_FOLDER)
		fits = snprintf (netpath, sizeof(netpath), "%s/%s", hit->folder, name) < (int)sizeof(netpath);
	else
		fits = snprintf (netpath, sizeof(netpath), "%s", hit->path) < (int)sizeof(netpath);
	if (fits && FS_FileExists (netpath))
	{
		FS_CasePath (netpath);
		found = Sys_FindFirst (netpath, 0, SFF_SUBDIR);
		found = found ? strrchr (found, '/') : NULL;
		if (found && snprintf (file, room, "%s", found + 1) >= room)
			room = 0;
		Sys_FindClose ();
	}
	return room > 0;
}

/*
True when a loose file exec found by path is one a download writes: a type the game downloads (FS_DownloadAllowed), the
file a download writes while it arrives (its name with .tmp or .tm2 for its type, kept when it stops), a pak waiting for
the next start (.new) and a file a redownload moved aside (.bak, .bak1 to .bak99). The name is the file's own, however
path spells it (FS_CleanName, FS_ListedName); one too long to tell counts as a download's. hit is where the search found it.
*/
static qboolean FS_DownloadWrote (const char *path, const fshit_t *hit)
{
	char		name[MAX_OSPATH], beside[MAX_OSPATH];
	const char	*file, *ext;

	if (!FS_CleanName (path, name, sizeof(name)) || !FS_ListedName (name, sizeof(name), hit) || FS_DownloadAllowed (name))
		return true;
	file = strrchr (name, '/');
	ext = strrchr (file ? file : name, '.');
	if (!ext)
		return false;
	if (!Q_stricmp ((char *)ext, ".tmp") || !Q_stricmp ((char *)ext, ".tm2"))
		return true;
	if (Q_stricmp ((char *)ext, ".new") && (Q_strncasecmp ((char *)ext, ".bak", 4) || ext[4 + strspn (ext + 4, "0123456789")]))
		return false;
	snprintf (beside, sizeof(beside), "%.*s", (int)(ext - name), name);
	return FS_DownloadAllowed (beside);
}

// whether a server could have sent the file the hit found: any file of a pak that arrived by download or of an entry a module
// inserted as a server's, a loose or link file a download writes, what a module source declares as a server's
static qboolean FS_HitFromServer (const fshit_t *hit, const char *path)
{
	if (hit->kind == FS_HIT_MODULE)
		return hit->src.origin == KP_ORIGIN_SERVER;
	if (hit->serverall)
		return true;
	if (hit->kind == FS_HIT_PACK)
		return hit->pack->downloaded;
	return FS_DownloadWrote (path, hit);
}

/*
=============
FS_LoadExecFile

The text file exec reads, in memory from Z_Malloc (free with FS_FreeFile), -1 when there is none. *fromserver says a
server could have sent it, so its text runs as the server's: any file of a pak that arrived by download (its config files
are read only here, after a search that does not find the name anywhere else), and a loose file a download writes
(FS_DownloadWrote: a player model's skinfolder.txt or extras.txt, a download's .tmp file). The player's own config files
are neither.
=============
*/
int FS_LoadExecFile (char *path, void **buffer, qboolean *fromserver)
{
	char	msg[MAX_OSPATH * 3];
	fshit_t	hit;
	FILE	*h;
	int		len;

	*buffer = NULL;
	len = FS_OpenFile (path, &h, &hit, msg, sizeof(msg), 0);
	if (len == -1)
		len = FS_OpenFile (path, &h, &hit, msg, sizeof(msg), FS_SEARCH_CONFIG);
	if (len == -2)
		Com_Error (ERR_FATAL, "Couldn't reopen %s", msg);
	if (len == -3)
		Com_Printf ("%s", msg);
	if (len < 0)
		return -1;
	Com_DPrintf ("%s", msg);
	*fromserver = FS_HitFromServer (&hit, path);
	if (hit.kind == FS_HIT_MODULE)
		return FS_LoadModuleFile (path, &hit, buffer);
	*buffer = Z_Malloc (len);
	FS_Read (*buffer, len, h);
	fclose (h);
	return len;
}


/*
=============
FS_LoadFileThread

FS_LoadFile for the sound loader thread (client/snd_async.c): the file in malloc'ed memory, to be freed with free. It
prints nothing and writes no engine state of its own; it reads the search path, which FS_SetGamedir and FS_Link_f change
only after S_AsyncWait, and the file names it opens are matched without regard to case through Sys_CasePath, whose
folder-name cache on Unix is locked (unix/q_shunix.c). -1 (and NULL) when the file is not there or cannot be read;
FS_LOAD_ON_MAIN (and NULL) when the name's walk of the assembled list meets a module source before a hit (qcommon/kpassets.h):
the main thread loads the sound.
=============
*/
int FS_LoadFileThread (char *path, void **buffer)
{
	char	msg[MAX_OSPATH * 3];
	fshit_t	hit;
	FILE	*h;
	int		len;
	byte	*buf;

	*buffer = NULL;
	len = FS_OpenFile (path, &h, &hit, msg, sizeof(msg), FS_SEARCH_THREAD);
	if (len == -4)
		return FS_LOAD_ON_MAIN;
	if (len < 0)
		return -1;
	buf = malloc (len ? len : 1);
	if (buf && (int)fread (buf, 1, len, h) != len)
	{
		free (buf);
		buf = NULL;
	}
	fclose (h);
	if (!buf)
		return -1;
	*buffer = buf;
	return len;
}


/*
=============
FS_FreeFile
=============
*/
void FS_FreeFile (void *buffer)
{
	Z_Free (buffer);
}

// 1 when the file can be opened for reading
static int FS_FileThere (const char *name)
{
	FILE	*f = FS_fopen (name, "rb");

	if (!f)
		return 0;
	fclose (f);
	return 1;
}

/*
=================
FS_PakMarkerName

The file that records a pak arrived by download: the pak's name and ".dl". A server cannot send it (FS_DownloadAllowed refuses the type), and
it is written before the downloaded pak takes its name.
=================
*/
static void FS_PakMarkerName (char *marker, int size, const char *packfile)
{
	Com_sprintf (marker, size, "%s.dl", packfile);
}

qboolean FS_MarkDownloadedPak (const char *packfile)
{
	char	marker[MAX_OSPATH + 8];
	FILE	*f;

	FS_PakMarkerName (marker, sizeof(marker), packfile);
	f = FS_fopen (marker, "wb");
	if (!f)
	{
		Com_Printf ("could not write %s: the downloaded pak is not kept\n", marker);
		return false;
	}
	fputs ("downloaded\n", f);
	return !fclose (f);
}

static qboolean FS_ConfigAllowed (const char *name);

// the types of file the game downloads, each in the folders it is kept in (FS_DownloadAllowed)
typedef struct
{
	const char				*ext;
	const char *const		*folders;
	qboolean				beside;		// a model or file beside one that a downloaded pak's original hides (FS_KeepDownloadTypes)
} fsdltype_t;

static const fsdltype_t *FS_DownloadType (const char *name);

/*
The files of a pak that arrived by download: only the types of file that can be downloaded are kept, the other entries
(scripts, the readers' file types) are ignored, as they would not have been downloaded as files. The files a mod's
config is (a name with any or no extension, as a mod execs it) stay as config files that only exec reads; program
libraries do not. A model or file beside a model in the renderer's other formats (.glb .md3 .frames .eject) is found
only while no original of its model (.mdx, .md2) is installed, the pak's own included (FS_SearchEntry): a download never
stands in for an installed model for good. Returns how many are kept, at the front of files.
*/
static int FS_KeepDownloadTypes (const char *packfile, packfile_t *files, int numfiles)
{
	const fsdltype_t	*type;
	int		i, kept = 0;

	for (i=0 ; i<numfiles ; i++)
	{
		type = FS_DownloadType (files[i].name);
		files[i].config = !type && FS_ConfigAllowed (files[i].name);
		files[i].beside = type && type->beside;
		if (files[i].config || type)
			files[kept++] = files[i];
	}
	if (kept < numfiles)
		Com_Printf ("%s: %i of %i files ignored (not a type the game downloads)\n", packfile, numfiles - kept, numfiles);
	return kept;
}

/*
=================
FS_LoadPackFile

Takes an explicit (not game tree related) path to a pak file.

Loads the header and directory, adding the files at the beginning
of the list so they override previous pack files.

asdownload: the pak is filtered as one that arrived by download (its .dl marker is not needed on disk).
=================
*/
pack_t *FS_LoadPackFile (char *packfile, qboolean asdownload)
{
	dpackheader_t	header;
	int				i, packlen;
	packfile_t		*newfiles;
	int				numpackfiles;
	pack_t			*pack;
	FILE			*packhandle;
	qboolean		downloaded = false;
	const char		*refusal;
	char			marker[MAX_OSPATH + 8];
	dpackfile_t		info[MAX_FILES_IN_PACK];

	packhandle = FS_fopenRead (Sys_FOpenShared, packfile, "rb");
	if (!packhandle)
		return NULL;

	// the header, and the directory it names, inside the file
	newfiles = NULL;
	packlen = FS_filelength (packhandle);
	if (packlen < 0)
	{
		refusal = "is too large";
		goto refused;
	}
	if (fread (&header, 1, sizeof(header), packhandle) != sizeof(header) || LittleLong(header.ident) != IDPAKHEADER)
	{
		refusal = "is not a packfile";
		goto refused;
	}
	header.dirofs = LittleLong (header.dirofs);
	header.dirlen = LittleLong (header.dirlen);

	if (header.dirlen < 0 || header.dirlen % sizeof(dpackfile_t))
	{
		refusal = "has a directory that is not a whole number of entries";
		goto refused;
	}
	numpackfiles = header.dirlen / sizeof(dpackfile_t);

	if (numpackfiles > MAX_FILES_IN_PACK)
	{
		refusal = "has too many files";
		goto refused;
	}
	if (header.dirofs < 0 || header.dirofs > packlen - header.dirlen)
	{
		refusal = "has a directory outside the file";
		goto refused;
	}

	fseek (packhandle, header.dirofs, SEEK_SET);
	if (fread (info, 1, header.dirlen, packhandle) != header.dirlen)
	{
		refusal = "has a directory that cannot be read";
		goto refused;
	}

#ifdef NO_ADDONS
// crc the directory to check for modifications
	if (Com_BlockChecksum ((void *)info, header.dirlen) != PAK0_CHECKSUM)
	{
		fclose (packhandle);
		return NULL;
	}
#endif
// parse the directory: the names end within their fields, the files are inside the pak
	newfiles = Z_Malloc (numpackfiles * sizeof(packfile_t));
	for (i=0 ; i<numpackfiles ; i++)
	{
		info[i].name[sizeof(info[i].name) - 1] = 0;
		strcpy (newfiles[i].name, info[i].name);
		newfiles[i].filepos = LittleLong(info[i].filepos);
		newfiles[i].filelen = LittleLong(info[i].filelen);
		if (newfiles[i].filepos < 0 || newfiles[i].filelen < 0 || newfiles[i].filepos > packlen - newfiles[i].filelen)
		{
			refusal = "has a file outside it";
			goto refused;
		}
	}

	// a pak that arrived by download: only the types of file that can be downloaded are kept, and every file of it runs as
	// the server's text when exec'd
	FS_PakMarkerName (marker, sizeof(marker), packfile);
	if (asdownload || FS_FileThere (marker))
	{
		downloaded = true;
		numpackfiles = FS_KeepDownloadTypes (packfile, newfiles, numpackfiles);
	}

	pack = Z_Malloc (sizeof (pack_t));
	strcpy (pack->filename, packfile);
	pack->handle = packhandle;
	pack->numfiles = numpackfiles;
	pack->files = newfiles;
	pack->downloaded = downloaded;

	Com_DPrintf ("Added packfile %s (%i files)\n", packfile, numpackfiles);
	return pack;

refused:
	Com_Printf ("WARNING: %s %s and is not used\n", packfile, refusal);
	if (newfiles)
		Z_Free (newfiles);
	fclose (packhandle);
	return NULL;
}


/*
================
FS_AddGameDirectory

Sets fs_gamedir, adds the directory to the head of the path,
then loads and adds pak1.pak pak2.pak ... 
================
*/
/*
================
FS_CheckPathLength

Every game directory path is kept in a MAX_OSPATH (128) buffer (fs_gamedir, searchpath_t.filename, the pak file names pakN.pak under it). A longer
basedir / cddir used to overflow those buffers by strcpy (heap corruption, a crash at start-up, typically of a dedicated server started from a deep
folder). Fail early, with the name of the setting, instead.
================
*/
static qboolean FS_PathTooLong (const char *path, int suffix)
{
	// the longest name built under a game directory is dir "/pak9.pak" (9 characters) and the terminator; suffix: what is appended to path first ("/main")
	return strlen (path) + suffix + 10 >= MAX_OSPATH;
}

qboolean FS_PathIsAbsolute (const char *path)
{
	return path[0] == '/' || path[0] == '\\' || (path[0] && path[1] == ':');
}

void FS_CheckPathLength (const char *what, const char *path, int suffix)
{
	if (FS_PathTooLong (path, suffix))
		Sys_Error ("%s is too long: \"%s\" has %i characters, the limit is %i. Move the game to a shorter folder or give a shorter %s.",
			what, path, (int)strlen (path), MAX_OSPATH - 11 - suffix, what);
}

/*
================
FS_ReservedDeviceName

True when NAME is a Windows device name (CON, PRN, AUX, NUL, CONIN$, CONOUT$, COM1-9, LPT1-9, and COM and LPT with a superscript 1, 2
or 3 in Windows-1252 or UTF-8), with or without an extension and trailing spaces: such a name opens the device, not a file or folder.
================
*/
static qboolean FS_ReservedDeviceName (const char *name)
{
	static const char	*const devices[] = {"con", "prn", "aux", "nul", "conin$", "conout$"};
	const unsigned char	*d;
	size_t	len = strcspn (name, ".");
	size_t	i;

	while (len && name[len - 1] == ' ')
		len--;
	for (i = 0 ; i < sizeof(devices) / sizeof(devices[0]) ; i++)
		if (len == strlen (devices[i]) && !Q_strncasecmp ((char *)name, (char *)devices[i], (int)len))
			return true;
	if (len < 4 || len > 5 || (Q_strncasecmp ((char *)name, "com", 3) && Q_strncasecmp ((char *)name, "lpt", 3)))
		return false;
	d = (const unsigned char *)name + 3;
	if (len == 5)
	{
		if (d[0] != 0xc2)
			return false;
		d++;
	}
	return (len == 4 && d[0] >= '1' && d[0] <= '9') || d[0] == 0xb9 || d[0] == 0xb2 || d[0] == 0xb3;
}

/*
================
FS_GamedirProblem

Why DIR cannot be the game directory, or NULL when it can: a single folder name (no path separators, ':' or control characters; not "."
or ".."; not starting with a dot or ending with a dot or space, which Windows drops, so " " or ". " would name the base folder itself;
not a Windows device name), or the empty name (the base game directory). The base, CD and home folders plus the name must stay within the
path limit (FS_CheckPathLength).
================
*/
const char *FS_GamedirProblem (const char *dir)
{
	const char	*c;
	size_t		len = strlen (dir);
	int			suffix = 1 + (int)len;

	for (c = dir ; *c ; c++)
	{
		if (*c == '/' || *c == '\\' || *c == ':')
			return "it should be a single filename, not a path";
		if ((unsigned char)*c < ' ' || *c == 0x7f)
			return "it holds control characters";
	}
	if (dir[0] == '.' || (len && (dir[len - 1] == '.' || dir[len - 1] == ' ')))
		return "it starts with a dot or ends with a dot or space";
	if (FS_ReservedDeviceName (dir))
		return "it is the name of a Windows device";
	if (FS_PathTooLong (fs_basedir->string, suffix)
		|| (fs_cddir->string[0] && FS_PathTooLong (fs_cddir->string, suffix))
		|| (Sys_HomeDir ()[0] && FS_PathTooLong (Sys_HomeDir (), suffix)))
		return "it is too long";
	return NULL;
}

/*
("redownload" of a PAK, community patch readme "PAK update downloading"): a PAK that was downloaded while the old one was in use
is saved as pakN.pak.new. Before the PAKs are opened, the old one is moved to pakN.pak.bak (.bak1 ... when taken: never deleted) and the new
one takes its name. Printed on the console.
*/
static void FS_ApplyPendingPak (const char *pakfile)
{
	char	newname[MAX_OSPATH + 8], bak[MAX_OSPATH + 8];
	int		i;

	if (strlen (pakfile) + 8 >= sizeof(newname))
		return;
	sprintf (newname, "%s.new", pakfile);
	if (!FS_FileThere (newname))
		return;
	if (FS_FileThere (pakfile))
	{
		sprintf (bak, "%s.bak", pakfile);
		for (i = 1; FS_FileThere (bak) && i < 100; i++)
			sprintf (bak, "%s.bak%i", pakfile, i);
		if (FS_FileThere (bak) || FS_rename (pakfile, bak))
		{
			Com_Printf ("WARNING: %s was downloaded but %s cannot be moved aside; the old PAK stays in use\n", newname, pakfile);
			return;
		}
		Com_Printf ("%s kept as %s\n", pakfile, bak);
	}
	if (FS_rename (newname, pakfile))
		Com_Printf ("WARNING: cannot rename %s to %s\n", newname, pakfile);
	else
		Com_Printf ("%s is now in use (downloaded earlier)\n", pakfile);
}

// closes the pak of the entry and frees it
static void FS_FreeSearchPath (searchpath_t *s)
{
	if (s->pack)
	{
		fclose (s->pack->handle);
		Z_Free (s->pack->files);
		Z_Free (s->pack);
	}
	Z_Free (s);
}

/*
Adds DIR, with the names of its folders on disk, and its pak files to the head of the search path with the rank
fs_gamedir_rank, and makes it fs_gamedir. root: where it is ("install", "home" or "cd").
*/
static void FS_AddSearchDirectory (char *dir, const char *root)
{
	int				i;
	searchpath_t	*search;
	pack_t			*pak;
	char			path[MAX_OSPATH], pakfile[MAX_OSPATH];

	FS_CheckPathLength ("game directory path", dir, 0);
	strcpy (path, dir);
	FS_CasePath (path);
	strcpy (fs_gamedir, path);

	//
	// add the directory to the search path
	//
	search = Z_Malloc (sizeof(searchpath_t));
	strcpy (search->filename, path);
	search->gamedir_rank = fs_gamedir_rank;
	search->root = root;
	search->next = fs_searchpaths;
	fs_searchpaths = search;

	//
	// add any pak files in the format pak0.pak pak1.pak, ...
	//
	for (i=0; i<10; i++)
	{
		Com_sprintf (pakfile, sizeof(pakfile), "%s/pak%i.pak", path, i);
		FS_CasePath (pakfile);
		FS_ApplyPendingPak (pakfile);
		pak = FS_LoadPackFile (pakfile, false);
		if (!pak)
			continue;
		search = Z_Malloc (sizeof(searchpath_t));
		search->pack = pak;
		search->gamedir_rank = fs_gamedir_rank;
		search->root = root;
		search->next = fs_searchpaths;
		fs_searchpaths = search;		
	}


}

// a game folder of the cddir folder or of the installation (root "cd" or "install")
static void FS_AddRootDirectory (char *dir, const char *root)
{
	fs_gamedir_rank++;
	FS_AddSearchDirectory (dir, root);
}

void FS_AddGameDirectory (char *dir)
{
	FS_AddRootDirectory (dir, "install");
}

/*
================
FS_AddHomeDirectory

Adds the home folder's DIR (Sys_HomeDir: ~/.kingpin on Linux; none on Windows) after the install's game directory DIR,
with the same rank, so it is searched first, and creates it: it is the game directory FS_Gamedir gives from now on, so
the engine's own files (config, saves, demos, downloads, screenshots, logs) are written there. The game library builds
its own file names from basedir and game, so it keeps the install's game directory.
================
*/
static void FS_AddHomeDirectory (char *dir)
{
	const char	*home = Sys_HomeDir ();
	char		path[MAX_OSPATH];

	if (!home[0])
		return;
	FS_CheckPathLength ("home folder", home, 1 + (int)strlen (dir));
	Com_sprintf (path, sizeof(path), "%s/%s/", home, dir);
	FS_CreatePath (path);
	path[strlen (path) - 1] = 0;
	FS_AddSearchDirectory (path, "home");
}

/*
===========
FS_FileGamedir

(refimport_t.FS_FileGamedir): which game directory FS_FOpenFile would take the file from, as a rank:
higher = the directory was added later = higher priority (a mod over main). The loose files and the .pak files of one
game directory share one rank, although the .paks are searched first. -1 when the file does not exist.
===========
*/
int FS_FileGamedir (char *filename)
{
	fshit_t	hit;
	FILE	*f;

	if (!FS_Search (filename, 0, &hit, &f))
		return -1;
	if (f)
		fclose (f);
	return hit.rank;
}

/*
===========
FS_FileGamedirThread

FS_FileGamedir for the sound loader thread: prints nothing and writes no global. FS_LOAD_ON_MAIN when the walk meets a module
source before a hit (see FS_LoadFileThread).
===========
*/
int FS_FileGamedirThread (char *filename)
{
	fshit_t	hit;
	FILE	*f;
	qboolean found = FS_Search (filename, FS_SEARCH_THREAD, &hit, &f);

	if (f)
		fclose (f);
	if (hit.onmain)
		return FS_LOAD_ON_MAIN;
	return found ? hit.rank : -1;
}

/*
===========
FS_HasFiles

Whether any game directory on the search path has a file below DIR ("music/") ending in EXT
(".ogg"), loose or in a .pak. The music code asks it to tell "no music installed" (stay silent, as the 1999 engine) from "this track
is missing" (one line).
===========
*/
qboolean FS_HasFiles (char *dir, char *ext)
{
	searchpath_t	*search;
	pack_t			*pak;
	char			pattern[MAX_OSPATH];
	int				i, dl = strlen (dir), el = strlen (ext), nl;
	qboolean		found;

	for (search = fs_searchpaths ; search ; search = search->next)
	{
		if (search->pack)
		{
			pak = search->pack;
			for (i=0 ; i<pak->numfiles ; i++)
			{
				nl = strlen (pak->files[i].name);
				if (!pak->files[i].config && nl > dl + el && !Q_strncasecmp (pak->files[i].name, dir, dl) && !Q_strcasecmp (pak->files[i].name + nl - el, ext))
					return true;
			}
		}
		else
		{
			Com_sprintf (pattern, sizeof(pattern), "%s/%s*%s", search->filename, dir, ext);
			FS_CasePath (pattern);
			found = Sys_FindFirst (pattern, 0, SFF_SUBDIR | SFF_HIDDEN | SFF_SYSTEM) != NULL;
			Sys_FindClose ();
			if (found)
				return true;
		}
	}
	return false;
}

// a name that can reach outside the game folders: "..", a leading / or backslash, or a ':' (a drive or a stream)
qboolean FS_NameLeavesGame (const char *name)
{
	return strstr (name, "..") || name[0] == '/' || name[0] == '\\' || strchr (name, ':');
}

/*
================
FS_NameInGame

True when a name a command was given stays inside the game folders (FS_NameLeavesGame). Otherwise prints why and returns false.
================
*/
qboolean FS_NameInGame (const char *name)
{
	if (FS_NameLeavesGame (name))
	{
		Com_Printf ("%s: a name with \"..\", \":\" or a leading slash is not allowed\n", name);
		return false;
	}
	return true;
}

/*
================
FS_NameInGameUnder

As FS_NameInGame for a name that is read under a folder (prefix, with its slash: "env/" for a sky): ".." is allowed when the name
joined to the prefix never climbs above the game folder ("../textures/sky/x" under "env/" is "textures/sky/x"). A ':', a backslash,
a leading slash and a component of three or more dots are never allowed. Otherwise prints why and returns false.
================
*/
qboolean FS_NameInGameUnder (const char *prefix, const char *name)
{
	char		path[MAX_OSPATH];
	const char	*p;
	int			depth = 0, len;

	if (name[0] != '/' && !strchr (name, '\\') && !strchr (name, ':')
		&& snprintf (path, sizeof(path), "%s%s", prefix, name) < (int)sizeof(path))
	{
		for (p = path ; *p ; p += len + (p[len] == '/'))
		{
			len = strcspn (p, "/");
			if (len == 2 && p[0] == '.' && p[1] == '.')
				depth--;
			else if (len > 2 && strspn (p, ".") == len)
				depth = -1;
			else if (len && !(len == 1 && p[0] == '.'))
				depth++;
			if (depth < 0)
				break;
		}
		if (!*p)
			return true;
	}
	Com_Printf ("%s: a name that leaves the game folders, or with \":\", a backslash or a leading slash, is not allowed\n", name);
	return false;
}

// the folders a type of downloaded file belongs in (a NULL list: the root of the game folder, a name without a slash)
static const char *const fs_dl_maps[] = {"maps/", NULL};
static const char *const fs_dl_models[] = {"models/", "players/", "sprites/", NULL};
static const char *const fs_dl_images[] = {"textures/", "env/", "pics/", "models/", "players/", "sprites/", NULL};
static const char *const fs_dl_sounds[] = {"sound/", NULL};
static const char *const fs_dl_players[] = {"players/", NULL};
static const char *const fs_dl_meshes[] = {"models/", "players/", NULL};

static qboolean FS_InFolders (const char *name, const char *const *folders)
{
	int		i;

	if (!folders)
		return !strchr (name, '/');
	for (i = 0 ; folders[i] ; i++)
	{
		int		len = (int)strlen (folders[i]);

		if (!Q_strncasecmp ((char *)name, (char *)folders[i], len) && name[len])
			return true;
	}
	return false;
}

/*
================
FS_ConfigAllowed

True when a file of a downloaded pak may be kept as a config file for exec: any name that stays in the game folders, but not a
program library or program (.dll, .so, .dylib, .exe), whose type is checked here and not exec's business.
================
*/
static qboolean FS_ConfigAllowed (const char *name)
{
	static const char *const programs[] = {".dll", ".so", ".dylib", ".exe"};
	const char	*ext;
	int			i;

	if (!name[0] || FS_NameLeavesGame (name) || strchr (name, '\\'))
		return false;
	ext = strrchr (name, '.');
	if (ext && !strchr (ext, '/'))
		for (i = 0 ; i < (int)(sizeof(programs) / sizeof(programs[0])) ; i++)
			if (!Q_stricmp ((char *)ext, (char *)programs[i]))
				return false;
	return true;
}

static const fsdltype_t	fs_dl_types[] = {
	{".bsp", fs_dl_maps}, {".md2", fs_dl_models}, {".mdx", fs_dl_models}, {".sp2", fs_dl_models},
	{".glb", fs_dl_meshes, true}, {".md3", fs_dl_meshes, true}, {".frames", fs_dl_meshes, true}, {".eject", fs_dl_meshes, true},
	{".tga", fs_dl_images}, {".pcx", fs_dl_images}, {".png", fs_dl_images}, {".jpg", fs_dl_images},
	{".wav", fs_dl_sounds}, {".ogg", fs_dl_sounds}, {".pak", NULL}
};
static const fsdltype_t	fs_dl_lists = {NULL, fs_dl_players};	// skinfolder.txt and extras.txt

// the row of a name that may be downloaded (FS_DownloadAllowed), or NULL
static const fsdltype_t *FS_DownloadType (const char *name)
{
	const char	*file, *ext;
	int			i;

	if (!name[0] || FS_NameLeavesGame (name) || strchr (name, '\\'))
		return NULL;
	file = strrchr (name, '/');
	file = file ? file + 1 : name;
	ext = strrchr (file, '.');
	if (!ext)
		return NULL;
	for (i = 0 ; i < (int)(sizeof(fs_dl_types) / sizeof(fs_dl_types[0])) ; i++)
		if (!Q_stricmp ((char *)ext, (char *)fs_dl_types[i].ext))
			return FS_InFolders (name, fs_dl_types[i].folders) ? &fs_dl_types[i] : NULL;
	if (!Q_stricmp ((char *)file, "skinfolder.txt") || !Q_stricmp ((char *)file, "extras.txt"))
		return FS_InFolders (name, fs_dl_lists.folders) ? &fs_dl_lists : NULL;
	return NULL;
}

/*
================
FS_DownloadAllowed

True when a file of this name may be downloaded from a server (the client asks for it, the server offers it): the types the game fetches
by itself, which the client asks for in CL_RequestNextDownload, each in the folders the game keeps that type in. Maps (.bsp: maps/),
models (.md2 .mdx .sp2: models/, players/, sprites/), the renderer's other model formats and their files beside a model (.glb .md3
.frames .eject: models/, players/; never .gltf, whose data are in other files, or .props, a player's own setting), images (.tga .pcx .png .jpg: textures/, env/, pics/, models/, players/, sprites/),
sounds (.wav .ogg: sound/), PAK files (.pak: the game folder itself) and the player model lists skinfolder.txt and extras.txt (players/).
Never a program library or a script, and never a name without a type. A name that can reach outside the game folders (FS_NameLeavesGame) or
has a backslash is refused too. In a pak that arrived by download, a file of the renderer's other model formats is found only while no
original of its model is installed (FS_KeepDownloadTypes).
================
*/
qboolean FS_DownloadAllowed (const char *name)
{
	return FS_DownloadType (name) != NULL;
}

/*
=============================================================================

The file system's side of the asset sources (qcommon/kpassets.h): upstream's list as the sources see it, the reads of one entry
of it, and the folders and paks a module names. The entries a module inserts are searchpath_t blocks that are not on fs_searchpaths
(FS_SetGamedir does not free them, FS_NextPath, FS_HasFiles and the game library's search do not see them): the assembled list
owns them and hands each to FS_UpUnmount when it leaves the list (the next assembly, FS_SourcesDrop, its registration's removal).

=============================================================================
*/

// a game name a module source may be asked for: relative, '/' between folders, no "..", ':' or backslash, 1 to 63 characters
static int FS_SourceNameOK (const char *name)
{
	size_t	len = strlen (name);

	return len && len <= FS_GAME_NAME_MAX && !FS_NameLeavesGame (name) && !strchr (name, '\\');
}

// 1 when a server-origin module asset of this name is found: a type the game downloads, with config a config file too
static int FS_SourceServerSeen (const char *name, int config)
{
	return FS_DownloadAllowed (name) || (config && FS_ConfigAllowed (name));
}

static int FS_UpCount (void)
{
	const searchpath_t	*s;
	int		n = 0;

	for (s = fs_searchpaths ; s ; s = s->next)
		n++;
	return n;
}

// the last '/' or backslash of a path (an absolute path a module gave may use either), or NULL
static char *FS_LastSeparator (char *path)
{
	char	*last = NULL;

	for (; *path; path++)
	{
		if (*path == '/' || *path == '\\')
			last = path;
	}
	return last;
}

// the game folder's name and a pak's file name, from the entry's path
static void FS_UpNames (const searchpath_t *s, kpupstreamentry_t *e)
{
	char		dir[MAX_OSPATH];
	const char	*last;

	snprintf (dir, sizeof(dir), "%s", s->pack ? s->pack->filename : s->filename);
	last = FS_LastSeparator (dir);
	if (s->pack)
	{
		if (snprintf (e->name, sizeof(e->name), "%s", last ? last + 1 : dir) < 0)	// cut when longer, silently
			e->name[0] = 0;
		if (last)
			dir[last - dir] = 0;
		last = FS_LastSeparator (dir);
	}
	if (snprintf (e->folder, sizeof(e->folder), "%s", last ? last + 1 : dir) < 0)
		e->folder[0] = 0;
}

static void FS_UpGet (int index, kpupstreamentry_t *e)
{
	const searchpath_t	*s = fs_searchpaths;

	while (index-- > 0 && s)
		s = s->next;
	if (!s)
		return;
	e->kind = s->pack ? KP_ASSETSOURCE_PACK : KP_ASSETSOURCE_FOLDER;
	e->group = s->gamedir_rank;
	e->origin = s->pack && s->pack->downloaded ? KP_ORIGIN_SERVER : KP_ORIGIN_LOCAL;
	e->entry = (void *)s;
	FS_UpNames (s, e);
}

// whether the entry has the file: silent, and it writes no global (the sound loader thread calls it)
static int FS_UpHas (void *entry, const char *name, int config, int *length)
{
	const searchpath_t	*s = entry;
	fshit_t		hit;
	FILE		*f = NULL;

	if (!FS_SearchEntry (s, (char *)name, config != 0, &hit, &f))
		return 0;
	if (f)
	{
		*length = FS_filelength (f);
		fclose (f);
	}
	else
		*length = hit.entry->filelen;
	return s->pack && s->pack->downloaded ? KP_ORIGIN_SERVER : KP_ORIGIN_LOCAL;
}

// the origin of the file the entry has: a loose file by the rule of a download's names
static int FS_UpOrigin (void *entry, const char *name)
{
	fshit_t		hit;
	FILE		*f = NULL;

	hit.serverall = false;
	if (!FS_SearchEntry (entry, (char *)name, false, &hit, &f))
		return KP_ORIGIN_LOCAL;
	if (f)
		fclose (f);
	return FS_HitFromServer (&hit, name) ? KP_ORIGIN_SERVER : KP_ORIGIN_LOCAL;
}

/*
Reads len bytes of the open file f into malloc'ed memory with a zero byte after them, and closes f: FS_TRY_OK and *data,
FS_TRY_NO_MEMORY, or FS_TRY_IO_ERROR for a short read. Writes no global.
*/
static int FS_ReadAll (FILE *f, int len, char **data)
{
	char		*buf = malloc ((size_t)len + 1);
	qboolean	ok = buf && (int)fread (buf, 1, len, f) == len;

	fclose (f);
	*data = NULL;
	if (!buf)
		return FS_TRY_NO_MEMORY;
	if (!ok)
	{
		free (buf);
		return FS_TRY_IO_ERROR;
	}
	buf[len] = 0;
	*data = buf;
	return FS_TRY_OK;
}

// the file's bytes in malloc'ed memory
static int FS_UpRead (void *entry, const char *name, kpasset_t *asset)
{
	fshit_t		hit;
	FILE		*f = NULL;
	char		*buf;
	int			len;

	if (!FS_SearchEntry (entry, (char *)name, false, &hit, &f))
		return 0;
	if (hit.kind == FS_HIT_PACK)
	{
		f = fopen (hit.pack->filename, "rb");
		if (!f)
			return 0;
		fseek (f, hit.entry->filepos, SEEK_SET);
		len = hit.entry->filelen;
	}
	else
		len = FS_filelength (f);
	if (len < 0 || len > KP_ASSET_MAX_LENGTH)
	{
		fclose (f);
		return 0;
	}
	if (FS_ReadAll (f, len, &buf) != FS_TRY_OK)
		return 0;
	asset->data = buf;
	asset->length = len;
	return 1;
}

// the longest path of a folder or a pak a module named, as opened: a folder as long as a game folder (room for "/pak9.pak" under
// it), a pak as long as its name in a searchpath_t or pack_t (MAX_OSPATH - 1; its marker ".dl" fits the buffer)
static int FS_UpLimit (int kind)
{
	return kind == KP_ASSETSOURCE_PACK ? MAX_OSPATH - 1 : MAX_OSPATH - 11;
}

// the path a module named, as the game's own folders are: with no trailing '/' or '\', an absolute path as it is, any other
// below the base folder. 1 and the result in out; else 0 and prints why: no path, a path of separators only or a bare drive
// ("C:"), or one over FS_UpLimit (kind) on the result
static int FS_UpResolve (int kind, const char *path, char *out, size_t size)
{
	size_t		len = strlen (path);
	int			total;

	if (!len)
	{
		Com_Printf ("asset sources: the path is empty\n");
		return 0;
	}
	while (len && (path[len - 1] == '/' || path[len - 1] == '\\'))
		len--;
	if (!len || (len == 2 && path[1] == ':'))
	{
		Com_Printf ("asset sources: the path \"%s\" is a root, not a folder or pack\n", path);
		return 0;
	}
	if (FS_PathIsAbsolute (path))
		total = snprintf (out, size, "%.*s", (int)len, path);
	else
		total = snprintf (out, size, "%s/%.*s", fs_basedir->string, (int)len, path);
	if (total >= (int)size || total > FS_UpLimit (kind))
	{
		Com_Printf ("asset sources: the path \"%s\" has %i characters, the limit is %i\n", out, total, FS_UpLimit (kind));
		return 0;
	}
	return 1;
}

// path (the names on disk) names a folder, not a file
static qboolean FS_IsFolder (const char *path)
{
	qboolean	found = Sys_FindFirst ((char *)path, SFF_SUBDIR, 0) != NULL;

	Sys_FindClose ();
	return found;
}

// opens the folder or pak a module named: the path as the game's own are (the names on disk, no longer than a game folder's, no
// control characters), a path that is not absolute taken from the base folder, a pak by FS_LoadPackFile with its checks;
// prints why not on failure
static int FS_UpMount (int kind, const char *path, int server, kpupstreamentry_t *e)
{
	char			disk[MAX_OSPATH];
	searchpath_t	*search;
	pack_t			*pak = NULL;
	const char		*c;

	if (!FS_UpResolve (kind, path, disk, sizeof(disk)))
		return 0;
	for (c = disk ; *c ; c++)
		if ((unsigned char)*c < ' ' || *c == 0x7f)
		{
			Com_Printf ("asset sources: a path with control characters is refused\n");
			return 0;
		}
	FS_CasePath (disk);
	if (!FS_FileExists (disk))
	{
		Com_Printf ("asset sources: %s does not exist\n", disk);
		return 0;
	}
	if (kind == KP_ASSETSOURCE_FOLDER && !FS_IsFolder (disk))
	{
		Com_Printf ("asset sources: %s is not a folder\n", disk);
		return 0;
	}
	if (kind == KP_ASSETSOURCE_PACK)
	{
		pak = FS_LoadPackFile (disk, server != 0);
		if (!pak)
		{
			Com_Printf ("asset sources: %s is not a pack file\n", disk);
			return 0;
		}
	}
	search = Z_Malloc (sizeof(searchpath_t));
	search->pack = pak;
	strcpy (search->filename, disk);
	search->root = "mount";
	e->kind = kind;
	e->origin = server || (pak && pak->downloaded) ? KP_ORIGIN_SERVER : KP_ORIGIN_LOCAL;
	e->entry = search;
	FS_UpNames (search, e);
	return 1;
}

static void FS_UpUnmount (void *entry)
{
	FS_FreeSearchPath (entry);
}

static const fsupstream_t	fs_upstream = {FS_UpCount, FS_UpGet, FS_UpHas, FS_UpOrigin, FS_UpRead, FS_SourceNameOK, FS_SourceServerSeen,
	FS_UpMount, FS_UpUnmount};

/*
=============================================================================

The reads of a game name that never end in an error (the file service of game libraries, server/sv_gamefile.c): the file
FS_LoadFile finds, the same search with the same flags, and where it is.

=============================================================================
*/

/*
=============
FS_TryLoadFile

The file FS_LoadFile finds for path, in malloc'ed memory with a zero byte after it (the caller frees it with free), and
its length. FS_TRY_*: the name is not a game name (FS_SourceNameOK, not looked for), not found, 2 GB or more, no memory,
or a pak file that cannot be opened again, a short read or a module source that cannot give it (no memory for it
included). Prints nothing but the asset sources' own lines.
=============
*/
int FS_TryLoadFile (const char *path, void **data, int *length)
{
	char		msg[MAX_OSPATH * 3], *buf;
	fshit_t		hit;
	kpasset_t	asset;
	FILE		*f;
	int			len, status;

	*data = NULL;
	*length = 0;
	if (!FS_SourceNameOK (path))
		return FS_TRY_BAD_NAME;
	len = FS_OpenFile ((char *)path, &f, &hit, msg, sizeof(msg), 0);
	if (len == -1)
		return FS_TRY_NOT_FOUND;
	if (len == -2)
		return FS_TRY_IO_ERROR;
	if (len < 0)
		return FS_TRY_TOO_LARGE;
	if (hit.kind == FS_HIT_MODULE)
	{
		if (!FS_SourcesLoad (&hit.src, path, &asset))
			return FS_TRY_IO_ERROR;
		*data = (void *)asset.data;
		*length = asset.length;
		return FS_TRY_OK;
	}
	status = FS_ReadAll (f, len, &buf);
	if (status == FS_TRY_OK)
	{
		*data = buf;
		*length = len;
	}
	return status;
}

/*
=============
FS_FileSource

Where the file FS_TryLoadFile reads for path is, without reading it: "ROOT:FOLDER/CONTAINER" in source (FS_SOURCE_BYTES):
the root of its game folder ("install", "home", "cd", or "mount" for a folder or pak a module named), the game folder's
name (the last part of the path of one a module named) and the pak file's name or "-" for a loose file; "link:-/-" for a
link's file and "module:-/-" for a module source's. FS_TRY_OK, FS_TRY_BAD_NAME or FS_TRY_NOT_FOUND.
=============
*/
int FS_FileSource (const char *path, char *source)
{
	kpupstreamentry_t	e;
	fshit_t		hit;
	FILE		*f;

	source[0] = 0;
	if (!FS_SourceNameOK (path))
		return FS_TRY_BAD_NAME;
	if (!FS_Search ((char *)path, 0, &hit, &f))
		return FS_TRY_NOT_FOUND;
	if (f)
		fclose (f);
	if (hit.kind == FS_HIT_LINK || hit.kind == FS_HIT_MODULE)
		Com_sprintf (source, FS_SOURCE_BYTES, "%s:-/-", hit.kind == FS_HIT_LINK ? "link" : "module");
	else
	{
		FS_UpNames (hit.search, &e);
		Com_sprintf (source, FS_SOURCE_BYTES, "%s:%s/%s", hit.search->root, e.folder, hit.kind == FS_HIT_PACK ? e.name : "-");
	}
	return FS_TRY_OK;
}

/*
============
FS_Gamedir

Called to find where to write a file (demos, savegames, etc)
============
*/
char *FS_Gamedir (void)
{
	return fs_gamedir;
}

/*
============
FS_BaseGamedir

Called to find where to write a file that goes to main, whatever the game directory is
============
*/
char *FS_BaseGamedir (void)
{
	static char	dir[MAX_OSPATH];
	const char	*home = Sys_HomeDir ();

	Com_sprintf (dir, sizeof(dir), "%s/%s", home[0] ? home : fs_basedir->string, BASEDIRNAME);
	return dir;
}

/*
=============
FS_ExecAutoexec
=============
*/
void FS_ExecAutoexec (void)
{
	char *dir;
	const char *roots[2];
	char name [MAX_OSPATH];
	int i;
	qboolean found = false;

	dir = Cvar_VariableString("gamedir");
	if (!*dir)
		dir = BASEDIRNAME;
	roots[0] = fs_basedir->string;
	roots[1] = Sys_HomeDir ();
	for (i = 0; i < 2 && !found; i++)
	{
		if (i && !roots[i][0])
			break;
		Com_sprintf (name, sizeof(name), "%s/%s/autoexec.cfg", roots[i], dir);
		FS_CasePath (name);
		found = Sys_FindFirst (name, 0, SFF_SUBDIR | SFF_HIDDEN | SFF_SYSTEM) != NULL;
		Sys_FindClose ();
	}
	if (found)
		Cbuf_AddLocalText ("exec autoexec.cfg\n");
}


/*
================
The fs.sources event: one wide event for an assembly of the asset sources, when it and what it set going are done. It carries the
time of the whole thing and of the list's build, the list's counts, the refusals of inserts and moves, and the warnings and
errors it caused. With no registration there is no list and no event
================
*/
typedef struct
{
	double		t0;
	unsigned	warn0, err0;
} sourcesmark_t;

static void SourcesBegin (sourcesmark_t *mark)
{
	mark->t0 = KPLog_Time ();
	mark->warn0 = KPLog_Count (LL_WARN);
	mark->err0 = KPLog_Count (LL_ERROR);
}

// head: the fields after result (problem, server); tail: the fields before warnings (sounds); counts: the assembly's own counts
static void SourcesEvent (const sourcesmark_t *mark, const char *why, const char *result, const char *head, const char *tail, int counts)
{
	char				list[160];
	fssourcesstats_t	stats;
	int					ms = (int)((KPLog_Time () - mark->t0) * 1000.0 + 0.5);

	list[0] = 0;
	if (counts)
	{
		FS_SourcesStats (&stats);
		Com_sprintf (list, sizeof(list), " assemble_ms=%d entries=%d modules=%d folders=%d packs=%d registrations=%d refused=%d",
			(int)(stats.ms * 1000.0 + 0.5), stats.entries, stats.modules, stats.folders, stats.packs, stats.registrations, stats.refused);
	}
	KPLOG (LA_FS, strcmp (result, "refused") ? LL_INFO : LL_WARN, "fs.sources", "why=%s result=%s%s ms=%d%s%s warnings=%u errors=%u",
		why, result, head, ms, list, tail, KPLog_Count (LL_WARN) - mark->warn0, KPLog_Count (LL_ERROR) - mark->err0);
}

// the event of an assembly that has just run; nothing when it built nothing
static void SourcesAssembled (const sourcesmark_t *mark, const char *why, const char *head, const char *tail)
{
	fssourcesstats_t	stats;

	FS_SourcesStats (&stats);
	if (stats.ran)
		SourcesEvent (mark, why, "done", head, tail, 1);
}

/*
================
FS_AssembleStartup

The assembly of start-up (why is "startup" for the first, "config" for the second)
================
*/
void FS_AssembleStartup (const char *why)
{
	sourcesmark_t	mark;

	SourcesBegin (&mark);
	FS_AssembleSources ();
	SourcesAssembled (&mark, why, "", "");
}


/*
================
FS_SourcesChanged

What follows a change of the asset sources: the client frees its images (the renderer parts are told) and loads its sounds again,
the collision map reads a file of the same name again, and the engine parts are told. A reassembly asked for during it is refused
================
*/
void FS_SourcesChanged (void)
{
	FS_SourcesNotifying (1);
	CL_SourcesChanged ();
	CM_SourcesChanged ();		// a loaded map of the same name is the old sources' file
	KP_ModulesAssetSourcesChanged ();
	FS_SourcesNotifying (0);
}

/*
================
FS_SetGamedir

Sets the gamedir and path to a different directory, after writing the configuration to the one being left and
CL_GamedirChange; then the list of sources is assembled, FS_SourcesChanged tells the client and the modules, and the
modules are told of the folder. A reassembly asked for while they are told is refused.
================
*/
void FS_SetGamedir (char *dir)
{
	searchpath_t	*next;
	sourcesmark_t	mark;
	const char		*name, *problem;

	problem = FS_SourcesBusy () ? "the asset sources are being assembled, asked or changed" : FS_GamedirProblem (dir);
	if (problem)
	{
		Com_Printf ("Not a usable game directory: %s\n", problem);
		Cvar_FullSet ("game", Cvar_VariableString ("gamedir"), CVAR_LATCH|CVAR_SERVERINFO);
		return;
	}

	CL_WriteConfiguration ();
	CL_GamedirChange ();
	fs_gamedir_changed = true;

	S_AsyncWait ();		// the loader thread reads the search path that follows
	FS_SourcesDrop ();	// the assembled list points at the entries that follow: it goes before they are freed

	//
	// free up any current game dir info
	//
	while (fs_searchpaths != fs_base_searchpaths)
	{
		next = fs_searchpaths->next;
		FS_FreeSearchPath (fs_searchpaths);
		fs_searchpaths = next;
	}

	fs_gamedir_rank = fs_base_gamedir_rank;

	// an empty name is the base game directory
	name = *dir ? dir : BASEDIRNAME;
	FS_CheckPathLength ("basedir", fs_basedir->string, 1 + (int)strlen (name));
	Com_sprintf (fs_gamedir, sizeof(fs_gamedir), "%s/%s", fs_basedir->string, name);

	if (!strcmp(dir,BASEDIRNAME) || (*dir == 0))
	{
		Cvar_FullSet ("gamedir", "", CVAR_SERVERINFO|CVAR_NOSET);
		Cvar_FullSet ("game", "", CVAR_LATCH|CVAR_SERVERINFO);
		if (Sys_HomeDir ()[0])
			Com_sprintf (fs_gamedir, sizeof(fs_gamedir), "%s", FS_BaseGamedir ());
	}
	else
	{
		Cvar_FullSet ("gamedir", dir, CVAR_SERVERINFO|CVAR_NOSET);
		if (fs_cddir->string[0])
			FS_AddRootDirectory (va("%s/%s", fs_cddir->string, dir), "cd");
		FS_AddGameDirectory (va("%s/%s", fs_basedir->string, dir) );
		FS_AddHomeDirectory (dir);
	}
	KPLOG (LA_FS, LL_INFO, "fs.gamedir", "game=%s", KPLog_Q (name));
	SourcesBegin (&mark);
	FS_AssembleSources ();	// the registrations lay their sources over the new folder's, before anything is loaded from it
	FS_SourcesChanged ();
	FS_SourcesNotifying (1);
	KP_ModulesGameFolderChanged ();
	FS_SourcesNotifying (0);
	SourcesAssembled (&mark, "gamedir", "", "");
}


/*
================
KP_AssetSourcesReassemble

A module asks for the list of sources to be assembled again, for a change on its own side (qcommon/kpassets.h). The game
folder does not change: the sounds stop and are freed, the registrations lay their sources down again, and the tail of a
change of the sources tells the client and the modules. 1 when done or taken in by the start-up assembly, 0 when refused,
with one line
================
*/
int KP_AssetSourcesReassemble (void)
{
	sourcesmark_t		mark;
	const char			*problem;
	char				head[256], tail[64];
	double				t;
	int					answer, sounds;

	SourcesBegin (&mark);
	answer = FS_SourcesReassembly (CL_SourcesProblem (), &problem);
	if (answer == FS_RA_LATER)
	{
		Com_DPrintf ("asset sources: a reassembly is %s\n", problem);
		Com_sprintf (head, sizeof(head), " server=%d", Cmd_FromServer () ? 1 : 0);
		SourcesEvent (&mark, "reassemble", "later", head, "", 0);
		return 1;
	}
	if (answer == FS_RA_REFUSED)
	{
		Com_Printf ("asset sources: a reassembly is refused %s\n", problem);
		Com_sprintf (head, sizeof(head), " problem=%s server=%d", KPLog_Q (problem), Cmd_FromServer () ? 1 : 0);
		SourcesEvent (&mark, "reassemble", "refused", head, "", 0);
		return 0;
	}

	CL_SourcesChange ();
	FS_AssembleSources ();
	tail[0] = 0;
	t = KPLog_Time ();
	sounds = CL_ReloadSounds ();		// before the modules are told: what they ask of a sound finds the new list's data
	if (sounds >= 0)
		Com_sprintf (tail, sizeof(tail), " sounds=%d sounds_ms=%d", sounds, (int)((KPLog_Time () - t) * 1000.0 + 0.5));
	FS_SourcesChanged ();
	Com_sprintf (head, sizeof(head), " server=%d", Cmd_FromServer () ? 1 : 0);
	SourcesAssembled (&mark, "reassemble", head, tail);
	return 1;
}


/*
================
FS_Link_f

Creates a filelink_t
================
*/
void FS_Link_f (void)
{
	filelink_t	*l, **prev;

	if (Cmd_Argc() != 3)
	{
		Com_Printf ("USAGE: link <from> <to>\n");
		return;
	}

	S_AsyncWait ();		// the loader thread reads the links
	CM_SourcesChanged ();	// a loaded map of a linked name may be another file

	// see if the link already exists
	prev = &fs_links;
	for (l=fs_links ; l ; l=l->next)
	{
		if (!strcmp (l->from, Cmd_Argv(1)))
		{
			Z_Free (l->to);
			if (!strlen(Cmd_Argv(2)))
			{	// delete it
				*prev = l->next;
				Z_Free (l->from);
				Z_Free (l);
				return;
			}
			l->to = CopyString (Cmd_Argv(2));
			return;
		}
		prev = &l->next;
	}

	// create a new link
	l = Z_Malloc(sizeof(*l));
	l->next = fs_links;
	fs_links = l;
	l->from = CopyString(Cmd_Argv(1));
	l->fromlength = strlen(l->from);
	l->to = CopyString(Cmd_Argv(2));
}

/*
** FS_ListFiles
*/
char **FS_ListFiles( char *findname, int *numfiles, unsigned musthave, unsigned canthave )
{
	char *s;
	int nfiles = 0;
	char **list = 0;

	FS_CasePath( findname );
	s = Sys_FindFirst( findname, musthave, canthave );
	while ( s )
	{
		if ( s[strlen(s)-1] != '.' )
			nfiles++;
		s = Sys_FindNext( musthave, canthave );
	}
	Sys_FindClose ();

	if ( !nfiles )
		return NULL;

	nfiles++; // add space for a guard
	*numfiles = nfiles;

	list = malloc( sizeof( char * ) * nfiles );
	memset( list, 0, sizeof( char * ) * nfiles );

	s = Sys_FindFirst( findname, musthave, canthave );
	nfiles = 0;
	while ( s )
	{
		if ( s[strlen(s)-1] != '.' )
		{
			list[nfiles] = strdup( s );
			kp_strlwr( list[nfiles] );
			nfiles++;
		}
		s = Sys_FindNext( musthave, canthave );
	}
	Sys_FindClose ();

	return list;
}

/*
** FS_Dir_f
*/
void FS_Dir_f( void )
{
	char	*path = NULL;
	char	findname[1024];
	char	wildcard[1024] = "*.*";
	char	**dirnames;
	int		ndirs;

	if ( Cmd_Argc() != 1 )
	{
		if ( !FS_NameInGame( Cmd_Argv( 1 ) ) )
			return;
		strcpy( wildcard, Cmd_Argv( 1 ) );
	}

	while ( ( path = FS_NextPath( path ) ) != NULL )
	{
		char *tmp = findname;

		Com_sprintf( findname, sizeof(findname), "%s/%s", path, wildcard );

		while ( *tmp != 0 )
		{
			if ( *tmp == '\\' ) 
				*tmp = '/';
			tmp++;
		}
		Com_Printf( "Directory of %s\n", findname );
		Com_Printf( "----\n" );

		if ( ( dirnames = FS_ListFiles( findname, &ndirs, 0, 0 ) ) != 0 )
		{
			int i;

			for ( i = 0; i < ndirs-1; i++ )
			{
				if ( strrchr( dirnames[i], '/' ) )
					Com_Printf( "%s\n", strrchr( dirnames[i], '/' ) + 1 );
				else
					Com_Printf( "%s\n", dirnames[i] );

				free( dirnames[i] );
			}
			free( dirnames );
		}
		Com_Printf( "\n" );
	};
}

/*
============
FS_Path_f

============
*/
// a line of the path command: an entry of the path
static void FS_PathLine (const searchpath_t *s)
{
	if (s->pack)
		Com_Printf ("%s (%i files)\n", s->pack->filename, s->pack->numfiles);
	else
		Com_Printf ("%s\n", s->filename);
}

void FS_Path_f (void)
{
	searchpath_t	*s;
	fssourcehit_t	at;
	const char		*label, *prefix;
	int				i;

	Com_Printf ("Current search path:\n");
	if (FS_SourcesActive ())
	{	// the assembled list, the modules' entries in their places
		for (i = 0 ; FS_SourcesAt (i, &at, &label, &prefix) ; i++)
		{
			if (!at.entry)
			{
				if (prefix[0])
					Com_Printf ("%s (module source, names beginning %s)\n", label, prefix);
				else
					Com_Printf ("%s (module source)\n", label);
				continue;
			}
			if (at.entry == fs_base_searchpaths)
				Com_PrintfEx (LA_FS, LL_INFO, 0, "----------\n");
			FS_PathLine (at.entry);
		}
		return;
	}
	for (s=fs_searchpaths ; s ; s=s->next)
	{
		if (s == fs_base_searchpaths)
			Com_PrintfEx (LA_FS, LL_INFO, 0, "----------\n");	// a plain print would be taken for an init ruler (debug)
		FS_PathLine (s);
	}
}

/*
================
FS_NextPath

Allows enumerating all of the directories in the search path
================
*/
char *FS_NextPath (char *prevpath)
{
	searchpath_t	*s;
	char			*prev;

	if (!prevpath)
		return fs_gamedir;

	prev = fs_gamedir;
	for (s=fs_searchpaths ; s ; s=s->next)
	{
		if (s->pack)
			continue;
		if (prevpath == prev)
			return s->filename;
		prev = s->filename;
	}

	return NULL;
}


/*
================
FS_InitFilesystem
================
*/
void FS_InitFilesystem (void)
{
	Cmd_AddCommand ("path", FS_Path_f);
	Cmd_AddCommand ("link", FS_Link_f);
	Cmd_AddCommand ("dir", FS_Dir_f );
	FS_SourcesSetUpstream (&fs_upstream);
	FS_SourcesSetChangeHook (S_AsyncWait);	// the loader thread reads the assembled list

	//
	// basedir <path>
	// allows the game to run from outside the data tree
	//
	fs_basedir = Cvar_Get ("basedir", ".", CVAR_NOSET);
	FS_CheckPathLength ("basedir", fs_basedir->string, 5);

	//
	// cddir <path>
	// Logically concatenates the cddir after the basedir for 
	// allows the game to run from outside the data tree
	//
	fs_cddir = Cvar_Get ("cddir", "", CVAR_NOSET);
	if (fs_cddir->string[0])
		FS_CheckPathLength ("cddir", fs_cddir->string, 5);
	if (fs_cddir->string[0])
		FS_AddRootDirectory (va("%s/main", fs_cddir->string), "cd");

	//
	// start up with baseq2 by default
	//
	FS_AddGameDirectory (va("%s/main", fs_basedir->string) );

	FS_AddHomeDirectory (BASEDIRNAME);

	// any set gamedirs will be freed up to here
	fs_base_searchpaths = fs_searchpaths;
	fs_base_gamedir_rank = fs_gamedir_rank;

	// check for game override
	fs_gamedirvar = Cvar_Get ("game", "", CVAR_LATCH|CVAR_SERVERINFO);
	if (fs_gamedirvar->string[0])
		FS_SetGamedir (fs_gamedirvar->string);
	fs_gamedir_changed = false;
}
