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
// the loop over the recording: data lines fill the frame's structures, each x line makes its call and compares
// the return value with the recorded one
#include <stdlib.h>
#include "kpreplay.h"
#include "../../qcommon/qfiles.h"
#include "../../qcommon/sha256.h"

#define MAX_HANDLES		8192
#define PALETTE_SIZE	768
#define MAX_QUAD_VERTS	65536		// the most q2d lines one Draw2DQuads takes
#define MAX_RGBA_SIDE	4096		// the widest and tallest image an rgba line can belong to

typedef struct
{
	const char	*line, *name;
	rr_line_t	*t;
	int			arrow;			// the index of "->" (0: the line has none)
	const char	*result;		// the token after "->"
} call_t;

static refexport_t		re;
static refimport_t		ri;
static void				*ref_lib;
static qboolean			rec_retail;		// the recording was made through GetRefAPI (api=retail)
static qboolean			by_value;		// connected through GetRefAPI, tables by value

static void				*models[MAX_HANDLES], *images[MAX_HANDLES];

static unsigned short	rec_cw;
static unsigned			rec_mxcsr;
static qboolean			use_rec_fpu;

static refdef_t			rd;
static byte				areabits[RR_MAX_LINE / 2];	// as many bytes as a line's hex can give
static lightstyle_t		lightstyles[MAX_LIGHTSTYLES];
static entity_t			*ents;
static dlight_t			*dls, *fls;
static particle_t		*ps, *wps;
static lightpaint_t		*lps;
static r2dvert_t		*quad_verts;	// the q2d lines read since the last Draw2DQuads
static int				num_quad_verts;
static byte				*rgba_pixels;	// the rgba lines read since the last RegisterImageRGBA, row after row
static int				rgba_rows, rgba_row_bytes;	// how many rows came, and the bytes of each
static void				*ents_block;	// --guard: the entities' pages

// the indexed data lines of the next call, grown as lines arrive: anim (SetEntityAnims), pp, pose and pref
// (SetEntityPoses: pieces, poses, references), light and lkey (SetLights: lights, keys). The pose lists hold four times
// the renderer's limits, so that a set over a limit can be sent; the lights have no limit of the renderer's (65536 is
// the replay's own bound), and the keys four times a scene's entities
#define	REPLAY_LIGHT_KEYS	(4 * MAX_ENTITIES)

typedef struct
{
	void	*items;
	int		count;
	size_t	size;
	int		max;
} item_list_t;

static item_list_t		anims = { NULL, 0, sizeof (ranim_req_t), RANIM_MAX_REQS };
static item_list_t		pose_pieces = { NULL, 0, sizeof (rpose_piece_t), 4 * RPOSE_MAX_SCENE_PIECES };
static item_list_t		pose_poses = { NULL, 0, sizeof (rpose_t), 4 * RPOSE_MAX_POSES };
static item_list_t		pose_refs = { NULL, 0, sizeof (rpose_ref_t), 4 * RPOSE_MAX_REFS };
static item_list_t		lights = { NULL, 0, sizeof (rlight_t), 65536 };
static item_list_t		light_keys = { NULL, 0, sizeof (rr_light_key_t), REPLAY_LIGHT_KEYS };
static qboolean			has_areabits, has_ls, has_ents, has_dl, has_p, has_wp, has_fl, has_lp;

static int				world_frame, end_count, pending;

// ---- handles and arguments ----

static void *PointerOf (rr_type_t type, int handle)
{
	if (handle <= 0 || handle >= MAX_HANDLES)
		return NULL;
	return type == RR_MODEL ? models[handle] : images[handle];
}

static void *ArgHandle (const char *s)
{
	if (!s || !strcmp (s, "0"))
		return NULL;
	return PointerOf (*s == 'm' ? RR_MODEL : RR_IMAGE, atoi (s + 1));
}

static char *Arg (const call_t *c, int k)
{
	return RR_Arg (c->t, k);
}

static int IArg (const call_t *c, int k)
{
	return RR_Int (c->t, k);
}

static unsigned UArg (const call_t *c, int k)
{
	const char	*s = Arg (c, k);

	return s ? (unsigned)strtoul (s, NULL, 0) : 0;
}

// a float of the recording, read in the host's floating-point state
static float HostFloat (const char *s, char **end)
{
	float	f;

	if (use_rec_fpu)
		Host_RestoreFloatState ();
	f = RR_GetFloat (s, end);
	if (use_rec_fpu)
		Host_SetFloatState (rec_cw, rec_mxcsr);
	return f;
}

static float FArg (const call_t *c, int k)
{
	const char	*s = Arg (c, k);

	return s ? HostFloat (s, NULL) : 0;
}

static float *VArg (const call_t *c, int k, float *v, int count)
{
	const char	*s = Arg (c, k);
	char		*end;
	int			i;

	if (!s)
		return NULL;
	for (i = 0; i < count; i++)
	{
		v[i] = HostFloat (s, &end);
		s = *end == ',' ? end + 1 : end;
	}
	return v;
}

// ---- the frame data ----

static void *Alloc (void *old, int n, size_t size)
{
	free (old);
	return calloc (n > 0 ? n : 1, size);
}

// count bytes from the hex pairs at the start of s; false when s does not start with that many
static qboolean HexBytes (const char *s, byte *out, int count)
{
	char	h[3] = { 0, 0, 0 };
	int		i;

	if (!s || strspn (s, "0123456789abcdefABCDEF") < (size_t)count * 2)
		return false;
	for (i = 0; i < count; i++)
	{
		h[0] = s[i * 2];
		h[1] = s[i * 2 + 1];
		out[i] = (byte)strtoul (h, NULL, 16);
	}
	return true;
}

// areabits=0: NULL (every area); otherwise length bytes in hex
static void ReadAreabits (const char *p, int length)
{
	has_areabits = p && !RR_StartsWith (p, "0 ");
	if (!has_areabits)
		return;
	if ((size_t)length > sizeof (areabits) || !HexBytes (p, areabits, length))
	{
		Rec_Mismatch ("refdef: areabits is not %d bytes in hex", length);
		return;
	}
	// past the length every bit is clear: a renderer that reads there culls what it should draw
	memset (areabits + length, 0, sizeof (areabits) - (size_t)length);
}

// the names of a refdef line's arrays, which are not fields of refdef_t
#define REFDEF_LISTS	"areabits lightstyles entities dlights particles weather_particles flare_dlights lightpaints"

static void ReadRefdef (const char *line)
{
	static char			copy[RR_MAX_LINE];
	size_t				ent_bytes;
	// a line gives areabytes, the length of areabits, only with REFEX_HOST_AREABYTES in the session's caps
	qboolean			has_length = (ri.caps & REFEX_HOST_AREABYTES) != 0;

	memset (&rd, 0, sizeof (rd));
	snprintf (copy, sizeof (copy), "%s", strchr (line, ' '));
	counts.unknown_fields += RR_GetStruct (copy, rr_refdef_fields, &rd, PointerOf,
		has_length ? "areabytes " REFDEF_LISTS : REFDEF_LISTS);
	rd.areabytes = has_length ? Rec_Flag (line, " areabytes=") : 0;
	ReadAreabits (Rec_After (line, " areabits="), rd.areabytes > 0 ? rd.areabytes : RR_AREABITS);
	has_ls = Rec_Flag (line, " lightstyles=");
	has_ents = Rec_Flag (line, " entities=");
	has_dl = Rec_Flag (line, " dlights=");
	has_p = Rec_Flag (line, " particles=");
	has_wp = Rec_Flag (line, " weather_particles=");
	has_fl = Rec_Flag (line, " flare_dlights=");
	has_lp = Rec_Flag (line, " lightpaints=");

	ent_bytes = (size_t)(rd.num_entities > 0 ? rd.num_entities : 1) * sizeof (entity_t);
	if (opt.guard)
	{
		Host_GuardFree (ents_block);
		ents = Host_GuardAlloc (ent_bytes, &ents_block);
		memset (ents, 0, ent_bytes);
	}
	else
		ents = Alloc (ents, rd.num_entities, sizeof (entity_t));
	dls = Alloc (dls, rd.num_dlights, sizeof (dlight_t));
	ps = Alloc (ps, rd.num_particles, sizeof (particle_t));
	wps = Alloc (wps, rd.num_weather_particles, sizeof (particle_t));
	fls = Alloc (fls, rd.num_flare_dlights, sizeof (dlight_t));
	lps = Alloc (lps, rd.num_lightpaints, sizeof (lightpaint_t));
}

// an indexed item line ("ent 3 model=m2 ..."): its fields into array[index]
static void ReadItem (const char *line, const rr_field_t *fields, void *array, size_t size, int count)
{
	static char	copy[RR_MAX_LINE];
	const char	*s = strchr (line, ' ');
	char		*end;
	int			i = (int)strtol (s, &end, 10);

	if (i < 0 || i >= count || !array)
	{
		printf ("line %d: index %d outside the list (%d)\n", rec_line + 1, i, count);
		return;
	}
	snprintf (copy, sizeof (copy), "%s", end);
	counts.unknown_fields += RR_GetStruct (copy, fields, (char *)array + i * size, PointerOf, NULL);
}

// "anim 0 ...", "pp 3 m=..." and the like: item i of the list, its fields by name (a new item starts as zeros)
static void ReadListItem (const char *line, const rr_field_t *fields, item_list_t *list)
{
	int		i = atoi (strchr (line, ' '));
	void	*grown;

	if (i < 0 || i >= list->max)
	{
		printf ("line %d: item %d outside the list (%d)\n", rec_line + 1, i, list->max);
		return;
	}
	if (i >= list->count)
	{
		grown = realloc (list->items, (size_t)(i + 1) * list->size);
		if (!grown)
			return;
		list->items = grown;
		memset ((char *)grown + (size_t)list->count * list->size, 0, (size_t)(i + 1 - list->count) * list->size);
		list->count = i + 1;
	}
	ReadItem (line, fields, list->items, list->size, list->count);
}

// "q2d <i> x,y s,t r,g,b,a": vertex i of the next Draw2DQuads
static void ReadQuadVert (const char *line)
{
	char		*s;
	int			i = (int)strtol (line + 4, &s, 10), k;
	float		f[8];
	r2dvert_t	*grown;

	if (i < 0 || i >= MAX_QUAD_VERTS)
	{
		printf ("line %d: vertex %d outside the list (%d)\n", rec_line + 1, i, MAX_QUAD_VERTS);
		return;
	}
	if (i >= num_quad_verts)
	{
		grown = realloc (quad_verts, (i + 1) * sizeof (*quad_verts));
		if (!grown)
			return;
		quad_verts = grown;
		memset (quad_verts + num_quad_verts, 0, (i + 1 - num_quad_verts) * sizeof (*quad_verts));
		num_quad_verts = i + 1;
	}
	for (k = 0; k < 8; k++)
	{
		while (*s == ' ' || *s == ',')
			s++;
		f[k] = HostFloat (s, &s);
	}
	quad_verts[i] = (r2dvert_t){ f[0], f[1], f[2], f[3], { f[4], f[5], f[6], f[7] } };
}

// "rgba <row> <hex>": a row of the next RegisterImageRGBA's pixels, from the top; every row the same length
static void ReadRgbaRow (const char *line)
{
	char	*hex;
	int		row = (int)strtol (line + 5, &hex, 10), bytes, k;

	while (*hex == ' ')
		hex++;
	bytes = (int)strlen (hex) / 2;
	if (row < 0 || row >= MAX_RGBA_SIDE || bytes < 1 || bytes > MAX_RGBA_SIDE * 4 || (rgba_rows && bytes != rgba_row_bytes))
	{
		printf ("line %d: rgba row %d of %d bytes does not fit the image\n", rec_line + 1, row, bytes);
		return;
	}
	if (row >= rgba_rows)
	{
		byte	*grown = realloc (rgba_pixels, (size_t)(row + 1) * bytes);

		if (!grown)
			return;
		rgba_pixels = grown;
		memset (rgba_pixels + (size_t)rgba_rows * bytes, 0, (size_t)(row + 1 - rgba_rows) * bytes);
		rgba_rows = row + 1;
	}
	for (k = 0; k < bytes; k++)
	{
		char	h[3] = { hex[2 * k], hex[2 * k + 1], 0 };

		rgba_pixels[(size_t)row * bytes + k] = (byte)strtoul (h, NULL, 16);
	}
	rgba_row_bytes = bytes;
}

static void ReadFrameData (const char *l)
{
	if (RR_StartsWith (l, "refdef "))
		ReadRefdef (l);
	else if (RR_StartsWith (l, "ls "))
		ReadItem (l, rr_lightstyle_fields, lightstyles, sizeof (lightstyle_t), MAX_LIGHTSTYLES);
	else if (RR_StartsWith (l, "ent "))
		ReadItem (l, rr_entity_fields, ents, sizeof (entity_t), rd.num_entities);
	else if (RR_StartsWith (l, "dl "))
		ReadItem (l, rr_dlight_fields, dls, sizeof (dlight_t), rd.num_dlights);
	else if (RR_StartsWith (l, "p "))
		ReadItem (l, rr_particle_fields, ps, sizeof (particle_t), rd.num_particles);
	else if (RR_StartsWith (l, "wp "))
		ReadItem (l, rr_particle_fields, wps, sizeof (particle_t), rd.num_weather_particles);
	else if (RR_StartsWith (l, "fl "))
		ReadItem (l, rr_dlight_fields, fls, sizeof (dlight_t), rd.num_flare_dlights);
	else if (RR_StartsWith (l, "lp "))
		ReadItem (l, rr_lightpaint_fields, lps, sizeof (lightpaint_t), rd.num_lightpaints);
	else if (RR_StartsWith (l, "anim "))
		ReadListItem (l, rr_anim_fields, &anims);
	else if (RR_StartsWith (l, "q2d "))
		ReadQuadVert (l);
	else if (RR_StartsWith (l, "rgba "))
		ReadRgbaRow (l);
	else if (RR_StartsWith (l, "pp "))
		ReadListItem (l, rr_pose_piece_fields, &pose_pieces);
	else if (RR_StartsWith (l, "pose "))
		ReadListItem (l, rr_pose_fields, &pose_poses);
	else if (RR_StartsWith (l, "pref "))
		ReadListItem (l, rr_pose_ref_fields, &pose_refs);
	else if (RR_StartsWith (l, "light "))
		ReadListItem (l, rr_light_fields, &lights);
	else if (RR_StartsWith (l, "lkey "))
		ReadListItem (l, rr_light_key_fields, &light_keys);
}

// ---- the calls ----

static void Register (rr_type_t type, void *p, const call_t *c)
{
	const char	*name = Arg (c, 2) ? Arg (c, 2) : "null";
	int			h;

	if (!c->result || !strcmp (c->result, "error"))
		return;
	if (!strcmp (c->result, "0"))
	{
		if (p)
			Rec_Mismatch ("%s \"%s\": a handle, recorded NULL", c->name, name);
		return;
	}
	h = atoi (c->result + 1);
	if (h > 0 && h < MAX_HANDLES)
		(type == RR_MODEL ? models : images)[h] = p;
	if (!p)
		Rec_Mismatch ("%s \"%s\": NULL, recorded %s", c->name, name, c->result);
}

static void Init (const call_t *c)
{
	void		*hinstance, *wndproc;
	qboolean	r;

	Host_WindowArgs (&hinstance, &wndproc);
	r = re.Init (hinstance, wndproc);
	if (c->result && atoi (c->result) != (int)r)
		Rec_Mismatch ("Init returned %d, recorded %s", (int)r, c->result);
	if (r <= 0)		// false, or -1 (this renderer family's "could not start")
	{
		printf ("Init failed (%d)\n", (int)r);
		Rec_CloseLog ();
		fflush (stdout);
		_Exit (REPLAY_INIT_FAILED);
	}
}

static qboolean PlaySession (const call_t *c)
{
	float	v1[3], v2[3];

	if (!strcmp (c->name, "Init"))
		Init (c);
	else if (!strcmp (c->name, "Shutdown"))
		re.Shutdown ();
	else if (!strcmp (c->name, "BeginRegistration"))
	{
		world_frame = 0;
		pending = 0;
		re.BeginRegistration (Arg (c, 2));
	}
	else if (!strcmp (c->name, "RegisterModel"))
		Register (RR_MODEL, re.RegisterModel (Arg (c, 2)), c);
	else if (!strcmp (c->name, "RegisterSkin"))
		Register (RR_IMAGE, re.RegisterSkin (Arg (c, 2)), c);
	else if (!strcmp (c->name, "RegisterPic"))
		Register (RR_IMAGE, re.RegisterPic (Arg (c, 2)), c);
	else if (!strcmp (c->name, "RegisterModelSkin"))
		re.RegisterModelSkin (ArgHandle (Arg (c, 2)), Arg (c, 3));
	else if (!strcmp (c->name, "SetSky"))
		re.SetSky (Arg (c, 2));
	else if (!strcmp (c->name, "SetEnvironmentMap"))
		re.SetEnvironmentMap (FArg (c, 2), VArg (c, 3, v1, 3), FArg (c, 4), VArg (c, 5, v2, 3));
	else if (!strcmp (c->name, "EndRegistration"))
		re.EndRegistration ();
	else if (!strcmp (c->name, "AppActivate"))
		re.AppActivate (IArg (c, 2));
	else
		return false;
	return true;
}

static qboolean Wanted (int number)
{
	int	i;

	for (i = 0; i < opt.num_frames; i++)
		if (opt.frames[i] == number)
			return true;
	return false;
}

// --guard: the renderer gets the refdef_size bytes the session declares, ending at a no-access page, and the entities'
// anim bytes poisoned when the session does not declare them
static void RenderFrame (void)
{
	refdef_t	*fd = &rd;
	void		*block = NULL;
	int			i;

	rd.areabits = has_areabits ? areabits : NULL;
	rd.lightstyles = has_ls ? lightstyles : NULL;
	rd.entities = has_ents ? ents : NULL;
	rd.dlights = has_dl ? dls : NULL;
	rd.particles = has_p ? ps : NULL;
	rd.weather_particles = has_wp ? wps : NULL;
	rd.flare_dlights = has_fl ? fls : NULL;
	rd.lightpaints = has_lp ? lps : NULL;
	if (opt.guard)
	{
		fd = Host_GuardAlloc ((size_t)ri.refdef_size, &block);
		memcpy (fd, &rd, (size_t)ri.refdef_size);
		if (!(ri.caps & REFEX_HOST_ENTITY_ANIM))
			for (i = 0; i < rd.num_entities; i++)
				ents[i].anim = 0xFFFF;
	}
	re.RenderFrame (fd);
	Host_GuardFree (block);

	if (!(rd.rdflags & RDF_NOWORLDMODEL))
	{
		world_frame++;
		if (!opt.count_all && Wanted (world_frame))
			pending = world_frame;
	}
}

static void EndFrame (const call_t *c)
{
	int	recorded = Rec_Flag (c->line, " world=");

	if (opt.count_all)
	{
		end_count++;
		if (Wanted (end_count))
			pending = end_count;
	}
	if (pending)
		Shot_Take (pending);
	pending = 0;
	re.EndFrame ();
	Host_PumpMessages ();
	if (recorded != world_frame && !opt.count_all)
		Rec_Mismatch ("EndFrame: world frame %d, recorded %d", world_frame, recorded);
}

static qboolean PlayFrame (const call_t *c)
{
	float	v1[3], v2[3];

	if (!strcmp (c->name, "BeginFrame"))
	{
		if (opt.mark_undrawn && !Host_FillMarker ())
			Rec_Mismatch ("the colour buffer could not be filled with the marker colour");
		re.BeginFrame (FArg (c, 2));
	}
	else if (!strcmp (c->name, "RenderFrame"))
		RenderFrame ();
	else if (!strcmp (c->name, "EndFrame"))
		EndFrame (c);
	else if (!strcmp (c->name, "ClearDepthBuffer"))
		re.ClearDepthBuffer ();
	else if (!strcmp (c->name, "SFXSpritesNew"))
		re.SFXSpritesNew (IArg (c, 2), IArg (c, 3), VArg (c, 4, v1, 3), VArg (c, 5, v2, 3), IArg (c, 6), FArg (c, 7),
			FArg (c, 8), FArg (c, 9), FArg (c, 10), FArg (c, 11), FArg (c, 12), FArg (c, 13), FArg (c, 14));
	else if (!strcmp (c->name, "AddFogBrush"))
	{
		if (re.AddFogBrush)
			re.AddFogBrush (VArg (c, 2, v1, 3), FArg (c, 3));
	}
	else
		return false;
	return true;
}

// DrawStretchRaw's pixels: cols * rows bytes at blob=OFFSET of <recording>.blob, checked against their recorded
// SHA-256 (NULL when the blob does not hold them)
static unsigned char *BlobPixels (const call_t *c, int cols, int rows)
{
	static char	*blob;
	static int	blob_size;
	const char	*offset = Rec_After (c->line, " blob="), *sha = Rec_After (c->line, " sha256=");
	char		path[MAX_PATH_TEXT], hex[SHA256_HEX];
	long long	at, n = (long long)cols * rows;

	if (!offset)
		return NULL;
	if (!blob)
	{
		snprintf (path, sizeof (path), "%s.blob", opt.recording);
		blob = Rec_ReadFile (path, &blob_size);
		if (!blob)
			return NULL;
	}
	at = atoll (offset);
	if (at < 0 || n > blob_size - at)
		return NULL;

	SHA256_Of (blob + at, (size_t)n, hex);
	if (sha && strncmp (sha, hex, SHA256_HEX - 1))
		Rec_Mismatch ("DrawStretchRaw: the blob's bytes differ from their recorded hash");
	return (unsigned char *)blob + at;
}

static void DrawStretchRaw (const call_t *c)
{
	int				cols = IArg (c, 6), rows = IArg (c, 7);
	unsigned char	*data = NULL;

	if (cols > 0 && rows > 0)
	{
		data = BlobPixels (c, cols, rows);
		if (!data)
		{
			Rec_Mismatch ("DrawStretchRaw %dx%d: %s.blob does not hold the pixels", cols, rows, opt.recording);
			return;
		}
	}
	re.DrawStretchRaw (IArg (c, 2), IArg (c, 3), IArg (c, 4), IArg (c, 5), cols, rows, data);
}

static void CinematicSetPalette (const call_t *c)
{
	static byte	pal[PALETTE_SIZE];

	re.CinematicSetPalette (HexBytes (Arg (c, 2), pal, PALETTE_SIZE) ? pal : NULL);
}

static void DrawGetPicSize (const call_t *c)
{
	int	w = 0, h = 0;

	re.DrawGetPicSize (&w, &h, Arg (c, 2));
	if (c->arrow && c->arrow + 2 < c->t->n && (IArg (c, c->arrow + 1) != w || IArg (c, c->arrow + 2) != h))
		Rec_Mismatch ("DrawGetPicSize \"%s\": %d %d, recorded %d %d", Arg (c, 2), w, h, IArg (c, c->arrow + 1),
			IArg (c, c->arrow + 2));
}

static qboolean Play2D (const call_t *c)
{
	float	v[3];

	if (!strcmp (c->name, "DrawGetPicSize"))
		DrawGetPicSize (c);
	else if (!strcmp (c->name, "DrawPic"))
		re.DrawPic (IArg (c, 2), IArg (c, 3), Arg (c, 4));
	else if (!strcmp (c->name, "DrawPicAlpha"))
		re.DrawPicAlpha (IArg (c, 2), IArg (c, 3), Arg (c, 4), FArg (c, 5));
	else if (!strcmp (c->name, "DrawStretchPic"))
		re.DrawStretchPic (IArg (c, 2), IArg (c, 3), IArg (c, 4), IArg (c, 5), Arg (c, 6));
	else if (!strcmp (c->name, "DrawStretchPicAlpha"))
		re.DrawStretchPicAlpha (IArg (c, 2), IArg (c, 3), IArg (c, 4), IArg (c, 5), Arg (c, 6), FArg (c, 7));
	else if (!strcmp (c->name, "DrawChar"))
		re.DrawChar (IArg (c, 2), IArg (c, 3), IArg (c, 4));
	else if (!strcmp (c->name, "DrawNewChar"))
		re.DrawNewChar (IArg (c, 2), IArg (c, 3), IArg (c, 4));
	else if (!strcmp (c->name, "DrawCharNote"))
		re.DrawCharNote (IArg (c, 2), IArg (c, 3), IArg (c, 4));
	else if (!strcmp (c->name, "DrawCharScoreboard"))
		re.DrawCharScoreboard (IArg (c, 2), IArg (c, 3), IArg (c, 4), VArg (c, 5, v, 3), FArg (c, 6), FArg (c, 7));
	else if (!strcmp (c->name, "DrawTileClear"))
		re.DrawTileClear (IArg (c, 2), IArg (c, 3), IArg (c, 4), IArg (c, 5), Arg (c, 6));
	else if (!strcmp (c->name, "DrawFill"))
		re.DrawFill (IArg (c, 2), IArg (c, 3), IArg (c, 4), IArg (c, 5), IArg (c, 6));
	else if (!strcmp (c->name, "DrawFillRGBAlpha"))
		re.DrawFillRGBAlpha (IArg (c, 2), IArg (c, 3), IArg (c, 4), IArg (c, 5), FArg (c, 6), FArg (c, 7), FArg (c, 8),
			FArg (c, 9));
	else if (!strcmp (c->name, "DrawFadeScreen"))
		re.DrawFadeScreen ();
	else if (!strcmp (c->name, "DrawStretchRaw"))
		DrawStretchRaw (c);
	else if (!strcmp (c->name, "CinematicSetPalette"))
		CinematicSetPalette (c);
	else
		return false;
	return true;
}

static void ModelAnimDef (const call_t *c)
{
	const ranim_def_t	*d = re.ModelAnimDef ? re.ModelAnimDef (ArgHandle (Arg (c, 2))) : NULL;
	qboolean			has = c->result && !strcmp (c->result, "def");

	if (!d != !has)
		Rec_Mismatch ("ModelAnimDef %s: %s, recorded %s", Arg (c, 2), d ? "a definition" : "none", has ? "a definition" : "none");
}

// the anim lines read before this call (at most RANIM_MAX_REQS); the recording writes null for a NULL array, and the
// engine passes its (empty) array, never NULL, for a frame with no requests
static void SetEntityAnims (const call_t *c)
{
	static ranim_req_t	none;
	int					count = IArg (c, 2);

	if (count != anims.count)
		Rec_Mismatch ("SetEntityAnims %d: %d request lines", count, anims.count);
	if (re.SetEntityAnims)
		re.SetEntityAnims (c->t->n > 3 && !Arg (c, 3) ? NULL : anims.items ? anims.items : &none,
			count < anims.count ? count : anims.count);
	anims.count = 0;
}

// "Draw2DQuads <name> <count> <flags> [null]" with the q2d lines read before it (null: verts NULL). The count is passed
// as recorded, for the renderer to refuse a bad one, but never more quads than the lines hold
static void Draw2DQuads (const call_t *c)
{
	static r2dvert_t	none;
	int					count = IArg (c, 3);
	const r2dvert_t		*verts = quad_verts ? quad_verts : &none;

	if (c->t->n > 5 && !Arg (c, 5))
		verts = NULL;
	else if (count > num_quad_verts / 4)
	{
		Rec_Mismatch ("Draw2DQuads %d: %d vertex lines", count, num_quad_verts);
		count = num_quad_verts / 4;
	}
	if (re.Draw2DQuads)
		re.Draw2DQuads (Arg (c, 2), verts, count, UArg (c, 4));
	num_quad_verts = 0;
}

// "RegisterImageRGBA <name> <width> <height> <flags> [null] -> <handle>" with the rgba lines read before it (null: rgba
// NULL). When the lines do not make up width x height pixels, a call recorded as refused (-> 0) is made with a 4-byte
// stand-in, which the renderer must refuse before reading; any other is a mismatch and is not made
static void RegisterImageRGBA (const call_t *c)
{
	static byte	none[4];
	int			w = IArg (c, 3), h = IArg (c, 4);
	const byte	*rgba = rgba_pixels;
	qboolean	held = w > 0 && h > 0 && rgba_rows == h && rgba_row_bytes == w * 4;

	if (c->arrow > 6 && !Arg (c, 6))
		rgba = NULL;
	else if (!held && c->result && !strcmp (c->result, "0"))
		rgba = none;
	else if (!held)
	{
		Rec_Mismatch ("RegisterImageRGBA %d x %d: %d rgba lines of %d bytes", w, h, rgba_rows, rgba_row_bytes);
		rgba_rows = rgba_row_bytes = 0;
		return;
	}
	if (re.RegisterImageRGBA)
		Register (RR_IMAGE, re.RegisterImageRGBA (Arg (c, 2), w, h, rgba, UArg (c, 5)), c);
	rgba_rows = rgba_row_bytes = 0;
}

// ---- entity poses (rpose.h) ----

#define MAX_POSED_MODELS	8
#define MAX_POSED_POINTS	8192		// the points of a query kept for building a binding

// what the last ModelPosePoints gave for a model: its handle and points, for the binding calls that follow
typedef struct
{
	void		*model;
	unsigned	handle;
	int			num_points;
	float		(*points)[3];
	signed char	*piece;
	float		zmin, zmax;		// the height range of the points
} posed_model_t;

static posed_model_t	posed_models[MAX_POSED_MODELS];

// "SetEntityPoses <pieces> <poses> <refs> [null]" with the pp, pose and pref lines read before it (null: no set). The
// counts are passed as recorded, for the renderer to refuse a bad one, but never more than the lines hold
static void SetEntityPoses (const call_t *c)
{
	rposes_t	set = { sizeof (set) };
	int			n[3] = { IArg (c, 2), IArg (c, 3), IArg (c, 4) };
	int			held[3] = { pose_pieces.count, pose_poses.count, pose_refs.count };
	int			i;

	for (i = 0; i < 3; i++)
		if (n[i] > held[i])
		{
			Rec_Mismatch ("SetEntityPoses: %d in list %d, %d lines", n[i], i, held[i]);
			n[i] = held[i];
		}
	set.num_pieces = n[0];
	set.pieces = pose_pieces.items;
	set.num_poses = n[1];
	set.poses = pose_poses.items;
	set.num_refs = n[2];
	set.refs = pose_refs.items;
	if (re.SetEntityPoses)
		re.SetEntityPoses (c->t->n > 5 && !Arg (c, 5) ? NULL : &set);
	pose_pieces.count = pose_poses.count = pose_refs.count = 0;
}

// the entry for a model: its own, else a free one (NULL when all are taken)
static posed_model_t *PosedModel (void *model)
{
	int	i;

	for (i = 0; i < MAX_POSED_MODELS; i++)
		if (posed_models[i].model == model || !posed_models[i].model)
		{
			posed_models[i].model = model;
			return &posed_models[i];
		}
	return NULL;
}

// "m4,m5" (or "-"): the models of a body, at most max
static int WithModels (const char *s, struct model_s **with, int max)
{
	int	n = 0;

	while (s && *s == 'm' && n < max)
	{
		with[n++] = PointerOf (RR_MODEL, atoi (s + 1));
		s = strchr (s, ',');
		if (s)
			s++;
	}
	return n;
}

// the query's result as a line of the shots file, and a line for each join: the hash file holds them
static void WritePoints (const call_t *c, int r, const rpose_points_t *out, const char *handle_is)
{
	int		i, k, per_piece[RPOSE_MAX_PIECES + 1] = { 0 };		// the last: points of no piece
	float	mins[3] = { 0 }, maxs[3] = { 0 };

	RR_Printf (&shot_hashes, "result ModelPosePoints %s frame=%s,%s,%s with=%s -> %d", Arg (c, 2), Arg (c, 3), Arg (c, 4),
		Arg (c, 5), Arg (c, 6) ? Arg (c, 6) : "-", r);
	if (!r)
	{
		RR_Printf (&shot_hashes, "\n");
		return;
	}
	for (i = 0; i < out->num_points; i++)
	{
		per_piece[out->piece[i] >= 0 && out->piece[i] < RPOSE_MAX_PIECES ? out->piece[i] : RPOSE_MAX_PIECES]++;
		for (k = 0; k < 3; k++)
		{
			mins[k] = !i || out->points[i][k] < mins[k] ? out->points[i][k] : mins[k];
			maxs[k] = !i || out->points[i][k] > maxs[k] ? out->points[i][k] : maxs[k];
		}
	}
	RR_Printf (&shot_hashes, " handle=%s points=%d pieces=%d frames=%d joins=%d mins=%.3f,%.3f,%.3f maxs=%.3f,%.3f,%.3f "
		"perpiece=", handle_is, out->num_points, out->num_pieces, out->num_frames, out->num_joins, mins[0], mins[1],
		mins[2], maxs[0], maxs[1], maxs[2]);
	for (i = 0; i <= RPOSE_MAX_PIECES; i++)
		if (per_piece[i])
			RR_Printf (&shot_hashes, "%d:%d,", i == RPOSE_MAX_PIECES ? -1 : i, per_piece[i]);
	RR_Printf (&shot_hashes, "\n");
	for (i = 0; i < out->num_joins && out->joins; i++)
		RR_Printf (&shot_hashes, "result join %d a=%d b=%d pairs=%d centre=%.3f,%.3f,%.3f\n", i, out->joins[i].a,
			out->joins[i].b, out->joins[i].pairs, out->joins[i].centre[0], out->joins[i].centre[1],
			out->joins[i].centre[2]);
}

// keeps what a query gave (a binding is built from it); returns how its handle compares with the one the model had:
// first, same or new
static const char *KeepPoints (void *model, const rpose_points_t *out)
{
	posed_model_t	*pm = PosedModel (model);
	const char		*is = "first";
	int				i, n = out->num_points < MAX_POSED_POINTS ? out->num_points : MAX_POSED_POINTS;

	if (!pm)
		return "untracked";
	if (pm->handle)
		is = pm->handle == out->handle ? "same" : "new";
	free (pm->points);
	free (pm->piece);
	pm->handle = out->handle;
	pm->num_points = n;
	pm->points = malloc ((size_t)(n ? n : 1) * sizeof (*pm->points));
	pm->piece = malloc ((size_t)(n ? n : 1));
	pm->zmin = pm->zmax = 0;
	if (!pm->points || !pm->piece)
	{
		pm->num_points = 0;
		return is;
	}
	if (n < out->num_points)
		printf ("line %d: ModelPosePoints gave %d points, %d kept for a binding\n", rec_line + 1, out->num_points, n);
	memcpy (pm->points, out->points, (size_t)n * sizeof (*pm->points));
	memcpy (pm->piece, out->piece, (size_t)n);
	for (i = 0; i < n; i++)
	{
		pm->zmin = !i || pm->points[i][2] < pm->zmin ? pm->points[i][2] : pm->zmin;
		pm->zmax = !i || pm->points[i][2] > pm->zmax ? pm->points[i][2] : pm->zmax;
	}
	return is;
}

// "ModelPosePoints <model> <frame> <oldframe> <backlerp> <with: m4,m5 or ->": what the renderer gives goes to the shots
// file, not to a recorded result (the numbers are the renderer's)
static void ModelPosePoints (const call_t *c)
{
	rpose_query_t	q = { sizeof (q) };
	rpose_points_t	out = { sizeof (out) };
	struct model_s	*with[RPOSE_MAX_WITH + 2];
	int				r = 0;

	q.model = ArgHandle (Arg (c, 2));
	q.frame = IArg (c, 3);
	q.oldframe = IArg (c, 4);
	q.backlerp = FArg (c, 5);
	q.num_with = WithModels (Arg (c, 6), with, RPOSE_MAX_WITH + 2);
	q.with = q.num_with ? with : NULL;
	if (re.ModelPosePoints)
		r = re.ModelPosePoints (&q, &out);
	WritePoints (c, r, &out, r ? KeepPoints (q.model, &out) : "none");
}

// the number a binding call's token stands for: "@" the last query's value, "@+1" one more, else the number
static int BindingNumber (const char *s, int last)
{
	if (!s)
		return 0;
	if (s[0] == '@')
		return last + atoi (s + 1);
	return atoi (s);
}

// point i's pieces and weights by the binding rule: "own" (the point's own piece), "zblend" (pieces 0 and 1, the
// weight of 1 rising with the point's height over the model)
static void BindPoint (const posed_model_t *pm, const char *rule, int i, unsigned char *p, unsigned char *w)
{
	p[0] = p[1] = p[2] = p[3] = 0;
	w[0] = w[1] = w[2] = w[3] = 0;
	if (i >= pm->num_points)
		w[0] = 255;
	else if (!strcmp (rule, "zblend"))
	{
		float	t = pm->zmax > pm->zmin ? (pm->points[i][2] - pm->zmin) / (pm->zmax - pm->zmin) : 0;

		p[1] = 1;
		w[1] = (unsigned char)(t * 255 + 0.5f);
		w[0] = (unsigned char)(255 - w[1]);
	}
	else
	{
		p[0] = (unsigned char)(pm->piece[i] > 0 ? pm->piece[i] : 0);
		w[0] = 255;
	}
}

// "SetModelPoseBinding <model> <handle> <points> <rule>": the binding is made from the model's last query (none: its
// handle and count are 0). The handle and the count are numbers, or "@" (what the query gave) and "@+1" (one more);
// the rule is own, zblend or null (arrays NULL). The result goes to the shots file
static void SetModelPoseBinding (const call_t *c)
{
	static posed_model_t	none;
	rpose_binding_t			b = { sizeof (b) };
	void					*model = ArgHandle (Arg (c, 2));
	posed_model_t			*pm = PosedModel (model);
	const char				*rule = Arg (c, 5) ? Arg (c, 5) : "null";
	unsigned char			(*pieces)[4], (*weights)[4];
	int						i, r = 0;

	if (!pm || !pm->points)
		pm = &none;
	b.handle = (unsigned)BindingNumber (Arg (c, 3), (int)pm->handle);
	b.num_points = BindingNumber (Arg (c, 4), pm->num_points);
	pieces = calloc ((size_t)(b.num_points > 0 ? b.num_points : 1), sizeof (*pieces));
	weights = calloc ((size_t)(b.num_points > 0 ? b.num_points : 1), sizeof (*weights));
	if (pieces && weights)
	{
		for (i = 0; i < b.num_points; i++)
			BindPoint (pm, rule, i, pieces[i], weights[i]);
		if (strcmp (rule, "null"))
		{
			b.pieces = pieces;
			b.weights = weights;
		}
		if (re.SetModelPoseBinding)
			r = re.SetModelPoseBinding (model, &b);
	}
	free (pieces);
	free (weights);
	RR_Printf (&shot_hashes, "result SetModelPoseBinding %s %s %s %s -> %d\n", Arg (c, 2), Arg (c, 3), Arg (c, 4), rule, r);
}

// "SetLights <lights> <keys> [null]" with the light and lkey lines read before it (null: no set). The counts are passed
// as recorded, for the renderer to refuse a bad one, but never more than the lines hold
static void SetLights (const call_t *c)
{
	static int	keys[REPLAY_LIGHT_KEYS];
	rlights_t	set = { sizeof (set), sizeof (rlight_t) };
	int			n[2] = { IArg (c, 2), IArg (c, 3) };
	int			held[2] = { lights.count, light_keys.count };
	int			i;

	for (i = 0; i < 2; i++)
		if (n[i] > held[i])
		{
			Rec_Mismatch ("SetLights: %d in list %d, %d lines", n[i], i, held[i]);
			n[i] = held[i];
		}
	for (i = 0; i < n[1]; i++)
		keys[i] = ((const rr_light_key_t *)light_keys.items)[i].key;
	set.count = n[0];
	set.lights = lights.items;
	set.num_keys = n[1];
	set.keys = keys;
	if (re.SetLights)
		re.SetLights (c->t->n > 4 && !Arg (c, 4) ? NULL : &set);
	lights.count = light_keys.count = 0;
}

static qboolean PlayPose (const call_t *c)
{
	if (!strcmp (c->name, "SetEntityPoses"))
		SetEntityPoses (c);
	else if (!strcmp (c->name, "SetLights"))
		SetLights (c);
	else if (!strcmp (c->name, "ModelPosePoints"))
		ModelPosePoints (c);
	else if (!strcmp (c->name, "SetModelPoseBinding"))
		SetModelPoseBinding (c);
	else
		return false;
	return true;
}

static qboolean PlayExtended (const call_t *c)
{
	char	buf[4096];
	float	v[4];

	if (!strcmp (c->name, "Set2DScale"))
	{
		if (re.Set2DScale)
			re.Set2DScale (FArg (c, 2));
	}
	else if (!strcmp (c->name, "ModelAnimDef"))
		ModelAnimDef (c);
	else if (!strcmp (c->name, "SetEntityAnims"))
		SetEntityAnims (c);
	else if (!strcmp (c->name, "DrawCharColor"))
	{
		if (re.DrawCharColor)
			re.DrawCharColor (IArg (c, 2), IArg (c, 3), IArg (c, 4), VArg (c, 5, v, 3));
	}
	else if (!strcmp (c->name, "LogFields"))
	{
		if (re.LogFields)
			re.LogFields (IArg (c, 2), buf, IArg (c, 3) < (int)sizeof (buf) ? IArg (c, 3) : (int)sizeof (buf));
	}
	else if (!strcmp (c->name, "DrawPicColor"))
	{
		if (re.DrawPicColor)
			re.DrawPicColor (IArg (c, 2), IArg (c, 3), Arg (c, 4), VArg (c, 5, v, 4));
	}
	else if (!strcmp (c->name, "FreeImages"))
	{
		if (re.FreeImages)
			re.FreeImages ();
	}
	else if (!strcmp (c->name, "Draw2DQuads"))
		Draw2DQuads (c);
	else if (!strcmp (c->name, "RegisterImageRGBA"))
		RegisterImageRGBA (c);
	else if (!strcmp (c->name, "DrawCharStyle"))
	{
		if (re.DrawCharStyle)
			re.DrawCharStyle (IArg (c, 2), IArg (c, 3), IArg (c, 4), VArg (c, 5, v, 4), UArg (c, 6));
	}
	else
		return false;
	return true;
}

// one renderer call; returns true when the renderer left it with ERR_DROP (Sys_Error jumps back here, as in the engine)
static qboolean PlayGuarded (const call_t *c)
{
	qboolean	dropped = false;

	in_call = true;
	if (!setjmp (drop_jump))
	{
		if (!PlaySession (c) && !PlayFrame (c) && !Play2D (c) && !PlayExtended (c) && !PlayPose (c))
			printf ("line %d: unknown call %s\n", rec_line + 1, c->name);
	}
	else
		dropped = true;
	in_call = false;
	return dropped;
}

static void Play (const char *line)
{
	static rr_line_t	t;
	int					i;
	call_t				c;
	qboolean			recorded_error;

	c.line = line;
	c.t = &t;
	if (RR_Tokenize (line, &t) < 2 || !t.tok[1])
		return;
	c.name = t.tok[1];
	c.arrow = 0;
	for (i = 2; i + 1 < t.n && !c.arrow; i++)
		if (t.tok[i] && !strcmp (t.tok[i], "->"))
			c.arrow = i;
	c.result = c.arrow ? t.tok[c.arrow + 1] : NULL;
	recorded_error = c.result && !strcmp (c.result, "error");

	if (use_rec_fpu)
		Host_SetFloatState (rec_cw, rec_mxcsr);
	if (!PlayGuarded (&c))
	{
		if (recorded_error)
			Rec_Mismatch ("%s: the recording has an error here, the replay did not", c.name);
	}
	else if (!recorded_error)
		Rec_Mismatch ("%s: ERR_DROP in the replay, the recorded call returned", c.name);
	if (use_rec_fpu)
		Host_RestoreFloatState ();
}

// ---- the entry point ----

// the retail tables by value, as the original engine passes them: the 17 import slots in, api_version and the 32 export
// slots out
static qboolean ConnectByValue (GetRefAPI_t get)
{
	refimport_retail_t	rri;
	refexport_retail_t	rre;

	if (!get)
	{
		fprintf (stderr, "kpreplay: %s has no GetRefAPI\n", opt.renderer);
		return false;
	}
	memcpy (&rri, &ri.Sys_Error, sizeof (rri));
	rre = get (rri);
	if (rre.api_version != REF_API_VERSION_RETAIL)
	{
		fprintf (stderr, "kpreplay: api_version %d (expected %d)\n", rre.api_version, REF_API_VERSION_RETAIL);
		return false;
	}
	memcpy (&re.Init, &rre.Init, sizeof (rre) - offsetof (refexport_retail_t, Init));
	re.AddFogBrush = NULL;		// slot 32: the original ref_gl leaves it uninitialised
	re.size = (int)REFEXPORT_SIZE_RETAIL;
	return true;
}

// loads the renderer library and connects as the session asks, as the engine does at start and at each load line
static qboolean Connect (void)
{
	GetRefAPIEx_t	get_ex;

	ref_lib = Host_LoadLibrary (opt.renderer);
	if (!ref_lib)
		return false;
	memset (&re, 0, sizeof (re));
	if (by_value)
	{
		if (!ConnectByValue ((GetRefAPI_t)Host_GetProcAddress (ref_lib, "GetRefAPI")))
			return false;
		Host_HookImports (ref_lib);
		return true;
	}
	get_ex = (GetRefAPIEx_t)Host_GetProcAddress (ref_lib, "GetRefAPIEx");
	if (!get_ex)
	{
		fprintf (stderr, "kpreplay: %s has no GetRefAPIEx\n", opt.renderer);
		return false;
	}
	re.size = rec_retail ? (int)REFEXPORT_SIZE_RETAIL : (int)sizeof (re);
	if (get_ex (&ri, &re) != REFEX_ABI)
	{
		fprintf (stderr, "kpreplay: the renderer declined GetRefAPIEx\n");
		return false;
	}
	RefEx_Clip (&re, (size_t)re.size);
	Host_HookImports (ref_lib);
	return true;
}

// the engine unloaded the renderer library and loaded it again (a video restart)
static void Reload (void)
{
	int	i;

	for (i = 0; i < MAX_POSED_MODELS; i++)
	{
		free (posed_models[i].points);
		free (posed_models[i].piece);
	}
	memset (posed_models, 0, sizeof (posed_models));
	Host_FreeLibrary (ref_lib);
	if (!Connect ())
	{
		Rec_CloseLog ();
		fflush (stdout);
		_Exit (REPLAY_USAGE);
	}
}

// the session the recording asks for, then the first connection
qboolean Play_Connect (const char *scratch)
{
	const char	*host = rec_lines[1];

	rec_retail = strstr (host, " api=retail") != NULL;
	if (!rec_retail && !strstr (host, " api=ex"))
	{
		fprintf (stderr, "kpreplay: %s names no entry point (api=retail or api=ex)\n", opt.recording);
		return false;
	}
	Imp_Init (&ri, scratch);
	if (rec_retail)
	{
		ri.size = (int)REFIMPORT_SIZE_RETAIL;
		ri.refdef_size = REFDEF_SIZE_RETAIL;
	}
	else
	{
		ri.size = (int)sizeof (ri);
		ri.caps = (unsigned)Rec_Flag (host, " caps=");
		ri.refdef_size = (int)sizeof (refdef_t);
	}
	by_value = rec_retail && sizeof (void *) == 4;
	if (!Connect ())
		return false;
	printf ("session: %s, caps %u, refdef_size %d%s\n", by_value ? "GetRefAPI by value" : rec_retail ?
		"GetRefAPIEx at retail level" : "GetRefAPIEx", ri.caps, ri.refdef_size, opt.guard ? ", guard pages" : "");
	return true;
}

// ---- the loop ----

static void ReadFloatState (const char *l)
{
	const char	*mxcsr = Rec_After (l, " mxcsr=");

	rec_cw = (unsigned short)strtoul (Rec_After (l, "cw="), NULL, 16);
	rec_mxcsr = mxcsr ? (unsigned)strtoul (mxcsr, NULL, 16) : 0;
	use_rec_fpu = true;
}

void Play_Recording (void)
{
	const char	*l;

	Host_KeepFloatState ();
	for (rec_line = 0; rec_line < rec_num_lines; rec_line++)
	{
		l = rec_lines[rec_line];
		if (RR_StartsWith (l, "i "))
			Rec_QueueImport (rec_line);
		else if (RR_StartsWith (l, "x "))
		{
			Play (l);
			counts.calls++;
			Rec_EndCall ();
		}
		else if (RR_StartsWith (l, "cvar "))
			Imp_CvarEvent (l);
		else if (RR_StartsWith (l, "fpu cw="))
			ReadFloatState (l);
		else if (!strcmp (l, "load"))
			Reload ();
		else
			ReadFrameData (l);
	}
}

void Play_Fault (const char *what)
{
	printf ("fault (%s) at line %d: %.120s\n", what, rec_line + 1,
		rec_line < rec_num_lines ? rec_lines[rec_line] : "(after the last line)");
	fflush (stdout);
	Rec_CloseLog ();
}
