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
// cmsphere.c: a sphere swept against one convex brush, the geometry alone (see cmsphere.h): no engine state, no
// allocation and no trigonometry.
#include "../game/q_shared.h"
#include "cmsphere.h"

// the start or the end of a sweep, and the brush's nearest feature to it found so far
typedef struct
{
	double		p[3];
	qboolean	inside;		// behind every plane: no distance from the brush
	double		dist2;		// the nearest feature's squared distance (-1: none yet)
	int			face;		// that feature's side when it is a face, else -1
} cmsend_t;

// a clip of one brush in progress
typedef struct
{
	const cmsweep_t	*sweep;
	cmhull_t	hull;
	double		move[3];	// the travel from the start to the end
	double		reach;		// radius + stop: how near the centre comes to the brush at an entry
	cmsend_t	ends[2];	// the start and the end
	qboolean	hit;
	double		frac;		// the nearest entry counted so far
	int			face;		// its side for a face, else -1
	double		normal[3];	// for an edge or a corner: from the feature to the centre at the entry, unit length
} cmsclipping_t;

/*
==================
CMS_Inside
==================
*/
qboolean CMS_Inside (const float *planes, int numsides, int skip, const vec3_t p)
{
	int		i;
	double	q[3];

	for (i=0 ; i<3 ; i++)
		q[i] = p[i];
	for (i=0 ; i<numsides ; i++)
		if (i != skip && CMH_PlaneDist (planes + 4 * i, q) > CMH_EPSILON)
			return false;
	return true;
}

// p's distance in front of the plane moved out by the radius, in float with the statements of the box clip's first pass
static float CMS_FaceDist (const float *plane, float radius, const vec3_t p)
{
	float	dist = plane[3] + radius;

	return DotProduct (p, plane) - dist;
}

// an entry at fraction t, with its side (a face) or -1 and its normal (an edge or a corner); a later one replaces the
// one so far only when strictly nearer
static void CMS_Enter (cmsclipping_t *c, double t, int face, const double *normal)
{
	int		i;

	if (t > 1 || (c->hit && t >= c->frac))
		return;
	c->hit = true;
	c->frac = t;
	c->face = face;
	if (normal)
		for (i=0 ; i<3 ; i++)
			c->normal[i] = normal[i];
}

// dist2 the squared distance of a feature from end's point: the nearest so far when strictly nearer
static void CMS_Near (cmsend_t *end, double dist2, int face)
{
	if (end->inside || (end->dist2 >= 0 && dist2 >= end->dist2))
		return;
	end->dist2 = dist2;
	end->face = face;
}

/*
==================
CMS_Face

A side's face: the plane moved out by the radius, entered in front of it (d1 > 0) while approaching, with the touched
point on the brush's face; and the face's distance from the start and the end where their feet lie on it
==================
*/
static void CMS_Face (cmsclipping_t *c, int side)
{
	const cmsweep_t	*sw = c->sweep;
	const float		*plane = c->hull.planes + 4 * side;
	float			d1, d2, f, t, reach = sw->radius + sw->stop;
	double			d;
	vec3_t			q;
	int				i, j;

	d1 = CMS_FaceDist (plane, sw->radius, sw->start);
	d2 = CMS_FaceDist (plane, sw->radius, sw->end);
	if (d1 > 0 && d1 > d2)
	{
		f = (d1 - (double)sw->stop) / (d1 - d2);
		t = f > 0 ? f : 0;
		for (i=0 ; i<3 ; i++)
			q[i] = sw->start[i] + t * (sw->end[i] - sw->start[i]) - reach * plane[i];
		if (CMS_Inside (c->hull.planes, c->hull.numsides, side, q))
			CMS_Enter (c, f, side, NULL);
	}

	for (j=0 ; j<2 ; j++)
	{
		d = CMH_PlaneDist (plane, c->ends[j].p);
		if (d <= 0)
			continue;
		for (i=0 ; i<3 ; i++)
			q[i] = (float)(c->ends[j].p[i] - d * plane[i]);
		if (CMS_Inside (c->hull.planes, c->hull.numsides, side, q))
			CMS_Near (&c->ends[j], d * d, side);
	}
}

/*
==================
CMS_BallRoot

Where a sweep enters a ball (or a cylinder, a ball across its line): the smaller root t of a t^2 + 2 b t + cc = 0, with
a the travel's square, b the start's offset from the centre dotted with the travel and cc the offset's square less the
reach's, as cc / (-b + sqrt (b^2 - a cc)). False when the sweep does not approach the centre (a or -b not above 0) or
never comes within the reach
==================
*/
static qboolean CMS_BallRoot (double a, double b, double cc, double *t)
{
	double	disc = b * b - a * cc;

	if (!(a > 0 && b < 0 && disc >= 0))
		return false;
	*t = cc / (-b + sqrt (disc));
	return true;
}

// the cylinder of radius reach about the line through p along u: entered while approaching it, where the line's
// nearest point to the centre lies within len of p along u
static void CMS_Cylinder (cmsclipping_t *c, const double *p, const double *u, double len)
{
	double	m[3], dm[3], n[3], along, du, a, b, cc, t, s;
	int		i;

	// the start and the travel with the line's direction taken out
	for (i=0 ; i<3 ; i++)
		m[i] = c->ends[0].p[i] - p[i];
	along = CMH_Dot (m, u);
	du = CMH_Dot (c->move, u);
	for (i=0 ; i<3 ; i++)
	{
		m[i] -= along * u[i];
		dm[i] = c->move[i] - du * u[i];
	}
	a = CMH_Dot (dm, dm);
	b = CMH_Dot (m, dm);
	cc = CMH_Dot (m, m) - c->reach * c->reach;
	if (!CMS_BallRoot (a, b, cc, &t))
		return;

	s = t > 0 ? t : 0;
	if (along + s * du < 0 || along + s * du > len)
		return;
	for (i=0 ; i<3 ; i++)
		n[i] = m[i] + s * dm[i];
	CMH_Normalize (n);
	CMS_Enter (c, t, -1, n);
}

/*
==================
CMS_Edge

The edge p to q, when it is longer than CMH_EPSILON: its cylinder (CMS_Cylinder), and its distance from the start and
the end
==================
*/
static void CMS_Edge (cmsclipping_t *c, const double *p, const double *q)
{
	double	u[3], m[3], len, s;
	int		i, j;

	for (i=0 ; i<3 ; i++)
		u[i] = q[i] - p[i];
	if (CMH_Dot (u, u) <= CMH_EPSILON * CMH_EPSILON)
		return;
	len = sqrt (CMH_Dot (u, u));
	for (i=0 ; i<3 ; i++)
		u[i] /= len;
	CMS_Cylinder (c, p, u, len);

	for (j=0 ; j<2 ; j++)
	{
		for (i=0 ; i<3 ; i++)
			m[i] = c->ends[j].p[i] - p[i];
		s = CMH_Dot (m, u);
		s = s < 0 ? 0 : s > len ? len : s;
		for (i=0 ; i<3 ; i++)
			m[i] -= s * u[i];
		CMS_Near (&c->ends[j], CMH_Dot (m, m), -1);
	}
}

// whether p is the brush's nearest point to the start: no corner lies beyond it as seen from the start
static qboolean CMS_Nearest (const cmsclipping_t *c, const double *p, const double *m)
{
	int		i, j;
	double	e[3];

	for (i=0 ; i<c->hull.numcorners ; i++)
	{
		for (j=0 ; j<3 ; j++)
			e[j] = c->hull.corners[3 * i + j] - p[j];
		if (CMH_Dot (m, e) > 0)
			return false;
	}
	return true;
}

/*
==================
CMS_Ball

The corner p: the ball of radius reach about it, entered while approaching it. held false: a ball that does not hold
the start; true: one that does, counted only when p is the brush's nearest point to the start (every corner is found
by then)
==================
*/
static void CMS_Ball (cmsclipping_t *c, const double *p, qboolean held)
{
	double	m[3], n[3], a, b, cc, t, s;
	int		i;

	for (i=0 ; i<3 ; i++)
		m[i] = c->ends[0].p[i] - p[i];
	a = CMH_Dot (c->move, c->move);
	b = CMH_Dot (m, c->move);
	cc = CMH_Dot (m, m) - c->reach * c->reach;
	if (!CMS_BallRoot (a, b, cc, &t))
		return;
	if (held ? cc > 0 || !CMS_Nearest (c, p, m) : cc <= 0)
		return;

	s = t > 0 ? t : 0;
	for (i=0 ; i<3 ; i++)
		n[i] = m[i] + s * c->move[i];
	CMH_Normalize (n);
	CMS_Enter (c, t, -1, n);
}

// the corner p of a winding: its ball when that does not hold the start, and its distance from the start and the end
static void CMS_Corner (cmsclipping_t *c, const double *p)
{
	double	m[3];
	int		i, j;

	CMS_Ball (c, p, false);
	for (j=0 ; j<2 ; j++)
	{
		for (i=0 ; i<3 ; i++)
			m[i] = c->ends[j].p[i] - p[i];
		CMS_Near (&c->ends[j], CMH_Dot (m, m), -1);
	}
}

// c ready for the sweep: nothing entered, and the start and the end inside when they are behind every plane
static void CMS_Begin (cmsclipping_t *c, const cmsweep_t *sweep)
{
	int		i, j;

	c->sweep = sweep;
	c->reach = (double)sweep->radius + sweep->stop;
	c->hit = false;
	c->frac = 1;
	c->face = -1;
	for (i=0 ; i<3 ; i++)
	{
		c->ends[0].p[i] = sweep->start[i];
		c->ends[1].p[i] = sweep->end[i];
		c->move[i] = c->ends[1].p[i] - c->ends[0].p[i];
	}
	for (j=0 ; j<2 ; j++)
	{
		c->ends[j].dist2 = -1;
		c->ends[j].face = -1;
		c->ends[j].inside = true;
		for (i=0 ; i<c->hull.numsides ; i++)
			if (CMH_PlaneDist (c->hull.planes + 4 * i, c->ends[j].p) > 0)
				c->ends[j].inside = false;
	}
}

// whether end's point is farther than the radius from the brush; where its nearest feature is a face, as the first
// pass decides it
static qboolean CMS_Out (const cmsclipping_t *c, const cmsend_t *end, const vec3_t p)
{
	float	radius = c->sweep->radius;

	if (end->inside)
		return false;
	if (end->face >= 0)
		return CMS_FaceDist (c->hull.planes + 4 * end->face, radius, p) > 0;
	return end->dist2 > (double)radius * radius;
}

// whether the plane that touches the sphere at the entry counted holds the brush behind it: no corner farther along
// the normal than the point touched
static qboolean CMS_Supports (const cmsclipping_t *c)
{
	double	q[3], e[3];
	int		i, j;

	for (j=0 ; j<3 ; j++)
		q[j] = c->ends[0].p[j] + c->frac * c->move[j] - c->reach * c->normal[j];
	for (i=0 ; i<c->hull.numcorners ; i++)
	{
		for (j=0 ; j<3 ; j++)
			e[j] = c->hull.corners[3 * i + j] - q[j];
		if (CMH_Dot (c->normal, e) > 4 * CMH_EPSILON)
			return false;
	}
	return true;
}

/*
==================
CMS_Clip

Each side in the brush's order: its winding (CMH_Side), its face, then for each point of the winding the edge to the
next point and the corner. The nearest entry wins, the first in that order on a tie; the balls that hold the start
come last, when every corner is known. An edge's or a corner's entry after the start whose touching plane does not hold
the brush behind it (a sphere sliding along an edge past its end) is no entry.
==================
*/
qboolean CMS_Clip (const cmsweep_t *sweep, const float *planes, int numsides, double *scratch, cmsclip_t *out)
{
	cmsclipping_t	c;
	int				side, k, count;
	const double	*w;

	if (!CMH_Begin (&c.hull, planes, numsides, scratch))
		return false;
	CMS_Begin (&c, sweep);
	for (side=0 ; side<numsides ; side++)
	{
		count = CMH_Side (&c.hull, side);
		if (count < 0)
			return false;
		CMS_Face (&c, side);
		w = c.hull.a;
		for (k=0 ; k<count ; k++)
		{
			CMS_Edge (&c, w + 3 * k, w + 3 * ((k + 1) % count));
			CMS_Corner (&c, w + 3 * k);
		}
	}
	if (c.hull.numcorners == 0)
		return false;
	for (k=0 ; k<c.hull.numcorners ; k++)
		CMS_Ball (&c, c.hull.corners + 3 * k, true);
	if (c.hit && c.face < 0 && c.frac > 0 && !CMS_Supports (&c))
	{
		c.hit = false;
		c.frac = 1;
	}

	memset (out, 0, sizeof (*out));
	out->startout = CMS_Out (&c, &c.ends[0], sweep->start);
	out->getout = CMS_Out (&c, &c.ends[1], sweep->end);
	out->hit = c.hit;
	out->fraction = (float)c.frac;
	out->face = c.face;
	if (c.hit && c.face < 0)
		CMH_Plane (&c.hull, c.normal, &out->plane);
	return true;
}

/*
==================
CMS_ClipBall

The ball's entry is CMS_Ball's for a corner at its centre (CMS_BallRoot, with the reach radius + stop); the plane is
CMH_Plane's for a hull of one point, the ball's point along the normal
==================
*/
void CMS_ClipBall (const cmsweep_t *sweep, const vec3_t centre, cmsclip_t *out)
{
	cmhull_t	point;
	double		m[3], e[3], move[3], n[3], at[3], reach, a, b, cc, t, s;
	int			i;

	reach = (double)sweep->radius + sweep->stop;
	for (i=0 ; i<3 ; i++)
	{
		m[i] = (double)sweep->start[i] - centre[i];
		e[i] = (double)sweep->end[i] - centre[i];
		move[i] = (double)sweep->end[i] - sweep->start[i];
	}

	memset (out, 0, sizeof (*out));
	out->startout = CMH_Dot (m, m) > (double)sweep->radius * sweep->radius;
	out->getout = CMH_Dot (e, e) > (double)sweep->radius * sweep->radius;
	out->fraction = 1;
	out->face = -1;

	a = CMH_Dot (move, move);
	b = CMH_Dot (m, move);
	cc = CMH_Dot (m, m) - reach * reach;
	if (!CMS_BallRoot (a, b, cc, &t) || t > 1)
		return;

	out->hit = true;
	out->fraction = (float)t;
	s = t > 0 ? t : 0;
	for (i=0 ; i<3 ; i++)
		n[i] = m[i] + s * move[i];
	CMH_Normalize (n);
	for (i=0 ; i<3 ; i++)
		at[i] = centre[i] + sweep->radius * n[i];
	memset (&point, 0, sizeof (point));
	point.corners = at;
	point.numcorners = 1;
	CMH_Plane (&point, n, &out->plane);
}
