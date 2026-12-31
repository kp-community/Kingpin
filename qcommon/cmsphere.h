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
// cmsphere.h: a sphere swept against one convex brush, the geometry alone: no engine state, no allocation and no
// trigonometry (cmodel.c walks the map and calls it for each brush). game/q_shared.h comes first: this header needs its
// types.
#ifndef CMSPHERE_H
#define CMSPHERE_H

#include "cmhull.h"

// a sphere's sweep
typedef struct
{
	vec3_t	start, end;		// the sphere's centre, from and to
	float	radius;			// above 0: a start or an end this far from the brush or nearer is inside it
	float	stop;			// how far before the surface the sweep stops (DIST_EPSILON)
} cmsweep_t;

// a sweep's answer against one brush
typedef struct
{
	qboolean	startout, getout;	// the start, the end is farther than radius from the brush
	qboolean	hit;				// the sweep comes within radius + stop of the brush while approaching it
	float		fraction;			// hit fraction along the sweep; below 0 when start is already within radius + stop
	int			face;				// the side whose face it meets, its plane the answer's; -1: an edge or a corner
	cmhplane_t	plane;				// when hit && face == -1: the plane touching the sphere at the contact
} cmsclip_t;

// whether p is behind every plane of the brush (numsides x (normal, dist)), or no more than CMH_EPSILON in front of
// one. Plane skip is not tested (-1: all are)
qboolean	CMS_Inside (const float *planes, int numsides, int skip, const vec3_t p);

// the sweep against the brush rounded by the radius: its faces moved out by it, its edges and corners rounded; scratch
// holds CMH_ScratchDoubles (numsides) doubles. false: the brush's corners cannot be found, or no side has a winding
qboolean	CMS_Clip (const cmsweep_t *sweep, const float *planes, int numsides, double *scratch, cmsclip_t *out);

// the sweep against a ball about centre; sweep->radius is the moving sphere's radius and the ball's together. out is as
// CMS_Clip gives it, with face -1: the plane passes through the contact, its normal from the ball's centre to the
// sweep's centre there. startout and getout say whether start and end lie farther than sweep->radius from centre
void		CMS_ClipBall (const cmsweep_t *sweep, const vec3_t centre, cmsclip_t *out);

#endif
