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
// cl_dircore.c: an entity's direction as the scene draws it (cl_dircore.h, whose comments are its rules)

#include "cl_dircore.h"

// a stub until the drawing is written: no direction, and the parts at the entity's angles

qboolean CL_DirLerp (const entdir_t *prev, const entdir_t *current, float frac, float out[2])
{
	return false;
}

void CL_DirPartAngles (const vec3_t angles, const float dir[2], vec3_t out)
{
	VectorCopy (angles, out);
}
