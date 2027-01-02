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
 * gl_rlight.c: the scene's lights in the renderer: the set the host gives before a RenderFrame
 * (refexport_t.SetLights), kept until that frame ends; the frame's preparation, its shadow cells, and the player's
 * settings for them.
 */
#include "gl_local.h"
#include "gl_core.h"
#include "gl_glstate.h"
#include "gl_prof.h"
#include "gl_rlightcore.h"

static const char *const rl_reason_text[] =
{
	"",
	"the set's size is below the end of keys",
	"light_size is below the end of flare_origin",
	"count or num_keys is below 0",
	"the light records or the keys pass 2^31 bytes",
	"lights or keys is NULL with a count above 0",
	"a key is below 0",
	"a kind or a flag that is not defined",
	"a number that is not finite or is out of range",
	"a spot's forward and up are not unit vectors at right angles",
	"holder is below 0",
	"the flare's size or origin is out of range",
	"the cookie is not a live image"
};
_Static_assert (sizeof (rl_reason_text) / sizeof (rl_reason_text[0]) == RL_NUM_REASONS, "a text for each reason");

// the lines printed besides the reasons, numbered after the reasons
enum
{
	LIGHT_LOG_MEMORY = RL_NUM_REASONS, LIGHT_LOG_FRAME_MEMORY, LIGHT_LOG_BLOCKS, LIGHT_LOG_SCRAP, LIGHT_LOG_ATLAS,
	LIGHT_LOG_PROGRAMS
};

static rlight_t		*s_lights;		// the lights kept for the next RenderFrame; a refused light is not among them
static int			s_num_lights;
static int			s_lights_room;
static int			*s_keys;
static int			s_num_keys;
static int			s_keys_room;

// the polygon offset the shadow cells are drawn with: the shadows' only bias
#define RL_SHADOW_OFFSET_FACTOR		2.0f
#define RL_SHADOW_OFFSET_UNITS		4.0f
_Static_assert (RL_FIRST_UNIT + 1 + RL_PASS_COOKIES == GLP_TEXTURE_UNITS, "a pass's textures fill the units from RL_FIRST_UNIT");

static cvar_t		*r_lights, *r_light_shadows, *r_light_shadowsize, *r_light_shadowcells, *r_light_beams, *r_light_flares;
static rlsettings_t	rl_settings;		// as last checked
static rlscratch_t	rl_scratch;
static rlframe_t	rl_frame;			// the frame's prepared lights; all zero when there are none
static int			*rl_in_view;			// per light of the set: its box meets the view
static int			rl_in_view_room;
static rlbox_t		*rl_boxes;			// per entry of the entity list
static int			rl_boxes_room;
static gltarget_t	rl_atlas;			// the shadow cells' depth
static int			rl_atlas_cell_size;	// the side of a cell rl_atlas was made for
static int			rl_refused_width, rl_refused_height;	// an atlas size GL refused
static int			rl_held_asked, rl_held_cells;			// the last cell count line's numbers
static int			rl_programs_failed;		// a light program did not build: no lights until the renderer restarts

// prints line which (a reason, or LIGHT_LOG_*) about the light at index (-1: no light), once until the renderer shuts down
static void Light_Print (int which, int index, const char *why)
{
	if (!KPLog_Once (LO_RUN, "lights", which))
		return;
	if (index < 0)
		RLOGF (LA_RENDER, LL_DEBUG, "lights: %s\n", why);
	else
		RLOGF (LA_RENDER, LL_DEBUG, "lights: light %d: %s\n", index, why);
}


// 1 when light number index is kept. A point light's cookie is cleared, since nothing checks it, and so is a cookie
// packed with the small pictures, which a spot cannot use: it is drawn as a round spot. A refused light's reason is
// printed
static int Light_Accept (rlight_t *light, int index)
{
	image_t			*cookie = light->cookie;
	rl_reason_t		why;

	if (!RL_LightValid (light, &why))
	{
		Light_Print ((int)why, index, rl_reason_text[why]);
		return 0;
	}
	if (light->kind != RLIGHT_SPOT || !cookie)
	{
		light->cookie = NULL;
		return 1;
	}
	if (!GL_ImageIsLive (cookie))
	{
		Light_Print (RL_LIGHT_COOKIE, index, rl_reason_text[RL_LIGHT_COOKIE]);
		return 0;
	}
	if (cookie->scrap)
	{
		Light_Print (LIGHT_LOG_SCRAP, index, "its cookie is packed with the small pictures: drawn as a round spot");
		light->cookie = NULL;
	}
	return 1;
}

// whether the scene's lights are drawn: not after a light program failed; else r_lights (matches RL_CvarValue's
// whole-number check with fallback 1: only 0 turns them off)
static int RL_LightsOn (void)
{
	if (rl_programs_failed || RM_LightsFailed ())
		return 0;
	return !r_lights || r_lights->value != 0;
}

int R_SetLights (const rlights_t *lights)
{
	rl_reason_t		why;
	rlight_t		light;
	int				i;

	RL_FrameEnd ();
	if (!lights)
		return RL_LightsOn () ? RLIGHTS_DRAWN : RLIGHTS_KEPT;
	why = RL_Check (lights);
	if (why != RL_OK)
	{
		Light_Print ((int)why, -1, rl_reason_text[why]);
		return RLIGHTS_REFUSED;
	}
	if (!RL_Grow (&s_lights, &s_lights_room, lights->count, sizeof (*s_lights))
		|| !RL_Grow (&s_keys, &s_keys_room, lights->num_keys, sizeof (*s_keys)))
	{
		Light_Print (LIGHT_LOG_MEMORY, -1, "no memory");
		return RLIGHTS_REFUSED;
	}
	for (i = 0; i < lights->count; i++)
	{
		RL_LightAt (lights, i, &light);
		if (Light_Accept (&light, i))
			s_lights[s_num_lights++] = light;
	}
	if (lights->num_keys > 0)
		memcpy (s_keys, lights->keys, (size_t)lights->num_keys * sizeof (*s_keys));
	s_num_keys = lights->num_keys;
	return RL_LightsOn () ? RLIGHTS_DRAWN : RLIGHTS_KEPT;
}

void RL_FrameEnd (void)
{
	RW_LightsUse (NULL);
	RM_LightsUse (NULL);
	memset (&rl_frame, 0, sizeof (rl_frame));
	s_num_lights = 0;
	s_num_keys = 0;
}

void RL_Shutdown (void)
{
	RL_FrameEnd ();
	free (s_lights);
	s_lights = NULL;
	s_lights_room = 0;
	free (s_keys);
	s_keys = NULL;
	s_keys_room = 0;
	free (rl_scratch.lights);
	free (rl_scratch.passes);
	free (rl_scratch.blocks);
	free (rl_scratch.cells);
	free (rl_scratch.surfaces);
	free (rl_scratch.entities);
	memset (&rl_scratch, 0, sizeof (rl_scratch));
	free (rl_in_view);
	rl_in_view = NULL;
	rl_in_view_room = 0;
	free (rl_boxes);
	rl_boxes = NULL;
	rl_boxes_room = 0;
	GLT_Free (&rl_atlas);
	RL_FreeEffects ();
	rl_refused_width = rl_refused_height = 0;
	rl_held_asked = rl_held_cells = 0;
	rl_programs_failed = 0;
}

const rlframe_t *RL_Frame (void)
{
	return &rl_frame;
}

/* ---- the player's settings ---- */

// what a setting's value must be, besides lying in its range
typedef enum { RL_ANY_NUMBER, RL_WHOLE, RL_POWER_OF_TWO } rlvaluekind_t;

// var's value when it lies from low to high and is of the asked kind, else fallback; an unfit value is printed once
// each time it changes.
static float RL_CvarValue (cvar_t *var, float low, float high, rlvaluekind_t kind, float fallback)
{
	static const char *const	kind_text[] = { "a number", "a whole number", "a power of two" };
	float						v = var->value;
	int							changed = var->modified;

	var->modified = false;
	if (v >= low && v <= high && (kind == RL_ANY_NUMBER || v == floorf (v))
		&& (kind != RL_POWER_OF_TWO || ((int)v & ((int)v - 1)) == 0))
		return v;
	if (changed)
		RLOGF (LA_RENDER, LL_DEBUG, "lights: %s \"%s\" is not %s from %g to %g: using %g\n", var->name, var->string,
			kind_text[kind], low, high, fallback);
	return fallback;
}

// Reads the six cvars, each against its own range.
static void RL_CheckCvars (rlsettings_t *out)
{
	out->lights = (int)RL_CvarValue (r_lights, 0, 1, RL_WHOLE, 1);
	out->shadows = (int)RL_CvarValue (r_light_shadows, 0, 1, RL_WHOLE, 1);
	out->cell_size = (int)RL_CvarValue (r_light_shadowsize, 256, 4096, RL_POWER_OF_TWO, 1024);
	out->max_cells = (int)RL_CvarValue (r_light_shadowcells, 1, 64, RL_WHOLE, 8);
	out->beams = RL_CvarValue (r_light_beams, 0, 1, RL_ANY_NUMBER, 1);
	out->flares = (int)RL_CvarValue (r_light_flares, 0, 1, RL_WHOLE, 1);
}

void RL_Register (void)
{
	r_lights = ri.Cvar_Get ("r_lights", "1", CVAR_ARCHIVE);
	r_light_shadows = ri.Cvar_Get ("r_light_shadows", "1", CVAR_ARCHIVE);
	r_light_shadowsize = ri.Cvar_Get ("r_light_shadowsize", "1024", CVAR_ARCHIVE);
	r_light_shadowcells = ri.Cvar_Get ("r_light_shadowcells", "8", CVAR_ARCHIVE);
	r_light_beams = ri.Cvar_Get ("r_light_beams", "1", CVAR_ARCHIVE);
	r_light_flares = ri.Cvar_Get ("r_light_flares", "1", CVAR_ARCHIVE);
}

/* ---- the frame ---- */

// 1 when this view draws the map: a map is loaded and the view is not a model view or the inventory's
static int RL_ViewHasMap (void)
{
	return r_worldmodel && !(r_newrefdef.rdflags & (RDF_NOWORLDMODEL | RDF_NOWORLDMODELALPHA));
}

// Each kept light's box against the view; 0 when the array cannot grow.
static int RL_GatherLights (void)
{
	int		i, axis;

	if (!RL_Grow (&rl_in_view, &rl_in_view_room, s_num_lights, sizeof (*rl_in_view)))
		return 0;
	for (i = 0; i < s_num_lights; i++)
	{
		vec3_t	mins, maxs;

		for (axis = 0; axis < 3; axis++)
		{
			mins[axis] = s_lights[i].origin[axis] - s_lights[i].range;
			maxs[axis] = s_lights[i].origin[axis] + s_lights[i].range;
		}
		rl_in_view[i] = !R_CullBox (mins, maxs);
	}
	return 1;
}

// 1 when this frame can draw a shadow cell: shadows on, a cell allowed, and a light in view that asks for one
static int RL_ShadowsWanted (void)
{
	int		i;

	if (!rl_settings.shadows || rl_settings.max_cells < 1)
		return 0;
	for (i = 0; i < s_num_lights; i++)
		if (rl_in_view[i] && (s_lights[i].flags & RLIGHT_SHADOWS))
			return 1;
	return 0;
}

// Each of the first count entities' world box and whether it casts; 0 when the array cannot grow.
static int RL_GatherBoxes (int count)
{
	int		i;

	if (!RL_Grow (&rl_boxes, &rl_boxes_room, count, sizeof (*rl_boxes)))
		return 0;
	for (i = 0; i < count; i++)
	{
		entity_t	*ent = &r_newrefdef.entities[i];

		memset (&rl_boxes[i], 0, sizeof (rl_boxes[i]));
		rl_boxes[i].casts = RM_EntityShadowBox (ent, rl_boxes[i].mins, rl_boxes[i].maxs)
			|| RW_EntityShadowBox (ent, rl_boxes[i].mins, rl_boxes[i].maxs);
	}
	return 1;
}

// What RL_Prepare reads: the lights in view, and the entities' boxes when a cell can be drawn; 0 when an array cannot
// grow.
static int RL_Gather (rlprepare_t *in)
{
	int		entities = 0;

	if (!RL_GatherLights ())
		return 0;
	if (RL_ShadowsWanted () && r_newrefdef.num_entities > 0)
		entities = r_newrefdef.num_entities;
	if (!RL_GatherBoxes (entities))
		return 0;
	memset (in, 0, sizeof (*in));
	in->lights = s_lights;
	in->num_lights = s_num_lights;
	in->in_view = rl_in_view;
	in->keys = s_keys;
	in->num_keys = s_num_keys;
	in->boxes = rl_boxes;
	in->num_entities = entities;
	in->world = r_worldmodel;
	return 1;
}

// The atlas for the frame's grid: kept when it already has that size, else made again; 0 when GL refuses that size
// (printed once).
static int RL_MakeAtlas (const rlframe_t *frame)
{
	int		width = frame->cells_across * frame->settings.cell_size, height = frame->cells_down * frame->settings.cell_size;

	if (width == rl_refused_width && height == rl_refused_height)
		return 0;
	if (rl_atlas.fbo && rl_atlas.width == width && rl_atlas.height == height)
	{
		rl_atlas_cell_size = frame->settings.cell_size;
		return 1;
	}
	GLT_Free (&rl_atlas);
	if (GLT_MakeDepth (&rl_atlas, width, height))
	{
		rl_atlas_cell_size = frame->settings.cell_size;
		return 1;
	}
	rl_refused_width = width;
	rl_refused_height = height;
	Light_Print (LIGHT_LOG_ATLAS, -1, "GL refuses the shadow atlas: no shadows at this size");
	return 0;
}

// Draws every cell's depth into the atlas, with the scene's state and matrices put back after.
static void RL_DrawShadows (const rlframe_t *frame)
{
	const glframe_t	*scene = GLF_Frame ();
	int				view[4] = { (int)scene->viewport[0], (int)scene->viewport[1], (int)scene->viewport[2], (int)scene->viewport[3] };
	unsigned		scene_target = GLT_DrawBound ();
	glvtarget_t		target;
	int				i;

	GLV_FrameTarget (&target);
	target.depth_near = 0;
	target.depth_far = 1;
	target.offset_factor = RL_SHADOW_OFFSET_FACTOR;
	target.offset_units = RL_SHADOW_OFFSET_UNITS;
	GLV_SetTarget (&target);
	GLT_Bind (GLC_DRAW_FRAMEBUFFER, rl_atlas.fbo);
	qglEnable (GL_DEPTH_TEST);
	qglDepthFunc (GL_LEQUAL);
	qglDepthMask (GL_TRUE);
	qglDisable (GL_CULL_FACE);
	GLT_ClearDepth ();
	GLM_Push (GLM_PROJECTION);
	GLM_Push (GLM_VIEW);
	for (i = 0; i < frame->num_cells; i++)
	{
		const rlcell_t	*cell = &frame->cells[i];

		GLF_SetViewport (cell->x, cell->y, cell->size, cell->size);
		GLM_Load (GLM_PROJECTION, cell->projection);
		GLM_Load (GLM_VIEW, cell->view);
		GLF_Commit ();
		RW_DrawLightDepth (frame, cell);
		RM_DrawLightDepth (frame, cell);
		PROF_COUNT (PROFC_LIGHT_CELLS, 1);
	}
	GLM_Pop (GLM_VIEW);
	GLM_Pop (GLM_PROJECTION);
	GLF_SetViewport (view[0], view[1], view[2], view[3]);
	GLF_Commit ();
	if (gl_cull->value)
		qglEnable (GL_CULL_FACE);
	qglDepthFunc (R_FrameDepthFunc ());
	GLV_SetTarget (NULL);
	GLT_Bind (GLC_DRAW_FRAMEBUFFER, scene_target);
}

void RL_PassStateBegin (rlpassstate_t *saved, qboolean blended, GLenum depth_func)
{
	GLS_BlendFunc (&saved->src, &saved->dst);
	qglGetBooleanv (GL_DEPTH_WRITEMASK, &saved->depth_write);
	saved->blended = blended;
	qglDepthFunc (depth_func);
	qglDepthMask (GL_FALSE);
	qglBlendFunc (blended ? GL_SRC_ALPHA : GL_ONE, GL_ONE);
	qglEnable (GL_BLEND);
}

void RL_PassStateEnd (const rlpassstate_t *saved)
{
	if (!saved->blended)
		qglDisable (GL_BLEND);
	qglBlendFunc (saved->src, saved->dst);
	qglDepthMask (saved->depth_write);
	qglDepthFunc (R_FrameDepthFunc ());
}

// each pass's texture names: the atlas (or gl's empty depth texture), then its cookies'
static void RL_FillUnits (int atlas)
{
	int		p, k;

	for (p = 0; p < rl_frame.num_passes; p++)
	{
		rlpass_t	*pass = &rl_scratch.passes[p];

		pass->units[0] = atlas ? rl_atlas.texture : GLT_EmptyDepth ();
		for (k = 0; k < pass->num_cookies; k++)
			pass->units[1 + k] = (unsigned)pass->cookies[k]->texnum;
	}
}

// Gathers and prepares the frame, a second time without shadows when GL refuses the atlas; 0 when an array cannot
// grow.
static int RL_PrepareFrame (void)
{
	rlprepare_t		in;

	if (!RL_Gather (&in))
		return 0;
	in.settings = rl_settings;
	if (rl_atlas.fbo && rl_atlas_cell_size == rl_settings.cell_size)
	{
		in.atlas_across = rl_atlas.width / rl_atlas_cell_size;
		in.atlas_down = rl_atlas.height / rl_atlas_cell_size;
	}
	if (!RL_Prepare (&in, &rl_frame, &rl_scratch))
		return 0;
	if (rl_frame.num_cells && !RL_MakeAtlas (&rl_frame))
	{
		in.settings.shadows = 0;
		return RL_Prepare (&in, &rl_frame, &rl_scratch);
	}
	return 1;
}

// the cell count the atlas can hold, with one line when it is below the asked count
static void RL_HoldCells (rlsettings_t *settings)
{
	int		asked = settings->max_cells;

	settings->max_cells = RL_MaxCells (settings->cell_size, glcaps.max_texture_size, asked);
	if (settings->max_cells < asked && (asked != rl_held_asked || settings->max_cells != rl_held_cells))
		RLOGF (LA_RENDER, LL_DEBUG, "lights: %d shadow cells asked; the driver's textures hold %d of this size\n", asked,
			settings->max_cells);
	rl_held_asked = asked;
	rl_held_cells = settings->max_cells;
}

// Gives the frame to the draws that take the scene's lights (NULL: none); 0 when one of them could not build its light
// programs.
static int RL_UseFrame (const rlframe_t *frame)
{
	qboolean	world = RW_LightsUse (frame);
	qboolean	models = RM_LightsUse (frame);

	return world && models;
}

// Prepares the frame's lights, uploads their blocks, gives them to the draws and draws the shadow cells; 0 when the
// frame draws no light.
static int RL_StartFrame (void)
{
	if (!RL_PrepareFrame ())
	{
		Light_Print (LIGHT_LOG_FRAME_MEMORY, -1, "no memory for the frame");
		return 0;
	}
	if (!rl_frame.num_passes)
		return 0;
	RL_FillUnits (rl_frame.num_cells != 0);
	if (!GLF_SetBlocks (GLF_LIGHTS_BINDING, rl_frame.blocks, sizeof (rlblock_t), rl_frame.num_passes))
	{
		Light_Print (LIGHT_LOG_BLOCKS, -1, "no memory for the frame's light blocks");
		return 0;
	}
	if (!RL_UseFrame (&rl_frame))
	{
		rl_programs_failed = 1;
		Light_Print (LIGHT_LOG_PROGRAMS, -1, "a light program did not build: no lights until the renderer restarts");
		return 0;
	}
	RL_BuildEffects ();
	if (rl_frame.num_cells)
		RL_DrawShadows (&rl_frame);
	PROF_COUNT (PROFC_LIGHT_PASSES, rl_frame.num_passes);
	return 1;
}

void R_LightsBegin (void)
{
	PROF_BEGIN (PROF_LIGHTS);
	if (RM_LightsFailed () && !rl_programs_failed)
	{
		rl_programs_failed = 1;
		Light_Print (LIGHT_LOG_PROGRAMS, -1, "a light program did not build: no lights until the renderer restarts");
	}
	RL_CheckCvars (&rl_settings);
	RL_HoldCells (&rl_settings);
	if (!RL_LightsOn () || !s_num_lights || !RL_ViewHasMap () || !RL_StartFrame ())
	{
		memset (&rl_frame, 0, sizeof (rl_frame));
		RL_UseFrame (NULL);
	}
	PROF_END (PROF_LIGHTS);
}
