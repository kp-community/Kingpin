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
CMO_ScratchDoubles
==================
*/
int CMO_ScratchDoubles (int numsides)
{
	return 0;
}

/*
==================
CMO_MaxPlanes
==================
*/
int CMO_MaxPlanes (int numsides)
{
	return 0;
}

/*
==================
CMO_Separate

Finds no corners yet: the caller clips by the brush's own planes alone
==================
*/
int CMO_Separate (const cmobody_t *body, const float *planes, int numsides, double *scratch, cmoplane_t *out)
{
	return -1;
}
