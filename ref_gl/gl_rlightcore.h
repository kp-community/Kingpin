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
 * gl_rlightcore.h: the checks of the scene's lights (refexport_t.SetLights, rlights.h), as pure functions over plain
 * records (no GL, no host calls, no allocation). gl_rlight.c is their caller in the renderer, and the unit tests call
 * them directly. A check gives the reason it refuses, so that its caller prints one line at the developer level for
 * each reason; nothing is clamped.
 */
#ifndef GL_RLIGHTCORE_H
#define GL_RLIGHTCORE_H

#include "rlights.h"

typedef enum
{
	RL_OK,
	RL_SET_SIZE,			// rlights_t.size below the end of keys
	RL_SET_LIGHT_SIZE,		// light_size below the end of flare_origin
	RL_SET_COUNT,			// count or num_keys below 0
	RL_SET_BYTES,			// the light records or the keys pass 2^31 bytes
	RL_SET_NULL,			// lights or keys NULL with its count above 0
	RL_SET_KEY,				// a key below 0
	RL_LIGHT_KIND,			// a kind or a flag rlights.h does not define
	RL_LIGHT_NUMBER,		// a number not finite or outside its range
	RL_LIGHT_AXES,			// a spot's forward or up not of unit length, or not at right angles
	RL_LIGHT_HOLDER,		// holder below 0
	RL_LIGHT_FLARE,			// with a flare, its size or its origin outside its range
	RL_LIGHT_COOKIE,		// a cookie that is not a live image of this renderer (gl_rlight.c's own check)
	RL_NUM_REASONS
} rl_reason_t;

// set (not NULL) itself: its sizes, counts and arrays, and every key. When it refuses, none of the set is used
rl_reason_t	RL_Check (const rlights_t *set);
// whether one light of a set RL_Check passed obeys rlights.h's rules, its cookie aside: 1, or 0 with *reason (reason
// may be NULL) the first rule it breaks
int			RL_LightValid (const rlight_t *light, rl_reason_t *reason);
// copies record number index of a set RL_Check passed into *light; members the host's record does not have are 0
void		RL_LightAt (const rlights_t *set, int index, rlight_t *light);
// array (*room entries of size bytes; NULL at first), or a larger copy of it holding count entries. With no memory:
// NULL, the array kept as it was and *room unchanged, so *room below count is the failure, not a NULL answer
void		*RL_Grow (void *array, int *room, int count, size_t size);

#endif
