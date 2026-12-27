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
// no allocation and no trigonometry. Until the hull is built here, no brush has corners: CMH_Begin refuses every one.
#include "../game/q_shared.h"
#include "cmhull.h"

/*
==================
CMH_ScratchDoubles

Two windings of numsides + 3 points and 2 * numsides corners, three doubles each (INT32_MAX for a count past what an
int holds)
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
==================
*/
qboolean CMH_Begin (cmhull_t *h, const float *planes, int numsides, double *scratch)
{
	return false;
}

/*
==================
CMH_Side
==================
*/
int CMH_Side (cmhull_t *h, int side)
{
	return -1;
}

/*
==================
CMH_Plane
==================
*/
void CMH_Plane (const cmhull_t *h, const double *n, cmhplane_t *out)
{
	memset (out, 0, sizeof (*out));
}
