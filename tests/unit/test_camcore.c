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
//                   dt 0 moves nothing, the output is the state's; dt 1 does not restart           hold_dt_zero
//   course          at 0, 60, 90 and 120 degrees from the heading: faded by the cosine, then none   course_cosine
//                   at rest and below speed[0]: none, half and full                                  course_speed
//                   speed[0] 0: full at any speed above 0, none at rest                              course_speed_zero
//   yaw follow      one step moves by 1 - exp (-follow dt) of the difference, the short way round    follow_step, follow_wrap
//   look            saturates at 45 either way; below that, look * rate * motion                     look_saturates
//   spring          constant velocity: no lag; braking: runs on, then settles                        spring_no_lag, spring_brake
//   rate            a ride (straight 1 s at 800, bend 1 s at 0.8 rad/s, braking 0.5 s) at 30, 60, 144 and   ride_rates,
//                   300 steps a second: the same eye within 0.25 with the yaw rigid; bounds with follow 5  ride_rates_follow
//   shake           phases advance by 2 pi f dt, wrap on their own; the offset stays within shake    shake_phases, shake_bound
//   roll, motion    roll = rules roll * input roll * motion; motion 0 turns every term off           roll_motion, motion_zero
//   fov             the pair by speed, the word, each bit alone, times motion                        fov_terms
//   target          the view origin plus 64 along the camera's yaw and pitch                         target_point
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
		if (i == 5)
			in.pm_type = 7;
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

static void test_hold_dt_zero (void)
{
	camstate_t	s, before;
	camin_t		in = Input (&rules_basic, 0, 0, 0, 200, 0, 0.01f);
	camout_t	out, out2;
	camrules_t	r = rules_basic;
	int			i;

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
	in.dt = 0;
	CL_CamStep (&s, &in, &out2);
	TEST_CHECK (VectorCompare (before.pos, s.pos) && VectorCompare (before.vel, s.vel));
	for (i = 0; i < 6; i++)
		TEST_CHECK (before.phase[i] == s.phase[i]);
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
	want = 40 * (1 - expf (-5 * 0.1f));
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
	// the short way: +20 degrees through 360, not -340
	TEST_CHECK (fabsf (s.yaw - (350 + 20 * (1 - expf (-0.5f)))) < 1e-3f);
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
#define RIDE_END	2.5f

static void Ride_At (float t, vec3_t pos, vec3_t vel, float *heading)
{
	float	tau, r = RIDE_V / RIDE_W, a, d;

	if (t <= 1)
	{
		VectorSet (pos, RIDE_V * t, 0, 0);
		VectorSet (vel, RIDE_V, 0, 0);
		*heading = 0;
	}
	else if (t <= 2)
	{
		a = RIDE_W * (t - 1);
		VectorSet (pos, RIDE_V + r * sinf (a), r * (1 - cosf (a)), 0);
		VectorSet (vel, RIDE_V * cosf (a), RIDE_V * sinf (a), 0);
		*heading = a * (180 / (float)M_PI);
	}
	else
	{
		tau = t - 2;
		a = RIDE_W;
		d = RIDE_V * tau - 0.5f * RIDE_BRAKE * tau * tau;
		VectorSet (pos, RIDE_V + r * sinf (a) + d * cosf (a), r * (1 - cosf (a)) + d * sinf (a), 0);
		VectorSet (vel, (RIDE_V - RIDE_BRAKE * tau) * cosf (a), (RIDE_V - RIDE_BRAKE * tau) * sinf (a), 0);
		*heading = a * (180 / (float)M_PI);
	}
}

// the camera's eye at time t_at of the ride (a whole number of steps at this rate), stepping rate times a second; the
// velocity passed is the frame's mean: the distance the view origin went over the frame's time
static void Ride_Eye (const camrules_t *r, int rate, float t_at, vec3_t eye)
{
	camstate_t	s;
	camin_t		in;
	camout_t	out = { { 0 } };
	vec3_t		pos, prev = { 0, 0, 0 }, vel;
	float		heading;
	int			i, n = (int)(t_at * rate + 0.5f);

	memset (&s, 0, sizeof (s));
	for (i = 0; i <= n; i++)
	{
		Ride_At ((float)i / rate, pos, vel, &heading);
		if (i)
		{
			VectorSubtract (pos, prev, vel);
			VectorScale (vel, rate, vel);
		}
		VectorCopy (pos, prev);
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

// the spring is exact over a frame of constant velocity: with the yaw rigid on the heading, the ride (a bend, then a
// stop) comes out the same at every rate within 0.25 units
static void test_ride_rates (void)
{
	static const int	rates[3] = { 30, 60, 144 };
	camrules_t	r = rules_basic;
	float		worst[3];
	int			i;

	r.follow[0] = r.follow[1] = 1000;
	Ride_Worst (&r, rates, worst);
	for (i = 0; i < 3; i++)
	{
		TEST_CHECK (worst[i] < 0.25f);
		TEST_MSG ("%d a second: worst difference %g", rates[i], worst[i]);
	}
}

// with the yaw following the heading at follow 5, the yaw is a first-order lag sampled once a frame, so a turning
// heading leaves a difference that falls with the step: bounds as measured
static void test_ride_rates_follow (void)
{
	static const int	rates[3] = { 30, 60, 144 };
	static const float	bound[3] = { 1.6f, 0.75f, 0.25f };
	float		worst[3];
	int			i;

	Ride_Worst (&rules_basic, rates, worst);
	for (i = 0; i < 3; i++)
	{
		TEST_CHECK (worst[i] < bound[i]);
		TEST_MSG ("%d a second: worst difference %g, bound %g", rates[i], worst[i], bound[i]);
	}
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
	{ "look_saturates", test_look_saturates },
	{ "spring_no_lag", test_spring_no_lag },
	{ "spring_brake", test_spring_brake },
	{ "ride_rates", test_ride_rates },
	{ "ride_rates_follow", test_ride_rates_follow },
	{ "shake_phases", test_shake_phases },
	{ "roll_motion", test_roll_motion },
	{ "motion_zero", test_motion_zero },
	{ "fov_terms", test_fov_terms },
	{ "target_point", test_target_point },
	{ NULL, NULL }
};
