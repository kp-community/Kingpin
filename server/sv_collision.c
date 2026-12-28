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
// sv_collision.c: a sweep against one entity for game modules, the extension KP_DRAFT_COLLISION_1 (game/kp_collision.h).
//
// TraceEntity clips a box against one entity, named by its number, as SV_ClipMoveToEntities clips gi.trace against an
// entity, with trigger volumes too and nothing left out; an entity with its own shape (game/kp_entity_shape.h) is that
// shape. The arguments are checked before the entity or the map is read, and a SOLID_BSP entity with no inline model is
// skipped (SV_TouchHullForEntity), so nothing here ends in a long jump out of the module's call. Called on the main
// thread only.

#include "server.h"
#include "../game/kp_collision.h"

// a clear trace: nothing hit, the sweep ended at end
static void SV_ClearTrace (kp_trace_draft1_t *out, const vec3_t end)
{
	memset (out, 0, sizeof(*out));
	out->fraction = 1;
	VectorCopy (end, out->endpos);
	out->entity = -1;
}

static qboolean SV_FiniteVector (const float *v)
{
	return isfinite (v[0]) && isfinite (v[1]) && isfinite (v[2]);
}

// the box of a sweep in mn and mx (NULL is zeros); false when an element is not finite or mins is above maxs
static qboolean SV_SweepBox (const float *mins, const float *maxs, vec3_t mn, vec3_t mx)
{
	int		i;

	VectorCopy ((mins ? mins : vec3_origin), mn);
	VectorCopy ((maxs ? maxs : vec3_origin), mx);
	if (!SV_FiniteVector (mn) || !SV_FiniteVector (mx))
		return false;
	for (i = 0; i < 3; i++)
		if (mn[i] > mx[i])
			return false;
	return true;
}

/*
===============
SV_CollisionShape

What a sweep meets in an entity that can be hit: the clip tree SV_TouchHullForEntity gives (a trigger volume's inline
model when its model index names one, else its box; a SOLID_BSP or SOLID_BBOX entity's gi.trace hull) and the angles
it is turned by (only a SOLID_BSP entity's), and the entity's own shape when it has one (SV_EntityShape; NULL
otherwise), which then takes the tree's place. False when the entity cannot be hit now.
===============
*/
static qboolean SV_CollisionShape (edict_t *ent, int *headnode, float **angles, const cmentshape_t **shape)
{
	*angles = vec3_origin;
	*shape = NULL;
	if (!ent->inuse || !ent->area.prev)		// free, or not linked
		return false;
	if (ent->solid != SOLID_TRIGGER && ent->solid != SOLID_BBOX && ent->solid != SOLID_BSP)
		return false;
	if (!SV_TouchHullForEntity (ent, headnode))
		return false;
	if (ent->solid == SOLID_BSP)
		*angles = ent->s.angles;
	*shape = SV_EntityShape (ent);
	return true;
}

// a sweep of TraceEntity: the box mins..maxs from start to end, stopped by contentmask
typedef struct
{
	vec3_t	start, end, mins, maxs;
	int		contentmask;
} svsweep_t;

/*
===============
SV_CollisionSweep

The sweep against ent as SV_CollisionShape gives it: its own shape, turned by its angles, met by the box upright;
else the clip tree. False when the entity cannot be hit now.
===============
*/
static qboolean SV_CollisionSweep (edict_t *ent, svsweep_t *sw, trace_t *trace)
{
	const cmentshape_t	*shape;
	cmobox_t			box;
	cmshape_t			mover;
	float				*angles;
	int					headnode;

	if (!SV_CollisionShape (ent, &headnode, &angles, &shape))
		return false;
	if (!shape)
	{
		*trace = CM_TransformedBoxTrace (sw->start, sw->end, sw->mins, sw->maxs, headnode, sw->contentmask,
			ent->s.origin, angles);
		return true;
	}
	CMO_Upright (&box, sw->mins, sw->maxs);
	mover.box = &box;
	mover.radius = 0;
	*trace = CM_EntityShapeTrace (sw->start, sw->end, &mover, shape, ent->s.origin, ent->s.angles, sw->contentmask);
	return true;
}

/*
===============
SV_CollisionResult

The result made of the clip's trace, which is in the world frame already; a sweep that was inside the entity throughout
stops at its start.
===============
*/
void SV_CollisionResult (kp_trace_draft1_t *out, const trace_t *trace, const vec3_t start, int entity)
{
	if (trace->allsolid)
	{
		out->allsolid = 1;
		out->startsolid = 1;
		out->fraction = 0;
		VectorCopy (start, out->endpos);
		out->entity = entity;
		return;
	}

	out->startsolid = trace->startsolid ? 1 : 0;
	out->fraction = trace->fraction;
	VectorCopy (trace->endpos, out->endpos);
	if (trace->fraction < 1)
	{
		VectorCopy (trace->plane.normal, out->plane_normal);
		out->contents = trace->contents;
		if (trace->surface)
		{
			memcpy (out->surface_name, trace->surface->name, strnlen (trace->surface->name, sizeof(out->surface_name) - 1));
			out->surface_flags = trace->surface->flags;
			out->surface_value = trace->surface->value;
		}
	}
	if (trace->fraction < 1 || trace->startsolid)
		out->entity = entity;
}

/*
===============
SV_TraceEntity

TraceEntity: the checks, then the sweep and its result. The arguments are copied before out is written, so out may be
one of them (a sweep that goes on from the last one's endpos).
===============
*/
static int32_t KP_EXT_CALL SV_TraceEntity (const float *start, const float *mins, const float *maxs, const float *end,
	int32_t entity, int32_t contentmask, kp_trace_draft1_t *out)
{
	svsweep_t	sw;
	edict_t		*ent;
	trace_t		trace;
	qboolean	box;

	if (!out)
		return KP_COLLISION_INVALID;
	VectorCopy ((start ? start : vec3_origin), sw.start);
	VectorCopy ((end && SV_FiniteVector (end) ? end : vec3_origin), sw.end);
	box = SV_SweepBox (mins, maxs, sw.mins, sw.maxs);
	sw.contentmask = contentmask;
	SV_ClearTrace (out, sw.end);
	if (!start || !end || !SV_FiniteVector (sw.start) || !SV_FiniteVector (end) || !box)
		return KP_COLLISION_INVALID;
	if (!SV_GameLoaded () || entity < 0 || entity >= ge->num_edicts)
		return KP_COLLISION_INVALID;
	if (!entity)
		return KP_COLLISION_SKIPPED;		// the world
	ent = EDICT_NUM (entity);
	if (!SV_CollisionSweep (ent, &sw, &trace))
		return KP_COLLISION_SKIPPED;
	SV_CollisionResult (out, &trace, sw.start, entity);
	return KP_COLLISION_TRACED;
}

static const kp_collision_draft1_t	collision_table = { SV_TraceEntity };

void SV_CollisionRegister (void)
{
	SV_RegisterExtension (KP_COLLISION_DRAFT1, &collision_table);
}
