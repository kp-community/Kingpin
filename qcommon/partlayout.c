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
// partlayout.c: an entity's part layout, its rules and its text (partlayout.h, whose comments are its rules)

#include <math.h>
#include "partlayout.h"

// a finite value from -bound to bound
static qboolean PL_Within (float v, float bound)
{
	return isfinite (v) && v >= -bound && v <= bound;
}

// a clamp: both ends within bound, the min not above the max
static qboolean PL_ClampValid (float min, float max, float bound)
{
	return PL_Within (min, bound) && PL_Within (max, bound) && min <= max;
}

// one group's values, its mask apart: the turn, the frame rule and the frame at or below their largest, the factors,
// clamps, pivot and offset finite and within their bounds
static qboolean PL_GroupValues (const partgroup_t *g)
{
	int		i;

	if (g->turn > PL_TURN_DIRECTION || g->frame_rule > PL_FRAME_FIXED || g->frame > PL_MAX_FRAME)
		return false;
	if (!PL_Within (g->yaw_factor, PL_MAX_FACTOR) || !PL_Within (g->pitch_factor, PL_MAX_FACTOR))
		return false;
	if (!PL_ClampValid (g->yaw_min, g->yaw_max, 180) || !PL_ClampValid (g->pitch_min, g->pitch_max, 90))
		return false;
	for (i = 0; i < 3; i++)
		if (!PL_Within (g->pivot[i], PL_MAX_LENGTH) || !PL_Within (g->offset[i], PL_MAX_LENGTH))
			return false;
	return true;
}

qboolean PL_GroupsValid (const partgroup_t *groups, int count)
{
	unsigned	held = 0;		// the parts the groups before have named
	int			i;

	if (count < 1 || count > PL_MAX_GROUPS)
		return false;
	for (i = 0; i < count; i++)
	{
		if (!groups[i].parts || (groups[i].parts & ~PL_PART_ALL) || (groups[i].parts & held))
			return false;
		if (!PL_GroupValues (&groups[i]))
			return false;
		held |= groups[i].parts;
	}
	return true;
}

int PL_LayoutText (const partgroup_t *groups, int count, char *text, size_t size)
{
	return 0;
}

int PL_ParseLayout (const char *text, size_t n, partgroup_t groups[PL_MAX_GROUPS])
{
	return 0;
}
