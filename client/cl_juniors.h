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
 * cl_juniors.h: the level's junior lights, the lights the server gives the models (the CS_JUNIORS strings). The caller
 * owns the table: pool has MAX_JUNIOR_STRINGS slots, and the level's lights are the first count of them.
 *
 * client.h comes first: this header needs its kp_junior_t.
 */
#ifndef CL_JUNIORS_H
#define CL_JUNIORS_H

// Empties the table, for a new level.
void CL_JuniorsClear (kp_junior_t *pool, int *count);

// Reads the light in s into slot, and raises count to at least slot + 1. False, with nothing stored, when the table
// has no such slot.
qboolean CL_JuniorStore (kp_junior_t *pool, int *count, int slot, const char *s);

// Sets out to the lights that lightbits names (MSG_ModelLightingBits), each by its slot + 1. The list ends at the first
// number that is 0 or not below count.
void CL_JuniorLighting (model_lighting_t *out, unsigned lightbits, const kp_junior_t *pool, int count);

#endif
