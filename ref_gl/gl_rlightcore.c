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
 * gl_rlightcore.c: the scene's lights as pure functions (gl_rlightcore.h). Of the map, only its walk stack is written.
 */
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../game/q_shared.h"
#include "../qcommon/qfiles.h"
#include "gl_rlightcore.h"
#include "gl_model.h"

#define RL_AXIS_TOLERANCE	0.001f
#define RL_MAX_RECORD_BYTES	(INT64_C (1) << 31)

// 1 when v is from low to high; a NaN is in no range
static int RL_InRange (float v, float low, float high)
{
	return v >= low && v <= high;
}

static int RL_AllInRange (const float *v, int count, float low, float high)
{
	int		i;

	for (i = 0; i < count; i++)
		if (!RL_InRange (v[i], low, high))
			return 0;
	return 1;
}

rl_reason_t RL_Check (const rlights_t *set)
{
	int		i;

	if (set->size < (int)(offsetof (rlights_t, keys) + sizeof (set->keys)))
		return RL_SET_SIZE;
	if (set->light_size < (int)(offsetof (rlight_t, flare_origin) + sizeof (((rlight_t *)0)->flare_origin)))
		return RL_SET_LIGHT_SIZE;
	if (set->count < 0 || set->num_keys < 0)
		return RL_SET_COUNT;
	if ((int64_t)set->count * set->light_size > RL_MAX_RECORD_BYTES
		|| (int64_t)set->num_keys * (int64_t)sizeof (int) > RL_MAX_RECORD_BYTES)
		return RL_SET_BYTES;
	if ((set->count > 0 && !set->lights) || (set->num_keys > 0 && !set->keys))
		return RL_SET_NULL;
	for (i = 0; i < set->num_keys; i++)
		if (set->keys[i] < 0)
			return RL_SET_KEY;
	return RL_OK;
}

// a spot's axes: each of unit length and at right angles to the other, within RL_AXIS_TOLERANCE
static int RL_AxesValid (const float *forward, const float *up)
{
	float	forward_length = sqrtf (forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
	float	up_length = sqrtf (up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
	float	dot = forward[0] * up[0] + forward[1] * up[1] + forward[2] * up[2];

	return fabsf (forward_length - 1.0f) <= RL_AXIS_TOLERANCE && fabsf (up_length - 1.0f) <= RL_AXIS_TOLERANCE
		&& fabsf (dot) <= RL_AXIS_TOLERANCE;
}

// the numbers every light has, and a spot's cone
static int RL_NumbersValid (const rlight_t *light)
{
	if (!RL_AllInRange (light->origin, 3, -RLIGHT_MAX_COORD, RLIGHT_MAX_COORD)
		|| !RL_AllInRange (light->color, 3, 0.0f, RLIGHT_MAX_COLOR)
		|| !RL_InRange (light->range, 1.0f, RLIGHT_MAX_RANGE)
		|| !RL_InRange (light->nearclip, 0.0f, light->range)
		|| !RL_InRange (light->beam, 0.0f, RLIGHT_MAX_BEAM)
		|| !RL_InRange (light->flare, 0.0f, RLIGHT_MAX_FLARE))
		return 0;
	if (light->kind == RLIGHT_SPOT)
		return RL_InRange (light->cone, 1.0f, RLIGHT_MAX_CONE) && RL_InRange (light->cone_inner, 0.0f, light->cone);
	return 1;
}

int RL_LightValid (const rlight_t *light, rl_reason_t *reason)
{
	rl_reason_t		why = RL_OK;

	if ((light->kind != RLIGHT_POINT && light->kind != RLIGHT_SPOT) || (light->flags & ~(unsigned)RLIGHT_SHADOWS))
		why = RL_LIGHT_KIND;
	else if (!RL_NumbersValid (light))
		why = RL_LIGHT_NUMBER;
	else if (light->kind == RLIGHT_SPOT && !RL_AxesValid (light->forward, light->up))
		why = RL_LIGHT_AXES;
	else if (light->holder < 0)
		why = RL_LIGHT_HOLDER;
	else if (light->flare > 0.0f && (!RL_InRange (light->flare_size, 1.0f, RLIGHT_MAX_FLARE_SIZE)
		|| !RL_AllInRange (light->flare_origin, 3, -RLIGHT_MAX_COORD, RLIGHT_MAX_COORD)))
		why = RL_LIGHT_FLARE;
	if (reason)
		*reason = why;
	return why == RL_OK;
}

void RL_LightAt (const rlights_t *set, int index, rlight_t *light)
{
	size_t	have = (size_t)set->light_size < sizeof (*light) ? (size_t)set->light_size : sizeof (*light);

	memset (light, 0, sizeof (*light));
	memcpy (light, (const unsigned char *)set->lights + (size_t)index * (size_t)set->light_size, have);
}

int RL_Grow (void *array_pointer, int *room, int count, size_t size)
{
	void	*array, *grown;
	int		want;

	if (count <= *room)
		return 1;
	want = *room > INT_MAX / 2 ? count : *room * 2;
	if (want < count)
		want = count;
	if (want < 1 || size == 0 || (size_t)want > SIZE_MAX / size)
		return 0;
	memcpy (&array, array_pointer, sizeof (array));
	grown = realloc (array, (size_t)want * size);
	if (!grown)
		return 0;
	memcpy (array_pointer, &grown, sizeof (grown));
	*room = want;
	return 1;
}

/* ---- the prepared frame ----------------------------------------------------------------------------------------- */

#define RL_RADIANS			((float)(M_PI / 180.0))
#define RL_BOX_EMPTY		1.0e30f

// the faces of a point light: the axis it looks along and its up, in the order of gl_rlightcore.h
static const float rl_face_axes[6][2][3] =
{
	{ {  1, 0, 0 }, { 0, 0, 1 } },
	{ { -1, 0, 0 }, { 0, 0, 1 } },
	{ { 0,  1, 0 }, { 0, 0, 1 } },
	{ { 0, -1, 0 }, { 0, 0, 1 } },
	{ { 0, 0,  1 }, { 1, 0, 0 } },
	{ { 0, 0, -1 }, { 1, 0, 0 } }
};

// the box a cell's surfaces and entities are walked for, with the planes of its frustum
typedef struct
{
	const model_t	*world;
	const rlight_t	*light;
	rlscratch_t		*scratch;
	float			planes[6][4];
	float			mins[3], maxs[3];		// the light's box
	int				num_surfaces;			// surfaces written to the scratch so far, of every cell
	int				num_entities;
} rlwalk_t;

static void RL_Cross (const float *a, const float *b, float *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

// out = a * b, column-major
static void RL_MatrixMultiply (const float *a, const float *b, float *out)
{
	int		column, row, k;

	for (column = 0; column < 4; column++)
		for (row = 0; row < 4; row++)
		{
			float	sum = 0;

			for (k = 0; k < 4; k++)
				sum += a[k * 4 + row] * b[column * 4 + k];
			out[column * 4 + row] = sum;
		}
}

// The view of a light looking along forward with up above it: eye x to the right (forward cross up), y up, z backwards
static void RL_ViewMatrix (float *m, const float *origin, const float *forward, const float *up)
{
	float	right[3];
	int		i;

	RL_Cross (forward, up, right);
	memset (m, 0, 16 * sizeof (*m));
	for (i = 0; i < 3; i++)
	{
		m[i * 4] = right[i];
		m[i * 4 + 1] = up[i];
		m[i * 4 + 2] = -forward[i];
	}
	m[12] = -DotProduct (right, origin);
	m[13] = -DotProduct (up, origin);
	m[14] = DotProduct (forward, origin);
	m[15] = 1.0f;
}

// a perspective projection with the same half-angle tangent both ways
static void RL_ProjectionMatrix (float *m, float tangent, float near_plane, float far_plane)
{
	memset (m, 0, 16 * sizeof (*m));
	m[0] = m[5] = 1.0f / tangent;
	m[10] = -(far_plane + near_plane) / (far_plane - near_plane);
	m[11] = -1.0f;
	m[14] = -2.0f * far_plane * near_plane / (far_plane - near_plane);
}

// a light's near plane as held: its nearclip, or RL_NEAR_LEAST when that is less (or not a number)
static float RL_HeldNear (const rlight_t *light)
{
	return light->nearclip >= RL_NEAR_LEAST ? light->nearclip : RL_NEAR_LEAST;
}

// how much wider than its view a cell of size texels is drawn: the view's edge then falls half a texel inside the
// cell, where lookups are held
static float RL_Widening (int size)
{
	return size >= 2 ? (float)size / (float)(size - 1) : 1.0f;
}

static const struct image_s *RL_LightCookie (const rlight_t *light)
{
	return light->kind == RLIGHT_SPOT ? light->cookie : NULL;
}

int RL_MaxCells (int cell_size, int max_texture_size, int asked)
{
	int64_t		side, most;

	if (cell_size < 1 || max_texture_size < cell_size || asked < 1)
		return 0;
	side = max_texture_size / cell_size;
	most = side * side;
	return most < asked ? (int)most : asked;
}

int RL_BoxLit (const rlpass_t *pass, const float *mins, const float *maxs)
{
	int		i;

	for (i = 0; i < 3; i++)
		if (mins[i] > pass->maxs[i] || maxs[i] < pass->mins[i])
			return 0;
	return 1;
}

/* ---- lights and passes ---- */

// Copies the lights in view to the scratch, in the set's order.
static int RL_KeepLights (const rlprepare_t *in, rlframe_t *out, rlscratch_t *scratch)
{
	int		i, count = 0;

	for (i = 0; i < in->num_lights; i++)
		if (!in->in_view || in->in_view[i])
			count++;
	if (!RL_Grow (&scratch->lights, &scratch->lights_room, count, sizeof (*scratch->lights)))
		return 0;
	count = 0;
	for (i = 0; i < in->num_lights; i++)
		if (!in->in_view || in->in_view[i])
			scratch->lights[count++] = in->lights[i];
	out->lights = scratch->lights;
	out->num_lights = count;
	return 1;
}

// the slot of cookie in pass, adding it when there is room; -1 when the pass has seven others
static int RL_PassCookie (rlpass_t *pass, const struct image_s *cookie)
{
	int		i;

	for (i = 0; i < pass->num_cookies; i++)
		if (pass->cookies[i] == cookie)
			return i;
	if (pass->num_cookies >= RL_PASS_COOKIES)
		return -1;
	pass->cookies[pass->num_cookies] = cookie;
	return pass->num_cookies++;
}

static void RL_PassAddBox (rlpass_t *pass, const rlight_t *light)
{
	int		i;

	for (i = 0; i < 3; i++)
	{
		if (light->origin[i] - light->range < pass->mins[i])
			pass->mins[i] = light->origin[i] - light->range;
		if (light->origin[i] + light->range > pass->maxs[i])
			pass->maxs[i] = light->origin[i] + light->range;
	}
}

// Starts a pass at light first; NULL when the passes cannot grow.
static rlpass_t *RL_OpenPass (rlframe_t *out, rlscratch_t *scratch, int first)
{
	rlpass_t	*pass;
	int			i, block_room = scratch->passes_room;

	// blocks has one entry for each pass and grows with it, so passes_room counts both
	if (out->num_passes == INT_MAX
		|| !RL_Grow (&scratch->blocks, &block_room, out->num_passes + 1, sizeof (*scratch->blocks))
		|| !RL_Grow (&scratch->passes, &scratch->passes_room, out->num_passes + 1, sizeof (*scratch->passes)))
		return NULL;
	pass = &scratch->passes[out->num_passes++];
	memset (pass, 0, sizeof (*pass));
	pass->first = first;
	for (i = 0; i < 3; i++)
	{
		pass->mins[i] = RL_BOX_EMPTY;
		pass->maxs[i] = -RL_BOX_EMPTY;
	}
	return pass;
}

// Splits the lights into passes: a pass ends at RL_PASS_LIGHTS lights or when a cookie would be its eighth.
static int RL_BuildPasses (rlframe_t *out, rlscratch_t *scratch)
{
	rlpass_t	*pass = NULL;
	int			i;

	for (i = 0; i < out->num_lights; i++)
	{
		const rlight_t	*light = &scratch->lights[i];

		if (!pass || pass->count >= RL_PASS_LIGHTS || (RL_LightCookie (light) && RL_PassCookie (pass, RL_LightCookie (light)) < 0))
		{
			pass = RL_OpenPass (out, scratch, i);
			if (!pass)
				return 0;
			if (RL_LightCookie (light))
				RL_PassCookie (pass, RL_LightCookie (light));
		}
		pass->count++;
		RL_PassAddBox (pass, light);
	}
	out->passes = scratch->passes;
	return 1;
}

// One light of a block with no shadow cell: the numbers the shader reads, all finite.
static void RL_BlockLight (rlblocklight_t *b, const rlight_t *light, int cookie_unit)
{
	int		i;

	memset (b, 0, sizeof (*b));
	for (i = 0; i < 3; i++)
	{
		b->origin_range[i] = light->origin[i];
		b->color_nearclip[i] = light->color[i];
	}
	b->origin_range[3] = light->range;
	b->color_nearclip[3] = RL_HeldNear (light);
	if (light->kind == RLIGHT_SPOT)
	{
		for (i = 0; i < 3; i++)
		{
			b->forward_cone[i] = light->forward[i];
			b->up_inner[i] = light->up[i];
		}
		b->forward_cone[3] = cosf (light->cone * 0.5f * RL_RADIANS);
		b->up_inner[3] = cosf (light->cone_inner * 0.5f * RL_RADIANS);
	}
	else
		b->forward_cone[3] = -2.0f;
	b->shadow[0] = -1.0f;
	b->shadow[1] = 1.0f;
	b->cookie[0] = (float)cookie_unit;
}

// the texture unit of the light's cookie in its pass, or -1
static int RL_CookieUnit (const rlpass_t *pass, const rlight_t *light)
{
	int		i;

	if (!RL_LightCookie (light))
		return -1;
	for (i = 0; i < pass->num_cookies; i++)
		if (pass->cookies[i] == RL_LightCookie (light))
			return RL_FIRST_UNIT + 1 + i;
	return -1;
}

// Fills the block of each pass, its lights without shadows yet.
static void RL_BuildBlocks (rlframe_t *out, rlscratch_t *scratch)
{
	int		p, k;

	for (p = 0; p < out->num_passes; p++)
	{
		const rlpass_t	*pass = &scratch->passes[p];
		rlblock_t		*block = &scratch->blocks[p];

		memset (block, 0, sizeof (*block));
		block->counts[0] = (float)pass->count;
		for (k = 0; k < pass->count; k++)
			RL_BlockLight (&block->lights[k], &scratch->lights[pass->first + k], RL_CookieUnit (pass, &scratch->lights[pass->first + k]));
	}
	out->blocks = scratch->blocks;
}

/* ---- shadow cells ---- */

// The cell of light from the face's axes (a spot's own), looking from the light to its range.
static void RL_MakeCell (rlcell_t *cell, const rlight_t *light, int index, int face, int size)
{
	const float		*forward = light->forward, *up = light->up;
	float			tangent = 1.0f, widening = RL_Widening (size);

	memset (cell, 0, sizeof (*cell));
	cell->light = index;
	cell->face = face;
	cell->size = size;
	if (light->kind == RLIGHT_SPOT)
		tangent = tanf (light->cone * 0.5f * RL_RADIANS);
	else
	{
		forward = rl_face_axes[face][0];
		up = rl_face_axes[face][1];
	}
	RL_ViewMatrix (cell->view, light->origin, forward, up);
	RL_ProjectionMatrix (cell->projection, tangent * widening, RL_HeldNear (light), light->range);
}

// Gives the light at index its cells (one for a spot, six for a point light) when it asks, may cast and the frame has
// cells left, and writes them into its block light; 0 when the cells cannot grow.
static int RL_AddLightCells (rlframe_t *out, rlscratch_t *scratch, int index, rlblocklight_t *block)
{
	const rlight_t	*light = &scratch->lights[index];
	int				count = light->kind == RLIGHT_SPOT ? 1 : 6, face;
	float			near_plane = RL_HeldNear (light), far_plane = light->range;

	if (!(light->flags & RLIGHT_SHADOWS) || !out->settings.shadows || !(near_plane < far_plane)
		|| out->settings.cell_size < 1 || out->settings.max_cells < count || out->num_cells > out->settings.max_cells - count)
		return 1;
	if (!RL_Grow (&scratch->cells, &scratch->cells_room, out->num_cells + count, sizeof (*scratch->cells)))
		return 0;
	for (face = 0; face < count; face++)
		RL_MakeCell (&scratch->cells[out->num_cells + face], light, index, face, out->settings.cell_size);
	block->shadow[0] = (float)out->num_cells;
	block->shadow[1] = RL_Widening (out->settings.cell_size);
	if (light->kind == RLIGHT_SPOT)
		RL_MatrixMultiply (scratch->cells[out->num_cells].projection, scratch->cells[out->num_cells].view, block->clip);
	else
	{
		block->shadow[2] = far_plane / (far_plane - near_plane);
		block->shadow[3] = -far_plane * near_plane / (far_plane - near_plane);
	}
	out->num_cells += count;
	return 1;
}

// Gives cells to the lights in the set's order.
static int RL_BuildCells (rlframe_t *out, rlscratch_t *scratch)
{
	const rlpass_t	*pass = scratch->passes;
	int				i;

	for (i = 0; i < out->num_lights; i++)
	{
		while (i >= pass->first + pass->count)
			pass++;
		if (!RL_AddLightCells (out, scratch, i, &scratch->blocks[pass - scratch->passes].lights[i - pass->first]))
			return 0;
	}
	out->cells = scratch->cells;
	return 1;
}

// The atlas's grid, across columns by down rows: as square as it can be, and at least as large as the atlas already
// made (in->atlas_across by in->atlas_down), so a frame with fewer cells keeps it.
static void RL_PlaceCells (const rlprepare_t *in, rlframe_t *out, rlscratch_t *scratch)
{
	int		n = out->num_cells, across = 0, down = 0, i;

	if (n)
	{
		across = 1;
		while (across * across < n)
			across++;
		across = across > in->atlas_across ? across : in->atlas_across;
		down = (n + across - 1) / across;
		down = down > in->atlas_down ? down : in->atlas_down;
	}
	out->cells_across = across;
	out->cells_down = down;
	for (i = 0; i < n; i++)
	{
		scratch->cells[i].x = (i % across) * scratch->cells[i].size;
		scratch->cells[i].y = (i / across) * scratch->cells[i].size;
	}
	for (i = 0; i < out->num_passes; i++)
	{
		scratch->blocks[i].counts[1] = (float)across;
		scratch->blocks[i].counts[2] = n ? (float)out->settings.cell_size : 0.0f;
		scratch->blocks[i].counts[3] = (float)out->cells_down;
	}
}

/* ---- what a cell draws ---- */

// the six planes of the cell's frustum, each with its inside at a positive distance
static void RL_FrustumPlanes (const rlcell_t *cell, float planes[6][4])
{
	float	clip[16];
	int		i;

	RL_MatrixMultiply (cell->projection, cell->view, clip);
	for (i = 0; i < 4; i++)
	{
		planes[0][i] = clip[i * 4 + 3] + clip[i * 4];
		planes[1][i] = clip[i * 4 + 3] - clip[i * 4];
		planes[2][i] = clip[i * 4 + 3] + clip[i * 4 + 1];
		planes[3][i] = clip[i * 4 + 3] - clip[i * 4 + 1];
		planes[4][i] = clip[i * 4 + 3] + clip[i * 4 + 2];
		planes[5][i] = clip[i * 4 + 3] - clip[i * 4 + 2];
	}
}

// 1 when the box lies wholly outside one plane of the frustum
static int RL_BoxOutside (const float planes[6][4], const float *mins, const float *maxs)
{
	int		i;

	for (i = 0; i < 6; i++)
	{
		const float	*plane = planes[i];
		float		sum = plane[3];
		int			axis;

		for (axis = 0; axis < 3; axis++)
			sum += plane[axis] * (plane[axis] >= 0 ? maxs[axis] : mins[axis]);
		if (sum < 0)
			return 1;
	}
	return 0;
}

// 1 when the node's or leaf's box (six floats, mins then maxs) meets the light's box and the cell's frustum
static int RL_NodeTouches (const rlwalk_t *walk, const float *minmaxs)
{
	int		i;

	for (i = 0; i < 3; i++)
		if (minmaxs[i] > walk->maxs[i] || minmaxs[3 + i] < walk->mins[i])
			return 0;
	return !RL_BoxOutside (walk->planes, minmaxs, minmaxs + 3);
}

int RL_SurfaceCasts (const msurface_t *surf)
{
	if (!surf->texinfo || !surf->plane)
		return 0;
	return !(surf->texinfo->flags & (SURF_SKY | SURF_WARP | SURF_TRANS33 | SURF_TRANS66))
		&& !(surf->flags & (SURF_HIDDEN | SURF_OVERLAY));
}

int RL_SurfaceFaces (const msurface_t *surf, const float *point)
{
	float	d;

	if (surf->texinfo->flags & SURF_ALPHA)
		return 1;
	d = DotProduct (point, surf->plane->normal) - surf->plane->dist;
	return (d < 0) == ((surf->flags & SURF_PLANEBACK) != 0);
}

// the surface's box from its vertices; 0 when it has none or an index of its is outside the map's arrays
static int RL_SurfaceBox (const model_t *world, const msurface_t *surf, float *mins, float *maxs)
{
	int		i, axis;

	if (surf->numedges < 1 || surf->firstedge < 0 || surf->firstedge > world->numsurfedges - surf->numedges)
		return 0;
	for (axis = 0; axis < 3; axis++)
	{
		mins[axis] = RL_BOX_EMPTY;
		maxs[axis] = -RL_BOX_EMPTY;
	}
	for (i = 0; i < surf->numedges; i++)
	{
		int			edge = world->surfedges[surf->firstedge + i];
		int			vertex;
		const float	*v;

		if (edge < -(world->numedges - 1) || edge > world->numedges - 1)
			return 0;
		vertex = edge >= 0 ? world->edges[edge].v[0] : world->edges[-edge].v[1];
		if (vertex < 0 || vertex >= world->numvertexes)
			return 0;
		v = world->vertexes[vertex].position;
		for (axis = 0; axis < 3; axis++)
		{
			if (v[axis] < mins[axis])
				mins[axis] = v[axis];
			if (v[axis] > maxs[axis])
				maxs[axis] = v[axis];
		}
	}
	return 1;
}

// 1 when the surface lies inside the map's own array and can be in a shadow cell
static int RL_SurfaceInCell (const rlwalk_t *walk, const msurface_t *surf)
{
	float	mins[3], maxs[3];

	if (surf < walk->world->surfaces || surf >= walk->world->surfaces + walk->world->numsurfaces
		|| !RL_SurfaceCasts (surf) || !RL_SurfaceFaces (surf, walk->light->origin))
		return 0;
	return RL_SurfaceBox (walk->world, surf, mins, maxs) && !RL_BoxOutside (walk->planes, mins, maxs);
}

// adds the leaf's surfaces that the cell draws; 0 when the scratch cannot grow
static int RL_LeafSurfaces (rlwalk_t *walk, const mleaf_t *leaf)
{
	rlscratch_t		*scratch = walk->scratch;
	int				i;

	if (!leaf->firstmarksurface)
		return 1;
	for (i = 0; i < leaf->nummarksurfaces; i++)
	{
		const msurface_t	*surf = leaf->firstmarksurface[i];

		if (!RL_SurfaceInCell (walk, surf))
			continue;
		if (walk->num_surfaces == INT_MAX
			|| !RL_Grow (&scratch->surfaces, &scratch->surfaces_room, walk->num_surfaces + 1, sizeof (*scratch->surfaces)))
			return 0;
		scratch->surfaces[walk->num_surfaces++] = (msurface_t *)surf;
	}
	return 1;
}

static int RL_ComparePointers (const void *a, const void *b)
{
	const msurface_t	*x = *(msurface_t *const *)a, *y = *(msurface_t *const *)b;

	return x < y ? -1 : x > y;
}

// Puts the slice first .. walk->num_surfaces in the map's order, each surface once.
static void RL_SortSurfaces (rlwalk_t *walk, int first)
{
	msurface_t	**list = walk->scratch->surfaces;
	int			i, kept = first;

	qsort (list + first, (size_t)(walk->num_surfaces - first), sizeof (*list), RL_ComparePointers);
	for (i = first; i < walk->num_surfaces; i++)
		if (kept == first || list[i] != list[kept - 1])
			list[kept++] = list[i];
	walk->num_surfaces = kept;
}

// Walks the nodes and leaves that the cell's frustum and its light's box touch, on the map's walk stack. A node deeper
// than the map's measured depth is skipped. 0 when the scratch cannot grow.
static int RL_WalkSurfaces (rlwalk_t *walk)
{
	const model_t	*world = walk->world;
	mwalk_t			*stack = world->walk;
	mnode_t			*node = world->nodes;
	int				top = 0;

	if (!node || !stack || world->numnodes < 1)
		return 1;
	for (;;)
	{
		if (RL_NodeTouches (walk, node->minmaxs))
		{
			if (node->contents != -1)
			{
				if (!RL_LeafSurfaces (walk, (const mleaf_t *)node))
					return 0;
			}
			else if (top <= world->nodedepth && node->children[0] && node->children[1])
			{
				stack[top++].node = node->children[1];
				node = node->children[0];
				continue;
			}
		}
		if (!top)
			return 1;
		node = stack[--top].node;
	}
}

// the entities that cast into the cell: their box meets its frustum, and none is the light's holder
static int RL_CellEntities (const rlprepare_t *in, rlwalk_t *walk, rlcell_t *cell)
{
	rlscratch_t		*scratch = walk->scratch;
	int				e;

	cell->first_entity = walk->num_entities;
	for (e = 0; e < in->num_entities; e++)
	{
		const rlbox_t	*box = &in->boxes[e];

		if (!box->casts || RL_BoxOutside (walk->planes, box->mins, box->maxs))
			continue;
		if (walk->light->holder && in->keys && e < in->num_keys && in->keys[e] == walk->light->holder)
			continue;
		if (walk->num_entities == INT_MAX
			|| !RL_Grow (&scratch->entities, &scratch->entities_room, walk->num_entities + 1, sizeof (*scratch->entities)))
			return 0;
		scratch->entities[walk->num_entities++] = e;
	}
	cell->num_entities = walk->num_entities - cell->first_entity;
	return 1;
}

// Fills the slices of surfaces and entities of every cell.
static int RL_FillCells (const rlprepare_t *in, rlframe_t *out, rlscratch_t *scratch)
{
	rlwalk_t	walk;
	int			c, i;

	memset (&walk, 0, sizeof (walk));
	walk.world = in->world;
	walk.scratch = scratch;
	for (c = 0; c < out->num_cells; c++)
	{
		rlcell_t	*cell = &scratch->cells[c];

		walk.light = &scratch->lights[cell->light];
		RL_FrustumPlanes (cell, walk.planes);
		for (i = 0; i < 3; i++)
		{
			walk.mins[i] = walk.light->origin[i] - walk.light->range;
			walk.maxs[i] = walk.light->origin[i] + walk.light->range;
		}
		cell->first_surface = walk.num_surfaces;
		if (in->world && !RL_WalkSurfaces (&walk))
			return 0;
		RL_SortSurfaces (&walk, cell->first_surface);
		cell->num_surfaces = walk.num_surfaces - cell->first_surface;
		if (!RL_CellEntities (in, &walk, cell))
			return 0;
	}
	out->surfaces = scratch->surfaces;
	out->entities = scratch->entities;
	return 1;
}

// the lights, passes, blocks and cells of the frame; 0 when an array cannot grow
static int RL_PrepareLights (const rlprepare_t *in, rlframe_t *out, rlscratch_t *scratch)
{
	if (!RL_KeepLights (in, out, scratch))
		return 0;
	if (out->num_lights == 0)
		return 1;
	if (!RL_BuildPasses (out, scratch))
		return 0;
	RL_BuildBlocks (out, scratch);
	if (!RL_BuildCells (out, scratch))
		return 0;
	RL_PlaceCells (in, out, scratch);
	return RL_FillCells (in, out, scratch);
}

int RL_Prepare (const rlprepare_t *in, rlframe_t *out, rlscratch_t *scratch)
{
	memset (out, 0, sizeof (*out));
	out->settings = in->settings;
	if (!in->settings.lights || in->num_lights < 1 || !in->lights)
		return 1;
	if (RL_PrepareLights (in, out, scratch))
		return 1;
	memset (out, 0, sizeof (*out));
	return 0;
}
