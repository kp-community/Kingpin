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
// cmobox.c: an oriented box swept against one convex brush, the geometry alone (see cmobox.h): no engine state, no
// allocation and no trigonometry.
#include "../game/q_shared.h"
#include "cmobox.h"

/*
==================
CMO_Low

The corner pick of CM_ClipBoxToBrush in the box's frame: for axes along the frame's own it gives
the box clip's DotProduct (ofs, plane->normal) bit for bit (the sign of a zero aside)
==================
*/
float CMO_Low (const cmobody_t *body, const vec3_t normal)
{
	int		i;
	vec3_t	t, pick;

	for (i=0 ; i<3 ; i++)
	{
		t[i] = DotProduct (normal, body->box.axis[i]);
		if (t[i] < 0)
			pick[i] = body->box.maxs[i];
		else
			pick[i] = body->box.mins[i];
	}

	return DotProduct (pick, t);
}

/*
==================
CMO_Body
==================
*/
void CMO_Body (const cmobox_t *box, cmobody_t *body)
{
	int		j;
	vec3_t	dir;

	body->box = *box;

	for (j=0 ; j<3 ; j++)
	{
		VectorClear (dir);
		dir[j] = 1;
		body->bounds[0][j] = CMO_Low (body, dir);

		dir[j] = -1;
		body->bounds[1][j] = -CMO_Low (body, dir);
	}
}

/*
==================
CMO_Upright
==================
*/
void CMO_Upright (cmobox_t *box, const vec3_t mins, const vec3_t maxs)
{
	int		j;

	for (j=0 ; j<3 ; j++)
	{
		VectorClear (box->axis[j]);
		box->axis[j][j] = 1;
	}
	VectorCopy (mins, box->mins);
	VectorCopy (maxs, box->maxs);
}

/*
==================
CMO_ShapeBounds

The shape's bounds about its moving point: a box's are CMO_Body's, a sphere's its radius each way, a capsule's run
from the lower of its two ends less its radius to the higher plus it
==================
*/
void CMO_ShapeBounds (const cmshape_t *shape, vec3_t mins, vec3_t maxs)
{
	const cmsegment_t	*segment = shape->segment;
	cmobody_t			body;
	float				low, high;
	int					i;

	if (shape->box)
	{
		CMO_Body (shape->box, &body);
		VectorCopy (body.bounds[0], mins);
		VectorCopy (body.bounds[1], maxs);
		return;
	}
	if (!segment)
	{
		VectorSet (mins, -shape->radius, -shape->radius, -shape->radius);
		VectorSet (maxs, shape->radius, shape->radius, shape->radius);
		return;
	}
	for (i=0 ; i<3 ; i++)
	{
		low = segment->a[i] < segment->b[i] ? segment->a[i] : segment->b[i];
		high = segment->a[i] < segment->b[i] ? segment->b[i] : segment->a[i];
		mins[i] = low - shape->radius;
		maxs[i] = high + shape->radius;
	}
}

/*
==================
CMO_EntityAxes
==================
*/
void CMO_EntityAxes (const vec3_t angles, vec3_t axis[3])
{
	vec3_t	turn, right;

	VectorSet (turn, angles[PITCH], angles[YAW], -angles[ROLL]);
	AngleVectors (turn, axis[0], right, axis[2]);
	VectorNegate (right, axis[1]);
}

#define	CMO_PARALLEL	(1.0 / 65536)	// unit directions whose cross product is shorter are parallel

// a brush's hull and its edge directions, found in the scratch of CMO_Separate
typedef struct
{
	cmhull_t	hull;
	double		*dirs;			// unit edge directions, at most 3 * numsides
	int			numdirs;
} cmohull_t;

// adds the direction of the edge p to q, unless the edge is no longer than CMH_EPSILON or a direction parallel to it
// (either way) is already held; false when there is no room
static qboolean CMO_AddEdge (cmohull_t *h, const double *p, const double *q)
{
	int		i;
	double	e[3], c[3], *d;

	for (i=0 ; i<3 ; i++)
		e[i] = q[i] - p[i];
	if (CMH_Dot (e, e) <= CMH_EPSILON * CMH_EPSILON)
		return true;
	CMH_Normalize (e);

	for (i=0 ; i<h->numdirs ; i++)
	{
		CMH_Cross (h->dirs + 3 * i, e, c);
		if (CMH_Dot (c, c) < CMO_PARALLEL * CMO_PARALLEL)
			return true;
	}
	if (h->numdirs == 3 * h->hull.numsides)
		return false;
	d = h->dirs + 3 * h->numdirs++;
	d[0] = e[0];
	d[1] = e[1];
	d[2] = e[2];
	return true;
}

/*
==================
CMO_Hull

The brush's corners (CMH_Side) and the directions of its windings' edges; false when they cannot be found: no
corners, a winding outside the ball every square holds, or too many corners or directions
==================
*/
static qboolean CMO_Hull (cmohull_t *h)
{
	int		i, k, count;
	double	*w;

	for (i=0 ; i<h->hull.numsides ; i++)
	{
		count = CMH_Side (&h->hull, i);
		if (count < 0)
			return false;
		w = h->hull.a;
		for (k=0 ; k<count ; k++)
			if (!CMO_AddEdge (h, w + 3 * k, w + 3 * ((k + 1) % count)))
				return false;
	}
	return h->hull.numcorners > 0;
}

// the planes along n and along -n into out[0] and out[1]
static void CMO_PlanePair (const cmohull_t *h, const double *n, cmhplane_t *out)
{
	double	back[3];

	back[0] = -n[0];
	back[1] = -n[1];
	back[2] = -n[2];
	CMH_Plane (&h->hull, n, out);
	CMH_Plane (&h->hull, back, out + 1);
}

// writes the separating planes to out, +n then -n for each direction n: the box's three axes (axes 3) or a segment's
// first axis (axes 1), then each of them crossed with every edge direction. Returns how many
static int CMO_Planes (const cmobody_t *body, const cmohull_t *h, int axes, cmhplane_t *out)
{
	int		a, e, i, count = 0;
	double	axis[3][3], n[3];

	for (a=0 ; a<axes ; a++)
	{
		for (i=0 ; i<3 ; i++)
			axis[a][i] = body->box.axis[a][i];
		CMO_PlanePair (h, axis[a], out + count);
		count += 2;
	}
	for (a=0 ; a<axes ; a++)
	{
		for (e=0 ; e<h->numdirs ; e++)
		{
			CMH_Cross (axis[a], h->dirs + 3 * e, n);
			if (CMH_Dot (n, n) < CMO_PARALLEL * CMO_PARALLEL)
				continue;
			CMH_Normalize (n);
			CMO_PlanePair (h, n, out + count);
			count += 2;
		}
	}
	return count;
}

/*
==================
CMO_ScratchDoubles

The hull's (CMH_ScratchDoubles), then 3 * numsides edge directions, three doubles each (INT32_MAX for a count past
what an int holds)
==================
*/
int CMO_ScratchDoubles (int numsides)
{
	if (numsides > (INT32_MAX - 18) / 21)
		return INT32_MAX;
	return 21 * numsides + 18;
}

/*
==================
CMO_MaxPlanes

The box's six, and two for each box axis and edge direction (INT32_MAX for a count past what an int holds)
==================
*/
int CMO_MaxPlanes (int numsides)
{
	if (numsides > (INT32_MAX - 6) / 18)
		return INT32_MAX;
	return 6 + 18 * numsides;
}

// the brush's corners from its planes (cmhull.c) and its windings' edges merged into directions, then the planes for
// the body's three axes or its first axis alone (CMO_Planes). -1 when the corners cannot be found
static int CMO_SeparateAxes (const cmobody_t *body, const float *planes, int numsides, double *scratch, int axes,
	cmhplane_t *out)
{
	cmohull_t	h;

	if (!CMH_Begin (&h.hull, planes, numsides, scratch))
		return -1;
	h.dirs = scratch + CMH_ScratchDoubles (numsides);
	h.numdirs = 0;
	if (!CMO_Hull (&h))
		return -1;
	return CMO_Planes (body, &h, axes, out);
}

/*
==================
CMO_Separate

The planes over all three of the box's axes
==================
*/
int CMO_Separate (const cmobody_t *body, const float *planes, int numsides, double *scratch, cmhplane_t *out)
{
	return CMO_SeparateAxes (body, planes, numsides, scratch, 3, out);
}

/*
==================
CMO_SegmentMaxPlanes

Two for the segment's axis and two for each edge direction (INT32_MAX for a count past what an int holds)
==================
*/
int CMO_SegmentMaxPlanes (int numsides)
{
	if (numsides > (INT32_MAX - 2) / 6)
		return INT32_MAX;
	return 2 + 6 * numsides;
}

/*
==================
CMO_SeparateSegment

The planes over the body's first axis alone: the segment's
==================
*/
int CMO_SeparateSegment (const cmobody_t *body, const float *planes, int numsides, double *scratch, cmhplane_t *out)
{
	return CMO_SeparateAxes (body, planes, numsides, scratch, 1, out);
}
