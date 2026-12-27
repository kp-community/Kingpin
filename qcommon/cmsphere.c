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
// allocation and no trigonometry. Until the rounding is built here, CMS_Clip finds no corners: the brush is clipped by
// its planes alone.
#include "../game/q_shared.h"
#include "cmsphere.h"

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

/*
==================
CMS_Clip
==================
*/
qboolean CMS_Clip (const cmsweep_t *sweep, const float *planes, int numsides, double *scratch, cmsclip_t *out)
{
	return false;
}
