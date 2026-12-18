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
// kpcmodel: the collision cases (the ctrace cases of the loader tests, cmquery.c) on the engine's own collision map and
// shared code, in a program of its own that builds on every platform and compiler, MSVC x86 included (kphost, which
// runs the same cases, builds on Linux only). It takes the options of kphost's loader run (tests/README.md, "The loader
// tests"), from the game folder: --loader-cases MANIFEST --loader-out RESULTS --loader-group GROUP, and --home DIR,
// which it ignores. It runs the cases of the manifest that are side engine and loader ctrace.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../qcommon/qcommon.h"
#include "cmquery.h"

#define MAX_LINE	2048

// the value of "key=value" in a manifest line (a word of the line), or NULL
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

// the options of the command line; false (and a message) when one is not known or one is missing
static qboolean ParseOptions (int argc, char **argv, const char **manifest_path, const char **out_path, const char **group)
{
	int	i;

	for (i = 1; i + 1 < argc; i += 2)
	{
		if (!strcmp (argv[i], "--loader-cases"))
			*manifest_path = argv[i + 1];
		else if (!strcmp (argv[i], "--loader-out"))
			*out_path = argv[i + 1];
		else if (!strcmp (argv[i], "--loader-group"))
			*group = argv[i + 1];
		else if (strcmp (argv[i], "--home"))
		{
			fprintf (stderr, "kpcmodel: unknown option %s\n", argv[i]);
			return false;
		}
	}
	if (!*manifest_path || !*out_path)
	{
		fprintf (stderr, "usage: kpcmodel --loader-cases MANIFEST --loader-out RESULTS [--loader-group GROUP]\n");
		return false;
	}
	return true;
}

// the cases of the manifest that are side engine, loader ctrace and of the group (any, without one): the number run, or
// -1 after a message when a line has no name or file
static int RunManifest (FILE *manifest, FILE *results, const char *group)
{
	char		line[MAX_LINE], name[128];
	const char	*v;
	int			ran = 0;

	while (fgets (line, sizeof (line), manifest))
	{
		if (strncmp (line, "case ", 5) || !(v = Field (line, "side")) || strcmp (v, "engine"))
			continue;
		if (!(v = Field (line, "loader")) || strcmp (v, "ctrace"))
			continue;
		if (group && (!(v = Field (line, "group")) || strcmp (v, group)))
			continue;
		if (sscanf (line, "case %127s", name) != 1 || !(v = Field (line, "file")))
		{
			fprintf (stderr, "kpcmodel: no name or file in: %s", line);
			return -1;
		}
		CmQuery_RunCase (results, name, v);
		fflush (results);
		ran++;
	}
	return ran;
}

int main (int argc, char **argv)
{
	const char	*manifest_path = NULL, *out_path = NULL, *group = NULL;
	FILE		*manifest, *results;
	int			ran;

	if (!ParseOptions (argc, argv, &manifest_path, &out_path, &group))
		return 2;
	manifest = fopen (manifest_path, "r");
	results = fopen (out_path, "w");
	if (!manifest || !results)
	{
		fprintf (stderr, "kpcmodel: cannot open %s\n", manifest ? out_path : manifest_path);
		ran = -1;
	}
	else
	{
		Swap_Init ();
		ran = RunManifest (manifest, results, group);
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
