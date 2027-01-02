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
 * gl_rlightfx.c: what the scene's lights show in the air: the cone of a spot light with a beam, and the glow of a light
 * with a flare. Both are drawn with the scene's effects, from the frame gl_rlight.c prepared.
 */
#include "gl_local.h"
#include "gl_core.h"
#include "gl_glstate.h"
#include "ref_shaders.h"

/* ---- the numbers of the look ------------------------------------------------------------------------------------ */

#define BEAM_SEGMENTS		32		// steps around a shell's axis
// the shells' shares of the beam's colour. A view through the beam adds both faces of both shells, 0.9 in all: a
// beam of strength 1 stays below white
#define BEAM_OUTER_SHARE	0.15f
#define BEAM_CORE_SHARE		0.3f
#define BEAM_CORE_LEAST		0.25f	// the core shell is at least this share of the outer shell's width ...
#define BEAM_CORE_MOST		0.85f	// ... and at most this, so the two shells never touch
#define FLARE_PICTURE		64		// the glow's picture is this many texels across
#define FLARE_FALLOFF		2.0f	// how fast the picture fades from its middle to its edge
#define FLARE_LAYERS_MOST	16		// a glow is drawn at most this many times over (a stronger one gets no brighter)

// a light's colour times scale
static void Effect_Scaled (const float *in, float scale, float *out)
{
	out[0] = in[0] * scale;
	out[1] = in[1] * scale;
	out[2] = in[2] * scale;
}

/* ---- state the two draws change, and put back ------------------------------------------------------------------- */

typedef struct
{
	GLboolean	blend, depth_test, cull, depth_mask;
	GLenum		blend_src, blend_dst;
} effectstate_t;

static void Effect_SaveState (effectstate_t *saved)
{
	saved->blend = qglIsEnabled (GL_BLEND);
	saved->depth_test = qglIsEnabled (GL_DEPTH_TEST);
	saved->cull = qglIsEnabled (GL_CULL_FACE);
	qglGetBooleanv (GL_DEPTH_WRITEMASK, &saved->depth_mask);
	GLS_BlendFunc (&saved->blend_src, &saved->blend_dst);
}

static void Effect_SetEnabled (GLenum what, GLboolean on)
{
	if (on)
		qglEnable (what);
	else
		qglDisable (what);
}

static void Effect_RestoreState (const effectstate_t *saved)
{
	Effect_SetEnabled (GL_BLEND, saved->blend);
	qglBlendFunc (saved->blend_src, saved->blend_dst);
	Effect_SetEnabled (GL_DEPTH_TEST, saved->depth_test);
	Effect_SetEnabled (GL_CULL_FACE, saved->cull);
	qglDepthMask (saved->depth_mask);
}

/* ---- beams ------------------------------------------------------------------------------------------------------ */

static struct
{
	glbuf_t		cone;			// the unit cone of BEAM_SEGMENTS steps as a strip: apex and rim, apex and rim, ...
	glprog_t	prog;
	int			state;			// 0 not built yet, 1 built, -1 the driver refused it
	int			origin, forward, right, up, shape, eye, color, light;	// uniform handles
} rlfx_beam;

// the unit cone's strip: vertex 2k the apex and 2k + 1 the rim at the k-th step around the axis, as (across, up, along)
static void Beam_MakeCone (void)
{
	float	cone[2 * (BEAM_SEGMENTS + 1)][3];
	int		i;

	for (i = 0; i < 2 * (BEAM_SEGMENTS + 1); i++)
	{
		int		step = i / 2;
		double	angle = 2 * M_PI * step / BEAM_SEGMENTS;

		cone[i][0] = (float)cos (angle);
		cone[i][1] = (float)sin (angle);
		cone[i][2] = (float)(i & 1);
	}
	GLB_CreateStatic (&rlfx_beam.cone, GLC_ARRAY_BUFFER, cone, sizeof (cone));
}

// builds the beam's program and cone once; false, with one developer line the first time, when the program does not
// build
static qboolean Beam_Program (void)
{
	static const char *const	vs[] = { glsl_light_beam_vert, NULL };
	static const char *const	fs[] = { glsl_scene_lights_frag, glsl_light_beam_frag, NULL };

	if (rlfx_beam.state)
		return rlfx_beam.state > 0;
	rlfx_beam.state = GLP_Build330Parts (&rlfx_beam.prog, "light_beam", vs, fs, "") ? 1 : -1;
	if (rlfx_beam.state < 0)
	{
		RLOGF (LA_RENDER, LL_DEBUG, "lights: the beam program did not build: no beams\n");
		return false;
	}
	Beam_MakeCone ();
	rlfx_beam.origin = GLP_Uniform (&rlfx_beam.prog, "u_origin");
	rlfx_beam.forward = GLP_Uniform (&rlfx_beam.prog, "u_forward");
	rlfx_beam.right = GLP_Uniform (&rlfx_beam.prog, "u_right");
	rlfx_beam.up = GLP_Uniform (&rlfx_beam.prog, "u_up");
	rlfx_beam.shape = GLP_Uniform (&rlfx_beam.prog, "u_shape");
	rlfx_beam.eye = GLP_Uniform (&rlfx_beam.prog, "u_eye");
	rlfx_beam.color = GLP_Uniform (&rlfx_beam.prog, "u_color");
	rlfx_beam.light = GLP_Uniform (&rlfx_beam.prog, "u_light");
	return true;
}

// builds the beam's program and cone if they are not built yet, so the pause comes with the other light programs'
void RL_BuildEffects (void)
{
	Beam_Program ();
}

// whether a light shows a cone in the air
static qboolean Beam_Shown (const rlight_t *light)
{
	return light->kind == RLIGHT_SPOT && light->beam > 0;
}

// binds the pass's block and pictures, and sets which of its lights the program draws and where it is
static void Beam_SetLight (const rlframe_t *frame, int pass, int slot, const rlight_t *light)
{
	vec3_t	right;

	GLF_UseBlock (GLF_LIGHTS_BINDING, pass);
	GL_BindUnits (RL_FIRST_UNIT, frame->passes[pass].units, 1 + frame->passes[pass].num_cookies);
	right[0] = light->forward[1] * light->up[2] - light->forward[2] * light->up[1];
	right[1] = light->forward[2] * light->up[0] - light->forward[0] * light->up[2];
	right[2] = light->forward[0] * light->up[1] - light->forward[1] * light->up[0];
	GLP_Set1i (&rlfx_beam.prog, rlfx_beam.light, slot);
	GLP_Set3fv (&rlfx_beam.prog, rlfx_beam.origin, light->origin);
	GLP_Set3fv (&rlfx_beam.prog, rlfx_beam.forward, light->forward);
	GLP_Set3fv (&rlfx_beam.prog, rlfx_beam.right, right);
	GLP_Set3fv (&rlfx_beam.prog, rlfx_beam.up, light->up);
}

// draws one shell: tangent is its radius for each unit of its length, strength its share of the light's colour
static void Beam_DrawShell (const rlight_t *light, float tangent, float strength)
{
	static const glvattr_t	attrs[] = { { GLA_POSITION, 3, GL_FLOAT, 0, 0 } };
	static const glvformat_t	format = { attrs, 1, 3 * sizeof (float) };
	float	shape[2] = { light->range, tangent };
	float	color[3];

	Effect_Scaled (light->color, strength, color);
	GLP_Set2fv (&rlfx_beam.prog, rlfx_beam.shape, shape);
	GLP_Set3fv (&rlfx_beam.prog, rlfx_beam.color, color);
	GLV_SetStream (&format, &rlfx_beam.cone, 0);
	GLV_Draw (GL_TRIANGLE_STRIP, 2 * (BEAM_SEGMENTS + 1), 0, NULL, 0);
}

// the outer shell at the cone's angle, the core inside it at the inner cone's (held between two shares of the outer)
static void Beam_DrawLight (const rlight_t *light, float strength)
{
	float	outer = (float)tan (light->cone * M_PI / 360.0);
	float	inner = (float)tan (light->cone_inner * M_PI / 360.0);

	inner = inner < BEAM_CORE_LEAST * outer ? BEAM_CORE_LEAST * outer : inner;
	inner = inner > BEAM_CORE_MOST * outer ? BEAM_CORE_MOST * outer : inner;
	Beam_DrawShell (light, outer, strength * BEAM_OUTER_SHARE);
	Beam_DrawShell (light, inner, strength * BEAM_CORE_SHARE);
}

// what every beam is drawn with: added, depth tested, no depth write, both faces; false when there is no program
static qboolean Beam_Begin (effectstate_t *saved)
{
	if (!Beam_Program ())
		return false;
	Effect_SaveState (saved);
	qglEnable (GL_BLEND);
	qglBlendFunc (GL_ONE, GL_ONE);
	qglEnable (GL_DEPTH_TEST);
	qglDisable (GL_CULL_FACE);
	qglDepthMask (GL_FALSE);
	GLP_Use (&rlfx_beam.prog);
	GLP_Set3fv (&rlfx_beam.prog, rlfx_beam.eye, r_origin);
	return true;
}

// the vertex state fixed-function code expects, and the state as Beam_Begin found it
static void Beam_End (const effectstate_t *saved)
{
	if (GLV_LegacyDepth () > 0)
		GLV_Reset ();
	Effect_RestoreState (saved);
}

// the cones of the spot lights with a beam, added to the picture behind them, pass by pass; the state is put back
// as found
void RL_DrawBeams (const rlframe_t *frame)
{
	effectstate_t	saved;
	int				pass, slot, drawn = 0;

	if (frame->settings.beams <= 0)
		return;
	for (pass = 0; pass < frame->num_passes; pass++)
		for (slot = 0; slot < frame->passes[pass].count; slot++)
		{
			const rlight_t	*light = &frame->lights[frame->passes[pass].first + slot];

			if (!Beam_Shown (light))
				continue;
			if (!drawn++ && !Beam_Begin (&saved))
				return;
			Beam_SetLight (frame, pass, slot, light);
			Beam_DrawLight (light, light->beam * frame->settings.beams);
		}
	if (drawn)
		Beam_End (&saved);
}

/* ---- flares ----------------------------------------------------------------------------------------------------- */

static image_t	*rlfx_flare_image;

// How much of a flare the eye sees: 1 for a point light; for a spot, 0 outside its cone and rising smoothly to 1 at the
// inner cone, by the angle between its axis and the line from the glow to the eye.
static float Flare_Fade (const rlight_t *light)
{
	vec3_t	to_eye;
	float	length, across, outer, inner, t;

	if (light->kind != RLIGHT_SPOT)
		return 1;
	VectorSubtract (r_origin, light->flare_origin, to_eye);
	length = (float)sqrt (DotProduct (to_eye, to_eye));
	if (length < 0.001f)
		return 1;
	across = DotProduct (light->forward, to_eye) / length;
	outer = (float)cos (light->cone * M_PI / 360.0);
	inner = (float)cos (light->cone_inner * M_PI / 360.0);
	if (inner - outer < 0.001f)
		return across >= outer ? 1.0f : 0.0f;
	t = (across - outer) / (inner - outer);
	t = t < 0 ? 0 : t > 1 ? 1 : t;
	return t * t * (3 - 2 * t);
}

// the share of a glow the fog leaves, by its depth in the view (1 without fog)
static float Flare_FogShare (const rlight_t *light)
{
	const glframe_t	*view = GLF_Frame ();
	vec3_t			offset;

	if (view->fog_on == 0)
		return 1;
	VectorSubtract (light->flare_origin, r_origin, offset);
	return (float)exp (-view->fog_density * fabs (DotProduct (offset, vpn)));
}

// queues the glow of one light: a quad across the view, flare_size wide, in the light's colour times strength. A
// colour with a channel above 1 is drawn as that many layers, since a vertex colour stops at 1
static void Flare_Queue (const glqstate_t *state, const rlight_t *light, float strength)
{
	// wound so that the quad's front is towards the eye
	static const float	corner[4][2] = { { -1, -1 }, { -1, 1 }, { 1, 1 }, { 1, -1 } };
	static const float	st[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
	float				half = light->flare_size * 0.5f;
	float				brightest = max (light->color[0], max (light->color[1], light->color[2])) * strength;
	int					layers = brightest > FLARE_LAYERS_MOST ? FLARE_LAYERS_MOST : brightest > 1 ? (int)ceilf (brightest) : 1;
	glqvert_t			*v = GLQ_Quads (state, layers);
	int					i, axis;

	for (i = 0; i < 4; i++)
	{
		for (axis = 0; axis < 3; axis++)
			v[i].xyz[axis] = light->flare_origin[axis] + vright[axis] * corner[i][0] * half + vup[axis] * corner[i][1] * half;
		v[i].st[0] = st[i][0];
		v[i].st[1] = st[i][1];
		Effect_Scaled (light->color, strength / layers, v[i].rgba);
		v[i].rgba[3] = 1;
	}
	for (i = 1; i < layers; i++)
		memcpy (v + 4 * i, v, 4 * sizeof (*v));
}

// the glow at each light with a flare, added to the picture: depth tested against everything drawn, no depth write.
// The queue is drawn here, and the blend, depth test and depth mask are put back as found.
void RL_DrawFlares (const rlframe_t *frame)
{
	glqstate_t		state = { 0, GLE_TEXTURE, 0, GL_ONE, GL_ONE, 1, 0 };
	effectstate_t	saved;
	float			fade;
	int				i, queued = 0;

	if (!frame->settings.flares || !rlfx_flare_image)
		return;
	state.texnum = rlfx_flare_image->texnum;
	for (i = 0; i < frame->num_lights; i++)
	{
		if (frame->lights[i].flare <= 0)
			continue;
		fade = Flare_Fade (&frame->lights[i]) * Flare_FogShare (&frame->lights[i]);
		if (fade <= 0)
			continue;
		if (!queued++)
			Effect_SaveState (&saved);		// before the first GLQ_Quads: it draws the queue when the queue is full, and a draw changes the state
		Flare_Queue (&state, &frame->lights[i], frame->lights[i].flare * fade);
	}
	if (!queued)
		return;
	GLQ_Flush ();
	Effect_RestoreState (&saved);
}

// frees the beam's program and cone, and forgets the flare's picture (the images' shutdown frees it)
void RL_FreeEffects (void)
{
	GLP_Free (&rlfx_beam.prog);
	GLB_Free (&rlfx_beam.cone);
	memset (&rlfx_beam, 0, sizeof (rlfx_beam));
	rlfx_flare_image = NULL;
}

qboolean RL_IsOwnImage (const image_t *image)
{
	return image && image == rlfx_flare_image;
}

// makes the flare's picture: a soft round glow, white in the middle and black at its edge
void RL_InitImages (void)
{
	byte	pixels[FLARE_PICTURE][FLARE_PICTURE][4];
	float	across, up, edge;
	int		column, row, level;

	for (row = 0; row < FLARE_PICTURE; row++)
		for (column = 0; column < FLARE_PICTURE; column++)
		{
			across = (column + 0.5f) / (FLARE_PICTURE * 0.5f) - 1;
			up = (row + 0.5f) / (FLARE_PICTURE * 0.5f) - 1;
			edge = 1 - (float)sqrt (across * across + up * up);
			edge = edge < 0 ? 0 : edge;
			level = (int)(255 * pow (edge * edge * (3 - 2 * edge), FLARE_FALLOFF) + 0.5);
			pixels[row][column][0] = pixels[row][column][1] = pixels[row][column][2] = (byte)level;
			pixels[row][column][3] = 255;
		}
	// a 2D picture's type: a map change does not free it
	rlfx_flare_image = GL_LoadPic ("***light_flare***", (byte *)pixels, FLARE_PICTURE, FLARE_PICTURE, it_pic, 32);
	GL_BindExact (rlfx_flare_image->texnum);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GLC_CLAMP_TO_EDGE);
	qglTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GLC_CLAMP_TO_EDGE);
}
