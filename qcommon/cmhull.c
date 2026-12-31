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
// cmhull.c: a convex brush's windings and corners from its planes, the geometry alone (see cmhull.h): no engine state,
// no allocation and no trigonometry.
#include "../game/q_shared.h"
#include "cmhull.h"

#define	CMH_MARGIN		64.0			// a square's half side is at least this plus 4 x the farthest plane's distance
#define	CMH_MAX_DIST	16777216.0		// the farthest from the origin a brush's plane may be

/*
==================
CMH_ScratchDoubles

The doubles of scratch a hull needs: two windings of numsides + 3 points and 2 * numsides corners, three doubles a
point. INT32_MAX when that count does not fit an int.
==================
*/
int CMH_ScratchDoubles (int numsides)
{
	if (numsides > (INT32_MAX - 18) / 12)
		return INT32_MAX;
	return 12 * numsides + 18;
}

/*
==================
CMH_Begin

Checks the planes and sets the size of the squares that the sides' windings are cut from. Every square holds the ball
of radius half - largest about the origin, and every corner of the brush must lie inside that ball.
==================
*/
qboolean CMH_Begin (cmhull_t *h, const float *planes, int numsides, double *scratch)
{
	int		i;
	double	d, nn;
	const float	*p;

	if (numsides < 1)
		return false;
	h->planes = planes;
	h->numsides = numsides;
	h->a = scratch;
	h->b = h->a + 3 * (numsides + 3);
	h->corners = h->b + 3 * (numsides + 3);
	h->numcorners = 0;

	h->largest = 0;
	for (i=0 ; i<numsides ; i++)
	{
		p = planes + 4 * i;
		nn = (double)p[0]*p[0] + (double)p[1]*p[1] + (double)p[2]*p[2];
		if (!(nn >= 0.25 && nn <= 4) || !(fabs (p[3]) <= CMH_MAX_DIST))
			return false;
		d = fabs (p[3]) / sqrt (nn);	// the distance of the square's centre from the origin
		if (d > h->largest)
			h->largest = d;
	}
	h->half = 1;
	while (h->half < 4 * h->largest + CMH_MARGIN)
		h->half *= 2;
	return true;
}

/*
==================
CMH_Square

The square of half side h->half on the plane, centred on the point of the plane nearest the origin, as a winding of
four points into h->a
==================
*/
static void CMH_Square (cmhull_t *h, const float *plane)
{
	double	n[3], nn, along, frame[3][3];
	int		i, major = 0;

	for (i=0 ; i<3 ; i++)
		n[i] = plane[i];
	for (i=1 ; i<3 ; i++)
		if (fabs (n[i]) > fabs (n[major]))
			major = i;
	nn = CMH_Dot (n, n);

	// up is z, or x for a plane that faces along z, made square to the normal
	along = major == 2 ? n[0] / nn : n[2] / nn;
	for (i=0 ; i<3 ; i++)
		frame[2][i] = -n[i] * along;
	frame[2][major == 2 ? 0 : 2] += 1;
	CMH_Normalize (frame[2]);
	CMH_Cross (frame[2], n, frame[1]);
	CMH_Normalize (frame[1]);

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
CMH_Clip

Clips the winding in (count points) to the part behind the plane and writes it to out, which holds up to room points.
A point within CMH_EPSILON of the plane is on it and kept. Returns the number of points written, or -1 when they do
not fit.
==================
*/
static int CMH_Clip (const double *in, int count, const float *plane, double *out, int room)
{
	int				i, j, n = 0;
	double			d1, d2, t;
	const double	*p, *q;

	for (i=0 ; i<count ; i++)
	{
		p = in + 3 * i;
		q = in + 3 * ((i + 1) % count);
		d1 = CMH_PlaneDist (plane, p);
		d2 = CMH_PlaneDist (plane, q);
		if (d1 <= CMH_EPSILON)
		{
			if (n == room)
				return -1;
			for (j=0 ; j<3 ; j++)
				out[3 * n + j] = p[j];
			n++;
		}
		if ((d1 > CMH_EPSILON && d2 < -CMH_EPSILON) || (d1 < -CMH_EPSILON && d2 > CMH_EPSILON))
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

// adds p to the corners, unless one already lies within CMH_EPSILON of it along each axis; false when there is no room
static qboolean CMH_AddCorner (cmhull_t *h, const double *p)
{
	int		i;
	double	*c;

	for (i=0 ; i<h->numcorners ; i++)
	{
		c = h->corners + 3 * i;
		if (fabs (c[0] - p[0]) <= CMH_EPSILON && fabs (c[1] - p[1]) <= CMH_EPSILON && fabs (c[2] - p[2]) <= CMH_EPSILON)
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

// whether a point of the winding lies outside the ball every square holds (radius half - largest): the brush is open
// or too large
static qboolean CMH_Outside (const cmhull_t *h, const double *w, int count)
{
	int		i;
	double	r = h->half - h->largest - CMH_EPSILON;

	for (i=0 ; i<count ; i++)
		if (CMH_Dot (w + 3 * i, w + 3 * i) >= r * r)
			return true;
	return false;
}

/*
==================
CMH_Side

The winding of one side: its square clipped by every other side, its points added to the corners
==================
*/
int CMH_Side (cmhull_t *h, int side)
{
	double	*swap;
	int		i, count = 4;

	CMH_Square (h, h->planes + 4 * side);
	for (i=0 ; i<h->numsides && count > 0 ; i++)
	{
		if (i == side)
			continue;
		count = CMH_Clip (h->a, count, h->planes + 4 * i, h->b, h->numsides + 3);
		if (count < 0)
			return -1;
		swap = h->a;
		h->a = h->b;
		h->b = swap;
	}
	if (CMH_Outside (h, h->a, count))
		return -1;

	for (i=0 ; i<count ; i++)
		if (!CMH_AddCorner (h, h->a + 3 * i))
			return -1;
	return count;
}

/*
==================
CMH_PlaneBits

A plane's type and sign bits from its normal: type 0 to 2 for a normal along that axis, else 3 to 5 by its largest
component; signbits has a bit for each negative component
==================
*/
void CMH_PlaneBits (const float *normal, byte *type, byte *signbits)
{
	int		i;

	*type = 5;
	if (fabs (normal[0]) >= fabs (normal[1]) && fabs (normal[0]) >= fabs (normal[2]))
		*type = 3;
	else if (fabs (normal[1]) >= fabs (normal[2]))
		*type = 4;
	*signbits = 0;
	for (i=0 ; i<3 ; i++)
	{
		if (normal[i] == 1 || normal[i] == -1)
			*type = i;
		if (normal[i] < 0)
			*signbits |= 1<<i;
	}
}

/*
==================
CMH_Plane

The plane along n (rounded to float) at the brush's greatest extent along that float normal, rounded up
==================
*/
void CMH_Plane (const cmhull_t *h, const double *n, cmhplane_t *out)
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
		d = CMH_Dot (p, h->corners + 3 * i);
		if (i == 0 || d > most)
			most = d;
	}
	dist = (float)most;
	if (dist < most)
		dist = nextafterf (dist, INFINITY);
	out->dist = dist;
	CMH_PlaneBits (out->normal, &out->type, &out->signbits);
}
