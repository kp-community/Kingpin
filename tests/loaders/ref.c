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
// reads DIR/cases.txt: one line for each case, "case NAME side=ref loader=map|model file=PATH group=NAME" (the file is in
// DIR/game/main), runs those of side ref and writes one line each to FILE (DIR/results-ref.txt):
// "result NAME verdict=ok|drop|fatal key=value ...". Every value is text without spaces (lists are joined with commas,
// a refusal's message is quoted).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#ifdef _WIN32
#include <direct.h>
#define MKDIR(path)		_mkdir (path)
#else
#include <sys/stat.h>
#include <unistd.h>
#define MKDIR(path)		mkdir (path, 0777)
#endif
#include "../../ref_gl/gl_local.h"
#include "../../ref_gl/gl_rmodel.h"
#include "../../ref_gl/gl_bspx.h"
#include "../../qcommon/fmt_image.h"
#include "../../client/snd_codec.h"
#include "sidecar.h"
#include "gltf.h"
#include "manifest.h"

int GetRefAPIEx (const refimport_t *imports, refexport_t *exports);		// gl_rmain.c
void Null_FailTextures (int after);												// refgl.c
void Null_FailBuffers (int after);												// refgl.c
void LoadTGA (char *name, byte **pic, int *width, int *height);			// gl_image.c, whose header declares only LoadPCX
image_t *GL_LoadWal (char *name);

#define MAX_CASE_NAME	128
#define MAX_TEXT		1024
#define MAX_PATH_TEXT	1024
#define MAX_CASE_FILE	160		// a case file's path, below main

// ---- the case being run ----

static const char	*case_dir;				// --cases
static char			case_home[4096 + 8];	// its home folder
static char			case_file[MAX_CASE_FILE];	// the file the case is about: read in a block of exactly its size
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

// the pictures the renderer asked for in this case, each once, in the order asked: for a map the walls' ("textures/NAME.tga"),
// for a model or sprite its skins (a name ending .tga or .pcx, not in the hires overlay)
#define MAX_ASKED	1024
#define ASKED_LEN	96		// a skin name is up to 64 bytes
static char	asked[MAX_ASKED][ASKED_LEN];
static int	num_asked;
static int	asked_skins;	// 1 for a model or sprite

static void NoteAsked (const char *name)
{
	size_t	len = strlen (name);
	int		i;

	if (len < 4 || len >= ASKED_LEN)
		return;
	if (asked_skins)
	{
		if (!strncmp (name, "hires/", 6) || !strcmp (name, case_file)
			|| (strcmp (name + len - 4, ".tga") && strcmp (name + len - 4, ".pcx")))
			return;
	}
	else if (strncmp (name, "textures/", 9) || len >= MAX_QPATH || strcmp (name + len - 4, ".tga"))
		return;
	for (i = 0; i < num_asked; i++)
		if (!strcmp (asked[i], name))
			return;
	if (num_asked == MAX_ASKED)
	{
		fprintf (stderr, "case %s: more than %d pictures asked for\n", case_name, MAX_ASKED);
		exit (2);
	}
	snprintf (asked[num_asked++], ASKED_LEN, "%s", name);
}

// the file in DIR/game/main: in a block of its size and a zero byte after it, or, for the case's own file, in a block
// of exactly its size (a read past the end is then a finding of the sanitizers)
static int Imp_FS_LoadFile (char *name, void **buf)
{
	char	path[MAX_PATH_TEXT];
	FILE	*f;
	long	len;
	byte	*data;
	size_t	room;

	NoteAsked (name);
	snprintf (path, sizeof (path), "%s/game/main/%s", case_dir, name);
	f = fopen (path, "rb");
	if (!f)
	{
		// the game's file system matches names without regard to case, and the case files are written in lower case
		char	*p = path + strlen (case_dir);
		int		changed = 0;

		for (; *p; p++)
			if (*p >= 'A' && *p <= 'Z')
			{
				*p += 'a' - 'A';
				changed = 1;
			}
		f = changed ? fopen (path, "rb") : NULL;
	}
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

// what the renderer printed (at the default level, not the developer's lines) since the case began
static char	console[MAX_TEXT];

static void Console_Add (int level, const char *fmt, va_list ap)
{
	size_t	n = strlen (console);

	if (level == PRINT_ALL && n + 1 < sizeof (console))
		vsnprintf (console + n, sizeof (console) - n, fmt, ap);
}

static void Imp_Con_Printf (int level, char *fmt, ...)
{
	va_list	ap;

	va_start (ap, fmt);
	Console_Add (level, fmt, ap);
	va_end (ap);
}

static void Imp_Con_PrintfArea (int area, int level, char *fmt, ...)
{
	va_list	ap;

	va_start (ap, fmt);
	Console_Add (level, fmt, ap);
	va_end (ap);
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
	CvarSet ("r_async", "0");		// images load at once, not on the loader thread r_async starts (as in the renderer tests)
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

static int Item_Styles (int i, char *out, size_t size)
{
	const byte	*st = world->surfaces[i].styles;

	snprintf (out, size, "%d:%d:%d:%d", st[0], st[1], st[2], st[3]);
	return 0;
}

static int Item_FacePlane (int i, char *out, size_t size)
{
	const msurface_t	*s = &world->surfaces[i];

	snprintf (out, size, "%d%s", (int)(s->plane - world->planes), (s->flags & SURF_PLANEBACK) ? "b" : "");
	return 0;
}

static int Item_TexFlags (int i, char *out, size_t size)
{
	snprintf (out, size, "%x", (unsigned)world->texinfo[i].flags);
	return 0;
}

static int Item_Material (int i, char *out, size_t size)
{
	const rm_wmat_t		*m = world->texinfo[i].wmat;
	static const char	*mode[] = { "opaque", "mask", "blend" };

	snprintf (out, size, "%d/%s/%.3f/%.2f/%d/%.0f", m->spec, (m->alpha >= 0 && m->alpha <= 2) ? mode[m->alpha] : "?",
		m->alpha_value, m->refl_strength, m->refl_fake, m->flow);
	return 0;
}

static int Item_Asked (int i, char *out, size_t size)
{
	snprintf (out, size, "%.*s", (int)size - 1, asked[i]);		// a wall's name is under MAX_QPATH
	return 0;
}

static int Item_Plane (int i, char *out, size_t size)
{
	const cplane_t	*p = &world->planes[i];
	unsigned		bits[4];
	int				j;

	for (j = 0; j < 3; j++)
		memcpy (&bits[j], &p->normal[j], sizeof (bits[j]));
	memcpy (&bits[3], &p->dist, sizeof (bits[3]));
	snprintf (out, size, "%08x:%08x:%08x:%08x:%d:%d", bits[0], bits[1], bits[2], bits[3], p->type, p->signbits);
	return 0;
}

static int Item_LeafCluster (int i, char *out, size_t size)
{
	snprintf (out, size, "%d", world->leafs[i].cluster);
	return 0;
}

static int Item_LeafArea (int i, char *out, size_t size)
{
	snprintf (out, size, "%d", world->leafs[i].area);
	return 0;
}

static int Item_LeafFaces (int i, char *out, size_t size)
{
	const mleaf_t	*l = &world->leafs[i];

	snprintf (out, size, "%d:%d", (int)(l->firstmarksurface - world->marksurfaces), l->nummarksurfaces);
	return 0;
}

static int Item_NodePlane (int i, char *out, size_t size)
{
	snprintf (out, size, "%d", (int)(world->nodes[i].plane - world->planes));
	return 0;
}

static int Item_NodeFaces (int i, char *out, size_t size)
{
	snprintf (out, size, "%d:%d", world->nodes[i].firstsurface, world->nodes[i].numsurfaces);
	return 0;
}

static int Item_Model (int i, char *out, size_t size)
{
	const mmodel_t	*m = &world->submodels[i];

	snprintf (out, size, "%d:%d:%d", m->headnode, m->firstface, m->numfaces);
	return 0;
}

static int Item_MarkSurface (int i, char *out, size_t size)
{
	snprintf (out, size, "%d", (int)(world->marksurfaces[i] - world->surfaces));
	return 0;
}

static int Item_VisOfs (int i, char *out, size_t size)
{
	snprintf (out, size, "%d:%d", world->vis->bitofs[i][0], world->vis->bitofs[i][1]);
	return 0;
}

/*
The parents' oracle: Mod_SetParent's walk as a recursion, kept here as the reference for the loader's own walk. Every
node's and leaf's parent the loader set is the one the recursion gives (a leaf that two nodes hold: the last of them in
the walk's order); the first that is not ends the program, so that every case after it fails. A tree deeper than
ORACLE_DEPTH is left out: the recursion would need more of the program's stack than it has.
*/
#define ORACLE_DEPTH	4096

static int Oracle_Slot (const model_t *m, const mnode_t *node)
{
	return node->contents == -1 ? (int)(node - m->nodes) : m->numnodes + (int)((const mleaf_t *)node - m->leafs);
}

static void Oracle_SetParent (const model_t *m, mnode_t *node, mnode_t *parent, mnode_t **want)
{
	want[Oracle_Slot (m, node)] = parent;
	if (node->contents != -1)
		return;
	Oracle_SetParent (m, node->children[0], node, want);
	Oracle_SetParent (m, node->children[1], node, want);
}

static void Oracle_CheckParents (const model_t *m)
{
	mnode_t		**want;
	int			i, slots = m->numnodes + m->numleafs;

	if (m->nodedepth > ORACLE_DEPTH)
	{
		fprintf (results, " parents=-");
		return;
	}
	want = calloc (slots, sizeof (*want));
	if (!want)
	{
		fprintf (stderr, "kploader: no memory for the parents' oracle\n");
		exit (2);
	}
	Oracle_SetParent (m, m->nodes, NULL, want);
	for (i = 0; i < slots; i++)
	{
		const mnode_t	*got = i < m->numnodes ? m->nodes[i].parent : m->leafs[i - m->numnodes].parent;

		if (got == want[i])
			continue;
		fprintf (results, "\n");		// the case's line ends here; the fatal error's own line follows
		Imp_Sys_Error (ERR_FATAL, "the parent of %s %d is not the one the recursive walk gives", i < m->numnodes ? "node" : "leaf",
				i < m->numnodes ? i : i - m->numnodes);
	}
	free (want);
	fprintf (results, " parents=ok");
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

// the light grid the map keeps: its node, leaf and point counts and what its root is (o: an occluded block, l: a leaf,
// n: a node); "-" for none
static void Map_LightGrid (void)
{
	const lightgrid_t	*g = world->lightgrid;

	if (!g)
	{
		fprintf (results, " lightgrid=-");
		return;
	}
	fprintf (results, " lightgrid=%d:%d:%d:%c", g->numnodes, g->numleafs, g->numpoints,
		(g->root & LGRID_OCCLUDED) ? 'o' : (g->root & LGRID_LEAF) ? 'l' : 'n');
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
	fprintf (results, " numleafs=%d nodedepth=%d", world->numleafs, world->nodedepth);
	Oracle_CheckParents (world);
	PrintList ("samples", world->numsurfaces, Item_Samples);
	PrintList ("texturemins", world->numsurfaces, Item_TextureMins);
	PrintList ("extents", world->numsurfaces, Item_Extents);
	PrintList ("styles", world->numsurfaces, Item_Styles);
	PrintList ("faceplanes", world->numsurfaces, Item_FacePlane);
	PrintList ("numframes", world->numtexinfo, Item_Frames);
	PrintList ("texflags", world->numtexinfo, Item_TexFlags);
	PrintList ("mat", world->numtexinfo, Item_Material);
	PrintList ("textures", num_asked, Item_Asked);
	PrintList ("planes", world->numplanes, Item_Plane);
	PrintList ("leafclusters", world->numleafs, Item_LeafCluster);
	PrintList ("leafareas", world->numleafs, Item_LeafArea);
	PrintList ("leaffaces", world->numleafs, Item_LeafFaces);
	PrintList ("nodeplanes", world->numnodes, Item_NodePlane);
	PrintList ("nodefaces", world->numnodes, Item_NodeFaces);
	PrintList ("models", world->numsubmodels, Item_Model);
	PrintList ("marksurfaces", world->nummarksurfaces, Item_MarkSurface);
	PrintList ("visofs", world->vis ? world->vis->numclusters : 0, Item_VisOfs);
	Map_LightGrid ();
}

// ---- models and sprites ----

// a name as a result line holds it: letters, digits and _ . / - as they are, every other byte as %XX; "%" for no name
static void PrintName (const char *name, size_t max)
{
	size_t	i;

	if (!name[0])
	{
		fprintf (results, "%%");
		return;
	}
	for (i = 0; i < max && name[i]; i++)
	{
		unsigned char	c = (unsigned char)name[i];

		if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || strchr ("_./-", c))
			fputc (c, results);
		else
			fprintf (results, "%%%02x", c);
	}
}

static const rmodel_t	*rmod;
static const dsprite_t	*sprite;

static void PrintNames (const char *key, int count, const char *(*name) (int, size_t *))
{
	int		i;

	fprintf (results, " %s=", key);
	for (i = 0; i < count; i++)
	{
		size_t		max;
		const char	*n = name (i, &max);

		if (i)
			fputc (',', results);
		PrintName (n, max);
	}
	if (!count)
		fprintf (results, "-");
}

static const char *Name_Skin (int i, size_t *max)
{
	*max = MAX_SKINNAME;
	return rmod->skinnames[i];
}

static const char *Name_Frame (int i, size_t *max)
{
	*max = sizeof (rmod->frames[i].name);
	return rmod->frames[i].name;
}

static const char *Name_Asked (int i, size_t *max)
{
	*max = ASKED_LEN;
	return asked[i];
}

static int Item_Vert (int i, char *out, size_t size)
{
	const rm_vert_t	*v = &rmod->verts[i];
	unsigned		s, t;

	memcpy (&s, &v->st[0], sizeof (s));
	memcpy (&t, &v->st[1], sizeof (t));
	snprintf (out, size, "%d:%08x:%08x", v->posevert, s, t);
	return 0;
}

static int Item_Index (int i, char *out, size_t size)
{
	snprintf (out, size, "%d", rmod->indexes[i]);
	return 0;
}

static int Item_Mesh (int i, char *out, size_t size)
{
	snprintf (out, size, "%d:%d:%d", rmod->meshes[i].object, rmod->meshes[i].first_index, rmod->meshes[i].num_indexes);
	return 0;
}

static int Item_Emitter (int i, char *out, size_t size)
{
	const rm_emitter_t	*e = &rmod->emitters[i];

	snprintf (out, size, "%d:%d:%d:%d", e->entry, e->kind, e->src_vertex, e->define);
	return 0;
}

static int Item_VertInfo (int i, char *out, size_t size)
{
	snprintf (out, size, "%u", rmod->vertinfo[i]);
	return 0;
}

// the first frame's positions where an HD file's fractions are in them: three numbers a vertex, for the first vertices
static void PrintFractions (void)
{
	int		v;

	fprintf (results, " hdpos=");
	if (!rmod->fpos || rmod->dewobbled)
	{
		fprintf (results, "-");
		return;
	}
	for (v = 0; v < rmod->num_poseverts && v < 8; v++)
		fprintf (results, "%s%.8f:%.8f:%.8f", v ? "," : "", rmod->fpos[v * 3], rmod->fpos[v * 3 + 1], rmod->fpos[v * 3 + 2]);
}

static void Alias_Report (const model_t *m)
{
	const rm_report_t	*rep;

	rmod = m->rm;
	rep = &rmod->report;
	fprintf (results, " kind=%s numframes=%d numposeverts=%d numtris=%d numobjects=%d",
		rmod->source == RM_SRC_MDX ? "mdx" : "md2", rmod->num_frames, rmod->num_poseverts, rmod->num_tris,
		rmod->num_objects);
	fprintf (results, " numverts=%d numindexes=%d nummeshes=%d droppedgroups=%d", rmod->num_verts, rmod->num_indexes,
		rmod->num_meshes, rep->dropped_groups);
	fprintf (results, " numemitterdefs=%d numemitters=%d droppedemitters=%d notes=%x", rmod->num_emitterdefs,
		rmod->num_emitters, rep->dropped_emitters, (unsigned)rep->notes);
	PrintNames ("framenames", rmod->num_frames, Name_Frame);
	PrintNames ("skinnames", rmod->num_skinnames, Name_Skin);
	PrintNames ("asked", num_asked, Name_Asked);
	PrintList ("verts", rmod->num_verts, Item_Vert);
	PrintList ("indexes", rmod->num_indexes, Item_Index);
	PrintList ("meshes", rmod->num_meshes, Item_Mesh);
	PrintList ("emitters", rmod->num_emitters, Item_Emitter);
	PrintList ("vertinfo", rmod->vertinfo ? rmod->num_poseverts : 0, Item_VertInfo);
	PrintFractions ();
}

static void Sprite_Report (const model_t *m)
{
	int		i;

	sprite = (const dsprite_t *)m->extradata;
	fprintf (results, " kind=sp2 numframes=%d frames=", sprite->numframes);
	for (i = 0; i < sprite->numframes; i++)
	{
		const dsprframe_t	*f = &sprite->frames[i];

		fprintf (results, "%s%d:%d:%d:%d:", i ? "," : "", f->width, f->height, f->origin_x, f->origin_y);
		PrintName (f->name, MAX_SKINNAME);
	}
	if (!sprite->numframes)
		fprintf (results, "-");
	PrintNames ("asked", num_asked, Name_Asked);
}

// the model registered as the client registers one (R_RegisterModel); the models of the case before are freed first
static void Run_Model (const char *file)
{
	const model_t	*m;

	Mod_FreeAll ();
	m = (const model_t *)re.RegisterModel ((char *)file);
	if (!m)
	{
		fprintf (results, "result %s verdict=none msg=\"no model\"", case_name);
		return;
	}
	fprintf (results, "result %s verdict=ok", case_name);
	if (m->type == mod_sprite)
		Sprite_Report (m);
	else if (m->type == mod_alias)
		Alias_Report (m);
	else
		fprintf (results, " kind=other");
	fprintf (results, " console=");
	PrintName (console, sizeof (console));
}

// the load and EndRegistration may refuse the file; the result line is written when neither did
static void Run_Map (const char *file)
{
	Map_Load (file);
	re.EndRegistration ();
	fprintf (results, "result %s verdict=ok", case_name);
	Map_Report ();
}

// ---- a frame of a map ----

#define DRAW_MODELS		8		// the inline models a frame draws, at most

// the renderer started again, as vid_restart starts it: what it reads only when it starts (gl_ext_multitexture) takes
// the variables' values now
static void Restart (void)
{
	re.Shutdown ();
	if (!re.Init (NULL, NULL))
	{
		fprintf (stderr, "the renderer did not start again\n");
		exit (2);
	}
}

// the map loaded on a renderer started with the case's variables, then one frame from above its floor (z = 0), looking
// down, with its inline models at the origin, every light style at full and no dynamic light; the result line is
// written when nothing refused it (EndCase starts the renderer again after it)
static void Run_Draw (const char *file)
{
	static lightstyle_t	styles[MAX_LIGHTSTYLES];
	static entity_t		ents[DRAW_MODELS];
	static refdef_t		fd;
	char				name[16];
	int					i, num;

	Restart ();
	Map_Load (file);
	re.SetSky ("gen");		// as the client names the map's sky; the harness has no sky pictures, so they are the renderer's own
	for (num = 0; num + 1 < r_worldmodel->numsubmodels && num < DRAW_MODELS; num++)
	{
		snprintf (name, sizeof (name), "*%d", num + 1);
		memset (&ents[num], 0, sizeof (ents[num]));
		ents[num].model = re.RegisterModel (name);
	}
	re.EndRegistration ();

	for (i = 0; i < MAX_LIGHTSTYLES; i++)
		styles[i].rgb[0] = styles[i].rgb[1] = styles[i].rgb[2] = styles[i].white = 1.0f;
	memset (&fd, 0, sizeof (fd));
	fd.width = 640;
	fd.height = 480;
	fd.fov_x = 90.0f;
	fd.fov_y = 73.74f;
	VectorSet (fd.vieworg, 32.0f, 32.0f, 64.0f);
	fd.viewangles[PITCH] = 90.0f;
	fd.lightstyles = styles;
	fd.num_entities = num;
	fd.entities = ents;
	re.BeginFrame (0.0f);
	re.RenderFrame (&fd);
	re.EndFrame ();
	fprintf (results, "result %s verdict=ok", case_name);
	Oracle_CheckParents (r_worldmodel);
}

// ---- images ----

static const char	*case_itype = "";		// the image type a case asks for (itype=)

// FNV-1a over bytes: the pixels of a decoded picture as one number
static unsigned long long Hash (const byte *data, size_t size)
{
	unsigned long long	h = 14695981039346656037ULL;
	size_t				i;

	for (i = 0; i < size; i++)
		h = (h ^ data[i]) * 1099511628211ULL;
	return h;
}

// the console text of the case as a message: line ends and quotes made harmless, no trailing space
static void PrintConsole (const char *verdict)
{
	char	quoted[MAX_TEXT];
	size_t	n;

	Quote (quoted, sizeof (quoted), console);
	n = strlen (quoted);
	while (n && quoted[n - 1] == ' ')
		quoted[--n] = 0;
	fprintf (results, "result %s verdict=%s msg=\"%s\"", case_name, verdict, quoted);
}

static imagetype_t ImageType (void)
{
	static const char *const	names[] = { "skin", "", "wall", "pic", "sky", "", "sprite" };
	int							i;

	for (i = 0; i < 7; i++)
		if (names[i][0] && !strcmp (names[i], case_itype))
			return (imagetype_t)i;
	fprintf (stderr, "case %s: no image type %s\n", case_name, case_itype);
	exit (2);
}

static void Run_Pcx (const char *file)
{
	byte	*pic, *palette;
	int		w = 0, h = 0;

	LoadPCX ((char *)file, &pic, &palette, &w, &h);
	if (!pic)
	{
		PrintConsole ("none");
		return;
	}
	fprintf (results, "result %s verdict=ok width=%d height=%d pixels=%016llx palette=%016llx", case_name, w, h,
		Hash (pic, (size_t)w * h), Hash (palette, 768));
	free (pic);
	free (palette);
}

// where LoadTGA removes a player skin part that ended early: in the home folder of the case only (on Windows, which has
// no home folder, the path is relative and the program runs in that folder; elsewhere HOME is that folder)
static void SkinPartPath (const char *name, char *out, size_t size)
{
	if (!strncmp (name, "players", 7))
	{
#ifdef _WIN32
		snprintf (out, size, "main/%s", name);
#else
		snprintf (out, size, "%s/home/.kingpin/main/%s", case_dir, name);
#endif
	}
	else
		snprintf (out, size, "%s/home/%s", case_dir, name);
}

static void MakeDirs (char *path)
{
	char	*p;

	for (p = path + 1; *p; p++)
		if (*p == '/')
		{
			*p = 0;
			MKDIR (path);
			*p = '/';
		}
}

// puts a file where the removal will look for it; 0 when it cannot be written
static int PlantSkinPart (const char *path)
{
	char	copy[MAX_PATH_TEXT];
	FILE	*f;

	snprintf (copy, sizeof (copy), "%s", path);
	MakeDirs (copy);
	f = fopen (path, "wb");
	if (!f)
		return 0;
	fputs ("x", f);
	fclose (f);
	return 1;
}

static void Run_Tga (const char *file)
{
	byte	*pic = NULL;
	int		w = 0, h = 0, skinpart = strstr (file, "legs_") || strstr (file, "body_") || strstr (file, "head_");
	char	removal[MAX_PATH_TEXT];
	FILE	*f;

	removal[0] = 0;
	if (skinpart)
	{
		SkinPartPath (file, removal, sizeof (removal));
		if (!PlantSkinPart (removal))
		{
			fprintf (stderr, "case %s: cannot write %s\n", case_name, removal);
			exit (2);
		}
	}
	LoadTGA ((char *)file, &pic, &w, &h);
	if (pic)
		fprintf (results, "result %s verdict=ok width=%d height=%d pixels=%016llx", case_name, w, h,
			Hash (pic, (size_t)w * h * 4));
	else
		PrintConsole ("none");
	if (removal[0])
	{
		f = fopen (removal, "rb");
		fprintf (results, " removed=%d", f ? 0 : 1);
		if (f)
		{
			fclose (f);
			remove (removal);
		}
	}
	free (pic);
}

static void Image_Report (const image_t *image)
{
	fprintf (results, " width=%d height=%d upload=%dx%d alpha=%d type=%d", image->width, image->height,
		image->upload_width, image->upload_height, image->has_alpha ? 1 : 0, (int)image->type);
}

static void Run_Wal (const char *file)
{
	image_t	*image = GL_LoadWal ((char *)file);

	if (image == r_notexture)
	{
		PrintConsole ("none");
		return;
	}
	fprintf (results, "result %s verdict=ok", case_name);
	Image_Report (image);
}

// GL_FindImage as the registration calls it: the type a case names; the images of the case before are freed first
static void Run_Find (const char *file)
{
	char	name[MAX_CASE_FILE];
	image_t	*image;

	registration_sequence++;
	GL_FreeUnusedImages ();
	snprintf (name, sizeof (name), "%s", file);
	image = GL_FindImage (name, ImageType ());
	if (!image)
	{
		PrintConsole ("none");
		return;
	}
	fprintf (results, "result %s verdict=ok", case_name);
	Image_Report (image);
}

// the PNG and JPEG decoder on the file: the pixels, or the reason it gives
// the sound file readers (codec.c) on the case's file
void Codec_Wav (FILE *out, const char *name, const unsigned char *data, int len);
void Codec_Ogg (FILE *out, const char *name, const unsigned char *data, int len);

static void Run_Sound (const char *file, int ogg)
{
	byte	*buf;
	int		len = Imp_FS_LoadFile ((char *)file, (void **)&buf);

	if (ogg)
		Codec_Ogg (results, case_name, buf, len);
	else
		Codec_Wav (results, case_name, buf, len);
	Imp_FS_FreeFile (buf);
}

// ---- this project's own text files (sidecar.c) ----

int Side_LoadFile (const char *name, void **buf)
{
	return Imp_FS_LoadFile ((char *)name, buf);
}

void Side_FreeFile (void *buf)
{
	Imp_FS_FreeFile (buf);
}

int Side_FileExists (const char *name)
{
	return Imp_FS_FileGamedir ((char *)name) >= 0;
}

// what SS_CheckFiles asks of a layer file: the file's length and rate from the whole-file check of the sound loader
int Side_SoundInfo (const char *name, ss_file_t *info)
{
	char			path[MAX_QPATH + 8];
	byte			*data;
	int				len;
	snd_wavinfo_t	w;
	size_t			n;

	memset (info, 0, sizeof (*info));
	info->loopstart = -1;
	snprintf (path, sizeof (path), "sound/%s", name);
	len = Imp_FS_LoadFile (path, (void **)&data);
	if (len < 0 && (n = strlen (path)) > 4 && !strcmp (path + n - 4, ".wav"))
	{
		strcpy (path + n - 4, ".ogg");
		len = Imp_FS_LoadFile (path, (void **)&data);
	}
	if (len < 0)
		return 0;
	info->found = 1;
	if (!strcmp (path + strlen (path) - 4, ".ogg"))
	{
		info->frames = info->rate = info->channels = 1;
		Imp_FS_FreeFile (data);
		return 1;
	}
	info->refused = SND_WavInfo (data, len, &w);
	if (!info->refused)
	{
		info->frames = w.frames;
		info->rate = w.rate;
		info->channels = w.channels;
		info->loopstart = w.loopstart;
	}
	else
	{
		static char	why[256];

		snprintf (why, sizeof (why), "%s", info->refused);
		info->refused = why;
	}
	Imp_FS_FreeFile (data);
	return 1;
}

// the case's arguments (args=name:value,...: values as %XX where a byte is not a letter, a digit or one of _ . / -)
static const char	*case_args = "";

static int Arg (const char *name, char *value, size_t size)
{
	const char	*p = case_args;
	size_t		n = strlen (name);

	while (*p)
	{
		size_t	len = strcspn (p, ",");

		if (len > n && !strncmp (p, name, n) && p[n] == ':')
		{
			size_t	i, o = 0;

			for (i = n + 1; i < len && o + 1 < size; i++)
			{
				unsigned	c;

				if (p[i] == '%' && i + 2 < len + 1 && sscanf (p + i + 1, "%2x", &c) == 1)
				{
					value[o++] = (char)c;
					i += 2;
				}
				else
					value[o++] = p[i];
			}
			value[o] = 0;
			return 1;
		}
		p += len + (p[len] ? 1 : 0);
	}
	value[0] = 0;
	return 0;
}

static int ArgInt (const char *name, int fallback)
{
	char	v[64];

	return Arg (name, v, sizeof (v)) ? atoi (v) : fallback;
}

// the file as the real loaders hold it: a text with a NUL after it (the .props and .frames parsers read to the NUL)
static char *TextOf (const char *file, int *len)
{
	byte	*buf;
	char	*text;

	*len = Imp_FS_LoadFile ((char *)file, (void **)&buf);
	if (*len < 0 || *len > 0x1000000)
	{
		fprintf (stderr, "case %s: cannot read %s\n", case_name, file);
		exit (2);
	}
	text = malloc ((size_t)*len + 1);
	memcpy (text, buf, *len);
	text[*len] = 0;
	Imp_FS_FreeFile (buf);
	return text;
}

static void Run_Sidecar (const char *loader, const char *file)
{
	byte	*buf;
	int		len;
	char	*text, self[MAX_QPATH];

	if (!strcmp (loader, "props"))
	{
		text = TextOf (file, &len);
		Side_Props (results, case_name, text, ArgInt ("kind", 0));
		free (text);
	}
	else if (!strcmp (loader, "frames"))
	{
		char	names[2048], *frame_names = NULL;
		int		frames = ArgInt ("frames", 0);

		if (Arg ("names", names, sizeof (names)))
		{
			char	*p = names;
			int		i;

			frame_names = calloc (frames > 0 ? frames : 1, 16);
			for (i = 0; i < frames && *p; i++)
			{
				size_t	n = strcspn (p, "|");

				memcpy (frame_names + i * 16, p, n > 16 ? 16 : n);
				p += n + (p[n] ? 1 : 0);
			}
		}
		text = TextOf (file, &len);
		Side_Frames (results, case_name, text, frames, frame_names, ArgInt ("use", 0), ArgInt ("files", 1));
		free (text);
		free (frame_names);
	}
	else
	{
		len = Imp_FS_LoadFile ((char *)file, (void **)&buf);
		if (!strcmp (loader, "eject"))
			Side_Eject (results, case_name, buf, len, ArgInt ("files", 0));
		else
		{
			Arg ("self", self, sizeof (self));
			Side_Sset (results, case_name, buf, len, self, ArgInt ("files", 0), ArgInt ("strict", 0));
		}
		Imp_FS_FreeFile (buf);
	}
}

// the glTF replacement loader (gltf.c): the case's file is the .glb or .gltf, the original model is the file beside it
static void Run_Gltf (const char *loader, const char *file)
{
	byte	*buf, *orig;
	int		len, olen;
	char	path[MAX_CASE_FILE], ext[16], *dot, *text;

	if (!strcmp (loader, "gltforigin"))
	{
		len = Imp_FS_LoadFile ((char *)file, (void **)&buf);
		if (len < 0)
		{
			fprintf (stderr, "case %s: cannot read %s\n", case_name, file);
			exit (2);
		}
		Gltf_Origin (results, case_name, file, buf, len);
		Imp_FS_FreeFile (buf);
		return;
	}
	if (!strcmp (loader, "gltffn"))
	{
		char	fn[32];

		text = TextOf (file, &len);
		Arg ("fn", fn, sizeof (fn));
		Gltf_Functions (results, case_name, fn, text);
		free (text);
		return;
	}
	if (!Arg ("orig", ext, sizeof (ext)))
		snprintf (ext, sizeof (ext), "md2");
	snprintf (path, sizeof (path), "%s", file);
	dot = strrchr (path, '.');
	snprintf (dot ? dot + 1 : path + strlen (path), sizeof (path) - (size_t)(dot ? dot + 1 - path : 0), "%s", ext);
	len = Imp_FS_LoadFile ((char *)file, (void **)&buf);
	olen = Imp_FS_LoadFile (path, (void **)&orig);
	if (len < 0 || olen < 0)
	{
		fprintf (stderr, "case %s: cannot read %s or %s\n", case_name, file, path);
		exit (2);
	}
	rm_palette_size_override = ArgInt ("palette", 0);		// the joints one palette holds (0: the GPU's)
	Gltf_Case (results, case_name, path, buf, len, orig, olen, ArgInt ("verbose", 1));
	Imp_FS_FreeFile (buf);
	Imp_FS_FreeFile (orig);
}

static void Run_Decode (const char *file)
{
	byte		*buf, *pixels;
	int			len = Imp_FS_LoadFile ((char *)file, (void **)&buf), w = 0, h = 0;
	const char	*reason = NULL;

	pixels = IMG_DecodePNGJPEG (buf, len, &w, &h, &reason);
	if (!pixels)
	{
		snprintf (console, sizeof (console), "%s", reason ? reason : "no reason");
		PrintConsole ("none");
	}
	else
	{
		fprintf (results, "result %s verdict=ok width=%d height=%d pixels=%016llx", case_name, w, h,
			Hash (pixels, (size_t)w * h * 4));
		free (pixels);
	}
	Imp_FS_FreeFile (buf);
}

// ---- the cases ----

// the renderer's variables a case sets ("name:value,name:value"), and the values they had
#define MAX_CASE_CVARS	8
static char	saved_name[MAX_CASE_CVARS][64];
static char	saved_value[MAX_CASE_CVARS][64];
static int	num_saved;

static void SetCaseCvars (const char *list)
{
	char	text[MAX_TEXT], *item, *colon;

	snprintf (text, sizeof (text), "%s", list);
	for (item = strtok (text, ","); item; item = strtok (NULL, ","))
	{
		cvar_t	*c;

		colon = strchr (item, ':');
		if (!colon || num_saved == MAX_CASE_CVARS)
		{
			fprintf (stderr, "case %s: bad cvars %s\n", case_name, list);
			exit (2);
		}
		*colon = 0;
		c = CvarFind (item);
		snprintf (saved_name[num_saved], sizeof (saved_name[0]), "%s", item);
		snprintf (saved_value[num_saved], sizeof (saved_value[0]), "%s", c ? c->string : "0");
		num_saved++;
		CvarSet (item, colon + 1);
	}
}

static void RestoreCaseCvars (void)
{
	while (num_saved > 0)
	{
		num_saved--;
		CvarSet (saved_name[num_saved], saved_value[num_saved]);
	}
}

// the end of a case: the variables back as they were, and after a frame the renderer started again with them
static void EndCase (const char *loader)
{
	armed = false;
	Null_FailTextures (0);
	Null_FailBuffers (0);
	RestoreCaseCvars ();
	if (!strcmp (loader, "draw"))
		Restart ();
}

static void Run_Case (const char *name, const char *loader, const char *file, const char *cvars)
{
	snprintf (case_name, sizeof (case_name), "%s", name);
	snprintf (case_file, sizeof (case_file), "%s", file);
	error_text[0] = 0;
	console[0] = 0;
	num_asked = 0;
	rm_palette_size_override = 0;		// the GPU's palette size, unless the case's "palette" argument sets one
	if (setjmp (drop_jump))
	{
		char	quoted[MAX_TEXT];

		EndCase (loader);
		asked_skins = 0;
		Quote (quoted, sizeof (quoted), error_text);
		fprintf (results, "result %s verdict=drop level=%d msg=\"%s\"\n", name, error_level, quoted);
		return;
	}
	armed = true;
	if (cvars)
		SetCaseCvars (cvars);
	Null_FailTextures (ArgInt ("vram", 0));		// the texture image from which the video memory has run out
	Null_FailBuffers (ArgInt ("vrambuf", 0));	// and the buffer store
	asked_skins = !strcmp (loader, "model");
	if (!strcmp (loader, "map"))
		Run_Map (file);
	else if (!strcmp (loader, "draw"))
		Run_Draw (file);
	else if (!strcmp (loader, "model"))
		Run_Model (file);
	else if (!strcmp (loader, "pcx"))
		Run_Pcx (file);
	else if (!strcmp (loader, "tga"))
		Run_Tga (file);
	else if (!strcmp (loader, "wal"))
		Run_Wal (file);
	else if (!strcmp (loader, "find"))
		Run_Find (file);
	else if (!strcmp (loader, "decode"))
		Run_Decode (file);
	else if (!strcmp (loader, "wav") || !strcmp (loader, "ogg"))
		Run_Sound (file, loader[0] == 'o');
	else if (!strcmp (loader, "gltf") || !strcmp (loader, "gltffn") || !strcmp (loader, "gltforigin"))
		Run_Gltf (loader, file);
	else if (!strcmp (loader, "props") || !strcmp (loader, "frames") || !strcmp (loader, "eject") || !strcmp (loader, "sset"))
		Run_Sidecar (loader, file);
	else
	{
		fprintf (stderr, "case %s: no loader %s\n", name, loader);
		exit (2);
	}
	EndCase (loader);
	fprintf (results, "\n");
}

int main (int argc, char **argv)
{
	const char	*group = NULL, *only = NULL, *out = NULL;
	char		path[MAX_PATH_TEXT], line[2048], name[MAX_CASE_NAME], loader[64], file[MAX_CASE_FILE];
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
	// the case folder in full (a player skin part that ended early is removed from its home folder: HOME there)
	{
		static char	full[4096];		// realpath wants PATH_MAX

#ifdef _WIN32
		char	*c;

		if (!_fullpath (full, case_dir, sizeof (full)))
			return 2;
		for (c = full; *c; c++)
			if (*c == '\\')
				*c = '/';
#else
		if (!realpath (case_dir, full))
			return 2;
#endif
		case_dir = full;
		snprintf (case_home, sizeof (case_home), "%s/home", case_dir);
#ifndef _WIN32
		setenv ("HOME", case_home, 1);
#endif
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

	// a player skin part that ended early is removed from the home folder: on Windows the folder the program runs in
#ifdef _WIN32
	_chdir (case_home);
#endif

	Start ();
	while (fgets (line, sizeof (line), manifest))
	{
		const char	*v;

		if (strncmp (line, "case ", 5) || !(v = Manifest_Field (line, "side")) || strcmp (v, "ref"))
			continue;
		if (group && (!(v = Manifest_Field (line, "group")) || strcmp (v, group)))
			continue;
		sscanf (line, "case %127s", name);
		if (only && strcmp (only, name))
			continue;
		snprintf (loader, sizeof (loader), "%s", Manifest_Field (line, "loader"));
		snprintf (file, sizeof (file), "%s", Manifest_Field (line, "file"));
		case_itype = (v = Manifest_Field (line, "itype")) ? strdup (v) : "";
		case_args = (v = Manifest_Field (line, "args")) ? strdup (v) : "";
		v = Manifest_Field (line, "cvars");
		Run_Case (name, loader, file, v);
		fflush (results);
		ran++;
	}
	fclose (manifest);
	fclose (results);
	printf ("kploader: %d cases\n", ran);
	return 0;
}
