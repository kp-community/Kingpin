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
 * cl_dircore.h: an entity's direction (game/kp_entity_direction.h) as the scene draws it, without the client around it:
 * the direction between two frames, the angles of a player's own parts by it, and the pose of a part layout's group
 * (game/kp_part_layout.h).
 *
 * The core has no engine state and calls no engine function; everything a pointer names is borrowed for the call.
 * Angles are in degrees. The share of the pitch and the axis a player's own parts turn about are this client's drawing,
 * not the direction extension's contract; a group's pose is the part layout extension's.
 */
#ifndef CLIENT_CL_DIRCORE_H
#define CLIENT_CL_DIRCORE_H

#include "../game/q_shared.h"
#include "../qcommon/partlayout.h"

// the share of its direction's pitch this client turns a player's own parts by
#define CL_DIR_PITCH_SHARE	(1.0f / 3.0f)

typedef struct
{
	qboolean	set;			// the entity has a direction
	float		angles[2];		// [PITCH] and [YAW], degrees from -180 to 180
} entdir_t;

// the direction at frac between the frame before (prev) and the last (current), each angle the shortest way round
// (LerpAngle); current's alone when prev has none. False, out untouched, when current has none
qboolean	CL_DirLerp (const entdir_t *prev, const entdir_t *current, float frac, float out[2]);
// the angles of a player's own parts with direction dir ([PITCH], [YAW]): the entity's drawn frame (angles: pitch, yaw,
// roll) turned about its own up axis by dir's yaw less the entity's yaw, then pitched about the turned right axis by
// CL_DIR_PITCH_SHARE of dir's pitch. An entity with pitch and roll 0 gives exactly (CL_DIR_PITCH_SHARE * pitch, yaw, 0).
// Finite angles in give finite angles out
void		CL_DirPartAngles (const vec3_t angles, const float dir[2], vec3_t out);

// a group's pose on its entity (game/kp_part_layout.h)
typedef struct
{
	vec3_t		shift;		// added to the entity's drawn origin and old origin
	vec3_t		angles;		// the group's model angles
	qboolean	turned;		// the group turned by a direction (a local turn other than none)
} grouppose_t;
// the pose of group on an entity drawn with angles and scale (the entity's scale value: 0 normal, the model grown by
// 1 + scale and lifted 24 * scale) and direction dir ([PITCH], [YAW]; NULL: none), as game/kp_part_layout.h defines it:
// shift is k (E (pivot + offset + L) - G (pivot + L)). Angles or a scale that are not finite, or a result that is not,
// give the entity's pose (no shift, the angles as given, turned false)
void		CL_DirGroupPose (const vec3_t angles, float scale, const float *dir, const partgroup_t *group,
	grouppose_t *out);

#endif
