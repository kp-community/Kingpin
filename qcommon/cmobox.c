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

#define	CMO_EPSILON		(1.0 / 1024)	// a point this near a plane is on it; corners this near are one
#define	CMO_MARGIN		64.0			// a square's half side is at least 4 x the largest centre distance and this
#define	CMO_RANGE		16777216.0		// the largest plane distance corners are looked for within
#define	CMO_PARALLEL	(1.0 / 65536)	// unit directions whose cross product is shorter are parallel

// a brush's corners and edge directions, found in the scratch of CMO_Separate
typedef struct
{
	const float	*planes;		// numsides x (normal, dist)
	int			numsides;
	double		half;			// half the side of each side's square, a power of two
	double		largest;		// the farthest centre of a square from the origin: every square holds the ball of
								// radius half - largest about the origin, and every corner must lie inside it
	double		*a, *b;			// a winding being clipped and the one it is clipped into: numsides + 3 points each
	double		*corners;		// at most 2 * numsides
	double		*dirs;			// unit edge directions, at most 3 * numsides
	int			numcorners, numdirs;
} cmohull_t;

static double CMO_Dot (const double *a, const double *b)
{
	return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

// p's distance in front of the plane (normal, dist)
static double CMO_PlaneDist (const float *plane, const double *p)
{
	return plane[0]*p[0] + plane[1]*p[1] + plane[2]*p[2] - plane[3];
}

static void CMO_Cross (const double *a, const double *b, double *c)
{
	c[0] = a[1]*b[2] - a[2]*b[1];
	c[1] = a[2]*b[0] - a[0]*b[2];
	c[2] = a[0]*b[1] - a[1]*b[0];
}

// v scaled to unit length
static void CMO_Normalize (double *v)
{
	double	len = sqrt (CMO_Dot (v, v));

	v[0] /= len;
	v[1] /= len;
	v[2] /= len;
}

/*
==================
CMO_Square

The square of half side h->half on the plane, centred on the point of the plane nearest the origin, as a winding of
four points into h->a
==================
*/
static void CMO_Square (cmohull_t *h, const float *plane)
{
	double	n[3], nn, along, frame[3][3];
	int		i, major = 0;

	for (i=0 ; i<3 ; i++)
		n[i] = plane[i];
	for (i=1 ; i<3 ; i++)
		if (fabs (n[i]) > fabs (n[major]))
			major = i;
	nn = CMO_Dot (n, n);

	// up is z, or x for a plane that faces along z, made square to the normal
	along = major == 2 ? n[0] / nn : n[2] / nn;
	for (i=0 ; i<3 ; i++)
		frame[2][i] = -n[i] * along;
	frame[2][major == 2 ? 0 : 2] += 1;
	CMO_Normalize (frame[2]);
	CMO_Cross (frame[2], n, frame[1]);
	CMO_Normalize (frame[1]);

	for (i=0 ; i<3 ; i++)
	{
		frame[0][i] = n[i] * (plane[3] / nn);
		h->a[i] = frame[0][i] + h->half * (frame[2][i] - frame[1][i]);
		h->a[3 + i] = frame[0][i] + h->half * (frame[2][i] + frame[1][i]);
		h->a[6 + i] = frame[0][i] + h->half * (frame[1][i] - frame[2][i]);
		h->a[9 + i] = frame[0][i] - h->half * (frame[1][i] + frame[2][i]);
	}
}

/*
==================
CMO_Clip

The part of the winding in (count points) behind the plane into out, which has room for room points; a point within
CMO_EPSILON of the plane is on it and kept. The points written, or -1 when they do not fit.
==================
*/
static int CMO_Clip (const double *in, int count, const float *plane, double *out, int room)
{
	int				i, j, n = 0;
	double			d1, d2, t;
	const double	*p, *q;

	for (i=0 ; i<count ; i++)
	{
		p = in + 3 * i;
		q = in + 3 * ((i + 1) % count);
		d1 = CMO_PlaneDist (plane, p);
		d2 = CMO_PlaneDist (plane, q);
		if (d1 <= CMO_EPSILON)
		{
			if (n == room)
				return -1;
			for (j=0 ; j<3 ; j++)
				out[3 * n + j] = p[j];
			n++;
		}
		if ((d1 > CMO_EPSILON && d2 < -CMO_EPSILON) || (d1 < -CMO_EPSILON && d2 > CMO_EPSILON))
		{
			if (n == room)
				return -1;
			t = d1 / (d1 - d2);
			for (j=0 ; j<3 ; j++)
				out[3 * n + j] = p[j] + t * (q[j] - p[j]);
			n++;
		}
	}
	return n;
}

// p is one of the corners, merged with one within CMO_EPSILON along each axis; false when there is no room for it
static qboolean CMO_AddCorner (cmohull_t *h, const double *p)
{
	int		i;
	double	*c;

	for (i=0 ; i<h->numcorners ; i++)
	{
		c = h->corners + 3 * i;
		if (fabs (c[0] - p[0]) <= CMO_EPSILON && fabs (c[1] - p[1]) <= CMO_EPSILON && fabs (c[2] - p[2]) <= CMO_EPSILON)
			return true;
	}
	if (h->numcorners == 2 * h->numsides)
		return false;
	c = h->corners + 3 * h->numcorners++;
	c[0] = p[0];
	c[1] = p[1];
	c[2] = p[2];
	return true;
}

// the direction of the edge p to q, when it is longer than CMO_EPSILON, merged with one parallel to it either way;
// false when there is no room for it
static qboolean CMO_AddEdge (cmohull_t *h, const double *p, const double *q)
{
	int		i;
	double	e[3], c[3], *d;

	for (i=0 ; i<3 ; i++)
		e[i] = q[i] - p[i];
	if (CMO_Dot (e, e) <= CMO_EPSILON * CMO_EPSILON)
		return true;
	CMO_Normalize (e);

	for (i=0 ; i<h->numdirs ; i++)
	{
		CMO_Cross (h->dirs + 3 * i, e, c);
		if (CMO_Dot (c, c) < CMO_PARALLEL * CMO_PARALLEL)
			return true;
	}
	if (h->numdirs == 3 * h->numsides)
		return false;
	d = h->dirs + 3 * h->numdirs++;
	d[0] = e[0];
	d[1] = e[1];
	d[2] = e[2];
	return true;
}

// whether a point of the winding lies outside the ball every square holds: a face outside its own square would clip to
// nothing and lose its corners, and a winding cut by its square's edge is not the brush's (it is not closed in it)
static qboolean CMO_Outside (const cmohull_t *h, const double *w, int count)
{
	int		i;
	double	r = h->half - h->largest - CMO_EPSILON;

	for (i=0 ; i<count ; i++)
		if (CMO_Dot (w + 3 * i, w + 3 * i) >= r * r)
			return true;
	return false;
}

/*
==================
CMO_Side

The winding of one side: its square clipped by every other side, its points added to the corners and its edges to the
directions. False when a point lies outside the ball every square holds or a limit is passed.
==================
*/
static qboolean CMO_Side (cmohull_t *h, int side)
{
	double	*swap;
	int		i, count = 4;

	CMO_Square (h, h->planes + 4 * side);
	for (i=0 ; i<h->numsides && count > 0 ; i++)
	{
		if (i == side)
			continue;
		count = CMO_Clip (h->a, count, h->planes + 4 * i, h->b, h->numsides + 3);
		if (count < 0)
			return false;
		swap = h->a;
		h->a = h->b;
		h->b = swap;
	}
	if (CMO_Outside (h, h->a, count))
		return false;

	for (i=0 ; i<count ; i++)
		if (!CMO_AddCorner (h, h->a + 3 * i) || !CMO_AddEdge (h, h->a + 3 * i, h->a + 3 * ((i + 1) % count)))
			return false;
	return true;
}

/*
==================
CMO_Hull

The brush's corners and edge directions into h's scratch; false when they cannot be found: a plane that is not a plane
(a normal far from unit length, a distance past CMO_RANGE), no corners, one outside the ball every square holds, or
too many
==================
*/
static qboolean CMO_Hull (cmohull_t *h)
{
	int		i;
	double	d, nn;
	const float	*p;

	h->largest = 0;
	for (i=0 ; i<h->numsides ; i++)
	{
		p = h->planes + 4 * i;
		nn = (double)p[0]*p[0] + (double)p[1]*p[1] + (double)p[2]*p[2];
		if (!(nn >= 0.25 && nn <= 4) || !(fabs (p[3]) <= CMO_RANGE))
			return false;
		d = fabs (p[3]) / sqrt (nn);	// the distance of the square's centre from the origin
		if (d > h->largest)
			h->largest = d;
	}
	h->half = 1;
	while (h->half < 4 * h->largest + CMO_MARGIN)
		h->half *= 2;

	for (i=0 ; i<h->numsides ; i++)
		if (!CMO_Side (h, i))
			return false;
	return h->numcorners > 0;
}

// the plane along n (rounded to float) at the brush's greatest extent along that float normal, rounded up
static void CMO_Plane (const cmohull_t *h, const double *n, cmoplane_t *out)
{
	int		i;
	double	d, most = 0, p[3];
	float	dist;

	for (i=0 ; i<3 ; i++)
		out->normal[i] = (float)n[i];
	for (i=0 ; i<3 ; i++)
		p[i] = out->normal[i];
	for (i=0 ; i<h->numcorners ; i++)
	{
		d = CMO_Dot (p, h->corners + 3 * i);
		if (i == 0 || d > most)
			most = d;
	}
	dist = (float)most;
	if (dist < most)
		dist = nextafterf (dist, INFINITY);
	out->dist = dist;

	// type and sign bits as a map plane's
	out->type = 5;
	if (fabs (p[0]) >= fabs (p[1]) && fabs (p[0]) >= fabs (p[2]))
		out->type = 3;
	else if (fabs (p[1]) >= fabs (p[2]))
		out->type = 4;
	out->signbits = 0;
	for (i=0 ; i<3 ; i++)
	{
		if (p[i] == 1 || p[i] == -1)
			out->type = i;
		if (p[i] < 0)
			out->signbits |= 1<<i;
	}
}

// the planes along n and along -n into out[0] and out[1]
static void CMO_PlanePair (const cmohull_t *h, const double *n, cmoplane_t *out)
{
	double	back[3];

	back[0] = -n[0];
	back[1] = -n[1];
	back[2] = -n[2];
	CMO_Plane (h, n, out);
	CMO_Plane (h, back, out + 1);
}

// the separating planes in their order: each box axis, then each box axis x edge direction, axis-major
static int CMO_Planes (const cmobody_t *body, const cmohull_t *h, cmoplane_t *out)
{
	int		a, e, i, count = 0;
	double	axis[3][3], n[3];

	for (a=0 ; a<3 ; a++)
	{
		for (i=0 ; i<3 ; i++)
			axis[a][i] = body->box.axis[a][i];
		CMO_PlanePair (h, axis[a], out + count);
		count += 2;
	}
	for (a=0 ; a<3 ; a++)
	{
		for (e=0 ; e<h->numdirs ; e++)
		{
			CMO_Cross (axis[a], h->dirs + 3 * e, n);
			if (CMO_Dot (n, n) < CMO_PARALLEL * CMO_PARALLEL)
				continue;
			CMO_Normalize (n);
			CMO_PlanePair (h, n, out + count);
			count += 2;
		}
	}
	return count;
}

/*
==================
CMO_ScratchDoubles

Two windings of numsides + 3 points, 2 * numsides corners and 3 * numsides edge directions, three doubles each
(INT32_MAX for a count past what an int holds)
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

/*
==================
CMO_Separate

The brush's corners from its planes: each side's square winding clipped by every other side, in double precision; the
windings' points merged into corners and their edges into directions; then the planes from them (CMO_Planes)
==================
*/
int CMO_Separate (const cmobody_t *body, const float *planes, int numsides, double *scratch, cmoplane_t *out)
{
	cmohull_t	h;

	if (numsides < 1)
		return -1;
	h.planes = planes;
	h.numsides = numsides;
	h.a = scratch;
	h.b = h.a + 3 * (numsides + 3);
	h.corners = h.b + 3 * (numsides + 3);
	h.dirs = h.corners + 3 * 2 * numsides;
	h.numcorners = h.numdirs = 0;
	if (!CMO_Hull (&h))
		return -1;
	return CMO_Planes (body, &h, out);
}
