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
// cl_camcore.c -- the chase camera (cl_camcore.h): a function of its input, with no engine state
#include <math.h>
#include <string.h>
#include "../game/q_shared.h"
#include "cl_camcore.h"

#define CAM_TARGET_DIST		64		// how far ahead of the view origin the camera looks
#define CAM_TWO_PI			(2 * (float)M_PI)

// atan2 is computed in double and rounded to float. The float version (atan2f) can differ in the last bit from one C
// library to another, and the view must be the same on all of them.

// the shake's frequencies as ratios of shake_hz: the x, y and z sums of two sines each
static const float cam_shake_ratio[6] = { 1.0f, 1.37f, 0.83f, 1.71f, 1.19f, 0.61f };

// b - a, the short way round (-180 to 180)
static float Cam_Diff (float a, float b)
{
	return remainderf (b - a, 360);
}

// motion held to 0..1; not a number is 0
static float Cam_Motion (float motion)
{
	return motion > 0 ? (motion < 1 ? motion : 1) : 0;
}

// out = a + scale * dir (VectorMA takes no const)
static void Cam_MA (const vec3_t a, float scale, const vec3_t dir, vec3_t out)
{
	int		i;

	for (i = 0; i < 3; i++)
		out[i] = a[i] + scale * dir[i];
}

// the yaw the camera wants: the heading, turned toward the velocity's direction by the course (faded by the cosine of
// the angle between them), and by the look
static float Cam_TargetYaw (const camrules_t *r, const camin_t *in, float motion)
{
	float	yaw, diff, course;

	yaw = in->heading;
	if ((in->velocity[0] != 0 || in->velocity[1] != 0) && r->course != 0)
	{
		diff = Cam_Diff (in->heading, (float)atan2 (in->velocity[1], in->velocity[0]) * (180 / (float)M_PI));
		course = r->course * cosf (diff * ((float)M_PI / 180));
		if (course > 0)
			yaw += course * diff;
	}
	if (r->on & CAM_LOOK)
		yaw += r->look * motion;
	return yaw;
}

// does the state start again at this input
static qboolean Cam_Restarts (const camstate_t *s, const camin_t *in)
{
	return !s->valid || !(in->dt >= 0 && in->dt <= 1) || s->pm_type != in->pm_type || in->teleport;
}

// the yaw follows its target, which went from the last step's target to y over the frame as a ramp: the exact
// solution of the first-order follower (e, and g the ramp's average weight), with the state's yaw kept in -180..180
static void Cam_Follow (camstate_t *s, float rate, float y, float dt)
{
	float	a, e, g;

	a = rate * dt;
	if (a > CAM_SETTLED)
	{
		s->yaw = remainderf (y, 360);
		return;
	}
	e = expf (-a);
	g = a > 1e-3f ? (1 - e) / a : 1 - a / 2;
	s->yaw = remainderf (s->yaw + Cam_Diff (s->yaw, s->target) * (1 - e) + Cam_Diff (s->target, y) * (1 - g), 360);
}

// the spring toward a wanted point that moved by want - s->want over the frame, damped against that motion: the
// point's own motion is the vehicle's mean velocity vd, and the part of it that is the arm (the camera's offset from
// the view origin) turning or changing length, darm, is a ramp the spring integrates exactly
static void Cam_Spring (camstate_t *s, const camin_t *in, const vec3_t want, float w, float dt)
{
	float	a, e, h, x, u, vd, darm, dwant;
	int		i;

	a = w * dt;
	e = expf (-a);
	h = a > 0.01f ? (1 - (1 + a) * e) / a : a / 2 - a * a / 3;
	for (i = 0; i < 3; i++)
	{
		dwant = want[i] - s->want[i];
		vd = dwant / dt;
		if (a > CAM_SETTLED)
		{
			s->pos[i] = want[i];
			s->vel[i] = vd;
			continue;
		}
		darm = dwant - (in->eye[i] - s->eye[i]);
		x = s->pos[i] - s->want[i];
		u = s->vel[i] - vd;
		s->pos[i] = want[i] + (x + (u + w * x) * dt) * e - 2 * darm * h;
		s->vel[i] = vd + (u - w * (u + w * x) * dt) * e - 2 * w * darm * e;
	}
}

// the shake's offset: each axis the mean of two sines, so it stays within the amplitude. The phases, in turns, advance
// by dt first; each step is taken modulo one turn in double, so no frequency makes a phase that is not a number
static void Cam_Shake (camstate_t *s, const camrules_t *r, float dt, float amplitude, vec3_t offset)
{
	int		i;

	for (i = 0; i < 6; i++)
	{
		s->phase[i] += (float)fmod ((double)r->shake_hz * cam_shake_ratio[i] * dt, 1.0);
		if (s->phase[i] >= 1)
			s->phase[i] -= 1;
	}
	for (i = 0; i < 3; i++)
		offset[i] = amplitude * 0.5f * (sinf (CAM_TWO_PI * s->phase[2 * i]) + sinf (CAM_TWO_PI * s->phase[2 * i + 1]));
}

// the state put at the wanted point, at the vehicle's velocity, with the shake at phase 0
static void Cam_Restart (camstate_t *s, const camin_t *in, const vec3_t want)
{
	VectorCopy (want, s->pos);
	VectorCopy (in->velocity, s->vel);
	memset (s->phase, 0, sizeof (s->phase));
	s->valid = true;
	s->pm_type = in->pm_type;
}

float CL_CamScale (float value, float motion)
{
	return Cam_Motion (motion) * value;
}

void CL_CamStep (camstate_t *s, const camin_t *in, camout_t *out)
{
	const camrules_t	*r = in->rules;
	vec3_t	want, offset = { 0, 0, 0 }, angles, forward, up;
	float	motion, y, dt;
	qboolean	restart;

	motion = Cam_Motion (in->motion);
	restart = Cam_Restarts (s, in);
	dt = restart ? 0 : in->dt;
	y = Cam_TargetYaw (r, in, motion);

	if (restart)
		s->yaw = remainderf (y, 360);
	else if (dt > 0)
		Cam_Follow (s, s->rotation_rate / 2 + r->rotation_rate / 2, y, dt);
	VectorSet (angles, in->pitch, s->yaw, 0);
	AngleVectors (angles, forward, NULL, up);
	Cam_MA (in->eye, -r->distance, forward, want);
	Cam_MA (want, r->height, up, want);

	if (restart)
		Cam_Restart (s, in, want);
	else if (dt > 0)
		Cam_Spring (s, in, want, s->position_rate / 2 + r->position_rate / 2, dt);
	if (restart || dt > 0)
	{
		VectorCopy (in->eye, s->eye);
		VectorCopy (want, s->want);
		s->target = y;
		s->rotation_rate = r->rotation_rate;
		s->position_rate = r->position_rate;
	}

	if (r->on & CAM_SHAKE)
		Cam_Shake (s, r, dt, r->shake * motion, offset);
	VectorAdd (s->pos, offset, out->eye);
	out->roll = r->roll * in->roll * motion;
	Cam_MA (in->eye, CAM_TARGET_DIST, forward, out->target);
}
