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
#define DIR_LIFT		24.0f	// the renderer lifts a model by this many units for each unit of its scale value

// an angle taken to -180 to 180
static float CL_DirWrap (float a)
{
	a = fmodf (a, 360);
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

// out = v[0] axes[0] + v[1] axes[1] + v[2] axes[2]: v, given along axes, in the frame axes are given in
static void CL_DirApply (vec3_t axes[3], const vec3_t v, vec3_t out)
{
	int		i;

	for (i=0 ; i<3 ; i++)
		out[i] = (v[0] * axes[0][i] + v[1] * axes[1][i]) + v[2] * axes[2][i];
}

static qboolean CL_DirFinite (const float *v, int n)
{
	int		i;

	for (i=0 ; i<n ; i++)
		if (!isfinite (v[i]))
			return false;
	return true;
}

static qboolean CL_DirZero (const vec3_t v)
{
	return v[0] == 0 && v[1] == 0 && v[2] == 0;
}

static float CL_DirClamp (float v, float min, float max)
{
	if (v < min)
		return min;
	if (v > max)
		return max;
	return v;
}

// the local turn by dir of a level entity (pitch and roll 0) at yaw, with no trigonometry: dir's line (a pitch beyond
// 90 either way is the same line the other way round) against the entity's yaw. line_yaw: the line's own yaw
static void CL_DirLevelTurn (float yaw, const float dir[2], float turn[2], float *line_yaw)
{
	turn[PITCH] = dir[PITCH];
	*line_yaw = dir[YAW];
	if (dir[PITCH] > 90 || dir[PITCH] < -90)
	{
		turn[PITCH] = (dir[PITCH] > 0 ? 180 : -180) - dir[PITCH];
		*line_yaw = CL_DirWrap (dir[YAW] + 180);
	}
	turn[YAW] = CL_DirWrap (*line_yaw - yaw);
}

// the local turn by dir of an entity drawn along entity at yaw: dir's forward axis taken along the entity's axes. Along
// its up axis, the yaw is that of dir's line (dir's yaw, turned half a turn for a pitch beyond 90) less the entity's
static void CL_DirLocalTurn (vec3_t entity[3], float yaw, const float dir[2], float turn[2])
{
	vec3_t	view, forward;
	float	f, l, u, level;

	VectorSet (view, dir[PITCH], dir[YAW], 0);
	AngleVectors (view, forward, NULL, NULL);
	f = DotProduct (forward, entity[0]);
	l = DotProduct (forward, entity[1]);
	u = DotProduct (forward, entity[2]);
	level = f * f + l * l;
	turn[PITCH] = -atan2f (u, sqrtf (level)) * DIR_RAD2DEG;
	if (level < DIR_LEVEL_EPSILON)
		turn[YAW] = CL_DirWrap (dir[YAW] + (dir[PITCH] > 90 || dir[PITCH] < -90 ? 180 : 0) - yaw);
	else
		turn[YAW] = atan2f (l, f) * DIR_RAD2DEG;
}

// the group's local turn by dir on an entity drawn with angles along entity, by its factors and clamps: false for none,
// else the group's angles in out. A level entity's angles need no trigonometry (entity is not read), and a factor of 1
// with an open clamp takes the direction's own yaw
static qboolean CL_DirTurn (const vec3_t angles, vec3_t entity[3], const float dir[2], const partgroup_t *group,
	vec3_t out)
{
	vec3_t		local, axes[3], turned[3];
	float		turn[2], line_yaw = 0;
	qboolean	level = angles[PITCH] == 0 && angles[ROLL] == 0;
	int			i;

	if (level)
		CL_DirLevelTurn (angles[YAW], dir, turn, &line_yaw);
	else
		CL_DirLocalTurn (entity, angles[YAW], dir, turn);
	turn[YAW] = CL_DirClamp (group->yaw_factor * turn[YAW], group->yaw_min, group->yaw_max);
	turn[PITCH] = CL_DirClamp (group->pitch_factor * turn[PITCH], group->pitch_min, group->pitch_max);
	if (turn[YAW] == 0 && turn[PITCH] == 0)
		return false;
	if (level)
	{
		out[PITCH] = turn[PITCH];
		if (group->yaw_factor == 1 && group->yaw_min <= -180 && group->yaw_max >= 180)
			out[YAW] = line_yaw;
		else
			out[YAW] = angles[YAW] + turn[YAW];
		out[ROLL] = 0;
		return true;
	}
	VectorSet (local, turn[PITCH], turn[YAW], 0);
	CL_DirModelAxes (local, axes);
	for (i=0 ; i<3 ; i++)
		CL_DirApply (entity, axes[i], turned[i]);
	CL_DirModelAngles (turned, out);
	return true;
}

// the shift of a group drawn at angles on an entity drawn along entity with scale: k (E (pivot + offset + L) -
// G (pivot + L)), G the frame of the group's angles
static void CL_DirShift (vec3_t entity[3], const vec3_t angles, float scale, const partgroup_t *group, vec3_t shift)
{
	vec3_t	about, moved, axes[3], back;

	VectorSet (about, group->pivot[0], group->pivot[1], group->pivot[2] + DIR_LIFT * scale);
	VectorAdd (about, group->offset, moved);
	CL_DirApply (entity, moved, shift);
	if (!CL_DirZero (about))
	{
		CL_DirModelAxes (angles, axes);
		CL_DirApply (axes, about, back);
		VectorSubtract (shift, back, shift);
	}
	VectorScale (shift, 1 + scale, shift);
}

// whether the angles, the scale and the direction (NULL: none) of a pose are finite numbers
static qboolean CL_DirInputsFinite (const vec3_t angles, float scale, const float *dir)
{
	return CL_DirFinite (angles, 3) && isfinite (scale) && (!dir || CL_DirFinite (dir, 2));
}

// whether the group's models are moved on an entity of this scale: by a pivot, an offset or the renderer's lift
static qboolean CL_DirMoves (const partgroup_t *group, float scale)
{
	return !CL_DirZero (group->pivot) || !CL_DirZero (group->offset) || scale != 0;
}

// the entity's own pose: no shift, its angles, no turn
static void CL_DirEntityPose (const vec3_t angles, grouppose_t *out)
{
	VectorClear (out->shift);
	VectorCopy (angles, out->angles);
	out->turned = false;
}

void CL_DirGroupPose (const vec3_t angles, float scale, const float *dir, const partgroup_t *group, grouppose_t *out)
{
	vec3_t		entity[3] = {{0}};
	qboolean	turned = group->turn == PL_TURN_DIRECTION && dir != NULL;
	qboolean	moves = CL_DirMoves (group, scale);

	CL_DirEntityPose (angles, out);
	if (!CL_DirInputsFinite (angles, scale, turned ? dir : NULL))
		return;
	if (!turned && CL_DirZero (group->offset))
		return;		// with no arithmetic
	if (moves || angles[PITCH] != 0 || angles[ROLL] != 0)
		CL_DirModelAxes (angles, entity);
	if (turned && CL_DirTurn (angles, entity, dir, group, out->angles))
	{
		if (moves)
			CL_DirShift (entity, out->angles, scale, group, out->shift);
	}
	else if (!CL_DirZero (group->offset))
	{	// no turn: the angles as given, moved by k E offset
		CL_DirApply (entity, group->offset, out->shift);
		VectorScale (out->shift, 1 + scale, out->shift);
	}
	out->turned = turned;
	if (!CL_DirFinite (out->shift, 3) || !CL_DirFinite (out->angles, 3))
		CL_DirEntityPose (angles, out);
}
