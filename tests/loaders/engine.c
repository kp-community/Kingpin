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
// cmap_cache  the same map loaded again with flushmap 0 (the cached map, though its file is gone), then with flushmap 1
// names       FS_NameInGameUnder ("env/", name) on the name the case's file holds (a sky's name): the answer and what it
//             printed
//
// A result line is "result NAME verdict=ok|drop key=value ...", as kploader's. An ERR_DROP leaves the load through the
// engine's own abortframe; an ERR_FATAL ends the host, and the cases after it do not run (a case that expects one runs
// alone, --loader-only).
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../qcommon/qcommon.h"
#include "../../qcommon/sha256.h"

extern jmp_buf	abortframe;
extern char		com_drop_msg[256];

// the collision map's counts (cmodel.c)
extern int	numplanes, numnodes, numleafs, numclusters, numareas, numareaportals, numcmodels;
extern int	numtexinfo, numbrushsides, numbrushes, numleafbrushes, numvisibility;

#define MAX_LINE	2048

static FILE	*results;

// "key=value" of a manifest line; NULL when the line has no such key
static const char *Field (const char *line, const char *key)
{
	static char	value[MAX_LINE];
	size_t		n = strlen (key);
	const char	*p = line;

	while ((p = strstr (p, key)) != NULL)
	{
		if ((p == line || p[-1] == ' ') && p[n] == '=')
		{
			snprintf (value, sizeof (value), "%.*s", (int)strcspn (p + n + 1, " \r\n"), p + n + 1);
			return value;
		}
		p += n;
	}
	return NULL;
}

// a message with the quotes and line ends made harmless
static const char *QuotedText (const char *text)
{
	static char	quoted[512];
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

// FS_NameInGameUnder on the name the file holds (it may be empty), with what it prints captured: verdict=ok when the
// name stays in the game folders (nothing printed), else verdict=none and the line it printed
static void Run_Names (const char *name, const char *file)
{
	static char	console[1024];
	char		path[MAX_OSPATH], text[1024];
	FILE		*f;
	size_t		n = 0;
	qboolean	in_game;

	Com_sprintf (path, sizeof (path), "main/%s", file);		// the host runs in the game folder
	f = fopen (path, "rb");
	if (f)
	{
		n = fread (text, 1, sizeof (text) - 1, f);
		fclose (f);
	}
	text[n] = 0;
	Com_BeginRedirect (1, console, sizeof (console), NamesFlush);
	in_game = FS_NameInGameUnder ("env/", text);
	if (in_game)
		fprintf (results, "result %s verdict=ok console=\"%s\"\n", name, QuotedText (console));
	else
		fprintf (results, "result %s verdict=none msg=\"%s\"\n", name, QuotedText (console));
	Com_EndRedirect ();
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

// the sound loader (sound.c)
void Loader_RunSound (FILE *results, const char *name, const char *file);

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
		if (strncmp (line, "case ", 5) || !(v = Field (line, "side")) || strcmp (v, "engine"))
			continue;
		if (group && (!(v = Field (line, "group")) || strcmp (v, group)))
			continue;
		sscanf (line, "case %127s", name);
		if (only && strcmp (only, name))
			continue;
		snprintf (loader, sizeof (loader), "%s", Field (line, "loader"));
		snprintf (file, sizeof (file), "%s", Field (line, "file"));
		if (!strcmp (loader, "cmap"))
			Run_Cmap (name, file);
		else if (!strcmp (loader, "cmap_cache"))
			Run_CmapCache (name, file);
		else if (!strcmp (loader, "names"))
			Run_Names (name, file);
		else if (!strcmp (loader, "sound"))
			Loader_RunSound (results, name, file);
		else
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
