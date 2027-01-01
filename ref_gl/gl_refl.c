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

// the opaque surfaces of the world walk and the map overlay that reflect the sky, for REFL_DrawWindows; reset every frame
msurface_t	*refl_list[MAX_REFL_LIST];
int			refl_count;

// REFL_SurfaceCoords' result: two coordinates a vertex, grown to the largest surface drawn
static float	*refl_st;
static size_t	refl_st_floats;		// floats refl_st holds

void REFL_Shutdown (void)
{
	free (refl_st);
	refl_st = NULL;
	refl_st_floats = 0;
}

// the polygon after poly that surf's reflection covers: a warped surface's pieces are linked by next, other polygons
// by chain
static const glpoly_t *REFL_NextPolygon (const msurface_t *surf, const glpoly_t *poly)
{
	return (surf->flags & SURF_DRAWTURB) ? poly->next : poly->chain;
}

// sets eye to the point the reflection of surf's polygons from first up to end (not included) is seen from: the view
// origin pushed off surf's plane, further the nearer their nearest vertex is
static void REFL_Eye (const msurface_t *surf, const glpoly_t *first, const glpoly_t *end, vec3_t eye)
{
	const glpoly_t	*poly;
	const float		*vert;
	float			eye_push = 0, dist;
	vec3_t			view_dir;
	int				vertnum;

	for (poly = first; poly != end; poly = REFL_NextPolygon (surf, poly))
		for (vertnum = 0, vert = poly->verts[0]; vertnum < poly->numverts; vertnum++, vert += VERTEXSIZE)
		{
			VectorSubtract (vert, r_newrefdef.vieworg, view_dir);
			dist = VectorLength (view_dir);
			if (dist < 2048 && (2048 - dist) * 0.1 > eye_push)
				eye_push = (2048 - dist) * 0.1;
		}
	VectorMA (r_newrefdef.vieworg, (surf->flags & SURF_PLANEBACK) ? -eye_push : eye_push, surf->plane->normal, eye);
}

// two texture coordinates for each vertex of the polygons surf's reflection covers, in order: the view direction
// mirrored on the surface's plane, from an eye pushed off the plane near the viewer, so the reflection shifts as the
// viewer approaches. A warped surface's pieces share one eye, so the reflection runs on across their edges
static const float *REFL_SurfaceCoords (const msurface_t *surf)
{
	const glpoly_t	*poly;
	const float		*vert;
	float			*normal = surf->plane->normal, along_normal, *st;
	vec3_t			eye, view_dir, refl_dir;
	size_t			floats = 0;
	int				vertnum;
	qboolean		warped = (surf->flags & SURF_DRAWTURB) != 0;

	for (poly = surf->polys; poly; poly = REFL_NextPolygon (surf, poly))
		if (poly->numverts > 0)
			floats += 2 * (size_t) poly->numverts;
	if (floats > refl_st_floats)
	{
		refl_st = (float *) R_Realloc (refl_st, floats * sizeof (float), "REFL_SurfaceCoords");
		refl_st_floats = floats;
	}

	if (warped)
		REFL_Eye (surf, surf->polys, NULL, eye);
	for (poly = surf->polys, st = refl_st; poly; poly = REFL_NextPolygon (surf, poly))
	{
		if (!warped)
			REFL_Eye (surf, poly, poly->chain, eye);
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

// the sky's window reflection over each of the surfaces, all of which reflect; false when the sky has no reflection.
// It leaves the reflection's blend on and depth writes off, so what is drawn later behind a surface still shows
static qboolean REFL_Draw (msurface_t *const *surfs, int count)
{
	int		i;

	if (!refl_window_image)
		return false;

	PROF_COUNT (PROFC_REFL_SURFS, count);
	GL_MBind (GL_TEXTURE0_SGIS, refl_window_image->texnum);
	qglEnable (GL_BLEND);
	qglBlendFunc (GL_SRC_ALPHA, GL_ONE);
	qglDepthMask (0);
	for (i = 0; i < count; i++)
		if (surfs[i]->polys)
			RW_DrawReflection (surfs[i], REFL_SurfaceCoords (surfs[i]), 2 * surfs[i]->texinfo->wmat->refl_strength);
	return true;
}

/*
================
REFL_DrawWindows

The sky's window reflection, added over every opaque reflective surface the last world walk collected, before the
entities. A see-through surface's reflection is drawn in the alpha pass (REFL_DrawOver).
================
*/
void REFL_DrawWindows (void)
{
	if (REFL_Draw (refl_list, refl_count))
	{
		qglDepthMask (1);
		qglDisable (GL_BLEND);
	}
}

// the sky's window reflection over one see-through surface, drawn in the alpha pass just before the surface; when it
// draws (true), it leaves the reflection's blend on and depth writes off for the caller to set back
qboolean REFL_DrawOver (msurface_t *surf)
{
	return REFL_Draw (&surf, 1);
}


// the sky's window reflection image (env/<sky>winrefl.tga), drawn by REFL_DrawWindows and REFL_DrawOver
image_t		*refl_window_image;

// the level's fog and the images of the reflection and fire effects; a fog density that is negative or not finite
// is refused with one line, and the level has no fog
void __cdecl R_SetMapEnvironment(float density, vec3_t fogval, float density2, vec3_t fogval2)
{
	if (isfinite (density) && density >= 0)
	{
		VectorCopy (fogval, map_fog_color);
		map_fog_density = density;
	}
	else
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
