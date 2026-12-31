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
 * cl_juniorcore.h: the level's junior lights, the lights the server gives the models (the CS_JUNIORS strings), kept in a
 * table the caller owns: pool holds the lights, and the level's lights are the first count slots.
 *
 * client.h comes first: this header needs its kp_junior_t.
 */
#ifndef CL_JUNIORCORE_H
#define CL_JUNIORCORE_H

// Empties the table, for a new level.
void CL_JuniorsClear (kp_junior_t *pool, int *count);

// Stores entry (0 to MAX_JUNIOR_STRINGS - 1) from its string s. Protocol 32 numbers the lights in the order they arrive;
// KPNP (by_index) numbers each by its entry. false, with nothing stored, when a light arriving on protocol 32 finds the
// table full.
qboolean CL_JuniorStore (kp_junior_t *pool, int *count, int entry, const char *s, qboolean by_index);

// Sets out to the lights that lightbits names (MSG_ModelLightingBits), each by its slot + 1. The list ends at the first
// number that is 0 or past the level's lights.
void CL_JuniorLighting (model_lighting_t *out, unsigned lightbits, const kp_junior_t *pool, int count);

#endif
