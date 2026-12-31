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
/*
 * entdir.h: an entity's direction (game/kp_entity.h) as the server keeps it and the client draws it. Pure: no engine
 * state.
 */
#ifndef QCOMMON_ENTDIR_H
#define QCOMMON_ENTDIR_H

#include <math.h>
#include "../game/q_shared.h"

typedef struct
{
	qboolean	set;			// the entity has a direction
	float		angles[2];		// [PITCH] and [YAW], degrees from -180 to 180
} entdir_t;

// a finite angle taken to -180 up to, not including, 180
static inline float DirAngleReduced (float angle)
{
	angle = fmodf (angle, 360);
	if (angle >= 180)
		return angle - 360;
	if (angle < -180)
		return angle + 360;
	return angle;
}

#endif
