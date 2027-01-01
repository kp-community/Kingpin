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
// cmhull.h: a convex brush's windings and corners from its planes, the geometry alone: no engine state, no allocation
// and no trigonometry (the oriented box's clip, cmobox.c, and the sphere's, cmsphere.c, build on it).
// game/q_shared.h comes first: this header needs its types.
#ifndef CMHULL_H
#define CMHULL_H

#define	CMH_EPSILON		(1.0 / 1024)	// a point this near a plane is on it; corners this near are one

// a plane of a brush's hull: one that touches the brush where a shape meets its edge or corner
typedef struct
{
	vec3_t	normal;			// unit length
	float	dist;			// the brush's greatest extent along normal: it lies at or behind the plane
	byte	type, signbits;	// as a map plane's (0 to 2 axial, 3 to 5 by the largest component)
} cmhplane_t;

// a brush's windings and corners, found in a caller's scratch
typedef struct
{
	const float	*planes;	// numsides x (normal, dist)
	int			numsides;
	double		half;		// half the side of each side's square, a power of two
	double		largest;	// the farthest centre of a square from the origin
	double		*a, *b;		// the winding being clipped and the one it is clipped into: numsides + 3 points each
	double		*corners;	// the corners found so far, merged within CMH_EPSILON: at most 2 * numsides
	int			numcorners;
} cmhull_t;

// the double vector arithmetic of the hull and the shapes' clips

static inline double CMH_Dot (const double *a, const double *b)
{
	return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

// whether the run d (a segment's or an edge's) is no longer than CMH_EPSILON; a run that is not a number is short
static inline qboolean CMH_IsShort (const double *d)
{
	return !(CMH_Dot (d, d) > CMH_EPSILON * CMH_EPSILON);
}

// p's distance in front of the plane (normal, dist)
static inline double CMH_PlaneDist (const float *plane, const double *p)
{
	return plane[0]*p[0] + plane[1]*p[1] + plane[2]*p[2] - plane[3];
}

static inline void CMH_Cross (const double *a, const double *b, double *c)
{
	c[0] = a[1]*b[2] - a[2]*b[1];
	c[1] = a[2]*b[0] - a[0]*b[2];
	c[2] = a[0]*b[1] - a[1]*b[0];
}

// v scaled to unit length; caller ensures non-zero
static inline void CMH_Normalize (double *v)
{
	double	len = sqrt (CMH_Dot (v, v));

	v[0] /= len;
	v[1] /= len;
	v[2] /= len;
}

// the doubles of scratch a hull of numsides sides needs: two windings and the corners, 12 * numsides + 18 (INT32_MAX
// for a count past what an int holds)
int			CMH_ScratchDoubles (int numsides);

// prepares h to find the corners of a brush. planes holds numsides x (normal, dist), with the brush behind each plane;
// scratch holds CMH_ScratchDoubles (numsides) doubles. false: no sides, a normal far from unit length, or a plane too
// far from the origin
qboolean	CMH_Begin (cmhull_t *h, const float *planes, int numsides, double *scratch);

// cuts side's winding into h->a (its square clipped by every other side) and adds its points to the corners. Returns
// the number of points (0: none), or -1 when a point lies outside the ball every square holds or the corners overflow
int			CMH_Side (cmhull_t *h, int side);

// the plane along n (rounded to float) at the brush's greatest extent over h's corners, rounded up
void		CMH_Plane (const cmhull_t *h, const double *n, cmhplane_t *out);

// the type and sign bits of a plane along normal, as a map plane's
void		CMH_PlaneBits (const float *normal, byte *type, byte *signbits);

#endif
