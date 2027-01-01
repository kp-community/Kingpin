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

/*
 * gl_rworld.c: the world's vertex and index buffers, its programs, and the draws of its lightmapped surfaces.
 *
 * At map load every polygon of every surface but the warped ones goes into one static vertex buffer (rw_vbo: the 7 floats
 * of glpoly_t, the four style numbers, the lightmap's two axes), and its triangles into two static index buffers: rw_polys
 * with every polygon's triangles in the order RW_DrawSurface draws them, and rw_fans with each surface the buckets can
 * take as one fan.
 * While the world (or an opaque brush entity) is traversed, a surface the buckets take goes into a bucket for its
 * (texture, lightmap page) pair; any other lightmapped surface is deferred. At the end of the traversal (RW_Flush) the
 * deferred surfaces are drawn one at a time in the order met, then the buckets, each in one draw call that takes its
 * surfaces' triangles from rw_polys or rw_fans. A surface the traversal does not collect is drawn at once: by
 * RW_DrawSurface, or by RW_DrawFace for the alpha pass's faces and a brush entity's sky face.
 *
 * The programs:
 *  - the page variants, texture x lightmap page or the page alone (gl_lightmap 1), compute what the driver's fixed function
 *    computes (the prelude's kp_Fixed functions), so a face looks as fixed function draws it;
 *  - the flat variant draws a face in one colour, untextured (a brush entity's sky face), with the page variants' vertex
 *    stage;
 *  - the style variants (r_worldshader 1, map overlays) keep the lightmap as up to four raw style pages (one texture per style
 *    slot, in the atlas layout of the combined page) and the lightstyle values as uniforms, so a style change needs no upload.
 *    They light dynamic lights per pixel with Kingpin's own formula (R_AddDynamicLights in gl_light.c: squared falloff,
 *    octagonal truncated in-plane distance in lightmap texture space, per-channel saturation at 255, negative lights
 *    multiplicative, hue-preserving rescale above 255). A second style variant adds a texture's .props;
 *  - the sky's window reflection over a face, in the position form of the variant that drew the face;
 *  - the white triangle outlines of gl_showtris;
 *  - the sky box: its texture alone, unfogged;
 *  - the scene lights' pass over a face a page or style variant drew: one light program for each of the four, with
 *    that variant's colour and position, built with the shadow cells' depth program at the first frame that has lights.
 *
 * Warped faces, the sky box and the reflections' texture coordinates are written each frame into one stream (rw_frame).
 */
#define R_LOG_AREA	LA_MAP		// this file's prints are in this log area (R_Printf, gl_local.h)
#include <float.h>
#include <limits.h>
#include <stdint.h>

#include "gl_local.h"
#include "gl_core.h"
#include "gl_glstate.h"
#include "ref_shaders.h"
#include "gl_prof.h"
#include "gl_rwround.h"

#define RW_IBO_BYTES	(64 << 10)	// the reflections' index stream's least size
#define RW_FRAME_BYTES	(64 << 10)	// the frame stream's least size
#define RW_POLY_SLOTS	3			// index slots a vertex in rw_polys and rw_fans: room for every triangle of its polygon
#define WL_MAXLIGHTS	4			// lights per surface the style variants light; a surface with more is drawn with its CPU lightmap
#define WL_SLOTTEX(page, slot)	(wl_slottex[(page) * 4 + (slot)])	// the texture name of style slot `slot` (0 to 3) of lightmap page `page`

// a vertex of rw_vbo
typedef struct
{
	float	pos[3], tex_st[2], page_st[2];	// glpoly_t's 7 floats
	byte	styles[4];						// the surface's style numbers (254 first: fullbright, no light data)
	float	axis_s[3], axis_t[3];			// the lightmap's two axes (R_LightmapVecs)
} rwvertex_t;

#define RW_STRIDE		((int)sizeof (rwvertex_t))
#define RW_ST_STRIDE	(2 * (int)sizeof (float))	// a vertex of a reflection's texture coordinates in rw_frame
_Static_assert (sizeof (rwvertex_t) == 56, "a world vertex is 56 bytes");
// a frame stream vertex is no larger than a piece's vertex in the map's memory, so one surface's bytes fit an int
_Static_assert (sizeof (rwframevertex_t) <= VERTEXSIZE * sizeof (float), "a frame stream vertex fits in a map vertex");

// the world's own vertex data, at locations no world program reads for anything else
#define GLA_LM_STYLES	GLA_JOINTS
#define GLA_LM_LIGHTS	GLA_WEIGHTS
#define GLA_LM_AXIS_S	GLA_NORMAL
#define GLA_LM_AXIS_T	GLA_TANGENT
// the texture's and the page's coordinates, two floats read as a vec4 input: GL supplies r = 0 and q = 1, and q is
// interpolated as the fixed function interpolates it
#define GLA_RW_TEX_ST	GLA_MISC
#define GLA_RW_PAGE_ST	GLA_POSITION_3

_Static_assert (GLA_LM_STYLES == 7 && GLA_LM_LIGHTS == 8 && GLA_LM_AXIS_S == 2 && GLA_LM_AXIS_T == 12
	&& GLA_RW_TEX_ST == 9 && GLA_RW_PAGE_ST == 10, "the world programs' attribute locations are these numbers");

typedef enum {
	RW_PROG_PAGE,				// texture x lightmap page: the default look
	RW_PROG_PAGE_ONLY,			// the page alone (gl_lightmap 1)
	RW_PROG_FLAT,				// a face in one colour, untextured (a brush entity's sky face)
	RW_PROG_STYLES,				// the style pages with per-pixel dynamic lights
	RW_PROG_PROPS,				// the style variant with a texture's .props
	RW_PROG_REFLECT,			// the sky's window reflection over a page variant's face
	RW_PROG_REFLECT_STYLES,		// the same over a style variant's face
	RW_PROG_OUTLINE,			// gl_showtris: the triangles' outlines in white
	RW_PROG_SKY,				// the sky box: its texture alone, unfogged
	RW_PROG_LIGHT_PAGE,			// the scene's lights over a face the page variant drew
	RW_PROG_LIGHT_PAGE_ONLY,	// the same over the page-only variant's
	RW_PROG_LIGHT_STYLES,		// the same over the style variant's
	RW_PROG_LIGHT_PROPS,		// the same over the .props variant's
	RW_PROG_DEPTH,				// a shadow cell's depth
	RW_PROGS
} rwprog_t;

#define RW_BASE_PROGS	RW_PROG_LIGHT_PAGE		// the rows built at the start; the rest are built at the first lit frame

// how the page variants apply the lightmap page (u_page_mode)
typedef enum {
	RW_PAGE_TEXENV,				// as unit 1's texture environment: GL_MODULATE, or GL_REPLACE for the page alone
	RW_PAGE_ADD,				// GL_ADD: the page added to the texture (gl_saturatelighting)
	RW_PAGE_ADD_INTENSITY,		// GL_ADD on an intensity page (gl_monolightmap I): the page's alpha is added too
	RW_PAGE_OFF					// unit 1 off: the texture alone (r_fullbright)
} rwpagemode_t;

typedef struct
{
	glprog_t		prog;
	int				colour, strength;			// uniform handles: the page and flat variants' u_colour, the reflection's u_strength
	int				page_mode, page_has_alpha;	// the page variants' u_page_mode, the page-only one's u_page_has_alpha
	int				ls, dl, dc;					// the style variants' style table and lights
	int				rgb, env, eye;				// the .props variant's material and eye
	int				uniform_frame;				// r_framecount the style table and lights were last uploaded for
	const entity_t	*uniform_ent;				// and the brush entity (NULL: the world) the lights were made for
} rwvariant_t;

typedef struct
{
	msurface_t	*surf;
	int			next;				// next item of the bucket, -1 = end
} rw_item_t;

typedef struct
{
	int			texnum, lmtex;
	int			head, tail;
	const rm_wmat_t	*wm;			// the PROPS set: the material of the bucket's first surface (one texture, one .props)
} rw_bucket_t;

typedef struct
{
	rw_item_t	*items;
	int			nitems, itemcap;
	rw_bucket_t	*buckets;			// rw_maxbuckets of them
	int			nbuckets;
	int			*table;				// rw_hashmask + 1 slots: bucket index + 1, 0 = empty
	qboolean	polygon_order;		// triangles in rw_polys' order, as RW_DrawSurface draws them, not as fans from vertex 0
} rw_set_t;

static rwvariant_t	rw_var[RW_PROGS];

static glbuf_t		rw_vbo;				// every vertex of the world's polygons (rwvertex_t)
static glbuf_t		rw_polys;			// their triangles: RW_POLY_SLOTS index slots a vertex, a surface's from vbo_first's
static glbuf_t		rw_fans;			// the same slots: each surface the buckets can take as a fan from its first vertex, zeros for the rest
static glbuf_t		rw_lights;			// four dynamic light indices a vertex, for the style variants (WL_Queue)
static byte			*rw_light_idx;		// what rw_lights holds
static glbuf_t		rw_ibo;				// the reflections' index stream
static glbuf_t		rw_frame;			// the frame stream: warped faces and the sky box (rwframevertex_t), and the static
										// surfaces' reflection coordinates (RW_ST_STRIDE)
static const void	*rw_surfaces;		// the model's surface array the buffers were built for
static model_t		*rw_model;
static int			rw_nverts;

static rw_set_t		rw_page_set, rw_style_set, rw_props_set;	// the buckets of the page, style and .props variants
// the three sets, in the order RW_Flush draws them
static rw_set_t *const	rw_sets[] = { &rw_style_set, &rw_props_set, &rw_page_set };
#define RW_SETS			((int)(sizeof (rw_sets) / sizeof (rw_sets[0])))

// the runs of the draw being made: a bucket's surfaces (RW_BucketRuns: index counts and byte offsets) or a warped
// surface's pieces (RW_PieceRuns: vertex counts and first vertices)
static GLsizei		*rw_run_counts;
static const void	**rw_run_offsets;
static GLint		*rw_run_firsts;
static int			rw_maxruns;			// runs the arrays have room for (RW_RunRoom)

typedef enum
{
	RW_COLLECT_NONE,
	RW_COLLECT_WORLD,			// the world traversal
	RW_COLLECT_ENTITY			// an opaque brush entity's
} rwcollect_t;

static rwcollect_t	rw_active;			// the traversal whose buckets and deferred list are filling
static int			rw_maxbuckets;		// the buckets of a set: one for each surface the buckets can take
static unsigned		rw_hashshift, rw_hashmask;	// the sets' hash tables: 32 - the bits of a slot number, and the slots - 1
static int			wl_on;				// the style buckets collect this traversal

// whether the light and depth programs are built
typedef enum { RW_LIGHTS_UNTRIED, RW_LIGHTS_READY, RW_LIGHTS_FAILED } rwlightstate_t;

static const rlframe_t	*rw_light_frame;	// the frame's prepared lights the draws add; NULL: none
static rwlightstate_t	rw_light_programs;	// RW_LightPrograms' answer, once it has tried
static float			(*rw_surface_boxes)[6];	// each surface's box from its vertices, mins then maxs; NULL: none made
static int				rw_num_boxes;

typedef struct
{
	GLenum		func;					// GL_GREATER or GL_GEQUAL; 0: none
	float		ref;
} rw_alphatest_t;

static rw_alphatest_t	rw_alpha;		// the test last given to RW_AlphaTest: for the faces drawn or deferred next

// a draw with a page variant or the flat one, as RW_BeginPage sets it up
typedef struct
{
	rwprog_t		prog;			// a page variant, or RW_PROG_FLAT
	rwpagemode_t	page_mode;
	float			colour[4];		// u_colour, each part 0..1
	rw_alphatest_t	alpha;
	qboolean		blended;		// the face is drawn blended: its light pass adds light times the face's alpha
} rwpagedraw_t;

// a surface drawn at the end of the traversal (RW_Defer)
typedef struct
{
	msurface_t		*surf;
	const image_t	*image;				// its texture this frame
	rwdefer_t		kind;
	rw_alphatest_t	alpha;				// a fence's alpha test
} rw_deferred_t;

static rw_deferred_t	*rw_deferred;	// the traversal's deferred surfaces, in the order deferred
static int				rw_ndeferred, rw_maxdeferred;	// the faces on the list and its room (the model's surface count)
static rwrrect_t		*rw_footprints;	// for each surface of the model, the texels of the dynamic page its draw reads
static unsigned			*rw_cells;		// the cells of rw_round
static rwrround_t		rw_round;		// what the draws of the round being gathered read from the dynamic page
static int				rw_samples_frame = -1, rw_samples;	// the frame GL_SAMPLES was last read for, and its value
static int				*rw_page_frame;	// for each lightmap page, the frame a world draw last bound it (c_visible_lightmaps)

int		c_visible_lightmaps;		// the lightmap pages the world's draws bound this frame (r_speeds)

/* ---- style pages state ---- */
static int			wl_npages;
static int			wl_nbsppages;		// the BSP's pages; pages wl_nbsppages .. wl_npages - 1 belong to the map overlay
static GLuint		*wl_slottex;		// the style pages' texture names, 4 per lightmap page
static int			wl_ready;			// the style pages exist for the loaded map
static float		wl_ls[256 * 3];

static const glvattr_t rw_attrs[] = {
	{ GLA_POSITION, 3, GL_FLOAT, 0, offsetof (rwvertex_t, pos) },
	{ GLA_RW_TEX_ST, 2, GL_FLOAT, 0, offsetof (rwvertex_t, tex_st) },
	{ GLA_RW_PAGE_ST, 2, GL_FLOAT, 0, offsetof (rwvertex_t, page_st) },
	{ GLA_LM_STYLES, 4, GL_UNSIGNED_BYTE, 0, offsetof (rwvertex_t, styles) },
	{ GLA_LM_AXIS_S, 3, GL_FLOAT, 0, offsetof (rwvertex_t, axis_s) },
	{ GLA_LM_AXIS_T, 3, GL_FLOAT, 0, offsetof (rwvertex_t, axis_t) },
};
static const glvformat_t rw_format = { rw_attrs, sizeof (rw_attrs) / sizeof (rw_attrs[0]), RW_STRIDE };
static const glvattr_t rw_light_attrs[] = { { GLA_LM_LIGHTS, 4, GL_UNSIGNED_BYTE, 0, 0 } };
static const glvformat_t rw_light_format = { rw_light_attrs, 1, 4 };
static const glvattr_t rw_pos_attrs[] = { { GLA_POSITION, 3, GL_FLOAT, 0, offsetof (rwvertex_t, pos) } };
static const glvformat_t rw_pos_format = { rw_pos_attrs, 1, RW_STRIDE };
static const glvattr_t rw_st_attrs[] = { { GLA_RW_TEX_ST, 2, GL_FLOAT, 0, 0 } };
static const glvformat_t rw_st_format = { rw_st_attrs, 1, RW_ST_STRIDE };
static const glvattr_t rw_frame_attrs[] = {
	{ GLA_POSITION, 3, GL_FLOAT, 0, offsetof (rwframevertex_t, xyz) },
	{ GLA_RW_TEX_ST, 2, GL_FLOAT, 0, offsetof (rwframevertex_t, st) },
};
static const glvformat_t rw_frame_format = { rw_frame_attrs, 2, (int)sizeof (rwframevertex_t) };

/* ====================================================================================================================
 * the programs (shaders/world*.glsl)
 * ==================================================================================================================== */

static const struct
{
	const char	*name, *vs[3], *fs[5], *defines;	// the stages' source parts, NULL after the last
} rw_progtext[RW_PROGS] = {
	{ "world", { glsl_world_page_place_vert, glsl_world_page_vert },
		{ glsl_world_page_color_frag, glsl_world_page_frag }, "" },
	{ "world_lmonly", { glsl_world_page_place_vert, glsl_world_page_vert },
		{ glsl_world_page_color_frag, glsl_world_page_frag }, "#define WL_PAGE_ONLY 1\n" },
	{ "world_flat", { glsl_world_page_place_vert, glsl_world_page_vert }, { glsl_world_flat_frag }, "" },
	{ "world_styles", { glsl_world_styles_place_vert, glsl_world_styles_vert },
		{ glsl_world_styles_color_frag, glsl_world_styles_frag }, "" },
	{ "world_props", { glsl_world_styles_place_vert, glsl_world_styles_vert },
		{ glsl_world_styles_color_frag, glsl_world_styles_frag }, "#define WL_PROPS 1\n" },
	{ "world_reflect", { glsl_world_reflect_vert }, { glsl_world_reflect_frag }, "" },
	{ "world_reflect_styles", { glsl_world_reflect_vert }, { glsl_world_reflect_frag }, "#define OVER_STYLES 1\n" },
	{ "world_outline", { glsl_world_page_place_vert, glsl_world_page_vert }, { glsl_world_outline_frag }, "" },
	{ "world_sky", { glsl_world_page_place_vert, glsl_world_page_vert }, { glsl_world_sky_frag }, "" },
	{ "world_light", { glsl_world_page_place_vert, glsl_world_light_vert },
		{ glsl_world_page_color_frag, glsl_scene_lights_frag, glsl_world_light_form_fixed_frag, glsl_world_light_frag }, "" },
	{ "world_light_lmonly", { glsl_world_page_place_vert, glsl_world_light_vert },
		{ glsl_world_page_color_frag, glsl_scene_lights_frag, glsl_world_light_form_fixed_frag, glsl_world_light_frag },
		"#define WL_PAGE_ONLY 1\n" },
	{ "world_light_styles", { glsl_world_styles_place_vert, glsl_world_light_vert },
		{ glsl_world_styles_color_frag, glsl_scene_lights_frag, glsl_world_light_form_styles_frag, glsl_world_light_frag }, "" },
	{ "world_light_props", { glsl_world_styles_place_vert, glsl_world_light_vert },
		{ glsl_world_styles_color_frag, glsl_scene_lights_frag, glsl_world_light_form_styles_frag, glsl_world_light_frag },
		"#define WL_PROPS 1\n" },
	{ "world_depth", { glsl_world_depth_vert }, { glsl_world_depth_frag }, "" },
};

// builds row i and finds its uniforms; false when the driver cannot build it
static qboolean RW_BuildVariant (int i)
{
	char		defines[128];
	rwvariant_t	*v = &rw_var[i];

	Com_sprintf (defines, sizeof (defines), "#define MAX_DLIGHTS %d\n%s", MAX_DLIGHTS, rw_progtext[i].defines);
	if (!GLP_Build330Parts (&v->prog, rw_progtext[i].name, rw_progtext[i].vs, rw_progtext[i].fs, defines))
		return false;
	v->colour = GLP_Uniform (&v->prog, "u_colour");
	v->page_mode = GLP_Uniform (&v->prog, "u_page_mode");
	v->page_has_alpha = GLP_Uniform (&v->prog, "u_page_has_alpha");
	v->strength = GLP_Uniform (&v->prog, "u_strength");
	v->ls = GLP_Uniform (&v->prog, "u_ls");
	v->dl = GLP_Uniform (&v->prog, "u_dl");
	v->dc = GLP_Uniform (&v->prog, "u_dc");
	v->rgb = GLP_Uniform (&v->prog, "u_prgb");
	v->env = GLP_Uniform (&v->prog, "u_penv");
	v->eye = GLP_Uniform (&v->prog, "u_eye");
	v->uniform_frame = -1;
	v->uniform_ent = NULL;
	return true;
}

// builds the variants the world is drawn with; a driver that cannot build one cannot draw the world, so the renderer
// does not start
void RW_InitPrograms (void)
{
	int		i;

	for (i = 0; i < RW_BASE_PROGS; i++)
		if (!RW_BuildVariant (i))
			ri.Sys_Error (ERR_FATAL, "The OpenGL driver could not build the renderer's program %s. "
				"The driver's message is in the console log.", rw_progtext[i].name);
}

/* ==================================================================================================================== */

// whether dynamic lights light the surface: a texture's .props dlight on or off decides, and by default every surface
// but a specular one while gl_specular is on
qboolean RW_TakesDlights (const mtexinfo_t *ti)
{
	const rm_wmat_t	*w = ti->wmat;

	if (w->dlight == RMW_DLIGHT_AUTO)
		return !(gl_specular->value && w->spec && (ti->flags & SURF_SPECULAR));
	return w->dlight != RMW_DLIGHT_OFF;
}

// a surface the buckets take: one polygon in the buffer, lightmapped, neither blended nor alpha-tested
static qboolean RW_Batchable (const msurface_t *s)
{
	const glpoly_t	*p = s->polys;

	if (s->vbo_n <= 0 || (s->texinfo->flags & (SURF_NOLIGHTMAP | SURF_SEE_THROUGH)))
		return false;
	return !p->chain && !p->next && p->numverts >= 3;
}

// the style variants' rows and their light rows upload the style table and the dynamic lights again at their next draw
static void RW_ForgetStyleUniforms (void)
{
	static const rwprog_t	rows[] = { RW_PROG_STYLES, RW_PROG_PROPS, RW_PROG_LIGHT_STYLES, RW_PROG_LIGHT_PROPS };
	int		i;

	for (i = 0; i < (int)(sizeof (rows) / sizeof (rows[0])); i++)
	{
		rw_var[rows[i]].uniform_frame = -1;
		rw_var[rows[i]].uniform_ent = NULL;
	}
}

static void WL_Free (void)
{
	int		i;

	for (i = 0; wl_slottex && i < wl_npages * 4; i++)
		GL_DeleteTexture ((int)wl_slottex[i]);
	free (wl_slottex);
	wl_slottex = NULL;
	wl_npages = 0;
	wl_nbsppages = 0;
	wl_ready = 0;
	RW_ForgetStyleUniforms ();
}

// a table or stream of the map is too small for what a frame asks of it: logged once per map; what did not fit is
// drawn another way or not at all
static void RW_Report (const char *table)
{
	if (!KPLog_Once (LO_CLIENT_LEVEL, "world.table.full", 0))
		return;
	RLOG (LA_MAP, LL_WARN, "world.table.full", "map=%s table=%s", KPLOG_RQ (rw_model ? rw_model->name : ""), table);
}

static void RW_FreeSets (void)
{
	int		i;

	for (i = 0; i < RW_SETS; i++)
	{
		free (rw_sets[i]->buckets);
		free (rw_sets[i]->table);
		rw_sets[i]->buckets = NULL;
		rw_sets[i]->table = NULL;
		rw_sets[i]->nbuckets = 0;
	}
	rw_maxbuckets = 0;
}

// the sets' tables for count surfaces the buckets can take: count buckets (one at least), and a hash of at least twice
// as many slots
static void RW_SizeSets (int count)
{
	int		i, bits = 1;

	if (count < 1)
		count = 1;
	while ((1 << bits) < 2 * count)
		bits++;
	rw_maxbuckets = count;
	rw_hashshift = 32 - bits;
	rw_hashmask = (1u << bits) - 1;
	for (i = 0; i < RW_SETS; i++)
	{
		rw_sets[i]->buckets = (rw_bucket_t *)malloc ((size_t)count * sizeof (rw_bucket_t));
		rw_sets[i]->table = (int *)calloc ((size_t)rw_hashmask + 1, sizeof (int));
		if (!rw_sets[i]->buckets || !rw_sets[i]->table)
			Mod_NoMemory ();		// what is made so far goes with the next RW_Free
	}
}

void RW_Free (void)
{
	GLB_Free (&rw_vbo);
	GLB_Free (&rw_polys);
	GLB_Free (&rw_fans);
	GLB_Free (&rw_lights);
	GLB_Free (&rw_ibo);
	GLB_Free (&rw_frame);
	free (rw_light_idx);
	rw_light_idx = NULL;
	free (rw_deferred);
	rw_deferred = NULL;
	rw_ndeferred = rw_maxdeferred = 0;
	free (rw_footprints);
	rw_footprints = NULL;
	free (rw_cells);
	rw_cells = NULL;
	rw_round.cells = NULL;
	free (rw_page_frame);
	rw_page_frame = NULL;
	free (rw_surface_boxes);
	rw_surface_boxes = NULL;
	rw_num_boxes = 0;
	rw_light_frame = NULL;
	WL_Free ();
	RW_FreeSets ();
	rw_surfaces = NULL;
	rw_model = NULL;
	rw_nverts = 0;
	rw_active = RW_COLLECT_NONE;
}

// frees the buffers when they were built for m
void RW_FreeModel (model_t *m)
{
	if (m->surfaces && m->surfaces == rw_surfaces)
		RW_Free ();
}

void RW_Shutdown (void)
{
	int		i;

	RW_Free ();
	for (i = 0; i < RW_SETS; i++)
	{
		free (rw_sets[i]->items);
		rw_sets[i]->items = NULL;
		rw_sets[i]->itemcap = rw_sets[i]->nitems = 0;
	}
	free (rw_run_counts);
	free (rw_run_offsets);
	free (rw_run_firsts);
	rw_run_counts = NULL;
	rw_run_offsets = NULL;
	rw_run_firsts = NULL;
	rw_maxruns = 0;
	for (i = 0; i < RW_PROGS; i++)
		GLP_Free (&rw_var[i].prog);
	rw_light_programs = RW_LIGHTS_UNTRIED;
}

/* ====================================================================================================================
 * style pages
 * ==================================================================================================================== */

// raw style pages: create 0 = upload this surface's slots into the existing textures, 1 = copy them into the four
// buffers of its page; the slots up to the first unused style (255), as the other readers of the samples take them
static void WL_UploadSlots (msurface_t *s, int create, byte **pages)
{
	int		smax = (s->extents[0] >> 4) + 1, tmax = (s->extents[1] >> 4) + 1, size = smax * tmax;
	int		k, i, j, pagew, pageh;
	byte	*tmp = create ? NULL : R_LightmapScratch (size);

	LM_PageSize (&pagew, &pageh);

	for (k = 0; k < 4 && (s->samples ? s->styles[k] != 255 : k == 0); k++)
	{
		byte	*src = s->samples ? s->samples + k * size * 3 : NULL;
		byte	*dst;
		int		stride;

		if (create)
		{
			dst = pages[k] + ((size_t)s->light_t * pagew + s->light_s) * 4;
			stride = pagew * 4;
		}
		else
		{
			dst = tmp;
			stride = smax * 4;
		}
		for (i = 0; i < tmax; i++, dst += stride)
			for (j = 0; j < smax; j++)
			{
				if (src)
				{
					dst[j * 4 + 0] = src[(i * smax + j) * 3 + 2];
					dst[j * 4 + 1] = src[(i * smax + j) * 3 + 1];
					dst[j * 4 + 2] = src[(i * smax + j) * 3 + 0];
				}
				else
					dst[j * 4 + 0] = dst[j * 4 + 1] = dst[j * 4 + 2] = 255;
				dst[j * 4 + 3] = 255;
			}
		if (!create)
		{
			GL_SelectTexture (GL_TEXTURE1_SGIS);
			GL_BindExact (WL_SLOTTEX (s->lightmaptexturenum, k));
			qglTexSubImage2D (GL_TEXTURE_2D, 0, s->light_s, s->light_t, smax, tmax, GL_LIGHTMAP_FORMAT, GL_LIGHTMAP_TYPE, tmp);
			PROF_COUNT (PROFC_WL_LM_UPLOADS, 1);
		}
	}
}

// lightpaint rewrote surf->samples: the raw style pages follow
void WL_SurfaceChanged (msurface_t *s)
{
	if (wl_ready && RW_Batchable (s) && s->lightmaptexturenum > 0 && s->lightmaptexturenum < wl_npages && !(s->flags & SURF_OVL_GPU))
		WL_UploadSlots (s, 0, NULL);
}

// a raw style page's texture on unit 1: style slot k of page p, w x h texels of px
static void WL_SlotTexture (int p, int k, int w, int h, const byte *px)
{
	GL_SelectTexture (GL_TEXTURE1_SGIS);
	GL_BindExact (WL_SLOTTEX (p, k));
	qglTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	qglTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	qglTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GLC_CLAMP_TO_EDGE);
	qglTexParameterf (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GLC_CLAMP_TO_EDGE);
	qglTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_LIGHTMAP_FORMAT, GL_LIGHTMAP_TYPE, px);
}

// the raw style pages of the BSP's lightmap pages, one page at a time in four buffers: the pages are numbered in
// face order (the packer only moves forward, and a face without a lightmap keeps page 0), so the faces of page p
// come after those of the pages before it
static void WL_BspPages (model_t *m)
{
	byte		*pages[4];
	msurface_t	*s = m->surfaces, *end = m->surfaces + m->numsurfaces;
	int			p, k, pagew, pageh;

	LM_PageSize (&pagew, &pageh);
	for (k = 0; k < 4; k++)
	{
		pages[k] = (byte *)malloc ((size_t)pagew * pageh * 4);
		if (!pages[k])
		{
			while (k--)
				free (pages[k]);
			Mod_NoMemory ();
		}
	}
	for (p = 1; p < wl_nbsppages; p++)
	{
		for (k = 0; k < 4; k++)
			memset (pages[k], 0, (size_t)pagew * pageh * 4);
		for (; s < end && s->lightmaptexturenum <= p; s++)
			if (RW_Batchable (s) && s->lightmaptexturenum == p)
				WL_UploadSlots (s, 1, pages);
		for (k = 0; k < 4; k++)
			WL_SlotTexture (p, k, pagew, pageh, pages[k]);
		if (LM_OutOfVideoMemory ())
			break;
	}
	for (k = 0; k < 4; k++)
		free (pages[k]);
	if (p < wl_nbsppages)
		LM_NoVideoMemory ();
}

// the raw style pages of the map overlay's lightmap pages, after the BSP's
static void WL_OverlayPages (void)
{
	int		p, k;

	for (p = wl_nbsppages; p < wl_npages; p++)
	{
		for (k = 0; k < 4; k++)
		{
			int		w = 128, h = 128;
			byte	*px = OVL_SlotImage (p - wl_nbsppages, k, &w, &h);

			if (px)
			{
				WL_SlotTexture (p, k, w, h, px);
				free (px);
			}
			else
			{
				static const byte	black[4] = { 0, 0, 0, 255 };

				WL_SlotTexture (p, k, 1, 1, black);		// an empty style slot
			}
		}
		if (LM_OutOfVideoMemory ())
			LM_NoVideoMemory ();
	}
}

// the style variants' per-vertex light indices, none yet
static void WL_LightIndices (void)
{
	rw_light_idx = (byte *)malloc ((size_t)rw_nverts * 4);
	if (!rw_light_idx)
		Mod_NoMemory ();		// the buffers go with the next RW_Free
	memset (rw_light_idx, 255, (size_t)rw_nverts * 4);
	GLB_CreateDynamic (&rw_lights, GLC_ARRAY_BUFFER, rw_light_idx, rw_nverts * 4);
	GLV_BindBuffer (GLC_ARRAY_BUFFER, 0);
	if (LM_OutOfVideoMemory ())
		LM_NoVideoMemory ();
}

// a frame stamp for each lightmap page (c_visible_lightmaps) and the raw style pages (the map overlay's after the BSP's)
static void WL_Prepare (model_t *m)
{
	wl_nbsppages = LM_NumPages ();
	wl_npages = wl_nbsppages + OVL_NumPages (m);
	wl_slottex = (GLuint *)calloc ((size_t)wl_npages * 4, sizeof (GLuint));
	if (!wl_slottex)
		Mod_NoMemory ();		// the buffers go with the next RW_Free
	qglGenTextures (wl_npages * 4, wl_slottex);
	rw_page_frame = (int *)calloc ((size_t)wl_npages, sizeof (int));
	if (!rw_page_frame)
		Mod_NoMemory ();		// the buffers go with the next RW_Free
	WL_BspPages (m);
	WL_OverlayPages ();
	GL_SelectUnit0 ();		// the rest of the map load (the loading screen) draws on unit 0
	wl_ready = 1;
	r_logstats.map.lightmap_pages = wl_nbsppages - 1;	// gl_logstats.c
	r_logstats.map.overlay_pages = wl_npages > wl_nbsppages ? wl_npages - wl_nbsppages : 0;
	if (wl_npages > wl_nbsppages)
		R_Printf (PRINT_DEVELOPER, "world lighting: shader path (%d lightmap pages + %d of the map overlay x 4 style slots)\n", wl_nbsppages - 1, wl_npages - wl_nbsppages);
	else
		R_Printf (PRINT_DEVELOPER, "world lighting: shader path (%d lightmap pages x 4 style slots)\n", wl_npages - 1);
}

/* ====================================================================================================================
 * the buffers
 * ==================================================================================================================== */

// what the map's largest surfaces need of the streams and the run arrays
typedef struct
{
	int		static_verts;		// the most vertices of a surface in rw_vbo
	int		warped_verts;		// the most vertices of a warped surface, all its pieces
	int		warped_pieces;		// the most pieces of a warped surface
} rwsizes_t;

// the size of the reflections' index stream when the map's largest surface has verts vertices: room for all its
// triangles, RW_IBO_BYTES at least. The bytes fit an int: a vertex's indices take fewer bytes than the vertex does
// in the map's memory
static int RW_IndexBytes (int verts)
{
	int		bytes = verts * RW_POLY_SLOTS * (int)sizeof (unsigned);

	return bytes > RW_IBO_BYTES ? bytes : RW_IBO_BYTES;
}

// how many vertices surf has in the buffer: those of all its polygons, or 0 for warped surfaces
static int RW_SurfaceVertices (const msurface_t *surf)
{
	const glpoly_t	*p;
	int				n = 0;

	if (surf->flags & SURF_DRAWTURB)
		return 0;
	for (p = surf->polys; p; p = p->chain)
		if (p->numverts > 0)
			n += p->numverts;
	return n;
}

// how many vertices all of a warped surface's pieces have. RW_PieceRuns and EmitWaterPolys_ take the same pieces:
// each one on the next list, with its numverts as it is
int RW_WarpedVertices (const msurface_t *surf)
{
	const glpoly_t	*p;
	int				n = 0;

	for (p = surf->polys; p; p = p->next)
		n += p->numverts;
	return n;
}

// how many pieces a warped surface has
static int RW_PieceCount (const msurface_t *surf)
{
	const glpoly_t	*p;
	int				n = 0;

	for (p = surf->polys; p; p = p->next)
		n++;
	return n;
}

// how many indices surf's triangles take
static int RW_IndexCount (const msurface_t *surf)
{
	const glpoly_t	*p;
	int				n = 0;

	for (p = surf->polys; p; p = p->chain)
		if (p->numverts >= 3)
			n += (p->numverts - 2) * 3;
	return n;
}

// how many vertices the buffer needs for the count surfaces of m, or -1 when that is more than RW_Build takes; fills
// sizes either way
static int RW_CountVertices (const model_t *m, int count, rwsizes_t *sizes)
{
	long long	total = 0;
	int			i, n;

	memset (sizes, 0, sizeof (*sizes));
	for (i = 0; i < count; i++)
	{
		const msurface_t	*s = &m->surfaces[i];

		n = RW_SurfaceVertices (s);
		total += n;
		sizes->static_verts = n > sizes->static_verts ? n : sizes->static_verts;
		if (!(s->flags & SURF_DRAWTURB))
			continue;
		n = RW_WarpedVertices (s);
		sizes->warped_verts = n > sizes->warped_verts ? n : sizes->warped_verts;
		n = RW_PieceCount (s);
		sizes->warped_pieces = n > sizes->warped_pieces ? n : sizes->warped_pieces;
	}
	return total > INT_MAX / RW_STRIDE ? -1 : (int)total;
}

// surf's triangles at idx, numbered from first: (i - 1, i, 0) for each polygon, llvmpipe's split of a GL_POLYGON, so a
// polygon drawn here covers the pixels fixed function covered
static void RW_PolygonIndices (const msurface_t *surf, unsigned first, unsigned *idx)
{
	const glpoly_t	*p;
	int				v;

	for (p = surf->polys; p; p = p->chain)
	{
		if (p->numverts <= 0)
			continue;
		for (v = 2; v < p->numverts; v++)
		{
			*idx++ = first + v - 1;
			*idx++ = first + v;
			*idx++ = first;
		}
		first += p->numverts;
	}
}

// surf's triangles at idx as a fan (0, j, j + 1): a surface the buckets take has one polygon
static void RW_FanIndices (const msurface_t *surf, unsigned *idx)
{
	int		j, k = 0;

	for (j = 1; j < surf->vbo_n - 1; j++)
	{
		idx[k++] = surf->vbo_first;
		idx[k++] = surf->vbo_first + j;
		idx[k++] = surf->vbo_first + j + 1;
	}
}

// surf's vertices at o: the polygon's 7 floats, the style numbers (254 first: fullbright, no light data), the
// lightmap's axes
static void RW_Vertices (const msurface_t *surf, rwvertex_t *o)
{
	float			(*axes)[4] = R_LightmapVecs (surf);
	const glpoly_t	*p;
	int				v;

	for (p = surf->polys; p; p = p->chain)
		for (v = 0; v < p->numverts; v++, o++)
		{
			memcpy (o->pos, p->verts[v], sizeof (o->pos));
			memcpy (o->tex_st, p->verts[v] + 3, sizeof (o->tex_st));
			memcpy (o->page_st, p->verts[v] + 5, sizeof (o->page_st));
			if (surf->samples)
				memcpy (o->styles, surf->styles, sizeof (o->styles));
			else
			{
				o->styles[0] = 254;
				o->styles[1] = o->styles[2] = o->styles[3] = 255;
			}
			memcpy (o->axis_s, axes[0], sizeof (o->axis_s));
			memcpy (o->axis_t, axes[1], sizeof (o->axis_t));
		}
}

// fills the static buffers from m's count surfaces: each surface's vertices, its triangles from slot RW_POLY_SLOTS *
// vbo_first, and in rw_fans a fan for each surface the buckets can take. Returns how many surfaces those are, and
// their vertices in bucket_verts
static int RW_FillBuffers (model_t *m, int count, int total, int *bucket_verts)
{
	int			index_bytes = total * RW_POLY_SLOTS * (int)sizeof (unsigned);	// rw_polys' and rw_fans' size
	rwvertex_t	*vb = (rwvertex_t *)malloc ((size_t)total * sizeof (rwvertex_t));
	unsigned	*ib = (unsigned *)calloc (1, (size_t)index_bytes);
	unsigned	*fans = (unsigned *)calloc (1, (size_t)index_bytes);
	int			i, first = 0, batchable = 0;

	if (!vb || !ib || !fans)
	{
		free (vb);
		free (ib);
		free (fans);
		Mod_NoMemory ();
	}
	*bucket_verts = 0;
	for (i = 0; i < count; i++)
	{
		msurface_t	*s = &m->surfaces[i];

		s->vbo_first = first;
		s->vbo_n = RW_SurfaceVertices (s);
		if (s->vbo_n <= 0)
			continue;
		RW_Vertices (s, vb + first);
		RW_PolygonIndices (s, (unsigned)s->vbo_first, ib + (size_t)s->vbo_first * RW_POLY_SLOTS);
		first += s->vbo_n;
		if (!RW_Batchable (s))
			continue;
		RW_FanIndices (s, fans + (size_t)s->vbo_first * RW_POLY_SLOTS);
		batchable++;
		*bucket_verts += s->vbo_n;
	}
	GLB_CreateStatic (&rw_vbo, GLC_ARRAY_BUFFER, vb, total * RW_STRIDE);
	GLB_CreateStatic (&rw_polys, GLC_ELEMENT_ARRAY_BUFFER, ib, index_bytes);
	GLB_CreateStatic (&rw_fans, GLC_ELEMENT_ARRAY_BUFFER, fans, index_bytes);
	free (vb);
	free (ib);
	free (fans);
	return batchable;
}

// the texels of the dynamic page (pagew x pageh) surf's draw reads; the whole page when a coordinate is not a number
static rwrrect_t RW_SurfaceFootprint (const msurface_t *surf, int pagew, int pageh)
{
	rwrcoords_t		c = { FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX };
	rwrrect_t		whole = { 0, 0, pagew, pageh };
	const glpoly_t	*p;
	int				v;

	for (p = surf->polys; p; p = p->chain)
		for (v = 0; v < p->numverts; v++)
		{
			float	s = p->verts[v][5], t = p->verts[v][6];

			if (isnan (s) || isnan (t))
				return whole;
			c.s0 = s < c.s0 ? s : c.s0;
			c.s1 = s > c.s1 ? s : c.s1;
			c.t0 = t < c.t0 ? t : c.t0;
			c.t1 = t > c.t1 ? t : c.t1;
		}
	return RWR_Footprint (c, pagew, pageh);
}

// what the rounds of the deferred draws need: each surface's footprint in the dynamic page, and a round's cells
static void RW_PrepareRounds (const model_t *m, int count)
{
	int		i, pagew, pageh, words;

	LM_PageSize (&pagew, &pageh);
	words = RWR_CellWords (pagew, pageh);
	rw_footprints = (rwrrect_t *)malloc ((size_t)count * sizeof (rwrrect_t));
	rw_cells = words ? (unsigned *)malloc ((size_t)words * sizeof (unsigned)) : NULL;
	if (!rw_footprints || (words && !rw_cells))
		Mod_NoMemory ();		// the buffers go with the next RW_Free
	for (i = 0; i < count; i++)
		rw_footprints[i] = RW_SurfaceFootprint (&m->surfaces[i], pagew, pageh);
	RWR_Start (&rw_round, rw_cells, pagew, pageh);
}

// surf's box from the vertices of its polygons, mins then maxs; empty for a surface with none
static void RW_SurfaceBox (const msurface_t *surf, float *box)
{
	const glpoly_t	*p;
	int				v, axis;

	for (axis = 0; axis < 3; axis++)
	{
		box[axis] = FLT_MAX;
		box[3 + axis] = -FLT_MAX;
	}
	for (p = surf->polys; p; p = p->chain)
		for (v = 0; v < p->numverts; v++)
			for (axis = 0; axis < 3; axis++)
			{
				box[axis] = p->verts[v][axis] < box[axis] ? p->verts[v][axis] : box[axis];
				box[3 + axis] = p->verts[v][axis] > box[3 + axis] ? p->verts[v][axis] : box[3 + axis];
			}
}

// each of m's count surfaces' box, for the light passes to leave out the surfaces no light reaches; without memory for
// them every surface counts as reached
static void RW_SurfaceBoxes (const model_t *m, int count)
{
	int		i;

	if (count <= 0 || (size_t)count > SIZE_MAX / sizeof (*rw_surface_boxes))
		return;
	rw_surface_boxes = (float (*)[6])malloc ((size_t)count * sizeof (*rw_surface_boxes));
	if (!rw_surface_boxes)
		return;
	rw_num_boxes = count;
	for (i = 0; i < count; i++)
		RW_SurfaceBox (&m->surfaces[i], rw_surface_boxes[i]);
}

// room in the run arrays for count runs: RW_Build asks for the map's batchable surfaces and the most pieces of a
// warped surface, RW_BucketRuns for a frame's items. They only grow, and RW_Shutdown frees them
static void RW_RunRoom (int count)
{
	if (count <= rw_maxruns)
		return;
	rw_maxruns = count;
	rw_run_counts = (GLsizei *)R_Realloc (rw_run_counts, (size_t)count * sizeof (GLsizei), "RW_RunRoom");
	rw_run_offsets = (const void **)R_Realloc (rw_run_offsets, (size_t)count * sizeof (void *), "RW_RunRoom");
	rw_run_firsts = (GLint *)R_Realloc (rw_run_firsts, (size_t)count * sizeof (GLint), "RW_RunRoom");
}

// makes the two per-frame streams with room for the map's largest surface: the reflections' indices and the frame
// stream
static void RW_MakeStreams (const rwsizes_t *sizes)
{
	int		frame = RW_FRAME_BYTES;

	if (sizes->static_verts * RW_ST_STRIDE > frame)
		frame = sizes->static_verts * RW_ST_STRIDE;
	if (sizes->warped_verts * (int)sizeof (rwframevertex_t) > frame)
		frame = sizes->warped_verts * (int)sizeof (rwframevertex_t);
	if (!GLB_TryCreateStream (&rw_ibo, GLC_ELEMENT_ARRAY_BUFFER,
			RW_IndexBytes (sizes->static_verts > sizes->warped_verts ? sizes->static_verts : sizes->warped_verts))
		|| !GLB_TryCreateStream (&rw_frame, GLC_ARRAY_BUFFER, frame))
		Mod_NoMemory ();
}

// the world's buffers for model m; with none the world is not drawn and the reason is logged. The streams are made
// first: warped faces and the sky are drawn from them either way
void RW_Build (model_t *m)
{
	int			count = m->numsurfaces + m->numovlsurfaces;		// the BSP faces, then the map overlay's surfaces
	int			total, batchable, bucket_verts;
	rwsizes_t	sizes;
	double		bytes;
	const char	*why = NULL;

	RW_Free ();
	rw_surfaces = m->surfaces;
	rw_model = m;
	total = RW_CountVertices (m, count, &sizes);
	RW_MakeStreams (&sizes);
	RW_RunRoom (sizes.warped_pieces);
	if (total < 0)
		why = "too many vertices";
	else if (!total)
		why = "no surface to draw";
	if (why)
	{
		RLOG (LA_MAP, LL_WARN, "world.buffer.none", "map=%s why=%s", KPLOG_RQ (m->name), KPLOG_RQ (why));
		return;
	}
	rw_deferred = (rw_deferred_t *)malloc ((size_t)count * sizeof (rw_deferred_t));
	if (!rw_deferred)
		Mod_NoMemory ();		// the buffers go with the next RW_Free
	rw_maxdeferred = count;
	RW_PrepareRounds (m, count);
	batchable = RW_FillBuffers (m, count, total, &bucket_verts);
	RW_SurfaceBoxes (m, count);
	RW_RunRoom (batchable);
	GLV_BindBuffer (GLC_ARRAY_BUFFER, 0);
	GLV_BindBuffer (GLC_ELEMENT_ARRAY_BUFFER, 0);
	if (LM_OutOfVideoMemory ())
		LM_NoVideoMemory ();
	RW_SizeSets (batchable);
	rw_nverts = total;
	WL_LightIndices ();
	bytes = (double)rw_vbo.size + rw_polys.size + rw_fans.size + rw_lights.size + rw_ibo.size + rw_frame.size;
	r_logstats.map.world_surfs = batchable;	// gl_logstats.c
	r_logstats.map.world_verts = total;
	r_logstats.map.world_bytes = bytes;
	R_Printf (PRINT_DEVELOPER, "world vertex buffer: %d surfaces, %d vertices the buckets take; %d vertices, %.2f MB of buffers in all\n",
		batchable, bucket_verts, total, bytes / 1048576.0);
	WL_Prepare (m);
}

// the style buckets for this frame? (the original cvars that select other lightmap paths keep their meaning)
static int WL_Mode (void)
{
	if (!wl_ready || gl_lightmap->value || gl_saturatelighting->value || r_fullbright->value || gl_monolightmap->string[0] != '0' || !gl_dynamic->value)
		return 0;
	// chosen by the player, or needed by this map's overlay (which only draws through the style variants)
	return (r_worldshader && r_worldshader->value) || (r_worldmodel && r_worldmodel->numovlsurfaces);
}

// the map overlay is drawn while this holds (the style pages exist for the map and are selected this frame)
qboolean RW_OverlayPathOn (void)
{
	return WL_Mode ();
}

qboolean RW_WorldShaderReady (void)
{
	return wl_ready;
}

// no changed style slot: the surface draws from the combined static page
qboolean RW_Plain (const msurface_t *surf)
{
	int		map;

	for (map = 0; map < MAXLIGHTMAPS && surf->styles[map] != 255; map++)
		if (r_newrefdef.lightstyles[surf->styles[map]].white != surf->cached_light[map])
			return false;
	return true;
}

// per surface: can the style variants take it? fills the four light indices
static qboolean WL_Lights (msurface_t *surf, byte idx[4])
{
	int		n = 0, i;

	idx[0] = idx[1] = idx[2] = idx[3] = 255;
	if (surf->dlightframe != r_framecount || !r_newrefdef.num_dlights)
		return true;
	if (!RW_TakesDlights (surf->texinfo))
		return true;		// R_AddDynamicLights skips these
	for (i = 0; i < r_newrefdef.num_dlights; i++)
	{
		if (!(surf->dlightbits & (1u << i)))
			continue;
		if (n == WL_MAXLIGHTS)
			return false;
		idx[n++] = (byte)i;
	}
	return true;
}

// the style variants take a surface lit by a dynamic light, or whose first changed style is a switchable or constant
// one (0, 32..255). One whose first changed style is animated (1..31) keeps its CPU lightmap: that is drawn from the
// shared dynamic page, whose texels around a narrow surface darken its edges, and the style pages would not
static qboolean WL_TakesSurface (const msurface_t *surf)
{
	int		map;

	if (surf->dlightframe == r_framecount)
		return true;
	for (map = 0; map < MAXLIGHTMAPS && surf->styles[map] != 255; map++)
		if (r_newrefdef.lightstyles[surf->styles[map]].white != surf->cached_light[map])
			break;
	if (map == MAXLIGHTMAPS || surf->styles[map] == 255)
		return false;										// plain
	return surf->styles[map] >= 32 || surf->styles[map] == 0;
}

// a lightmapped surface takes the PROPS program when its texture's .props changed a value the shader holds (lighting rgb,
// specular / roughness, env), or made an opaque surface alpha-tested (alpha = mask)
static qboolean WL_PropsSurface (const rm_wmat_t *w)
{
	return (w->differs & RMW_D_SHADER) || ((w->differs & RMW_D_ALPHA) && w->alpha == RMW_ALPHA_MASK);
}

// the first WL_MAXLIGHTS lights of the surface (the PROPS program takes the surface with more lights too)
static void WL_LightsAny (msurface_t *surf, byte idx[4])
{
	int		n = 0, i;

	idx[0] = idx[1] = idx[2] = idx[3] = 255;
	if (surf->dlightframe != r_framecount || !r_newrefdef.num_dlights || !RW_TakesDlights (surf->texinfo))
		return;
	for (i = 0; i < r_newrefdef.num_dlights && n < WL_MAXLIGHTS; i++)
		if (surf->dlightbits & (1u << i))
			idx[n++] = (byte)i;
}

// the slot of (texture, lightmap page) in a set's hash table, where the search for its bucket starts
static unsigned RW_Slot (int texnum, int lmtex)
{
	return ((unsigned)texnum * 2654435761u + (unsigned)lmtex * 40503u) >> rw_hashshift;
}

// the bucket of (texture, lightmap page) in the set, found by open addressing, or made with wm as its material;
// -1 when it is not there and the set is full
static int RW_Bucket (rw_set_t *set, int texnum, int lmtex, const rm_wmat_t *wm)
{
	unsigned	slot;
	int			b;

	for (slot = RW_Slot (texnum, lmtex); (b = set->table[slot] - 1) >= 0; slot = (slot + 1) & rw_hashmask)
		if (set->buckets[b].texnum == texnum && set->buckets[b].lmtex == lmtex)
			return b;
	if (set->nbuckets == rw_maxbuckets)
	{
		RW_Report ("buckets");
		return -1;
	}
	b = set->nbuckets++;
	set->buckets[b].texnum = texnum;
	set->buckets[b].lmtex = lmtex;
	set->buckets[b].head = set->buckets[b].tail = -1;
	set->buckets[b].wm = wm;
	set->table[slot] = b + 1;
	return b;
}

// the surface at the end of bucket b's list
static void RW_Append (rw_set_t *set, int b, msurface_t *surf)
{
	if (set->nitems == set->itemcap)
	{
		set->itemcap = set->itemcap ? set->itemcap * 2 : 4096;
		set->items = (rw_item_t *)R_Realloc (set->items, set->itemcap * sizeof (rw_item_t), "RW_Append");
	}
	set->items[set->nitems].surf = surf;
	set->items[set->nitems].next = -1;
	if (set->buckets[b].tail >= 0)
		set->items[set->buckets[b].tail].next = set->nitems;
	else
		set->buckets[b].head = set->nitems;
	set->buckets[b].tail = set->nitems;
	set->nitems++;
}

// takes the surface into a style bucket and stamps it with the frame (RW_DrawnByStyles); false: the caller draws it with
// its CPU lightmap
qboolean WL_Queue (msurface_t *surf, image_t *image)
{
	rw_set_t	*set;
	byte		light_idx[4], *vert_idx;
	int			bucket, vertnum;
	int			lm_page = surf->lightmaptexturenum;

	if (!wl_on || !RW_Batchable (surf) || lm_page <= 0 || lm_page >= wl_npages || (surf->flags & SURF_RECACHE))
		return false;

	if (WL_PropsSurface (surf->texinfo->wmat))
	{
		set = &rw_props_set;
		WL_LightsAny (surf, light_idx);
	}
	else if (surf->flags & SURF_OVL_GPU)
	{
		// no CPU lightmap for it: the style variants take it whatever lights it has
		if (surf->dlightframe != r_framecount && RW_Plain (surf))
			return false;
		set = &rw_style_set;
		WL_LightsAny (surf, light_idx);
	}
	else
	{
		set = &rw_style_set;
		if (!WL_TakesSurface (surf) || !WL_Lights (surf, light_idx))
			return false;
	}

	// the surface's light indices, per vertex, uploaded only when they changed
	vert_idx = rw_light_idx + (size_t)surf->vbo_first * 4;
	if (memcmp (vert_idx, light_idx, 4))
	{
		for (vertnum = 0; vertnum < surf->vbo_n; vertnum++)
			memcpy (vert_idx + vertnum * 4, light_idx, 4);
		GLB_Update (&rw_lights, surf->vbo_first * 4, surf->vbo_n * 4, vert_idx);
	}

	bucket = RW_Bucket (set, image->texnum, lm_page, surf->texinfo->wmat);
	if (bucket < 0)
		return false;
	RW_Append (set, bucket, surf);
	surf->styles_frame = r_framecount;

	c_brush_polys++;
	PROF_COUNT (PROFC_WL_SURFS, 1);
	if (rw_active == RW_COLLECT_ENTITY)
		PROF_COUNT (PROFC_WL_ENT_SURFS, 1);
	return true;
}

/* ==================================================================================================================== */

// empties set S: its buckets, its items and the hash slots its buckets took
static void RW_Clear (rw_set_t *S)
{
	int		b;

	for (b = 0; b < S->nbuckets; b++)
	{
		unsigned	h = RW_Slot (S->buckets[b].texnum, S->buckets[b].lmtex);

		while (S->table[h] != b + 1)
			h = (h + 1) & rw_hashmask;
		S->table[h] = 0;
	}
	S->nbuckets = 0;
	S->nitems = 0;
}

// starts collecting a traversal. A brush entity's page buckets are drawn in rw_polys' triangle order and the world's as
// fans: the order decides edge pixels on llvmpipe, and the test pictures were made with these
static void RW_Collect (rwcollect_t active)
{
	rw_active = active;
	wl_on = WL_Mode ();
	rw_ndeferred = 0;
	RW_Clear (&rw_page_set);
	RW_Clear (&rw_style_set);
	RW_Clear (&rw_props_set);
	rw_page_set.polygon_order = active == RW_COLLECT_ENTITY;
}

// collects the world traversal's surfaces (nothing with gl_lightmap: every surface is then drawn at once)
void RW_Begin (void)
{
	if (rw_vbo.id && !gl_lightmap->value && rw_surfaces == r_worldmodel->surfaces)
		RW_Collect (RW_COLLECT_WORLD);
}

// an opaque brush entity (door, lift): its surfaces go into buckets, drawn by RW_Flush with the entity's model matrix
// (none with gl_lightmap: every surface is then drawn at once)
void RW_BeginEntity (void)
{
	if (rw_vbo.id && !gl_lightmap->value && rw_surfaces == r_worldmodel->surfaces && !rw_active
		&& !(currententity->flags & RF_TRANSLUCENT) && !(currententity->renderfx2 & RF2_SURF_ALPHA))
		RW_Collect (RW_COLLECT_ENTITY);
}

// takes the surface into its page bucket while a traversal is collected; false: the caller defers it or draws it
qboolean RW_Add (msurface_t *surf, image_t *image, int lmtex)
{
	int		b;

	if (!rw_active || !RW_Batchable (surf))
		return false;
	b = RW_Bucket (&rw_page_set, image->texnum, lmtex, surf->texinfo->wmat);
	if (b < 0)
		return false;
	RW_Append (&rw_page_set, b, surf);
	PROF_COUNT (PROFC_WORLD_BATCHED, 1);
	return true;
}

// inside a legacy bracket, puts back what fixed-function code expects (no program, vertex array 0, no arrays or
// buffers); true when it did
static qboolean RW_LegacyReset (void)
{
	if (GLV_LegacyDepth () <= 0)
		return false;
	GLV_Reset ();
	return true;
}

// the material of a PROPS bucket, its environment image on unit 5; true when its alpha test is on, which the caller turns
// off after the draw
static qboolean WL_BucketProps (rwvariant_t *v, const rm_wmat_t *w)
{
	float		env[4];
	image_t		*ei;

	GLP_Set3fv (&v->prog, v->rgb, w->rgb);
	ei = w->env == 2 ? w->env_image : w->env == 1 ? env_refl_image : NULL;
	env[0] = (ei && (w->differs & RMW_D_ENV)) ? w->env_strength : 0;		// the environment term only where the .props asks for it
	env[1] = (w->spec && (w->differs & RMW_D_SPEC)) ? 1.0f : 0;
	{
		float	a = w->roughness < 0.05f ? 0.05f : w->roughness, n;

		a *= a;
		n = 2.0f / (a * a) - 2.0f;			// Blinn-Phong exponent of roughness^2 (as the models)
		env[2] = n < 2.0f ? 2.0f : n > 1024.0f ? 1024.0f : n;
	}
	env[3] = 0;
	GLP_Set4fv (&v->prog, v->env, env);
	if (ei && env[0] > 0)
		GL_BindUnit (5, ei->texnum);
	if (w->alpha != RMW_ALPHA_MASK)
		return false;
	GLE_AlphaTest (&v->prog, GL_GEQUAL, w->alpha_value);
	return true;
}

// room for bytes of indices in the reflections' stream, or NULL when it has none (reported)
static unsigned *RW_Indices (int bytes, int *off)
{
	unsigned	*idx = (unsigned *)GLB_StreamAlloc (&rw_ibo, bytes, 4, off);

	if (!idx)
		RW_Report ("index stream");
	return idx;
}

// run n of the run arrays is surf's triangles. A run fits rw_polys and rw_fans alike: a surface's triangles start at
// the same slot in both
static void RW_SetRun (int n, const msurface_t *surf)
{
	rw_run_counts[n] = RW_IndexCount (surf);
	rw_run_offsets[n] = (const void *)((size_t)surf->vbo_first * RW_POLY_SLOTS * sizeof (unsigned));
}

// the first n runs of the run arrays for GLV_MultiDraw, held until the arrays are filled again
static glvruns_t RW_RunList (int n)
{
	glvruns_t	runs;

	runs.counts = rw_run_counts;
	runs.offsets = rw_run_offsets;
	runs.firsts = NULL;
	runs.num_runs = n;
	return runs;
}

// bucket's surfaces as runs, a run a surface in the bucket's order
static glvruns_t RW_BucketRuns (const rw_set_t *S, const rw_bucket_t *bucket)
{
	int		it, n = 0;

	RW_RunRoom (S->nitems);
	for (it = bucket->head; it >= 0; it = S->items[it].next, n++)
		RW_SetRun (n, S->items[it].surf);
	return RW_RunList (n);
}

// a warped surface's pieces as runs for GLV_MultiDraw, a fan a piece in the next list's order, numbered from the
// surface's first vertex in the frame stream, held until the run arrays are filled again
static glvruns_t RW_PieceRuns (const msurface_t *surf)
{
	glvruns_t		runs;
	const glpoly_t	*p;
	int				n = 0, first = 0;

	for (p = surf->polys; p; p = p->next, n++)
	{
		rw_run_firsts[n] = first;
		rw_run_counts[n] = p->numverts;
		first += p->numverts;
	}
	runs.counts = rw_run_counts;
	runs.offsets = NULL;
	runs.firsts = rw_run_firsts;
	runs.num_runs = n;
	return runs;
}

void RW_CountPage (int page)
{
	if (page < 0 || page >= wl_npages || rw_page_frame[page] == r_framecount)
		return;
	rw_page_frame[page] = r_framecount;
	c_visible_lightmaps++;
}

// binds bucket b's textures for prog: its texture, and its lightmap page or that page's four style slots
static void RW_BindBucket (const rw_bucket_t *b, rwprog_t prog)
{
	int		slot;

	RW_CountPage (b->lmtex);

	GL_MBind (GL_TEXTURE0_SGIS, b->texnum);
	if (prog == RW_PROG_PAGE)
	{
		GL_MBind (GL_TEXTURE1_SGIS, LM_Texture (b->lmtex));
		return;
	}
	GL_MBind (GL_TEXTURE1_SGIS, WL_SLOTTEX (b->lmtex, 0));
	for (slot = 1; slot < 4; slot++)
		GL_BindUnit (1 + slot, WL_SLOTTEX (b->lmtex, slot));
}

// draws the bucket's runs in one call with row's program: prog's own row, or its light row. The textures and streams
// are prog's; the indices come from rw_polys for a set in polygon order, else from rw_fans
static void RW_DrawBucket (const rw_set_t *S, const rw_bucket_t *bucket, rwprog_t prog, rwprog_t row, const glvruns_t *runs)
{
	rwvariant_t		*v = &rw_var[row];
	const glbuf_t	*index_buffer = S->polygon_order ? &rw_polys : &rw_fans;
	qboolean		tested = false;

	RW_BindBucket (bucket, prog);
	if (prog == RW_PROG_PROPS)
		tested = WL_BucketProps (v, bucket->wm);
	GLV_SetStream (&rw_format, &rw_vbo, 0);
	if (prog != RW_PROG_PAGE)
		GLV_SetStream (&rw_light_format, &rw_lights, 0);
	GLV_MultiDraw (GL_TRIANGLES, GL_UNSIGNED_INT, index_buffer, runs);
	if (row == prog)
		PROF_COUNT (PROFC_WORLD_DRAWS, 1);
	if (tested)
		GLE_AlphaTest (&v->prog, 0, 0);
}

// draws the set's buckets with the bound variant prog, one draw call each
static void RW_DrawSet (const rw_set_t *S, rwprog_t prog)
{
	int		b;

	for (b = 0; b < S->nbuckets; b++)
	{
		glvruns_t	runs = RW_BucketRuns (S, &S->buckets[b]);

		RW_DrawBucket (S, &S->buckets[b], prog, prog, &runs);
	}
}

// the frame's dynamic lights as the style variants read them: origins in the space of the surfaces drawn (a brush entity's
// own space, see R_DlightOrigin), radius, colour and the sign flag
static void WL_LightArrays (float *dl, float *dc)
{
	int		i;

	memset (dl, 0, MAX_DLIGHTS * 4 * sizeof (float));
	memset (dc, 0, MAX_DLIGHTS * 4 * sizeof (float));
	for (i = 0; i < r_newrefdef.num_dlights; i++)
	{
		const dlight_t	*l = &r_newrefdef.dlights[i];

		R_DlightOrigin (l, &dl[i * 4]);
		dl[i * 4 + 3] = l->intensity;
		dc[i * 4 + 0] = l->color[0];
		dc[i * 4 + 1] = l->color[1];
		dc[i * 4 + 2] = l->color[2];
		dc[i * 4 + 3] = (l->color[0] < 0 || l->color[1] < 0 || l->color[2] < 0) ? 1.0f : 0.0f;
	}
}

// a style variant's eye, and its style table and lights: the table holds for the whole frame, the lights for the frame and
// the brush entity (or the world) drawn
static void WL_FrameUniforms (rwvariant_t *v)
{
	int			i;
	float		dl[MAX_DLIGHTS * 4], dc[MAX_DLIGHTS * 4];
	const lightstyle_t	*ls = r_newrefdef.lightstyles;

	GLP_Set3fv (&v->prog, v->eye, R_ModelOrg ());
	if (v->uniform_frame == r_framecount && v->uniform_ent == r_dlight_ent)
		return;
	if (v->uniform_frame != r_framecount)
	{
		for (i = 0; i < 256; i++)
		{
			wl_ls[i * 3 + 0] = ls[i].rgb[0] * gl_modulate->value;
			wl_ls[i * 3 + 1] = ls[i].rgb[1] * gl_modulate->value;
			wl_ls[i * 3 + 2] = ls[i].rgb[2] * gl_modulate->value;
		}
		wl_ls[254 * 3 + 0] = wl_ls[254 * 3 + 1] = wl_ls[254 * 3 + 2] = 1.0f;		// fullbright surface without lightmap data
		GLP_Set3fvN (&v->prog, v->ls, 256, wl_ls);
	}
	v->uniform_frame = r_framecount;
	v->uniform_ent = r_dlight_ent;
	WL_LightArrays (dl, dc);
	GLP_Set4fvN (&v->prog, v->dl, MAX_DLIGHTS, dl);
	GLP_Set4fvN (&v->prog, v->dc, MAX_DLIGHTS, dc);
}

// how the page variant prog applies the page: r_fullbright leaves it out, gl_saturatelighting adds it to the texture
// (not in the page-only variant, which shows the page alone)
static rwpagemode_t RW_PageMode (rwprog_t prog)
{
	if (r_fullbright->value)
		return RW_PAGE_OFF;
	if (gl_saturatelighting->value && prog == RW_PROG_PAGE)
		return LM_PageIsIntensity () ? RW_PAGE_ADD_INTENSITY : RW_PAGE_ADD;
	return RW_PAGE_TEXENV;
}

/* ---- the scene's lights on the world ---- */

// whether ent is a brush model of the map
static qboolean RW_IsBrushEntity (const entity_t *ent)
{
	return ent->model && !(ent->flags & RF_BEAM) && ent->model->type == mod_brush;
}

// a brush entity's box in the world: its model's, or the cube its radius gives when it is rotated
static void RW_BrushBox (const entity_t *ent, float *mins, float *maxs)
{
	qboolean	rotated = ent->angles[0] || ent->angles[1] || ent->angles[2];
	int			axis;

	for (axis = 0; axis < 3; axis++)
	{
		mins[axis] = ent->origin[axis] + (rotated ? -ent->model->radius : ent->model->mins[axis]);
		maxs[axis] = ent->origin[axis] + (rotated ? ent->model->radius : ent->model->maxs[axis]);
	}
}

// the light program that lights what the variant prog draws; RW_PROGS for a variant no light reaches
static rwprog_t RW_LightRow (rwprog_t prog)
{
	switch (prog)
	{
	case RW_PROG_PAGE:		return RW_PROG_LIGHT_PAGE;
	case RW_PROG_PAGE_ONLY:	return RW_PROG_LIGHT_PAGE_ONLY;
	case RW_PROG_STYLES:	return RW_PROG_LIGHT_STYLES;
	case RW_PROG_PROPS:		return RW_PROG_LIGHT_PROPS;
	default:				return RW_PROGS;
	}
}

// builds the light and depth programs; false, with the first that failed logged, when the driver cannot build one
static qboolean RW_BuildLightRows (void)
{
	int		i;

	for (i = RW_BASE_PROGS; i < RW_PROGS; i++)
		if (!RW_BuildVariant (i))
		{
			RLOG (LA_MAP, LL_WARN, "world.lights.program", "program=%s", KPLOG_RQ (rw_progtext[i].name));
			return false;
		}
	return true;
}

// whether the light and depth programs are built, all together at the first lit frame. A driver that cannot build
// them leaves the world unlit for the session
static qboolean RW_LightPrograms (void)
{
	int		i;

	if (rw_light_programs != RW_LIGHTS_UNTRIED)
		return rw_light_programs == RW_LIGHTS_READY;
	if (RW_BuildLightRows ())
		rw_light_programs = RW_LIGHTS_READY;
	else
	{
		rw_light_programs = RW_LIGHTS_FAILED;
		for (i = RW_BASE_PROGS; i < RW_PROGS; i++)
			GLP_Free (&rw_var[i].prog);
	}
	return rw_light_programs == RW_LIGHTS_READY;
}

// what a light pass changes and puts back: the blend function it found, and whether the face it lights is blended
typedef struct
{
	GLenum		src, dst;
	qboolean	blended;
} rwlightblend_t;

// a light pass's blend and depth test: added one to one where the depth is equal, or for a blended face added by its
// alpha and tested as the face was. The depth mask stays the face's: a pass writes no depth its face did not
static void RW_LightBlendBegin (rwlightblend_t *saved, qboolean blended)
{
	GLS_BlendFunc (&saved->src, &saved->dst);
	saved->blended = blended;
	qglDepthFunc (blended ? R_FrameDepthFunc () : GL_EQUAL);
	qglBlendFunc (blended ? GL_SRC_ALPHA : GL_ONE, GL_ONE);
	qglEnable (GL_BLEND);
}

// after the pass: the frame's depth function, the caller's blend function, and blending off again for an opaque face
// (its draws are unblended)
static void RW_LightBlendEnd (const rwlightblend_t *saved)
{
	qglDepthFunc (R_FrameDepthFunc ());
	qglBlendFunc (saved->src, saved->dst);
	if (!saved->blended)
		qglDisable (GL_BLEND);
}

// binds pass index's block, and its atlas and cookies
static void RW_LightPassBind (int index)
{
	const rlpass_t	*pass = &rw_light_frame->passes[index];

	GLF_UseBlock (GLF_LIGHTS_BINDING, index);
	GL_BindUnits (RL_FIRST_UNIT, pass->units, 1 + pass->num_cookies);
}

// whether the brush entity being drawn (none: the world) is within reach of the pass's lights
static qboolean RW_EntityReached (const rlpass_t *pass)
{
	float	mins[3], maxs[3];

	if (!r_dlight_ent)
		return true;
	RW_BrushBox (r_dlight_ent, mins, maxs);
	return RL_BoxLit (pass, mins, maxs);
}

// whether surf faces one of the pass's lights; a face seen from both sides takes light from either
static qboolean RW_FacesLight (const rlpass_t *pass, const msurface_t *surf)
{
	const rlight_t	*light = rw_light_frame->lights + pass->first;
	int				i;

	if (surf->texinfo->flags & (SURF_TRANS33 | SURF_TRANS66))
		return true;
	for (i = 0; i < pass->count; i++, light++)
		if (RL_SurfaceFaces (surf, light->origin))
			return true;
	return false;
}

// whether a light of the pass can light surf of the world: its box meets the pass's, and it faces a light. The
// surfaces of a brush entity are in its own space: RW_EntityReached has tested the whole entity
static qboolean RW_SurfaceReached (const rlpass_t *pass, const msurface_t *surf)
{
	int		index = (int)(surf - rw_model->surfaces);

	if (r_dlight_ent)
		return true;
	if (rw_surface_boxes && index >= 0 && index < rw_num_boxes
		&& !RL_BoxLit (pass, rw_surface_boxes[index], rw_surface_boxes[index] + 3))
		return false;
	return RW_FacesLight (pass, surf);
}

// bucket's surfaces the pass reaches, as runs
static glvruns_t RW_LightRuns (const rw_set_t *S, const rw_bucket_t *bucket, const rlpass_t *pass)
{
	int		it, n = 0;

	RW_RunRoom (S->nitems);
	for (it = bucket->head; it >= 0; it = S->items[it].next)
		if (RW_SurfaceReached (pass, S->items[it].surf))
			RW_SetRun (n++, S->items[it].surf);
	return RW_RunList (n);
}

// binds row's program (prog's own row, or its light row) with what a set of prog needs: the page variant's white and
// page mode, or the style variants' frame uniforms
static void RW_UseSetProgram (rwprog_t prog, rwprog_t row)
{
	static const float	white[4] = { 1, 1, 1, 1 };
	rwvariant_t			*v = &rw_var[row];

	GLP_Use (&v->prog);
	if (prog == RW_PROG_PAGE)
	{
		GLP_Set4fv (&v->prog, v->colour, white);
		GLP_Set1i (&v->prog, v->page_mode, (int)RW_PageMode (prog));
	}
	else
		WL_FrameUniforms (v);
}

// S's buckets again with the light row, over the surfaces pass index reaches
static void RW_DrawSetPass (const rw_set_t *S, rwprog_t prog, rwprog_t row, int index)
{
	const rlpass_t	*pass = &rw_light_frame->passes[index];
	int				b;

	RW_LightPassBind (index);
	for (b = 0; b < S->nbuckets; b++)
	{
		glvruns_t	runs = RW_LightRuns (S, &S->buckets[b], pass);

		if (runs.num_runs)
			RW_DrawBucket (S, &S->buckets[b], prog, row, &runs);
	}
}

// the scene's lights over the set's buckets just drawn with prog: each pass its buckets again, with the light row
static void RW_DrawSetLights (const rw_set_t *S, rwprog_t prog)
{
	rwprog_t		row;
	rwlightblend_t	saved;
	int				i;

	if (!rw_light_frame)
		return;
	row = RW_LightRow (prog);
	if (row == RW_PROGS)
		return;
	RW_UseSetProgram (prog, row);
	RW_LightBlendBegin (&saved, false);
	for (i = 0; i < rw_light_frame->num_passes; i++)
		if (RW_EntityReached (&rw_light_frame->passes[i]))
			RW_DrawSetPass (S, prog, row, i);
	RW_LightBlendEnd (&saved);
}

// draws a set's buckets with the variant prog; the page variant's colour is white, so a texture is drawn as it is
static void RW_DrawBuckets (rw_set_t *S, rwprog_t prog)
{
	if (!S->nbuckets)
		return;
	RW_UseSetProgram (prog, prog);
	RW_DrawSet (S, prog);
	RW_DrawSetLights (S, prog);
}

/* ---- the world's draws, called from gl_rsurf.c, gl_refl.c and gl_rovl.c ----------------------------------------- */

// surf's triangles from rw_polys with the bound program; nothing for a surface with no triangle there
static void RW_DrawPolys (const msurface_t *surf)
{
	int		count = RW_IndexCount (surf);

	if (surf->vbo_n <= 0 || !count)
		return;
	GLV_SetStream (&rw_format, &rw_vbo, 0);
	GLV_Draw (GL_TRIANGLES, count, GL_UNSIGNED_INT, &rw_polys, surf->vbo_first * RW_POLY_SLOTS * (int)sizeof (unsigned));
}

// binds draw's variant with its colour, page mode and alpha test; the test is the variant's for this draw only (in a
// core context a program holds its own test), and RW_EndPage turns it off
static rwvariant_t *RW_BeginPage (const rwpagedraw_t *draw)
{
	rwvariant_t	*v = &rw_var[draw->prog];

	GLP_Use (&v->prog);
	GLP_Set4fv (&v->prog, v->colour, draw->colour);
	GLP_Set1i (&v->prog, v->page_mode, (int)draw->page_mode);
	GLP_Set1i (&v->prog, v->page_has_alpha, LM_PageHasAlpha ());
	if (draw->alpha.func)
		GLE_AlphaTest (&v->prog, draw->alpha.func, draw->alpha.ref);
	return v;
}

// after a draw RW_BeginPage set up: its alpha test off and, inside a legacy bracket, what fixed-function code expects
static void RW_EndPage (rwvariant_t *v, const rwpagedraw_t *draw)
{
	if (draw->alpha.func)
		GLE_AlphaTest (&v->prog, 0, 0);
	RW_LegacyReset ();
}

// the scene's lights over surf just drawn as draw says: the face again for each pass that reaches it, with the light
// row of its variant
static void RW_DrawPageLights (const msurface_t *surf, const rwpagedraw_t *draw)
{
	rwpagedraw_t	light;
	rwlightblend_t	saved;
	rwvariant_t		*v = NULL;
	int				i;

	if (!rw_light_frame)
		return;
	light = *draw;
	light.prog = RW_LightRow (draw->prog);
	if (light.prog == RW_PROGS)
		return;
	RW_LightBlendBegin (&saved, draw->blended);
	for (i = 0; i < rw_light_frame->num_passes; i++)
	{
		const rlpass_t	*pass = &rw_light_frame->passes[i];

		if (!RW_EntityReached (pass) || !RW_SurfaceReached (pass, surf))
			continue;
		v = RW_BeginPage (&light);
		RW_LightPassBind (i);
		RW_DrawPolys (surf);
	}
	if (v && light.alpha.func)
		GLE_AlphaTest (&v->prog, 0, 0);
	RW_LightBlendEnd (&saved);
}

// surf's triangles from the world's buffers as draw says; nothing for a surface they do not hold
static void RW_DrawPage (const msurface_t *surf, const rwpagedraw_t *draw)
{
	rwvariant_t	*v;

	if (surf->vbo_n <= 0 || !rw_vbo.id)
		return;
	v = RW_BeginPage (draw);
	RW_DrawPolys (surf);
	RW_DrawPageLights (surf, draw);
	RW_EndPage (v, draw);
}

// surf with the page variant, or the page-only one, and the alpha test last given to RW_AlphaTest. Like fixed function's
// GL_REPLACE, it keeps the texture's alpha, or colour_alpha for a texture without an alpha channel
void RW_DrawSurface (const msurface_t *surf, const image_t *image, qboolean page_only, float colour_alpha)
{
	rwprog_t		prog = page_only ? RW_PROG_PAGE_ONLY : RW_PROG_PAGE;
	rwpagedraw_t	draw = { prog, RW_PageMode (prog), { 1, 1, 1, 1 }, { rw_alpha.func, rw_alpha.ref },
		(currententity->flags & RF_TRANSLUCENT) || (currententity->renderfx2 & RF2_SURF_ALPHA) };

	if (!image->has_alpha)
		draw.colour[3] = colour_alpha;
	RW_DrawPage (surf, &draw);
}

// a colour part as fixed function clamps the current colour: 0..1, and 0 for a value that is not a number
static float RW_ClampColour (float c)
{
	return !(c > 0) ? 0.0f : c > 1 ? 1.0f : c;
}

// the page draw face asks for: the program its kind names, its colour clamped, its alpha test
static void RW_FacePageDraw (const rwface_t *face, rwpagedraw_t *draw)
{
	int		i;

	draw->prog = RW_PROG_PAGE;
	draw->page_mode = RW_PAGE_OFF;
	if (face->kind == RW_FACE_LIT)
	{
		draw->prog = gl_lightmap->value ? RW_PROG_PAGE_ONLY : RW_PROG_PAGE;
		draw->page_mode = RW_PageMode (draw->prog);
	}
	else if (face->kind == RW_FACE_FLAT)
		draw->prog = RW_PROG_FLAT;
	for (i = 0; i < 4; i++)
		draw->colour[i] = RW_ClampColour (face->colour[i]);
	draw->alpha.func = face->alpha_func;
	draw->alpha.ref = face->alpha_ref;
	draw->blended = true;
}

// surf from the world's buffers as face says
void RW_DrawFace (const msurface_t *surf, const rwface_t *face)
{
	rwpagedraw_t	draw;

	RW_FacePageDraw (face, &draw);
	RW_DrawPage (surf, &draw);
}

// a warped surface's pieces, offset bytes into the frame stream, a fan each, with face's colour and alpha test: its
// texture on unit 0 times the colour, fogged, whatever face->kind says (a warped face has no lightmap)
void RW_DrawWarped (const msurface_t *surf, int offset, const rwface_t *face)
{
	glvruns_t		runs = RW_PieceRuns (surf);
	rwpagedraw_t	draw;
	rwvariant_t		*v;

	RW_FacePageDraw (face, &draw);
	draw.prog = RW_PROG_PAGE;
	draw.page_mode = RW_PAGE_OFF;
	GLB_StreamCommit (&rw_frame);
	v = RW_BeginPage (&draw);
	GLV_SetStream (&rw_frame_format, &rw_frame, offset);
	GLV_MultiDraw (GL_TRIANGLE_FAN, 0, NULL, &runs);
	RW_EndPage (v, &draw);
}

// one face of the sky box: four vertices offset bytes into the frame stream, the texture on unit 0 alone, unfogged
void RW_DrawSkyFace (int offset)
{
	GLB_StreamCommit (&rw_frame);
	GLP_Use (&rw_var[RW_PROG_SKY].prog);
	GLV_SetStream (&rw_frame_format, &rw_frame, offset);
	GLV_Draw (GL_TRIANGLE_FAN, 4, 0, NULL, 0);
}

// room for count vertices in the frame stream, or NULL when it cannot hold them (logged once a map). Fill them all
// before the first draw from the room; *offset is its byte offset, which the draws take
rwframevertex_t *RW_FrameVertices (int count, int *offset)
{
	rwframevertex_t	*room = NULL;

	if (count <= 0 || !rw_frame.id)
		return NULL;
	if (count <= rw_frame.size / (int)sizeof (rwframevertex_t))
		room = (rwframevertex_t *)GLB_StreamAlloc (&rw_frame, count * (int)sizeof (rwframevertex_t), 4, offset);
	if (!room)
		RW_Report ("frame stream");
	return room;
}

// the alpha test of the faces drawn or deferred next; func 0: none
void RW_AlphaTest (GLenum func, float ref)
{
	rw_alpha.func = func;
	rw_alpha.ref = ref;
}

// surf's lightmap block at its place in page, on unit 1
void RW_UploadLightmap (const msurface_t *surf, int page, const byte *block)
{
	int		w = (surf->extents[0] >> 4) + 1, h = (surf->extents[1] >> 4) + 1;

	GL_SelectTexture (GL_TEXTURE1_SGIS);
	GL_BindExact (LM_Texture (page));
	qglTexSubImage2D (GL_TEXTURE_2D, 0, surf->light_s, surf->light_t, w, h, GL_LIGHTMAP_FORMAT, GL_LIGHTMAP_TYPE, block);
	PROF_COUNT (PROFC_LM_UPLOADS, 1);
	PROF_COUNT (PROFC_LM_BYTES, w * h * 4);
}

// every deferred surface's own page rebuilt from its styles, before any deferred surface is drawn
static void RW_RebuildStyles (void)
{
	int		i;

	for (i = 0; i < rw_ndeferred; i++)
		if (rw_deferred[i].kind & RW_DEFER_STYLE)
			R_RebuildLightmap (rw_deferred[i].surf, true);
}

// a deferred surface drawn with the page variant, from the dynamic page or its own page
static void RW_DrawDeferredSurface (const rw_deferred_t *d)
{
	rwpagedraw_t	draw = { RW_PROG_PAGE, RW_PageMode (RW_PROG_PAGE), { 1, 1, 1, 1 }, { d->alpha.func, d->alpha.ref } };

	R_BindLitSurface (d->surf, d->image, (d->kind & RW_DEFER_DYNAMIC) ? LM_DYNAMIC_PAGE : d->surf->lightmaptexturenum);
	RW_DrawPage (d->surf, &draw);
	R_UnclampLitSurface (d->surf);
}

// deferred surfaces first .. last - 1: every rebuild into the dynamic page, then the draws in order; a round with
// such a rebuild is counted (r_frametrace)
static void RW_DrawRound (int first, int last)
{
	int		i, rebuilds = 0;

	for (i = first; i < last; i++)
		if (rw_deferred[i].kind & RW_DEFER_DYNAMIC)
		{
			R_RebuildLightmap (rw_deferred[i].surf, false);
			rebuilds++;
		}
	if (rebuilds)
		PROF_COUNT (PROFC_LM_ROUNDS, 1);
	for (i = first; i < last; i++)
		RW_DrawDeferredSurface (&rw_deferred[i]);
}

// where surf's lightmap goes in the dynamic page
static rwrrect_t RW_UploadRect (const msurface_t *surf)
{
	rwrrect_t	r = { surf->light_s, surf->light_t, surf->light_s + (surf->extents[0] >> 4) + 1,
		surf->light_t + (surf->extents[1] >> 4) + 1 };

	return r;
}

// true when the frame is multisampled: a pixel at a polygon's edge is then sampled at its centre, outside the polygon,
// where the lookup can read past the draw's footprint. Read from GL once a frame: every traversal of a frame draws into
// the same framebuffer
static qboolean RW_Multisampled (void)
{
	if (rw_samples_frame != r_framecount)
	{
		GLint	samples = 0;

		qglGetIntegerv (GLC_SAMPLES, &samples);
		rw_samples = samples;
		rw_samples_frame = r_framecount;
	}
	return rw_samples > 1;
}

// draws the deferred surfaces in the order deferred. Every own-page rebuild comes first. The rebuilds into the
// dynamic page are gathered into rounds: a rebuild that would overwrite texels an earlier draw of the round reads
// starts a new round, and in a multisampled frame every rebuild does
static void RW_DrawDeferred (void)
{
	qboolean	multisampled;
	int			i, first = 0;

	if (!rw_ndeferred)
		return;
	multisampled = RW_Multisampled ();
	RW_RebuildStyles ();
	RWR_Clear (&rw_round);
	for (i = 0; i < rw_ndeferred; i++)
	{
		const msurface_t	*surf = rw_deferred[i].surf;
		qboolean			dynamic = (rw_deferred[i].kind & RW_DEFER_DYNAMIC) != 0;

		if (dynamic && i > first && (multisampled || RWR_Meets (&rw_round, RW_UploadRect (surf))))
		{
			RW_DrawRound (first, i);
			RWR_Clear (&rw_round);
			first = i;
		}
		if (dynamic || surf->lightmaptexturenum == LM_DYNAMIC_PAGE)
			RWR_Mark (&rw_round, rw_footprints[surf - rw_model->surfaces]);
	}
	RW_DrawRound (first, rw_ndeferred);
}

// gl_showtris: the deferred surfaces (and, with sets, the buckets' surfaces) again as white triangle outlines over
// the picture, from rw_polys
static void RW_DrawOutlines (qboolean sets)
{
	int		i, k;

	if (!gl_showtris->value)
		return;
	GLP_Use (&rw_var[RW_PROG_OUTLINE].prog);
	qglPolygonMode (GL_FRONT_AND_BACK, GL_LINE);
	qglDisable (GL_DEPTH_TEST);
	for (i = 0; i < rw_ndeferred; i++)
		RW_DrawPolys (rw_deferred[i].surf);
	for (k = 0; sets && k < RW_SETS; k++)
		for (i = 0; i < rw_sets[k]->nitems; i++)
			RW_DrawPolys (rw_sets[k]->items[i].surf);
	qglEnable (GL_DEPTH_TEST);
	qglPolygonMode (GL_FRONT_AND_BACK, GL_FILL);
	RW_LegacyReset ();
}

// while a traversal is collected, surf joins the list (drawn and emptied first when it is full) with the alpha test
// RW_AlphaTest last set; false otherwise
qboolean RW_Defer (msurface_t *surf, image_t *image, rwdefer_t kind)
{
	rw_deferred_t	*d;

	if (!rw_active)
		return false;
	if (rw_ndeferred == rw_maxdeferred)
	{
		RW_DrawDeferred ();
		RW_DrawOutlines (false);
		rw_ndeferred = 0;
	}
	d = &rw_deferred[rw_ndeferred++];
	d->surf = surf;
	d->image = image;
	d->kind = kind;
	d->alpha = rw_alpha;
	return true;
}

// draws the traversal's deferred surfaces, then its buckets, then with gl_showtris their outlines; inside a legacy
// bracket it leaves what fixed-function code expects, with unit 0 active
void RW_Flush (void)
{
	if (rw_active)
	{
		PROF_BEGIN (PROF_LMPOLY);
		RW_DrawDeferred ();
		PROF_END (PROF_LMPOLY);
		if (wl_on)
		{
			PROF_BEGIN (PROF_WLFLUSH);
			RW_DrawBuckets (&rw_style_set, RW_PROG_STYLES);
			RW_DrawBuckets (&rw_props_set, RW_PROG_PROPS);
			PROF_END (PROF_WLFLUSH);
		}
		RW_DrawBuckets (&rw_page_set, RW_PROG_PAGE);
		RW_DrawOutlines (true);
		rw_ndeferred = 0;
		RW_Clear (&rw_style_set);
		RW_Clear (&rw_props_set);
		RW_Clear (&rw_page_set);
		rw_active = RW_COLLECT_NONE;
		wl_on = 0;
	}
	if (RW_LegacyReset ())
		GL_SelectTexture (GL_TEXTURE0_SGIS);
}

// records the streams surf's reflection is drawn from. A warped surface: every piece's vertices with st, written into
// the frame stream in the order its water takes them; else its positions in rw_vbo and st copied into the frame
// stream. False when there is nothing to draw from
static qboolean RW_ReflectionStreams (const msurface_t *surf, const float *st)
{
	const glpoly_t	*p;
	rwframevertex_t	*room;
	float			*st_room;
	int				v, off;

	if (surf->flags & SURF_DRAWTURB)
	{
		room = RW_FrameVertices (RW_WarpedVertices (surf), &off);
		if (!room)
			return false;
		for (p = surf->polys; p; p = p->next)
			for (v = 0; v < p->numverts; v++, room++, st += 2)
			{
				VectorCopy (p->verts[v], room->xyz);
				room->st[0] = st[0];
				room->st[1] = st[1];
			}
		GLB_StreamCommit (&rw_frame);
		GLV_SetStream (&rw_frame_format, &rw_frame, off);
		return true;
	}
	if (surf->vbo_n <= 0 || !rw_vbo.id)
		return false;
	st_room = (float *)GLB_StreamAlloc (&rw_frame, surf->vbo_n * RW_ST_STRIDE, 4, &off);
	if (!st_room)
		return false;
	memcpy (st_room, st, (size_t)surf->vbo_n * RW_ST_STRIDE);
	GLB_StreamCommit (&rw_frame);
	GLV_SetStream (&rw_pos_format, &rw_vbo, surf->vbo_first * RW_STRIDE);
	GLV_SetStream (&rw_st_format, &rw_frame, off);
	return true;
}

// the sky's window reflection over a warped surface, drawn as the same fans as its water so that it passes the depth
// test everywhere
static void RW_DrawWarpedReflection (const msurface_t *surf, const float *st)
{
	glvruns_t	runs;

	if (!RW_ReflectionStreams (surf, st))
		return;
	runs = RW_PieceRuns (surf);
	GLV_MultiDraw (GL_TRIANGLE_FAN, 0, NULL, &runs);
}

// the sky's window reflection over surf: a warped surface's pieces as its water draws them, else its polygons along
// chain, split as llvmpipe splits a GL_POLYGON, in the position form of the draw under them
void RW_DrawReflection (const msurface_t *surf, const float *st, float strength)
{
	rwvariant_t	*v = &rw_var[RW_DrawnByStyles (surf) ? RW_PROG_REFLECT_STYLES : RW_PROG_REFLECT];
	int			count = 0, idx_off = 0;
	unsigned	*idx;

	if (!(surf->flags & SURF_DRAWTURB))
	{
		count = RW_IndexCount (surf);
		if (!count)
			return;
		idx = RW_Indices (count * (int)sizeof (unsigned), &idx_off);
		if (!idx)
			return;
		RW_PolygonIndices (surf, 0, idx);
		GLB_StreamCommit (&rw_ibo);
	}
	GLP_Use (&v->prog);
	GLP_Set1f (&v->prog, v->strength, strength);
	// after GLP_Use: it draws the queued quads, which would take streams recorded earlier
	if (surf->flags & SURF_DRAWTURB)
		RW_DrawWarpedReflection (surf, st);
	else if (RW_ReflectionStreams (surf, st))
		GLV_Draw (GL_TRIANGLES, count, GL_UNSIGNED_INT, &rw_ibo, idx_off);
	RW_LegacyReset ();
}

// true when the style variants drew surf this frame: WL_Queue stamps what it takes with the frame, and a surface
// never taken holds 0
qboolean RW_DrawnByStyles (const msurface_t *surf)
{
	return r_framecount != 0 && surf->styles_frame == r_framecount;
}

// the frame's prepared lights the world's draws add from now on (NULL: none); false, with none, when the world's
// light programs did not build
qboolean RW_LightsUse (const rlframe_t *frame)
{
	rw_light_frame = NULL;
	if (!frame || frame->num_passes <= 0)
		return true;
	if (!RW_LightPrograms ())
		return false;
	rw_light_frame = frame;
	return true;
}

// whether surf is drawn into a shadow cell: a caster that is in the buffers and is not drawn blended
static qboolean RW_CastsShadow (const msurface_t *surf)
{
	return surf->vbo_n > 0 && RL_SurfaceCasts (surf) && surf->texinfo->wmat->alpha != RMW_ALPHA_BLEND;
}

// a fence into the cell: drawn at once, with its texture (the frame of ent's animation) and its alpha test
static void RW_DepthFence (const msurface_t *surf, entity_t *ent)
{
	const rm_wmat_t	*mat = surf->texinfo->wmat;
	rwvariant_t		*v = &rw_var[RW_PROG_DEPTH];

	GL_MBind (GL_TEXTURE0_SGIS, R_TextureAnimation (surf->texinfo, ent)->texnum);
	GLE_AlphaTest (&v->prog, R_AlphaTestFunc (mat), mat->alpha_value);
	RW_DrawPolys (surf);
	GLE_AlphaTest (&v->prog, 0, 0);
}

// surf into the cell: a fence at once, any other as run n of the run arrays. Returns the next run's number
static int RW_DepthSurface (const msurface_t *surf, entity_t *ent, int n)
{
	if (!RW_CastsShadow (surf))
		return n;
	if (R_IsFence (surf->texinfo))
		RW_DepthFence (surf, ent);
	else
		RW_SetRun (n++, surf);
	return n;
}

// the first n runs of the run arrays into the cell
static void RW_DepthRuns (int n)
{
	glvruns_t	runs = RW_RunList (n);

	GLV_SetStream (&rw_format, &rw_vbo, 0);
	GLV_MultiDraw (GL_TRIANGLES, GL_UNSIGNED_INT, &rw_polys, &runs);
}

// the world's surfaces of the cell, in the space the model matrix holds
static void RW_DepthWorld (msurface_t *const *surfs, int count)
{
	int		i, n = 0;

	RW_RunRoom (count);
	for (i = 0; i < count; i++)
		n = RW_DepthSurface (surfs[i], &r_world_entity, n);
	RW_DepthRuns (n);
}

// entry index of the frame's entity list, when it is a brush entity of the map: its surfaces at its place
static void RW_DepthEntity (int index)
{
	entity_t	*ent;
	model_t		*m;
	int			i, n = 0;

	if (index < 0 || index >= r_newrefdef.num_entities)
		return;
	ent = &r_newrefdef.entities[index];
	m = ent->model;
	if (!RW_IsBrushEntity (ent) || m->surfaces != rw_model->surfaces || m->firstmodelsurface < 0
		|| m->nummodelsurfaces < 0 || m->nummodelsurfaces > rw_model->numsurfaces - m->firstmodelsurface)
		return;
	GLM_Push (GLM_MODEL);
	R_RotateForBrushEntity (ent);
	RW_RunRoom (m->nummodelsurfaces);
	for (i = 0; i < m->nummodelsurfaces; i++)
		n = RW_DepthSurface (&m->surfaces[m->firstmodelsurface + i], ent, n);
	RW_DepthRuns (n);
	GLM_Pop (GLM_MODEL);
}

// the cell's surfaces and brush entities, depth only, through the cell's matrices
void RW_DrawLightDepth (const rlframe_t *frame, const rlcell_t *cell)
{
	int		i;

	if (!rw_vbo.id || !RW_LightPrograms ())
		return;
	GLP_Use (&rw_var[RW_PROG_DEPTH].prog);
	GLM_Push (GLM_MODEL);
	GLM_Identity (GLM_MODEL);
	RW_DepthWorld (frame->surfaces + cell->first_surface, cell->num_surfaces);
	GLM_Pop (GLM_MODEL);
	for (i = 0; i < cell->num_entities; i++)
		RW_DepthEntity (frame->entities[cell->first_entity + i]);
	RW_LegacyReset ();
}

// ent's box in the world; false for what casts no shadow here: anything but a brush entity, and a translucent one
qboolean RW_EntityShadowBox (const entity_t *ent, float *mins, float *maxs)
{
	if (!RW_IsBrushEntity (ent) || (ent->flags & RF_TRANSLUCENT) || (ent->renderfx2 & (RF2_SURF_ALPHA | RF2_PASSALPHA)))
		return false;
	RW_BrushBox (ent, mins, maxs);
	return true;
}
