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
// cmobox.h: an oriented box swept against one convex brush, the geometry alone: no engine state, no allocation and no
// trigonometry (cmodel.c walks the map and calls it for each brush). game/q_shared.h comes first: this header needs its
// types. cmobox_t, cmsegment_t and cmshape_t are plain records that other code of the same level (movement, the
// movement modules' bridge) names without calling anything here.
#ifndef CMOBOX_H
#define CMOBOX_H

#include "cmhull.h"

// a box with axes of its own, in the frame it is traced in
typedef struct cmobox_s
{
	vec3_t	axis[3];		// the box's own axes in the frame: unit length, at right angles
	vec3_t	mins, maxs;		// the box about its origin along axis[0..2]; mins[i] <= maxs[i]
} cmobox_t;

// a segment's two ends, in the frame its shape is traced in
typedef struct
{
	vec3_t	a, b;
} cmsegment_t;				// a plain record, as cmshape_t

// a shape swept by CM_ShapeTrace: a box with axes of its own, a sphere, or a capsule
typedef struct
{
	const cmobox_t		*box;		// a box with axes of its own; NULL: a sphere or a capsule
	float				radius;		// with box NULL: the radius about the moving point or the segment, 0 or more
	const cmsegment_t	*segment;	// with box NULL: a capsule's segment, its ends measured from the moving point;
									// NULL: a sphere
} cmshape_t;

// a box ready to be clipped: the box and its bounds along the frame's axes
typedef struct
{
	cmobox_t	box;
	vec3_t		bounds[2];	// mins and maxs along the frame's axes, about the origin (the same corner picks as CMO_Low)
} cmobody_t;

// body gets a copy of box and its bounds along the frame's axes, each from CMO_Low, so the bounds and the clip agree
void	CMO_Body (const cmobox_t *box, cmobody_t *body);

// box gets identity axes and mins..maxs: an upright box as a box with axes of its own
void	CMO_Upright (cmobox_t *box, const vec3_t mins, const vec3_t maxs);

// a swept shape's bounds about its moving point, along the axes of the frame it is traced in
void	CMO_ShapeBounds (const cmshape_t *shape, vec3_t mins, vec3_t maxs);

// the entity frame for angles (pitch, yaw, roll in degrees), the frame a model is drawn in: axis[0] forward, axis[1]
// left, axis[2] up. Positive pitch turns forward down and positive roll raises the right side; AngleVectors (angles),
// by which brush models collide, rolls the other way
void	CMO_EntityAxes (const vec3_t angles, vec3_t axis[3]);

// the least normal . p over the box's corners p, from the box's origin. The corner is picked in the box's frame as the
// box clip picks its own, so for a box along the frame's axes the two give the same bits (the sign of a zero aside)
float	CMO_Low (const cmobody_t *body, const vec3_t normal);

// the doubles of scratch CMO_Separate needs for a brush of numsides sides
int		CMO_ScratchDoubles (int numsides);

// the most planes CMO_Separate can write for a brush of numsides sides: 6 + 18 * numsides
int		CMO_MaxPlanes (int numsides);

// writes the planes that separate the box from a brush to out, in a fixed order, and returns how many. planes holds
// numsides x (normal, dist), the brush behind each; scratch holds CMO_ScratchDoubles (numsides) doubles and out
// CMO_MaxPlanes (numsides) planes. -1: the brush's corners cannot be found; the caller then clips by its own planes
int		CMO_Separate (const cmobody_t *body, const float *planes, int numsides, double *scratch, cmhplane_t *out);

// the most planes CMO_SeparateSegment writes for a brush of numsides sides: 2 + 6 * numsides (INT32_MAX past an int)
int		CMO_SegmentMaxPlanes (int numsides);

// CMO_Separate for a segment, a box with length along its first axis only: writes the planes whose normals are that
// axis and its cross products with the brush's edge directions, +n then -n, in a fixed order, at most
// CMO_SegmentMaxPlanes (numsides); scratch as CMO_Separate's. -1 when the brush's corners cannot be found
int		CMO_SeparateSegment (const cmobody_t *body, const float *planes, int numsides, double *scratch,
						cmhplane_t *out);

#endif
