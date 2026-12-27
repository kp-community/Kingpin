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

#define FAKE_MAX_SHAPEANSWERS	16

typedef struct
{
	int		headnode;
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
}

void FakeCM_ShapeAnswer (int headnode, float fraction, int contents)
{
	if (fake_shapeanswer_count == FAKE_MAX_SHAPEANSWERS)
		Com_Error (ERR_FATAL, "FakeCM_ShapeAnswer: too many answers");
	fake_shapeanswers[fake_shapeanswer_count].headnode = headnode;
	fake_shapeanswers[fake_shapeanswer_count].fraction = fraction;
	fake_shapeanswers[fake_shapeanswer_count].contents = contents;
	fake_shapeanswers[fake_shapeanswer_count].startsolid = fake_shapeanswers[fake_shapeanswer_count].allsolid = false;
	fake_shapeanswer_count++;
}

void FakeCM_ShapeSolid (int headnode, qboolean allsolid)
{
	int		i;

	for (i = 0 ; i < fake_shapeanswer_count ; i++)
	{
		if (fake_shapeanswers[i].headnode != headnode)
			continue;
		fake_shapeanswers[i].startsolid = true;
		fake_shapeanswers[i].allsolid = allsolid;
		if (allsolid)
			fake_shapeanswers[i].fraction = 0;
		return;
	}
	Com_Error (ERR_FATAL, "FakeCM_ShapeSolid: no answer for head node %i", headnode);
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
	trace_t	t;
	int		i, j;

	if (fake_shapecall_count == FAKE_MAX_SHAPECALLS)
		Com_Error (ERR_FATAL, "fake_shape: too many calls");
	fake_shapecalls[fake_shapecall_count++] = *made;

	memset (&t, 0, sizeof(t));
	t.fraction = 1;
	VectorCopy (made->end, t.endpos);
	for (i = 0 ; i < fake_shapeanswer_count ; i++)
	{
		if (fake_shapeanswers[i].headnode != made->headnode)
			continue;
		t.fraction = fake_shapeanswers[i].fraction;
		t.contents = fake_shapeanswers[i].contents;
		t.startsolid = fake_shapeanswers[i].startsolid;
		t.allsolid = fake_shapeanswers[i].allsolid;
		t.plane.normal[0] = -1;
		for (j = 0 ; j < 3 ; j++)
			t.endpos[j] = made->start[j] + (made->end[j] - made->start[j]) * t.fraction;
		break;
	}
	return t;
}

// the shape's box when it has one, else its radius, into the call
static void fake_shape_of (const cmshape_t *shape, fake_shapecall_t *call)
{
	if (shape->box)
		call->box = *shape->box;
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
