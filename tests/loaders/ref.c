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
// kploader: the renderer's own loaders on generated files, one case at a time (tests/README.md, "The loader tests").
// The renderer is the one the engine loads, compiled into this program on an OpenGL that draws nothing (refgl.c), and
// started as the engine starts it (GetRefAPIEx, Init). The import table here answers files from the case folder only.
//
//   kploader --cases DIR [--group NAME] [--only CASE] [--out FILE]
//
// reads DIR/cases.txt: one line for each case, "case NAME side=ref loader=map file=PATH group=NAME" (the file is in
// DIR/game/main), runs those of side ref and writes one line each to FILE (DIR/results-ref.txt):
// "result NAME verdict=ok|drop|fatal key=value ...". Every value is text without spaces (lists are joined with commas,
// a refusal's message is quoted).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include "../../ref_gl/gl_local.h"

int GetRefAPIEx (const refimport_t *imports, refexport_t *exports);		// gl_rmain.c

#define MAX_CASE_NAME	128
#define MAX_TEXT		1024
#define MAX_PATH_TEXT	1024

// ---- the case being run ----

static const char	*case_dir;				// --cases
static char			case_file[MAX_QPATH];	// the file the case is about: read in a block of exactly its size
static jmp_buf		drop_jump;
static qboolean		armed;
static FILE			*results;
static char			case_name[MAX_CASE_NAME];
static refexport_t	re;

// ---- cvars ----

static cvar_t	*cvars;

static cvar_t *CvarFind (const char *name)
{
	cvar_t	*c;

	for (c = cvars; c; c = c->next)
		if (!strcmp (c->name, name))
			return c;
	return NULL;
}

static cvar_t *CvarSet (char *name, char *value)
{
	cvar_t	*c = CvarFind (name);

	if (!c)
	{
		c = calloc (1, sizeof (*c));
		c->name = strdup (name);
		c->next = cvars;
		cvars = c;
	}
	else
		free (c->string);
	c->string = strdup (value);
	c->value = (float)atof (value);
	c->modified = true;
	return c;
}

static cvar_t *Imp_Cvar_Get (char *name, char *value, int flags)
{
	cvar_t	*c = CvarFind (name);

	if (!c && !value)
		return NULL;
	if (!c)
		c = CvarSet (name, value);
	c->flags |= flags;
	return c;
}

static void Imp_Cvar_SetValue (char *name, float value)
{
	char	text[64];

	snprintf (text, sizeof (text), "%g", value);
	CvarSet (name, text);
}

// ---- files ----

// the file in DIR/game/main: in a block of its size and a zero byte after it, or, for the case's own file, in a block
// of exactly its size (a read past the end is then a finding of the sanitizers)
static int Imp_FS_LoadFile (char *name, void **buf)
{
	char	path[MAX_PATH_TEXT];
	FILE	*f;
	long	len;
	byte	*data;
	size_t	room;

	snprintf (path, sizeof (path), "%s/game/main/%s", case_dir, name);
	f = fopen (path, "rb");
	if (!f)
	{
		if (buf)
			*buf = NULL;
		return -1;
	}
	fseek (f, 0, SEEK_END);
	len = ftell (f);
	fseek (f, 0, SEEK_SET);
	if (!buf)
	{
		fclose (f);
		return (int)len;
	}
	room = len + (strcmp (name, case_file) ? 1 : 0);
	data = malloc (room ? room : 1);
	if (fread (data, 1, len, f) != (size_t)len)
		len = 0;
	if ((size_t)len < room)
		data[len] = 0;
	fclose (f);
	*buf = data;
	return (int)len;
}

static void Imp_FS_FreeFile (void *buf)
{
	free (buf);
}

static char *Imp_FS_Gamedir (void)
{
	static char	home[MAX_PATH_TEXT];

	snprintf (home, sizeof (home), "%s/home", case_dir);
	return home;
}

static int Imp_FS_FileGamedir (char *name)
{
	return Imp_FS_LoadFile (name, NULL) >= 0 ? 1 : -1;
}

// ---- errors and text ----

static char		error_text[MAX_TEXT];
static int		error_level;

static void Imp_Sys_Error (int level, char *fmt, ...)
{
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (error_text, sizeof (error_text), fmt, ap);
	va_end (ap);
	error_level = level;
	if (level == ERR_DROP && armed)
		longjmp (drop_jump, 1);
	// the program would end: the case's line says so, and no case after it runs (a case that expects this runs alone)
	if (results)
	{
		fprintf (results, "result %s verdict=fatal level=%d msg=\"%s\"\n", case_name, level, error_text);
		fclose (results);
	}
	fprintf (stderr, "Sys_Error (%d): %s\n", level, error_text);
	exit (3);
}

static void Imp_Con_Printf (int level, char *fmt, ...)
{
}

static void Imp_Con_PrintfArea (int area, int level, char *fmt, ...)
{
}

static void Imp_Log_Event (int area, int level, const char *event, const char *fmt, ...)
{
}

static void Imp_Log_Printf (int area, int level, const char *fmt, ...)
{
}

static void Imp_Cmd_AddCommand (char *name, void (*cmd) (void)) { }
static void Imp_Cmd_RemoveCommand (char *name) { }
static int Imp_Cmd_Argc (void) { return 0; }
static char *Imp_Cmd_Argv (int i) { return ""; }
static void Imp_Cmd_ExecuteText (int when, char *text) { }
static int Imp_Com_ServerState (void) { return 0; }
static void Imp_Vid_MenuInit (void) { }
static void Imp_Vid_NewWindow (int width, int height) { vid.width = width; vid.height = height; }

static qboolean Imp_Vid_GetModeInfo (int *width, int *height, int mode)
{
	*width = 640;
	*height = 480;
	return true;
}

// ---- the renderer ----

static void Start (void)
{
	static refimport_t		imports;
	static unsigned char	log_max[64];

	imports.size = sizeof (imports);
	imports.abi = REFEX_ABI;
	imports.refdef_size = sizeof (refdef_t);
	imports.Sys_Error = Imp_Sys_Error;
	imports.Cmd_AddCommand = Imp_Cmd_AddCommand;
	imports.Cmd_RemoveCommand = Imp_Cmd_RemoveCommand;
	imports.Cmd_Argc = Imp_Cmd_Argc;
	imports.Cmd_Argv = Imp_Cmd_Argv;
	imports.Cmd_ExecuteText = Imp_Cmd_ExecuteText;
	imports.Con_Printf = Imp_Con_Printf;
	imports.FS_LoadFile = Imp_FS_LoadFile;
	imports.FS_FreeFile = Imp_FS_FreeFile;
	imports.FS_Gamedir = Imp_FS_Gamedir;
	imports.Cvar_Get = Imp_Cvar_Get;
	imports.Cvar_Set = CvarSet;
	imports.Cvar_SetValue = Imp_Cvar_SetValue;
	imports.Vid_GetModeInfo = Imp_Vid_GetModeInfo;
	imports.Vid_MenuInit = Imp_Vid_MenuInit;
	imports.Vid_NewWindow = Imp_Vid_NewWindow;
	imports.Com_ServerState = Imp_Com_ServerState;
	imports.FS_FileGamedir = Imp_FS_FileGamedir;
	imports.Log_Event = Imp_Log_Event;
	imports.Log_Printf = Imp_Log_Printf;
	imports.log_max = log_max;
	imports.Con_PrintfArea = Imp_Con_PrintfArea;

	CvarSet ("flushmap", "1");
	re.size = sizeof (re);
	if (GetRefAPIEx (&imports, &re) != REFEX_ABI || !re.Init (NULL, NULL))
	{
		fprintf (stderr, "the renderer did not start\n");
		exit (2);
	}
}

// ---- the loaders ----

// text for a result line: the message with the quotes and the line ends made harmless
static void Quote (char *out, size_t size, const char *text)
{
	size_t	n = 0;

	for (; *text && n + 2 < size; text++)
		out[n++] = (*text == '"' || *text == '\\' || *text == '\n' || *text == '\r') ? ' ' : *text;
	out[n] = 0;
}

static void PrintList (const char *key, int count, int (*value) (int, char *, size_t))
{
	char	item[64];
	int		i;

	fprintf (results, " %s=", key);
	for (i = 0; i < count; i++)
	{
		value (i, item, sizeof (item));
		fprintf (results, "%s%s", i ? "," : "", item);
	}
	if (!count)
		fprintf (results, "-");
}

static const model_t	*world;

static int Item_Samples (int i, char *out, size_t size)
{
	const msurface_t	*s = &world->surfaces[i];

	if (s->samples)
		snprintf (out, size, "%d", (int)(s->samples - world->lightdata));
	else
		snprintf (out, size, "-");
	return 0;
}

static int Item_Frames (int i, char *out, size_t size)
{
	snprintf (out, size, "%d", world->texinfo[i].numframes);
	return 0;
}

static int Item_TextureMins (int i, char *out, size_t size)
{
	snprintf (out, size, "%d:%d", world->surfaces[i].texturemins[0], world->surfaces[i].texturemins[1]);
	return 0;
}

static int Item_Extents (int i, char *out, size_t size)
{
	snprintf (out, size, "%d:%d", world->surfaces[i].extents[0], world->surfaces[i].extents[1]);
	return 0;
}

// the map: loaded as the client loads it (BeginRegistration, RegisterModel of the world), then the world's counts
static void Map_Load (const char *file)
{
	char	name[MAX_QPATH], *dot;

	snprintf (name, sizeof (name), "%s", file + strlen ("maps/"));
	dot = strrchr (name, '.');
	if (dot)
		*dot = 0;
	re.BeginRegistration (name);
	re.RegisterModel ((char *)file);
}

static void Map_Report (void)
{
	world = r_worldmodel;
	fprintf (results, " numvertexes=%d numedges=%d numsurfedges=%d numplanes=%d numtexinfo=%d numsurfaces=%d",
		world->numvertexes, world->numedges, world->numsurfedges, world->numplanes, world->numtexinfo,
		world->numsurfaces);
	fprintf (results, " nummarksurfaces=%d numnodes=%d numsubmodels=%d lightsize=%d vissize=%d numclusters=%d",
		world->nummarksurfaces, world->numnodes, world->numsubmodels, world->lightsize, world->vissize,
		world->vis ? world->vis->numclusters : 0);
	PrintList ("samples", world->numsurfaces, Item_Samples);
	PrintList ("texturemins", world->numsurfaces, Item_TextureMins);
	PrintList ("extents", world->numsurfaces, Item_Extents);
	PrintList ("numframes", world->numtexinfo, Item_Frames);
}

// the load and EndRegistration may refuse the file; the result line is written when neither did
static void Run_Map (const char *file)
{
	Map_Load (file);
	re.EndRegistration ();
	fprintf (results, "result %s verdict=ok", case_name);
	Map_Report ();
}

// ---- the cases ----

static void Run_Case (const char *name, const char *loader, const char *file)
{
	snprintf (case_name, sizeof (case_name), "%s", name);
	snprintf (case_file, sizeof (case_file), "%s", file);
	error_text[0] = 0;
	if (setjmp (drop_jump))
	{
		char	quoted[MAX_TEXT];

		armed = false;
		Quote (quoted, sizeof (quoted), error_text);
		fprintf (results, "result %s verdict=drop level=%d msg=\"%s\"\n", name, error_level, quoted);
		return;
	}
	armed = true;
	if (!strcmp (loader, "map"))
		Run_Map (file);
	else
	{
		fprintf (stderr, "case %s: no loader %s\n", name, loader);
		exit (2);
	}
	armed = false;
	fprintf (results, "\n");
}

// "key=value" of a manifest line: the value, in a static buffer; NULL when the line has no such key
static const char *Field (const char *line, const char *key)
{
	static char	value[MAX_PATH_TEXT];
	size_t		n = strlen (key);
	const char	*p = line;

	while ((p = strstr (p, key)) != NULL)
	{
		if ((p == line || p[-1] == ' ') && p[n] == '=')
		{
			size_t	len = strcspn (p + n + 1, " \r\n");

			snprintf (value, sizeof (value), "%.*s", (int)len, p + n + 1);
			return value;
		}
		p += n;
	}
	return NULL;
}

int main (int argc, char **argv)
{
	const char	*group = NULL, *only = NULL, *out = NULL;
	char		path[MAX_PATH_TEXT], line[2048], name[MAX_CASE_NAME], loader[64], file[MAX_QPATH];
	FILE		*manifest;
	int			i, ran = 0;

	for (i = 1; i < argc - 1; i += 2)
	{
		if (!strcmp (argv[i], "--cases"))
			case_dir = argv[i + 1];
		else if (!strcmp (argv[i], "--group"))
			group = argv[i + 1];
		else if (!strcmp (argv[i], "--only"))
			only = argv[i + 1];
		else if (!strcmp (argv[i], "--out"))
			out = argv[i + 1];
		else
			case_dir = NULL;
	}
	if (!case_dir)
	{
		fprintf (stderr, "usage: kploader --cases DIR [--group NAME] [--only CASE] [--out FILE]\n");
		return 2;
	}
	snprintf (path, sizeof (path), "%s/cases.txt", case_dir);
	manifest = fopen (path, "r");
	if (!manifest)
	{
		fprintf (stderr, "kploader: no %s\n", path);
		return 2;
	}
	if (out)
		snprintf (path, sizeof (path), "%s", out);
	else
		snprintf (path, sizeof (path), "%s/results-ref.txt", case_dir);
	results = fopen (path, "w");
	if (!results)
	{
		fprintf (stderr, "kploader: cannot write %s\n", path);
		fclose (manifest);
		return 2;
	}

	Start ();
	while (fgets (line, sizeof (line), manifest))
	{
		const char	*v;

		if (strncmp (line, "case ", 5) || !(v = Field (line, "side")) || strcmp (v, "ref"))
			continue;
		if (group && (!(v = Field (line, "group")) || strcmp (v, group)))
			continue;
		sscanf (line, "case %127s", name);
		if (only && strcmp (only, name))
			continue;
		snprintf (loader, sizeof (loader), "%s", Field (line, "loader"));
		snprintf (file, sizeof (file), "%s", Field (line, "file"));
		Run_Case (name, loader, file);
		fflush (results);
		ran++;
	}
	fclose (manifest);
	fclose (results);
	printf ("kploader: %d cases\n", ran);
	return 0;
}
