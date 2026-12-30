/*
gl_refl.c -- reflections: window reflections, environment images and map fog setup

Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or modify it under the terms of the GNU
General Public License as published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version. See LICENSE.
*/

#include <assert.h>
#include "gl_local.h"
#include "gl_core.h"
#include "gl_prof.h"
#include "gl_fx.h"

// the world walk's surfaces that reflect the sky, for REFL_DrawWindows; reset every frame
msurface_t	*refl_list[MAX_REFL_LIST];
int			refl_count;

// REFL_SurfaceCoords' result: two coordinates a vertex, grown to the largest surface drawn
static float	*refl_st;
static size_t	refl_st_floats;		// floats refl_st holds

// two texture coordinates for each vertex of surf's polygons, in order: the view direction mirrored on the surface's
// plane, from an eye pushed off the plane near the viewer, so the reflection shifts as the viewer approaches
static const float *REFL_SurfaceCoords (const msurface_t *surf)
{
	const glpoly_t	*poly;
	const float		*vert;
	float			*normal = surf->plane->normal, eye_push, dist, along_normal, *st;
	vec3_t			eye, view_dir, refl_dir;
	size_t			floats = 0;
	int				vertnum;

	for (poly = surf->polys; poly; poly = poly->chain)
		if (poly->numverts > 0)
			floats += 2 * (size_t) poly->numverts;
	if (floats > refl_st_floats)
	{
		refl_st = (float *) R_Realloc (refl_st, floats * sizeof (float), "REFL_SurfaceCoords");
		refl_st_floats = floats;
	}

	for (poly = surf->polys, st = refl_st; poly; poly = poly->chain)
	{
		eye_push = 0;
		for (vertnum = 0, vert = poly->verts[0]; vertnum < poly->numverts; vertnum++, vert += VERTEXSIZE)
		{
			VectorSubtract (vert, r_newrefdef.vieworg, view_dir);
			dist = VectorLength (view_dir);
			if (dist < 2048 && (2048 - dist) * 0.1 > eye_push)
				eye_push = (2048 - dist) * 0.1;
		}
		if (surf->flags & SURF_PLANEBACK)
			VectorMA (r_newrefdef.vieworg, -eye_push, normal, eye);
		else
			VectorMA (r_newrefdef.vieworg, eye_push, normal, eye);

		for (vertnum = 0, vert = poly->verts[0]; vertnum < poly->numverts; vertnum++, vert += VERTEXSIZE, st += 2)
		{
			VectorSubtract (vert, eye, view_dir);
			VectorNormalize (view_dir);
			along_normal = DotProduct (normal, view_dir);
			VectorMA (view_dir, -2 * along_normal, normal, refl_dir);
			VectorNormalize (refl_dir);
			st[0] = 0.5 - refl_dir[1] * 0.5;
			st[1] = 0.5 - refl_dir[0] * 0.5;
		}
	}
	return refl_st;
}

// the reflection in immediate mode, over a surface the world program does not draw: a sky or warped face, or one of the
// alpha chain (the alpha pass draws it over the reflection, tested against the depth this writes)
static void REFL_DrawFixed (const msurface_t *surf, const float *st, float strength)
{
	const glpoly_t	*poly;
	const float		*vert;
	int				vertnum;

	GLV_LegacyBegin ("REFL_DrawWindows");
	GL_TexEnv (GL_MODULATE);
	for (poly = surf->polys; poly; poly = poly->chain)
	{
		qglColor4f (1, 1, 1, strength);
		qglBegin (GL_POLYGON);
		for (vertnum = 0, vert = poly->verts[0]; vertnum < poly->numverts; vertnum++, vert += VERTEXSIZE, st += 2)
		{
			qglTexCoord2f (st[0], st[1]);
			qglVertex3fv (vert);
		}
		qglEnd ();
	}
	qglColor4f (1, 1, 1, 1);
	GLV_LegacyEnd ();
}

// RW_DrawReflection draws with fixed function until the world program draws the reflections: its draws run in a bracket,
// unit 0 modulating the reflection image by the colour
static void REFL_FixedWorldBegin (void)
{
	GLV_LegacyBegin ("REFL_FixedWorldBegin");
	GL_TexEnv (GL_MODULATE);
}

// the colour white again, then the bracket's end
static void REFL_FixedWorldEnd (void)
{
	qglColor4f (1, 1, 1, 1);
	GLV_LegacyEnd ();
}

/*
================
REFL_DrawWindows

The sky's window reflection, added over every reflective surface the last world walk collected: by the world's draw
over a surface the world program drew (one in the world's buffer, not on the alpha chain), else in immediate mode.
================
*/
void REFL_DrawWindows (void)
{
	int			surfnum;
	msurface_t	*surf;
	float		strength;

	if (!refl_window_image)
		return;

	PROF_COUNT (PROFC_REFL_SURFS, refl_count);

	GL_BindUnit (0, refl_window_image->texnum);
	qglEnable (GL_BLEND);
	qglBlendFunc (GL_SRC_ALPHA, GL_ONE);
	REFL_FixedWorldBegin ();

	for (surfnum = 0; surfnum < refl_count; surfnum++)
	{
		surf = refl_list[surfnum];

		strength = surf->texinfo->wmat->refl_strength;
		if (strength <= 0)
			continue;
		strength *= 2;
		if (!surf->polys)
			continue;

		if (surf->vbo_n <= 0 || R_SurfaceIsTranslucent (surf))
			REFL_DrawFixed (surf, REFL_SurfaceCoords (surf), strength);
		else
			RW_DrawReflection (surf, REFL_SurfaceCoords (surf), strength);
	}

	REFL_FixedWorldEnd ();
	qglDisable (GL_BLEND);
}


// the sky's window reflection image (env/<sky>winrefl.tga), drawn by REFL_DrawWindows
image_t		*refl_window_image;

// the level's fog and the images of the reflection and fire effects; a fog density that is negative or not finite
// is refused with one line, and the level has no fog
void __cdecl R_SetMapEnvironment(float density, vec3_t fogval, float density2, vec3_t fogval2)
{
	VectorCopy (fogval, map_fog_color);
	map_fog_density = density;
	if (!isfinite (density) || density < 0)
	{
		R_Printf (PRINT_ALL, "R_SetMapEnvironment: fog density %g is negative or not finite: the level is drawn without fog\n", density);
		VectorClear (map_fog_color);
		map_fog_density = 0;
	}

	env_refl_image = GL_FindImage ("textures/reflmap.tga", it_skin);
	env_spec_image = GL_FindImage ("textures/specular.tga", it_skin);
	fire_overlay_image = GL_FindImage ("sprites/firescreen.tga", it_sky);

	GLV_LegacyBegin ("R_SetMapEnvironment");	// the effects' .props build GLSL 1.20 programs
	SPR_Init ();
	GLV_LegacyEnd ();
}

// reflection and specular images
image_t		*env_model_image;		// reflection image of the model being drawn
image_t		*env_refl_image;		// textures/reflmap.tga
image_t		*env_spec_image;	// textures/specular.tga
