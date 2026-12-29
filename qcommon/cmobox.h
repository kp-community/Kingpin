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
// types. cmobox_t is a plain record that other code of the same level (movement, the movement modules' bridge) names
// without calling anything here.
#ifndef CMOBOX_H
#define CMOBOX_H

#include "cmhull.h"

// a box with axes of its own: the box's own axes in the frame it is traced in, unit length, at right angles, and the
// box about its origin along them
typedef struct cmobox_s
{
	vec3_t	axis[3];		// the box's own axes in the frame: unit length, at right angles
	vec3_t	mins, maxs;		// the box about its origin along axis[0..2]; mins[i] <= maxs[i]
} cmobox_t;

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

// the entity frame for angles (pitch, yaw, roll in degrees): axis[0] forward, axis[1] left, axis[2] up, where forward
// and up are those of AngleVectors (pitch, yaw, -roll) and left is minus its right: positive pitch turns forward down,
// positive roll raises the right side (the frame a model is drawn in; AngleVectors (angles), by which brush models
// collide, rolls the other way)
void	CMO_EntityAxes (const vec3_t angles, vec3_t axis[3]);

// the least normal . p over the box's corners p, from the box's origin: t[i] = normal . axis[i]; the pick is maxs[i]
// where t[i] < 0, else mins[i]; the answer is DotProduct (pick, t), the box clip's own form taken in the box's frame
float	CMO_Low (const cmobody_t *body, const vec3_t normal);

// the doubles of scratch CMO_Separate needs for a brush of numsides sides
int		CMO_ScratchDoubles (int numsides);

// the most planes CMO_Separate can write for a brush of numsides sides: 6 + 18 * numsides
int		CMO_MaxPlanes (int numsides);

// the planes that separate the box from a brush, written to out: planes holds numsides x (normal, dist), the brush
// behind each; scratch holds CMO_ScratchDoubles (numsides) doubles and out CMO_MaxPlanes (numsides) planes. Returns the
// planes written, in a fixed order (the box's axes, then each box axis x an edge direction, axis-major, each +n then
// -n), or -1 when the brush's corners cannot be found (no volume, a corner at the edge of the range it searches, more
// corners than 2 * numsides): the caller then clips by the brush's own planes alone
int		CMO_Separate (const cmobody_t *body, const float *planes, int numsides, double *scratch, cmhplane_t *out);

#endif
