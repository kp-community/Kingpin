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
// cl_lightcore.c: a light placed in the world as the scene draws it, and a map's kp_light entities read into lights
// (cl_lightcore.h). Axes are forward, left and up, as a model's are (game/kp_entity.h).
#include <math.h>
#include <string.h>
#include "cl_lightcore.h"
#include "cl_dircore.h"
#include "../qcommon/cmobox.h"

#define	CL_LIGHT_SHORT		1e-4f			// a vector shorter than this has no direction
#define	CL_LIGHT_OPPOSITE	(-1 + 1e-4f)	// two unit vectors whose dot product is below this point opposite ways
#define	CL_TARGET_BATCH		32				// the targets one pass over a map's blocks looks for

// a light's bounds are the renderer's. They are whole numbers, compared as integers because a static assert needs an
// integer expression
#define SAME_WHOLE(a, b)	((int)(a) == (int)(b))
_Static_assert (SAME_WHOLE (KL_MAX_ORIGIN, RLIGHT_MAX_COORD), "a light's bounds are the renderer's");
_Static_assert (SAME_WHOLE (KL_MAX_RANGE, RLIGHT_MAX_RANGE), "a light's bounds are the renderer's");
_Static_assert (SAME_WHOLE (KL_MAX_CONE, RLIGHT_MAX_CONE), "a light's bounds are the renderer's");
_Static_assert (SAME_WHOLE (KL_MAX_BEAM, RLIGHT_MAX_BEAM), "a light's bounds are the renderer's");
_Static_assert (SAME_WHOLE (KL_MAX_FLARE, RLIGHT_MAX_FLARE), "a light's bounds are the renderer's");
_Static_assert (SAME_WHOLE (KL_MAX_FLARE_SIZE, RLIGHT_MAX_FLARE_SIZE), "a light's bounds are the renderer's");

/*
==============================================================================

PLACING A LIGHT

==============================================================================
*/

// the forward, left and up axes of a view with these angles
static void CL_LightViewAxes (const float *angles, vec3_t axes[3])
{
	vec3_t	turn, right;

	VectorCopy (angles, turn);
	AngleVectors (turn, axes[0], right, axes[2]);
	VectorNegate (right, axes[1]);
}

// out = base + k (v[0] forward + v[1] left + v[2] up), for the three axes given
static void CL_LightAlong (const vec3_t base, vec3_t axes[3], const vec3_t v, float k, vec3_t out)
{
	int		i;

	for (i = 0; i < 3; i++)
		out[i] = base[i] + k * (v[0] * axes[0][i] + v[1] * axes[1][i] + v[2] * axes[2][i]);
}

// where a light hangs: its origin, and the axes and origin (anchor) of the frame it hangs from. That frame is the view's
// when in_view (a light with a view_offset on the client whose view it is), else the one attach names; the offset grows
// with the entity's scale as a model does. False for attach world
static qboolean CL_LightFrame (const kplight_t *light, const cllightframe_t *frame, qboolean in_view, vec3_t origin,
	vec3_t axes[3], vec3_t anchor)
{
	vec3_t	offset, angles;

	if (in_view)
	{
		VectorCopy (frame->view_origin, anchor);
		CL_LightViewAxes (frame->view_angles, axes);
		VectorSet (offset, light->view_offset[0], frame->left_handed ? -light->view_offset[1] : light->view_offset[1],
			light->view_offset[2]);
		CL_LightAlong (anchor, axes, offset, 1, origin);
		return true;
	}
	VectorCopy (frame->origin, anchor);
	VectorCopy (frame->angles, angles);
	if (light->attach == KL_ATTACH_DIRECTION && frame->has_direction)
		VectorSet (angles, frame->direction[PITCH], frame->direction[YAW], 0);
	else if (light->attach == KL_ATTACH_PART && light->part <= KL_MAX_PART)
	{
		VectorCopy (frame->part_origin[light->part], anchor);
		VectorCopy (frame->part_angles[light->part], angles);
	}
	else if (light->attach != KL_ATTACH_ENTITY && light->attach != KL_ATTACH_DIRECTION)
		return false;
	CMO_EntityAxes (angles, axes);
	VectorSet (offset, light->offset[0], light->offset[1], light->offset[2] + CL_SCALE_LIFT * frame->scale);
	CL_LightAlong (anchor, axes, offset, 1 + frame->scale, origin);
	return true;
}

// turns axes the shortest way that points forward along to (unit length); left and up turn with it
static void CL_LightTurnTo (vec3_t axes[3], vec3_t to)
{
	vec3_t	turn, across, up;
	float	c = DotProduct (axes[0], to);
	int		i;

	if (c <= CL_LIGHT_OPPOSITE)
		VectorCopy (axes[2], up);		// to points the opposite way: half a turn about up
	else
	{
		CrossProduct (axes[0], to, turn);
		CrossProduct (turn, axes[2], across);
		for (i = 0; i < 3; i++)
			up[i] = axes[2][i] * c + across[i] + turn[i] * DotProduct (turn, axes[2]) / (1 + c);
	}
	VectorMA (up, -DotProduct (to, up), to, up);
	VectorNormalize (up);
	VectorCopy (to, axes[0]);
	VectorCopy (up, axes[2]);
	CrossProduct (axes[2], axes[0], axes[1]);
}

void CL_LightAimLine (const cllightframe_t *frame, vec3_t start, vec3_t forward)
{
	vec3_t	angles;

	if (frame->in_view)
	{
		VectorCopy (frame->view_origin, start);
		VectorCopy (frame->view_angles, angles);
	}
	else
	{
		VectorCopy (frame->origin, start);
		VectorSet (angles, frame->direction[PITCH], frame->direction[YAW], 0);
	}
	AngleVectors (angles, forward, NULL, NULL);
}

// turns the axes of the light at origin to its aim. They stay as the frame's for aim attach, for an entity with no
// direction, and for aim direction in the view's frame (in_view). distance: as CL_LightResolve's converge_distance
static void CL_LightAim (const kplight_t *light, const cllightframe_t *frame, qboolean in_view, float distance,
	const vec3_t origin, vec3_t axes[3])
{
	vec3_t	start, forward, to, angles;

	if (light->aim == KL_AIM_ATTACH || !frame->has_direction || (light->aim == KL_AIM_DIRECTION && in_view))
		return;
	if (light->aim == KL_AIM_DIRECTION)
	{
		VectorSet (angles, frame->direction[PITCH], frame->direction[YAW], 0);
		AngleVectors (angles, forward, NULL, NULL);
		CL_LightTurnTo (axes, forward);
		return;
	}
	CL_LightAimLine (frame, start, forward);
	if (!(distance >= light->converge[0]))		// also true of a distance that is not a number
		distance = light->converge[0];
	if (distance > light->converge[1])
		distance = light->converge[1];
	VectorMA (start, distance, forward, to);
	VectorSubtract (to, origin, to);
	if (VectorNormalize (to) > CL_LIGHT_SHORT)
		CL_LightTurnTo (axes, to);
}

// turns axes by angles, as a model's angles turn it
static void CL_LightTurn (vec3_t axes[3], const vec3_t angles)
{
	vec3_t	local[3], turned[3], none = {0, 0, 0};
	int		i;

	if (angles[0] == 0 && angles[1] == 0 && angles[2] == 0)
		return;
	CMO_EntityAxes (angles, local);
	for (i = 0; i < 3; i++)
		CL_LightAlong (none, axes, local[i], 1, turned[i]);
	memcpy (axes, turned, sizeof(turned));
}

static qboolean CL_LightFinite (const float *v, int n)
{
	int		i;

	for (i = 0; i < n; i++)
		if (!isfinite (v[i]))
			return false;
	return true;
}

// fills out with the light at origin along axes: its colour times style, held to the renderer's most, and its flare at
// flare_offset times growth. False for a dark light or a number that is not finite
static qboolean CL_LightOut (const kplight_t *light, const vec3_t origin, vec3_t axes[3], float growth,
	const float *style, rlight_t *out)
{
	float	c;
	int		i;

	memset (out, 0, sizeof(*out));
	out->kind = light->kind == KL_KIND_SPOT ? RLIGHT_SPOT : RLIGHT_POINT;
	out->flags = light->flags & KL_SHADOWS ? RLIGHT_SHADOWS : 0;
	VectorCopy (origin, out->origin);
	VectorCopy (axes[0], out->forward);
	VectorCopy (axes[2], out->up);
	for (i = 0; i < 3; i++)
	{
		c = light->color[i] * style[i];
		out->color[i] = c > 0 ? (c < RLIGHT_MAX_COLOR ? c : RLIGHT_MAX_COLOR) : 0;
	}
	out->range = light->range;
	out->cone = light->cone;
	out->cone_inner = light->cone_inner;
	out->nearclip = light->nearclip;
	out->beam = light->beam;
	out->flare = light->flare;
	out->flare_size = light->flare_size;
	CL_LightAlong (origin, axes, light->flare_offset, light->flare > 0 ? growth : 0, out->flare_origin);
	if (!out->color[0] && !out->color[1] && !out->color[2])
		return false;
	return CL_LightFinite (out->origin, 3) && CL_LightFinite (out->forward, 3) && CL_LightFinite (out->up, 3)
		&& CL_LightFinite (out->flare_origin, 3);
}

qboolean CL_LightResolve (const kplight_t *light, const cllightframe_t *frame, float converge_distance,
	const float *style, rlight_t *out, vec3_t anchor)
{
	vec3_t		origin, axes[3], from;
	qboolean	in_view = (light->flags & KL_VIEW) && frame->in_view;

	if (!CL_LightFrame (light, frame, in_view, origin, axes, from))
		return false;
	CL_LightAim (light, frame, in_view, converge_distance, origin, axes);
	CL_LightTurn (axes, light->angles);
	if (anchor)
		VectorCopy (from, anchor);
	return CL_LightOut (light, origin, axes, in_view ? 1 : 1 + frame->scale, style, out);
}

qboolean CL_LightResolveWorld (const kplight_t *light, const float *style, rlight_t *out)
{
	vec3_t	axes[3];

	if (light->attach != KL_ATTACH_WORLD)
		return false;
	CMO_EntityAxes (light->angles, axes);
	return CL_LightOut (light, light->offset, axes, 1, style, out);
}

/*
==============================================================================

A MAP'S LIGHTS

==============================================================================
*/

// one pass over a map's blocks: the lights taken so far (copied to out while it has room; NULL: only counted) and the
// number of the block being read
typedef struct
{
	kplight_t	*out;
	int			max, count;
	int			block;
	void		(*refused) (int block, const char *key);
} clmapread_t;

// one batch of targets: up to CL_TARGET_BATCH lights that name a target (each by its place in out), each one's target
// name, and the target's origin once a block with that targetname is found
typedef struct
{
	int			first, next;	// this batch starts at light first; the next starts at light next (0: there is no next)
	int			lights;			// the kp_light blocks taken so far in this pass
	int			count;			// the targets in this batch
	int			light[CL_TARGET_BATCH];
	char		name[CL_TARGET_BATCH][MAX_TOKEN_CHARS];
	qboolean	found[CL_TARGET_BATCH];
	vec3_t		origin[CL_TARGET_BATCH];
} cltargets_t;

// the value of key in a block, or NULL; the last wins, as in the game library's reader of a map's entities
static const char *CL_BlockValue (const char *const (*pairs)[2], int count, const char *key)
{
	int		i;

	for (i = count - 1; i >= 0; i--)
		if (!strcmp (pairs[i][0], key))
			return pairs[i][1];
	return NULL;
}

// reads a kp_light's block into light and checks it by the lights' rule: false with *bad the key that failed (NULL: the
// block itself)
static qboolean CL_ReadMapLight (const char *const (*pairs)[2], int count, kplight_t *light, const char **bad)
{
	*bad = NULL;
	return KL_FromPairs (pairs, count, true, light, bad) && KL_Valid (light, true, bad);
}

static qboolean CL_IsMapLight (const char *const (*pairs)[2], int count)
{
	const char	*classname = CL_BlockValue (pairs, count, "classname");

	return classname && !strcmp (classname, "kp_light");
}

// called by KL_ParseBlocks for each block: counts and keeps a valid kp_light, and reports a refused one, or any block
// of too many pairs, to refused
static void CL_MapLightBlock (const char *const (*pairs)[2], int count, void *user)
{
	clmapread_t	*read = user;
	int			block = read->block++;
	kplight_t	light;
	const char	*bad = NULL;

	if (count >= 0 && !CL_IsMapLight (pairs, count))
		return;
	if (count < 0 || !CL_ReadMapLight (pairs, count, &light, &bad))
	{
		if (read->refused)
			read->refused (block, bad);
		return;
	}
	if (read->out && read->count < read->max)
		read->out[read->count] = light;
	read->count++;
}

// called by KL_ParseBlocks for each block: adds to the batch each valid kp_light, from light first on, that names a
// target. When the batch is full it notes the light the next batch starts at
static void CL_TargetGather (const char *const (*pairs)[2], int count, void *user)
{
	cltargets_t	*batch = user;
	const char	*target, *bad;
	kplight_t	light;
	int			index;

	if (count < 0 || !CL_IsMapLight (pairs, count) || !CL_ReadMapLight (pairs, count, &light, &bad))
		return;
	index = batch->lights++;
	target = CL_BlockValue (pairs, count, "target");
	if (index < batch->first || !target || batch->next)
		return;
	if (batch->count == CL_TARGET_BATCH)
	{
		batch->next = index;
		return;
	}
	batch->light[batch->count] = index;
	strcpy (batch->name[batch->count], target);		// a token is shorter than MAX_TOKEN_CHARS, so it fits
	batch->found[batch->count] = false;
	batch->count++;
}

// called by KL_ParseBlocks for each block: gives the block's origin to each target of the batch that has this
// targetname and no origin yet. A block with no origin is at 0 0 0; one whose origin does not read is passed over
static void CL_TargetFind (const char *const (*pairs)[2], int count, void *user)
{
	cltargets_t	*batch = user;
	const char	*name = count < 0 ? NULL : CL_BlockValue (pairs, count, "targetname");
	const char	*origin[1][2] = {{"origin", NULL}};
	kplight_t	parsed;
	int			i;

	if (!name)
		return;
	origin[0][1] = CL_BlockValue (pairs, count, "origin");
	if (!KL_FromPairs ((const char *const (*)[2])origin, origin[0][1] ? 1 : 0, true, &parsed, NULL))
		return;
	for (i = 0; i < batch->count; i++)
	{
		if (batch->found[i] || strcmp (batch->name[i], name))
			continue;
		batch->found[i] = true;
		VectorCopy (parsed.offset, batch->origin[i]);
	}
}

// aims each light that names a target at its target's origin, CL_TARGET_BATCH lights at a time: two passes over the
// blocks for each batch
static void CL_MapLightTargets (const char *entities, kplight_t *lights, int count)
{
	cltargets_t	batch;
	vec3_t		to;
	int			i;

	batch.next = 0;
	do
	{
		batch.first = batch.next;
		batch.next = batch.lights = batch.count = 0;
		KL_ParseBlocks (entities, CL_TargetGather, &batch);
		if (!batch.count)
			return;
		KL_ParseBlocks (entities, CL_TargetFind, &batch);
		for (i = 0; i < batch.count; i++)
		{
			if (!batch.found[i] || batch.light[i] >= count)
				continue;
			VectorSubtract (batch.origin[i], lights[batch.light[i]].offset, to);
			if (!VectorCompare (to, vec3_origin))
				vectoangles (to, lights[batch.light[i]].angles);
		}
	} while (batch.next);
}

int CL_MapLightsParse (const char *entities, kplight_t *out, int max, void (*refused) (int block, const char *key))
{
	clmapread_t	read = {out, max, 0, 0, refused};

	if (!entities || KL_ParseBlocks (entities, CL_MapLightBlock, &read) < 0)
		return 0;
	if (!out)
		return read.count;
	read.count = read.count < max ? read.count : max;
	CL_MapLightTargets (entities, out, read.count);
	return read.count;
}
