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
// entity, with trigger volumes too and nothing left out. The arguments are checked before the entity or the map is read,
// and a SOLID_BSP entity with no inline model is skipped (SV_HullForEntity), so nothing here ends in a long jump out of
// the module's call. Called on the main thread only.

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

The clip tree of an entity that can be hit, and the angles it is turned by: a trigger volume is its inline model when
its model index names one, else its box, never turned; a SOLID_BSP or SOLID_BBOX entity is what SV_HullForEntity gives
gi.trace, and only a SOLID_BSP one is turned. False when the entity cannot be hit now.
===============
*/
static qboolean SV_CollisionShape (edict_t *ent, int *headnode, float **angles)
{
	cmodel_t	*model;

	*angles = vec3_origin;
	if (!ent->inuse || !ent->area.prev)		// free, or not linked
		return false;
	if (ent->solid == SOLID_TRIGGER)
	{
		model = SV_InlineModel (ent);
		*headnode = model ? model->headnode : CM_HeadnodeForBox (ent->mins, ent->maxs);
		return true;
	}
	if ((ent->solid != SOLID_BBOX && ent->solid != SOLID_BSP) || !SV_HullForEntity (ent, headnode))
		return false;
	if (ent->solid == SOLID_BSP)
		*angles = ent->s.angles;
	return true;
}

/*
===============
SV_ResultOfTrace

The result made of the clip's trace, which is in the world frame already; a sweep that was inside the entity throughout
stops at its start.
===============
*/
static void SV_ResultOfTrace (kp_trace_draft1_t *out, const trace_t *trace, const vec3_t start, int32_t entity)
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
	vec3_t		s, e, mn, mx;
	float		*angles;
	edict_t		*ent;
	trace_t		trace;
	int			headnode;
	qboolean	box;

	if (!out)
		return KP_COLLISION_INVALID;
	VectorCopy ((start ? start : vec3_origin), s);
	VectorCopy ((end && SV_FiniteVector (end) ? end : vec3_origin), e);
	box = SV_SweepBox (mins, maxs, mn, mx);
	SV_ClearTrace (out, e);
	if (!start || !end || !SV_FiniteVector (s) || !SV_FiniteVector (end) || !box)
		return KP_COLLISION_INVALID;
	if (!SV_GameLoaded () || entity < 0 || entity >= ge->num_edicts)
		return KP_COLLISION_INVALID;
	if (!entity)
		return KP_COLLISION_SKIPPED;		// the world
	ent = EDICT_NUM (entity);
	if (!SV_CollisionShape (ent, &headnode, &angles))
		return KP_COLLISION_SKIPPED;

	trace = CM_TransformedBoxTrace (s, e, mn, mx, headnode, contentmask, ent->s.origin, angles);
	SV_ResultOfTrace (out, &trace, s, entity);
	return KP_COLLISION_TRACED;
}

static const kp_collision_draft1_t	collision_table = { SV_TraceEntity };

void SV_CollisionRegister (void)
{
	SV_RegisterExtension (KP_COLLISION_DRAFT1, &collision_table);
}
