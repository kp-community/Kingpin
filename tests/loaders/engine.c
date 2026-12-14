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

// the last error's message, with the quotes and line ends made harmless
static const char *Quoted (void)
{
	static char	quoted[sizeof (com_drop_msg)];
	size_t		i;

	for (i = 0; com_drop_msg[i] && i + 1 < sizeof (quoted); i++)
		quoted[i] = (com_drop_msg[i] == '"' || com_drop_msg[i] == '\\' || com_drop_msg[i] == '\n') ? ' ' : com_drop_msg[i];
	quoted[i] = 0;
	return quoted;
}

static void WriteDrop (const char *name)
{
	fprintf (results, "result %s verdict=drop level=1 msg=\"%s\"\n", name, Quoted ());
}

static void WriteMap (unsigned checksum)
{
	char	hex[SHA256_HEX];
	char	*ents = CM_EntityString ();

	SHA256_Of (ents, strlen (ents), hex);
	fprintf (results, " numtexinfo=%d numplanes=%d numbrushsides=%d numbrushes=%d numleafbrushes=%d numareaportals=%d"
		" numareas=%d numvisibility=%d numleafs=%d numclusters=%d numnodes=%d numcmodels=%d checksum=%u entlen=%d entsha=%.16s",
		numtexinfo, numplanes, numbrushsides, numbrushes, numleafbrushes, numareaportals, numareas, numvisibility,
		numleafs, numclusters, numnodes, numcmodels, checksum, (int)strlen (ents), hex);
}

// one load; false when an ERR_DROP refused the map (the error's message is com_drop_msg)
static qboolean Load (const char *file, unsigned *checksum)
{
	if (setjmp (abortframe))
		return false;
	CM_LoadMap ((char *)file, false, checksum);
	return true;
}

static void Run_Cmap (const char *name, const char *file)
{
	unsigned	checksum;

	Cvar_Set ("flushmap", "1");
	if (!Load (file, &checksum))
	{
		WriteDrop (name);
		return;
	}
	fprintf (results, "result %s verdict=ok", name);
	WriteMap (checksum);
	fprintf (results, "\n");
}

// the map, then the same name again with flushmap 0 after its file is removed (the loaded map answers, with the
// same checksum), then with flushmap 1 (the file is read again, and it is not there)
static void Run_CmapCache (const char *name, const char *file)
{
	unsigned	first, second, third;
	char		path[MAX_OSPATH];

	Cvar_Set ("flushmap", "1");
	if (!Load (file, &first))
	{
		WriteDrop (name);
		return;
	}
	Cvar_Set ("flushmap", "0");
	Com_sprintf (path, sizeof (path), "main/%s", file);		// the host runs in the game folder
	remove (path);
	if (!Load (file, &second))
	{
		WriteDrop (name);
		return;
	}
	fprintf (results, "result %s verdict=ok", name);
	WriteMap (first);
	fprintf (results, " checksum_again=%u", second);
	Cvar_Set ("flushmap", "1");
	if (Load (file, &third))
		fprintf (results, " after_flush=loaded\n");
	else
		fprintf (results, " after_flush=drop after_flush_msg=\"%s\"\n", Quoted ());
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
