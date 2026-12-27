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
// unit tests of the chase camera's core (client/cl_camcore.c). The expected values are written here by hand.
//
// The rules used (rules_basic): speed 100 to 600; distance 100 to 150; height 20 to 30; follow 5; spring 6; course 1.
//
// Partitions (what, partition, case):
//
//   restart         first use puts the spring at the wanted point, the velocity at the vehicle's    restart_first
//                   dt below 0, above 1, not a number; a changed movement type; a teleport          restart_conditions
//                   nothing changed (same type, no teleport, dt 0.01 and 1): stepped, not restarted  restart_conditions
//                   dt 0 moves nothing: the whole state is as it was, the output is the state's      hold_dt_zero
//   course          at 0, 60, 90 and 120 degrees from the heading: faded by the cosine, then none   course_cosine
//                   at rest and below speed[0]: none, half and full                                  course_speed
//                   speed[0] 0: full at any speed above 0, none at rest                              course_speed_zero
//                   heading and course across 180 degrees                                            course_straddle
//   yaw follow      one step moves by the ramp's exact solution, the short way round                 follow_step, follow_wrap
//                   three laps, the heading wrapped to 0..360: bounded change a step, yaw in +-180  follow_laps
//   look            saturates at 45 either way; below that, look * rate * motion                     look_saturates
//   spring          constant velocity: no lag; braking: runs on, then settles                        spring_no_lag, spring_brake
//   rate            a ride (straight 1 s at 800, bend 1 s at 0.8 rad/s, braking 0.5 s) at 30, 60,
//                   144 and 300 steps a second, within 0.25 at follow 5, with the velocity at the
//                   frame's end: course 1, 0.5, 0; a heading 20 degrees off the course (a slide);
//                   a bend off every rate's grid; follow and spring blended by the speed            ride_rates_follow
//   shake           phases advance by 2 pi f dt, wrap on their own; the offset stays within shake    shake_phases
//   roll, motion    roll = rules roll * input roll * motion; motion 0 turns every term off           roll_motion, motion_zero
//   fov             the pair by speed, the word, each bit alone, times motion held to 0..1           fov_terms
//   target          the view origin plus 64 along the camera's yaw and pitch; the wanted point      target_point
#include <math.h>
#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../client/cl_camcore.h"

static const camrules_t	rules_basic = {
	0, { 100, 600 }, { 100, 150 }, { 20, 30 }, { 5, 5 }, { 6, 6 }, 1, 0, { 10, 30 }, 2, 2
};

static camin_t Input (const camrules_t *r, float x, float y, float heading, float vx, float vy, float dt)
{
	camin_t	in;

	memset (&in, 0, sizeof (in));
	in.rules = r;
	in.pm_type = 7;
	in.eye[0] = x;
	in.eye[1] = y;
	in.velocity[0] = vx;
	in.velocity[1] = vy;
	in.heading = heading;
	in.motion = 1;
	in.dt = dt;
	return in;
}

// one step from a fresh state, so the state's yaw is the target yaw
static float Yaw_Of (const camrules_t *r, float heading, float vx, float vy)
{
	camstate_t	s;
	camin_t		in = Input (r, 0, 0, heading, vx, vy, 0.01f);
	camout_t	out;

	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	return s.yaw;
}

static void test_restart_first (void)
{
	camstate_t	s;
	camin_t		in = Input (&rules_basic, 1000, 50, 0, 0, 0, 0.01f);
	camout_t	out;

	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (s.valid && s.pm_type == 7);
	// at rest: distance 100 behind along -x, height 20
	TEST_CHECK (fabsf (out.eye[0] - 900) < 1e-3f && fabsf (out.eye[1] - 50) < 1e-3f && fabsf (out.eye[2] - 20) < 1e-3f);
	in = Input (&rules_basic, 1000, 50, 0, 300, 0, 0.01f);
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (s.vel[0] == 300);
}

static void test_restart_conditions (void)
{
	static const float	dts[] = { -0.5f, 1.5f, NAN };
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	int			i;

	for (i = 0; i < 6; i++)
	{
		memset (&s, 0, sizeof (s));
		in = Input (&rules_basic, 0, 0, 0, 0, 0, 0.01f);
		CL_CamStep (&s, &in, &out);
		in = Input (&rules_basic, 5000, 0, 0, 0, 0, i < 3 ? dts[i] : 0.01f);
		if (i == 3)
			in.pm_type = 8;
		if (i == 4)
			in.teleport = true;
		// case 5: nothing changed
		CL_CamStep (&s, &in, &out);
		// restarted: at the wanted point, however far the eye went (the last case does not restart)
		TEST_CHECK (i < 5 ? fabsf (s.pos[0] - 4900) < 1e-3f : s.pos[0] < 4000);
		TEST_MSG ("case %d: pos %g", i, s.pos[0]);
	}
	memset (&s, 0, sizeof (s));
	in = Input (&rules_basic, 0, 0, 0, 0, 0, 0.01f);
	CL_CamStep (&s, &in, &out);
	in.eye[0] = 5000;
	in.dt = 1;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (s.pos[0] > 4700 && s.pos[0] < 4899);	// dt 1 is stepped, not restarted: the spring is nearly home
}

static qboolean State_Same (const camstate_t *a, const camstate_t *b)
{
	int		i;

	for (i = 0; i < 6; i++)
		if (a->phase[i] != b->phase[i])
			return false;
	return VectorCompare ((float *)a->pos, (float *)b->pos) && VectorCompare ((float *)a->vel, (float *)b->vel)
		&& VectorCompare ((float *)a->eye, (float *)b->eye) && VectorCompare ((float *)a->want, (float *)b->want)
		&& a->valid == b->valid && a->yaw == b->yaw && a->pm_type == b->pm_type && a->target == b->target
		&& a->blend == b->blend;
}

static void test_hold_dt_zero (void)
{
	camstate_t	s, before;
	camin_t		in = Input (&rules_basic, 0, 0, 20, 200, 0, 0.01f);
	camout_t	out, out2;
	camrules_t	r = rules_basic;

	r.on = CAM_SHAKE;
	in.rules = &r;
	r.shake_hz = 3;
	in.shake = 4;
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	CL_CamStep (&s, &in, &out);
	before = s;
	in.eye[0] = 900;
	in.velocity[0] = 0;
	in.heading = 80;
	in.dt = 0;
	CL_CamStep (&s, &in, &out2);
	TEST_CHECK (State_Same (&before, &s));
	TEST_CHECK (fabsf (out2.eye[0] - out.eye[0]) < 1e-4f && fabsf (out2.eye[2] - out.eye[2]) < 1e-4f);
}

static void test_course_cosine (void)
{
	// speed 600 (above speed[0]): yaw = diff * cos (diff) from the heading 0
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 0, 600, 0)) < 1e-3f);
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 0, 300, 519.615f) - 30) < 0.01f);	// 60 degrees: 60 * 0.5
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 0, 0, 600)) < 0.01f);			// 90: cos 0
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 0, -300, 519.615f)) < 1e-3f);	// 120: reversing keeps the heading
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 90, 600, 0) - 90) < 0.01f);		// the heading itself is the base
}

static void test_course_speed (void)
{
	// 60 degrees off at half of speed[0] = 100: 30 * 0.5; at rest none
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 0, 25, 43.3013f) - 15) < 0.01f);
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 0, 0, 0)) < 1e-3f);
}

static void test_course_speed_zero (void)
{
	camrules_t	r = rules_basic;

	r.speed[0] = 0;
	r.speed[1] = 100;
	TEST_CHECK (fabsf (Yaw_Of (&r, 0, 0.5f, 0.866025f) - 30) < 0.01f);
	TEST_CHECK (fabsf (Yaw_Of (&r, 0, 0, 0)) < 1e-3f);
}

static void test_follow_step (void)
{
	camstate_t	s;
	camin_t		in = Input (&rules_basic, 0, 0, 0, 0, 0, 0.01f);
	camout_t	out;
	float		want;

	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	in.heading = 40;
	in.dt = 0.1f;
	CL_CamStep (&s, &in, &out);
	want = 40 * (1 - (1 - expf (-0.5f)) / 0.5f);	// the target went from 0 to 40 over the frame: a ramp
	TEST_CHECK (fabsf (s.yaw - want) < 1e-3f);
	TEST_MSG ("yaw %g, expected %g", s.yaw, want);
}

static void test_follow_wrap (void)
{
	camstate_t	s;
	camin_t		in = Input (&rules_basic, 0, 0, 350, 0, 0, 0.01f);
	camout_t	out;

	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	in.heading = 10;
	in.dt = 0.1f;
	CL_CamStep (&s, &in, &out);
	// the short way: +20 degrees through 360, not -340; the state's yaw is kept in -180..180 (350 is -10)
	TEST_CHECK (fabsf (s.yaw - (-10 + 20 * (1 - (1 - expf (-0.5f)) / 0.5f))) < 1e-3f);
	TEST_MSG ("yaw %g", s.yaw);
}

static void test_course_straddle (void)
{
	// heading 179, the velocity 2 degrees past 180: the target is 179 + 2 cos 2 degrees, which is -179.001
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 179, -600 * cosf (1 * (float)M_PI / 180), -600 * sinf (1 * (float)M_PI / 180))
		- (-179.00122f)) < 0.01f);
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 359, 600, 0)) < 0.01f);
}

// three laps of a circle at 0.8 rad/s with the heading wrapped to 0..360: the yaw never turns by more than the lap's
// own rate in a step, and the state's yaw stays in -180..180
static void test_follow_laps (void)
{
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	float		prev = 0, worst = 0, a;
	int			i;

	memset (&s, 0, sizeof (s));
	for (i = 0; i < 60 * 24; i++)
	{
		a = 0.8f * i / 60;
		in = Input (&rules_basic, 1000 * sinf (a), 1000 * (1 - cosf (a)), anglemod (a * (180 / (float)M_PI)),
			800 * cosf (a), 800 * sinf (a), 1.0f / 60);
		CL_CamStep (&s, &in, &out);
		TEST_CHECK (s.yaw >= -180 && s.yaw <= 180);
		if (i > 1)
			worst = fmaxf (worst, fabsf (remainderf (s.yaw - prev, 360)));
		prev = s.yaw;
	}
	TEST_CHECK (worst < 1.5f);
	TEST_MSG ("the largest turn in a step: %g degrees", worst);
}

static void test_look_saturates (void)
{
	camrules_t	r = rules_basic;
	camstate_t	s;
	camin_t		in;
	camout_t	out;

	r.on = CAM_LOOK;
	r.look = 2;
	memset (&s, 0, sizeof (s));
	in = Input (&r, 0, 0, 0, 0, 0, 0.01f);
	in.yaw_rate = 100;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw - 45) < 1e-3f);
	memset (&s, 0, sizeof (s));
	in.yaw_rate = -100;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw + 45) < 1e-3f);
	memset (&s, 0, sizeof (s));
	in.yaw_rate = 100;
	in.motion = 0.1f;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw - 20) < 1e-3f);
	r.on = 0;
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw) < 1e-3f);	// without CAM_LOOK the yaw rate does nothing
}

static void test_spring_no_lag (void)
{
	camstate_t	s;
	camin_t		in = Input (&rules_basic, 0, 0, 0, 500, 0, 0.01f);
	camout_t	out;
	int			i;

	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	for (i = 0; i < 400; i++)
	{
		in.eye[0] += 500 * 0.02f;
		in.dt = 0.02f;
		CL_CamStep (&s, &in, &out);
		// the wanted point: speed 500 is 0.8 of the way, distance 140
		TEST_CHECK (fabsf (out.eye[0] - (in.eye[0] - 140)) < 1e-2f);
		if (i == 0)
			TEST_MSG ("steady, no lag: %g", out.eye[0] - in.eye[0]);
	}
	// a start 50 units off settles onto it
	s.pos[0] -= 50;
	for (i = 0; i < 400; i++)
	{
		in.eye[0] += 500 * 0.02f;
		CL_CamStep (&s, &in, &out);
	}
	TEST_CHECK (fabsf (out.eye[0] - (in.eye[0] - 140)) < 1e-2f);
}

static void test_spring_brake (void)
{
	camrules_t	r = rules_basic;
	camstate_t	s;
	camin_t		in = Input (&r, 0, 0, 0, 500, 0, 0.01f);
	camout_t	out;
	float		wanted;
	int			i;

	r.distance[1] = r.distance[0];	// the wanted point does not depend on the speed
	r.height[1] = r.height[0];
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	in.velocity[0] = 0;				// the vehicle stops at once: the camera runs on, then settles
	in.dt = 0.1f;
	CL_CamStep (&s, &in, &out);
	wanted = in.eye[0] - 100;		// at rest: distance 100
	TEST_CHECK (out.eye[0] > wanted + 10);
	TEST_MSG ("ahead of the wanted point by %g", out.eye[0] - wanted);
	for (i = 0; i < 300; i++)
		CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (out.eye[0] - wanted) < 0.05f);
	TEST_CHECK (fabsf (s.vel[0]) < 0.05f);
}

// ---- the ride: 1 s straight at 800 u/s, a 1 s bend at 0.8 rad/s, 0.5 s braking to rest ----

#define RIDE_V		800.0f
#define RIDE_W		0.8f
#define RIDE_BRAKE	1600.0f

static float	ride_t0 = 1;		// when the bend starts
static float	ride_slide;			// degrees the heading is off the course

// the view origin, the velocity and the heading at time t
static void Ride_At (float t, vec3_t pos, vec3_t vel, float *heading)
{
	float	tau, r = RIDE_V / RIDE_W, a, d;

	if (t <= ride_t0)
	{
		VectorSet (pos, RIDE_V * t, 0, 0);
		VectorSet (vel, RIDE_V, 0, 0);
		a = 0;
	}
	else if (t <= ride_t0 + 1)
	{
		a = RIDE_W * (t - ride_t0);
		VectorSet (pos, RIDE_V * ride_t0 + r * sinf (a), r * (1 - cosf (a)), 0);
		VectorSet (vel, RIDE_V * cosf (a), RIDE_V * sinf (a), 0);
	}
	else
	{
		tau = t - ride_t0 - 1;
		a = RIDE_W;
		d = RIDE_V * tau - 0.5f * RIDE_BRAKE * tau * tau;
		VectorSet (pos, RIDE_V * ride_t0 + r * sinf (a) + d * cosf (a), r * (1 - cosf (a)) + d * sinf (a), 0);
		VectorSet (vel, (RIDE_V - RIDE_BRAKE * tau) * cosf (a), (RIDE_V - RIDE_BRAKE * tau) * sinf (a), 0);
	}
	*heading = a * (180 / (float)M_PI) + ride_slide;
}

// the camera's eye at time t_at of the ride (a whole number of steps at this rate), stepping rate times a second with
// the velocity at the end of each step
static void Ride_Eye (const camrules_t *r, int rate, float t_at, vec3_t eye)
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
		Ride_At ((float)i / rate, pos, vel, &heading);
		in = Input (r, pos[0], pos[1], heading, vel[0], vel[1], i ? 1.0f / rate : 0.01f);
		CL_CamStep (&s, &in, &out);
	}
	VectorCopy (out.eye, eye);
}

// the worst difference from the 300 steps a second run, over the common times, for each of the rates
static void Ride_Worst (const camrules_t *r, const int rates[3], float worst[3])
{
	static const float	times[] = { 0.5f, 1, 1.5f, 2, 13.0f / 6, 7.0f / 3, 2.5f };
	vec3_t	ref, eye;
	int		i, j, k;

	for (i = 0; i < 3; i++)
		worst[i] = 0;
	for (j = 0; j < 7; j++)
	{
		Ride_Eye (r, 300, times[j], ref);
		for (i = 0; i < 3; i++)
		{
			Ride_Eye (r, rates[i], times[j], eye);
			for (k = 0; k < 3; k++)
				worst[i] = fmaxf (worst[i], fabsf (eye[k] - ref[k]));
		}
	}
}

// the ride at 30, 60 and 144 steps a second against 300, in each case within 0.25 units
static void test_ride_rates_follow (void)
{
	static const int	rates[3] = { 30, 60, 144 };
	static const struct
	{
		const char	*name;
		float		course, slide, bend, follow[2], spring[2];
	} cases[] = {
		{ "course 1", 1, 0, 1, { 5, 5 }, { 6, 6 } },
		{ "course 0.5", 0.5f, 0, 1, { 5, 5 }, { 6, 6 } },
		{ "course 0", 0, 0, 1, { 5, 5 }, { 6, 6 } },
		{ "slide", 1, 20, 1, { 5, 5 }, { 6, 6 } },
		{ "off the grid", 1, 0, 1.013f, { 5, 5 }, { 6, 6 } },
		{ "blended", 1, 0, 1, { 2, 8 }, { 3, 12 } },
	};
	camrules_t	r;
	float		worst[3];
	int			c, i;

	for (c = 0; c < 6; c++)
	{
		r = rules_basic;
		r.course = cases[c].course;
		memcpy (r.follow, cases[c].follow, sizeof (r.follow));
		memcpy (r.spring, cases[c].spring, sizeof (r.spring));
		ride_slide = cases[c].slide;
		ride_t0 = cases[c].bend;
		Ride_Worst (&r, rates, worst);
		for (i = 0; i < 3; i++)
		{
			TEST_CHECK (worst[i] < 0.25f);
			TEST_MSG ("%s, %d a second: worst difference %g", cases[c].name, rates[i], worst[i]);
		}
	}
	ride_slide = 0;
	ride_t0 = 1;
}

static void test_shake_phases (void)
{
	camrules_t	r = rules_basic;
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	int			i, k;

	r.on = CAM_SHAKE;
	r.shake_hz = 2;
	memset (&s, 0, sizeof (s));
	in = Input (&r, 0, 0, 0, 0, 0, 0.1f);
	in.shake = 3;
	CL_CamStep (&s, &in, &out);		// the restart: phases 0
	TEST_CHECK (s.phase[0] == 0 && s.phase[5] == 0);
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.phase[0] - 2 * (float)M_PI * 2 * 1.0f * 0.1f) < 1e-4f);
	TEST_CHECK (fabsf (s.phase[1] - 2 * (float)M_PI * 2 * 1.37f * 0.1f) < 1e-4f);
	TEST_CHECK (fabsf (s.phase[5] - 2 * (float)M_PI * 2 * 0.61f * 0.1f) < 1e-4f);
	for (i = 0; i < 500; i++)
	{
		CL_CamStep (&s, &in, &out);
		for (k = 0; k < 6; k++)
			TEST_CHECK (s.phase[k] >= 0 && s.phase[k] < 2 * (float)M_PI);
		// the offset from the spring's position: within the amplitude on each axis
		TEST_CHECK (fabsf (out.eye[0] - s.pos[0]) <= 3.001f && fabsf (out.eye[1] - s.pos[1]) <= 3.001f
			&& fabsf (out.eye[2] - s.pos[2]) <= 3.001f);
	}
}

static void test_roll_motion (void)
{
	camrules_t	r = rules_basic;
	camstate_t	s;
	camin_t		in;
	camout_t	out;

	r.roll = 0.5f;
	memset (&s, 0, sizeof (s));
	in = Input (&r, 0, 0, 0, 0, 0, 0.01f);
	in.roll = 20;
	in.motion = 0.5f;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (out.roll - 5) < 1e-4f);
}

static void test_motion_zero (void)
{
	camrules_t	r = rules_basic;
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	int			i;

	r.on = CAM_FOV | CAM_FOV_WORD | CAM_SHAKE | CAM_LOOK;
	r.roll = 1;
	r.look = 2;
	r.shake_hz = 3;
	memset (&s, 0, sizeof (s));
	in = Input (&r, 0, 0, 0, 0, 0, 0.1f);
	in.roll = 30;
	in.yaw_rate = 50;
	in.shake = 5;
	in.fov_word = 12;
	in.motion = 0;
	for (i = 0; i < 20; i++)
		CL_CamStep (&s, &in, &out);
	TEST_CHECK (out.roll == 0 && out.fov == 0 && fabsf (s.yaw) < 1e-4f);
	TEST_CHECK (fabsf (out.eye[0] - s.pos[0]) < 1e-5f && fabsf (out.eye[1] - s.pos[1]) < 1e-5f
		&& fabsf (out.eye[2] - s.pos[2]) < 1e-5f);
	in.motion = NAN;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (out.roll == 0 && out.fov == 0);
}

static void test_fov_terms (void)
{
	camrules_t	r = rules_basic;

	r.on = CAM_FOV;
	TEST_CHECK (fabsf (CL_CamFov (&r, 0, 5, 1) - 10) < 1e-4f);
	TEST_CHECK (fabsf (CL_CamFov (&r, 350, 5, 1) - 20) < 1e-4f);	// halfway between 100 and 600 is 350
	TEST_CHECK (fabsf (CL_CamFov (&r, 5000, 5, 1) - 30) < 1e-4f);
	TEST_CHECK (fabsf (CL_CamFov (&r, 350, 5, 0.5f) - 10) < 1e-4f);
	r.on = CAM_FOV_WORD;
	TEST_CHECK (fabsf (CL_CamFov (&r, 350, 5, 1) - 5) < 1e-4f);
	r.on = CAM_FOV | CAM_FOV_WORD;
	TEST_CHECK (fabsf (CL_CamFov (&r, 350, 5, 1) - 25) < 1e-4f);
	r.on = 0;
	TEST_CHECK (CL_CamFov (&r, 350, 5, 1) == 0);
	r.on = CAM_FOV;
	TEST_CHECK (CL_CamFov (&r, 350, 5, NAN) == 0);
	TEST_CHECK (fabsf (CL_CamFov (&r, 350, 5, 5) - 20) < 1e-4f);	// motion held to 1
	TEST_CHECK (CL_CamFov (&r, 350, 5, -1) == 0);
}

static void test_target_point (void)
{
	camstate_t	s;
	camin_t		in = Input (&rules_basic, 100, 200, 90, 0, 0, 0.01f);
	camout_t	out;

	memset (&s, 0, sizeof (s));
	in.eye[2] = 30;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (out.target[0] - 100) < 1e-3f && fabsf (out.target[1] - 264) < 1e-3f
		&& fabsf (out.target[2] - 30) < 1e-3f);
	// pitched 30 degrees down, facing +y: the direction is (0, cos 30, -sin 30), the up vector (0, sin 30, cos 30); at
	// rest the wanted point is 100 behind and 20 above
	memset (&s, 0, sizeof (s));
	in.pitch = 30;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (out.target[0] - 100) < 1e-3f && fabsf (out.target[1] - (200 + 64 * 0.866025f)) < 1e-3f
		&& fabsf (out.target[2] - (30 - 32)) < 1e-3f);
	TEST_CHECK (fabsf (out.eye[0] - 100) < 1e-3f && fabsf (out.eye[1] - (200 - 86.6025f + 10)) < 1e-3f
		&& fabsf (out.eye[2] - (30 + 50 + 17.3205f)) < 1e-3f);
	TEST_MSG ("eye %g %g %g", out.eye[0], out.eye[1], out.eye[2]);
}

TEST_LIST = {
	{ "restart_first", test_restart_first },
	{ "restart_conditions", test_restart_conditions },
	{ "hold_dt_zero", test_hold_dt_zero },
	{ "course_cosine", test_course_cosine },
	{ "course_speed", test_course_speed },
	{ "course_speed_zero", test_course_speed_zero },
	{ "follow_step", test_follow_step },
	{ "follow_wrap", test_follow_wrap },
	{ "follow_laps", test_follow_laps },
	{ "course_straddle", test_course_straddle },
	{ "look_saturates", test_look_saturates },
	{ "spring_no_lag", test_spring_no_lag },
	{ "spring_brake", test_spring_brake },
	{ "ride_rates_follow", test_ride_rates_follow },
	{ "shake_phases", test_shake_phases },
	{ "roll_motion", test_roll_motion },
	{ "motion_zero", test_motion_zero },
	{ "fov_terms", test_fov_terms },
	{ "target_point", test_target_point },
	{ NULL, NULL }
};
