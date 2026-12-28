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
//
// The aim (rules_aim: rules_basic with CAM_AIM, aim_hold 0.6, aim_follow 12):
//
//   aim off         without CAM_AIM the aim, the look and hold_aim change nothing (bit for bit),
//                   and the yaw is the follower toward the course alone; CAM_AIM with a still
//                   look and no hold_aim is the same step (bit for bit)                            aim_off_same
//                   CAM_AIM turned on during a ride: idle is at the hold, no jump                   aim_switch_on
//   aiming          a change of the look's yaw: the yaw follows the aim's ramp at aim_follow        aim_turn
//                   a change of the look's pitch alone counts                                       aim_pitch_look
//                   the hold: on the aim for aim_hold after the last change, then back at follow    aim_hold_back
//                   hold_aim: on the aim at a restart and while set; nothing without CAM_AIM        aim_hold_aim
//   split           one step across the hold's end against two steps split there                    aim_split
//   rate            the ride with the look turned 60 degrees and back (aim = heading + look) at
//                   30, 60, 144 and 300 steps a second, within 0.25; the holds end off the 144
//                   grid                                                                            ride_rates_aim
//   wrap            the aim through 180 degrees: no jump, no side flip; back the short way          aim_wrap
//   restart         takes the look and the aim as they are (no false move), idle at the hold        aim_restart
//   dt 0            the new fields held; a look moved then is seen at the next step                 aim_dt_zero
//
// The player's adjustment (CL_CamAdjust, on rules_basic):
//
//   none            adds of 0: the rules are left byte for byte                                    adjust_zero
//   moved           +45 and +15: both ends of distance[] and height[]                               adjust_moves
//   floor           a negative add stops at 16; a module distance below 16 (8) stays as it is      adjust_floor
//   top             a distance stops at 1024, a height at 1024 and -1024                            adjust_top
//   not finite      not a number and either infinity count as 0                                     adjust_not_finite
//   restart         one restart with adjusted rules puts the eye at the wanted point of the sums    adjust_restart_point
//
// The projection (CL_CamProject; a view at the origin facing +x, 90 by 90 degrees, at 10, 20, 200 by 100):
//
//   in front        the centre, right, up; roll 90 turns right and up                               project_axes
//   not in front    behind; 0.5 units in front (1 unit is in)                                       project_behind
//   rectangle       outside; each edge exactly (in), just past it (out)                             project_edges
//   fields of view  10 and 170; a wide rectangle                                                    project_fov
#include <math.h>
#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../client/cl_camcore.h"

static const camrules_t	rules_basic = {
	0, { 100, 600 }, { 100, 150 }, { 20, 30 }, { 5, 5 }, { 6, 6 }, 1, 0, { 10, 30 }, 2, 2
};

static camrules_t Rules_Aim (void)
{
	camrules_t	r = rules_basic;

	r.on = CAM_AIM;
	r.aim_hold = 0.6f;
	r.aim_follow = 12;
	return r;
}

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
		&& a->blend == b->blend && a->look[0] == b->look[0] && a->look[1] == b->look[1] && a->aim == b->aim
		&& a->idle == b->idle;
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
static qboolean	ride_aim;			// the look turns 60 degrees and back, and the aim is the heading plus the look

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
		tau = fminf (t - ride_t0 - 1, RIDE_V / RIDE_BRAKE);	// at rest once stopped
		a = RIDE_W;
		d = RIDE_V * tau - 0.5f * RIDE_BRAKE * tau * tau;
		VectorSet (pos, RIDE_V * ride_t0 + r * sinf (a) + d * cosf (a), r * (1 - cosf (a)) + d * sinf (a), 0);
		VectorSet (vel, (RIDE_V - RIDE_BRAKE * tau) * cosf (a), (RIDE_V - RIDE_BRAKE * tau) * sinf (a), 0);
	}
	*heading = a * (180 / (float)M_PI) + ride_slide;
}

// the look's yaw at time t: 0, turned to 60 between 1 and 1.5 s and back between 3 and 3.5 s
static float Ride_Look (float t)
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
		if (ride_aim)
		{
			in.look[0] = Ride_Look ((float)i / rate);
			in.aim = heading + in.look[0];
		}
		CL_CamStep (&s, &in, &out);
	}
	VectorCopy (out.eye, eye);
}

// the worst difference from the 300 steps a second run, over the common times up to the ride's end, for each of the
// rates
static void Ride_Worst (const camrules_t *r, const int rates[3], float worst[3])
{
	static const float	plain[] = { 0.5f, 1, 1.5f, 2, 13.0f / 6, 7.0f / 3, 2.5f };
	static const float	aim[] = { 0.5f, 1, 1.5f, 2, 13.0f / 6, 7.0f / 3, 2.5f, 3, 3.5f, 23.0f / 6, 4, 4.5f };
	const float	*times = ride_aim ? aim : plain;
	vec3_t	ref, eye;
	int		i, j, k, n = ride_aim ? (int)(sizeof(aim) / sizeof(aim[0])) : (int)(sizeof(plain) / sizeof(plain[0]));

	for (i = 0; i < 3; i++)
		worst[i] = 0;
	for (j = 0; j < n; j++)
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

// the ride with the aim: the look turns 60 degrees between 1 and 1.5 s, holds (the hold ends at 2.1 s, off the 144
// grid), and turns back between 3 and 3.5 s (the hold ends at 4.1 s); at rest from 2.5 s
static void test_ride_rates_aim (void)
{
	static const int	rates[3] = { 30, 60, 144 };
	camrules_t	r = Rules_Aim ();
	float		worst[3];
	int			i;

	ride_aim = true;
	Ride_Worst (&r, rates, worst);
	for (i = 0; i < 3; i++)
	{
		TEST_CHECK (worst[i] < 0.25f);
		TEST_MSG ("the aim ride, %d a second: worst difference %g", rates[i], worst[i]);
	}
	ride_aim = false;
}

// a circle at 0.8 rad/s whose inputs (aim, look, hold_aim) change as given
static camin_t Lap_Input (const camrules_t *r, int i, qboolean aiming)
{
	float		a = 0.8f * i / 60;
	camin_t		in = Input (r, 1000 * sinf (a), 1000 * (1 - cosf (a)), anglemod (a * (180 / (float)M_PI)),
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

// the yaw of a step without the aim: the follower toward the course from the last step's target, at follow 5 (as the
// core computes it, to rounding)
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
		in = Lap_Input (&rules_basic, i, false);
		in.aim = 0;
		CL_CamStep (&a, &in, &oa);
		before = b;
		in = Lap_Input (&rules_basic, i, true);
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
	TEST_MSG ("the largest difference from the follower toward the course: %g", worst);
	TEST_CHECK (b.idle == 0 && c.idle == 0.6f);		// without CAM_AIM idle is the rules' hold (0 in rules_basic)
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
		in = Lap_Input (&rules_basic, i, false);
		CL_CamStep (&a, &in, &oa);
		in.rules = &r;
		in.look[0] = 30;		// a look held off the course, an aim elsewhere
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

	*in = Input (r, 0, 0, 0, 0, 0, 0.01f);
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

static void test_aim_hold_back (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	float		y1, yh = 0, want;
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
		if (k <= 12)		// on the aim for the hold's 0.6 s after the last move
			want = 40 + (y1 - 40) * expf (-12 * 0.05f * k);
		else				// then back to the course (0) at follow 5
			want = yh * expf (-5 * 0.05f * (k - 12));
		if (k == 12)
			yh = want;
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

	in = Input (&r, 0, 0, 0, 0, 0, 0.01f);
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
	TEST_CHECK (fabsf (s.yaw - 90) < 1e-4f);				// still within the hold
	for (k = 0; k < 40; k++)
		CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw) < 1);							// back on the course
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
	camin_t		in = Input (r, 300 * t, 0, 50 * t, 300, 0, n / 60.0f);

	in.aim = 30 + 70 * t;
	in.look[0] = k >= 6 ? 1.0f : 0.0f;
	return in;
}

// the hold ends at 0.7 s (step 42): one step of a thirtieth from step 41 to 43 against two split at 42 (the spring's
// own ramp is not split, so the eye agrees to the ride's tolerance at 30 a second)
static void test_aim_split (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	a, b;
	camin_t		in;
	camout_t	oa, ob;
	int			k;

	r.course = 0;		// the course is the heading: a ramp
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
// it swings back to the course (0) the short way, through -90, never through 180
static void test_aim_wrap (void)
{
	camrules_t	r = Rules_Aim ();
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	float		prev, lag, worst_step = 0, worst_lag = 0, least_lag = 360;
	int			k;
	qboolean	back = true;

	in = Input (&r, 0, 0, 0, 0, 0, 0.01f);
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
	camin_t		in = Input (&r, 0, 0, 0, 0, 0, 0.01f);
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

// the tangent CL_CamProject takes of half the field of view
static float Half_Tan (float fov)
{
	return tanf (fov * ((float)M_PI / 360));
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

// the rules are the same byte for byte (a float compare would take -0 for 0)
static qboolean Rules_Bytes_Same (const camrules_t *a, const camrules_t *b)
{
	const unsigned char	*pa = (const unsigned char *)a, *pb = (const unsigned char *)b;
	size_t				i;

	for (i = 0; i < sizeof (*a); i++)
		if (pa[i] != pb[i])
			return false;
	return true;
}

static void test_adjust_zero (void)
{
	camrules_t	r = rules_basic;

	CL_CamAdjust (&r, 0, 0);
	TEST_CHECK (Rules_Bytes_Same (&r, &rules_basic));
	CL_CamAdjust (&r, -0.0f, -0.0f);
	TEST_CHECK (Rules_Bytes_Same (&r, &rules_basic));
}

static void test_adjust_moves (void)
{
	camrules_t	r = rules_basic;

	CL_CamAdjust (&r, 45, 15);
	TEST_CHECK (r.distance[0] == 145 && r.distance[1] == 195);
	TEST_CHECK (r.height[0] == 35 && r.height[1] == 45);
	TEST_CHECK (r.speed[0] == 100 && r.speed[1] == 600 && r.follow[0] == 5 && r.spring[1] == 6);	// nothing else
	r = rules_basic;
	CL_CamAdjust (&r, -30, -50);
	TEST_CHECK (r.distance[0] == 70 && r.distance[1] == 120);
	TEST_CHECK (r.height[0] == -30 && r.height[1] == -20);
}

static void test_adjust_floor (void)
{
	camrules_t	r = rules_basic;

	CL_CamAdjust (&r, -200, 0);
	TEST_CHECK (r.distance[0] == 16 && r.distance[1] == 16);
	TEST_CHECK (r.height[0] == 20 && r.height[1] == 30);
	r = rules_basic;
	r.distance[0] = 8;
	CL_CamAdjust (&r, -50, 0);
	TEST_CHECK (r.distance[0] == 8 && r.distance[1] == 100);
	r.distance[0] = 0;
	CL_CamAdjust (&r, -200, 0);
	TEST_CHECK (r.distance[0] == 0 && r.distance[1] == 16);
	r.distance[0] = 8;
	CL_CamAdjust (&r, 45, 0);
	TEST_CHECK (r.distance[0] == 53);			// a positive add moves it as any other
}

static void test_adjust_top (void)
{
	camrules_t	r = rules_basic;

	CL_CamAdjust (&r, 2000, 2000);
	TEST_CHECK (r.distance[0] == 1024 && r.distance[1] == 1024);
	TEST_CHECK (r.height[0] == 1024 && r.height[1] == 1024);
	r = rules_basic;
	CL_CamAdjust (&r, 0, -3000);
	TEST_CHECK (r.height[0] == -1024 && r.height[1] == -1024);
	TEST_CHECK (r.distance[0] == 100 && r.distance[1] == 150);
}

static void test_adjust_not_finite (void)
{
	const float	bad[3] = { NAN, INFINITY, -INFINITY };
	camrules_t	r;
	int			i;

	for (i = 0; i < 3; i++)
	{
		r = rules_basic;
		CL_CamAdjust (&r, bad[i], bad[i]);
		TEST_CHECK (Rules_Bytes_Same (&r, &rules_basic));
		TEST_MSG ("case %d", i);
		CL_CamAdjust (&r, bad[i], 15);			// the other add still applies
		TEST_CHECK (r.distance[0] == 100 && r.distance[1] == 150 && r.height[0] == 35 && r.height[1] == 45);
		r = rules_basic;
		CL_CamAdjust (&r, 45, bad[i]);
		TEST_CHECK (r.distance[0] == 145 && r.distance[1] == 195 && r.height[0] == 20 && r.height[1] == 30);
	}
}

static void test_adjust_restart_point (void)
{
	camrules_t	r = rules_basic;
	camstate_t	s;
	camin_t		in;
	camout_t	out;

	CL_CamAdjust (&r, 45, 15);
	in = Input (&r, 1000, 50, 0, 0, 0, 0.01f);
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	// at rest, facing +x: eye - (100 + 45) * forward + (20 + 15) * up
	TEST_CHECK (fabsf (s.want[0] - 855) < 1e-3f && fabsf (s.want[1] - 50) < 1e-3f && fabsf (s.want[2] - 35) < 1e-3f);
	TEST_CHECK (fabsf (out.eye[0] - 855) < 1e-3f && fabsf (out.eye[1] - 50) < 1e-3f && fabsf (out.eye[2] - 35) < 1e-3f);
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
	{ "aim_off_same", test_aim_off_same },
	{ "aim_switch_on", test_aim_switch_on },
	{ "aim_turn", test_aim_turn },
	{ "aim_pitch_look", test_aim_pitch_look },
	{ "aim_hold_back", test_aim_hold_back },
	{ "aim_hold_aim", test_aim_hold_aim },
	{ "aim_split", test_aim_split },
	{ "ride_rates_aim", test_ride_rates_aim },
	{ "aim_wrap", test_aim_wrap },
	{ "aim_restart", test_aim_restart },
	{ "aim_dt_zero", test_aim_dt_zero },
	{ "adjust_zero", test_adjust_zero },
	{ "adjust_moves", test_adjust_moves },
	{ "adjust_floor", test_adjust_floor },
	{ "adjust_top", test_adjust_top },
	{ "adjust_not_finite", test_adjust_not_finite },
	{ "adjust_restart_point", test_adjust_restart_point },
	{ "project_axes", test_project_axes },
	{ "project_behind", test_project_behind },
	{ "project_edges", test_project_edges },
	{ "project_fov", test_project_fov },
	{ NULL, NULL }
};
