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
// the engine's loaders on the cases, inside the headless test host (kphost --loader-cases, tests/README.md, "The loader
// tests"): the same manifest as kploader reads, the lines of side engine. The engine has started as for any host test
// (Qcommon_Init, no sockets); the case's file is in the game folder kphost runs from.
//
// cmap        CM_LoadMap on the file, then the collision map's counts, its checksum and its entity string
// ctrace      the collision queries of the case's queries file (cmquery.c) on its map: an answer line for each
// mapcheck    CL_CheckMapFile on the map, as a client of another program's server runs it (this program runs no server):
//             sum=N the server's checksum (or file: the file's own), missing=1 a map that is not there; dropped, msg and the
//             state of this program's server before and after (server)
// cmap_reassemble  the map, then the host's memory source supplies the case's .alt file under the map's name and the list is
//             assembled again (KP_AssetSourcesReassemble): the name loaded again with flushmap 0 is that file
// cmap_cache  the same map loaded again with flushmap 0 (the cached map, though its file is gone), then with flushmap 1
// cmap_gamedir  the map, then FS_SetGamedir to a folder holding another map of the same name (the case's .alt file), the
//             name loaded again with flushmap 0, then FS_SetGamedir ("") and the name loaded again
// cmap_link   the map, then the command link from the case's file to its .alt file, the name loaded again with flushmap 0
//             (the linked file), then the link taken away and the name loaded again
// cmap_server  the map as a server loads it with area portal 0 open, then the link command to the case's .alt file, the name
//             loaded as a client (the server's map stays: its checksum and the areas' connection are reported), then as a
//             server again (the linked file), with its portal opened and a client load once more (the same map, the portal
//             as left)
// names       FS_NameInGameUnder ("env/", name) on the name the case's file holds (a sky's name): the answer and what it
//             printed
// nameingame  FS_NameInGame on the name the file holds; nameunder: FS_NameInGameUnder (prefix=, "env/" when not given);
//             namedl: FS_DownloadAllowed (it prints nothing)
// config      exec of the case's config text (a loose file, a pak, a downloaded pak: marker=) in a game folder of its own:
//             the calls of a test command with the source of the text that ran them (the player's or the server's), and
//             what was printed
// pak         the case's pak (its file) in a game folder of its own, with the files the case holds beside it (more paks,
//             loose files, look.txt: the names to look up, a line each): marker= names the paks written as downloaded
//             (FS_MarkDownloadedPak); FS_AddGameDirectory mounts the folder as the engine does, the names are looked up
//             through the search path (FS_LoadFile, then FS_LoadExecFile), and FS_SetGamedir ("") takes the folder away
// vfs         the same folder (and over=NAME, a folder of it mounted as a later game folder, and link=FROM, a link from the
//             name FROM to the folder's linked/ folder), then for each name of look.txt: FS_FileGamedir (the rank, 1 for
//             the case's folder, 2 for over, 0 for a link, -1 for none), FS_LoadFile's length and what FS_LoadExecFile
//             says of where the file came from (S: a server could have sent it, L: not, -: no such file), as
//             name=rank:length:origin; frombad: the names whose FS_LoadFileFrom answer says a file where there is none, or none where
//             there is one
//             assets=SPEC (pak, vfs, config): the host's asset sources (assets.c) lay their sources over the folder, and
//             result gets the counts of the source's calls (asm, has, load, release, thread, reentry, failed); path=1 (pak, vfs):
//             the lines of the path command that name the case's folder or a module source; looked: what the lookups printed
//             then=SPEC (vfs, with assets=): after the names are looked up the host's spec becomes SPEC, KP_AssetSourcesReassemble is
//             called (with quit=1 as the quit has begun, which refuses it) (returned=, reassembled: what it printed, events: the
//             names of the log's events it made, in order, sources: the fields of its fs.sources event but the times, stale:
//             CM_SourcesStale after it, held: whether the file closes=FILE, below the case's folder, was held open before and
//             after the call), and the names are asked again (then=); later=SPEC does it once more (later=, laterreturned=, laterheld=)
// assetopen   FS_FOpenFile (the streamed open) of the names look.txt holds, with the sources assets= lays: name=length
// assetgame   the sources assets= lays, then FS_SetGamedir to the game folder game= (its files are in the folder of that name
//             beside main), the names of look.txt asked at each step, and what the assemblies saw
// lookupbench the folders dirs=A,B,C (below the host's folder) mounted as game folders, then count= lookups of the name
//             the case's file holds (a name that is not there), by FS_LoadFile with no buffer and by FS_FileGamedir: the
//             processor time of each in milliseconds; assets=SPEC lays asset sources over the folders first. Not a test: no
//             case asks for it; a manifest line of its own measures the cost of an existence test over a full search path
//
// A result line is "result NAME verdict=ok|drop key=value ...", as kploader's. An ERR_DROP leaves the load through the
// engine's own abortframe; an ERR_FATAL ends the host, and the cases after it do not run (a case that expects one runs
// alone, --loader-only).
#include <ctype.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifndef _WIN32
#include <dirent.h>
#include <unistd.h>
#endif
#include "../../client/client.h"
#include "../../qcommon/sha256.h"
#include "../../qcommon/kpassets_fs.h"
#include "assets.h"
#include "cmquery.h"
#include "manifest.h"

void FS_AddGameDirectory (char *dir);		// files.c; not in qcommon.h
extern int	fs_gamedir_rank;				// files.c; the rank the last game directory got

// the collision map's counts (cmodel.c)
extern int	numplanes, numnodes, numleafs, numclusters, numareas, numareaportals, numcmodels;
extern int	numtexinfo, numbrushsides, numbrushes, numleafbrushes, numvisibility;

#define MAX_LINE	2048

static FILE	*results;

// the value of an argument in the manifest line's args=name:value,... (a value has %XX where a byte is not a letter, a
// digit or one of _ . / -; "%" alone is an empty value); NULL when the line has no such argument
static const char *ArgOf (const char *line, const char *name)
{
	static char	value[MAX_LINE];
	char		raw[MAX_LINE];
	const char	*p = Manifest_Field (line, "args");
	size_t		n = strlen (name);

	for (; p && *p; p = strchr (p, ',') ? strchr (p, ',') + 1 : NULL)
	{
		size_t	len = strcspn (p, ","), i, k;

		if (len > n && !strncmp (p, name, n) && p[n] == ':')
		{
			snprintf (raw, sizeof (raw), "%.*s", (int)(len - n - 1), p + n + 1);
			if (!strcmp (raw, "%"))		// "%" alone is the empty value
				raw[0] = 0;
			for (i = 0, k = 0; raw[i] && k + 1 < sizeof (value); i++, k++)
			{
				unsigned	c;

				if (raw[i] == '%' && isxdigit ((unsigned char)raw[i + 1]) && isxdigit ((unsigned char)raw[i + 2])
					&& sscanf (raw + i + 1, "%2x", &c) == 1)
				{
					value[k] = (char)c;
					i += 2;
				}
				else
					value[k] = raw[i];
			}
			value[k] = 0;
			return value;
		}
	}
	return NULL;
}

// a message with the quotes and line ends made harmless
const char *QuotedText (const char *text)
{
	static char	quoted[2048];
	size_t		i;

	for (i = 0; text[i] && i + 1 < sizeof (quoted); i++)
		quoted[i] = (text[i] == '"' || text[i] == '\\' || text[i] == '\n') ? ' ' : text[i];
	quoted[i] = 0;
	return quoted;
}

// the last error's message
static const char *Quoted (void)
{
	return QuotedText (com_drop_msg);
}

// writes " key=\"text\"" to the results, the text made harmless
static void WriteQuoted (const char *key, const char *text)
{
	fprintf (results, " %s=\"%s\"", key, QuotedText (text));
}

static void WriteDrop (const char *name)
{
	fprintf (results, "result %s verdict=drop level=1 msg=\"%s\"\n", name, Quoted ());
}

// the contents of the points one unit above and below the world's first plane's origin, found through the world's head
// node (the leaf in front and the leaf behind a map whose head node splits on z = 0, as the generated maps' do)
static void WriteMap (unsigned checksum, const cmodel_t *world)
{
	char	hex[SHA256_HEX];
	char	*ents = CM_EntityString ();
	vec3_t	above = {0, 0, 1}, below = {0, 0, -1};

	SHA256_Of (ents, strlen (ents), hex);
	fprintf (results, " numtexinfo=%d numplanes=%d numbrushsides=%d numbrushes=%d numleafbrushes=%d numareaportals=%d"
		" numareas=%d numvisibility=%d numleafs=%d numclusters=%d numnodes=%d numcmodels=%d checksum=%u entlen=%d entsha=%.16s",
		numtexinfo, numplanes, numbrushsides, numbrushes, numleafbrushes, numareaportals, numareas, numvisibility,
		numleafs, numclusters, numnodes, numcmodels, checksum, (int)strlen (ents), hex);
	fprintf (results, " contents_above=%x contents_below=%x", (unsigned)CM_PointContents (above, world->headnode),
		(unsigned)CM_PointContents (below, world->headnode));
}

// one load; false when an ERR_DROP refused the map (the error's message is com_drop_msg)
static qboolean Load (const char *file, unsigned *checksum, cmodel_t **world)
{
	if (setjmp (abortframe))
		return false;
	*world = CM_LoadMap ((char *)file, false, checksum);
	return true;
}

// CL_CheckMapFile as a client of another program's server runs it: this program runs no server. The map's file in the sources
// against the server's checksum that sum= gives (a number, or "file": the file's own); missing=1 asks for a map that is not
// there. Says whether the connection was dropped (dropped, with the message) and the state of this program's server afterwards
static void Run_MapCheck (const char *line, const char *name, const char *file)
{
	char		sum[32];
	void		*buf = NULL;
	int			len, before = (int)Com_ServerState ();
	volatile int	dropped = 0;		// set after the jump
	int			missing = ArgOf (line, "missing") != NULL;		// ArgOf's value is overwritten by the next
	const char	*v = ArgOf (line, "sum");

	snprintf (cl.configstrings[CS_MODELS + 1], MAX_QPATH, "%s", missing ? "maps/nothere.bsp" : file);
	if (v && !strcmp (v, "file") && (len = FS_LoadFile ((char *)file, &buf)) > 0)
		snprintf (sum, sizeof (sum), "%u", (unsigned)LittleLong (Com_BlockChecksum (buf, len)));
	else
		snprintf (sum, sizeof (sum), "%s", v ? v : "0");
	if (buf)
		FS_FreeFile (buf);
	snprintf (cl.configstrings[CS_MAPCHECKSUM], MAX_QPATH, "%s", sum);
	if (setjmp (abortframe))
		dropped = 1;
	else
		CL_CheckMapFile ();
	fprintf (results, "result %s verdict=ok dropped=%d server=%d%d", name, dropped, before, (int)Com_ServerState ());
	WriteQuoted ("msg", dropped ? com_drop_msg : "");
	fprintf (results, "\n");
	cl.configstrings[CS_MODELS + 1][0] = 0;
	cl.configstrings[CS_MAPCHECKSUM][0] = 0;
}

static void Run_Cmap (const char *name, const char *file)
{
	unsigned	checksum;
	cmodel_t	*world;

	Cvar_Set ("flushmap", "1");
	if (!Load (file, &checksum, &world))
	{
		WriteDrop (name);
		return;
	}
	fprintf (results, "result %s verdict=ok", name);
	WriteMap (checksum, world);
	fprintf (results, "\n");
}

static void NamesFlush (int target, char *buffer)
{
	(void)target;
	(void)buffer;
}

// the name the case's file holds (it may be empty)
static void ReadName (const char *file, char *text, size_t size)
{
	char	path[MAX_OSPATH];
	FILE	*f;
	size_t	n = 0;

	Com_sprintf (path, sizeof (path), "main/%s", file);		// the host runs in the game folder
	f = fopen (path, "rb");
	if (f)
	{
		n = fread (text, 1, size - 1, f);
		fclose (f);
	}
	text[n] = 0;
}

// the name's check done (what it printed is in console): verdict=ok when the name is taken (nothing printed), else
// verdict=none and the line it printed
static void WriteName (const char *name, qboolean taken, const char *console)
{
	if (taken)
		fprintf (results, "result %s verdict=ok console=\"%s\"\n", name, QuotedText (console));
	else
		fprintf (results, "result %s verdict=none msg=\"%s\"\n", name, QuotedText (console));
}

// FS_NameInGameUnder on the name the file holds (it may be empty), with what it prints captured: verdict=ok when the
// name stays in the game folders (nothing printed), else verdict=none and the line it printed
static void Run_NameUnder (const char *name, const char *file, const char *prefix)
{
	static char	console[1024];
	char		text[1024];
	qboolean	in_game;

	ReadName (file, text, sizeof (text));
	Com_BeginRedirect (1, console, sizeof (console), NamesFlush);
	in_game = FS_NameInGameUnder (prefix, text);
	WriteName (name, in_game, console);
	Com_EndRedirect ();
}

// FS_NameInGame on the name the file holds
static void Run_NameInGame (const char *name, const char *file)
{
	static char	console[1024];
	char		text[1024];
	qboolean	in_game;

	ReadName (file, text, sizeof (text));
	Com_BeginRedirect (1, console, sizeof (console), NamesFlush);
	in_game = FS_NameInGame (text);
	WriteName (name, in_game, console);
	Com_EndRedirect ();
}

// FS_DownloadAllowed on the name the file holds: verdict=ok when the name may be downloaded, else verdict=none (it
// says nothing)
static void Run_NameDownload (const char *name, const char *file)
{
	char	text[1024];

	ReadName (file, text, sizeof (text));
	WriteName (name, FS_DownloadAllowed (text), "");
}

// a text file's lines as a list of names, in memory the caller frees ("" when there is no file); the lines are cut in
// place
static char *ReadLines (const char *path, int *count)
{
	FILE	*f = fopen (path, "rb");
	char	*text;
	long	size = 0;
	size_t	got = 0, i;

	*count = 0;
	if (f)
	{
		fseek (f, 0, SEEK_END);
		size = ftell (f);
		fseek (f, 0, SEEK_SET);
		if (size < 0)
			size = 0;
	}
	text = calloc (1, (size_t)size + 1);
	if (!text)
		Sys_Error ("ReadLines: out of memory");
	if (f)
	{
		got = fread (text, 1, (size_t)size, f);
		fclose (f);
	}
	for (i = 0; i < got; i++)
		if (text[i] == '\n' || text[i] == '\r')
			text[i] = 0;
	for (i = 0; i < got; i++)
		if (text[i] && (i == 0 || !text[i - 1]))
			(*count)++;
	return text;
}

// appends "item" to a comma-separated list kept in memory
static void Append (char **list, size_t *size, const char *item)
{
	size_t	n = strlen (item), have = *list ? strlen (*list) : 0;

	if (!*list || have + n + 2 > *size)
	{
		*size = (have + n + 2) * 2;
		*list = realloc (*list, *size);
		if (!*list)
			Sys_Error ("Append: out of memory");
	}
	if (!have)
		(*list)[0] = 0;
	else
		strcat (*list, ",");
	strcat (*list, item);
}

// the line "PATH: N of M files ignored (...)" a downloaded pak prints: N and M (0 and 0 when there is none), and the
// text without that line
static void IgnoredLine (char *console, int *ignored, int *of)
{
	char	*line = strstr (console, "files ignored"), *start, *end;

	*ignored = *of = 0;
	if (!line)
		return;
	start = line;
	while (start > console && start[-1] != '\n')
		start--;
	if (sscanf (strchr (start, ':') + 1, " %d of %d", ignored, of) != 2)
		*ignored = *of = 0;
	end = strchr (line, '\n');
	memmove (start, end ? end + 1 : line + strlen (line), strlen (end ? end + 1 : line + strlen (line)) + 1);
}

// The case's pak and the files beside it are in a game folder of their own. The paks marker= names are marked as
// downloaded, the folder is mounted as the engine mounts a game directory (a refused pak says so on the console), and
// each name look.txt holds is looked up through the search path: a file FS_LoadFile finds is reported as
// name=length:sha8, a name only exec finds (a downloaded pak's config file) in exec; ignored and of are the numbers a
// downloaded pak prints, refused the number of paks it refused. verdict=none when a pak was refused and nothing was
// found.
// The case's folder (dir: the folder of its file in the game folder) with the paks markers names (a comma-separated list
// of file names in it) marked as downloaded, mounted as the engine mounts a game directory, with what it printed in
// console. False when a marker could not be written (the result line is written).
static qboolean MountFolder (const char *name, const char *file, const char *markers, char *dir, size_t size,
	char *console, int console_size)
{
	char	marker[MAX_OSPATH], marks[MAX_LINE], *slash;
	const char	*v;

	snprintf (marks, sizeof (marks), "%s", markers ? markers : "");
	Com_sprintf (dir, size, "main/%s", file);
	slash = strrchr (dir, '/');
	*slash = 0;
	for (v = strtok (marks, ","); v; v = strtok (NULL, ","))
	{
		Com_sprintf (marker, sizeof (marker), "%s/%s", dir, v);
		if (!FS_MarkDownloadedPak (marker))
		{
			fprintf (results, "result %s verdict=harness msg=\"cannot mark %s\"\n", name, v);
			return false;
		}
	}
	Com_BeginRedirect (1, console, console_size, NamesFlush);
	FS_AddGameDirectory (dir);
	Com_EndRedirect ();
	return true;
}


// the case's asset sources (assets=SPEC): the host's registration and the list made over the folders mounted so far; what the
// assembly printed is in built
static qboolean UseAssets (const char *line, const char *dir, char *built, size_t size)
{
	const char	*spec = ArgOf (line, "assets");

	built[0] = 0;
	if (!spec)
		return false;
	Com_BeginRedirect (1, built, (int)size, NamesFlush);
	Assets_Setup (spec, dir);
	Com_EndRedirect ();
	return true;
}

// the counts of the source's calls and the registration gone (the list made stands until the folder is taken away)
static void EndAssets (qboolean used, char *stats, size_t size)
{
	stats[0] = 0;
	if (!used)
		return;
	Assets_Stats (stats, size);
	Assets_Teardown ();
}

// the lines of the path command that name the folder dir (without it) or a module source, joined by '|'
static void PathLines (const char *dir, char *out, size_t size)
{
	static char	console[4096];
	const char	*base = Cvar_VariableString ("basedir"), *shown;
	char		*line;
	size_t		n = strlen (dir), base_len = strlen (base);

	Com_BeginRedirect (1, console, sizeof (console), NamesFlush);
	Cmd_ExecuteString ("path");
	Com_EndRedirect ();
	out[0] = 0;
	for (line = strtok (console, "\n"); line; line = strtok (NULL, "\n"))
	{
		if (!strncmp (line, base, base_len) && line[base_len] == '/')		// a path a module gave is below the base folder
			line += base_len + 1;
		shown = line;
		if (!strncmp (line, dir, n) && (!line[n] || line[n] == '/' || line[n] == ' '))
			shown = line[n] == '/' ? line + n + 1 : ".";
		else if (!strstr (line, "module source") && strncmp (line, "-----", 5))
			continue;
		if (out[0] && strlen (out) + strlen (shown) + 2 < size)
			strcat (out, "|");
		if (strlen (out) + strlen (shown) + 1 < size)
			strcat (out, shown);
	}
}

// a case's folder mounted, with what the cases that look names up read of it
typedef struct
{
	char		console[4096];	// what mounting the folder printed
	char		dir[MAX_OSPATH];
	char		*names;			// the names look.txt holds, one after the other
	int			count;
	qboolean	assets;			// the case lays asset sources over the folder
	char		stats[160];		// the counts of the sources' calls
	char		built[1024];	// what the assembly of the list printed
	char		shown[1024];	// the path command's lines about the folder and the module source (path=1)
} casefolder_t;

// the case's folder, its paks marker= names marked as downloaded; false when that failed (the result line is written)
static qboolean CaseMount (casefolder_t *c, const char *name, const char *file, const char *line)
{
	memset (c, 0, sizeof (*c));
	return MountFolder (name, file, ArgOf (line, "marker"), c->dir, sizeof (c->dir), c->console, sizeof (c->console));
}

// the names look.txt holds, the asset sources the case lays over the folder and, with path=1, the path command's lines
static void CaseLook (casefolder_t *c, const char *line)
{
	char	path[MAX_OSPATH];

	Com_sprintf (path, sizeof (path), "%s/look.txt", c->dir);
	c->assets = UseAssets (line, c->dir, c->built, sizeof (c->built));
	if (ArgOf (line, "path"))
		PathLines (c->dir, c->shown, sizeof (c->shown));
	c->names = ReadLines (path, &c->count);
}

// the sources' counts, the registration gone, the names freed
static void CaseEnd (casefolder_t *c)
{
	EndAssets (c->assets, c->stats, sizeof (c->stats));
	free (c->names);
}

// one name of a pak case: name=length:sha8 of what FS_LoadFile gives, or (not there) the name of a file only exec finds, in exec
static void PakName (const char *n, char **files, size_t *files_size, char **exec, size_t *exec_size)
{
	void		*buf;
	qboolean	fromserver = false;
	char		item[MAX_OSPATH + 64], hex[SHA256_HEX];
	int			len = FS_LoadFile ((char *)n, &buf);

	if (len >= 0)
	{
		SHA256_Of (buf, len, hex);
		snprintf (item, sizeof (item), "%s=%d:%.8s", n, len, hex);
		Append (files, files_size, item);
		FS_FreeFile (buf);
		return;
	}
	len = FS_LoadExecFile ((char *)n, &buf, &fromserver);
	if (len >= 0)
	{
		Append (fromserver ? exec : files, fromserver ? exec_size : files_size, n);
		FS_FreeFile (buf);
	}
}

static void Run_Pak (const char *line, const char *name, const char *file)
{
	static casefolder_t	c;
	char		looked[2048], *n, *files = NULL, *exec = NULL;
	size_t		files_size = 0, exec_size = 0;
	int			i, ignored, of, refused = 0;
	const char	*v;

	if (!CaseMount (&c, name, file, line))
		return;
	CaseLook (&c, line);
	for (v = c.console; (v = strstr (v, "is not used")) != NULL; v++)
		refused++;
	IgnoredLine (c.console, &ignored, &of);
	Com_BeginRedirect (1, looked, sizeof (looked), NamesFlush);
	for (n = c.names, i = 0; i < c.count; i++, n += strlen (n) + 1)
	{
		while (!*n)
			n++;
		PakName (n, &files, &files_size, &exec, &exec_size);
	}
	Com_EndRedirect ();
	CaseEnd (&c);
	if (refused && !files && !exec)
		fprintf (results, "result %s verdict=none msg=\"%s\"\n", name, QuotedText (c.console));
	else
	{
		fprintf (results, "result %s verdict=ok files=\"%s\" exec=\"%s\" ignored=%d of=%d refused=%d",
			name, files ? files : "-", exec ? exec : "-", ignored, of, refused);
		WriteQuoted ("console", c.console);
		fprintf (results, "%s", c.stats);
		WriteQuoted ("built", c.built);
		WriteQuoted ("looked", looked);
		WriteQuoted ("path", c.shown);
		fprintf (results, "\n");
	}
	free (files);
	free (exec);
	FS_SetGamedir ("");
}

static int	vfs_from_bad;		// the lookups of a vfs case whose FS_LoadFileFrom answer and where-found disagree

// one name of a vfs case: name=rank:length:origin of exec ('-' none, S a server could have sent it, L not), rank counted from base
static void VfsName (const char *n, int base, qboolean lengthonly, char **found, size_t *size)
{
	void		*buf;
	qboolean	fromserver = false;
	char		item[MAX_OSPATH + 64];
	fsfrom_t	from;
	int			rank = FS_FileGamedir ((char *)n), len, exec;

	if (rank > 0)
		rank -= base;
	if (lengthonly)
	{
		len = FS_LoadFile ((char *)n, NULL);		// the length alone: a source is not asked for the bytes
		exec = -1;
	}
	else
	{
		len = FS_LoadFileFrom ((char *)n, &buf, &from);
		if ((len < 0) != (from.kind == FS_HIT_NONE) || (len < 0 && from.rank != -1))
			vfs_from_bad++;
		if (len >= 0)
			FS_FreeFile (buf);
		exec = FS_LoadExecFile ((char *)n, &buf, &fromserver);
		if (exec >= 0)
			FS_FreeFile (buf);
	}
	snprintf (item, sizeof (item), "%s=%d:%d:%c", n, rank, len, exec < 0 ? '-' : fromserver ? 'S' : 'L');
	Append (found, size, item);
}

// what the call KP_AssetSourcesReassemble did to a vfs case's names
typedef struct
{
	qboolean	done;
	int			returned;		// what the call returned
	char		console[1024];	// what it printed
	char		events[512];	// the names of the log's events the call made, in order, separated by spaces
	char		sources[512];	// the fs.sources events it made: their fields but the times, an event to a line of its own (; between)
	int			stale;			// CM_SourcesStale after the call
	int			held_before;	// closes=FILE: the file (below the case's folder) was held open before the call, and after it
	int			held_after;
	char		*found;			// the names asked again, as VfsName writes them
	size_t		size;
} reassembled_t;

// the names of the log's events from the record seq on, in order, separated by spaces
static void LogEvents (unsigned from, char *out, size_t size)
{
	logrecord_t	rec;
	char		text[256];
	unsigned	seq;
	size_t		n = 0, len;

	out[0] = 0;
	for (seq = from; seq != KPLog_Next (); seq++)
	{
		if (!KPLog_Record (seq, &rec, text, sizeof (text)) || !(rec.flags & LF_EVENT))
			continue;
		len = strcspn (text, " ");
		if (n + len + 2 >= size)
			break;
		memcpy (out + n, text, len);
		out[n + len] = ' ';
		n += len + 1;
		out[n] = 0;
	}
}

// the fields of the log's events named event from the record seq on, the times (the keys that end in ms) and the quotes left
// out, separated by ";"
static void LogEventFields (unsigned from, const char *event, char *out, size_t size)
{
	logrecord_t	rec;
	char		text[512], *field;
	unsigned	seq;
	size_t		n = 0, len, elen = strlen (event);

	out[0] = 0;
	for (seq = from; seq != KPLog_Next (); seq++)
	{
		if (!KPLog_Record (seq, &rec, text, sizeof (text)) || !(rec.flags & LF_EVENT) || strncmp (text, event, elen) || text[elen] != ' ')
			continue;
		if (n && n + 1 < size)
			out[n++] = ';';
		for (field = strtok (text + elen + 1, " "); field; field = strtok (NULL, " "))
		{
			const char	*eq = strchr (field, '=');

			if (eq && eq - field >= 2 && !strncmp (eq - 2, "ms", 2))
				continue;
			len = strlen (field);
			if (n + len + 2 >= size)
				return;
			memcpy (out + n, field, len);
			out[n + len] = ' ';
			n += len + 1;
			out[n] = 0;
		}
	}
	for (len = 0; out[len]; len++)
	{
		if (out[len] == '"')
			out[len] = '\'';
	}
}

// whether the file is held open by this process: Windows refuses to rename a file that is, Linux lists its descriptors
static int FileHeld (const char *path)
{
#ifdef _WIN32
	char	moved[MAX_OSPATH + 8];

	Com_sprintf (moved, sizeof (moved), "%s.held", path);
	if (rename (path, moved))
		return 1;
	return rename (moved, path) != 0;
#else
	char	link[MAX_OSPATH], fd[320], *real = realpath (path, NULL);
	DIR		*d = opendir ("/proc/self/fd");
	struct dirent	*e;
	int		held = 0;

	while (d && real && (e = readdir (d)) != NULL && !held)
	{
		ssize_t	len;

		snprintf (fd, sizeof (fd), "/proc/self/fd/%s", e->d_name);
		len = readlink (fd, link, sizeof (link) - 1);
		link[len > 0 ? len : 0] = 0;
		held = len > 0 && !strcmp (link, real);
	}
	if (d)
		closedir (d);
	free (real);
	return held;
#endif
}

// The spec of the host's registration becomes then, the call KP_AssetSourcesReassemble is made (what it returned and printed are
// kept, with the log's events it made and whether closes, a file below the case's folder, is held open before and after), and
// the names the case holds are asked again
static void Reassemble (casefolder_t *c, const char *then, qboolean lengthonly, const char *closes, qboolean quit, reassembled_t *r)
{
	char		*n, held[MAX_OSPATH];
	int			i, base = fs_gamedir_rank;
	unsigned	events = KPLog_Next ();

	Com_sprintf (held, sizeof (held), "%s/%s", c->dir, closes ? closes : "");
	r->held_before = closes && FileHeld (held);
	Cvar_Set ("host_assets", (char *)then);
	Com_BeginRedirect (1, r->console, sizeof (r->console), NamesFlush);
	if (quit)
		FS_SourcesOpen (0);		// as it is once the quit has begun: the call is refused
	r->returned = KP_AssetSourcesReassemble ();
	if (quit)
		FS_SourcesOpen (1);
	Com_EndRedirect ();
	LogEvents (events, r->events, sizeof (r->events));
	LogEventFields (events, "fs.sources", r->sources, sizeof (r->sources));
	r->stale = CM_SourcesStale ();
	r->held_after = closes && FileHeld (held);
	if (FS_SourcesActive ())
		base = FS_FileGamedir ("look.txt") - 1;
	for (n = c->names, i = 0; i < c->count; i++, n += strlen (n) + 1)
	{
		while (!*n)
			n++;
		VfsName (n, base, lengthonly, &r->found, &r->size);
	}
	r->done = true;
}

// The case's folder mounted (marker= as for pak) with over=NAME mounted after it, and link=FROM linked to the folder's
// linked/ folder; each name look.txt holds is asked for its rank, its length and the origin exec gives it.
static void Run_Vfs (const char *line, const char *name, const char *file)
{
	static casefolder_t	c;
	reassembled_t	then = { 0 }, later = { 0 };
	char		path[MAX_OSPATH], looked[2048], closes[MAX_QPATH], *n, *found = NULL;
	size_t		found_size = 0;
	int			i, base = fs_gamedir_rank;
	const char	*v;
	qboolean	lengthonly = ArgOf (line, "lengthonly") != NULL, quit;

	if (!CaseMount (&c, name, file, line))
		return;
	vfs_from_bad = 0;
	if ((v = ArgOf (line, "over")) != NULL)
	{
		Com_sprintf (path, sizeof (path), "%s/%s", c.dir, v);
		FS_AddGameDirectory (path);
	}
	if ((v = ArgOf (line, "link")) != NULL)
	{
		Com_sprintf (path, sizeof (path), "link %s %s/linked/", v, c.dir);
		Cmd_ExecuteString (path);
	}
	CaseLook (&c, line);
	if (FS_SourcesActive ())
		base = FS_FileGamedir ("look.txt") - 1;		// an assembled list numbers its ranks again: the case's folder is 1
	Com_BeginRedirect (1, looked, sizeof (looked), NamesFlush);
	for (n = c.names, i = 0; i < c.count; i++, n += strlen (n) + 1)
	{
		while (!*n)
			n++;
		VfsName (n, base, lengthonly, &found, &found_size);
	}
	Com_EndRedirect ();
	snprintf (closes, sizeof (closes), "%s", (v = ArgOf (line, "closes")) ? v : "");		// ArgOf's value is overwritten by the next
	quit = ArgOf (line, "quit") != NULL;
	if ((v = ArgOf (line, "then")) != NULL && c.assets)
		Reassemble (&c, v, lengthonly, closes[0] ? closes : NULL, quit, &then);
	if ((v = ArgOf (line, "later")) != NULL && then.done)
		Reassemble (&c, v, lengthonly, closes[0] ? closes : NULL, false, &later);
	CaseEnd (&c);
	fprintf (results, "result %s verdict=ok found=\"%s\"%s frombad=%d", name, found ? found : "-", c.stats, vfs_from_bad);
	if (c.assets && then.done)
	{
		fprintf (results, " then=\"%s\" returned=%d stale=%d held=%d%d", then.found ? then.found : "-", then.returned,
			then.stale, then.held_before, then.held_after);
		WriteQuoted ("reassembled", then.console);
		WriteQuoted ("events", then.events);
		WriteQuoted ("sources", then.sources);
		if (later.done)
		{
			fprintf (results, " later=\"%s\" laterreturned=%d laterheld=%d%d", later.found ? later.found : "-", later.returned,
				later.held_before, later.held_after);
		}
	}
	WriteQuoted ("built", c.built);
	WriteQuoted ("looked", looked);
	WriteQuoted ("path", c.shown);
	fprintf (results, "\n");
	free (found);
	free (then.found);
	free (later.found);
	FS_SetGamedir ("");
}

// each name of the list (count names, one after the other) as name=length:sha8 of what FS_LoadFile gives (name=-1: not there),
// appended to a comma-separated list
static void LookNames (const char *names, int count, char **list, size_t *size)
{
	const char	*n = names;
	int			i;

	for (i = 0; i < count; i++, n += strlen (n) + 1)
	{
		void	*buf;
		char	item[MAX_OSPATH + 64], hex[SHA256_HEX];
		int		len;

		while (!*n)
			n++;
		len = FS_LoadFile ((char *)n, &buf);
		if (len < 0)
		{
			snprintf (item, sizeof (item), "%s=-1", n);
		}
		else
		{
			SHA256_Of (buf, len, hex);
			snprintf (item, sizeof (item), "%s=%d:%.8s", n, len, hex);
			FS_FreeFile (buf);
		}
		Append (list, size, item);
	}
}

// The streamed open (FS_FOpenFile, which module sources are not asked for) and FS_LoadFile of each name look.txt holds, with the
// asset sources assets= lays over the case's folder: name=length:sha8 of the stream, then of the load (-1: not there)
static void Run_AssetOpen (const char *line, const char *name, const char *file)
{
	static casefolder_t	c;
	char		*n, *found = NULL, *loaded = NULL;
	size_t		found_size = 0, loaded_size = 0;
	int			i;

	if (!CaseMount (&c, name, file, line))
		return;
	CaseLook (&c, line);
	for (n = c.names, i = 0; i < c.count; i++, n += strlen (n) + 1)
	{
		FILE	*f = NULL;
		byte	*buf;
		char	item[MAX_OSPATH + 64], hex[SHA256_HEX];
		int		len;

		while (!*n)
			n++;
		len = FS_FOpenFile (n, &f, 0);
		if (len < 0 || !f)
			snprintf (item, sizeof (item), "%s=-1", n);
		else
		{
			buf = malloc ((size_t)len + 1);
			if (!buf || (int)fread (buf, 1, (size_t)len, f) != len)
				Sys_Error ("Run_AssetOpen: cannot read %s", n);
			SHA256_Of (buf, len, hex);
			snprintf (item, sizeof (item), "%s=%d:%.8s", n, len, hex);
			free (buf);
		}
		if (f)
			fclose (f);
		Append (&found, &found_size, item);
	}
	LookNames (c.names, c.count, &loaded, &loaded_size);
	CaseEnd (&c);
	fprintf (results, "result %s verdict=ok streamed=\"%s\" loaded=\"%s\"%s", name, found ? found : "-", loaded ? loaded : "-", c.stats);
	WriteQuoted ("built", c.built);
	fprintf (results, "\n");
	free (found);
	free (loaded);
	FS_SetGamedir ("");
}

// The asset sources assets= lays over the case's folder, then a change of game folder to game= (a folder of that name beside main,
// with its own files): the names look.txt holds are looked up before and after, game is the game folder the last assembly saw and
// asm the number of assemblies; a source of the spec lays itself again over the new folder; active is whether there was a list
// before and after the change (remove=1: the registration is removed first, so that no list is made again)
static void Run_AssetGame (const char *line, const char *name, const char *file)
{
	static casefolder_t	c;
	char		*before = NULL, *after = NULL, game[MAX_QPATH];
	size_t		before_size = 0, after_size = 0;
	const char	*v = ArgOf (line, "game");
	int			active[2];

	snprintf (game, sizeof (game), "%s", v ? v : "");
	if (!CaseMount (&c, name, file, line))
		return;
	CaseLook (&c, line);
	LookNames (c.names, c.count, &before, &before_size);
	active[0] = FS_SourcesActive ();
	if (ArgOf (line, "remove") && c.assets)
	{
		Assets_Stats (c.stats, sizeof (c.stats));
		Assets_Teardown ();		// the list stands until the next assembly, which has no registration to make one
		c.assets = false;
	}
	FS_SetGamedir (game);
	active[1] = FS_SourcesActive ();
	LookNames (c.names, c.count, &after, &after_size);
	if (c.assets)
		EndAssets (c.assets, c.stats, sizeof (c.stats));
	fprintf (results, "result %s verdict=ok before=\"%s\" after=\"%s\" game=\"%s\" active=%d%d%s", name, before ? before : "-", after ? after : "-",
		Assets_LastGame (), active[0], active[1], c.stats);
	WriteQuoted ("built", c.built);
	fprintf (results, "\n");
	free (before);
	free (after);
	free (c.names);
	FS_SetGamedir ("");
}

// processor time in milliseconds
static int Millis (void)
{
	return (int)(clock () * 1000 / CLOCKS_PER_SEC);
}

// The time of count lookups of a missing name over the search path the folders dirs= make, by FS_LoadFile and by
// FS_FileGamedir (the existence tests the engine makes)
static void Run_LookupBench (const char *line, const char *name, const char *file)
{
	char		dirs[MAX_LINE], missing[MAX_QPATH], *d;
	const char	*v = ArgOf (line, "count");
	int			count = v ? atoi (v) : 100000, i, found = 0, load_ms, rank_ms, start;
	char		stats[160], built[1024];
	qboolean	assets;

	snprintf (dirs, sizeof (dirs), "%s", (v = ArgOf (line, "dirs")) ? v : "");
	snprintf (missing, sizeof (missing), "%s", (v = ArgOf (line, "name")) ? v : "maps/not_there.bsp");
	for (d = strtok (dirs, ","); d; d = strtok (NULL, ","))
		FS_AddGameDirectory (d);
	assets = UseAssets (line, ".", built, sizeof (built));
	start = Millis ();
	for (i = 0; i < count; i++)
		found += FS_LoadFile (missing, NULL) != -1;
	load_ms = Millis () - start;
	start = Millis ();
	for (i = 0; i < count; i++)
		found += FS_FileGamedir (missing) != -1;
	rank_ms = Millis () - start;
	EndAssets (assets, stats, sizeof (stats));
	fprintf (results, "result %s verdict=ok count=%d found=%d load_ms=%d rank_ms=%d\n", name, count, found, load_ms, rank_ms);
	FS_SetGamedir ("");
}

// the calls of the test command: its calls, each as source[rest](arguments), the source L (the player's text) or S (the
// server's), the text after the command's name and each argument written with the characters outside letters, digits and
// _./$:=@+*- as %XX
static char		*calls;
static size_t	calls_size;

static char *Escaped (char *out, const char *s)
{
	for ( ; *s; s++)
		if (isalnum ((unsigned char)*s) || strchr ("_./$:=@+*-", *s))
			*out++ = *s;
		else
			out += sprintf (out, "%%%02X", (unsigned char)*s);
	return out;
}

static void Record_f (void)
{
	static char	item[65536];
	char		*p = item;
	int			i;

	*p++ = Cmd_FromServer () ? 'S' : 'L';
	*p++ = '[';
	p = Escaped (p, Cmd_Args ());
	*p++ = ']';
	*p++ = '(';
	for (i = 1; i < Cmd_Argc (); i++)
	{
		if (i > 1)
			*p++ = ',';
		p = Escaped (p, Cmd_Argv (i));
	}
	*p++ = ')';
	*p = 0;
	Append (&calls, &calls_size, item);
}

extern sizebuf_t	cmd_text;

// Config text through exec, as the engine runs it: the case's folder is mounted (its file may be a loose file, a pak, a
// downloaded pak: marker=), exec= is the name the command line "exec NAME" gets (from=server: as the server's text),
// then= is a command line (a + for each space) the player's text, or with thenfrom=server the server's, runs after it, and the buffer is run until it is empty (wait runs the rest
// in the next one). The test command "kprec" records its calls; the result has calls, console (what was printed),
// executes (how many times the buffer was run) and after (the text's source when it ended: L).
static void Run_Config (const char *line, const char *name, const char *file)
{
	static char	console[8192];
	char		dir[MAX_OSPATH], text[MAX_QPATH + 16], exec[MAX_QPATH], then[MAX_QPATH], markers[MAX_LINE];
	const char	*v;
	int			executes = 0, i;
	static qboolean	added;
	qboolean	assets;
	char		stats[160], built[1024];

	snprintf (exec, sizeof (exec), "%s", (v = ArgOf (line, "exec")) ? v : "");
	snprintf (then, sizeof (then), "%s", (v = ArgOf (line, "then")) ? v : "");
	snprintf (markers, sizeof (markers), "%s", (v = ArgOf (line, "marker")) ? v : "");
	if (!added)
	{
		Cmd_AddCommand ("kprec", Record_f);
		added = true;
	}
	if (!MountFolder (name, file, markers, dir, sizeof (dir), console, sizeof (console)))
		return;
	if ((v = ArgOf (line, "link")) != NULL)
	{
		Com_sprintf (text, sizeof (text), "link %s %s/linked/", v, dir);
		Cmd_ExecuteString (text);
	}
	free (calls);
	calls = NULL;
	calls_size = 0;
	assets = UseAssets (line, dir, built, sizeof (built));
	Com_BeginRedirect (1, console, sizeof (console), NamesFlush);
	if (exec[0])
	{
		Com_sprintf (text, sizeof (text), "exec %s\n", exec);
		if ((v = ArgOf (line, "from")) && !strcmp (v, "server"))
			Cbuf_AddServerText (text);
		else
			Cbuf_AddText (text);
	}
	if (then[0])
	{
		for (i = 0; then[i]; i++)
			if (then[i] == '+')
				then[i] = ' ';		// the manifest has no spaces in a word
		Com_sprintf (text, sizeof (text), "%s\n", then);
		if ((v = ArgOf (line, "thenfrom")) && !strcmp (v, "server"))
			Cbuf_AddServerText (text);
		else
			Cbuf_AddLocalText (text);
	}
	do
		Cbuf_Execute ();
	while (cmd_text.cursize && ++executes < 8);
	Com_EndRedirect ();
	EndAssets (assets, stats, sizeof (stats));
	fprintf (results, "result %s verdict=ok calls=\"%s\" executes=%d after=%c%s", name, calls ? calls : "-",
		executes + 1, Cmd_FromServer () ? 'S' : 'L', stats);
	WriteQuoted ("console", console);
	WriteQuoted ("built", built);
	fprintf (results, "\n");
	FS_SetGamedir ("");
}

// the map, then the same name again with flushmap 0 after its file is removed (the loaded map answers, with the
// same checksum), then with flushmap 1 (the file is read again, and it is not there)
static void Run_CmapCache (const char *name, const char *file)
{
	unsigned	first, second, third;
	cmodel_t	*world;
	char		path[MAX_OSPATH];

	Cvar_Set ("flushmap", "1");
	if (!Load (file, &first, &world))
	{
		WriteDrop (name);
		return;
	}
	Cvar_Set ("flushmap", "0");
	Com_sprintf (path, sizeof (path), "main/%s", file);		// the host runs in the game folder
	remove (path);
	if (!Load (file, &second, &world))
	{
		WriteDrop (name);
		return;
	}
	fprintf (results, "result %s verdict=ok", name);
	WriteMap (first, world);
	fprintf (results, " checksum_again=%u", second);
	Cvar_Set ("flushmap", "1");
	if (Load (file, &third, &world))
		fprintf (results, " after_flush=loaded\n");
	else
		fprintf (results, " after_flush=drop after_flush_msg=\"%s\"\n", Quoted ());
}

// the file from copied to to (false when either cannot be opened or the copy is short)
static qboolean CopyFile (const char *from, const char *to)
{
	char		buffer[65536];
	size_t		n;
	qboolean	ok = true;
	FILE		*in = fopen (from, "rb"), *out = NULL;

	if (!in)
		return false;
	FS_CreatePath ((char *)to);
	out = fopen (to, "wb");
	if (!out)
	{
		fclose (in);
		return false;
	}
	do
	{
		n = fread (buffer, 1, sizeof (buffer), in);
		ok = fwrite (buffer, 1, n, out) == n;
	} while (ok && n == sizeof (buffer));
	ok = ok && !ferror (in);
	fclose (in);
	return fclose (out) == 0 && ok;
}

// the map, then the files its name is read from changed, then changed back; each load, with flushmap 0, is the file the
// name now stands for. The files are the ones beside the case's with the extension alt: the game folder cmgd that holds
// it under the map's name (link false: FS_SetGamedir, then FS_SetGamedir ("")), or the command link from the map's name
// to it (link true, then the link taken away)
static void Run_CmapSwitch (const char *name, const char *file, qboolean link)
{
	unsigned	first, second, third;
	cmodel_t	*world;
	char		path[MAX_OSPATH], alt[MAX_OSPATH], command[2 * MAX_OSPATH + 16];

	Cvar_Set ("flushmap", "0");
	if (!Load (file, &first, &world))
	{
		WriteDrop (name);
		return;
	}
	Com_sprintf (alt, sizeof (alt), "main/%s", file);		// the host runs in the game folder
	strcpy (strrchr (alt, '.'), ".alt");
	Com_sprintf (path, sizeof (path), "cmgd/%s", file);
	if (!link && !CopyFile (alt, path))
	{
		fprintf (results, "result %s verdict=harness msg=\"cannot copy %s\"\n", name, alt);
		return;
	}
	if (link)
	{
		Com_sprintf (command, sizeof (command), "link %s %s", file, alt);		// a link reads its file by an operating system path
		Cmd_ExecuteString (command);
	}
	else
		FS_SetGamedir ("cmgd");
	if (!Load (file, &second, &world))
	{
		WriteDrop (name);
		return;
	}
	if (link)
	{
		Com_sprintf (command, sizeof (command), "link %s \"\"", file);
		Cmd_ExecuteString (command);
	}
	else
		FS_SetGamedir ("");
	if (!Load (file, &third, &world))
	{
		WriteDrop (name);
		return;
	}
	fprintf (results, "result %s verdict=ok", name);
	WriteMap (first, world);
	fprintf (results, " checksum_again=%u checksum_back=%u\n", second, third);
}

// a local server holds the map with an area portal open, and the link to another file of the same name changes: a client
// load keeps the server's map (the checksum, the portal still open), the server's next load reads the linked file
static void Run_CmapServer (const char *name, const char *file)
{
	unsigned	first, client, server;
	cmodel_t	*world;
	char		alt[MAX_OSPATH], command[2 * MAX_OSPATH + 16];

	Cvar_Set ("flushmap", "0");
	if (!Load (file, &first, &world))
	{
		WriteDrop (name);
		return;
	}
	Com_sprintf (alt, sizeof (alt), "main/%s", file);		// the host runs in the game folder
	strcpy (strrchr (alt, '.'), ".alt");
	if (setjmp (abortframe))
	{
		WriteDrop (name);
		return;
	}
	CM_SetAreaPortalState (0, true);
	Com_SetServerState (2);		// ss_game
	Com_sprintf (command, sizeof (command), "link %s %s", file, alt);
	Cmd_ExecuteString (command);
	world = CM_LoadMap ((char *)file, true, &client);
	fprintf (results, "result %s verdict=ok", name);
	WriteMap (first, world);
	fprintf (results, " checksum_client=%u connected=%d", client, CM_AreasConnected (1, 2));
	if (!Load (file, &server, &world))
	{
		Com_SetServerState (0);
		WriteDrop (name);
		return;
	}
	fprintf (results, " checksum_server=%u", server);
	// the server's new map with its portal opened, then a client load of the name: the same map, the portal as left
	if (setjmp (abortframe))
	{
		Com_SetServerState (0);
		fprintf (results, " after_drop=1\n");
		return;
	}
	CM_SetAreaPortalState (0, true);
	CM_LoadMap ((char *)file, true, &client);
	Com_SetServerState (0);
	fprintf (results, " checksum_client_after=%u connected_after=%d\n", client, CM_AreasConnected (0, 1));
}

// the map, loaded with flushmap 0, then the host's memory source supplies the case's alt file under the map's name and
// KP_AssetSourcesReassemble is called: the same name loaded again is the file of the new list
static void Run_CmapReassemble (const char *name, const char *file)
{
	unsigned	first, second;
	cmodel_t	*world;
	char		alt[MAX_QPATH], then[MAX_LINE];
	int			returned;

	snprintf (alt, sizeof (alt), "%s", file);
	strcpy (strrchr (alt, '.'), ".alt");
	snprintf (then, sizeof (then), "memfile~%s~L~%s|src~0", file, alt);
	Cvar_Set ("flushmap", "0");
	Assets_Setup ("src~0", "main");
	if (!Load (file, &first, &world))
	{
		WriteDrop (name);
		Assets_Teardown ();
		return;
	}
	Cvar_Set ("host_assets", then);
	returned = KP_AssetSourcesReassemble ();
	if (!Load (file, &second, &world))
		WriteDrop (name);
	else
		fprintf (results, "result %s verdict=ok returned=%d checksum=%u checksum_again=%u\n", name, returned, first, second);
	Assets_Teardown ();
	FS_SetGamedir ("");
}

// the sound loader (sound.c)
void Loader_RunSound (FILE *results, const char *name, const char *file);
void Loader_RunSoundAsync (FILE *results, const char *name, const char *sound, const char *spec);
void Loader_RunSoundReassemble (FILE *results, const char *name, const char *sound, const char *spec, const char *then,
	qboolean map);
void Loader_RunSoundModel (FILE *results, const char *name, const char *spec, const char *then);

// the sound loader thread's load and the main thread's of the sound sound= (the file's own name when not given), with the asset
// sources assets= lays down (sound.c)
static void RunSoundAsync (const char *line, const char *name, const char *file)
{
	char		sound[MAX_QPATH], spec[MAX_LINE];
	const char	*v = ArgOf (line, "sound");

	snprintf (sound, sizeof (sound), "%s", v ? v : file);
	snprintf (spec, sizeof (spec), "%s", (v = ArgOf (line, "assets")) ? v : "");
	Loader_RunSoundAsync (results, name, sound, spec);
}

// the sound sound= registered and loaded under the sources assets= lays down, then the spec then= and a reassembly (with map=1 a map is
// in play): what the sound holds before, after and once started (sound.c)
static void RunSoundReassemble (const char *line, const char *name, const char *file)
{
	char		sound[MAX_QPATH], spec[MAX_LINE], then[MAX_LINE];
	const char	*v;

	snprintf (sound, sizeof (sound), "%s", (v = ArgOf (line, "sound")) ? v : file);
	snprintf (spec, sizeof (spec), "%s", (v = ArgOf (line, "assets")) ? v : "");
	snprintf (then, sizeof (then), "%s", (v = ArgOf (line, "then")) ? v : "");
	Loader_RunSoundReassemble (results, name, sound, spec, then, ArgOf (line, "map") != NULL);
}

// the sound a player's model gives before and after a reassembly with the spec then= (sound.c)
static void RunSoundModel (const char *line, const char *name)
{
	char		spec[MAX_LINE], then[MAX_LINE];
	const char	*v;

	snprintf (spec, sizeof (spec), "%s", (v = ArgOf (line, "assets")) ? v : "");
	snprintf (then, sizeof (then), "%s", (v = ArgOf (line, "then")) ? v : "");
	Loader_RunSoundModel (results, name, spec, then);
}

// the loaders whose cases take other than (line, name, file)
static void AdaptCmap (const char *line, const char *name, const char *file) { Run_Cmap (name, file); }
static void AdaptCmapCache (const char *line, const char *name, const char *file) { Run_CmapCache (name, file); }
static void AdaptCmapGamedir (const char *line, const char *name, const char *file) { Run_CmapSwitch (name, file, false); }
static void AdaptCmapLink (const char *line, const char *name, const char *file) { Run_CmapSwitch (name, file, true); }
static void AdaptCmapServer (const char *line, const char *name, const char *file) { Run_CmapServer (name, file); }
static void AdaptCmapReassemble (const char *line, const char *name, const char *file) { Run_CmapReassemble (name, file); }
static void AdaptCtrace (const char *line, const char *name, const char *file) { CmQuery_RunCase (results, name, file); }
static void AdaptNames (const char *line, const char *name, const char *file) { Run_NameUnder (name, file, "env/"); }
static void AdaptNameInGame (const char *line, const char *name, const char *file) { Run_NameInGame (name, file); }
static void AdaptNameDownload (const char *line, const char *name, const char *file) { Run_NameDownload (name, file); }
static void AdaptSound (const char *line, const char *name, const char *file) { Loader_RunSound (results, name, file); }
static void AdaptSoundModel (const char *line, const char *name, const char *file) { RunSoundModel (line, name); }

static void AdaptNameUnder (const char *line, const char *name, const char *file)
{
	char		prefix[64];
	const char	*v;

	snprintf (prefix, sizeof (prefix), "%s", (v = ArgOf (line, "prefix")) ? v : "env/");
	Run_NameUnder (name, file, prefix);
}

typedef struct {
	const char	*loader;
	void		(*run) (const char *line, const char *name, const char *file);
} loadercase_t;

static const loadercase_t	loadercases[] = {
	{ "cmap", AdaptCmap },
	{ "mapcheck", Run_MapCheck },
	{ "cmap_cache", AdaptCmapCache },
	{ "cmap_gamedir", AdaptCmapGamedir },
	{ "cmap_link", AdaptCmapLink },
	{ "cmap_server", AdaptCmapServer },
	{ "cmap_reassemble", AdaptCmapReassemble },
	{ "ctrace", AdaptCtrace },
	{ "names", AdaptNames },
	{ "nameunder", AdaptNameUnder },
	{ "nameingame", AdaptNameInGame },
	{ "namedl", AdaptNameDownload },
	{ "pak", Run_Pak },
	{ "lookupbench", Run_LookupBench },
	{ "vfs", Run_Vfs },
	{ "config", Run_Config },
	{ "assetopen", Run_AssetOpen },
	{ "assetgame", Run_AssetGame },
	{ "sound", AdaptSound },
	{ "sound_async", RunSoundAsync },
	{ "sound_reassemble", RunSoundReassemble },
	{ "sound_model", AdaptSoundModel },
};

// one case of the manifest line by its loader; false when the loader is not one of kphost's
static qboolean RunCase (const char *line, const char *loader, const char *name, const char *file)
{
	int		i;

	for (i = 0; i < (int)(sizeof (loadercases) / sizeof (loadercases[0])); i++)
	{
		if (!strcmp (loader, loadercases[i].loader))
		{
			loadercases[i].run (line, name, file);
			return true;
		}
	}
	return false;
}

// the cases of the manifest that are side engine (of the group, or the one named): 0 when all ran
int Loader_RunCases (const char *manifest_path, const char *out_path, const char *group, const char *only)
{
	char	line[MAX_LINE], name[128], loader[64], file[MAX_QPATH];
	FILE	*manifest = fopen (manifest_path, "r");
	const char	*v;
	int		ran = 0;

	if (!manifest)
	{
		fprintf (stderr, "kphost: cannot read %s\n", manifest_path);
		return 2;
	}
	results = fopen (out_path, "w");
	if (!results)
	{
		fprintf (stderr, "kphost: cannot write %s\n", out_path);
		fclose (manifest);
		return 2;
	}
	while (fgets (line, sizeof (line), manifest))
	{
		if (strncmp (line, "case ", 5) || !(v = Manifest_Field (line, "side")) || strcmp (v, "engine"))
			continue;
		if (group && (!(v = Manifest_Field (line, "group")) || strcmp (v, group)))
			continue;
		sscanf (line, "case %127s", name);
		if (only && strcmp (only, name))
			continue;
		snprintf (loader, sizeof (loader), "%s", Manifest_Field (line, "loader"));
		snprintf (file, sizeof (file), "%s", Manifest_Field (line, "file"));
		if (!RunCase (line, loader, name, file))
		{
			fprintf (stderr, "case %s: no loader %s\n", name, loader);
			fclose (manifest);
			fclose (results);
			return 2;
		}
		fflush (results);
		ran++;
	}
	fclose (manifest);
	fclose (results);
	printf ("kphost: %d loader cases\n", ran);
	return 0;
}
