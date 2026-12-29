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
// kpcmodel: the collision cases (the ctrace cases of the loader tests, cmquery.c, and the cmap cases, cmapcase.c) on
// the engine's own collision map and shared code, in a program of its own that builds on every platform and compiler,
// MSVC x86 included (kphost, which runs the same cases, builds on Linux only). It takes the options of kphost's loader
// run (tests/README.md, "The loader tests"), from the game folder: --loader-cases MANIFEST --loader-out RESULTS
// --loader-group GROUP, and --home DIR, which it ignores; and --repeat N, which runs the queries of each ctrace case N
// times more and gives the time they took (cmquery.h). It runs the cases of the manifest that are side engine and
// loader ctrace, cmap or cmap_cache.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../qcommon/qcommon.h"
#include "cmapcase.h"
#include "cmquery.h"
#include "manifest.h"

#define MAX_LINE	2048

typedef struct
{
	const char	*manifest, *out, *group;
	int			repeat;
} options_t;

// the options of the command line; false (and a message) when one is not known, has no value or is missing
static qboolean ParseOptions (int argc, char **argv, options_t *o)
{
	int	i;

	for (i = 1; i < argc; i += 2)
	{
		if (i + 1 == argc)
		{
			fprintf (stderr, "kpcmodel: %s has no value\n", argv[i]);
			return false;
		}
		if (!strcmp (argv[i], "--loader-cases"))
			o->manifest = argv[i + 1];
		else if (!strcmp (argv[i], "--loader-out"))
			o->out = argv[i + 1];
		else if (!strcmp (argv[i], "--loader-group"))
			o->group = argv[i + 1];
		else if (!strcmp (argv[i], "--repeat"))
			o->repeat = atoi (argv[i + 1]);
		else if (strcmp (argv[i], "--home"))
		{
			fprintf (stderr, "kpcmodel: unknown option %s\n", argv[i]);
			return false;
		}
	}
	if (!o->manifest || !o->out || o->repeat < 0)
	{
		fprintf (stderr, "usage: kpcmodel --loader-cases MANIFEST --loader-out RESULTS [--loader-group GROUP]"
			" [--repeat N]\n");
		return false;
	}
	return true;
}

// the cases of the manifest that are side engine, loader ctrace, cmap or cmap_cache and of the group (any, without one):
// the number run, or -1 after a message when a line has no name or file
static int RunManifest (FILE *manifest, FILE *results, const char *group)
{
	char		line[MAX_LINE], name[128];
	const char	*v;
	int			ran = 0;
	char		loader[16];

	while (fgets (line, sizeof (line), manifest))
	{
		if (strncmp (line, "case ", 5) || !(v = Manifest_Field (line, "side")) || strcmp (v, "engine"))
			continue;
		if (!(v = Manifest_Field (line, "loader")) || (strcmp (v, "ctrace") && strcmp (v, "cmap") && strcmp (v, "cmap_cache")))
			continue;
		snprintf (loader, sizeof (loader), "%s", v);
		if (group && (!(v = Manifest_Field (line, "group")) || strcmp (v, group)))
			continue;
		if (sscanf (line, "case %127s", name) != 1 || !(v = Manifest_Field (line, "file")))
		{
			fprintf (stderr, "kpcmodel: no name or file in: %s", line);
			return -1;
		}
		if (!strcmp (loader, "cmap"))
			CmapCase_Run (results, name, v);
		else if (!strcmp (loader, "cmap_cache"))
			CmapCase_RunCache (results, name, v);
		else
			CmQuery_RunCase (results, name, v);
		fflush (results);
		ran++;
	}
	return ran;
}

int main (int argc, char **argv)
{
	options_t	o = {0};
	FILE		*manifest, *results;
	int			ran;

	if (!ParseOptions (argc, argv, &o))
		return 2;
	manifest = fopen (o.manifest, "r");
	results = fopen (o.out, "w");
	if (!manifest || !results)
	{
		fprintf (stderr, "kpcmodel: cannot open %s\n", manifest ? o.out : o.manifest);
		ran = -1;
	}
	else
	{
		Swap_Init ();
		CmQuery_SetRepeat (o.repeat);
		ran = RunManifest (manifest, results, o.group);
	}
	if (manifest)
		fclose (manifest);
	if (results)
		fclose (results);
	if (ran < 0)
		return 2;
	printf ("kpcmodel: %d collision cases\n", ran);
	return 0;
}
