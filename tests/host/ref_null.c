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
// the null renderer: no window and no drawing; each frame's calls are written in the recording's text form and
// hashed by section into the digest. Linked into kphost, and built as a renderer library the engine loads
// (tests/README.md, "The real engine")
#include "../replay/refrec.h"
#include "../../qcommon/qcommon.h"
#include "../../qcommon/sha256.h"
#include "host.h"
#include "nullanim.h"

#define MAX_HANDLES		4096
#define DIGEST_HEX		8

struct model_s
{
	char				name[MAX_QPATH];
	const ranim_def_t	*anim;			// its animation declaration (NullAnim_Read), NULL without
};

struct image_s
{
	char	name[MAX_QPATH];
};

typedef enum { SEC_REFDEF, SEC_ENTS, SEC_DLIGHTS, SEC_PARTICLES, SEC_2D, SEC_ANIMS, SEC_CALLS, NUM_SECTIONS } section_t;

static const char *const	section_names[NUM_SECTIONS] =
{
	"refdef", "ents", "dlights", "particles", "2d", "anims", "calls"
};

static refimport_t		ri;
static struct model_s	models[MAX_HANDLES];
static struct image_s	images[MAX_HANDLES];
static int				num_models, num_images;
static rr_buf_t			sections[NUM_SECTIONS];
static rr_buf_t			ent_text;					// a frame's entities' fields, one after another
static size_t			ent_start[MAX_ENTITIES + 1];	// where each starts in ent_text
static const entity_t	*sorted_ents;				// the entities CompareEntities orders
static FILE				*digest, *trace;
static int				frames, world_frames;
static char				frame_digest[NUM_SECTIONS * (16 + DIGEST_HEX)];	// " <section>=<hex>" for each section
static qboolean			frame_digested;
// MaskRelease's run: the characters matched so far, where the first one's line starts and the last one's ends in the
// 2d section, and the first one's position
static int				release_run, run_x, run_y;
static size_t			run_start, run_end;

static int HandleOf (rr_type_t type, const void *pointer)
{
	if (!pointer)
		return 0;
	if (type == RR_MODEL)
		return (int)((const struct model_s *)pointer - models) + 1;
	return (int)((const struct image_s *)pointer - images) + 1;
}

// the end of a line whose last argument is a name
static void EndName (section_t s, const char *name)
{
	RR_PutString (&sections[s], name);
	RR_Printf (&sections[s], "\n");
}

static void NameLine (section_t s, const char *call, const char *name)
{
	RR_Printf (&sections[s], "%s ", call);
	EndName (s, name);
}

// a line of one structure's fields: "<tag> <index> name=value..."
static void StructLine (section_t s, const char *tag, int index, const rr_field_t *fields, const void *base,
	const char *skip)
{
	RR_Printf (&sections[s], "%s %d", tag, index);
	RR_PutStruct (&sections[s], fields, base, HandleOf, skip);
	RR_Printf (&sections[s], "\n");
}

// the file exists (the renderer registers only what it can load)
static qboolean Exists (char *name)
{
	return ri.FS_LoadFile (name, NULL) != -1;
}

static struct model_s *Model (char *name)
{
	int		i;

	for (i = 0; i < num_models; i++)
		if (!strcmp (models[i].name, name))
			return &models[i];
	if (num_models == MAX_HANDLES || (name[0] != '*' && !Exists (name)))
		return NULL;
	snprintf (models[num_models].name, sizeof(models[0].name), "%s", name);
	models[num_models].anim = name[0] == '*' ? NULL : NullAnim_Read (name);
	return &models[num_models++];
}

static struct image_s *Image (char *name)
{
	int		i;

	for (i = 0; i < num_images; i++)
		if (!strcmp (images[i].name, name))
			return &images[i];
	if (num_images == MAX_HANDLES || !Exists (name))
		return NULL;
	snprintf (images[num_images].name, sizeof(images[0].name), "%s", name);
	return &images[num_images++];
}

// A picture's file and the size in its header, as the renderer finds it: pics/<name>.pcx (or the path after a leading
// slash), else the .tga of the same name. False when there is neither; -1 x -1 when the file is neither a .pcx nor a
// .tga.
static qboolean PicFile (const char *name, char *path, int size, int *w, int *h)
{
	byte		*data;
	int			len, n;
	qboolean	pcx, tga;

	if (name[0] == '/' || name[0] == '\\')
		snprintf (path, size, "%s", name + 1);
	else
		snprintf (path, size, "pics/%s.pcx", name);
	n = (int)strlen (path);
	pcx = n > 4 && !strcmp (path + n - 4, ".pcx");
	tga = n > 4 && !strcmp (path + n - 4, ".tga");
	len = ri.FS_LoadFile (path, (void **)&data);
	if (!data && pcx)
	{
		strcpy (path + n - 4, ".tga");
		pcx = false;
		tga = true;
		len = ri.FS_LoadFile (path, (void **)&data);
	}
	*w = *h = -1;
	if (!data)
		return false;

	if (pcx && len >= 12)
	{
		*w = (data[8] | data[9] << 8) - (data[4] | data[5] << 8) + 1;
		*h = (data[10] | data[11] << 8) - (data[6] | data[7] << 8) + 1;
	}
	else if (tga && len >= 16)
	{
		*w = data[12] | data[13] << 8;
		*h = data[14] | data[15] << 8;
	}
	ri.FS_FreeFile (data);
	return true;
}

// ---- the exports ----

// the file a cvar names in the folder the engine writes its own files to (FS_Gamedir), opened for writing; NULL when
// the cvar is empty
static FILE *OpenOutput (char *cvar)
{
	char	*name = ri.Cvar_Get (cvar, "", 0)->string;
	char	path[MAX_OSPATH + MAX_QPATH];
	FILE	*f;

	if (!name[0])
		return NULL;
	if (snprintf (path, sizeof(path), "%s/%s", ri.FS_Gamedir (), name) >= (int)sizeof(path))
		ri.Sys_Error (ERR_FATAL, "%s: %s is too long", cvar, name);
	f = fopen (path, "w");
	if (!f)
		ri.Sys_Error (ERR_FATAL, "%s: cannot write %s", cvar, path);
	return f;
}

// the screen's width or height from its setting. A value outside lo to hi is reported and the default is used.
static int NullScreenSize (char *cvar, char *fallback, int lo, int hi)
{
	int		v = (int)ri.Cvar_Get (cvar, fallback, 0)->value;

	if (v >= lo && v <= hi)
		return v;
	ri.Con_Printf (PRINT_ALL, "%s %d is not from %d to %d: %s is used\n", cvar, v, lo, hi, fallback);
	return atoi (fallback);
}

// starts the null renderer with a screen of null_width by null_height. The first start also opens the files that
// null_digest and null_trace name (none when empty); they stay open over a renderer restart.
static qboolean Null_Init (void *hinstance, void *wndproc)
{
	static qboolean	opened;

	if (!opened)
	{
		opened = true;
		digest = OpenOutput ("null_digest");
		trace = OpenOutput ("null_trace");
		if (digest)
			fprintf (digest, "refdigest 1\n");
	}
	ri.Vid_NewWindow (NullScreenSize ("null_width", "640", 320, 7680), NullScreenSize ("null_height", "480", 240, 4320));
	return true;
}

static void Null_Shutdown (void)
{
	int		i;

	for (i = 0; i < NUM_SECTIONS; i++)
	{
		free (sections[i].p);
		memset (&sections[i], 0, sizeof(sections[i]));
	}
	free (ent_text.p);
	memset (&ent_text, 0, sizeof(ent_text));
	if (digest)
		fflush (digest);
	if (trace)
		fflush (trace);
}

static void Null_BeginRegistration (char *map)
{
	NameLine (SEC_CALLS, "BeginRegistration", map);
}

static struct model_s *Null_RegisterModel (char *name)
{
	struct model_s	*m = Model (name);

	NameLine (SEC_CALLS, "RegisterModel", name);
	return m;
}

static struct image_s *Null_RegisterSkin (char *name)
{
	struct image_s	*i = Image (name);

	NameLine (SEC_CALLS, "RegisterSkin", name);
	return i;
}

static struct image_s *Null_RegisterPic (char *name)
{
	char	path[MAX_QPATH];
	int		w, h;

	NameLine (SEC_CALLS, "RegisterPic", name);
	return PicFile (name, path, sizeof(path), &w, &h) ? Image (path) : NULL;
}

static void Null_SetSky (char *name)
{
	NameLine (SEC_CALLS, "SetSky", name);
}

// a fog's colour only with its density: a map without fog leaves the colour unset (cl_view.c reads no value into it)
static void Fog (rr_buf_t *b, float density, const float *colour)
{
	RR_Printf (b, " %.9g", density);
	if (density)
		RR_Printf (b, " %.9g,%.9g,%.9g", colour[0], colour[1], colour[2]);
}

static void Null_SetEnvironmentMap (float density, vec3_t fogval, float density2, vec3_t fogval2)
{
	rr_buf_t	*b = &sections[SEC_CALLS];

	RR_Printf (b, "SetEnvironmentMap");
	Fog (b, density, fogval);
	Fog (b, density2, fogval2);
	RR_Printf (b, "\n");
}

static void Null_RegisterModelSkin (struct model_s *model, char *name)
{
	RR_Printf (&sections[SEC_CALLS], "RegisterModelSkin m%d ", HandleOf (RR_MODEL, model));
	EndName (SEC_CALLS, name);
}

static void Null_EndRegistration (void)
{
	RR_Printf (&sections[SEC_CALLS], "EndRegistration\n");
}

static void Null_FreeImages (void)
{
	RR_Printf (&sections[SEC_CALLS], "FreeImages\n");
}

static int CompareEntities (const void *pa, const void *pb)
{
	int				a = *(const int *)pa, b = *(const int *)pb;
	const entity_t	*ea = &sorted_ents[a], *eb = &sorted_ents[b];
	size_t			la = ent_start[a + 1] - ent_start[a], lb = ent_start[b + 1] - ent_start[b];
	int				d;

	d = HandleOf (RR_MODEL, ea->model) - HandleOf (RR_MODEL, eb->model);
	if (!d)
		d = HandleOf (RR_IMAGE, ea->skin) - HandleOf (RR_IMAGE, eb->skin);
	if (!d)
		d = memcmp (ent_text.p + ent_start[a], ent_text.p + ent_start[b], la < lb ? la : lb);
	return d ? d : (la > lb) - (la < lb);
}

// The entities by model, skin and then their text. The engine sorts them by model and skin (entitycmpfnc,
// client/cl_scrn.c), and the C library's qsort leaves the entities it finds equal in an order of its own.
// entity_t.drawn is the renderer's own scratch.
static void Entities (const refdef_t *fd)
{
	int		order[MAX_ENTITIES];
	int		i, n = fd->num_entities;

	if (n > MAX_ENTITIES)
		ri.Sys_Error (ERR_FATAL, "RenderFrame: %d entities", n);
	ent_text.len = 0;
	for (i = 0; i < n; i++)
	{
		ent_start[i] = ent_text.len;
		RR_PutStruct (&ent_text, rr_entity_fields, &fd->entities[i], HandleOf, "drawn");
		order[i] = i;
	}
	ent_start[n] = ent_text.len;
	sorted_ents = fd->entities;
	qsort (order, n, sizeof(order[0]), CompareEntities);
	for (i = 0; i < n; i++)
		RR_Printf (&sections[SEC_ENTS], "ent %d%.*s\n", i, (int)(ent_start[order[i] + 1] - ent_start[order[i]]),
			ent_text.p + ent_start[order[i]]);
}

static const entity_t	*last_entities;		// the last RenderFrame's list and its length
static int				last_num_entities;

const entity_t *Null_SceneEntities (int *count)
{
	*count = last_num_entities;
	return last_entities;
}

static void Null_RenderFrame (refdef_t *fd)
{
	rr_buf_t	*b;
	int			i;

	world_frames++;
	last_entities = fd->entities;
	last_num_entities = fd->num_entities;
	b = &sections[SEC_REFDEF];
	RR_Printf (b, "refdef");
	RR_PutStruct (b, rr_refdef_fields, fd, HandleOf, NULL);
	if (fd->areabits)
	{
		// with the host's areabytes cap the run is areabytes long (0: the original 32), and its length is printed
		int		bytes = RR_AREABITS;

		if (ri.caps & REFEX_HOST_AREABYTES)
		{
			RR_Printf (b, " areabytes=%d", fd->areabytes);
			if (fd->areabytes)
				bytes = fd->areabytes;
		}
		RR_Printf (b, " areabits=");
		for (i = 0; i < bytes; i++)
			RR_Printf (b, "%02x", fd->areabits[i]);
	}
	RR_Printf (b, "\n");
	for (i = 0; fd->lightstyles && i < MAX_LIGHTSTYLES; i++)
		StructLine (SEC_REFDEF, "ls", i, rr_lightstyle_fields, &fd->lightstyles[i], NULL);

	Entities (fd);
	for (i = 0; i < fd->num_dlights; i++)
		StructLine (SEC_DLIGHTS, "dl", i, rr_dlight_fields, &fd->dlights[i], NULL);
	for (i = 0; i < fd->num_flare_dlights; i++)
		StructLine (SEC_DLIGHTS, "fl", i, rr_dlight_fields, &fd->flare_dlights[i], NULL);
	for (i = 0; i < fd->num_lightpaints; i++)
		StructLine (SEC_DLIGHTS, "lp", i, rr_lightpaint_fields, &fd->lightpaints[i], NULL);
	for (i = 0; i < fd->num_particles; i++)
		StructLine (SEC_PARTICLES, "p", i, rr_particle_fields, &fd->particles[i], NULL);
	for (i = 0; i < fd->num_weather_particles; i++)
		StructLine (SEC_PARTICLES, "wp", i, rr_particle_fields, &fd->weather_particles[i], NULL);
	RR_Printf (&sections[SEC_CALLS], "RenderFrame\n");
}

static void Null_ClearDepthBuffer (void)
{
	RR_Printf (&sections[SEC_CALLS], "ClearDepthBuffer\n");
}

static void Null_DrawGetPicSize (int *w, int *h, char *name)
{
	char	path[MAX_QPATH];

	PicFile (name, path, sizeof(path), w, h);
}

static void Null_DrawPic (int x, int y, char *name)
{
	RR_Printf (&sections[SEC_2D], "DrawPic %d %d ", x, y);
	EndName (SEC_2D, name);
}

static void Null_DrawPicAlpha (int x, int y, char *name, float alpha)
{
	RR_Printf (&sections[SEC_2D], "DrawPicAlpha %d %d %.9g ", x, y, alpha);
	EndName (SEC_2D, name);
}

static void Null_DrawStretchPic (int x, int y, int w, int h, char *name)
{
	RR_Printf (&sections[SEC_2D], "DrawStretchPic %d %d %d %d ", x, y, w, h);
	EndName (SEC_2D, name);
}

static void Null_DrawStretchPicAlpha (int x, int y, int w, int h, char *name, float alpha)
{
	RR_Printf (&sections[SEC_2D], "DrawStretchPicAlpha %d %d %d %d %.9g ", x, y, w, h, alpha);
	EndName (SEC_2D, name);
}

// The release the client draws ("v" and KP_RELEASE, a character every 8 pixels: the console's bottom right, the
// menus' bottom left) as one line "release <y>", so the 2d section is the same for every release. Called after each
// character's line, with where that line starts.
static void MaskRelease (int x, int y, int c, size_t start)
{
	static const char	text[] = "v" KP_RELEASE;
	rr_buf_t			*b = &sections[SEC_2D];

	if (release_run && (start != run_end || y != run_y || x != run_x + 8 * release_run || c != text[release_run]))
		release_run = 0;
	if (!release_run)
	{
		if (c != text[0])
			return;
		run_start = start;
		run_x = x;
		run_y = y;
	}
	run_end = b->len;
	if (++release_run < (int)sizeof (text) - 1)
		return;
	b->len = run_start;
	RR_Printf (b, "release %d\n", y);
	release_run = 0;
}

static void Null_DrawChar (int x, int y, int c)
{
	size_t	start = sections[SEC_2D].len;

	RR_Printf (&sections[SEC_2D], "DrawChar %d %d %d\n", x, y, c);
	MaskRelease (x, y, c, start);
}

static void Null_DrawNewChar (int x, int y, int c)
{
	RR_Printf (&sections[SEC_2D], "DrawNewChar %d %d %d\n", x, y, c);
}

static void Null_DrawCharNote (int x, int y, int c)
{
	RR_Printf (&sections[SEC_2D], "DrawCharNote %d %d %d\n", x, y, c);
}

static void Null_DrawCharScoreboard (int x, int y, int c, const float *color, float scale, float alpha)
{
	size_t	start = sections[SEC_2D].len;

	RR_Printf (&sections[SEC_2D], "DrawCharScoreboard %d %d %d %.9g,%.9g,%.9g %.9g %.9g\n", x, y, c, color[0], color[1],
		color[2], scale, alpha);
	MaskRelease (x, y, c, start);
}

static void Null_DrawTileClear (int x, int y, int w, int h, char *name)
{
	RR_Printf (&sections[SEC_2D], "DrawTileClear %d %d %d %d ", x, y, w, h);
	EndName (SEC_2D, name);
}

static void Null_DrawFill (int x, int y, int w, int h, int c)
{
	RR_Printf (&sections[SEC_2D], "DrawFill %d %d %d %d %d\n", x, y, w, h, c);
}

static void Null_DrawFillRGBAlpha (int x, int y, int w, int h, float r, float g, float b, float a)
{
	RR_Printf (&sections[SEC_2D], "DrawFillRGBAlpha %d %d %d %d %.9g %.9g %.9g %.9g\n", x, y, w, h, r, g, b, a);
}

static void Null_DrawFadeScreen (void)
{
	RR_Printf (&sections[SEC_2D], "DrawFadeScreen\n");
}

static void Null_DrawStretchRaw (int x, int y, int w, int h, int cols, int rows, byte *data)
{
	char	hex[SHA256_HEX];

	SHA256_Of (data, (size_t)cols * rows, hex);
	RR_Printf (&sections[SEC_2D], "DrawStretchRaw %d %d %d %d %d %d sha256=%s\n", x, y, w, h, cols, rows, hex);
}

static void Null_CinematicSetPalette (const unsigned char *palette)
{
	char	hex[SHA256_HEX] = "null";

	if (palette)
		SHA256_Of (palette, 768, hex);
	RR_Printf (&sections[SEC_CALLS], "CinematicSetPalette %s\n", hex);
}

static void Null_BeginFrame (float camera_separation)
{
}

// The frame's digest: for each section, the first DIGEST_HEX hex digits of its SHA-256 ("-" for an empty section).
static void Null_EndFrame (void)
{
	char	hex[SHA256_HEX];
	size_t	n = 0;
	int		i;

	frames++;
	if (trace)
	{
		fprintf (trace, "frame %d world=%d\n", frames, world_frames);
		for (i = 0; i < NUM_SECTIONS; i++)
			fwrite (sections[i].p, 1, sections[i].len, trace);
	}
	for (i = 0; i < NUM_SECTIONS; i++)
	{
		if (sections[i].len)
		{
			SHA256_Of (sections[i].p, sections[i].len, hex);
			hex[DIGEST_HEX] = 0;
		}
		else
			strcpy (hex, "-");
		n += snprintf (frame_digest + n, sizeof (frame_digest) - n, " %s=%s", section_names[i], hex);
		sections[i].len = 0;
	}
	release_run = 0;
	if (digest)
		fprintf (digest, "frame %d world=%d%s\n", frames, world_frames, frame_digest);
	frame_digested = true;
}

const char *Null_FrameDigest (void)
{
	qboolean	drawn = frame_digested;

	frame_digested = false;
	return drawn ? frame_digest : NULL;
}

static void Null_AppActivate (qboolean activate)
{
}

static void Null_SFXSpritesNew (int a1, int a2, vec3_t a3, vec3_t a4, int a5, float a6, float a7, float a8, float a9,
	float a10, float a11, float a12, float a13)
{
	RR_Printf (&sections[SEC_CALLS], "SFXSpritesNew %d %d %.9g,%.9g,%.9g %.9g,%.9g,%.9g %d", a1, a2, a3[0], a3[1], a3[2],
		a4[0], a4[1], a4[2], a5);
	RR_Printf (&sections[SEC_CALLS], " %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n", a6, a7, a8, a9, a10, a11, a12, a13);
}

static void Null_AddFogBrush (void *pos, float f)
{
	const float	*v = pos;

	RR_Printf (&sections[SEC_CALLS], "AddFogBrush %.9g,%.9g,%.9g %.9g\n", v[0], v[1], v[2], f);
}

static float	scale_2d;

float Null_Scale2D (void)
{
	return scale_2d;
}

static void Null_Set2DScale (float s)
{
	scale_2d = s;
	RR_Printf (&sections[SEC_2D], "Set2DScale %.9g\n", s);
}

static const ranim_def_t *Null_ModelAnimDef (struct model_s *model)
{
	return model ? model->anim : NULL;
}

static void Null_SetEntityAnims (const ranim_req_t *reqs, int count)
{
	int		i;

	RR_Printf (&sections[SEC_ANIMS], "SetEntityAnims %d\n", count);
	for (i = 0; i < count; i++)
		StructLine (SEC_ANIMS, "anim", i, rr_anim_fields, &reqs[i], NULL);
}

// SetEntityPoses: the scene's poses, each piece, pose and reference as a line of its own fields
static void Null_SetEntityPoses (const rposes_t *poses)
{
	int		i;

	if (!poses || poses->size < (int)(offsetof (rposes_t, refs) + sizeof (poses->refs)))
	{
		RR_Printf (&sections[SEC_ANIMS], "SetEntityPoses none\n");
		return;
	}
	RR_Printf (&sections[SEC_ANIMS], "SetEntityPoses %d %d %d\n", poses->num_pieces, poses->num_poses, poses->num_refs);
	for (i = 0; i < poses->num_pieces; i++)
		StructLine (SEC_ANIMS, "pp", i, rr_pose_piece_fields, &poses->pieces[i], NULL);
	for (i = 0; i < poses->num_poses; i++)
		StructLine (SEC_ANIMS, "pose", i, rr_pose_fields, &poses->poses[i], NULL);
	for (i = 0; i < poses->num_refs; i++)
		StructLine (SEC_ANIMS, "pref", i, rr_pose_ref_fields, &poses->refs[i], NULL);
}

// SetLights: the scene's lights, each light and key as a line of its own fields. A NULL or empty set writes nothing,
// so a scene without lights records as before; a set whose sizes are below this build's is refused
static int Null_SetLights (const rlights_t *lights)
{
	const rlight_t	*light;
	int				i;

	if (!lights || lights->count <= 0)
		return RLIGHTS_KEPT;
	if (lights->size < (int)sizeof (*lights) || lights->light_size < (int)sizeof (rlight_t) || !lights->lights
		|| lights->num_keys < 0 || (lights->num_keys && !lights->keys))
	{
		RR_Printf (&sections[SEC_ANIMS], "SetLights refused\n");
		return RLIGHTS_REFUSED;
	}
	RR_Printf (&sections[SEC_ANIMS], "SetLights %d %d\n", lights->count, lights->num_keys);
	for (i = 0; i < lights->count; i++)
	{
		light = (const rlight_t *)((const char *)lights->lights + (size_t)i * (size_t)lights->light_size);
		StructLine (SEC_ANIMS, "light", i, rr_light_fields, light, NULL);
	}
	for (i = 0; i < lights->num_keys; i++)
		RR_Printf (&sections[SEC_ANIMS], "lkey %d key=%d\n", i, lights->keys[i]);
	return RLIGHTS_KEPT;
}

// the one model the null renderer can pose: four points on two pieces, two frames, and one join of the pieces
#define POSE_POINTS		4
#define POSE_FRAMES		2

static const float			pose_points[POSE_POINTS][3] = { { 0, 0, 0 }, { 8, 0, 0 }, { 0, 0, 8 }, { 8, 0, 8 } };
static const signed char	pose_piece[POSE_POINTS] = { 0, 0, 1, 1 };
static const rpose_join_t	pose_join = { 0, 1, 2, { 4, 0, 4 } };

// the binding of a model's points (NULL clears it): kept when it is for this model and its points, else refused
static int Null_SetModelPoseBinding (struct model_s *model, const rpose_binding_t *binding)
{
	int		i, kept;

	if (!model)
	{
		RR_Printf (&sections[SEC_CALLS], "SetModelPoseBinding null\n");
		return 0;
	}
	kept = !binding || (binding->size >= (int)(offsetof (rpose_binding_t, weights) + sizeof (binding->weights))
		&& binding->handle == (unsigned)HandleOf (RR_MODEL, model) && binding->num_points == POSE_POINTS && binding->pieces
		&& binding->weights);
	RR_Printf (&sections[SEC_CALLS], "SetModelPoseBinding m%d", HandleOf (RR_MODEL, model));
	if (binding && kept)
		for (i = 0; i < POSE_POINTS; i++)
			RR_Printf (&sections[SEC_CALLS], " %d,%d,%d,%d/%d,%d,%d,%d", binding->pieces[i][0], binding->pieces[i][1],
				binding->pieces[i][2], binding->pieces[i][3], binding->weights[i][0], binding->weights[i][1],
				binding->weights[i][2], binding->weights[i][3]);
	else if (binding)
		RR_Printf (&sections[SEC_CALLS], " handle %u points %d", binding->handle, binding->num_points);
	RR_Printf (&sections[SEC_CALLS], " -> %d\n", kept);
	return kept;
}

// the model as a frame shows it: the fixed model for any model of the host, and its join. A frame outside its two or a
// backlerp outside 0 to 1 refuses; with models it cannot use give the points and no joins, as the renderer does
static int Null_ModelPosePoints (const rpose_query_t *query, rpose_points_t *out)
{
	int		ok;

	ok = query && out && query->size >= (int)(offsetof (rpose_query_t, with) + sizeof (query->with))
		&& out->size >= (int)(offsetof (rpose_points_t, joins) + sizeof (out->joins)) && query->model
		&& query->frame >= 0 && query->frame < POSE_FRAMES && query->oldframe >= 0 && query->oldframe < POSE_FRAMES
		&& query->backlerp >= 0 && query->backlerp <= 1;
	RR_Printf (&sections[SEC_CALLS], "ModelPosePoints m%d", ok ? HandleOf (RR_MODEL, query->model) : 0);
	if (ok)
		RR_Printf (&sections[SEC_CALLS], " %d %d %.9g with %d", query->frame, query->oldframe, query->backlerp,
			query->num_with);
	RR_Printf (&sections[SEC_CALLS], " -> %d\n", ok);
	if (!ok)
		return 0;
	out->handle = (unsigned)HandleOf (RR_MODEL, query->model);
	out->num_points = POSE_POINTS;
	out->points = pose_points;
	out->piece = pose_piece;
	out->num_pieces = 2;
	out->num_frames = POSE_FRAMES;
	out->num_joins = query->num_with < 0 || query->num_with > RPOSE_MAX_WITH || (query->num_with && !query->with) ? 0 : 1;
	out->joins = out->num_joins ? &pose_join : NULL;
	return 1;
}

static void Null_DrawCharColor (int x, int y, int num, const float *rgb)
{
	RR_Printf (&sections[SEC_2D], "DrawCharColor %d %d %d %.9g,%.9g,%.9g\n", x, y, num, rgb[0], rgb[1], rgb[2]);
}

static int Null_LogFields (int what, char *buf, int size)
{
	if (size > 0)
		buf[0] = 0;
	return 0;
}

static void Null_DrawPicColor (int x, int y, char *name, const float *rgba)
{
	RR_Printf (&sections[SEC_2D], "DrawPicColor %d %d %.9g,%.9g,%.9g,%.9g ", x, y, rgba[0], rgba[1], rgba[2], rgba[3]);
	EndName (SEC_2D, name);
}

// "Draw2DQuads <name> <count> <flags>", then a "q2d <i> x,y s,t r,g,b,a" line for each vertex; verts NULL is null
static void Null_Draw2DQuads (char *name, const r2dvert_t *verts, int count, unsigned flags)
{
	const r2dvert_t	*v;
	int				i;

	RR_Printf (&sections[SEC_2D], "Draw2DQuads ");
	RR_PutString (&sections[SEC_2D], name);
	RR_Printf (&sections[SEC_2D], " %d %u%s\n", count, flags, verts ? "" : " null");
	for (i = 0; verts && i / 4 < count; i++)
	{
		v = &verts[i];
		RR_Printf (&sections[SEC_2D], "q2d %d %.9g,%.9g %.9g,%.9g %.9g,%.9g,%.9g,%.9g\n", i, v->x, v->y, v->s, v->t,
			v->rgba[0], v->rgba[1], v->rgba[2], v->rgba[3]);
	}
}

// rgba NULL is null
static void Null_DrawCharStyle (int x, int y, int num, const float *rgba, unsigned style)
{
	RR_Printf (&sections[SEC_2D], "DrawCharStyle %d %d %d ", x, y, num);
	if (rgba)
		RR_Printf (&sections[SEC_2D], "%.9g,%.9g,%.9g,%.9g %u\n", rgba[0], rgba[1], rgba[2], rgba[3], style);
	else
		RR_Printf (&sections[SEC_2D], "null %u\n", style);
}

static void Null_FillExports (refexport_t *re)
{
	re->abi = REFEX_ABI;
	re->Init = Null_Init;
	re->Shutdown = Null_Shutdown;
	re->BeginRegistration = Null_BeginRegistration;
	re->RegisterModel = Null_RegisterModel;
	re->RegisterSkin = Null_RegisterSkin;
	re->RegisterPic = Null_RegisterPic;
	re->SetSky = Null_SetSky;
	re->SetEnvironmentMap = Null_SetEnvironmentMap;
	re->RegisterModelSkin = Null_RegisterModelSkin;
	re->EndRegistration = Null_EndRegistration;
	re->RenderFrame = Null_RenderFrame;
	re->ClearDepthBuffer = Null_ClearDepthBuffer;
	re->DrawGetPicSize = Null_DrawGetPicSize;
	re->DrawPic = Null_DrawPic;
	re->DrawPicAlpha = Null_DrawPicAlpha;
	re->DrawStretchPic = Null_DrawStretchPic;
	re->DrawStretchPicAlpha = Null_DrawStretchPicAlpha;
	re->DrawChar = Null_DrawChar;
	re->DrawNewChar = Null_DrawNewChar;
	re->DrawCharNote = Null_DrawCharNote;
	re->DrawCharScoreboard = Null_DrawCharScoreboard;
	re->DrawTileClear = Null_DrawTileClear;
	re->DrawFill = Null_DrawFill;
	re->DrawFillRGBAlpha = Null_DrawFillRGBAlpha;
	re->DrawFadeScreen = Null_DrawFadeScreen;
	re->DrawStretchRaw = Null_DrawStretchRaw;
	re->CinematicSetPalette = Null_CinematicSetPalette;
	re->BeginFrame = Null_BeginFrame;
	re->EndFrame = Null_EndFrame;
	re->AppActivate = Null_AppActivate;
	re->SFXSpritesNew = Null_SFXSpritesNew;
	re->AddFogBrush = Null_AddFogBrush;
	re->Set2DScale = Null_Set2DScale;
	re->ModelAnimDef = Null_ModelAnimDef;
	re->SetEntityAnims = Null_SetEntityAnims;
	re->DrawCharColor = Null_DrawCharColor;
	re->LogFields = Null_LogFields;
	re->DrawPicColor = Null_DrawPicColor;
	re->FreeImages = Null_FreeImages;
	re->Draw2DQuads = Null_Draw2DQuads;
	re->DrawCharStyle = Null_DrawCharStyle;
	re->SetEntityPoses = Null_SetEntityPoses;
	re->SetModelPoseBinding = Null_SetModelPoseBinding;
	re->ModelPosePoints = Null_ModelPosePoints;
	re->SetLights = Null_SetLights;
}

// the extended interface's entry point (ref_ex.h), as the engine loads a renderer; kphost calls it too
int GetRefAPIEx (const refimport_t *imports, refexport_t *exports)
{
	refexport_t	table;
	size_t		size;

	if (!imports || !exports || imports->abi != REFEX_ABI || (size_t)imports->size < REFIMPORT_SIZE_RETAIL
		|| (size_t)exports->size < REFEXPORT_SIZE_RETAIL)
		return 0;
	size = (size_t)imports->size < sizeof(ri) ? (size_t)imports->size : sizeof(ri);
	memcpy (&ri, imports, size);
	RefEx_Clip (&ri, size);
	NullAnim_Init (&ri);

	memset (&table, 0, sizeof(table));
	Null_FillExports (&table);
	if (ri.caps & REFEX_HOST_SDL)
		table.caps = REFEX_REF_SDL;		// it opens no window, so it needs none of its own
	size = (size_t)exports->size < sizeof(table) ? (size_t)exports->size : sizeof(table);
	table.size = (int)size;
	memcpy (exports, &table, size);
	return REFEX_ABI;
}
