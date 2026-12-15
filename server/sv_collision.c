/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// sv_collision.c: the entity collision query extension for game modules (KP_DRAFT_COLLISION_1, game/kp_collision.h): TraceEntity sweeps a box
// through one entity, named by number, with the clip gi.trace applies to an entity (SV_ClipMoveToEntities) but for that one
// entity alone, trigger volumes included and no special case for dead bodies. Failures are return values and the clip
// is tested for what would end it in an error first: nothing here ends in a long jump out of a function the module calls.
// Called from the server's main thread only.

#include "server.h"
#include "../game/kp_collision.h"

static byte	warned[MAX_EDICTS];		// the entities a console line was printed for on this map

/*
===============
SV_CollisionNewMap

A map is being spawned: its entity numbers name new entities, so the lines about them may be printed again.
===============
*/
void SV_CollisionNewMap (void)
{
	memset (warned, 0, sizeof(warned));
}

// a clear trace: nothing hit, the sweep ended at end (zeros when there is no end)
static void SV_ClearTrace (kp_trace_v1_t *out, const float *end)
{
	memset (out, 0, sizeof(*out));
	out->fraction = 1;
	if (end)
		VectorCopy (end, out->endpos);
	out->entity = -1;
}

static qboolean SV_FiniteVector (const float *v)
{
	return isfinite (v[0]) && isfinite (v[1]) && isfinite (v[2]);
}

// the box of a sweep in mn and mx: NULL is zeros; false if an element is not finite or mins exceeds maxs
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
SV_ModelOfEntity

The inline model an entity's modelindex names, or NULL: a number inside the models' table that names a loaded inline
model (the other models have no clip tree).
===============
*/
static cmodel_t *SV_ModelOfEntity (const edict_t *ent)
{
	int		index = ent->s.modelindex;

	return index > 0 && index < MAX_MODELS ? sv.models[index] : NULL;
}

/*
===============
SV_EntityToSweep

The entity a valid number names if it can be hit, else NULL, and in model the inline model it
is clipped by (NULL for its box).
===============
*/
static edict_t *SV_EntityToSweep (int entity, cmodel_t **model)
{
	edict_t	*ent;

	*model = NULL;
	if (!entity)
		return NULL;
	ent = EDICT_NUM (entity);
	if (!ent->inuse || !ent->area.prev || (ent->solid != SOLID_BBOX && ent->solid != SOLID_BSP && ent->solid != SOLID_TRIGGER))
		return NULL;
	if (ent->solid != SOLID_BBOX)
		*model = SV_ModelOfEntity (ent);	// a SOLID_BBOX entity is its box, whatever its model index
	if (ent->solid == SOLID_BSP && !*model)
	{
		if (entity < MAX_EDICTS && !warned[entity])
		{
			warned[entity] = 1;
			Com_Printf ("KP_DRAFT_COLLISION_1: entity %i is SOLID_BSP and its model index %i names no inline model\n",
				entity, ent->s.modelindex);
		}
		return NULL;
	}
	return ent;
}

/*
===============
SV_ResultOfTrace

The result made of the clip's trace, which is in the world frame already; a sweep that was
inside the entity throughout stops at its start.
===============
*/
static void SV_ResultOfTrace (kp_trace_v1_t *out, const trace_t *trace, const vec3_t start, int32_t entity)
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
			memcpy (out->surface_name, trace->surface->name, strnlen (trace->surface->name, sizeof(out->surface_name) - 1));	// the rest stays 0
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

The checks, then the sweep and its result.
===============
*/
static int32_t KP_EXT_CALL SV_TraceEntity (const float *start, const float *mins, const float *maxs, const float *end,
	int32_t entity, int32_t contentmask, kp_trace_v1_t *out)
{
	vec3_t		s, e, mn, mx;
	edict_t		*ent;
	cmodel_t	*model;
	trace_t		trace;
	int			headnode;

	if (!out)
		return KP_COLLISION_INVALID;
	SV_ClearTrace (out, end);
	if (!start || !end || !SV_FiniteVector (start) || !SV_FiniteVector (end) || !SV_SweepBox (mins, maxs, mn, mx))
		return KP_COLLISION_INVALID;
	if (!SV_GameLoaded () || entity < 0 || entity >= ge->num_edicts)
		return KP_COLLISION_INVALID;
	ent = SV_EntityToSweep (entity, &model);
	if (!ent)
		return KP_COLLISION_SKIPPED;

	// a brush model clips as a brush model (a SOLID_BSP entity's angles rotate it, a trigger volume's do not),
	// anything else as its box, whose contents are CONTENTS_MONSTER
	VectorCopy (start, s);
	VectorCopy (end, e);
	headnode = model ? model->headnode : CM_HeadnodeForBox (ent->mins, ent->maxs);
	trace = CM_TransformedBoxTrace (s, e, mn, mx, headnode, contentmask, ent->s.origin,
		ent->solid == SOLID_BSP ? ent->s.angles : vec3_origin);
	SV_ResultOfTrace (out, &trace, s, entity);
	return KP_COLLISION_TRACED;
}

static const kp_collision_v1_t	collision_service = { SV_TraceEntity };

/*
===============
SV_CollisionInit

Offers the extension to the game modules that load after this (SV_Init).
===============
*/
void SV_CollisionInit (void)
{
	SV_RegisterExtension (KP_COLLISION_EXTENSION, &collision_service);
}
