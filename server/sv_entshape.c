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
// sv_entshape.c: the shape calls of KP_DRAFT_ENTITY_1 (game/kp_entity.h, whose comments are their rules). Each call
// checks its entity with SV_LibraryEntity (sv_ext.c), then its values in the header's order, and hands what passes to
// the shape store (sv_shapes.c: SV_SetEntityShape) and the world (sv_world.c: SV_EntitiesTouch, SV_SweepEntity).
// Nothing is kept here.

#include "server.h"
#include "sv_entity.h"

_Static_assert (KP_ENTITY_SHAPE_MAX == CM_ENTSHAPE_MAX, "the table's bound is the collision code's");

// count lengths of in, each checked to be finite and within KP_ENTITY_SHAPE_MAX of 0, then rounded to the nearest
// 1/8 of a unit, halves away from zero, into out; false when one fails, with out partly written
static qboolean ES_Lengths (const float *in, int count, float *out)
{
	int		i;

	for (i = 0; i < count; i++)
	{
		if (!isfinite (in[i]) || fabsf (in[i]) > KP_ENTITY_SHAPE_MAX)
			return false;
		out[i] = roundf (in[i] / CM_ENTSHAPE_STEP) * CM_ENTSHAPE_STEP;
	}
	return true;
}

// the shape takes effect: the world keeps it, and a linked entity is linked again so its bounds follow
static void ES_Put (edict_t *ent, int32_t entity, const cmentshape_t *shape)
{
	SV_SetEntityShape (entity, shape);
	if (ent->area.prev)
		SV_LinkEdict (ent);
}

int32_t KP_EXT_CALL SV_ShapeSetBox (int32_t entity, const float *mins, const float *maxs)
{
	edict_t			*ent = SV_LibraryEntity (entity);
	cmentshape_t	shape = { 0 };
	int				i;

	if (!ent)
		return KP_ENTITY_BAD_ENTITY;
	if (!mins || !maxs || !ES_Lengths (mins, 3, shape.mins) || !ES_Lengths (maxs, 3, shape.maxs))
		return KP_ENTITY_BAD_VALUE;
	for (i = 0; i < 3; i++)
		if (shape.maxs[i] - shape.mins[i] < CM_ENTSHAPE_STEP)
			return KP_ENTITY_BAD_VALUE;
	shape.kind = CM_ENTSHAPE_BOX;
	ES_Put (ent, entity, &shape);
	return KP_ENTITY_OK;
}

// a ball is the capsule whose ends are one point
int32_t KP_EXT_CALL SV_ShapeSetBall (int32_t entity, const float *centre, float radius)
{
	return SV_ShapeSetCapsule (entity, centre, centre, radius);
}

// the capsule about the segment a..b; ends that meet once rounded make the ball about a, with a and b stored as zeros
int32_t KP_EXT_CALL SV_ShapeSetCapsule (int32_t entity, const float *a, const float *b, float radius)
{
	edict_t			*ent = SV_LibraryEntity (entity);
	cmentshape_t	shape = { 0 };
	vec3_t			end[2];
	float			r;
	int				i;

	if (!ent)
		return KP_ENTITY_BAD_ENTITY;
	if (!a || !b || !ES_Lengths (a, 3, end[0]) || !ES_Lengths (b, 3, end[1]) || !ES_Lengths (&radius, 1, &r)
		|| r < CM_ENTSHAPE_STEP)
		return KP_ENTITY_BAD_VALUE;
	for (i = 0; i < 3; i++)
	{
		shape.mins[i] = (end[0][i] < end[1][i] ? end[0][i] : end[1][i]) - r;
		shape.maxs[i] = (end[0][i] > end[1][i] ? end[0][i] : end[1][i]) + r;
		if (shape.mins[i] < -KP_ENTITY_SHAPE_MAX || shape.maxs[i] > KP_ENTITY_SHAPE_MAX)
			return KP_ENTITY_BAD_VALUE;
	}
	shape.kind = CM_ENTSHAPE_BALL;
	if (!VectorCompare (end[0], end[1]))
	{
		shape.kind = CM_ENTSHAPE_CAPSULE;
		VectorCopy (end[0], shape.a);
		VectorCopy (end[1], shape.b);
	}
	ES_Put (ent, entity, &shape);
	return KP_ENTITY_OK;
}

int32_t KP_EXT_CALL SV_ShapeClear (int32_t entity)
{
	static const cmentshape_t	none = { .kind = CM_ENTSHAPE_NONE };
	edict_t						*ent = SV_LibraryEntity (entity);

	if (!ent)
		return KP_ENTITY_BAD_ENTITY;
	ES_Put (ent, entity, &none);
	return KP_ENTITY_OK;
}

int32_t KP_EXT_CALL SV_ShapeTouching (int32_t entity, int32_t other, int32_t *touching)
{
	edict_t	*ent = SV_LibraryEntity (entity), *other_ent = SV_LibraryEntity (other);

	if (touching)
		*touching = 0;
	if (!ent || !other_ent || other == entity)
		return KP_ENTITY_BAD_ENTITY;
	if (!touching)
		return KP_ENTITY_BAD_VALUE;
	if (ent->solid == SOLID_BSP)
		return KP_ENTITY_BAD_SOLID;
	*touching = SV_EntitiesTouch (ent, other_ent) ? 1 : 0;
	return KP_ENTITY_OK;
}

int32_t KP_EXT_CALL SV_ShapeSweep (int32_t entity, const float *end, int32_t contentmask, kp_trace_draft1_t *out)
{
	edict_t		*ent = SV_LibraryEntity (entity);
	trace_t		trace;
	vec3_t		e;
	qboolean	end_ok = end && isfinite (end[0]) && isfinite (end[1]) && isfinite (end[2]);

	VectorCopy ((end_ok ? end : vec3_origin), e);
	if (out)
		SV_CollisionClear (out, e);
	if (!ent)
		return KP_ENTITY_BAD_ENTITY;
	if (!out || !end_ok)
		return KP_ENTITY_BAD_VALUE;
	if (ent->solid == SOLID_BSP)
		return KP_ENTITY_BAD_SOLID;
	trace = SV_SweepEntity (ent, e, contentmask);
	SV_CollisionResult (out, &trace, ent->s.origin, trace.ent ? (int)NUM_FOR_EDICT (trace.ent) : 0);
	return KP_ENTITY_OK;
}
