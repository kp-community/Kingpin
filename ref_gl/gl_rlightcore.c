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
 * gl_rlightcore.c: the checks of the scene's lights (gl_rlightcore.h).
 */
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gl_rlightcore.h"

#define RL_AXIS_TOLERANCE	0.001f
#define RL_MAX_RECORD_BYTES	(INT64_C (1) << 31)

// 1 when v is from low to high; a NaN is in no range
static int RL_InRange (float v, float low, float high)
{
	return v >= low && v <= high;
}

static int RL_AllInRange (const float *v, int count, float low, float high)
{
	int		i;

	for (i = 0; i < count; i++)
		if (!RL_InRange (v[i], low, high))
			return 0;
	return 1;
}

rl_reason_t RL_Check (const rlights_t *set)
{
	int		i;

	if (set->size < (int)(offsetof (rlights_t, keys) + sizeof (set->keys)))
		return RL_SET_SIZE;
	if (set->light_size < (int)(offsetof (rlight_t, flare_origin) + sizeof (((rlight_t *)0)->flare_origin)))
		return RL_SET_LIGHT_SIZE;
	if (set->count < 0 || set->num_keys < 0)
		return RL_SET_COUNT;
	if ((int64_t)set->count * set->light_size > RL_MAX_RECORD_BYTES
		|| (int64_t)set->num_keys * (int64_t)sizeof (int) > RL_MAX_RECORD_BYTES)
		return RL_SET_BYTES;
	if ((set->count > 0 && !set->lights) || (set->num_keys > 0 && !set->keys))
		return RL_SET_NULL;
	for (i = 0; i < set->num_keys; i++)
		if (set->keys[i] < 0)
			return RL_SET_KEY;
	return RL_OK;
}

// a spot's axes: each of unit length and at right angles to the other, within RL_AXIS_TOLERANCE
static int RL_AxesValid (const float *forward, const float *up)
{
	float	forward_length = sqrtf (forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
	float	up_length = sqrtf (up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
	float	dot = forward[0] * up[0] + forward[1] * up[1] + forward[2] * up[2];

	return fabsf (forward_length - 1.0f) <= RL_AXIS_TOLERANCE && fabsf (up_length - 1.0f) <= RL_AXIS_TOLERANCE
		&& fabsf (dot) <= RL_AXIS_TOLERANCE;
}

// the numbers every light has, and a spot's cone
static int RL_NumbersValid (const rlight_t *light)
{
	if (!RL_AllInRange (light->origin, 3, -RLIGHT_MAX_COORD, RLIGHT_MAX_COORD)
		|| !RL_AllInRange (light->color, 3, 0.0f, RLIGHT_MAX_COLOR)
		|| !RL_InRange (light->range, 1.0f, RLIGHT_MAX_RANGE)
		|| !RL_InRange (light->nearclip, 0.0f, light->range)
		|| !RL_InRange (light->beam, 0.0f, RLIGHT_MAX_BEAM)
		|| !RL_InRange (light->flare, 0.0f, RLIGHT_MAX_FLARE))
		return 0;
	if (light->kind == RLIGHT_SPOT)
		return RL_InRange (light->cone, 1.0f, RLIGHT_MAX_CONE) && RL_InRange (light->cone_inner, 0.0f, light->cone);
	return 1;
}

int RL_LightValid (const rlight_t *light, rl_reason_t *reason)
{
	rl_reason_t		why = RL_OK;

	if ((light->kind != RLIGHT_POINT && light->kind != RLIGHT_SPOT) || (light->flags & ~(unsigned)RLIGHT_SHADOWS))
		why = RL_LIGHT_KIND;
	else if (!RL_NumbersValid (light))
		why = RL_LIGHT_NUMBER;
	else if (light->kind == RLIGHT_SPOT && !RL_AxesValid (light->forward, light->up))
		why = RL_LIGHT_AXES;
	else if (light->holder < 0)
		why = RL_LIGHT_HOLDER;
	else if (light->flare > 0.0f && (!RL_InRange (light->flare_size, 1.0f, RLIGHT_MAX_FLARE_SIZE)
		|| !RL_AllInRange (light->flare_origin, 3, -RLIGHT_MAX_COORD, RLIGHT_MAX_COORD)))
		why = RL_LIGHT_FLARE;
	if (reason)
		*reason = why;
	return why == RL_OK;
}

void RL_LightAt (const rlights_t *set, int index, rlight_t *light)
{
	size_t	have = (size_t)set->light_size < sizeof (*light) ? (size_t)set->light_size : sizeof (*light);

	memset (light, 0, sizeof (*light));
	memcpy (light, (const unsigned char *)set->lights + (size_t)index * (size_t)set->light_size, have);
}

void *RL_Grow (void *array, int *room, int count, size_t size)
{
	void	*grown;

	if (count <= *room)
		return array;
	if ((size_t)count > SIZE_MAX / size)
		return NULL;
	grown = realloc (array, (size_t)count * size);
	if (grown)
		*room = count;
	return grown;
}
