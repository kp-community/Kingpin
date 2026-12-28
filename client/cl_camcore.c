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
#include "../qcommon/kpmovecode.h"
#include "cl_camcore.h"

#define CAM_TARGET_DIST		64		// how far ahead of the view origin the camera looks
#define CAM_LOOK_MAX		45		// degrees the look can turn the camera
#define CAM_TWO_PI			(2 * (float)M_PI)
#define CAM_ADJUST_MIN_DIST	16		// the distance the player's adjustment stops at (a module's own below it is kept)

// the shake's frequencies as ratios of shake_hz: the x, y and z sums of two sines each
static const float cam_shake_ratio[6] = { 1.0f, 1.37f, 0.83f, 1.71f, 1.19f, 0.61f };

static float Cam_Clamp (float v, float lo, float hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

// b - a, the short way round (-180 to 180)
static float Cam_Diff (float a, float b)
{
	return remainderf (b - a, 360);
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
// the angle between them and, below speed[0], by the speed), and by the look
static float Cam_TargetYaw (const camrules_t *r, const camin_t *in, float speed, float motion)
{
	float	yaw, diff, course;

	yaw = in->heading;
	if (speed > 0 && r->course != 0)
	{
		diff = Cam_Diff (in->heading, atan2f (in->velocity[1], in->velocity[0]) * (180 / (float)M_PI));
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

// the yaw follows its target, which went from one angle to another over the time dt as a ramp: the exact solution of
// the first-order follower (e, and g the ramp's average weight), with the state's yaw kept in -180..180
static void Cam_Follow (camstate_t *s, float follow, float from, float to, float dt)
{
	float	a, e, g;

	a = follow * dt;
	e = expf (-a);
	g = a > 1e-3f ? (1 - e) / a : 1 - a / 2;
	s->yaw = remainderf (s->yaw + Cam_Diff (s->yaw, from) * (1 - e) + Cam_Diff (from, to) * (1 - g), 360);
}

// the angle u of the way from a to b, the short way round
static float Cam_Lerp (float a, float b, float u)
{
	return a + Cam_Diff (a, b) * u;
}

// the part of a frame of dt the camera follows the aim, with idle moved on: all of it when the player aimed (the look
// moved, or hold_aim), else what is left of the hold; none without CAM_AIM, with idle held at the hold
static float Cam_AimTime (camstate_t *s, const camrules_t *r, const camin_t *in, float dt)
{
	float	ta;

	if (!(r->on & CAM_AIM))
	{
		s->idle = r->aim_hold;
		return 0;
	}
	if (in->hold_aim || in->look[0] != s->look[0] || in->look[1] != s->look[1])
	{
		s->idle = 0;
		return dt;
	}
	ta = Cam_Clamp (r->aim_hold - s->idle, 0, dt);
	s->idle = fminf (s->idle + dt, r->aim_hold);
	return ta;
}

// the step's yaw and the state's fields that go with it, for the course's target y and follow rate follow. A restart
// puts the yaw on the course, or on the aim with CAM_AIM and hold_aim. A step follows the aim's ramp over the part of
// the frame on the aim, then the course's ramp over the rest, each from where its target was at the split. dt 0 holds
// them all.
static void Cam_Yaw (camstate_t *s, const camin_t *in, float y, float follow, qboolean restart)
{
	const camrules_t	*r = in->rules;
	qboolean	on_aim = (r->on & CAM_AIM) && in->hold_aim;
	float		dt = in->dt, ta, u;

	if (!restart && !(dt > 0))
		return;
	if (restart)
	{
		s->yaw = remainderf (on_aim ? in->aim : y, 360);
		s->idle = on_aim ? 0 : r->aim_hold;
	}
	else
	{
		ta = Cam_AimTime (s, r, in, dt);
		u = ta / dt;
		if (ta > 0)
			Cam_Follow (s, r->aim_follow, s->aim, Cam_Lerp (s->aim, in->aim, u), ta);
		if (ta < dt)
			Cam_Follow (s, follow, ta > 0 ? Cam_Lerp (s->target, y, u) : s->target, y, dt - ta);
	}
	s->look[0] = in->look[0];
	s->look[1] = in->look[1];
	s->aim = in->aim;
	s->target = y;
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
		darm = dwant - (in->eye[i] - s->eye[i]);
		vd = dwant / dt;
		x = s->pos[i] - s->want[i];
		u = s->vel[i] - vd;
		s->pos[i] = want[i] + (x + (u + w * x) * dt) * e - 2 * darm * h;
		s->vel[i] = vd + (u - w * (u + w * x) * dt) * e - 2 * w * darm * e;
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

// the state put at the wanted point, at the vehicle's velocity, with the shake at phase 0
static void Cam_Restart (camstate_t *s, const camin_t *in, const vec3_t want)
{
	VectorCopy (want, s->pos);
	VectorCopy (in->velocity, s->vel);
	memset (s->phase, 0, sizeof (s->phase));
	s->valid = true;
	s->pm_type = in->pm_type;
}

float CL_CamFov (const camrules_t *rules, float speed, float fov_word, float motion)
{
	float	fov = 0;

	if (rules->on & CAM_FOV)
		fov += Cam_Pair (rules->fov, Cam_Blend (rules, speed));
	if (rules->on & CAM_FOV_WORD)
		fov += fov_word;
	return Cam_Motion (motion) * fov;
}

void CL_CamStep (camstate_t *s, const camin_t *in, camout_t *out)
{
	const camrules_t	*r = in->rules;
	vec3_t	want, offset = { 0, 0, 0 }, angles, forward, up;
	float	speed, motion, t, tm, dt;
	qboolean	restart;

	speed = sqrtf (in->velocity[0] * in->velocity[0] + in->velocity[1] * in->velocity[1]);
	motion = Cam_Motion (in->motion);
	t = Cam_Blend (r, speed);
	restart = Cam_Restarts (s, in);
	dt = restart ? 0 : in->dt;
	tm = (s->blend + t) / 2;

	Cam_Yaw (s, in, Cam_TargetYaw (r, in, speed, motion), Cam_Pair (r->follow, tm), restart);
	VectorSet (angles, in->pitch, s->yaw, 0);
	AngleVectors (angles, forward, NULL, up);
	Cam_MA (in->eye, -Cam_Pair (r->distance, t), forward, want);
	Cam_MA (want, Cam_Pair (r->height, t), up, want);

	if (restart)
		Cam_Restart (s, in, want);
	else if (dt > 0)
		Cam_Spring (s, in, want, Cam_Pair (r->spring, tm), dt);
	if (restart || dt > 0)
	{
		VectorCopy (in->eye, s->eye);
		VectorCopy (want, s->want);
		s->blend = t;
	}

	if (r->on & CAM_SHAKE)
		Cam_Shake (s, r, dt, in->shake * motion, offset);
	VectorAdd (s->pos, offset, out->eye);
	out->roll = r->roll * in->roll * motion;
	out->fov = CL_CamFov (r, speed, in->fov_word, motion);
	Cam_MA (in->eye, CAM_TARGET_DIST, forward, out->target);
}

qboolean CL_CamProject (const camview_t *view, const vec3_t point, float screen[2])
{
	vec3_t	d, angles, forward, right, up;
	float	fwd, x, y;

	VectorSubtract (point, view->origin, d);
	VectorCopy (view->angles, angles);
	AngleVectors (angles, forward, right, up);
	fwd = DotProduct (d, forward);
	if (!(fwd >= 1))
		return false;
	x = view->x + view->width / 2 * (1 + DotProduct (d, right) / (fwd * tanf (view->fov_x * ((float)M_PI / 360))));
	y = view->y + view->height / 2 * (1 - DotProduct (d, up) / (fwd * tanf (view->fov_y * ((float)M_PI / 360))));
	if (!(x >= view->x && x <= view->x + view->width && y >= view->y && y <= view->y + view->height))
		return false;
	screen[0] = x;
	screen[1] = y;
	return true;
}

/*
===============
CL_CamAdjust
===============
*/
void CL_CamAdjust (camrules_t *r, float dist_add, float height_add)
{
	float	lo;
	int		i;

	if (!isfinite (dist_add))
		dist_add = 0;
	if (!isfinite (height_add))
		height_add = 0;
	if (dist_add == 0 && height_add == 0)
		return;
	for (i = 0; i < 2; i++)
	{
		lo = r->distance[i] < CAM_ADJUST_MIN_DIST ? r->distance[i] : CAM_ADJUST_MIN_DIST;
		r->distance[i] = Cam_Clamp (r->distance[i] + dist_add, lo, KPM_PRESENT_MAX_DISTANCE);
		r->height[i] = Cam_Clamp (r->height[i] + height_add, -KPM_PRESENT_MAX_DISTANCE, KPM_PRESENT_MAX_DISTANCE);
	}
}
