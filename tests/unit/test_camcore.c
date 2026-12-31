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
// The rules used (rules_basic): distance 100, height 20, rotation rate 5, position rate 6, course 1, nothing else on.
//
// Partitions (what, partition, case):
//
//   restart         first use puts the spring at the wanted point, the velocity at the vehicle's    restart_first
//                   dt below 0, above 1, not a number; a changed movement type; a teleport          restart_conditions
//                   nothing changed (same type, no teleport, dt 0.01 and 1): stepped, not restarted  restart_conditions
//                   dt 0 moves nothing: the whole state is as it was, the output is the state's      hold_dt_zero
//   course          at 0, 60, 90 and 120 degrees between heading and travel: scaled by the cosine,
//                   then none                                                                        course_cosine
//                   the course (0, 0.25, 0.5), travel either side of the heading, at rest            course_share
//                   heading and travel across 180 degrees                                            course_straddle
//   yaw follow      one step moves by the ramp's exact solution, the short way round                 follow_step, follow_wrap
//                   three laps, the heading wrapped to 0..360: bounded change a step, yaw in +-180  follow_laps
//   rates           the follower and the spring take the mean of the last frame's rate and this one's  rate_mean
//   look            added to the yaw times motion; nothing without CAM_LOOK                          look_motion
//   spring          constant velocity: no lag; braking: runs on, then settles                        spring_no_lag, spring_brake
//   frame rate      a ride (straight 1 s at 800, bend 1 s at 0.8 rad/s, braking 0.5 s) at 30, 60
//                   and 144 steps a second, within 0.25 of 300 a second, with the velocity at the
//                   frame's end: course 1, 0.5 and 0 over a heading 20 degrees off the direction
//                   of travel (a slide) and on it; a bend off every rate's grid; the distance,
//                   height and both rates changing with the speed                                    ride_rates
//   settled         a rate whose rate times dt passes CAM_SETTLED: at its target; FLT_MAX rates
//                   (and dt 1) leave every output finite                                             settled_rates
//   shake           phases in turns advance by shake_hz times the ratio times dt, wrap on their own;
//                   the offset stays within shake * motion                                           shake_phases
//                   a huge shake_hz: phases in 0..1, the eye finite and within shake * motion        shake_huge_hz
//   roll, motion    roll = rules roll * input roll * motion; motion 0 turns every term off           roll_motion, motion_zero
//   CL_CamScale     value times motion held to 0..1, not a number as 0                              scale_motion
//   target          the view origin plus 64 along the camera's yaw and pitch; the wanted point      target_point
#include <float.h>
#include <math.h>
#include <string.h>

#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../client/cl_camcore.h"

static const camrules_t	rules_basic = { 0, 100, 20, 5, 6, 1, 0, 0, 0, 0 };

// an input at (x, y) with this heading, velocity and dt; motion 1
static camin_t Input (const camrules_t *r, float x, float y, float heading, float vx, float vy, float dt)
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

// whether every number of the output and the state is finite
static qboolean All_Finite (const camstate_t *s, const camout_t *out)
{
	int		i;

	for (i = 0; i < 3; i++)
		if (!isfinite (out->eye[i]) || !isfinite (out->target[i]) || !isfinite (s->pos[i]) || !isfinite (s->vel[i])
			|| !isfinite (s->pivot[i]) || !isfinite (s->want[i]))
			return false;
	for (i = 0; i < 6; i++)
		if (!isfinite (s->phase[i]))
			return false;
	return isfinite (out->roll) && isfinite (s->yaw) && isfinite (s->target);
}

// whether the count floats of a and b are equal one by one
static qboolean Same_Floats (const float *a, const float *b, int count)
{
	int		i;

	for (i = 0; i < count; i++)
		if (a[i] != b[i])
			return false;
	return true;
}

// whether two camera states hold the same numbers, member by member
static qboolean Same_State (const camstate_t *a, const camstate_t *b)
{
	return a->valid == b->valid && a->pm_type == b->pm_type && Same_Floats (a->pos, b->pos, 3)
		&& Same_Floats (a->vel, b->vel, 3) && a->yaw == b->yaw && Same_Floats (a->phase, b->phase, 6)
		&& Same_Floats (a->pivot, b->pivot, 3) && Same_Floats (a->want, b->want, 3) && a->target == b->target
		&& a->rotation_rate == b->rotation_rate && a->position_rate == b->position_rate;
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
	TEST_CHECK (s.pos[0] == out.eye[0] && s.want[0] == out.eye[0] && s.pivot[0] == 1000 && s.pivot[1] == 50);
	TEST_CHECK (s.rotation_rate == 5 && s.position_rate == 6 && s.target == 0 && s.yaw == 0);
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
		TEST_CHECK (All_Finite (&s, &out));
	}
	memset (&s, 0, sizeof (s));
	in = Input (&rules_basic, 0, 0, 0, 0, 0, 0.01f);
	CL_CamStep (&s, &in, &out);
	in.pivot[0] = 5000;
	in.dt = 1;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (s.pos[0] > 4700 && s.pos[0] < 4899);	// dt 1 is stepped, not restarted: the spring is nearly home
}

static void test_hold_dt_zero (void)
{
	camstate_t	s, before;
	camin_t		in = Input (&rules_basic, 0, 0, 20, 200, 0, 0.01f);
	camout_t	out, out2;
	camrules_t	r = rules_basic;

	r.on = CAM_SHAKE;
	r.shake = 4;
	r.shake_hz = 3;
	in.rules = &r;
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	CL_CamStep (&s, &in, &out);
	before = s;
	in.pivot[0] = 900;
	in.velocity[0] = 0;
	in.heading = 80;
	in.dt = 0;
	CL_CamStep (&s, &in, &out2);
	TEST_CHECK (Same_State (&before, &s));
	TEST_CHECK (fabsf (out2.eye[0] - out.eye[0]) < 1e-4f && fabsf (out2.eye[1] - out.eye[1]) < 1e-4f
		&& fabsf (out2.eye[2] - out.eye[2]) < 1e-4f);
}

static void test_course_cosine (void)
{
	// yaw = diff * cos (diff) from the heading 0
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 0, 600, 0)) < 1e-3f);
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 0, 300, 519.615f) - 30) < 0.01f);	// 60 degrees: 60 * 0.5
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 0, 0, 600)) < 0.01f);			// 90: cos 0
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 0, -300, 519.615f)) < 1e-3f);	// 120: reversing keeps the heading
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 90, 600, 0) - 90) < 0.01f);		// the heading itself is the base
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 0, 25, 43.3013f) - 30) < 0.01f);	// the speed does not matter: 60 degrees
}

// the course scales the turn toward the direction of travel; at rest, or with a course of 0, the yaw is the heading
static void test_course_share (void)
{
	camrules_t	r = rules_basic;

	r.course = 0.5f;
	TEST_CHECK (fabsf (Yaw_Of (&r, 0, 300, 519.615f) - 15) < 0.01f);			// 60 degrees: 0.5 * 0.5 * 60
	TEST_CHECK (fabsf (Yaw_Of (&r, 0, 300, -519.615f) + 15) < 0.01f);			// and the other way
	r.course = 0.25f;
	TEST_CHECK (fabsf (Yaw_Of (&r, 0, 300, 519.615f) - 7.5f) < 0.01f);
	r.course = 0;
	TEST_CHECK (fabsf (Yaw_Of (&r, 0, 300, 519.615f)) < 1e-3f);
	TEST_CHECK (fabsf (Yaw_Of (&r, 40, 300, 519.615f) - 40) < 1e-3f);
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 0, 0, 0)) < 1e-3f);				// at rest
	TEST_CHECK (fabsf (Yaw_Of (&rules_basic, 50, 0, 0) - 50) < 1e-3f);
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

// each follower is stepped at the mean of the last frame's rate and this frame's: rates 2 then 8 act as 5 for the yaw
// (as in follow_step) and rates 3 then 9 as 6 for the spring
static void test_rate_mean (void)
{
	camrules_t	slow = rules_basic, fast = rules_basic;
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	float		want;

	slow.rotation_rate = 2;
	slow.position_rate = 3;
	fast.rotation_rate = 8;
	fast.position_rate = 9;
	memset (&s, 0, sizeof (s));
	in = Input (&slow, 0, 0, 0, 0, 0, 0.01f);
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (s.rotation_rate == 2 && s.position_rate == 3);
	in = Input (&fast, 0, 0, 40, 0, 0, 0.1f);
	CL_CamStep (&s, &in, &out);
	want = 40 * (1 - (1 - expf (-0.5f)) / 0.5f);
	TEST_CHECK (fabsf (s.yaw - want) < 1e-3f);
	TEST_CHECK (s.rotation_rate == 8 && s.position_rate == 9);			// the next frame's last

	// the spring: a vehicle that stopped at once; the eye is 500 * 0.1 * e^-0.6 ahead of the wanted point
	memset (&s, 0, sizeof (s));
	in = Input (&slow, 0, 0, 0, 500, 0, 0.01f);
	CL_CamStep (&s, &in, &out);
	in = Input (&fast, 0, 0, 0, 0, 0, 0.1f);
	CL_CamStep (&s, &in, &out);
	want = -100 + 50 * expf (-0.6f);
	TEST_CHECK (fabsf (out.eye[0] - want) < 1e-3f);
	TEST_MSG ("eye %g, expected %g", out.eye[0], want);
}

static void test_look_motion (void)
{
	camrules_t	r = rules_basic;
	camstate_t	s;
	camin_t		in;
	camout_t	out;

	r.on = CAM_LOOK;
	r.look = 20;
	memset (&s, 0, sizeof (s));
	in = Input (&r, 0, 0, 0, 0, 0, 0.01f);
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw - 20) < 1e-3f);						// degrees added to the yaw
	r.look = -20;
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw + 20) < 1e-3f);
	r.look = 20;
	in.motion = 0.5f;												// times motion
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw - 10) < 1e-3f);
	in.motion = 5;													// held to 1
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw - 20) < 1e-3f);
	in.motion = NAN;												// not a number: none
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw) < 1e-3f);
	in.motion = 1;
	r.on = 0;														// without CAM_LOOK the number does nothing
	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (s.yaw) < 1e-3f);

	// on top of the course: 30 from 60 degrees off, and 10 of look
	r.on = CAM_LOOK;
	r.look = 10;
	TEST_CHECK (fabsf (Yaw_Of (&r, 0, 300, 519.615f) - 40) < 0.01f);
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
		in.pivot[0] += 500 * 0.02f;
		in.dt = 0.02f;
		CL_CamStep (&s, &in, &out);
		// the wanted point is 100 behind
		TEST_CHECK (fabsf (out.eye[0] - (in.pivot[0] - 100)) < 1e-2f);
		if (i == 0)
			TEST_MSG ("steady, no lag: %g", out.eye[0] - in.pivot[0]);
	}
	// a start 50 units off settles onto it
	s.pos[0] -= 50;
	for (i = 0; i < 400; i++)
	{
		in.pivot[0] += 500 * 0.02f;
		CL_CamStep (&s, &in, &out);
	}
	TEST_CHECK (fabsf (out.eye[0] - (in.pivot[0] - 100)) < 1e-2f);
}

static void test_spring_brake (void)
{
	camstate_t	s;
	camin_t		in = Input (&rules_basic, 0, 0, 0, 500, 0, 0.01f);
	camout_t	out;
	float		wanted;
	int			i;

	memset (&s, 0, sizeof (s));
	CL_CamStep (&s, &in, &out);
	in.velocity[0] = 0;				// the vehicle stops at once: the camera runs on, then settles
	in.dt = 0.1f;
	CL_CamStep (&s, &in, &out);
	wanted = in.pivot[0] - 100;		// at rest: distance 100
	TEST_CHECK (out.eye[0] > wanted + 10);
	TEST_MSG ("ahead of the wanted point by %g", out.eye[0] - wanted);
	for (i = 0; i < 300; i++)
		CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (out.eye[0] - wanted) < 0.05f);
	TEST_CHECK (fabsf (s.vel[0]) < 0.05f);
}

// ---- the ride: 1 s straight at 800 u/s, a 1 s bend at 0.8 rad/s, 0.5 s braking to rest ----

#define RIDE_V		800.0f		// the ride's speed, units a second
#define RIDE_TURN	0.8f		// the bend's yaw rate, radians a second
#define RIDE_BRAKE	1600.0f		// the braking, units a second each second

static float	ride_t0 = 1;			// when the bend starts, seconds
static float	ride_slide;				// degrees the heading is off the direction of travel
static float	ride_course = 1;		// the rules' course
static qboolean	ride_varying;			// the distance, height and rates follow the speed

// the view origin, the velocity and the heading at time t
static void Ride_At (float t, vec3_t pos, vec3_t vel, float *heading)
{
	float	tau, r = RIDE_V / RIDE_TURN, a, d;

	if (t <= ride_t0)
	{
		VectorSet (pos, RIDE_V * t, 0, 0);
		VectorSet (vel, RIDE_V, 0, 0);
		a = 0;
	}
	else if (t <= ride_t0 + 1)
	{
		a = RIDE_TURN * (t - ride_t0);
		VectorSet (pos, RIDE_V * ride_t0 + r * sinf (a), r * (1 - cosf (a)), 0);
		VectorSet (vel, RIDE_V * cosf (a), RIDE_V * sinf (a), 0);
	}
	else
	{
		tau = t - ride_t0 - 1;
		a = RIDE_TURN;
		d = RIDE_V * tau - 0.5f * RIDE_BRAKE * tau * tau;
		VectorSet (pos, RIDE_V * ride_t0 + r * sinf (a) + d * cosf (a), r * (1 - cosf (a)) + d * sinf (a), 0);
		VectorSet (vel, (RIDE_V - RIDE_BRAKE * tau) * cosf (a), (RIDE_V - RIDE_BRAKE * tau) * sinf (a), 0);
	}
	*heading = a * (180 / (float)M_PI) + ride_slide;
}

// the rules at the velocity: the basic ones with the ride's course, or with the distance, height and both rates over the
// speed (from 200 to 800 units a second)
static camrules_t Ride_Rules (const vec3_t vel)
{
	camrules_t	r = rules_basic;
	float		k = (sqrtf (vel[0] * vel[0] + vel[1] * vel[1]) - 200) / 600;

	r.course = ride_course;
	if (ride_varying)
	{
		k = k < 0 ? 0 : (k > 1 ? 1 : k);
		r.distance = 100 + 50 * k;
		r.height = 24 + 8 * k;
		r.rotation_rate = 2 + 6 * k;
		r.position_rate = 3 + 9 * k;
	}
	return r;
}

// the camera's eye at time t_at of the ride (a whole number of steps at this rate), stepping rate times a second with
// the velocity at the end of each step
static void Ride_Eye (int rate, float t_at, vec3_t eye)
{
	camstate_t	s;
	camin_t		in;
	camrules_t	r;
	camout_t	out = { { 0 } };
	vec3_t		pos, vel;
	float		heading;
	int			i, n = (int)(t_at * rate + 0.5f);

	memset (&s, 0, sizeof (s));
	for (i = 0; i <= n; i++)
	{
		Ride_At ((float)i / rate, pos, vel, &heading);
		r = Ride_Rules (vel);
		in = Input (&r, pos[0], pos[1], heading, vel[0], vel[1], i ? 1.0f / rate : 0.01f);
		CL_CamStep (&s, &in, &out);
	}
	VectorCopy (out.eye, eye);
}

// the worst difference from the 300 steps a second run, over the common times, for each of the rates
static void Ride_Worst (const int rates[3], float worst[3])
{
	static const float	times[] = { 0.5f, 1, 1.5f, 2, 13.0f / 6, 7.0f / 3, 2.5f };
	vec3_t	ref, eye;
	int		i, j, k;

	for (i = 0; i < 3; i++)
		worst[i] = 0;
	for (j = 0; j < 7; j++)
	{
		Ride_Eye (300, times[j], ref);
		for (i = 0; i < 3; i++)
		{
			Ride_Eye (rates[i], times[j], eye);
			for (k = 0; k < 3; k++)
				worst[i] = fmaxf (worst[i], fabsf (eye[k] - ref[k]));
		}
	}
}

// the ride at 30, 60 and 144 steps a second against 300, in each case within 0.25 units
static void test_ride_rates (void)
{
	static const int	rates[3] = { 30, 60, 144 };
	static const struct
	{
		const char	*name;
		float		course, slide, bend;
		qboolean	varying;
	} cases[] = {
		{ "course 1", 1, 0, 1, false },
		{ "course 1, a slide", 1, 20, 1, false },
		{ "course 0.5, a slide", 0.5f, 20, 1, false },
		{ "course 0, a slide", 0, 20, 1, false },
		{ "off the grid", 1, 0, 1.013f, false },
		{ "varying with the speed", 1, 0, 1, true },
		{ "varying, a slide, off the grid", 0.5f, 20, 1.013f, true },
	};
	float		worst[3];
	int			c, i;

	for (c = 0; c < (int)(sizeof (cases) / sizeof (cases[0])); c++)
	{
		ride_course = cases[c].course;
		ride_slide = cases[c].slide;
		ride_t0 = cases[c].bend;
		ride_varying = cases[c].varying;
		Ride_Worst (rates, worst);
		for (i = 0; i < 3; i++)
		{
			TEST_CHECK (worst[i] < 0.25f);
			TEST_MSG ("%s, %d a second: worst difference %g", cases[c].name, rates[i], worst[i]);
		}
	}
	ride_slide = 0;
	ride_t0 = 1;
	ride_course = 1;
	ride_varying = false;
}

// a rate whose rate times dt is past CAM_SETTLED is at its target, and a huge finite rate (to FLT_MAX, with dt up to 1)
// leaves every number finite
static void test_settled_rates (void)
{
	static const float	dts[] = { 1, 0.1f, 0.001f, 1e-6f };
	camrules_t	slow = rules_basic, huge = rules_basic;
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	int			i;

	huge.rotation_rate = huge.position_rate = FLT_MAX;
	for (i = 0; i < (int)(sizeof (dts) / sizeof (dts[0])); i++)
	{
		memset (&s, 0, sizeof (s));
		in = Input (&slow, 0, 0, 0, 0, 0, 0.01f);
		CL_CamStep (&s, &in, &out);
		in = Input (&huge, 100, 0, 40, 0, 0, dts[i]);
		CL_CamStep (&s, &in, &out);
		TEST_CASE_ ("dt %g", dts[i]);
		TEST_CHECK (All_Finite (&s, &out));
		TEST_CHECK (s.yaw == 40);											// at its target
		TEST_CHECK (s.pos[0] == s.want[0] && s.pos[1] == s.want[1] && s.pos[2] == s.want[2]);
		TEST_CHECK (out.eye[0] == s.want[0] && out.eye[1] == s.want[1] && out.eye[2] == s.want[2]);
		// the wanted point: 100 behind the eye along the yaw and 20 above it
		TEST_CHECK (fabsf (s.want[0] - (100 - 100 * cosf (40 * (float)M_PI / 180))) < 1e-3f
			&& fabsf (s.want[1] + 100 * sinf (40 * (float)M_PI / 180)) < 1e-3f && fabsf (s.want[2] - 20) < 1e-3f);

		in.heading = 120;													// again, now with FLT_MAX in both frames
		in.pivot[0] = 400;
		CL_CamStep (&s, &in, &out);
		TEST_CHECK (All_Finite (&s, &out));
		TEST_CHECK (s.yaw == 120 && s.pos[0] == s.want[0]);
	}

	// a rate below the limit is not at its target: 5 a second over a tenth of a second turns 40 degrees part of the way
	memset (&s, 0, sizeof (s));
	in = Input (&slow, 0, 0, 0, 0, 0, 0.01f);
	CL_CamStep (&s, &in, &out);
	in = Input (&slow, 0, 0, 40, 0, 0, 0.1f);
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (s.yaw > 0 && s.yaw < 20);
	TEST_CHECK (CAM_SETTLED == 30);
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
	r.shake = 3;
	memset (&s, 0, sizeof (s));
	in = Input (&r, 0, 0, 0, 0, 0, 0.1f);
	CL_CamStep (&s, &in, &out);		// the restart: phases 0
	TEST_CHECK (s.phase[0] == 0 && s.phase[5] == 0);
	TEST_CHECK (fabsf (out.eye[0] - s.pos[0]) < 1e-6f && fabsf (out.eye[2] - s.pos[2]) < 1e-6f);
	CL_CamStep (&s, &in, &out);
	// in turns: shake_hz times the ratio of each phase times dt
	TEST_CHECK (fabsf (s.phase[0] - 2 * 1.0f * 0.1f) < 1e-4f);
	TEST_CHECK (fabsf (s.phase[1] - 2 * 1.37f * 0.1f) < 1e-4f);
	TEST_CHECK (fabsf (s.phase[2] - 2 * 0.83f * 0.1f) < 1e-4f);
	TEST_CHECK (fabsf (s.phase[3] - 2 * 1.71f * 0.1f) < 1e-4f);
	TEST_CHECK (fabsf (s.phase[4] - 2 * 1.19f * 0.1f) < 1e-4f);
	TEST_CHECK (fabsf (s.phase[5] - 2 * 0.61f * 0.1f) < 1e-4f);
	for (i = 0; i < 500; i++)
	{
		CL_CamStep (&s, &in, &out);
		for (k = 0; k < 6; k++)
			TEST_CHECK (s.phase[k] >= 0 && s.phase[k] < 1);
		// the offset from the spring's position: within the amplitude on each axis
		TEST_CHECK (fabsf (out.eye[0] - s.pos[0]) <= 3.001f && fabsf (out.eye[1] - s.pos[1]) <= 3.001f
			&& fabsf (out.eye[2] - s.pos[2]) <= 3.001f);
	}
	in.motion = 0.5f;											// times the motion
	for (i = 0; i < 100; i++)
	{
		CL_CamStep (&s, &in, &out);
		TEST_CHECK (fabsf (out.eye[0] - s.pos[0]) <= 1.501f && fabsf (out.eye[1] - s.pos[1]) <= 1.501f
			&& fabsf (out.eye[2] - s.pos[2]) <= 1.501f);
	}
	in.motion = 5;												// held to 1
	for (i = 0; i < 100; i++)
	{
		CL_CamStep (&s, &in, &out);
		TEST_CHECK (fabsf (out.eye[0] - s.pos[0]) <= 3.001f && fabsf (out.eye[1] - s.pos[1]) <= 3.001f
			&& fabsf (out.eye[2] - s.pos[2]) <= 3.001f);
	}
}

// a huge shake_hz (the module's range goes to FLT_MAX): the phases stay in 0..1, the eye finite and within shake * motion
static void test_shake_huge_hz (void)
{
	static const float	hz[] = { FLT_MAX, 1e30f, 1e10f, 123456789.0f, 1e-30f };
	static const float	dts[] = { 0.1f, 1, 0.001f };
	camrules_t	r = rules_basic;
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	int			h, d, i, k;

	r.on = CAM_SHAKE;
	r.shake = 3;
	for (h = 0; h < (int)(sizeof (hz) / sizeof (hz[0])); h++)
		for (d = 0; d < 3; d++)
		{
			r.shake_hz = hz[h];
			memset (&s, 0, sizeof (s));
			in = Input (&r, 0, 0, 0, 0, 0, 0.01f);
			in.motion = 0.5f;
			CL_CamStep (&s, &in, &out);
			in.dt = dts[d];
			TEST_CASE_ ("%g Hz, dt %g", hz[h], dts[d]);
			for (i = 0; i < 50; i++)
			{
				CL_CamStep (&s, &in, &out);
				TEST_CHECK (All_Finite (&s, &out));
				for (k = 0; k < 6; k++)
					TEST_CHECK (s.phase[k] >= 0 && s.phase[k] < 1);
				TEST_CHECK (fabsf (out.eye[0] - s.pos[0]) <= 1.501f && fabsf (out.eye[1] - s.pos[1]) <= 1.501f
					&& fabsf (out.eye[2] - s.pos[2]) <= 1.501f);
			}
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
	in.motion = 1;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (out.roll - 10) < 1e-4f);
	in.roll = -20;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (fabsf (out.roll + 10) < 1e-4f);
}

static void test_motion_zero (void)
{
	camrules_t	r = rules_basic;
	camstate_t	s;
	camin_t		in;
	camout_t	out;
	int			i;

	r.on = CAM_SHAKE | CAM_LOOK;
	r.roll = 1;
	r.look = 20;
	r.shake = 5;
	r.shake_hz = 3;
	memset (&s, 0, sizeof (s));
	in = Input (&r, 0, 0, 0, 0, 0, 0.1f);
	in.roll = 30;
	in.motion = 0;
	for (i = 0; i < 20; i++)
		CL_CamStep (&s, &in, &out);
	TEST_CHECK (out.roll == 0 && fabsf (s.yaw) < 1e-4f);
	TEST_CHECK (fabsf (out.eye[0] - s.pos[0]) < 1e-5f && fabsf (out.eye[1] - s.pos[1]) < 1e-5f
		&& fabsf (out.eye[2] - s.pos[2]) < 1e-5f);
	in.motion = NAN;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (out.roll == 0 && All_Finite (&s, &out));
	in.motion = -1;
	CL_CamStep (&s, &in, &out);
	TEST_CHECK (out.roll == 0 && fabsf (s.yaw) < 1e-4f);
}

// the added field of view: value times motion held to 0..1, and not a number is 0
static void test_scale_motion (void)
{
	TEST_CHECK (CL_CamScale (10, 0.5f) == 5);
	TEST_CHECK (CL_CamScale (10, 1) == 10);
	TEST_CHECK (CL_CamScale (10, 0) == 0);
	TEST_CHECK (CL_CamScale (10, 5) == 10);							// held to 1
	TEST_CHECK (CL_CamScale (10, FLT_MAX) == 10);
	TEST_CHECK (CL_CamScale (10, INFINITY) == 10);
	TEST_CHECK (CL_CamScale (10, -1) == 0);							// and to 0
	TEST_CHECK (CL_CamScale (10, -INFINITY) == 0);
	TEST_CHECK (CL_CamScale (10, NAN) == 0);
	TEST_CHECK (CL_CamScale (-10, 0.5f) == -5);						// a value below 0 keeps its sign
	TEST_CHECK (CL_CamScale (0, 0.7f) == 0);
	TEST_CHECK (CL_CamScale (FLT_MAX, 1) == FLT_MAX);
	TEST_CHECK (isfinite (CL_CamScale (FLT_MAX, 0.5f)));
}

static void test_target_point (void)
{
	camstate_t	s;
	camin_t		in = Input (&rules_basic, 100, 200, 90, 0, 0, 0.01f);
	camout_t	out;

	memset (&s, 0, sizeof (s));
	in.pivot[2] = 30;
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
	{ "course_share", test_course_share },
	{ "follow_step", test_follow_step },
	{ "follow_wrap", test_follow_wrap },
	{ "follow_laps", test_follow_laps },
	{ "course_straddle", test_course_straddle },
	{ "rate_mean", test_rate_mean },
	{ "look_motion", test_look_motion },
	{ "spring_no_lag", test_spring_no_lag },
	{ "spring_brake", test_spring_brake },
	{ "ride_rates", test_ride_rates },
	{ "settled_rates", test_settled_rates },
	{ "shake_phases", test_shake_phases },
	{ "shake_huge_hz", test_shake_huge_hz },
	{ "roll_motion", test_roll_motion },
	{ "motion_zero", test_motion_zero },
	{ "scale_motion", test_scale_motion },
	{ "target_point", test_target_point },
	{ NULL, NULL }
};
