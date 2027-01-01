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
// cmsphere.c: a sphere swept against one convex brush, a ball, a segment or a parallelogram, the geometry alone (see
// cmsphere.h): no engine state, no allocation and no trigonometry.
#include "../game/q_shared.h"
#include "cmsphere.h"

// the start or the end of a sweep, and the brush's feature (a face, an edge or a corner) nearest to it so far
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
	qboolean	edge_inside;	// start is within reach of an edge: re-test once all corners are known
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

// p's distance in front of the plane moved out by the radius, computed in float exactly as the box clip computes it, so
// that both give the same bits
static float CMS_FaceDist (const float *plane, float radius, const vec3_t p)
{
	float	dist = plane[3] + radius;

	return DotProduct (p, plane) - dist;
}

// records an entry at fraction t when it is nearer than the one so far (a tie keeps the earlier one). face is the side
// entered, or -1 for an edge or a corner, which gives its normal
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

// keeps a feature at squared distance dist2 from end's point as its nearest so far, when it is nearer (a tie keeps the
// earlier one). face is its side, or -1 for an edge or a corner
static void CMS_KeepNearer (cmsend_t *end, double dist2, int face)
{
	if (end->inside || (end->dist2 >= 0 && dist2 >= end->dist2))
		return;
	end->dist2 = dist2;
	end->face = face;
}

/*
==================
CMS_Face

Tests one side's face. The sweep enters it when it starts in front of the plane moved out by the radius, approaches
it, and touches the plane within the face. Also keeps the face's distance from the start and from the end, where the
nearest point of its plane lies within the face.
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
			CMS_KeepNearer (&c->ends[j], d * d, side);
	}
}

/*
==================
CMS_BallRoot

Where a sweep enters a ball (or a cylinder, seen across its line): the smaller root t of a t^2 + 2 b t + cc = 0. a is
the travel's square, b the start's offset from the centre dotted with the travel, cc the offset's square less the
reach's. False when the sweep does not approach the centre (a or -b not above 0) or never comes within the reach.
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

// whether the whole brush lies behind the plane through q with unit normal n: no corner lies past q along n
static qboolean CMS_IsBrushBehind (const cmsclipping_t *c, const double *q, const double *n)
{
	double	e[3];
	int		i, j;

	for (i=0 ; i<c->hull.numcorners ; i++)
	{
		for (j=0 ; j<3 ; j++)
			e[j] = c->hull.corners[3 * i + j] - q[j];
		if (CMH_Dot (n, e) > 4 * CMH_EPSILON)
			return false;
	}
	return true;
}

// whether the whole brush lies behind the plane touching the edge at p + along * u with unit normal n
static qboolean CMS_EdgeBehind (const cmsclipping_t *c, const double *p, const double *u, double along, const double *n)
{
	double	q[3];
	int		i;

	for (i=0 ; i<3 ; i++)
		q[i] = p[i] + along * u[i];
	return CMS_IsBrushBehind (c, q, n);
}

// tests the edge that runs len from p along the unit u, as a cylinder of radius reach about its line. start_inside
// false: counts only when the start is outside the cylinder (setting edge_inside when inside). true: counts only when
// the start is inside it and the brush lies behind the touching plane at the nearest point on the edge
static void CMS_Cylinder (cmsclipping_t *c, const double *p, const double *u, double len, qboolean start_inside)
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
	if (start_inside ? cc > 0 : cc <= 0)
	{
		if (!start_inside)
			c->edge_inside = true;
		return;
	}
	for (i=0 ; i<3 ; i++)
		n[i] = m[i] + s * dm[i];
	CMH_Normalize (n);
	if (start_inside && !CMS_EdgeBehind (c, p, u, along, n))
		return;
	CMS_Enter (c, t, -1, n);
}

/*
==================
CMS_Edge

Tests the edge p to q, unless it is no longer than CMH_EPSILON: its cylinder (CMS_Cylinder), and in the first pass
(start_inside false) its distance from the start and from the end.
==================
*/
static void CMS_Edge (cmsclipping_t *c, const double *p, const double *q, qboolean start_inside)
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
	CMS_Cylinder (c, p, u, len, start_inside);
	if (start_inside)
		return;

	for (j=0 ; j<2 ; j++)
	{
		for (i=0 ; i<3 ; i++)
			m[i] = c->ends[j].p[i] - p[i];
		s = CMH_Dot (m, u);
		s = s < 0 ? 0 : s > len ? len : s;
		for (i=0 ; i<3 ; i++)
			m[i] -= s * u[i];
		CMS_KeepNearer (&c->ends[j], CMH_Dot (m, m), -1);
	}
}

// whether the corner p is the brush's nearest point to the start: no other corner lies on the start's side of it. m is
// the start less p
static qboolean CMS_IsNearest (const cmsclipping_t *c, const double *p, const double *m)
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

Tests the corner p as a ball of radius reach, entered while the sweep approaches it. start_inside false: it counts
only when the start is outside the ball. true: only when the start is inside it and p is the brush's nearest point to
the start, which is known once every corner is found.
==================
*/
static void CMS_Ball (cmsclipping_t *c, const double *p, qboolean start_inside)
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
	if (start_inside ? cc > 0 || !CMS_IsNearest (c, p, m) : cc <= 0)
		return;

	s = t > 0 ? t : 0;
	for (i=0 ; i<3 ; i++)
		n[i] = m[i] + s * c->move[i];
	CMH_Normalize (n);
	CMS_Enter (c, t, -1, n);
}

// tests the corner p of a winding: its ball, when the start is outside it, and its distance from the start and the end
static void CMS_Corner (cmsclipping_t *c, const double *p)
{
	double	m[3];
	int		i, j;

	CMS_Ball (c, p, false);
	for (j=0 ; j<2 ; j++)
	{
		for (i=0 ; i<3 ; i++)
			m[i] = c->ends[j].p[i] - p[i];
		CMS_KeepNearer (&c->ends[j], CMH_Dot (m, m), -1);
	}
}

// c ready for the sweep: nothing entered, and the start and the end inside when they are behind every plane
static void CMS_Begin (cmsclipping_t *c, const cmsweep_t *sweep)
{
	int		i, j;

	c->sweep = sweep;
	c->reach = (double)sweep->radius + sweep->stop;
	c->hit = false;
	c->edge_inside = false;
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

// whether the sphere at end's point p is clear of the brush: farther from it than the radius. Where the nearest feature
// is a face, the distance is the box clip's (CMS_FaceDist), so that both decide alike
static qboolean CMS_IsClear (const cmsclipping_t *c, const cmsend_t *end, const vec3_t p)
{
	float	radius = c->sweep->radius;

	if (end->inside)
		return false;
	if (end->face >= 0)
		return CMS_FaceDist (c->hull.planes + 4 * end->face, radius, p) > 0;
	return end->dist2 > (double)radius * radius;
}

// re-tests edges the sweep starts within reach of, now that every corner of the brush is known
static void CMS_EdgesInside (cmsclipping_t *c)
{
	int				side, k, count;
	const double	*w;

	for (side=0 ; side<c->hull.numsides ; side++)
	{
		count = CMH_Side (&c->hull, side);
		w = c->hull.a;
		for (k=0 ; k<count ; k++)
			CMS_Edge (c, w + 3 * k, w + 3 * ((k + 1) % count), true);
	}
}

// drops a curved entry (an edge's or a corner's) when the corners do not all lie behind its touching plane
static void CMS_DropUnsupported (cmsclipping_t *c)
{
	double	touch[3];
	int		i;

	if (!(c->hit && c->face < 0 && c->frac > 0))
		return;
	for (i=0 ; i<3 ; i++)
		touch[i] = c->ends[0].p[i] + c->frac * c->move[i] - c->reach * c->normal[i];
	if (!CMS_IsBrushBehind (c, touch, c->normal))
	{
		c->hit = false;
		c->frac = 1;
	}
}

/*
==================
CMS_Clip

Clips the sweep against the brush rounded by the sphere's radius, testing each side's face, edges and corners in order
so the nearest entry wins. Drops a curved entry when the brush does not lie wholly behind the touching plane.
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
			CMS_Edge (&c, w + 3 * k, w + 3 * ((k + 1) % count), false);
			CMS_Corner (&c, w + 3 * k);
		}
	}
	if (c.hull.numcorners == 0)
		return false;
	for (k=0 ; k<c.hull.numcorners ; k++)
		CMS_Ball (&c, c.hull.corners + 3 * k, true);
	if (c.edge_inside)
		CMS_EdgesInside (&c);
	CMS_DropUnsupported (&c);

	memset (out, 0, sizeof (*out));
	out->startout = CMS_IsClear (&c, &c.ends[0], sweep->start);
	out->getout = CMS_IsClear (&c, &c.ends[1], sweep->end);
	out->hit = c.hit;
	out->fraction = (float)c.frac;
	out->face = c.face;
	if (c.hit && c.face < 0)
		CMH_Plane (&c.hull, c.normal, &out->plane);
	return true;
}

// out gets the plane with unit normal n through the point at, as CMH_Plane gives it for a hull of that one point
static void CMS_PlaneThrough (double *at, const double *n, cmhplane_t *out)
{
	cmhull_t	point;

	memset (&point, 0, sizeof (point));
	point.corners = at;
	point.numcorners = 1;
	CMH_Plane (&point, n, out);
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
	double	m[3], e[3], move[3], n[3], at[3], reach, a, b, cc, t, s;
	int		i;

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
	CMS_PlaneThrough (at, n, &out->plane);
}

// the parallelogram's edge vectors u and v from its first corner, and n = u x v. false when it is narrower than
// CMH_EPSILON: its four edges then stand for it
static qboolean CMS_FaceAxes (const double *corners, double *u, double *v, double *n)
{
	double	uu, vv;
	int		i;

	for (i=0 ; i<3 ; i++)
	{
		u[i] = corners[3 + i] - corners[i];
		v[i] = corners[9 + i] - corners[i];
	}
	CMH_Cross (u, v, n);
	uu = CMH_Dot (u, u);
	vv = CMH_Dot (v, v);
	return CMH_Dot (n, n) > CMH_EPSILON * CMH_EPSILON * (uu > vv ? uu : vv);
}

// whether the point at w from the first corner lies over the parallelogram: its coordinates along u and v, taken by
// cross products, are both from 0 to 1
static qboolean CMS_IsOverFace (const double *u, const double *v, const double *n, const double *w)
{
	double	cross[3], nn = CMH_Dot (n, n), s, t;

	CMH_Cross (w, v, cross);
	s = CMH_Dot (cross, n) / nn;
	CMH_Cross (u, w, cross);
	t = CMH_Dot (cross, n) / nn;
	return s >= 0 && s <= 1 && t >= 0 && t <= 1;
}

/*
==================
CMS_FigureFace

Tests the parallelogram's face from the side of its plane the sweep starts on. The sweep enters it when it
approaches the plane and comes within the reach over the parallelogram: at a fraction below 0 when it starts
within the reach. The entry's side is 0, not -1, so CMS_DropUnsupported does not take it for an edge's or a corner's.
==================
*/
static void CMS_FigureFace (cmsclipping_t *c)
{
	const double	*corner = c->hull.corners;
	double			u[3], v[3], n[3], unit[3], w[3], q[3], len, h, d1, approach, f, t;
	int				side, i;

	if (!CMS_FaceAxes (corner, u, v, n))
		return;
	len = sqrt (CMH_Dot (n, n));
	for (i=0 ; i<3 ; i++)
		w[i] = c->ends[0].p[i] - corner[i];
	for (side=0 ; side<2 ; side++)
	{
		for (i=0 ; i<3 ; i++)
			unit[i] = (side ? -n[i] : n[i]) / len;
		h = CMH_Dot (w, unit);
		d1 = h - c->sweep->radius;
		approach = -CMH_Dot (c->move, unit);
		if (!(h > 0 && approach > 0))
			continue;
		f = (d1 - (double)c->sweep->stop) / approach;
		t = f > 0 ? f : 0;
		for (i=0 ; i<3 ; i++)
			q[i] = w[i] + t * c->move[i] - c->reach * unit[i];
		if (CMS_IsOverFace (u, v, n, q))
			CMS_Enter (c, f, 0, unit);
	}
}

// the squared distance from p to the segment a..b
static double CMS_SegmentDist2 (const double *p, const double *a, const double *b)
{
	double	e[3], m[3], len2, s = 0;
	int		i;

	for (i=0 ; i<3 ; i++)
	{
		e[i] = b[i] - a[i];
		m[i] = p[i] - a[i];
	}
	len2 = CMH_Dot (e, e);
	if (len2 > 0)
		s = CMH_Dot (m, e) / len2;
	s = s < 0 ? 0 : s > 1 ? 1 : s;
	for (i=0 ; i<3 ; i++)
		m[i] -= s * e[i];
	return CMH_Dot (m, m);
}

// the number of edges of a figure of numcorners corners: a segment has one
static int CMS_FigureEdges (int numcorners)
{
	return numcorners == 2 ? 1 : numcorners;
}

// the squared distance from p to the figure: its edges, and its face where p lies over it
static double CMS_FigureDist2 (const cmsclipping_t *c, const double *p)
{
	const double	*corners = c->hull.corners;
	int				count = c->hull.numcorners, i;
	double			u[3], v[3], n[3], w[3], d, best;

	best = CMS_SegmentDist2 (p, corners, corners + 3);
	for (i=1 ; i<CMS_FigureEdges (count) ; i++)
	{
		d = CMS_SegmentDist2 (p, corners + 3 * i, corners + 3 * ((i + 1) % count));
		best = d < best ? d : best;
	}
	if (count == 4 && CMS_FaceAxes (corners, u, v, n))
	{
		for (i=0 ; i<3 ; i++)
			w[i] = p[i] - corners[i];
		if (CMS_IsOverFace (u, v, n, w))
		{
			d = CMH_Dot (w, n);
			d = d * d / CMH_Dot (n, n);
			best = d < best ? d : best;
		}
	}
	return best;
}

// tests the figure's face, edges and corners in CMS_Clip's order: all of them with the start outside, then the
// corners with the start inside, then the edges with it inside
static void CMS_FigurePasses (cmsclipping_t *c)
{
	const double	*corners = c->hull.corners;
	int				count = c->hull.numcorners, i;

	if (count == 4)
		CMS_FigureFace (c);
	for (i=0 ; i<CMS_FigureEdges (count) ; i++)
		CMS_Edge (c, corners + 3 * i, corners + 3 * ((i + 1) % count), false);
	for (i=0 ; i<count ; i++)
		CMS_Ball (c, corners + 3 * i, false);
	for (i=0 ; i<count ; i++)
		CMS_Ball (c, corners + 3 * i, true);
	if (c->edge_inside)
		for (i=0 ; i<CMS_FigureEdges (count) ; i++)
			CMS_Edge (c, corners + 3 * i, corners + 3 * ((i + 1) % count), true);
}

/*
==================
CMS_FigureAnswer

Drops a curved entry when the figure does not lie wholly behind the touching plane, as CMS_Clip does, then writes the
answer. The start and the end are outside by their true distance; the plane is CMS_ClipBall's, through the figure's
point at the contact moved out by the radius.
==================
*/
static void CMS_FigureAnswer (cmsclipping_t *c, cmsclip_t *out)
{
	const double	radius = c->sweep->radius;
	double			through[3], d2[2], gap, s;
	int				i;

	for (i=0 ; i<2 ; i++)
		d2[i] = CMS_FigureDist2 (c, c->ends[i].p);
	CMS_DropUnsupported (c);

	memset (out, 0, sizeof (*out));
	out->startout = d2[0] > radius * radius;
	out->getout = d2[1] > radius * radius;
	out->hit = c->hit;
	out->fraction = (float)c->frac;
	out->face = -1;
	if (!c->hit)
		return;
	s = c->frac > 0 ? c->frac : 0;
	gap = c->frac > 0 ? c->reach : sqrt (d2[0]);
	for (i=0 ; i<3 ; i++)
		through[i] = c->ends[0].p[i] + s * c->move[i] + (radius - gap) * c->normal[i];
	CMS_PlaneThrough (through, c->normal, &out->plane);
}

// the sweep against the figure with these corners: a segment's two ends, or a parallelogram's four in order round it
static void CMS_ClipFigure (const cmsweep_t *sweep, double *corners, int numcorners, cmsclip_t *out)
{
	cmsclipping_t	c;

	memset (&c.hull, 0, sizeof (c.hull));
	c.hull.corners = corners;
	c.hull.numcorners = numcorners;
	CMS_Begin (&c, sweep);
	CMS_FigurePasses (&c);
	CMS_FigureAnswer (&c, out);
}

/*
==================
CMS_ClipSegment

The segment's two ends are the figure's corners, so the passes find the feature nearest to a start within reach.
==================
*/
void CMS_ClipSegment (const cmsweep_t *sweep, const vec3_t a, const vec3_t b, cmsclip_t *out)
{
	double	corners[6], e[3];
	int		i;

	for (i=0 ; i<3 ; i++)
	{
		corners[i] = a[i];
		corners[3 + i] = b[i];
		e[i] = corners[3 + i] - corners[i];
	}
	if (CMH_IsShort (e))
	{
		CMS_ClipBall (sweep, a, out);
		return;
	}
	CMS_ClipFigure (sweep, corners, 2, out);
}

/*
==================
CMS_ClipParallelogram

The four corners are the figure's, as the segment's two are, and the face is one more feature in the same passes. With
a side no longer than CMH_EPSILON it is the segment along its other side, and with both the ball about the corner.
==================
*/
void CMS_ClipParallelogram (const cmsweep_t *sweep, const vec3_t corner, const vec3_t u, const vec3_t v,
	cmsclip_t *out)
{
	double		corners[12], du[3], dv[3];
	qboolean	short_u, short_v;
	int			i;

	for (i=0 ; i<3 ; i++)
	{
		du[i] = u[i];
		dv[i] = v[i];
		corners[i] = corner[i];
		corners[3 + i] = corners[i] + u[i];
		corners[6 + i] = corners[3 + i] + v[i];
		corners[9 + i] = corners[i] + v[i];
	}
	short_u = CMH_IsShort (du);
	short_v = CMH_IsShort (dv);
	if (short_u && short_v)
	{
		CMS_ClipBall (sweep, corner, out);
		return;
	}
	if (short_u)
	{
		for (i=0 ; i<3 ; i++)
			corners[3 + i] = corners[9 + i];
	}
	CMS_ClipFigure (sweep, corners, short_u || short_v ? 2 : 4, out);
}
