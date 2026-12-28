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

// the client's queries on its copy of the world (cl_world.h): it reads nothing of the client; the snapshot comes in as a view
#include "../qcommon/qcommon.h"
#include "cl_world.h"

#define TRACE_SKIP_MAX	8

// the sweep through the entities, what stops it and what it leaves out
typedef struct
{
	int		mask;					// contents the solid entities stop the trace at
	int		ignore;					// entity number left out (the local player, the shooter); 0 = none
	float	*start, *end;			// the sweep
	float	*mins, *maxs;			// the box that moves, upright, when shape is NULL
	int		skip[TRACE_SKIP_MAX];	// more entity numbers left out
	int		num_skip;
	const cmshape_t	*shape;			// the shape that moves (a box with axes of its own or a sphere); NULL: mins, maxs
} entclip_t;

// where the entity at place i of the snapshot's range is
static const float *CL_WorldOrigin (const cl_world_t *w, int i, const entity_state_t *ent)
{
	return w->origins ? w->origins + 3 * i : ent->origin;
}

// true when the clip leaves out the entity with this number
static qboolean CL_ClipLeavesOut (const entclip_t *clip, int number)
{
	int		i;

	if (number == clip->ignore)
		return true;
	for (i = 0 ; i < clip->num_skip ; i++)
	{
		if (number == clip->skip[i])
			return true;
	}
	return false;
}

// the hull of an entity that has no shape of its own: its inline model (packed solid 31, model index in range), turned
// by its angles, or its packed box, upright; false when it has none
static qboolean CL_EntityHull (const cl_world_t *w, const entity_state_t *ent, int *headnode, const float **angles)
{
	cmodel_t	*cmodel;
	int			x, zd, zu;
	vec3_t		bmins, bmaxs;

	if (ent->solid == 31)
	{	// special value for bmodel
		cmodel = (unsigned)ent->modelindex < (unsigned)w->num_models ? w->models[ent->modelindex] : NULL;
		if (!cmodel)
			return false;
		*headnode = cmodel->headnode;
		*angles = ent->angles;
		return true;
	}

	// encoded bbox
	x = 8*(ent->solid & 31);
	zd = 8*((ent->solid>>5) & 31);
	zu = 8*((ent->solid>>10) & 63) - 32;

	bmins[0] = bmins[1] = -x;
	bmaxs[0] = bmaxs[1] = x;
	bmins[2] = -zd;
	bmaxs[2] = zu;

	*headnode = CM_HeadnodeForBox (bmins, bmaxs);
	*angles = vec3_origin;	// boxes don't rotate
	return true;
}

// the shape the entity at place i of the range collides as: one of the view's shapes, when its packed solid is a box
// (not 0, not 31) and its angles are finite; NULL for its hull
static const cmentshape_t *CL_EntityShape (const cl_world_t *w, int i, const entity_state_t *ent)
{
	const cmentshape_t	*shape;

	if (!w->shapes || ent->solid == 0 || ent->solid == 31)
		return NULL;
	shape = &w->shapes[(w->first + i) & w->ring_mask];
	if (shape->kind == CM_ENTSHAPE_NONE)
		return NULL;
	if (!isfinite (ent->angles[0]) || !isfinite (ent->angles[1]) || !isfinite (ent->angles[2]))
		return NULL;
	return shape;
}

// the clip's sweep through the entity at place i of the range, into trace: against its own shape (the clip's shape, or
// its box upright, as the mover), else against its hull; false when it has neither
static qboolean CL_ClipEntity (const cl_world_t *w, int i, const entity_state_t *ent, const entclip_t *clip,
	trace_t *trace)
{
	const cmentshape_t	*shape = CL_EntityShape (w, i, ent);
	const float	*origin = CL_WorldOrigin (w, i, ent);
	const float	*angles;
	int			headnode;
	cmobox_t	box;
	cmshape_t	upright = {&box, 0};

	if (shape)
	{
		if (!clip->shape)
			CMO_Upright (&box, clip->mins, clip->maxs);
		*trace = CM_EntityShapeTrace (clip->start, clip->end, clip->shape ? clip->shape : &upright, shape, origin,
			ent->angles, clip->mask);
		return true;
	}

	if (!CL_EntityHull (w, ent, &headnode, &angles))
		return false;
	*trace = clip->shape ?
		CM_TransformedShapeTrace (clip->start, clip->end, clip->shape, headnode, clip->mask, origin, angles) :
		CM_TransformedBoxTrace (clip->start, clip->end, clip->mins, clip->maxs, headnode, clip->mask, (float *)origin,
			(float *)angles);
	return true;
}

/*
====================
CL_ClipMoveToEntities

Clips the clip's sweep against the solid entities, under its contents mask and leaving out the entity numbered ignore
and those in the skip list.
====================
*/
static void CL_ClipMoveToEntities (const cl_world_t *w, const entclip_t *clip, trace_t *tr)
{
	int			i;
	trace_t		trace;
	const entity_state_t	*ent;

	for (i=0 ; i<w->count ; i++)
	{
		ent = &w->ents[(w->first + i)&w->ring_mask];

		if (!ent->solid)
			continue;

		if (CL_ClipLeavesOut (clip, ent->number))
			continue;

		if (tr->allsolid)
			return;

		if (!CL_ClipEntity (w, i, ent, clip, &trace))
			continue;

		if (trace.allsolid || trace.startsolid ||
		trace.fraction < tr->fraction)
		{
			trace.ent = (struct edict_s *)ent;
		 	if (tr->startsolid)
			{
				*tr = trace;
				tr->startsolid = true;
			}
			else
				*tr = trace;
		}
	}
}


/*
================
CL_WorldTrace

A trace through the map, which stops it at the contents in clip->world_mask, and through the solid entities other than the
one numbered clip->ignore, which stop it at clip->ent_mask.
================
*/
trace_t		CL_WorldTrace (const cl_world_t *w, vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, const cl_clip_t *clip)
{
	trace_t	t;
	entclip_t	ec = {clip->ent_mask, clip->ignore, start, end, mins, maxs};

	// check against world
	t = CM_BoxTrace (start, end, mins, maxs, 0, clip->world_mask);
	if (t.fraction < 1.0)
		t.ent = (struct edict_s *)1;

	// check all other solid models
	CL_ClipMoveToEntities (w, &ec, &t);

	return t;
}

/*
================
CL_WorldShapeTrace

As CL_WorldTrace, for a shape: a box with axes of its own or a sphere.
================
*/
trace_t		CL_WorldShapeTrace (const cl_world_t *w, const vec3_t start, const vec3_t end, const cmshape_t *shape,
	const cl_clip_t *clip)
{
	trace_t		t;
	vec3_t		from, to;
	entclip_t	ec = {clip->ent_mask, clip->ignore, from, to, vec3_origin, vec3_origin};

	VectorCopy (start, from);
	VectorCopy (end, to);
	ec.shape = shape;

	// check against world
	t = CM_ShapeTrace (from, to, shape, 0, clip->world_mask);
	if (t.fraction < 1.0)
		t.ent = (struct edict_s *)1;

	// check all other solid models
	CL_ClipMoveToEntities (w, &ec, &t);

	return t;
}

#define FLAME_ALPHA_STEP		4	// units the world trace moves on to leave a see-through brush

// the world trace of the flame: it goes on past each see-through brush it hits
static trace_t	CL_FlameWorldTrace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, int mask)
{
	vec3_t	dir, from;
	float	len, travelled;
	trace_t	t;

	t = CM_BoxTrace (start, end, mins, maxs, 0, mask);
	VectorSubtract (end, start, dir);
	len = VectorNormalize (dir);
	if (len <= 0)
		return t;

	// each time a see-through brush is hit, trace on from just past it
	travelled = 0;
	while (t.fraction < 1 && (t.contents & CONTENTS_ALPHA))
	{
		travelled += t.fraction * (len - travelled) + FLAME_ALPHA_STEP;
		if (travelled >= len)
		{
			t.fraction = 1;
			VectorCopy (end, t.endpos);
			t.startsolid = t.allsolid = false;
			t.contents = 0;
			return t;
		}
		VectorMA (start, travelled, dir, from);
		t = CM_BoxTrace (from, end, mins, maxs, 0, mask);
	}

	// the fraction is of the whole trace
	t.fraction = (travelled + t.fraction * (len - travelled)) / len;
	return t;
}

/*
================
CL_WorldTraceThroughAlpha

A trace for the weapon effects that stop at what is solid to the eye (the flame, the railgun's hit point): the world and
the solid entities, under the contents masks given, leaving out the entity numbered clip->ignore (the shooter). As in Kingpin
1.21, it passes through the world's see-through brushes (fences, grates) and, as in the community patch, through the
entities that are drawn with alpha surfaces (up to TRACE_SKIP_MAX of them).
================
*/
trace_t		CL_WorldTraceThroughAlpha (const cl_world_t *w, vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, const cl_clip_t *clip)
{
	entclip_t		ec = {clip->ent_mask, clip->ignore, start, end, mins, maxs};
	const entity_state_t	*ent;
	trace_t			world, t;

	world = CL_FlameWorldTrace (start, mins, maxs, end, clip->world_mask);
	t = world;
	CL_ClipMoveToEntities (w, &ec, &t);

	while (t.ent)
	{
		ent = (const entity_state_t *)t.ent;
		if (ent->renderfx2 & RF2_SURF_ALPHA)
			t.contents |= CONTENTS_ALPHA;
		if (!(t.contents & CONTENTS_ALPHA) || ec.num_skip == TRACE_SKIP_MAX)
			break;

		// leave this entity out and trace again
		ec.skip[ec.num_skip++] = ent->number;
		t = world;
		CL_ClipMoveToEntities (w, &ec, &t);
	}

	return t;
}

int		CL_WorldPointContents (const cl_world_t *w, vec3_t point)
{
	int			i;
	const entity_state_t	*ent;
	int			num;
	cmodel_t		*cmodel;
	int			contents;

	contents = CM_PointContents (point, 0);

	for (i=0 ; i<w->count ; i++)
	{
		num = (w->first + i)&w->ring_mask;
		ent = &w->ents[num];

		if (ent->solid != 31) // special value for bmodel
			continue;

		cmodel = (unsigned)ent->modelindex < (unsigned)w->num_models ? w->models[ent->modelindex] : NULL;
		if (!cmodel)
			continue;

		contents |= CM_TransformedPointContents (point, cmodel->headnode, (float *)CL_WorldOrigin (w, i, ent),
			(float *)ent->angles);
	}

	return contents;
}
