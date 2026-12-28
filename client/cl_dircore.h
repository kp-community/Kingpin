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
 * the direction between two frames, and the angles of a player's own parts by it.
 *
 * The core has no engine state and calls no engine function; everything a pointer names is borrowed for the call.
 * Angles are in degrees. The share of the pitch and the axis the parts turn about are this client's drawing, not the
 * extension's contract.
 */
#ifndef CLIENT_CL_DIRCORE_H
#define CLIENT_CL_DIRCORE_H

#include "../game/q_shared.h"

#define CL_DIR_PITCH_SHARE	(1.0f / 3.0f)	// the share of its direction's pitch this client turns a player's own
											// parts by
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

#endif
