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

#include <math.h>
#include "cl_dircore.h"

#define DIR_RAD2DEG		(180.0f / (float)M_PI)
#define DIR_LEVEL_EPSILON	1e-6f	// below this, the square of the forward axis's level length: the axis is vertical

// an angle from -540 to 540 taken to -180 to 180
static float CL_DirWrap (float a)
{
	if (a >= 180)
		return a - 360;
	if (a < -180)
		return a + 360;
	return a;
}

qboolean CL_DirLerp (const entdir_t *prev, const entdir_t *current, float frac, float out[2])
{
	int		i;

	if (!current->set)
		return false;
	for (i=PITCH ; i<=YAW ; i++)
		out[i] = prev->set ? CL_DirWrap (LerpAngle (prev->angles[i], current->angles[i], frac)) : current->angles[i];
	return true;
}

// the axes a model with these angles is drawn along: forward, left and up. The renderer turns a model as a view by its
// yaw and pitch (a positive pitch puts the nose down) and the other way by its roll (a positive roll the right side up)
static void CL_DirModelAxes (const vec3_t angles, vec3_t axes[3])
{
	vec3_t	view, right;

	view[PITCH] = angles[PITCH];
	view[YAW] = angles[YAW];
	view[ROLL] = -angles[ROLL];
	AngleVectors (view, axes[0], right, axes[2]);
	VectorNegate (right, axes[1]);
}

// the model angles of axes (forward, left and up, as CL_DirModelAxes gives them): the pitch from -90 to 90, from the
// forward axis's fall against its level length. With the forward axis vertical the yaw comes from the left axis and
// the roll is 0
static void CL_DirModelAngles (vec3_t axes[3], vec3_t out)
{
	float	level = axes[0][0] * axes[0][0] + axes[0][1] * axes[0][1];

	out[PITCH] = atan2f (-axes[0][2], sqrtf (level)) * DIR_RAD2DEG;
	if (level < DIR_LEVEL_EPSILON)
	{
		out[YAW] = atan2f (-axes[1][0], axes[1][1]) * DIR_RAD2DEG;
		out[ROLL] = 0;
		return;
	}
	out[YAW] = atan2f (axes[0][1], axes[0][0]) * DIR_RAD2DEG;
	out[ROLL] = atan2f (-axes[1][2], axes[2][2]) * DIR_RAD2DEG;
}

void CL_DirPartAngles (const vec3_t angles, const float dir[2], vec3_t out)
{
	vec3_t	entity[3], turn[3], parts[3], local;
	int		i;

	if (angles[PITCH] == 0 && angles[ROLL] == 0)
	{
		out[PITCH] = CL_DIR_PITCH_SHARE * dir[PITCH];
		out[YAW] = dir[YAW];
		out[ROLL] = 0;
		return;
	}

	// the turn in the entity's own frame: about its up axis, then pitched about the turned right axis
	local[PITCH] = CL_DIR_PITCH_SHARE * dir[PITCH];
	local[YAW] = dir[YAW] - angles[YAW];
	local[ROLL] = 0;
	CL_DirModelAxes (local, turn);
	CL_DirModelAxes (angles, entity);
	for (i=0 ; i<3 ; i++)
	{
		VectorScale (entity[0], turn[i][0], parts[i]);
		VectorMA (parts[i], turn[i][1], entity[1], parts[i]);
		VectorMA (parts[i], turn[i][2], entity[2], parts[i]);
	}
	CL_DirModelAngles (parts, out);
}

void CL_DirGroupPose (const vec3_t angles, float scale, const float *dir, const partgroup_t *group, grouppose_t *out)
{
	VectorClear (out->shift);
	VectorCopy (angles, out->angles);
	out->turned = false;
}
