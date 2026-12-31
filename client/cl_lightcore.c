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
#include <stdio.h>
#include <string.h>
#include "cl_lightcore.h"

#define	CL_LIGHT_LIFT		24.0f		// the renderer lifts a model by this many units for each unit of its scale value
#define	CL_LIGHT_SHORT		1e-4f		// a turn to a direction shorter than this is no turn
#define	CL_TARGET_BATCH		32			// the targets one pass over a map's blocks looks for

/*
==============================================================================

PLACING A LIGHT

==============================================================================
*/

// the axes a model with these angles is drawn along: the roll is the other way to a view's
static void CL_LightModelAxes (const vec3_t angles, vec3_t axes[3])
{
	vec3_t	turn, right;

	VectorSet (turn, angles[PITCH], angles[YAW], -angles[ROLL]);
	AngleVectors (turn, axes[0], right, axes[2]);
	VectorNegate (right, axes[1]);
}

// the axes of a view with these angles
static void CL_LightViewAxes (const float *angles, vec3_t axes[3])
{
	vec3_t	turn, right;

	VectorCopy (angles, turn);
	AngleVectors (turn, axes[0], right, axes[2]);
	VectorNegate (right, axes[1]);
}

// base plus k times v given along axes, into out
static void CL_LightAlong (const vec3_t base, vec3_t axes[3], const vec3_t v, float k, vec3_t out)
{
	int		i;

	for (i = 0; i < 3; i++)
		out[i] = base[i] + k * (v[0] * axes[0][i] + v[1] * axes[1][i] + v[2] * axes[2][i]);
}

static void CL_LightCross (const vec3_t a, const vec3_t b, vec3_t out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

// the frame a light hangs from: the view's on the client whose view it is when the light has a view_offset, else the
// frame attach names, its offset grown with the entity's scale as its model is (the renderer's lift included). The
// light's origin and its frame's axes and origin (anchor): false for an attach no light on an entity has
static qboolean CL_LightFrame (const kplight_t *light, const cllightframe_t *frame, vec3_t origin, vec3_t axes[3],
	vec3_t anchor)
{
	vec3_t	offset, angles;

	if ((light->flags & KL_VIEW) && frame->view)
	{
		VectorCopy (frame->view, anchor);
		CL_LightViewAxes (frame->view + 3, axes);
		VectorSet (offset, light->view_offset[0], frame->left_handed ? -light->view_offset[1] : light->view_offset[1],
			light->view_offset[2]);
		CL_LightAlong (anchor, axes, offset, 1, origin);
		return true;
	}
	VectorCopy (frame->origin, anchor);
	VectorCopy (frame->angles, angles);
	if (light->attach == KL_ATTACH_DIRECTION && frame->direction)
		VectorSet (angles, frame->direction[PITCH], frame->direction[YAW], 0);
	else if (light->attach == KL_ATTACH_PART && light->part <= KL_MAX_PART)
	{
		VectorCopy (frame->part_origin[light->part], anchor);
		VectorCopy (frame->part_angles[light->part], angles);
	}
	else if (light->attach != KL_ATTACH_ENTITY && light->attach != KL_ATTACH_DIRECTION)
		return false;
	CL_LightModelAxes (angles, axes);
	VectorSet (offset, light->offset[0], light->offset[1], light->offset[2] + CL_LIGHT_LIFT * frame->scale);
	CL_LightAlong (anchor, axes, offset, 1 + frame->scale, origin);
	return true;
}

// turns axes by the least turn that lays forward along to (a unit vector): up is turned the same way
static void CL_LightTurnTo (vec3_t axes[3], const vec3_t to)
{
	vec3_t	turn, across, up;
	float	c = DotProduct (axes[0], to);
	int		i;

	if (c <= -1 + CL_LIGHT_SHORT)
		VectorCopy (axes[2], up);		// the other way: half a turn about up
	else
	{
		CL_LightCross (axes[0], to, turn);
		CL_LightCross (turn, axes[2], across);
		for (i = 0; i < 3; i++)
			up[i] = axes[2][i] * c + across[i] + turn[i] * DotProduct (turn, axes[2]) / (1 + c);
	}
	VectorMA (up, -DotProduct (to, up), (float *)to, up);
	VectorNormalize (up);
	VectorCopy (to, axes[0]);
	VectorCopy (up, axes[2]);
	CL_LightCross (axes[2], axes[0], axes[1]);
}

// the line a converging light aims along: the view's, else from the entity's origin along its direction
static void CL_LightAimLine (const cllightframe_t *frame, vec3_t start, vec3_t forward)
{
	vec3_t	angles;

	if (frame->view)
	{
		VectorCopy (frame->view, start);
		VectorCopy ((frame->view + 3), angles);
	}
	else
	{
		VectorCopy (frame->origin, start);
		VectorSet (angles, frame->direction[PITCH], frame->direction[YAW], 0);
	}
	AngleVectors (angles, forward, NULL, NULL);
}

// turns the light at origin to its aim; without a direction, and in the view's frame for aim direction, it keeps its
// frame's forward axis
static void CL_LightAim (const kplight_t *light, const cllightframe_t *frame, qboolean in_view, const vec3_t origin,
	vec3_t axes[3])
{
	vec3_t	start, forward, to;
	float	distance;

	if (light->aim == KL_AIM_ATTACH || !frame->direction || (light->aim == KL_AIM_DIRECTION && in_view))
		return;
	if (light->aim == KL_AIM_DIRECTION)
	{
		VectorSet (to, frame->direction[PITCH], frame->direction[YAW], 0);
		AngleVectors (to, forward, NULL, NULL);
		CL_LightTurnTo (axes, forward);
		return;
	}
	CL_LightAimLine (frame, start, forward);
	distance = frame->converge_distance;
	if (!(distance >= light->converge[0]))		// a distance that is not a number too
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

	if (VectorCompare ((float *)angles, none))
		return;
	CL_LightModelAxes (angles, local);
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

// the light at origin along axes into out, its colour times style and held within the renderer's range, its flare's
// offset grown by k: 1, or 0 for a dark light or a number that is not finite
static int CL_LightOut (const kplight_t *light, const vec3_t origin, vec3_t axes[3], float k, const float *style,
	rlight_t *out)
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
	CL_LightAlong (origin, axes, light->flare_offset, light->flare > 0 ? k : 0, out->flare_origin);
	if (!out->color[0] && !out->color[1] && !out->color[2])
		return 0;
	return CL_LightFinite (out->origin, 3) && CL_LightFinite (out->forward, 3) && CL_LightFinite (out->up, 3)
		&& CL_LightFinite (out->flare_origin, 3);
}

int CL_LightResolve (const kplight_t *light, const cllightframe_t *frame, const float *style, rlight_t *out,
	vec3_t anchor)
{
	vec3_t		origin, axes[3], from;
	qboolean	in_view = (light->flags & KL_VIEW) && frame->view;

	if (!CL_LightFrame (light, frame, origin, axes, from))
		return 0;
	CL_LightAim (light, frame, in_view, origin, axes);
	CL_LightTurn (axes, light->angles);
	if (anchor)
		VectorCopy (from, anchor);
	return CL_LightOut (light, origin, axes, in_view ? 1 : 1 + frame->scale, style, out);
}

int CL_LightResolveWorld (const kplight_t *light, const float *style, rlight_t *out)
{
	vec3_t	axes[3];

	if (light->attach != KL_ATTACH_WORLD)
		return 0;
	CL_LightModelAxes (light->angles, axes);
	return CL_LightOut (light, light->offset, axes, 1, style, out);
}

/*
==============================================================================

A MAP'S LIGHTS

==============================================================================
*/

// a pass over a map's blocks: the lights read (into out when it is not NULL, while there is room) and the block reached
typedef struct
{
	kplight_t	*out;
	int			max, count;
	int			block;
	void		(*refused) (int block, const char *key);
} clmapread_t;

// the targets of a batch of the map's lights: the lights from first whose block names a target, by their place in out,
// each target's name and, once a block of that targetname is found, its origin
typedef struct
{
	int			first, next;	// the lights this batch looks at begin at first; the next batch's at next (0: none)
	int			lights;			// the kp_light blocks taken so far in this pass
	int			count;
	int			light[CL_TARGET_BATCH];
	char		name[CL_TARGET_BATCH][MAX_TOKEN_CHARS];
	qboolean	found[CL_TARGET_BATCH];
	vec3_t		origin[CL_TARGET_BATCH];
} cltargets_t;

// the value of key in a block, or NULL; the first wins
static const char *CL_BlockValue (const char *const (*pairs)[2], int count, const char *key)
{
	int		i;

	for (i = 0; i < count; i++)
		if (!strcmp (pairs[i][0], key))
			return pairs[i][1];
	return NULL;
}

// whether a block is a kp_light the rule takes, into light; on a refusal *bad is the key (NULL: the block itself)
static qboolean CL_MapLightTaken (const char *const (*pairs)[2], int count, kplight_t *light, const char **bad)
{
	*bad = NULL;
	return KL_FromPairs (pairs, count, true, light, bad) && KL_Valid (light, true, bad);
}

static qboolean CL_IsMapLight (const char *const (*pairs)[2], int count)
{
	const char	*classname = CL_BlockValue (pairs, count, "classname");

	return classname && !strcmp (classname, "kp_light");
}

// KL_ParseBlocks' call for each block: a kp_light the rule takes is counted and kept; one it refuses, and a block of
// too many pairs, are named to refused
static int CL_MapLightBlock (const char *const (*pairs)[2], int count, void *user)
{
	clmapread_t	*read = user;
	int			block = read->block++;
	kplight_t	light;
	const char	*bad = NULL;

	if (count >= 0 && !CL_IsMapLight (pairs, count))
		return 0;
	if (count < 0 || !CL_MapLightTaken (pairs, count, &light, &bad))
	{
		if (read->refused)
			read->refused (block, bad);
		return 0;
	}
	if (read->out && read->count < read->max)
		read->out[read->count] = light;
	read->count++;
	return 0;
}

// KL_ParseBlocks' call that gathers a batch of targets: each light the rule takes from the batch's first on whose
// block names a target, while the batch has room; where the next batch begins when it has not
static int CL_TargetGather (const char *const (*pairs)[2], int count, void *user)
{
	cltargets_t	*batch = user;
	const char	*target, *bad;
	kplight_t	light;
	int			index;

	if (count < 0 || !CL_IsMapLight (pairs, count) || !CL_MapLightTaken (pairs, count, &light, &bad))
		return 0;
	index = batch->lights++;
	target = CL_BlockValue (pairs, count, "target");
	if (index < batch->first || !target || batch->next)
		return 0;
	if (batch->count == CL_TARGET_BATCH)
	{
		batch->next = index;
		return 0;
	}
	batch->light[batch->count] = index;
	snprintf (batch->name[batch->count], sizeof(batch->name[0]), "%s", target);	// a token: it fits
	batch->found[batch->count] = false;
	batch->count++;
	return 0;
}

// KL_ParseBlocks' call that finds the batch's targets: the first block of each targetname whose origin reads (none:
// the map's origin)
static int CL_TargetFind (const char *const (*pairs)[2], int count, void *user)
{
	cltargets_t	*batch = user;
	const char	*name = count < 0 ? NULL : CL_BlockValue (pairs, count, "targetname");
	const char	*origin[1][2] = {{"origin", NULL}};
	kplight_t	at;
	int			i;

	if (!name)
		return 0;
	origin[0][1] = CL_BlockValue (pairs, count, "origin");
	if (!KL_FromPairs ((const char *const (*)[2])origin, origin[0][1] ? 1 : 0, true, &at, NULL))
		return 0;
	for (i = 0; i < batch->count; i++)
	{
		if (batch->found[i] || strcmp (batch->name[i], name))
			continue;
		batch->found[i] = true;
		VectorCopy (at.offset, batch->origin[i]);
	}
	return 0;
}

// each of the lights that names a target is turned to the target's origin, a batch of targets at a time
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
