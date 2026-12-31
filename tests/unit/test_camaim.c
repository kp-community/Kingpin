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
// unit tests of the chase camera's core (client/cl_camcore.c): its turn to the aim and its projection. The expected
// values are written here by hand.
//
// The rules used (rules_plain): distance 100, height 20, rotation rate 5, position rate 6, course 1. The aim
// (Rules_Aim): rules_plain with CAM_AIM, recenter_wait 0.6, aim_rate 12.
//
//   aim off         without CAM_AIM the aim, the look and hold_aim change nothing (bit for bit),
//                   and the yaw is the follower toward its target alone; CAM_AIM with a still
//                   look and no hold_aim is the same step (bit for bit)                            aim_off_same
//                   CAM_AIM turned on during a ride: idle is at the wait, no jump                   aim_switch_on
//   aiming          a change of the look's yaw: the yaw follows the aim's ramp at aim_rate          aim_turn
//                   a change of the look's pitch alone counts                                       aim_pitch_look
//                   the wait: on the aim for recenter_wait after the last change, then back at
//                   the rotation rate                                                               aim_wait_back
//                   hold_aim: on the aim at a restart and while set; nothing without CAM_AIM        aim_hold_aim
//   split           one step across the wait's end against two steps split there                    aim_split
//   rate            a ride with the look turned 60 degrees and back (aim = heading + look) at
//                   30, 60 and 144 steps a second against 300, within 0.25; the waits end off the
//                   144 grid                                                                        ride_rates_aim
//   wrap            the aim through 180 degrees: no jump, no side flip; back the short way          aim_wrap
//   restart         takes the look and the aim as they are (no false move), idle at the wait        aim_restart
//   dt 0            the new fields held; a look moved then is seen at the next step                 aim_dt_zero
//   settled         an aim_rate whose rate times dt is past CAM_SETTLED puts the yaw on the aim     aim_settled
//
// The projection (CL_CamProject; a view at the origin facing +x, 90 by 90 degrees, at 10, 20, 200 by 100):
//
//   in front        the centre, right, up; roll 90 turns right and up                               project_axes
//   not in front    behind; 0.5 units in front (1 unit is in); not a number                         project_behind
//   rectangle       outside; each edge exactly (in), just past it (out)                             project_edges
//   fields of view  10 and 170; a wide rectangle                                                    project_fov
#include <math.h>
#include <string.h>

#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../client/cl_camcore.h"

// on, distance, height, rotation rate, position rate, course, roll, look, shake, shake_hz, aim_rate, recenter_wait
static const camrules_t	rules_plain = { 0, 100, 20, 5, 6, 1, 0, 2, 0, 2, 0, 0 };

static camrules_t Rules_Aim (void)
{
	camrules_t	r = rules_plain;

	r.on = CAM_AIM;
	r.recenter_wait = 0.6f;
	r.aim_rate = 12;
	return r;
}

static camin_t Step_Input (const camrules_t *r, float x, float y, float heading, float vx, float vy, float dt)
{
	camin_t	in;

	memset (&in, 0, sizeof (in));
	in.rules = r;
	in.pm_type = 7;
	in.pivot[0] = x;
	in.pivot[1] = y;
	in.velocity[0] = vx;
	in.velocity[1] = vy;
	in.heading = heading;
	in.motion = 1;
	in.dt = dt;
	return in;
}

static qboolean State_Same (const camstate_t *a, const camstate_t *b)
{
	int		i;

	for (i = 0; i < 6; i++)
		if (a->phase[i] != b->phase[i])
			return false;
	return VectorCompare ((float *)a->pos, (float *)b->pos) && VectorCompare ((float *)a->vel, (float *)b->vel)
		&& VectorCompare ((float *)a->pivot, (float *)b->pivot) && VectorCompare ((float *)a->want, (float *)b->want)
		&& a->valid == b->valid && a->yaw == b->yaw && a->pm_type == b->pm_type && a->target == b->target
		&& a->rotation_rate == b->rotation_rate && a->position_rate == b->position_rate && a->look[0] == b->look[0]
		&& a->look[1] == b->look[1] && a->aim == b->aim && a->idle == b->idle;
}

// ---- the ride: 1 s straight at 800 u/s, a 1 s bend at 0.8 rad/s, 0.5 s braking to rest; the look turns 60 degrees
// between 1 and 1.5 s and back between 3 and 3.5 s, and the aim is the heading plus the look ----

#define AIM_RIDE_SPEED		800.0f
#define AIM_RIDE_TURN		0.8f
#define AIM_RIDE_BRAKE		1600.0f

// the view origin, the velocity and the heading at time t
static void Aim_Ride_At (float t, vec3_t pos, vec3_t vel, float *heading)
{
	float	tau, r = AIM_RIDE_SPEED / AIM_RIDE_TURN, a, d;

	if (t <= 1)
	{
		VectorSet (pos, AIM_RIDE_SPEED * t, 0, 0);
		VectorSet (vel, AIM_RIDE_SPEED, 0, 0);
		a = 0;
	}
	else if (t <= 2)
	{
		a = AIM_RIDE_TURN * (t - 1);
		VectorSet (pos, AIM_RIDE_SPEED + r * sinf (a), r * (1 - cosf (a)), 0);
		VectorSet (vel, AIM_RIDE_SPEED * cosf (a), AIM_RIDE_SPEED * sinf (a), 0);
	}
	else
	{
		tau = fminf (t - 2, AIM_RIDE_SPEED / AIM_RIDE_BRAKE);	// at rest once stopped
		a = AIM_RIDE_TURN;
		d = AIM_RIDE_SPEED * tau - 0.5f * AIM_RIDE_BRAKE * tau * tau;
		VectorSet (pos, AIM_RIDE_SPEED + r * sinf (a) + d * cosf (a), r * (1 - cosf (a)) + d * sinf (a), 0);
		VectorSet (vel, (AIM_RIDE_SPEED - AIM_RIDE_BRAKE * tau) * cosf (a),
			(AIM_RIDE_SPEED - AIM_RIDE_BRAKE * tau) * sinf (a), 0);
	}
	*heading = a * (180 / (float)M_PI);
}

// the look's yaw at time t
static float Aim_Ride_Look (float t)
{
	if (t <= 1 || t >= 3.5f)
		return 0;
	if (t < 1.5f)
		return 120 * (t - 1);
	if (t <= 3)
		return 60;
	return 120 * (3.5f - t);
}

// the camera's eye at time t_at of the ride (a whole number of steps at this rate), stepping rate times a second with
// the velocity at the end of each step
static void Aim_Ride_Eye (const camrules_t *r, int rate, float t_at, vec3_t eye)
{
	camstate_t	s;
	camin_t		in;
	camout_t	out = { { 0 } };
	vec3_t		pos, vel;
	float		heading;
	int			i, n = (int)(t_at * rate + 0.5f);

	memset (&s, 0, sizeof (s));
	for (i = 0; i <= n; i++)
	{
		Aim_Ride_At ((float)i / rate, pos, vel, &heading);
		in = Step_Input (r, pos[0], pos[1], heading, vel[0], vel[1], i ? 1.0f / rate : 0.01f);
		in.look[0] = Aim_Ride_Look ((float)i / rate);
		in.aim = heading + in.look[0];
		CL_CamStep (&s, &in, &out);
	}
	VectorCopy (out.eye, eye);
}

// the waits end at 2.1 s and 4.1 s, off the 144 grid; at rest from 2.5 s
static void test_ride_rates_aim (void)
{
	static const int	rates[3] = { 30, 60, 144 };
	static const float	times[] = { 0.5f, 1, 1.5f, 2, 13.0f / 6, 7.0f / 3, 2.5f, 3, 3.5f, 23.0f / 6, 4, 4.5f };
	camrules_t	r = Rules_Aim ();
	vec3_t		ref, eye;
	float		worst[3] = { 0, 0, 0 };
	int			i, j, k;

	for (j = 0; j < (int)(sizeof(times) / sizeof(times[0])); j++)
	{
		Aim_Ride_Eye (&r, 300, times[j], ref);
		for (i = 0; i < 3; i++)
		{
			Aim_Ride_Eye (&r, rates[i], times[j], eye);
			for (k = 0; k < 3; k++)
				worst[i] = fmaxf (worst[i], fabsf (eye[k] - ref[k]));
		}
	}
	for (i = 0; i < 3; i++)
	{
		TEST_CHECK (worst[i] < 0.25f);
		TEST_MSG ("the aim ride, %d a second: worst difference %g", rates[i], worst[i]);
	}
}

// a circle at 0.8 rad/s whose inputs (aim, look, hold_aim) change when aiming is set
static camin_t Lap_Input (const camrules_t *r, int i, qboolean aiming)
{
	float		a = 0.8f * i / 60;
	camin_t		in = Step_Input (r, 1000 * sinf (a), 1000 * (1 - cosf (a)), anglemod (a * (180 / (float)M_PI)),
		800 * cosf (a), 800 * sinf (a), 1.0f / 60);

	if (aiming)
	{
		in.aim = 170 * sinf (i * 0.05f);
		in.look[0] = (float)(i % 7);
		in.look[1] = (float)(i % 3);
		in.hold_aim = (i / 10) % 2 ? true : false;
	}
	else
		in.aim = 90 * sinf (i * 0.05f);
	return in;
}

// the yaw of a step without the aim: the follower toward the target yaw from the last step's, at rotation rate 5
// (as the core computes it, to rounding)
static float Follow_Ref (const camstate_t *before, float target, float dt)
{
	float	a = 5 * dt, e = expf (-a), g = a > 1e-3f ? (1 - e) / a : 1 - a / 2;

	return remainderf (before->yaw + remainderf (before->target - before->yaw, 360) * (1 - e)
		+ remainderf (target - before->target, 360) * (1 - g), 360);
}

static void test_aim_off_same (void)
{
	camrules_t	aim = Rules_Aim ();
	camstate_t	a, b, c, before;
	camin_t		in;
	camout_t	oa, ob, oc;
	int			i;
	float		worst = 0;
	qboolean	same = true;

	memset (&a, 0, sizeof (a));
	memset (&b, 0, sizeof (b));
	memset (&c, 0, sizeof (c));
	for (i = 0; i < 240; i++)
	{
		in = Lap_Input (&rules_plain, i, false);
		in.aim = 0;
		CL_CamStep (&a, &in, &oa);
		before = b;
		in = Lap_Input (&rules_plain, i, true);
		CL_CamStep (&b, &in, &ob);
		if (i > 0)
			worst = fmaxf (worst, fabsf (remainderf (b.yaw - Follow_Ref (&before, b.target, in.dt), 360)));
		in = Lap_Input (&aim, i, false);
		CL_CamStep (&c, &in, &oc);
		if (a.yaw != b.yaw || a.yaw != c.yaw || !VectorCompare (a.pos, b.pos) || !VectorCompare (a.pos, c.pos)
			|| !VectorCompare (oa.eye, ob.eye) || !VectorCompare (oa.eye, oc.eye))
			same = false;
	}
	TEST_CHECK (same);
	TEST_CHECK (worst < 1e-4f);
	TEST_MSG ("the largest difference from the follower toward the target yaw: %g", worst);
	TEST_CHECK (b.idle == 0 && c.idle == 0.6f);		// without CAM_AIM idle is the rules' wait (0 in rules_plain)
}

static void test_aim_switch_on (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	a, b;
	camin_t		in;
	camout_t	oa, ob;
	int			i;
	qboolean	same = true;

	r.on = 0;
	memset (&a, 0, sizeof (a));
	memset (&b, 0, sizeof (b));
	for (i = 0; i < 240; i++)
	{
		if (i == 120)
			r.on = CAM_AIM;		// b's rules: turned on during the ride, with the look still
		in = Lap_Input (&rules_plain, i, false);
		CL_CamStep (&a, &in, &oa);
		in.rules = &r;
		in.look[0] = 30;		// a look held off the heading, an aim elsewhere
		CL_CamStep (&b, &in, &ob);
		if (i == 119)
			TEST_CHECK (b.idle == 0.6f);
		if (a.yaw != b.yaw || !VectorCompare (oa.eye, ob.eye))
			same = false;
	}
	TEST_CHECK (same);
}

// a camera at rest facing heading 0, the aim and the look at 0
static void Aim_Start (camstate_t *s, const camrules_t *r, camin_t *in)
{
	camout_t	out;

	*in = Step_Input (r, 0, 0, 0, 0, 0, 0.01f);
	memset (s, 0, sizeof (*s));
	CL_CamStep (s, in, &out);
}

static void test_aim_turn (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	float		want;

	Aim_Start (&s, &r, &in);
	TEST_CHECK (fabsf (s.yaw) < 1e-6f && s.idle == 0.6f);
	in.look[0] = 5;
	in.aim = 40;
	in.dt = 0.1f;
	CL_CamStep (&s, &in, &out);
	want = 40 * (1 - (1 - expf (-1.2f)) / 1.2f);	// the aim went from 0 to 40 over the frame, followed at 12
	TEST_CHECK (fabsf (s.yaw - want) < 1e-3f);
	TEST_MSG ("yaw %g, expected %g", s.yaw, want);
	TEST_CHECK (s.idle == 0 && s.aim == 40 && s.look[0] == 5);
}

static void test_aim_pitch_look (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	s;
	camin_t		in;
	camout_t	out;

	Aim_Start (&s, &r, &in);
	in.aim = 60;
	in.dt = 0.1f;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw) < 1e-6f);		// the aim moved, the look did not: not aiming
	in.look[1] = -5;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (s.yaw > 30 && s.idle == 0);	// the look's pitch moved: aiming
	TEST_MSG ("yaw %g", s.yaw);
}

static void test_aim_wait_back (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	float		y1, yw = 0, want;
	int			k;

	Aim_Start (&s, &r, &in);
	in.look[0] = 5;
	in.aim = 40;
	in.dt = 0.1f;
	CL_CamStep (&s, &in, &out);
	y1 = s.yaw;
	in.dt = 0.05f;
	for (k = 1; k <= 24; k++)
	{
		CL_CamStep (&s, &in, &out);
		if (k <= 12)		// on the aim for the wait's 0.6 s after the last move
			want = 40 + (y1 - 40) * expf (-12 * 0.05f * k);
		else				// then back to the target yaw (0) at the rotation rate, 5
			want = yw * expf (-5 * 0.05f * (k - 12));
		if (k == 12)
			yw = want;
		TEST_CHECK (fabsf (s.yaw - want) < 2e-3f);
		TEST_MSG ("step %d: yaw %g, expected %g", k, s.yaw, want);
	}
	TEST_CHECK (s.idle == 0.6f);
}

static void test_aim_hold_aim (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	int			k;

	in = Step_Input (&r, 0, 0, 0, 0, 0, 0.01f);
	in.aim = 90;
	in.hold_aim = true;
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw - 90) < 1e-4f && s.idle == 0);	// a restart with hold_aim is on the aim
	in.dt = 0.05f;
	for (k = 0; k < 60; k++)
		CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw - 90) < 1e-4f);
	in.hold_aim = false;
	for (k = 0; k < 11; k++)
		CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw - 90) < 1e-4f);				// still within the wait
	for (k = 0; k < 40; k++)
		CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw) < 1);							// back on the target yaw
	TEST_MSG ("yaw %g", s.yaw);
	r.on = 0;
	in.hold_aim = true;
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw) < 1e-6f);						// without CAM_AIM hold_aim does nothing
}

// the inputs of the split case at step k of 60 a second, for a step of n sixtieths: the heading, the aim and the eye
// move as ramps, and the look moves at 0.1 s (step 6)
static camin_t Split_Input (const camrules_t *r, int k, int n)
{
	float		t = k / 60.0f;
	camin_t		in = Step_Input (r, 300 * t, 0, 50 * t, 300, 0, n / 60.0f);

	in.aim = 30 + 70 * t;
	in.look[0] = k >= 6 ? 1.0f : 0.0f;
	return in;
}

// the wait ends at 0.7 s (step 42): one step of a thirtieth from step 41 to 43 against two split at 42 (the spring's
// own ramp is not split, so the eye agrees to the ride's tolerance at 30 a second)
static void test_aim_split (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	a, b;
	camin_t		in;
	camout_t	oa, ob;
	int			k;

	r.course = 0;		// the target yaw is the heading: a ramp
	memset (&a, 0, sizeof (a));
	for (k = 0; k <= 41; k++)
	{
		in = Split_Input (&r, k, 1);
		CL_CamStep (&a, &in, &oa);
	}
	b = a;
	in = Split_Input (&r, 43, 2);
	CL_CamStep (&a, &in, &oa);
	in = Split_Input (&r, 42, 1);
	CL_CamStep (&b, &in, &ob);
	in = Split_Input (&r, 43, 1);
	CL_CamStep (&b, &in, &ob);
	TEST_CHECK (fabsf (a.yaw - b.yaw) < 1e-5f);
	TEST_MSG ("yaw %.7g and %.7g", a.yaw, b.yaw);
	TEST_CHECK (fabsf (oa.eye[0] - ob.eye[0]) < 0.25f && fabsf (oa.eye[1] - ob.eye[1]) < 0.25f
		&& fabsf (oa.eye[2] - ob.eye[2]) < 0.25f);
	TEST_MSG ("eye %g %g against %g %g", oa.eye[0], oa.eye[1], ob.eye[0], ob.eye[1]);
	TEST_CHECK (a.idle == 0.6f && b.idle == 0.6f);
}

// the aim turns from 150 to 250 degrees over 2 s (through 180) and the camera follows it; then the player stops and
// it swings back to the target yaw (0) the short way, through -90, never through 180
static void test_aim_wrap (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	float		prev, lag, worst_step = 0, worst_lag = 0, least_lag = 360;
	int			k;
	qboolean	back = true;

	in = Step_Input (&r, 0, 0, 0, 0, 0, 0.01f);
	in.aim = 150;
	in.hold_aim = true;
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	in.hold_aim = false;
	in.dt = 1.0f / 60;
	prev = s.yaw;
	for (k = 1; k <= 120; k++)
	{
		in.aim = 150 + 100.0f * k / 120;
		in.look[0] = (float)k;
		CL_CamStep (&s, &in, &out);
		worst_step = fmaxf (worst_step, fabsf (remainderf (s.yaw - prev, 360)));
		lag = remainderf (in.aim - s.yaw, 360);
		worst_lag = fmaxf (worst_lag, lag);
		least_lag = fminf (least_lag, lag);
		prev = s.yaw;
	}
	TEST_CHECK (worst_step < 1.5f);					// 0.83 degrees a step at most, after the start
	TEST_CHECK (least_lag >= 0 && worst_lag < 5);	// always behind the aim, on the same side: no flip
	TEST_MSG ("largest step %g, lag %g to %g", worst_step, least_lag, worst_lag);
	for (k = 0; k < 180; k++)
	{
		CL_CamStep (&s, &in, &out);
		if (s.yaw < prev - 1e-4f || s.yaw > 1e-3f)
			back = false;
		prev = s.yaw;
	}
	TEST_CHECK (back && fabsf (s.yaw) < 0.1f);		// from -110 up to 0
	TEST_MSG ("yaw %g", s.yaw);
}

static void test_aim_restart (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	s;
	camin_t		in = Step_Input (&r, 0, 0, 0, 0, 0, 0.01f);
	camout_t	out;

	in.look[0] = 30;
	in.look[1] = 10;
	in.aim = 50;
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (s.look[0] == 30 && s.look[1] == 10 && s.aim == 50 && s.idle == 0.6f && fabsf (s.yaw) < 1e-6f);
	in.dt = 0.1f;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw) < 1e-6f && s.idle == 0.6f);	// the look as it was: no move
	in.teleport = true;
	in.look[0] = 70;
	CL_CamStep (&s, &in, &out);
	in.teleport = false;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw) < 1e-6f && s.look[0] == 70);	// a restart takes the moved look as it is
}

static void test_aim_dt_zero (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	s, before;
	camin_t		in;
	camout_t	out;

	Aim_Start (&s, &r, &in);
	in.dt = 0.1f;
	CL_CamStep (&s, &in, &out);
	before = s;
	in.look[0] = 8;
	in.aim = 60;
	in.dt = 0;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (State_Same (&before, &s));
	in.dt = 0.1f;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (s.idle == 0 && s.yaw > 5 && s.look[0] == 8);	// the move is seen at the next step
}

// an aim_rate so high that the follower has settled within the frame: the yaw is on the aim, a number
static void test_aim_settled (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	s;
	camin_t		in;
	camout_t	out;

	r.aim_rate = 1e30f;
	Aim_Start (&s, &r, &in);
	in.look[0] = 5;
	in.aim = 70;
	in.dt = 0.01f;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (s.yaw == 70);
	TEST_MSG ("yaw %g", s.yaw);
}

// ---- the projection ----

static camview_t View_Basic (void)
{
	camview_t	v;

	memset (&v, 0, sizeof (v));
	v.fov_x = v.fov_y = 90;
	v.x = 10;
	v.y = 20;
	v.width = 200;
	v.height = 100;
	return v;
}

// where the point is on the screen, as CL_CamProject answers
static qboolean Screen_Of (const camview_t *v, float px, float py, float pz, float screen[2])
{
	vec3_t	p;

	VectorSet (p, px, py, pz);
	return CL_CamProject (v, p, screen);
}

static qboolean Near (const float screen[2], float sx, float sy)
{
	return fabsf (screen[0] - sx) < 1e-3f && fabsf (screen[1] - sy) < 1e-3f;
}

static void test_project_axes (void)
{
	camview_t	v = View_Basic ();
	float		sc[2];

	TEST_CHECK (Screen_Of (&v, 100, 0, 0, sc) && Near (sc, 110, 70));
	TEST_CHECK (Screen_Of (&v, 100, -50, 0, sc) && Near (sc, 160, 70));		// -y is the view's right
	TEST_CHECK (Screen_Of (&v, 100, 0, 50, sc) && Near (sc, 110, 45));		// +z is up: toward the top
	v.angles[ROLL] = 90;
	TEST_CHECK (Screen_Of (&v, 100, 0, 50, sc) && Near (sc, 60, 70));
	TEST_CHECK (Screen_Of (&v, 100, -50, 0, sc) && Near (sc, 110, 45));
	VectorSet (v.origin, 10, 20, 30);
	VectorSet (v.angles, 0, 90, 0);							// facing +y: +x is its right
	TEST_CHECK (Screen_Of (&v, 60, 120, 30, sc) && Near (sc, 160, 70));
}

static void test_project_behind (void)
{
	camview_t	v = View_Basic ();
	float		sc[2];

	TEST_CHECK (!Screen_Of (&v, -100, 0, 0, sc));
	TEST_CHECK (!Screen_Of (&v, 0, 0, 0, sc));
	TEST_CHECK (!Screen_Of (&v, 0.5f, 0, 0, sc));
	TEST_CHECK (Screen_Of (&v, 1, 0, 0, sc) && Near (sc, 110, 70));
	TEST_CHECK (!Screen_Of (&v, NAN, 0, 0, sc));
}

// the tangent of half the field of view, as CL_CamProject takes it
static float Half_Tan (float fov)
{
	return (float)tan (fov * ((float)M_PI / 360));
}

static void test_project_edges (void)
{
	camview_t	v = View_Basic ();
	float		sc[2], tx = 100 * Half_Tan (v.fov_x), ty = 100 * Half_Tan (v.fov_y);

	TEST_CHECK (Screen_Of (&v, 100, 0, 0, sc) && Near (sc, 110, 70));
	TEST_CHECK (Screen_Of (&v, 100, -tx, 0, sc) && Near (sc, 210, 70));		// the right edge
	TEST_CHECK (Screen_Of (&v, 100, tx, 0, sc) && Near (sc, 10, 70));			// the left edge
	TEST_CHECK (Screen_Of (&v, 100, 0, ty, sc) && Near (sc, 110, 20));		// the top edge
	TEST_CHECK (Screen_Of (&v, 100, 0, -ty, sc) && Near (sc, 110, 120));		// the bottom edge
	TEST_CHECK (!Screen_Of (&v, 100, -tx * 1.001f, 0, sc));
	TEST_CHECK (!Screen_Of (&v, 100, tx * 1.001f, 0, sc));
	TEST_CHECK (!Screen_Of (&v, 100, 0, ty * 1.001f, sc));
	TEST_CHECK (!Screen_Of (&v, 100, 0, -ty * 1.001f, sc));
	TEST_CHECK (!Screen_Of (&v, 100, -150, 0, sc));
}

static void test_project_fov (void)
{
	camview_t	v = View_Basic ();
	float		sc[2];

	v.fov_x = 10;
	v.fov_y = 170;
	TEST_CHECK (Screen_Of (&v, 100, 0, 0, sc) && Near (sc, 110, 70));
	TEST_CHECK (Screen_Of (&v, 100, -50 * Half_Tan (10), 50 * Half_Tan (170), sc) && Near (sc, 160, 45));
	TEST_CHECK (!Screen_Of (&v, 100, -20, 0, sc));					// past 5 degrees to the right
	TEST_CHECK (Screen_Of (&v, 100, 0, -1000, sc) && Near (sc, 110, 70 + 50 * 10 / Half_Tan (170)));
	v.fov_x = 120;
	v.fov_y = 50;
	v.width = 1920;
	v.height = 200;
	TEST_CHECK (Screen_Of (&v, 100, -50 * Half_Tan (120), -50 * Half_Tan (50), sc)
		&& Near (sc, 10 + 960 * 1.5f, 20 + 100 * 1.5f));
}

TEST_LIST = {
	{ "aim_off_same", test_aim_off_same },
	{ "aim_switch_on", test_aim_switch_on },
	{ "aim_turn", test_aim_turn },
	{ "aim_pitch_look", test_aim_pitch_look },
	{ "aim_wait_back", test_aim_wait_back },
	{ "aim_hold_aim", test_aim_hold_aim },
	{ "aim_split", test_aim_split },
	{ "ride_rates_aim", test_ride_rates_aim },
	{ "aim_wrap", test_aim_wrap },
	{ "aim_restart", test_aim_restart },
	{ "aim_dt_zero", test_aim_dt_zero },
	{ "aim_settled", test_aim_settled },
	{ "project_axes", test_project_axes },
	{ "project_behind", test_project_behind },
	{ "project_edges", test_project_edges },
	{ "project_fov", test_project_fov },
	{ NULL, NULL }
};
