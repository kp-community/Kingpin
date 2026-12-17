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
// the collision model of a unit test (fakes_cm.c): a wall and boxes, whose traces the test can work out by hand. Needs qcommon.h first.
#ifndef KP_UNIT_FAKES_CM_H
#define KP_UNIT_FAKES_CM_H

// the map: solid with the contents fake_wall_contents where x >= fake_wall_x, empty elsewhere
extern float	fake_wall_x;
extern int		fake_wall_contents;

// a slab in front of it: the contents fake_slab_contents where fake_slab_x <= x <= fake_slab_x2; a trace hits what it reaches first
extern float	fake_slab_x, fake_slab_x2;
extern int		fake_slab_contents;

// the last box CM_HeadnodeForBox was given
extern vec3_t	fake_box_mins, fake_box_maxs;

void FakeCM_Reset (void);										// no wall, no boxes
int FakeCM_Box (vec3_t mins, vec3_t maxs, int contents);		// an inline model's head node: a box with these contents

#endif
