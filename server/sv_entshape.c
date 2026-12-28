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
// sv_entshape.c: an entity's own collision shape for game modules, the extension KP_DRAFT_ENTITY_SHAPE_1
// (game/kp_entity_shape.h, whose comments are its rules).
//
// The table checks what the library passes in the header's order and hands checked values to the world (sv_world:
// SV_SetEntityShape, SV_EntitiesTouch, SV_SweepEntity), which keeps each entity's shape and collides with it. The
// library's entities are read through ge->edicts, as the collision extension reads them. Nothing here calls the error
// routine: every failure is a status.

#include "server.h"
#include "../game/kp_entity_shape.h"

_Static_assert (KP_ENTITY_SHAPE_MAX == CM_ENTSHAPE_MAX, "the table's bound is the collision code's");

#define	ES_STEP		0.125f		// lengths are kept to this, and a box or a ball is at least this thick

// the entity the library may name: from 1 to its num_edicts - 1, below MAX_EDICTS, in use; NULL otherwise, and while
// no game is running
static edict_t *ES_Entity (int32_t entity)
{
	edict_t	*ent;

	if (!SV_GameLoaded () || !ge->edicts || entity < 1 || entity >= ge->num_edicts || entity >= MAX_EDICTS)
		return NULL;
	ent = EDICT_NUM (entity);
	return ent->inuse ? ent : NULL;
}

// count lengths of in, each checked to be finite and within KP_ENTITY_SHAPE_MAX of 0, then rounded to the nearest
// 1/8 of a unit, halves away from zero, into out; false when one fails, with out partly written
static qboolean ES_Lengths (const float *in, int count, float *out)
{
	int		i;

	for (i = 0; i < count; i++)
	{
		if (!isfinite (in[i]) || fabsf (in[i]) > KP_ENTITY_SHAPE_MAX)
			return false;
		out[i] = roundf (in[i] * 8) / 8;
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

static int32_t KP_EXT_CALL ES_SetBox (int32_t entity, const float *mins, const float *maxs)
{
	edict_t			*ent = ES_Entity (entity);
	cmentshape_t	shape;
	int				i;

	if (!ent)
		return KP_ENTITY_SHAPE_BAD_ENTITY;
	if (!mins || !maxs || !ES_Lengths (mins, 3, shape.mins) || !ES_Lengths (maxs, 3, shape.maxs))
		return KP_ENTITY_SHAPE_BAD_VALUE;
	for (i = 0; i < 3; i++)
		if (shape.maxs[i] - shape.mins[i] < ES_STEP)
			return KP_ENTITY_SHAPE_BAD_VALUE;
	shape.kind = CM_ENTSHAPE_BOX;
	ES_Put (ent, entity, &shape);
	return KP_ENTITY_SHAPE_OK;
}

static int32_t KP_EXT_CALL ES_SetBall (int32_t entity, const float *centre, float radius)
{
	edict_t			*ent = ES_Entity (entity);
	cmentshape_t	shape;
	vec3_t			c;
	float			r;
	int				i;

	if (!ent)
		return KP_ENTITY_SHAPE_BAD_ENTITY;
	if (!centre || !ES_Lengths (centre, 3, c) || !ES_Lengths (&radius, 1, &r) || r < ES_STEP)
		return KP_ENTITY_SHAPE_BAD_VALUE;
	for (i = 0; i < 3; i++)
	{
		shape.mins[i] = c[i] - r;
		shape.maxs[i] = c[i] + r;
		if (shape.mins[i] < -KP_ENTITY_SHAPE_MAX || shape.maxs[i] > KP_ENTITY_SHAPE_MAX)
			return KP_ENTITY_SHAPE_BAD_VALUE;
	}
	shape.kind = CM_ENTSHAPE_BALL;
	ES_Put (ent, entity, &shape);
	return KP_ENTITY_SHAPE_OK;
}

static int32_t KP_EXT_CALL ES_Clear (int32_t entity)
{
	static const cmentshape_t	none = { .kind = CM_ENTSHAPE_NONE };
	edict_t						*ent = ES_Entity (entity);

	if (!ent)
		return KP_ENTITY_SHAPE_BAD_ENTITY;
	ES_Put (ent, entity, &none);
	return KP_ENTITY_SHAPE_OK;
}

static int32_t KP_EXT_CALL ES_Touching (int32_t entity, int32_t other, int32_t *touching)
{
	edict_t	*ent = ES_Entity (entity), *oth = ES_Entity (other);

	if (touching)
		*touching = 0;
	if (!ent || !oth || other == entity)
		return KP_ENTITY_SHAPE_BAD_ENTITY;
	if (!touching)
		return KP_ENTITY_SHAPE_BAD_VALUE;
	if (ent->solid == SOLID_BSP)
		return KP_ENTITY_SHAPE_BAD_SOLID;
	*touching = SV_EntitiesTouch (ent, oth) ? 1 : 0;
	return KP_ENTITY_SHAPE_OK;
}

// out a clear trace that ended at end: nothing hit, entity -1
static void ES_ClearTrace (kp_trace_draft1_t *out, const vec3_t end)
{
	memset (out, 0, sizeof(*out));
	out->fraction = 1;
	VectorCopy (end, out->endpos);
	out->entity = -1;
}

static int32_t KP_EXT_CALL ES_Sweep (int32_t entity, const float *end, int32_t contentmask, kp_trace_draft1_t *out)
{
	edict_t		*ent = ES_Entity (entity);
	trace_t		trace;
	vec3_t		e;
	qboolean	end_ok = end && isfinite (end[0]) && isfinite (end[1]) && isfinite (end[2]);

	VectorCopy ((end_ok ? end : vec3_origin), e);
	if (out)
		ES_ClearTrace (out, e);
	if (!ent)
		return KP_ENTITY_SHAPE_BAD_ENTITY;
	if (!out || !end_ok)
		return KP_ENTITY_SHAPE_BAD_VALUE;
	if (ent->solid == SOLID_BSP)
		return KP_ENTITY_SHAPE_BAD_SOLID;
	trace = SV_SweepEntity (ent, e, contentmask);
	SV_CollisionResult (out, &trace, ent->s.origin, trace.ent ? (int)NUM_FOR_EDICT (trace.ent) : 0);
	return KP_ENTITY_SHAPE_OK;
}

static const kp_entity_shape_draft1_t	es_table = { ES_SetBox, ES_SetBall, ES_Clear, ES_Touching, ES_Sweep };

/*
===============
SV_EntityShapeRegister
===============
*/
void SV_EntityShapeRegister (void)
{
	SV_RegisterExtension (KP_ENTITY_SHAPE_DRAFT1, &es_table);
}

qboolean SV_EntityShapeUsed (void)
{
	return SV_ExtensionRequested (KP_ENTITY_SHAPE_DRAFT1);
}
