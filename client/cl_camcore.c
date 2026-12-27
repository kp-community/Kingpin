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
#define CAM_LOOK_MAX		45		// degrees the look can turn the camera
#define CAM_TWO_PI			6.28318530717958647692f

// the shake's frequencies as ratios of shake_hz: the x, y and z sums of two sines each
static const float cam_shake_ratio[6] = { 1.0f, 1.37f, 0.83f, 1.71f, 1.19f, 0.61f };

static float Cam_Clamp (float v, float lo, float hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

// a pair blended: a[0] at t 0, a[1] at t 1
static float Cam_Pair (const float a[2], float t)
{
	return a[0] + t * (a[1] - a[0]);
}

// how far between the pair's ends the speed s is, 0 to 1; a pair whose ends are equal (or reversed) steps at speed[0]
static float Cam_Blend (const camrules_t *r, float s)
{
	float	span;

	span = r->speed[1] - r->speed[0];
	if (!(span > 0))
		return s > r->speed[0] ? 1 : 0;
	return Cam_Clamp ((s - r->speed[0]) / span, 0, 1);
}

static float Cam_Motion (const camin_t *in)
{
	return in->motion > 0 ? (in->motion < 1 ? in->motion : 1) : 0;	// not a number is 0
}

// out = a + scale * dir (VectorMA takes no const)
static void Cam_MA (const vec3_t a, float scale, const vec3_t dir, vec3_t out)
{
	int		i;

	for (i = 0; i < 3; i++)
		out[i] = a[i] + scale * dir[i];
}

// the yaw the camera wants: the heading, turned toward the velocity's direction by the course (faded by the cosine of
// the angle between them and, below speed[0], by the speed), and by the look
static float Cam_TargetYaw (const camrules_t *r, const camin_t *in, float speed, float motion)
{
	float	yaw, diff, course;

	yaw = in->heading;
	if (speed > 0 && r->course != 0)
	{
		diff = AngleDiff (in->heading, atan2f (in->velocity[1], in->velocity[0]) * (180 / (float)M_PI));
		course = r->course * cosf (diff * ((float)M_PI / 180));
		if (course > 0)
		{
			if (r->speed[0] > 0 && speed < r->speed[0])
				course *= speed / r->speed[0];
			yaw += course * diff;
		}
	}
	if (r->on & CAM_LOOK)
		yaw += Cam_Clamp (r->look * in->yaw_rate * motion, -CAM_LOOK_MAX, CAM_LOOK_MAX);
	return yaw;
}

// does the state start again at this input
static qboolean Cam_Restarts (const camstate_t *s, const camin_t *in)
{
	return !s->valid || !(in->dt >= 0 && in->dt <= 1) || s->pm_type != in->pm_type || in->teleport;
}

// the spring in the frame moving with the velocity, from where the wanted point was at the start of the frame
// (want - v dt): exact while the velocity is constant over the frame
static void Cam_Spring (camstate_t *s, const vec3_t want, const vec3_t v, float w, float dt)
{
	float	x, u, e;
	int		i;

	e = expf (-w * dt);
	for (i = 0; i < 3; i++)
	{
		x = s->pos[i] - (want[i] - v[i] * dt);
		u = s->vel[i] - v[i];
		s->pos[i] = want[i] + (x + (u + w * x) * dt) * e;
		s->vel[i] = v[i] + (u - w * (u + w * x) * dt) * e;
	}
}

// the shake's offset: each axis the mean of two sines, so it stays within the amplitude; the phases advance by dt first
static void Cam_Shake (camstate_t *s, const camrules_t *r, float dt, float amplitude, vec3_t offset)
{
	int		i;

	for (i = 0; i < 6; i++)
	{
		s->phase[i] = fmodf (s->phase[i] + CAM_TWO_PI * r->shake_hz * cam_shake_ratio[i] * dt, CAM_TWO_PI);
		if (s->phase[i] < 0)
			s->phase[i] += CAM_TWO_PI;
	}
	for (i = 0; i < 3; i++)
		offset[i] = amplitude * 0.5f * (sinf (s->phase[2 * i]) + sinf (s->phase[2 * i + 1]));
}

// the camera's yaw, the wanted point behind the view origin, and the state brought to them; returns the time the state
// moved by (0 at a restart)
static float Cam_Move (camstate_t *s, const camin_t *in, float speed, float motion, vec3_t want)
{
	const camrules_t	*r = in->rules;
	vec3_t	angles, forward, up;
	float	t, dt, yaw;
	qboolean	restart;

	t = Cam_Blend (r, speed);
	restart = Cam_Restarts (s, in);
	dt = restart ? 0 : in->dt;
	yaw = Cam_TargetYaw (r, in, speed, motion);
	if (restart)
		s->yaw = yaw;
	else
		s->yaw += AngleDiff (s->yaw, yaw) * (1 - expf (-Cam_Pair (r->follow, t) * dt));

	VectorSet (angles, in->pitch, s->yaw, 0);
	AngleVectors (angles, forward, NULL, up);
	Cam_MA (in->eye, -Cam_Pair (r->distance, t), forward, want);
	Cam_MA (want, Cam_Pair (r->height, t), up, want);
	if (restart)
	{
		VectorCopy (want, s->pos);
		VectorCopy (in->velocity, s->vel);
		memset (s->phase, 0, sizeof (s->phase));
		s->valid = true;
		s->pm_type = in->pm_type;
	}
	else if (dt > 0)
		Cam_Spring (s, want, in->velocity, Cam_Pair (r->spring, t), dt);
	return dt;
}

float CL_CamFov (const camrules_t *rules, float speed, float fov_word, float motion)
{
	float	fov = 0;

	if (rules->on & CAM_FOV)
		fov += Cam_Pair (rules->fov, Cam_Blend (rules, speed));
	if (rules->on & CAM_FOV_WORD)
		fov += fov_word;
	return motion * fov;
}

void CL_CamStep (camstate_t *s, const camin_t *in, camout_t *out)
{
	const camrules_t	*r = in->rules;
	vec3_t	want, offset = { 0, 0, 0 }, angles, forward;
	float	speed, motion, dt;

	speed = sqrtf (in->velocity[0] * in->velocity[0] + in->velocity[1] * in->velocity[1]);
	motion = Cam_Motion (in);
	dt = Cam_Move (s, in, speed, motion, want);

	if (r->on & CAM_SHAKE)
		Cam_Shake (s, r, dt, in->shake * motion, offset);
	VectorAdd (s->pos, offset, out->eye);
	out->roll = r->roll * in->roll * motion;
	out->fov = CL_CamFov (r, speed, in->fov_word, motion);

	VectorSet (angles, in->pitch, s->yaw, 0);
	AngleVectors (angles, forward, NULL, NULL);
	Cam_MA (in->eye, CAM_TARGET_DIST, forward, out->target);
}
