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
#include "qcommon.h"

/* data defined in this file */

char	fs_last_file[64];			// a copy of the last filename opened
char	fs_lastfile_set = 0;		// set to 1 on entry to FS_FOpenFile; FS_Read's zero-byte error checks it
cvar_t	*patch_snapshotfile;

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
} packfile_t;

typedef struct pack_s
{
	char	filename[MAX_OSPATH];
	FILE	*handle;
	int		numfiles;
	packfile_t	*files;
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

	return rename (FS_DiskPath (name1, from), FS_DiskPath (name2, to));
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
================
*/
int FS_filelength (FILE *f)
{
	int		pos;
	int		end;

	pos = ftell (f);
	fseek (f, 0, SEEK_END);
	end = ftell (f);
	fseek (f, pos, SEEK_SET);

	return end;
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


// RAFAEL
/*
	Developer_searchpath
*/
int	Developer_searchpath (int who)
{
	searchpath_t	*search;
	int		ch;
	char	*start;
	
	if (who == 1) // xatrix
		ch = 'x';

	for (search = fs_searchpaths ; search ; search = search->next)
	{
		start = strchr (search->filename, ch);

		if (start == NULL)
			continue;

		if (strcmp (start ,"xatrix") == 0)
			return (1);
/*
		start = strchr (search->filename, ch);

		if (start == NULL)
			continue;

		if (strcmp (start ,"xatrix") == 0)
			return (1);
*/
	}
	return (0);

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
int file_from_pak = 0;

/*
The search of FS_FOpenFile and FS_LoadFileThread: *file is the open file (NULL when none), *frompak says whether it is in
a pak file, and msg gets the debug line to print ("" for none). Prints nothing and writes no global: the sound loader
thread runs it. -1: not found, -2: the pak file cannot be opened again (msg is its name).
*/
static int FS_OpenFile (char *filename, FILE **file, int *frompak, char *msg, int msgsize)
{
	searchpath_t	*search;
	char			netpath[MAX_OSPATH];
	pack_t			*pak;
	int				i;
	filelink_t		*link;

	*file = NULL;
	*frompak = 0;
	msg[0] = 0;

	// check for links first
	for (link = fs_links ; link ; link=link->next)
	{
		if (!strncmp (filename, link->from, link->fromlength))
		{
			snprintf (netpath, sizeof(netpath), "%s%s",link->to, filename+link->fromlength);
			*file = FS_fopen (netpath, "rb");
			if (*file)
			{		
				snprintf (msg, msgsize, "link file: %s\n", netpath);
				return FS_filelength (*file);
			}
			return -1;
		}
	}

//
// search through the path, one element at a time
//
	for (search = fs_searchpaths ; search ; search = search->next)
	{
	// is the element a pak file?
		if (search->pack)
		{
		// look through all the pak file elements
			pak = search->pack;
			for (i=0 ; i<pak->numfiles ; i++)
				if (!Q_strcasecmp (pak->files[i].name, filename))
				{	// found it!
					*frompak = 1;
				// open a new file on the pakfile
					*file = fopen (pak->filename, "rb");
					if (!*file)
					{
						snprintf (msg, msgsize, "%s", pak->filename);
						return -2;
					}
					snprintf (msg, msgsize, "PackFile: %s : %s\n", pak->filename, filename);
					fseek (*file, pak->files[i].filepos, SEEK_SET);
					return pak->files[i].filelen;
				}
		}
		else
		{		
	// check a file in the directory tree
			
			if (snprintf (netpath, sizeof(netpath), "%s/%s",search->filename, filename) >= (int)sizeof(netpath)
				|| !FS_FileExists (netpath))
				continue;

			*file = FS_fopen (netpath, "rb");
			if (!*file)
				continue;
			
			snprintf (msg, msgsize, "FindFile: %s\n", netpath);
			return FS_filelength (*file);
		}
		
	}

	snprintf (msg, msgsize, "FindFile: can't find %s\n", filename);
	return -1;
}

int FS_FOpenFile (char *filename, FILE **file, int warn)
{
	char	msg[MAX_OSPATH * 2 + 64];
	int		len;

	fs_lastfile_set = 1;
	strncpy (fs_last_file, filename, sizeof(fs_last_file) - 1);
	fs_last_file[sizeof(fs_last_file) - 1] = 0;

	len = FS_OpenFile (filename, file, &file_from_pak, msg, sizeof(msg));
	if (len == -2)
		Com_Error (ERR_FATAL, "Couldn't reopen %s", msg);
	if (len >= 0 || warn)
		Com_DPrintf ("%s", msg);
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
	int		tries;

	buf = (byte *)buffer;

	// read in chunks for progress bar
	remaining = len;
	tries = 0;
	while (remaining)
	{
		block = remaining;
		if (block > MAX_READ)
			block = MAX_READ;
		read = fread (buf, 1, block, f);
		if (read == 0)
		{
			// we might have been trying to read from a CD
			if (!tries)
			{
				tries = 1;
				CDAudio_Stop();
			}
			else
			{
				if (fs_lastfile_set)
					Com_Error (ERR_FATAL, "FS_Read: 0 bytes read ('%s', remaining: %i)", fs_last_file, remaining);
				else
					Com_Error (ERR_FATAL, "FS_Read: 0 bytes read");
			}
		}

		if (read == -1)
			Com_Error (ERR_FATAL, "FS_Read: -1 bytes read");

		// do some progress bar thing here...

		remaining -= read;
		buf += read;
	}
}

/*
============
FS_LoadFile

Filename are reletive to the quake search path
a null buffer will just return the file length without loading
============
*/
int FS_LoadFile (char *path, void **buffer)
{
	byte	*buf;
	FILE	*h;
	int		len;

	buf = NULL;	// quiet compiler warning

// look for it in the filesystem or pack files
	len = FS_FOpenFile (path, &h, 1);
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


/*
=============
FS_LoadFileThread

FS_LoadFile for the sound loader thread (client/snd_async.c): the file in malloc'ed memory, to be freed with free. It
prints nothing and writes no engine state of its own; it reads the search path, which FS_SetGamedir and FS_Link_f change
only after S_AsyncWait, and the file names it opens are matched without regard to case through Sys_CasePath, whose
folder-name cache on Unix is locked (unix/q_shunix.c). -1 (and NULL) when the file is not there or cannot be read.
=============
*/
int FS_LoadFileThread (char *path, void **buffer)
{
	char	msg[MAX_OSPATH * 2 + 64];
	FILE	*h;
	int		len, pak;
	byte	*buf;

	*buffer = NULL;
	len = FS_OpenFile (path, &h, &pak, msg, sizeof(msg));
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

/*
=================
FS_LoadPackFile

Takes an explicit (not game tree related) path to a pak file.

Loads the header and directory, adding the files at the beginning
of the list so they override previous pack files.
=================
*/
pack_t *FS_LoadPackFile (char *packfile)
{
	dpackheader_t	header;
	int				i;
	packfile_t		*newfiles;
	int				numpackfiles;
	pack_t			*pack;
	FILE			*packhandle;
	dpackfile_t		info[MAX_FILES_IN_PACK];

	packhandle = FS_fopenRead (Sys_FOpenShared, packfile, "rb");
	if (!packhandle)
		return NULL;

	(void)!fread (&header, 1, sizeof(header), packhandle);	// a short read is not detected (as in Quake II)
	if (LittleLong(header.ident) != IDPAKHEADER)
		Com_Error (ERR_FATAL, "%s is not a packfile", packfile);
	header.dirofs = LittleLong (header.dirofs);
	header.dirlen = LittleLong (header.dirlen);

	numpackfiles = header.dirlen / sizeof(dpackfile_t);

	if (numpackfiles > MAX_FILES_IN_PACK)
		Com_Error (ERR_FATAL, "%s has %i files", packfile, numpackfiles);

	newfiles = Z_Malloc (numpackfiles * sizeof(packfile_t));

	fseek (packhandle, header.dirofs, SEEK_SET);
	(void)!fread (info, 1, header.dirlen, packhandle);

#ifdef NO_ADDONS
// crc the directory to check for modifications
	if (Com_BlockChecksum ((void *)info, header.dirlen) != PAK0_CHECKSUM)
		return NULL;
#endif
// parse the directory
	for (i=0 ; i<numpackfiles ; i++)
	{
		strcpy (newfiles[i].name, info[i].name);
		newfiles[i].filepos = LittleLong(info[i].filepos);
		newfiles[i].filelen = LittleLong(info[i].filelen);
	}

	pack = Z_Malloc (sizeof (pack_t));
	strcpy (pack->filename, packfile);
	pack->handle = packhandle;
	pack->numfiles = numpackfiles;
	pack->files = newfiles;
	
	Com_DPrintf ("Added packfile %s (%i files)\n", packfile, numpackfiles);
	return pack;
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
void FS_CheckPathLength (const char *what, const char *path, int suffix)
{
	// the longest name built under a game directory is dir "/pak9.pak" (9 characters) and the terminator; suffix: what is appended to path first ("/main")
	if (strlen (path) + suffix + 10 >= MAX_OSPATH)
		Sys_Error ("%s is too long: \"%s\" has %i characters, the limit is %i. Move the game to a shorter folder or give a shorter %s.",
			what, path, (int)strlen (path), MAX_OSPATH - 11 - suffix, what);
}

/*
("redownload" of a PAK, community patch readme "PAK update downloading"): a PAK that was downloaded while the old one was in use
is saved as pakN.pak.new. Before the PAKs are opened, the old one is moved to pakN.pak.bak (.bak1 ... when taken: never deleted) and the new
one takes its name. Said on the console.
*/
static int FS_FileThere (const char *name)
{
	FILE	*f = FS_fopen (name, "rb");

	if (!f)
		return 0;
	fclose (f);
	return 1;
}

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

/*
Adds DIR, with the names of its folders on disk, and its pak files to the head of the search path with the rank
fs_gamedir_rank, and makes it fs_gamedir.
*/
static void FS_AddSearchDirectory (char *dir)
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
		pak = FS_LoadPackFile (pakfile);
		if (!pak)
			continue;
		search = Z_Malloc (sizeof(searchpath_t));
		search->pack = pak;
		search->gamedir_rank = fs_gamedir_rank;
		search->next = fs_searchpaths;
		fs_searchpaths = search;		
	}


}

void FS_AddGameDirectory (char *dir)
{
	fs_gamedir_rank++;
	FS_AddSearchDirectory (dir);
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
	FS_AddSearchDirectory (path);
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
	searchpath_t	*search;
	char			netpath[MAX_OSPATH];
	pack_t			*pak;
	filelink_t		*link;
	FILE			*f;
	int				i;

	for (link = fs_links ; link ; link=link->next)
	{
		if (!strncmp (filename, link->from, link->fromlength))
		{
			snprintf (netpath, sizeof(netpath), "%s%s",link->to, filename+link->fromlength);
			f = FS_fopen (netpath, "rb");
			if (!f)
				return -1;
			fclose (f);
			return 0;
		}
	}

	for (search = fs_searchpaths ; search ; search = search->next)
	{
		if (search->pack)
		{
			pak = search->pack;
			for (i=0 ; i<pak->numfiles ; i++)
				if (!Q_strcasecmp (pak->files[i].name, filename))
					return search->gamedir_rank;
		}
		else
		{
			if (snprintf (netpath, sizeof(netpath), "%s/%s", search->filename, filename) >= (int)sizeof(netpath)
				|| !FS_FileExists (netpath))
				continue;
			f = FS_fopen (netpath, "rb");
			if (!f)
				continue;
			fclose (f);
			return search->gamedir_rank;
		}
	}
	return -1;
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
				if (nl > dl + el && !Q_strncasecmp (pak->files[i].name, dir, dl) && !Q_strcasecmp (pak->files[i].name + nl - el, ext))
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
		Cbuf_AddText ("exec autoexec.cfg\n");
}


/*
================
FS_SetGamedir

Sets the gamedir and path to a different directory, after writing the configuration to the one being left and
CL_GamedirChange.
================
*/
void FS_SetGamedir (char *dir)
{
	searchpath_t	*next;
	const char		*name;

	if (strstr(dir, "..") || strstr(dir, "/")
		|| strstr(dir, "\\") || strstr(dir, ":") )
	{
		Com_Printf ("Gamedir should be a single filename, not a path\n");
		return;
	}

	CL_WriteConfiguration ();
	CL_GamedirChange ();
	fs_gamedir_changed = true;

	S_AsyncWait ();		// the loader thread reads the search path that follows

	//
	// free up any current game dir info
	//
	while (fs_searchpaths != fs_base_searchpaths)
	{
		if (fs_searchpaths->pack)
		{
			fclose (fs_searchpaths->pack->handle);
			Z_Free (fs_searchpaths->pack->files);
			Z_Free (fs_searchpaths->pack);
		}
		next = fs_searchpaths->next;
		Z_Free (fs_searchpaths);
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
			FS_AddGameDirectory (va("%s/%s", fs_cddir->string, dir) );
		FS_AddGameDirectory (va("%s/%s", fs_basedir->string, dir) );
		FS_AddHomeDirectory (dir);
	}
	KPLOG (LA_FS, LL_INFO, "fs.gamedir", "game=%s", KPLog_Q (name));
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
void FS_Path_f (void)
{
	searchpath_t	*s;

	Com_Printf ("Current search path:\n");
	for (s=fs_searchpaths ; s ; s=s->next)
	{
		if (s == fs_base_searchpaths)
			Com_PrintfEx (LA_FS, LL_INFO, 0, "----------\n");	// a plain print would be taken for an init ruler (debug)
		if (s->pack)
			Com_Printf ("%s (%i files)\n", s->pack->filename, s->pack->numfiles);
		else
			Com_Printf ("%s\n", s->filename);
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


void patch_snapshot_f (void);
void patch_create_f (void);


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
		FS_AddGameDirectory (va("%s/main", fs_cddir->string) );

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

	Cmd_AddCommand ("patch_snapshot", patch_snapshot_f);
	patch_snapshotfile = Cvar_Get ("patch_snapshotfile", "..\\snapshot.txt", 0);
	Cmd_AddCommand ("patch_create", patch_create_f);
}


/*
patch_snapshot and patch_create list the files of the main folder and compare two such lists. They use the Windows
CRT's directory functions, so other platforms have the commands without the work.
*/
#ifdef _WIN32

#include <io.h>

/* patch_snapshot_walk: walks a directory tree below `dir` and writes one line per file:
   "name" time size checksum (the checksum stays unset when the file cannot be loaded) */
void patch_snapshot_walk (FILE **f, char *dir)
{
	char		path7[256];
	char		path29[256];
	int			unusedn = 0;
	char		**list8;
	int			numfilesj;
	char		namek[256];
	int			checksum;
	int			i;
	int			len;
	void		*bufj;
	struct _finddata_t	fileinfo;

	strcpy (path7, dir);
	strcat (path7, "/*.*");
	list8 = FS_ListFiles (path7, &numfilesj, 0, 0);
	if (!list8)
		return;

	for (i = 0; i < numfilesj - 1; i++)
	{
		if (list8[i][strlen (list8[i]) - 4] == '.')
			continue;
		strcpy (path29, dir);
		strcat (path29, "/");
		if (strrchr (list8[i], '/'))
			strcat (path29, strrchr (list8[i], '/') + 1);
		else
			strcat (path29, list8[i]);
		patch_snapshot_walk (f, path29);
	}

	for (i = 0; i < numfilesj - 1; i++)
	{
		if (list8[i][strlen (list8[i]) - 4] != '.')
		{
			free (list8[i]);
			continue;
		}
		{
			strcpy (namek, ".");
			strcat (namek, strstr (list8[i], "./"));
			len = FS_LoadFile (namek, &bufj);
			if (len > -1)
			{
				checksum = Com_BlockChecksum (bufj, len);
				FS_FreeFile (bufj);
			}
			strcpy (namek, strstr (list8[i], "./") + 2);
			_findfirst (list8[i], &fileinfo);
			// time_write is 64 bits on every build: written as long long, read back by patch_create with %lld
			fprintf (*f, "\"%s\" %lld %i %i\n", namek, (long long)fileinfo.time_write, (int)fileinfo.size, checksum);
			free (list8[i]);
		}
	}

	Com_Printf (".");
	SCR_UpdateScreen ();
}

void patch_snapshot_f (void)
{
	char	dir[256];

	{
	FILE	*f;

	f = fopen (patch_snapshotfile->string, "w");
	if (!f)
	{
		Com_Printf ("Unable to open %s for writing\n", patch_snapshotfile->string);
	}
	else
	{
		Com_Printf ("Taking snapshot of current files to: %s\n\nThis may take a few minutes.\n\n", patch_snapshotfile->string);
		strcpy (dir, "./main");
		patch_snapshot_walk (&f, dir);
		Com_Printf ("\ndone.\n");
		fclose (f);
	}
	}
}

/* patch_create_walk: walks the tree below `dir` like patch_snapshot_walk; a file that is in the snapshot
   list (files[0..numfiles-1], matched by name) is dropped from it, every other file is listed in the patch file and announced */
void patch_create_walk (FILE **f, char *dir, char **files, int numfiles)
{
	int			unusedo = 0;
	char		**list9;
	int			listcountm;
	char		namel[1024];
	char		path27[1024];
	char		path[1024];
	int			unused2;
	int			i;
	int			j;
	struct _finddata_t	fileinfom;

	strcpy (path, dir);
	strcat (path, "/*.*");
	list9 = FS_ListFiles (path, &listcountm, 0, 0);
	if (!list9)
		return;

	for (i = 0; i < listcountm - 1; i++)
	{
		if (list9[i][strlen (list9[i]) - 4] == '.')
			continue;
		strcpy (path27, dir);
		strcat (path27, "/");
		if (strrchr (list9[i], '/'))
			strcat (path27, strrchr (list9[i], '/') + 1);
		else
			strcat (path27, list9[i]);
		patch_create_walk (f, path27, files, numfiles);
	}

	for (i = 0; i < listcountm - 1; i++)
	{
		if (list9[i][strlen (list9[i]) - 4] != '.')
		{
			free (list9[i]);
			continue;
		}
		strcpy (namel, strstr (list9[i], "./") + 2);
		_findfirst (list9[i], &fileinfom);
		unused2 = 0;
		for (j = 0; j < numfiles; j++)
		{
			if (files[j] && strcmp (namel, files[j]) == 0)
			{
				free (files[j]);
				files[j] = 0;
				goto next;
			}
		}
		fprintf (*f, "%s\n", strstr (list9[i], "./") + 2);
		Com_Printf ("\nAdding %s.", strstr (list9[i], "./") + 2);
		SCR_UpdateScreen ();
next:
		free (list9[i]);
	}

	Com_Printf (".");
	SCR_UpdateScreen ();
}

/* one line of the snapshot file, as patch_create_f reads it (1040 bytes each) */
typedef struct
{
	char	name[1024];
	long long	time;
	int		size;
	int		checksum;
} patchentry_t;

/* patch_create_f: reads the snapshot written by patch_snapshot, drops the entries whose file is unchanged, lists every
   new / changed file in ..\patch.txt (patch_create_walk) and the files that are gone in ..\deleted.bat */
void patch_create_f (void)
{
	int			numfiles8;
	char		**files;
	char		skip;
	int			il;
	FILE		*f;
	char		path[1024];
	void		*buf8;
	int			len;
	int			checksum8;
	float		timediff;
	char		fullname8[1024];
	patchentry_t	*entry;
	struct _finddata_t	fileinfo0;

	numfiles8 = 0;
	f = fopen (patch_snapshotfile->string, "r");
	if (!f)
	{
		Com_Printf ("Unable to open %s for reading\n", patch_snapshotfile->string);
		return;
	}
	Com_Printf ("Creating patch file listing..\n");
	Com_Printf ("Reading snapshot..");
	files = malloc (80000);

	while (!feof (f))
	{
		files[numfiles8] = malloc (sizeof(patchentry_t));
		entry = (patchentry_t *)files[numfiles8];
		fread (&skip, 1, 1, f);
		il = 0;
		while (1)
		{
			fread (entry->name + il, 1, 1, f);
			if (entry->name[il] == '"')
			{
				entry->name[il] = 0;
				break;
			}
			il++;
		}
		fscanf (f, "%lld %i %i\n", &entry->time, &entry->size, &entry->checksum);
		if (numfiles8 % 100 == 0)
		{
			Com_Printf (".");
			SCR_UpdateScreen ();
		}
		if (_findfirst (entry->name, &fileinfo0) != -1)
		{
			timediff = 0;
			if (entry->size != fileinfo0.size || timediff != 0)
			{
				Com_Printf ("\n%s", entry->name);
				free (files[numfiles8]);
				continue;
			}
			strcpy (fullname8, "../");
			strcat (fullname8, files[numfiles8]);
			len = FS_LoadFile (fullname8, &buf8);
			if (len > -1)
			{
				checksum8 = Com_BlockChecksum (buf8, len);
				FS_FreeFile (buf8);
				if (checksum8 != entry->checksum)
				{
					Com_Printf ("\n%s", entry->name);
					free (files[numfiles8]);
					continue;
				}
			}
		}
		numfiles8++;
	}
	Com_Printf ("\n\ndone.\n\n");
	fclose (f);

	sprintf (path, "..\\patch.txt");
	f = fopen (path, "w");
	if (!f)
	{
		Com_Printf ("Unable to open %s for reading\n", path);
		return;
	}
	fprintf (f, "leave_this_line\n");
	Com_Printf ("Looking for new/changed files..");
	patch_create_walk (&f, "./main", files, numfiles8);
	Com_Printf ("\n\ndone.\n\n");
	fclose (f);

	Com_Printf ("Recording deleted files..");
	sprintf (path, "..\\deleted.bat");
	f = fopen (path, "w");
	if (!f)
	{
		Com_Printf ("Unable to open %s for reading\n", path);
		return;
	}
	for (il = 0; il < numfiles8; il++)
	{
		if (files[il])
		{
			fprintf (f, "del %s\n", files[il]);
			free (files[il]);
			files[il] = 0;
		}
	}
	Com_Printf (" done.\n");
	free (files);
	fclose (f);
	Com_Printf ("\nPatch complete.\n\n");
}

#else	// !_WIN32

void patch_snapshot_f (void)
{
	Com_Printf ("patch_snapshot is only available on Windows\n");
}

void patch_create_f (void)
{
	Com_Printf ("patch_create is only available on Windows\n");
}

#endif	// _WIN32
