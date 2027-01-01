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
// the collision model of a unit test (fakes_cm.h): the map is one wall, the head nodes are boxes. The traces are the swept box
// against an axis aligned box, which the test can work out by hand; a box is never turned (the angles are ignored)
#include <float.h>
#include <string.h>
#include "../../qcommon/qcommon.h"
#include "fakes_cm.h"

#define FAKE_MAX_BOXES	64
#define FAKE_FIRST_NODE	100		// head node numbers start here, so that 0 (the map) is not one

typedef struct
{
	vec3_t	mins, maxs;
	int		contents;
} fake_box_t;

float		fake_wall_x;
int			fake_wall_contents;
float		fake_slab_x, fake_slab_x2;
int			fake_slab_contents;
vec3_t		fake_box_mins, fake_box_maxs;
fake_shapecall_t	fake_shapecalls[FAKE_MAX_SHAPECALLS];
int			fake_shapecall_count;
fake_boundscall_t	fake_boundscalls[FAKE_MAX_BOUNDSCALLS];
int			fake_boundscall_count;

#define FAKE_MAX_SHAPEANSWERS	16

typedef struct
{
	int		headnode;		// -1: an answer for the entity at origin (CM_EntityShapeTrace)
	vec3_t	origin;
	float	fraction;
	int		contents;
	qboolean	startsolid, allsolid;
} fake_shapeanswer_t;

static fake_box_t	fake_boxes[FAKE_MAX_BOXES];
static int			fake_box_count;
static fake_shapeanswer_t	fake_shapeanswers[FAKE_MAX_SHAPEANSWERS];
static int			fake_shapeanswer_count;

void FakeCM_Reset (void)
{
	fake_wall_x = 1e9f;
	fake_wall_contents = CONTENTS_SOLID;
	fake_slab_x = fake_slab_x2 = 1e9f;
	fake_slab_contents = CONTENTS_SOLID;
	VectorClear (fake_box_mins);
	VectorClear (fake_box_maxs);
	memset (fake_boxes, 0, sizeof(fake_boxes));
	fake_box_count = 0;
	memset (fake_shapecalls, 0, sizeof(fake_shapecalls));
	fake_shapecall_count = 0;
	fake_shapeanswer_count = 0;
	memset (fake_boundscalls, 0, sizeof(fake_boundscalls));
	fake_boundscall_count = 0;
}

// the answer for head node headnode, or for the entity at origin when headnode is -1; NULL for none
static fake_shapeanswer_t *fake_answer_for (int headnode, const vec3_t origin)
{
	int		i;

	for (i = 0 ; i < fake_shapeanswer_count ; i++)
	{
		const float	*at = fake_shapeanswers[i].origin;

		if (fake_shapeanswers[i].headnode == headnode
			&& (headnode != -1 || (at[0] == origin[0] && at[1] == origin[1] && at[2] == origin[2])))
			return &fake_shapeanswers[i];
	}
	return NULL;
}

static void fake_add_answer (int headnode, const vec3_t origin, float fraction, int contents)
{
	fake_shapeanswer_t	*a;

	if (fake_shapeanswer_count == FAKE_MAX_SHAPEANSWERS)
		Com_Error (ERR_FATAL, "FakeCM_ShapeAnswer: too many answers");
	a = &fake_shapeanswers[fake_shapeanswer_count++];
	memset (a, 0, sizeof(*a));
	a->headnode = headnode;
	VectorCopy (origin, a->origin);
	a->fraction = fraction;
	a->contents = contents;
}

static void fake_set_solid (fake_shapeanswer_t *a, qboolean allsolid)
{
	a->startsolid = true;
	a->allsolid = allsolid;
	if (allsolid)
		a->fraction = 0;
}

void FakeCM_ShapeAnswer (int headnode, float fraction, int contents)
{
	fake_add_answer (headnode, vec3_origin, fraction, contents);
}

void FakeCM_ShapeSolid (int headnode, qboolean allsolid)
{
	fake_shapeanswer_t	*a = fake_answer_for (headnode, vec3_origin);

	if (!a)
		Com_Error (ERR_FATAL, "FakeCM_ShapeSolid: no answer for head node %i", headnode);
	fake_set_solid (a, allsolid);
}

void FakeCM_EntityShapeAnswer (const vec3_t origin, float fraction, int contents)
{
	fake_add_answer (-1, origin, fraction, contents);
}

void FakeCM_EntityShapeSolid (const vec3_t origin, qboolean allsolid)
{
	fake_shapeanswer_t	*a = fake_answer_for (-1, origin);

	if (!a)
		Com_Error (ERR_FATAL, "FakeCM_EntityShapeSolid: no answer for the entity at %g %g %g", origin[0], origin[1],
			origin[2]);
	fake_set_solid (a, allsolid);
}

int FakeCM_Box (vec3_t mins, vec3_t maxs, int contents)
{
	if (fake_box_count == FAKE_MAX_BOXES)
		Com_Error (ERR_FATAL, "FakeCM_Box: too many boxes");
	VectorCopy (mins, fake_boxes[fake_box_count].mins);
	VectorCopy (maxs, fake_boxes[fake_box_count].maxs);
	fake_boxes[fake_box_count].contents = contents;
	return FAKE_FIRST_NODE + fake_box_count++;
}

static const fake_box_t *fake_box_of (int headnode)
{
	return &fake_boxes[headnode - FAKE_FIRST_NODE];
}

// the box the world is, for a trace
static fake_box_t fake_wall_box (void)
{
	fake_box_t	b;

	VectorSet (b.mins, fake_wall_x, -1e6f, -1e6f);
	VectorSet (b.maxs, 1e6f, 1e6f, 1e6f);
	b.contents = fake_wall_contents;
	return b;
}

// the swept box mins..maxs from start to end against box b at origin: the box grown by the swept one is a point's obstacle
static trace_t fake_box_trace (vec3_t start, vec3_t end, vec3_t mins, vec3_t maxs, const fake_box_t *b, vec3_t origin, int brushmask)
{
	trace_t	t;
	float	enter = -FLT_MAX, leave = FLT_MAX, lo, hi, d, t0, t1;
	int		axis, enter_axis = 0, start_in = 1, end_in = 1, i;
	float	s[3], e[3];

	memset (&t, 0, sizeof(t));
	t.fraction = 1;
	VectorCopy (end, t.endpos);
	if (!(b->contents & brushmask))
		return t;

	for (axis = 0 ; axis < 3 ; axis++)
	{
		s[axis] = start[axis] - origin[axis];
		e[axis] = end[axis] - origin[axis];
		lo = b->mins[axis] - maxs[axis];
		hi = b->maxs[axis] - mins[axis];
		start_in &= s[axis] > lo && s[axis] < hi;
		end_in &= e[axis] > lo && e[axis] < hi;
		d = e[axis] - s[axis];
		if (d == 0)
		{
			if (s[axis] <= lo || s[axis] >= hi)
				return t;
			continue;
		}
		t0 = (lo - s[axis]) / d;
		t1 = (hi - s[axis]) / d;
		if (t0 > t1)
		{
			d = t0;
			t0 = t1;
			t1 = d;
		}
		if (t0 > enter)
		{
			enter = t0;
			enter_axis = axis;
		}
		if (t1 < leave)
			leave = t1;
	}

	if (start_in)
	{
		t.startsolid = true;
		t.contents = b->contents;
		if (end_in)
		{
			t.allsolid = true;
			t.fraction = 0;
			VectorCopy (start, t.endpos);
		}
		return t;
	}
	if (enter > leave || enter >= 1 || enter < 0)
		return t;

	t.fraction = enter;
	for (i = 0 ; i < 3 ; i++)
		t.endpos[i] = start[i] + (end[i] - start[i]) * enter;
	t.plane.normal[enter_axis] = (e[enter_axis] - s[enter_axis]) > 0 ? -1.0f : 1.0f;
	t.contents = b->contents;
	return t;
}

int CM_HeadnodeForBox (vec3_t mins, vec3_t maxs)
{
	int		i;

	VectorCopy (mins, fake_box_mins);
	VectorCopy (maxs, fake_box_maxs);
	// the engine makes one head node of the box for every call, with the contents CONTENTS_MONSTER; a box of these bounds
	// already made is the same node here
	for (i = 0 ; i < fake_box_count ; i++)
	{
		if (fake_boxes[i].contents == CONTENTS_MONSTER && VectorCompare (fake_boxes[i].mins, mins) && VectorCompare (fake_boxes[i].maxs, maxs))
			return FAKE_FIRST_NODE + i;
	}
	return FakeCM_Box (mins, maxs, CONTENTS_MONSTER);
}

trace_t CM_BoxTrace (vec3_t start, vec3_t end, vec3_t mins, vec3_t maxs, int headnode, int brushmask)
{
	fake_box_t	wall = fake_wall_box (), slab;
	trace_t		t, ts;

	(void)headnode;
	VectorSet (slab.mins, fake_slab_x, -1e6f, -1e6f);
	VectorSet (slab.maxs, fake_slab_x2, 1e6f, 1e6f);
	slab.contents = fake_slab_contents;
	t = fake_box_trace (start, end, mins, maxs, &wall, vec3_origin, brushmask);
	ts = fake_box_trace (start, end, mins, maxs, &slab, vec3_origin, brushmask);
	return ts.fraction < t.fraction ? ts : t;
}

trace_t CM_TransformedBoxTrace (vec3_t start, vec3_t end, vec3_t mins, vec3_t maxs, int headnode, int brushmask, vec3_t origin, vec3_t angles)
{
	(void)angles;
	return fake_box_trace (start, end, mins, maxs, fake_box_of (headnode), origin, brushmask);
}

int CM_PointContents (vec3_t p, int headnode)
{
	(void)headnode;
	return p[0] >= fake_wall_x ? fake_wall_contents : 0;
}

int CM_TransformedPointContents (vec3_t p, int headnode, vec3_t origin, vec3_t angles)
{
	const fake_box_t	*b = fake_box_of (headnode);
	int					axis;

	(void)angles;
	for (axis = 0 ; axis < 3 ; axis++)
	{
		if (p[axis] - origin[axis] < b->mins[axis] || p[axis] - origin[axis] > b->maxs[axis])
			return 0;
	}
	return b->contents;
}

// the call recorded, and the answer the test gave for its head node: a hit at that fraction along the sweep, or a miss
static trace_t fake_shape (const fake_shapecall_t *made)
{
	const fake_shapeanswer_t	*a;
	trace_t	t;
	int		j;

	if (fake_shapecall_count == FAKE_MAX_SHAPECALLS)
		Com_Error (ERR_FATAL, "fake_shape: too many calls");
	fake_shapecalls[fake_shapecall_count++] = *made;

	memset (&t, 0, sizeof(t));
	t.fraction = 1;
	VectorCopy (made->end, t.endpos);
	a = fake_answer_for (made->headnode, made->origin);
	if (a)
	{
		t.fraction = a->fraction;
		t.contents = a->contents;
		t.startsolid = a->startsolid;
		t.allsolid = a->allsolid;
		t.plane.normal[0] = -1;
		for (j = 0 ; j < 3 ; j++)
			t.endpos[j] = made->start[j] + (made->end[j] - made->start[j]) * t.fraction;
	}
	return t;
}

// the call gets the shape: its box, or its radius and, for a capsule, its segment
static void fake_shape_of (const cmshape_t *shape, fake_shapecall_t *call)
{
	if (shape->box)
		call->box = *shape->box;
	else if (shape->segment)
	{
		call->capsule = true;
		call->segment = *shape->segment;
		call->radius = shape->radius;
	}
	else
	{
		call->sphere = true;
		call->radius = shape->radius;
	}
}

trace_t CM_ShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int headnode, int brushmask)
{
	fake_shapecall_t	call = {false, headnode};

	fake_shape_of (shape, &call);
	VectorCopy (start, call.start);
	VectorCopy (end, call.end);
	call.mask = brushmask;
	return fake_shape (&call);
}

trace_t CM_TransformedShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int headnode, int brushmask,
	const vec3_t origin, const vec3_t angles)
{
	fake_shapecall_t	call = {true, headnode};

	VectorCopy (origin, call.origin);
	VectorCopy (angles, call.angles);
	fake_shape_of (shape, &call);
	VectorCopy (start, call.start);
	VectorCopy (end, call.end);
	call.mask = brushmask;
	return fake_shape (&call);
}

trace_t CM_EntityShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, const cmentshape_t *entity,
	const vec3_t origin, const vec3_t angles, int brushmask)
{
	fake_shapecall_t	call = {true, -1};

	call.entity = *entity;
	VectorCopy (origin, call.origin);
	VectorCopy (angles, call.angles);
	fake_shape_of (shape, &call);
	VectorCopy (start, call.start);
	VectorCopy (end, call.end);
	call.mask = brushmask;
	return fake_shape (&call);
}

// v turned out of an entity's frame as cmodel.c turns it (CMO_EntityAxes' frame: AngleVectors with the roll negated,
// left minus right)
static void fake_turn_out (const vec3_t angles, const vec3_t v, vec3_t out)
{
	vec3_t	turn, forward, right, up;
	int		i;

	VectorSet (turn, angles[PITCH], angles[YAW], -angles[ROLL]);
	AngleVectors (turn, forward, right, up);
	for (i = 0 ; i < 3 ; i++)
		out[i] = v[0] * forward[i] - v[1] * right[i] + v[2] * up[i];
}

// the ball as cmodel.c gives it: the middle of mins..maxs turned out of the entity's frame, and half of
// maxs[0] - mins[0]
void CM_EntityBall (const cmentshape_t *entity, const vec3_t angles, vec3_t offset, float *radius)
{
	vec3_t	middle;
	int		i;

	for (i = 0 ; i < 3 ; i++)
		middle[i] = (entity->mins[i] + entity->maxs[i]) * 0.5f;
	fake_turn_out (angles, middle, offset);
	*radius = (entity->maxs[0] - entity->mins[0]) * 0.5f;
}

// the capsule as cmodel.c gives it: its ends turned out of the entity's frame, and how far mins lies below the lower
// end along the first axis
void CM_EntityCapsule (const cmentshape_t *entity, const vec3_t angles, cmsegment_t *turned, float *radius)
{
	fake_turn_out (angles, entity->a, turned->a);
	fake_turn_out (angles, entity->b, turned->b);
	*radius = (entity->a[0] < entity->b[0] ? entity->a[0] : entity->b[0]) - entity->mins[0];
}

void CM_EntityShapeBounds (const cmentshape_t *entity, const vec3_t origin, const vec3_t angles, vec3_t mins,
	vec3_t maxs)
{
	fake_boundscall_t	*call;

	if (fake_boundscall_count == FAKE_MAX_BOUNDSCALLS)
		Com_Error (ERR_FATAL, "CM_EntityShapeBounds: too many calls");
	call = &fake_boundscalls[fake_boundscall_count++];
	call->entity = *entity;
	VectorCopy (origin, call->origin);
	VectorCopy (angles, call->angles);
	VectorAdd (origin, entity->mins, mins);
	VectorAdd (origin, entity->maxs, maxs);
}
