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
// unit tests of the client's movement prediction (client/cl_predcore.c) with the engine's own movement (PM_Step,
// qcommon/pmove.c) on small fake worlds: a floor at z = 0, and a floor with one step in it
//
// Partitions of the movement state record and the movement type (what, partition, case):
//
//   the record     the snapshot's words to the first step, each step's output to the next,   state_through_replay
//                  to the pending one; not kept from one prediction to the next
//                  its mode the snapshot's movement type: a module's, the engine's            state_mode_from_base
//                  no step function, or prediction off: no step reads it                      no_move_no_state
//   the type       a module's (PM_MODE_FIRST) runs the pending command and the frame's rest;  module_mode_pending
//                  PM_BIKE neither
//
// Partitions of the last sent command's step (what, partition, case):
//
//   the kept step  commands ran: the last sent one's end, box, velocity, type, mode, ground  kept_step
//                  and sequence; the pending command's step does not change it
//                  no command ran (none outstanding, prediction off): left as it was        kept_step_none
//
// Partitions of where the run ended (what, partition, case):
//
//   the end        commands ran: the last step's type, velocity and record                  end_after_run
//                  the pending command ran: its step's                                     end_after_pending
//                  no step ran: the snapshot's                                              end_without_step
//                  prediction off: left as it was                                          end_kept_when_not_predicting
#include <limits.h>
#include "acutest.h"
#include "fakes.h"
#include "../../client/cl_world.h"
#include "../../client/cl_predcore.h"

#define FLOOR_Z		192			// the origin of a standing player on the floor, in 1/8 units (24 world units)
#define RING_Z		FLOOR_Z		// what the ring holds for every command: the player stands on the floor

// ---- the worlds ----

static float	stair_x = 1e9f;	// the floor is stair_h higher from this x on
static float	stair_h;
static csurface_t	null_surface;

static float floor_at (float x)
{
	return x >= stair_x ? stair_h : 0;
}

static int box_solid (vec3_t pos, vec3_t mins)
{
	return pos[2] + mins[2] < floor_at (pos[0]);
}

// solid below the floor, as a height field of the box's origin; a step in it is a wall (normal along x) where the trace
// crosses it, the rest of the floor has the normal (0, 0, 1)
static trace_t floor_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	trace_t	tr;
	vec3_t	pos, last;
	float	lo, hi, mid;
	int		i, j;

	memset (&tr, 0, sizeof(tr));
	tr.fraction = 1;
	tr.surface = &null_surface;
	VectorCopy (end, tr.endpos);
	if (box_solid (start, mins))
	{
		tr.allsolid = tr.startsolid = true;
		tr.fraction = 0;
		VectorCopy (start, tr.endpos);
		tr.ent = CL_WORLD_ENT;
		return tr;
	}
	VectorCopy (start, last);
	for (i = 1; i <= 64; i++)
	{
		lo = (i - 1) / 64.0f;
		hi = i / 64.0f;
		VectorSubtract (end, start, pos);
		VectorMA (start, hi, pos, pos);
		if (!box_solid (pos, mins))
		{
			VectorCopy (pos, last);
			continue;
		}
		for (j = 0; j < 24; j++)
		{
			mid = (lo + hi) / 2;
			VectorSubtract (end, start, pos);
			VectorMA (start, mid, pos, pos);
			if (box_solid (pos, mins))
				hi = mid;
			else
				lo = mid;
		}
		VectorSubtract (end, start, pos);
		VectorMA (start, lo, pos, tr.endpos);
		tr.fraction = lo;
		tr.plane.normal[2] = 1;
		if (floor_at (last[0]) != floor_at (start[0] + hi * (end[0] - start[0])) && end[0] != start[0])
		{
			tr.plane.normal[2] = 0;
			tr.plane.normal[0] = end[0] > start[0] ? -1.0f : 1.0f;
		}
		tr.ent = CL_WORLD_ENT;
		return tr;
	}
	return tr;
}

static int no_contents (vec3_t point)
{
	return 0;
}

// ---- the input ----

// the engine's own step as a step function, as the client predicts the engine's movement
static void Native_Step (pmove_t *pm, pmstep_t *step, pmstate_t *state, const pmworld_t *world)
{
	PM_Step (pm, step);
}

static usercmd_t	ring[CMD_BACKUP];

static predin_t in_default (void)
{
	predin_t	in;

	Fake_Reset ();
	stair_x = 1e9f;
	stair_h = 0;
	memset (ring, 0, sizeof(ring));
	memset (&in, 0, sizeof(in));
	in.base.pm_type = PM_NORMAL;
	in.base.origin[2] = FLOOR_Z;
	in.base.gravity = 800;
	in.ack = 10;
	in.current = 11;
	in.cmds = ring;
	in.realtime = 1000;
	in.frametime = 0.01f;
	in.move = Native_Step;
	in.trace = floor_trace;
	in.pointcontents = no_contents;
	return in;
}

// a classic prediction: the position and velocity are in->base's, widened as the client widens a protocol 32 frame's
static qboolean predict (predin_t *in, prediction_t *p)
{
	PM_WidenState (&in->base, &in->basew);
	return CL_Predict (in, p);
}

// a state as the client keeps it after some commands: the ring holds the standing origin for every command
static prediction_t pred_default (void)
{
	prediction_t	p;
	int				i;

	memset (&p, 0, sizeof(p));
	for (i = 0; i < CMD_BACKUP; i++)
		p.origins[i][2] = RING_Z;
	return p;
}

// n commands to run after in->ack, each one forward for msec
static void commands (predin_t *in, int n, int forward, int msec)
{
	int		i;

	in->current = in->ack + n + 1;
	for (i = 1; i <= n; i++)
	{
		ring[(in->ack + i) & (CMD_BACKUP - 1)].forwardmove = (short)forward;
		ring[(in->ack + i) & (CMD_BACKUP - 1)].msec = (byte)msec;
	}
}

static int near_f (float a, float b)
{
	return fabs (a - b) < 0.01;
}

// the members compared one by one (the structures hold floats, and the ring)
static int same_vec (const vec3_t a, const vec3_t b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

static int same_pred (const prediction_t *a, const prediction_t *b)
{
	return same_vec (a->origin, b->origin) && same_vec (a->angles, b->angles) && same_vec (a->error, b->error)
		&& a->step == b->step && a->step_time == b->step_time && same_vec (a->vehicle_vec, b->vehicle_vec)
		&& same_vec (a->step_vehicle_vec, b->step_vehicle_vec)
		&& !memcmp (a->origins, b->origins, sizeof(a->origins))
		&& a->step_seq == b->step_seq && a->pending_step_seq == b->pending_step_seq
		&& a->sent.seq == b->sent.seq && same_vec (a->sent.origin, b->sent.origin) && same_vec (a->sent.mins, b->sent.mins)
		&& same_vec (a->sent.maxs, b->sent.maxs) && same_vec (a->sent.velocity, b->sent.velocity)
		&& a->sent.pm_type == b->sent.pm_type && a->sent.mode == b->sent.mode && a->sent.ground == b->sent.ground;
}

static int same_in (const predin_t *a, const predin_t *b)
{
	return a->base.pm_type == b->base.pm_type && a->base.pm_flags == b->base.pm_flags && a->base.pm_time == b->base.pm_time
		&& a->base.gravity == b->base.gravity && a->base.runscale == b->base.runscale
		&& !memcmp (a->base.origin, b->base.origin, sizeof(a->base.origin))
		&& !memcmp (a->base.velocity, b->base.velocity, sizeof(a->base.velocity))
		&& !memcmp (a->base.delta_angles, b->base.delta_angles, sizeof(a->base.delta_angles))
		&& !memcmp (&a->basew, &b->basew, sizeof(a->basew)) && a->wide == b->wide
		&& a->ack == b->ack && a->current == b->current && a->snap_nearest == b->snap_nearest && a->cmds == b->cmds
		&& !memcmp (&a->pending, &b->pending, sizeof(a->pending))
		&& a->pending_msec == b->pending_msec && same_vec (a->viewangles, b->viewangles) && a->realtime == b->realtime
		&& a->frametime == b->frametime && a->move_frac == b->move_frac && a->async == b->async && a->move == b->move
		&& a->trace == b->trace && a->pointcontents == b->pointcontents;
}

// ---- no command outstanding ----

static void test_nothing_outstanding (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();

	in.base.origin[0] = 800;
	in.base.origin[1] = -80;
	in.base.delta_angles[YAW] = ANGLE2SHORT (10.0f);
	ring[10].angles[YAW] = ANGLE2SHORT (90.0f);
	TEST_CHECK (predict (&in, &p));
	TEST_CHECK (p.origin[0] == 100 && p.origin[1] == -10 && p.origin[2] == 24);
	TEST_CHECK (near_f (p.angles[YAW], 100) && near_f (p.angles[PITCH], 0));
	TEST_CHECK (p.step == 0 && p.error[0] == 0);
}

// the angles come out between -180 and 180 (through a short, as PM_ClampAngles makes them) and are limited to +-89
static void test_pitch_clamp (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();
	static const float pitches[][2] = { { 120, 89 }, { 45, 45 }, { 89, 89 }, { 200, -89 }, { 300, -60 }, { -100, -89 }, { -89, -89 } };
	size_t			i;

	for (i = 0; i < sizeof(pitches) / sizeof(pitches[0]); i++)
	{
		ring[10].angles[PITCH] = ANGLE2SHORT (pitches[i][0]);
		TEST_CHECK (predict (&in, &p));
		TEST_CHECK (near_f (p.angles[PITCH], pitches[i][1]));
		TEST_MSG ("pitch %g gives %g, wanted %g", pitches[i][0], p.angles[PITCH], pitches[i][1]);
	}
}

// a command that ran: Pmove limits the pitch the same way (the angles are Pmove's)
static void test_pitch_clamp_in_pmove (void)
{
	static const float pitches[][2] = { { 120, 89 }, { 45, 45 }, { -100, -89 }, { -60, -60 } };
	size_t	i;

	for (i = 0; i < sizeof(pitches) / sizeof(pitches[0]); i++)
	{
		predin_t		in = in_default ();
		prediction_t	p = pred_default ();

		commands (&in, 1, 0, 10);
		ring[11].angles[PITCH] = ANGLE2SHORT (pitches[i][0]);
		TEST_CHECK (predict (&in, &p));
		TEST_CHECK (near_f (p.angles[PITCH], pitches[i][1]));
		TEST_MSG ("pitch %g gives %g, wanted %g", pitches[i][0], p.angles[PITCH], pitches[i][1]);
	}
}

// the server's delta angle is added before the limit, and the sum wraps through a short (-100 and -100 give 160, looking
// down), with no command outstanding and with one that ran
static void test_pitch_clamp_with_delta (void)
{
	static const float cases[][3] = { { 60, 60, 89 }, { -60, -60, -89 }, { -100, -100, 89 }, { 100, 100, -89 }, { 10, -30, -20 } };
	size_t	i;
	int		ran;

	for (ran = 0; ran < 2; ran++)
	{
		for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
		{
			predin_t		in = in_default ();
			prediction_t	p = pred_default ();

			if (ran)
				commands (&in, 1, 0, 10);
			in.base.delta_angles[PITCH] = ANGLE2SHORT (cases[i][1]);
			ring[in.current - 1].angles[PITCH] = ANGLE2SHORT (cases[i][0]);
			TEST_CHECK (predict (&in, &p));
			TEST_CHECK (near_f (p.angles[PITCH], cases[i][2]));
			TEST_MSG ("pitch %g with delta %g (%s) gives %g, wanted %g", cases[i][0], cases[i][1], ran ? "ran" : "idle",
				p.angles[PITCH], cases[i][2]);
		}
	}
}

// the limit of looking up and down, as movement owns it: what the prediction and Pmove both use
static void test_clamp_pitch_edges (void)
{
	static const float edges[][2] = {
		{ 0, 0 }, { 45.5f, 45.5f }, { 89, 89 }, { 89.1f, 89 }, { -89, -89 }, { -89.1f, -89 }, { 180, 89 }, { -180, -89 },
	};
	size_t	i;

	for (i = 0; i < sizeof(edges) / sizeof(edges[0]); i++)
	{
		TEST_CHECK (PM_ClampPitch (edges[i][0]) == edges[i][1]);
		TEST_MSG ("pitch %g gives %g, wanted %g", edges[i][0], PM_ClampPitch (edges[i][0]), edges[i][1]);
	}
}

static void test_teleport_angles (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();

	in.base.pm_flags = PMF_TIME_TELEPORT;
	in.base.delta_angles[YAW] = ANGLE2SHORT (20.0f);
	ring[10].angles[YAW] = ANGLE2SHORT (90.0f);
	ring[10].angles[PITCH] = ANGLE2SHORT (30.0f);
	ring[10].angles[ROLL] = ANGLE2SHORT (10.0f);
	TEST_CHECK (predict (&in, &p));
	TEST_CHECK (near_f (p.angles[YAW], 110) && p.angles[PITCH] == 0 && p.angles[ROLL] == 0);
}

static void test_prediction_off (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default (), before;
	int				k;

	for (k = 0; k < 2; k++)
	{
		in = in_default ();
		commands (&in, 3, 400, 10);
		in.viewangles[YAW] = 50;
		in.base.delta_angles[YAW] = ANGLE2SHORT (10.0f);
		if (k)
			in.base.pm_flags = PMF_NO_PREDICTION;
		else
			in.move = NULL;
		p = pred_default ();
		p.origin[0] = 99;
		before = p;
		TEST_CHECK (predict (&in, &p));
		// only the angles are set: the view angles of the client and the server's change
		TEST_CHECK (near_f (p.angles[YAW], 60));
		p.angles[YAW] = before.angles[YAW];
		TEST_CHECK (same_pred (&p, &before));
	}
}

static void test_too_many_outstanding (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default (), before;

	p.origin[0] = 5;
	before = p;
	in.ack = 20;
	in.current = 20 + CMD_BACKUP;
	TEST_CHECK (!predict (&in, &p));
	TEST_CHECK (same_pred (&p, &before));
	in.current = 20 + CMD_BACKUP - 1;
	TEST_CHECK (predict (&in, &p));
	TEST_CHECK (!same_pred (&p, &before));
}

// ---- the ring ----

static void test_commands_fill_their_slots (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();
	int				i;

	commands (&in, 3, 400, 10);
	TEST_CHECK (predict (&in, &p));
	for (i = 0; i < CMD_BACKUP; i++)
	{
		int ran = i >= 11 && i <= 13;

		TEST_CHECK (ran == (p.origins[i][0] != 0 || p.origins[i][1] != 0 || p.origins[i][2] != RING_Z));
		TEST_MSG ("slot %d", i);
	}
	TEST_CHECK (p.origins[13][0] > p.origins[12][0] && p.origins[12][0] > p.origins[11][0] && p.origins[11][0] > 0);
}

static void test_ring_wraps (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();
	int				i;

	in.ack = 62;
	commands (&in, 4, 400, 10);		// commands 63, 64, 65, 66: slots 63, 0, 1, 2
	TEST_CHECK (in.current == 67);
	TEST_CHECK (predict (&in, &p));
	for (i = 0; i < CMD_BACKUP; i++)
	{
		int ran = i == 63 || i <= 2;

		TEST_CHECK (ran == (p.origins[i][0] != 0));
		TEST_MSG ("slot %d", i);
	}
}

static void test_deterministic (void)
{
	predin_t		in = in_default ();
	prediction_t	a = pred_default (), b = pred_default ();

	commands (&in, 5, 400, 12);
	ring[12].sidemove = 200;
	ring[13].angles[YAW] = ANGLE2SHORT (30.0f);
	TEST_CHECK (predict (&in, &a));
	TEST_CHECK (predict (&in, &b));
	TEST_CHECK (same_pred (&a, &b));
}

static void test_two_instances (void)
{
	predin_t		ia = in_default (), ib;
	prediction_t	a = pred_default (), b = pred_default (), alone_a = pred_default (), alone_b = pred_default ();
	int				i;

	commands (&ia, 4, 400, 10);
	ib = ia;
	ib.base.origin[1] = 400;
	ib.base.velocity[0] = 800;
	predict (&ia, &alone_a);
	predict (&ib, &alone_b);
	for (i = 0; i < 3; i++)
	{
		predict (&ia, &a);
		predict (&ib, &b);
	}
	TEST_CHECK (same_pred (&a, &alone_a));
	TEST_CHECK (same_pred (&b, &alone_b));
	TEST_CHECK (!same_pred (&a, &b));
}

static void test_input_is_not_changed (void)
{
	predin_t		in = in_default (), copy;
	prediction_t	p = pred_default ();
	usercmd_t		ring_copy[CMD_BACKUP];

	commands (&in, 6, 400, 10);
	in.pending_msec = 10;
	in.pending.forwardmove = 100;
	PM_WidenState (&in.base, &in.basew);
	copy = in;
	memcpy (ring_copy, ring, sizeof(ring));
	CL_Predict (&in, &p);
	TEST_CHECK (same_in (&in, &copy));
	TEST_CHECK (!memcmp (ring, ring_copy, sizeof(ring)));
}

// ---- stair steps ----

// one command of 20 ms at 300 units a second along x; the step in the floor is 3 units ahead (a longer command lets gravity pull the
// raised slide down into the step)
static predin_t stair_input (float height)
{
	predin_t	in = in_default ();

	stair_x = 3;
	stair_h = height;
	in.base.velocity[0] = 2400;
	commands (&in, 1, 0, 20);
	return in;
}

static void test_stair_step (void)
{
	static const float heights[] = { 8, 16 };		// 8 units is the smallest rise that is a step (64 in 1/8 units)
	int		i;

	for (i = 0; i < 2; i++)
	{
		predin_t		in = stair_input (heights[i]);
		prediction_t	p = pred_default ();
		unsigned		expect_time = in.realtime - in.frametime * 500;

		TEST_CHECK (predict (&in, &p));
		TEST_CHECK (p.origins[11][2] == FLOOR_Z + (int)heights[i] * 8);
		TEST_CHECK (p.step == heights[i]);
		TEST_CHECK (p.step_time == expect_time);
		TEST_MSG ("height %g: step %g", heights[i], p.step);
	}
}

static void test_no_step_for_other_rises (void)
{
	static const float heights[] = { 7, 20 };
	int		i;

	for (i = 0; i < 2; i++)
	{
		predin_t		in = stair_input (heights[i]);
		prediction_t	p = pred_default ();

		predict (&in, &p);
		TEST_CHECK (p.origins[11][2] == FLOOR_Z + (i == 0 ? 56 : 0));	// a step over 18 units is a wall
		TEST_MSG ("rise %g: z %d", heights[i], p.origins[11][2]);
		TEST_CHECK (p.step == 0 && p.step_time == 0);
	}
}

// a rise of the right size in the air is not a step: the player is going up with no floor near
static void test_no_step_in_the_air (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();
	int				rise;

	in.base.origin[2] = FLOOR_Z + 1600;
	in.base.velocity[2] = 2080;				// 260 units a second up
	commands (&in, 2, 0, 100);
	predict (&in, &p);
	rise = p.origins[12][2] - p.origins[11][2];
	TEST_CHECK (rise > 63 && rise < 160);
	TEST_MSG ("rise %d", rise);
	TEST_CHECK (p.step == 0);
}

static void test_async_step_once_per_command (void)
{
	predin_t		in = stair_input (16);
	prediction_t	p = pred_default ();
	unsigned		first;

	in.async = true;
	predict (&in, &p);
	first = p.step_time;
	TEST_CHECK (p.step == 16 && first != 0);
	in.realtime += 10;
	predict (&in, &p);
	in.realtime += 10;
	predict (&in, &p);
	TEST_CHECK (p.step_time == first);
}

// the step taken by the pending command; then the command is sent
static void pending_then_sent (int async, prediction_t *p, unsigned *first)
{
	predin_t	in = stair_input (16);

	in.current = in.ack + 1;			// no command outstanding: the player is at the server's origin
	in.pending_msec = 20;
	in.pending.msec = 20;
	in.async = async;
	predict (&in, p);
	*first = p->step_time;
	// the pending command is sent: it is command ack + 1 now, and a later frame
	in = stair_input (16);
	in.async = async;
	in.realtime += 50;
	predict (&in, p);
}

static void test_async_step_of_pending_not_taken_again (void)
{
	prediction_t	p = pred_default ();
	unsigned		first;

	pending_then_sent (true, &p, &first);
	TEST_CHECK (p.step == 16 && first != 0);
	TEST_CHECK (p.step_time == first);
}

static void test_not_async_step_taken_twice (void)
{
	prediction_t	p = pred_default ();
	unsigned		first;

	pending_then_sent (false, &p, &first);
	TEST_CHECK (p.step == 16 && first != 0);
	TEST_CHECK (p.step_time == first + 50);
}

// ---- the pending command ----

static void test_pending_command (void)
{
	predin_t		in = in_default ();
	prediction_t	none = pred_default (), zero = pred_default (), ten = pred_default ();

	commands (&in, 2, 400, 10);
	predict (&in, &none);
	in.pending.forwardmove = 400;			// not used: no time
	in.pending.msec = 10;
	predict (&in, &zero);
	TEST_CHECK (same_pred (&none, &zero));
	in.pending_msec = 10;
	predict (&in, &ten);
	TEST_CHECK (ten.origin[0] > none.origin[0]);
}

static void test_pending_ignored_for_vehicles (void)
{
	predin_t		in = in_default ();
	prediction_t	a = pred_default (), b = pred_default ();

	in.base.pm_type = PM_BIKE;
	commands (&in, 2, 400, 10);
	predict (&in, &a);
	in.pending.forwardmove = 400;
	in.pending.msec = 50;
	in.pending_msec = 50;
	predict (&in, &b);
	TEST_CHECK (same_pred (&a, &b));
}

// ---- the last sent command's step ----

static void test_kept_step (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default (), pending = pred_default ();

	commands (&in, 2, 400, 10);
	TEST_CHECK (predict (&in, &p));
	TEST_CHECK (p.sent.seq == 12);
	TEST_CHECK (p.sent.origin[0] == p.origins[12][0] * 0.125f && p.sent.origin[1] == 0 && p.sent.origin[2] == 24);
	TEST_CHECK (p.sent.origin[0] > 0 && p.sent.velocity[0] > 0 && p.sent.velocity[2] == 0);
	TEST_CHECK (p.sent.mins[0] == -16 && p.sent.mins[2] == -24 && p.sent.maxs[0] == 16 && p.sent.maxs[2] == 48);
	TEST_CHECK (p.sent.pm_type == PM_NORMAL && p.sent.mode == PM_NORMAL && p.sent.ground);

	in.pending.forwardmove = 400;
	in.pending.msec = 10;
	in.pending_msec = 10;
	TEST_CHECK (predict (&in, &pending));
	TEST_CHECK (pending.origin[0] > p.origin[0]);
	TEST_CHECK (pending.sent.seq == 12 && same_vec (pending.sent.origin, p.sent.origin)
		&& same_vec (pending.sent.velocity, p.sent.velocity));
}

static void test_kept_step_none (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();

	p.sent.seq = 5;
	p.sent.origin[0] = 7;
	TEST_CHECK (predict (&in, &p));			// every command acknowledged
	TEST_CHECK (p.sent.seq == 5 && p.sent.origin[0] == 7);
	commands (&in, 2, 400, 10);
	in.move = NULL;							// prediction off
	TEST_CHECK (predict (&in, &p));
	TEST_CHECK (p.sent.seq == 5 && p.sent.origin[0] == 7);
}

static void test_move_frac (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();
	static const int types[] = { PM_FREEZE, PM_HOVERCAR, PM_BIKE, PM_CAR };
	size_t			i;

	in.base.velocity[0] = 1600;			// 200 units a second: half a millisecond is 0.1 units
	in.move_frac = 0.5f;
	predict (&in, &p);
	TEST_CHECK (p.origin[0] == 0.1f);
	// not for a frozen player or a vehicle
	for (i = 0; i < sizeof(types) / sizeof(types[0]); i++)
	{
		p = pred_default ();
		in.base.pm_type = types[i];
		predict (&in, &p);
		TEST_CHECK (p.origin[0] == 0);
		TEST_MSG ("type %d: %g", types[i], p.origin[0]);
	}
}

// the server's rounding reaches the movement through PM_Step, which leaves Pmove's global false after the step
static void test_snap_nearest (void)
{
	predin_t		in = in_default ();
	prediction_t	a = pred_default (), b = pred_default ();
	int				i, differ = 0;

	pm_snap_nearest = false;
	for (i = 0; i < 12 && !differ; i++)
	{
		in = in_default ();
		commands (&in, 1, 100 + i * 17, 7 + i);
		in.base.velocity[1] = 100 * i;
		in.snap_nearest = false;
		predict (&in, &a);
		in.snap_nearest = true;
		predict (&in, &b);
		TEST_CHECK (!pm_snap_nearest);
		differ = a.origins[11][0] != b.origins[11][0] || a.origins[11][1] != b.origins[11][1];
	}
	TEST_CHECK (differ);
}

// the vehicle angles come from the step: PM_Step copies Pmove's global, and only the two vehicles keep them
static void test_vehicle_vec (void)
{
	static const int types[] = { PM_HOVERCAR_GROUND, PM_BIKE, PM_NORMAL, PM_HOVERCAR };
	size_t			i;

	for (i = 0; i < sizeof(types) / sizeof(types[0]); i++)
	{
		predin_t		in = in_default ();
		prediction_t	p = pred_default ();

		in.base.pm_type = types[i];
		commands (&in, 2, 200, 10);
		p.vehicle_vec[0] = 77;
		pm_vehicle_vec[0] = pm_vehicle_vec[1] = pm_vehicle_vec[2] = 55;
		predict (&in, &p);
		if (types[i] == PM_HOVERCAR_GROUND || types[i] == PM_BIKE)
			TEST_CHECK (p.vehicle_vec[0] == pm_vehicle_vec[0] && p.vehicle_vec[2] == pm_vehicle_vec[2] && p.vehicle_vec[0] != 77);
		else
			TEST_CHECK (p.vehicle_vec[0] == 77 && p.vehicle_vec[2] == 0);
		TEST_MSG ("type %d: %g %g", types[i], p.vehicle_vec[0], p.vehicle_vec[2]);
	}
}

// ---- a step function of the test's own ----

#define REC_MAX		8

static struct
{
	int			count;
	usercmd_t	cmd[REC_MAX];
	qboolean	snap[REC_MAX];
	int			first[REC_MAX], last[REC_MAX];	// the step's first and last movement values
} rec;

// records each step's command, rounding and values, moves the player 8 units along x and gives vehicle angles of its
// own; it changes the values it was given, which no later step may see
static void Record_Step (pmove_t *pm, pmstep_t *step, pmstate_t *state, const pmworld_t *world)
{
	if (rec.count < REC_MAX)
	{
		rec.cmd[rec.count] = pm->cmd;
		rec.snap[rec.count] = step->snap_nearest;
		rec.first[rec.count] = step->values[0];
		rec.last[rec.count] = step->values[PM_NUM_VALUES - 1];
	}
	step->values[0] = -1;
	rec.count++;
	pm->s.origin[0] += 64;
	VectorSet (step->vehicle_vec, 3, 0, -4);
}

// the core runs each command the server has not acknowledged once, in order, then the pending one, through the step
// function it is given and with the server's rounding and the snapshot's movement values, the same for every command;
// the vehicle angles are that function's
static void test_step_function (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();
	int				i, k;

	for (k = 0; k < 2; k++)
	{
		in = in_default ();
		p = pred_default ();
		memset (&rec, 0, sizeof(rec));
		in.move = Record_Step;
		in.snap_nearest = k;
		in.base.pm_type = k ? PM_BIKE : PM_NORMAL;	// a vehicle's pending command is not run
		commands (&in, 3, 0, 0);
		for (i = 1; i <= 3; i++)
		{
			ring[(in.ack + i) & (CMD_BACKUP - 1)].forwardmove = (short)(100 + i);
			ring[(in.ack + i) & (CMD_BACKUP - 1)].msec = (byte)(10 + i);
		}
		in.pending.forwardmove = 7;
		in.pending.msec = 5;
		in.pending_msec = 5;
		in.values[0] = 9;
		in.values[PM_NUM_VALUES - 1] = INT_MIN;
		pm_vehicle_vec[0] = 55;
		TEST_CHECK (CL_Predict (&in, &p));
		TEST_CHECK (rec.count == (k ? 3 : 4));
		for (i = 0; i < 3; i++)
			TEST_CHECK (rec.cmd[i].forwardmove == 101 + i && rec.cmd[i].msec == 11 + i && rec.snap[i] == k);
		TEST_CHECK (k || (rec.cmd[3].forwardmove == 7 && rec.snap[3] == 0));
		for (i = 0; i < rec.count && i < REC_MAX; i++)
			TEST_CHECK_ (rec.first[i] == 9 && rec.last[i] == INT_MIN, "step %d's values", i);
		TEST_CHECK (p.origins[(in.ack + 3) & (CMD_BACKUP - 1)][0] == 3 * 64);
		TEST_CHECK (k ? (p.vehicle_vec[0] == 3 && p.vehicle_vec[2] == -4) : p.vehicle_vec[0] == 0);
		TEST_MSG ("case %d: %d steps, vehicle %g", k, rec.count, p.vehicle_vec[0]);
		TEST_CHECK_ (p.step_vehicle_vec[0] == 3 && p.step_vehicle_vec[2] == -4, "case %d: step_vehicle_vec %g %g", k,
			p.step_vehicle_vec[0], p.step_vehicle_vec[2]);
	}
}

// ---- the movement state record ----

static struct
{
	int		count;
	int		mode[REC_MAX];
	int		words[REC_MAX][PM_STATE_WORDS];
} srec;

// records the movement state record each step was given and writes its words + 1 into it, as a module that keeps
// state from one step to the next; it does not move the player
static void State_Step (pmove_t *pm, pmstep_t *step, pmstate_t *state, const pmworld_t *world)
{
	int		i;

	if (srec.count < REC_MAX)
	{
		srec.mode[srec.count] = state->mode;
		memcpy (srec.words[srec.count], state->words, sizeof(state->words));
	}
	srec.count++;
	for (i = 0; i < PM_STATE_WORDS; i++)
		state->words[i]++;
}

// three commands the server has not acknowledged, a pending one, the snapshot's words in in.state and its movement
// type pm_type, through State_Step
static predin_t state_input (int pm_type)
{
	predin_t	in = in_default ();
	int			i;

	memset (&srec, 0, sizeof(srec));
	in.move = State_Step;
	PM_SetType (&in.base, pm_type);
	commands (&in, 3, 100, 10);
	in.pending.forwardmove = 100;
	in.pending.msec = 5;
	in.pending_msec = 5;
	for (i = 0; i < PM_STATE_WORDS; i++)
		in.state[i] = i * 1000 - 7;
	in.state[0] = INT_MIN;
	in.state[PM_STATE_WORDS - 1] = 0x7FC00000;		// a NaN's bits: words are integers to the core
	return in;
}

// step n (from 0) was given the snapshot's words, each + n, of mode
static int state_step_was (const predin_t *in, int n, int mode)
{
	int		i;

	if (n >= srec.count || srec.mode[n] != mode)
		return 0;
	for (i = 0; i < PM_STATE_WORDS; i++)
		if (srec.words[n][i] != in->state[i] + n)
			return 0;
	return 1;
}

// the first step reads the snapshot's words, each next one the last one's output, the pending one the third's; the
// record is not kept: a second prediction from the same input starts from the snapshot's words again
static void test_state_through_replay (void)
{
	predin_t		in = state_input (PM_NORMAL);
	prediction_t	p = pred_default ();
	int				k, n;

	for (k = 0; k < 2; k++)
	{
		srec.count = 0;
		TEST_CHECK (CL_Predict (&in, &p));
		TEST_CHECK_ (srec.count == 4, "prediction %d: %d steps", k, srec.count);
		for (n = 0; n < 4; n++)
			TEST_CHECK_ (state_step_was (&in, n, PM_NORMAL), "prediction %d, step %d", k, n);
	}
	TEST_CHECK (in.state[0] == INT_MIN && in.state[1] == 993);
}

// the record the first step is given has the snapshot's movement type as its mode: a module's (16) and the engine's
static void test_state_mode_from_base (void)
{
	static const int types[] = { PM_MODE_FIRST, PM_NORMAL };
	size_t			i;

	for (i = 0; i < sizeof(types) / sizeof(types[0]); i++)
	{
		predin_t		in = state_input (types[i]);
		prediction_t	p = pred_default ();

		TEST_CHECK (CL_Predict (&in, &p));
		TEST_CHECK_ (state_step_was (&in, 0, types[i]), "type %d: mode %d", types[i], srec.mode[0]);
	}
}

// a module's movement type runs the pending command and the part of the frame the commands do not cover; a vehicle of
// the engine's (PM_BIKE) still runs neither
static void test_module_mode_pending (void)
{
	static const int types[] = { PM_MODE_FIRST, PM_BIKE };
	size_t			i;

	for (i = 0; i < sizeof(types) / sizeof(types[0]); i++)
	{
		predin_t		in = state_input (types[i]);
		prediction_t	p = pred_default ();
		qboolean		module = types[i] >= PM_MODE_FIRST;

		in.base.velocity[0] = 1600;			// 200 units a second: half a millisecond is 0.1 units
		in.move_frac = 0.5f;
		TEST_CHECK (predict (&in, &p));
		TEST_CHECK_ (srec.count == (module ? 4 : 3), "type %d: %d steps", types[i], srec.count);
		TEST_CHECK_ (p.origin[0] == (module ? 0.1f : 0), "type %d: %g", types[i], p.origin[0]);
	}
}

// with no step function, or a snapshot that turns prediction off, no step runs and nothing reads the record
static void test_no_move_no_state (void)
{
	predin_t		in = state_input (PM_MODE_FIRST);
	prediction_t	p = pred_default (), before = pred_default ();

	in.move = NULL;
	TEST_CHECK (CL_Predict (&in, &p));
	TEST_CHECK (same_vec (p.origin, before.origin) && !memcmp (p.origins, before.origins, sizeof(p.origins)));

	in.move = State_Step;
	in.base.pm_flags |= PMF_NO_PREDICTION;
	TEST_CHECK (CL_Predict (&in, &p));
	TEST_CHECK_ (srec.count == 0, "%d steps", srec.count);
}

// ---- where the run ended ----

// the end is the movement type, velocity and record after the last step, the pending command's included
static void test_end_after_run (void)
{
	predin_t		in = state_input (PM_MODE_FIRST);
	prediction_t	p = pred_default ();
	int				i;

	in.pending_msec = 0;
	TEST_CHECK (CL_Predict (&in, &p));
	TEST_CHECK (srec.count == 3 && p.end.pm_type == PM_MODE_FIRST && p.end.state.mode == PM_MODE_FIRST);
	for (i = 0; i < PM_STATE_WORDS; i++)
		TEST_CHECK_ (p.end.state.words[i] == in.state[i] + 3, "word %d: %d", i, p.end.state.words[i]);

	in = in_default ();
	p = pred_default ();
	commands (&in, 2, 400, 10);
	TEST_CHECK (predict (&in, &p));
	TEST_CHECK (p.end.velocity[0] > 0 && p.end.velocity[1] == 0 && p.end.velocity[2] == 0);
	TEST_CHECK (p.end.velocity[0] == (int)(p.sent.velocity[0] * 8));
}

// a step of the pending command moves the end on
static void test_end_after_pending (void)
{
	predin_t		in = state_input (PM_MODE_FIRST);
	prediction_t	p = pred_default ();
	int				i;

	TEST_CHECK (CL_Predict (&in, &p));
	TEST_CHECK (srec.count == 4 && p.end.pm_type == PM_MODE_FIRST && p.end.state.mode == PM_MODE_FIRST);
	for (i = 0; i < PM_STATE_WORDS; i++)
		TEST_CHECK_ (p.end.state.words[i] == in.state[i] + 4, "word %d: %d", i, p.end.state.words[i]);
}

// with no step run, the end is the snapshot's
static void test_end_without_step (void)
{
	predin_t		in = state_input (PM_MODE_FIRST);
	prediction_t	p = pred_default ();
	int				i;

	in.current = in.ack + 1;
	in.pending_msec = 0;
	in.base.velocity[0] = 1600;
	in.base.velocity[2] = -24;
	TEST_CHECK (predict (&in, &p));
	TEST_CHECK (srec.count == 0);
	TEST_CHECK (p.end.pm_type == PM_MODE_FIRST && p.end.state.mode == PM_MODE_FIRST);
	TEST_CHECK (p.end.velocity[0] == 1600 && p.end.velocity[1] == 0 && p.end.velocity[2] == -24);
	for (i = 0; i < PM_STATE_WORDS; i++)
		TEST_CHECK_ (p.end.state.words[i] == in.state[i], "word %d: %d", i, p.end.state.words[i]);
}

// a run that does not predict leaves the end as it was
static void test_end_kept_when_not_predicting (void)
{
	predin_t		in = state_input (PM_MODE_FIRST);
	prediction_t	p = pred_default ();
	int				before_type;
	int				before_velocity[3];
	pmstate_t		before_state;

	TEST_CHECK (CL_Predict (&in, &p));
	before_type = p.end.pm_type;
	memcpy (before_velocity, p.end.velocity, sizeof(before_velocity));
	before_state = p.end.state;

	in.base.velocity[0] = 800;
	PM_SetType (&in.base, PM_NORMAL);			// a run that wrongly wrote the snapshot's type is caught
	in.move = NULL;
	TEST_CHECK (predict (&in, &p));
	in.move = State_Step;
	in.base.pm_flags |= PMF_NO_PREDICTION;
	TEST_CHECK (predict (&in, &p));
	TEST_CHECK (p.end.pm_type == before_type && !memcmp (p.end.velocity, before_velocity, sizeof(before_velocity)));
	TEST_CHECK (p.end.state.mode == before_state.mode
		&& !memcmp (p.end.state.words, before_state.words, sizeof(before_state.words)));
}

// ---- the snapshot check ----

static void test_check_exact (void)
{
	prediction_t	p = pred_default ();
	int				server[3] = { 40, 50, 60 };
	int				delta[3];

	Fake_Reset ();
	memcpy (p.origins[10], server, sizeof(server));
	p.error[0] = 9;
	TEST_CHECK (CL_PredictCheck (&p, 10, server, delta) == 0);
	TEST_CHECK (p.error[0] == 0 && p.error[1] == 0 && p.error[2] == 0);
	TEST_CHECK (delta[0] == 0 && delta[1] == 0 && delta[2] == 0);
}

static void test_check_miss (void)
{
	prediction_t	p = pred_default ();
	int				server[3] = { 48, 50, 60 }, predicted[3] = { 40, 50, 60 };
	int				delta[3];

	Fake_Reset ();
	memcpy (p.origins[10 & (CMD_BACKUP - 1)], predicted, sizeof(predicted));
	TEST_CHECK (CL_PredictCheck (&p, 10, server, delta) == 8);
	TEST_CHECK (delta[0] == 8 && p.error[0] == 1 && p.error[1] == 0);
	TEST_CHECK (!memcmp (p.origins[10], server, sizeof(server)));	// the ring is corrected
	// the acknowledged number is taken modulo the ring
	memcpy (p.origins[10], predicted, sizeof(predicted));
	TEST_CHECK (CL_PredictCheck (&p, 10 + CMD_BACKUP, server, delta) == 8);
}

static void test_check_teleport (void)
{
	prediction_t	p = pred_default ();
	int				predicted[3] = { 0, 0, 0 }, server[3];
	int				delta[3];

	Fake_Reset ();
	// 640 is still a miss, 641 is a teleport: the error is cleared and the ring is left alone
	server[0] = 640; server[1] = 0; server[2] = 0;
	memcpy (p.origins[10], predicted, sizeof(predicted));
	TEST_CHECK (CL_PredictCheck (&p, 10, server, delta) == 640);
	TEST_CHECK (p.error[0] == 80 && p.origins[10][0] == 640);
	server[0] = 641;
	memcpy (p.origins[10], predicted, sizeof(predicted));
	TEST_CHECK (CL_PredictCheck (&p, 10, server, delta) == 641);
	TEST_CHECK (p.error[0] == 0 && p.origins[10][0] == 0);
	// the sum of the three
	server[0] = 300; server[1] = -300; server[2] = 50;
	TEST_CHECK (CL_PredictCheck (&p, 10, server, delta) == 650);
	TEST_CHECK (p.error[0] == 0);
}

static void test_clear_error (void)
{
	prediction_t	p = pred_default ();

	Fake_Reset ();
	p.error[0] = 1; p.error[1] = 2; p.error[2] = 3;
	CL_PredictClearError (&p);
	TEST_CHECK (p.error[0] == 0 && p.error[1] == 0 && p.error[2] == 0);
}

// a server running the same commands: the client's prediction is checked against it for a hundred commands
static void test_check_then_predict (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();
	pmove_t			srv;
	int				k, delta[3];
	int				worst = 0;

	memset (&srv, 0, sizeof(srv));
	srv.s = in.base;
	srv.trace = floor_trace;
	srv.pointcontents = no_contents;
	for (k = 10; k < 110; k++)
	{
		int ack = k + 1;

		ring[ack & (CMD_BACKUP - 1)].forwardmove = (short)(k % 3 ? 400 : -200);
		ring[ack & (CMD_BACKUP - 1)].sidemove = (short)(k % 5 ? 0 : 150);
		ring[ack & (CMD_BACKUP - 1)].msec = (byte)(8 + k % 7);
		ring[ack & (CMD_BACKUP - 1)].angles[YAW] = (short)(k * 400);
		// the server runs command ack from its state; the client, which has this command and two more, predicts them
		in.base = srv.s;
		in.ack = k;
		in.current = k + 4;
		ring[(k + 2) & (CMD_BACKUP - 1)] = ring[ack & (CMD_BACKUP - 1)];
		ring[(k + 3) & (CMD_BACKUP - 1)] = ring[ack & (CMD_BACKUP - 1)];
		TEST_ASSERT (predict (&in, &p));
		srv.cmd = ring[ack & (CMD_BACKUP - 1)];
		Pmove (&srv);
		if (k > 10)
		{
			int	origin[3] = { srv.s.origin[0], srv.s.origin[1], srv.s.origin[2] };
			int len = CL_PredictCheck (&p, ack, origin, delta);

			if (len > worst)
				worst = len;
		}
	}
	TEST_CHECK (worst == 0 && p.error[0] == 0 && p.error[1] == 0 && p.error[2] == 0);
	TEST_MSG ("worst miss %d", worst);
}

// ---- 32-bit positions ----

// the prediction starts from in->basew; in->base's position and velocity are not read
static void test_reads_basew (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();

	PM_WidenState (&in.base, &in.basew);
	in.basew.origin[0] = 800;
	in.base.origin[0] = 999;
	in.base.velocity[0] = 1600;
	in.move_frac = 0.5f;
	TEST_CHECK (CL_Predict (&in, &p));
	TEST_CHECK (p.origin[0] == 100);
}

// within 16 bits the wide move is the classic move
static void test_wide_same_within_16_bits (void)
{
	predin_t		in = in_default ();
	prediction_t	classic = pred_default (), wide = pred_default ();

	commands (&in, 5, 400, 12);
	ring[12].sidemove = 200;
	ring[13].angles[YAW] = ANGLE2SHORT (30.0f);
	in.pending_msec = 7;
	in.pending.forwardmove = 400;
	TEST_CHECK (predict (&in, &classic));
	in.wide = true;
	TEST_CHECK (CL_Predict (&in, &wide));
	TEST_CHECK (same_pred (&classic, &wide));
}

// a run from x = 4,000 units along +x: the wide move goes on past the 4,096 units the classic move holds, and a server
// running the same commands with the wide move agrees with every prediction
static void test_wide_past_4096 (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();
	pmove_t			srv;
	pmwide_t		srvw;
	int				k, delta[3];
	int				worst = 0;

	memset (&srv, 0, sizeof(srv));
	srv.s = in.base;
	srv.trace = floor_trace;
	srv.pointcontents = no_contents;
	PM_WidenState (&srv.s, &srvw);
	srvw.origin[0] = 4000 * 8;
	srvw.velocity[0] = 300 * 8;
	in.wide = true;
	for (k = 10; k < 70; k++)
	{
		int ack = k + 1;

		ring[ack & (CMD_BACKUP - 1)].forwardmove = 400;
		ring[ack & (CMD_BACKUP - 1)].msec = 50;
		ring[(k + 2) & (CMD_BACKUP - 1)] = ring[ack & (CMD_BACKUP - 1)];
		ring[(k + 3) & (CMD_BACKUP - 1)] = ring[ack & (CMD_BACKUP - 1)];
		// the client predicts commands ack to k + 3 from the server's state before ack; the server then runs ack
		in.base = srv.s;
		in.basew = srvw;
		in.ack = k;
		in.current = k + 4;
		TEST_ASSERT (CL_Predict (&in, &p));
		srv.cmd = ring[ack & (CMD_BACKUP - 1)];
		PM_MoveState (&srv, &srvw, false);
		if (k > 10)
		{
			int len = CL_PredictCheck (&p, ack, srvw.origin, delta);

			if (len > worst)
				worst = len;
		}
	}
	TEST_CHECK (srvw.origin[0] > 4400 * 8);
	TEST_MSG ("server at x = %d", srvw.origin[0]);
	TEST_CHECK (p.origin[0] > 4400 && p.origins[(k + 2) & (CMD_BACKUP - 1)][0] > srvw.origin[0]);
	TEST_MSG ("predicted x = %g", p.origin[0]);
	TEST_CHECK (worst == 0);
	TEST_MSG ("worst miss %d", worst);
}

// the ends of the range: the difference is taken in 64 bits; one an int cannot hold, and the sum, are held at its ends.
// Each is a teleport: the error is cleared and the ring is left alone
static void test_check_range_ends (void)
{
	prediction_t	p = pred_default ();
	int				server[3] = { INT_MAX, 0, RING_Z };
	int				delta[3];

	Fake_Reset ();
	p.origins[10][0] = INT_MIN;
	p.error[0] = 9;
	TEST_CHECK (CL_PredictCheck (&p, 10, server, delta) == INT_MAX);
	TEST_CHECK (delta[0] == INT_MAX && delta[1] == 0 && delta[2] == 0);
	TEST_CHECK (p.error[0] == 0 && p.origins[10][0] == INT_MIN);
	server[0] = INT_MIN;
	p.origins[10][0] = INT_MAX;
	TEST_CHECK (CL_PredictCheck (&p, 10, server, delta) == INT_MAX);
	TEST_CHECK (delta[0] == INT_MIN && p.origins[10][0] == INT_MAX);
	// three differences that each fit, but whose sum does not
	server[0] = INT_MAX / 2 + 1;
	server[1] = -(INT_MAX / 2 + 1);
	server[2] = RING_Z + 1;
	p.origins[10][0] = 0;
	TEST_CHECK (CL_PredictCheck (&p, 10, server, delta) == INT_MAX);
	TEST_CHECK (delta[0] == INT_MAX / 2 + 1 && delta[1] == -(INT_MAX / 2 + 1) && delta[2] == 1);
	TEST_CHECK (p.origins[10][0] == 0);
}

// the teleport threshold at 32-bit origins: past the classic move's 16 bits, across its ends, and at the ends of the range
static void test_check_teleport_wide (void)
{
	static const int cases[][2] = {		// the predicted x, and the side the server's x is on
		{ 32767 - 320, 1 }, { 32767, 1 }, { -32768, -1 }, { 1000000, 1 }, { -1000000, -1 }, { INT_MAX - 641, 1 },
		{ INT_MIN + 641, -1 },
	};
	size_t	i;

	Fake_Reset ();
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		prediction_t	p = pred_default ();
		int				server[3] = { cases[i][0] + cases[i][1] * 640, 0, RING_Z };
		int				delta[3];

		p.origins[10][0] = cases[i][0];
		TEST_CHECK (CL_PredictCheck (&p, 10, server, delta) == 640);
		TEST_CHECK (delta[0] == cases[i][1] * 640 && p.error[0] == cases[i][1] * 80 && p.origins[10][0] == server[0]);
		TEST_MSG ("x %d: a miss of 640", cases[i][0]);
		server[0] += cases[i][1];
		p.origins[10][0] = cases[i][0];
		TEST_CHECK (CL_PredictCheck (&p, 10, server, delta) == 641);
		TEST_CHECK (p.error[0] == 0 && p.origins[10][0] == cases[i][0]);
		TEST_MSG ("x %d: a teleport at 641", cases[i][0]);
	}
}

// the stair step's rise is taken in 64 bits: a ring holding the far end of the range is no step (an int rise wraps
// to no step here too: a build that traps signed overflow tells the two apart)
static void test_wide_step_far_ring (void)
{
	predin_t		in = in_default ();
	prediction_t	p = pred_default ();
	int				i;

	for (i = 0; i < CMD_BACKUP; i++)
		p.origins[i][2] = INT_MIN;
	commands (&in, 1, 0, 10);
	PM_WidenState (&in.base, &in.basew);
	in.wide = true;
	TEST_CHECK (CL_Predict (&in, &p));
	TEST_CHECK (p.origins[11][2] == FLOOR_Z);
	TEST_CHECK (p.step == 0 && p.step_time == 0);
}

TEST_LIST = {
	{ "nothing_outstanding", test_nothing_outstanding },
	{ "pitch_clamp", test_pitch_clamp },
	{ "pitch_clamp_in_pmove", test_pitch_clamp_in_pmove },
	{ "pitch_clamp_with_delta", test_pitch_clamp_with_delta },
	{ "clamp_pitch_edges", test_clamp_pitch_edges },
	{ "teleport_angles", test_teleport_angles },
	{ "prediction_off", test_prediction_off },
	{ "too_many_outstanding", test_too_many_outstanding },
	{ "commands_fill_their_slots", test_commands_fill_their_slots },
	{ "ring_wraps", test_ring_wraps },
	{ "deterministic", test_deterministic },
	{ "two_instances", test_two_instances },
	{ "input_is_not_changed", test_input_is_not_changed },
	{ "stair_step", test_stair_step },
	{ "no_step_for_other_rises", test_no_step_for_other_rises },
	{ "no_step_in_the_air", test_no_step_in_the_air },
	{ "async_step_once_per_command", test_async_step_once_per_command },
	{ "async_step_of_pending_not_taken_again", test_async_step_of_pending_not_taken_again },
	{ "not_async_step_taken_twice", test_not_async_step_taken_twice },
	{ "pending_command", test_pending_command },
	{ "pending_ignored_for_vehicles", test_pending_ignored_for_vehicles },
	{ "kept_step", test_kept_step },
	{ "kept_step_none", test_kept_step_none },
	{ "end_after_run", test_end_after_run },
	{ "end_after_pending", test_end_after_pending },
	{ "end_without_step", test_end_without_step },
	{ "end_kept_when_not_predicting", test_end_kept_when_not_predicting },
	{ "move_frac", test_move_frac },
	{ "snap_nearest", test_snap_nearest },
	{ "vehicle_vec", test_vehicle_vec },
	{ "step_function", test_step_function },
	{ "state_through_replay", test_state_through_replay },
	{ "state_mode_from_base", test_state_mode_from_base },
	{ "module_mode_pending", test_module_mode_pending },
	{ "no_move_no_state", test_no_move_no_state },
	{ "check_exact", test_check_exact },
	{ "check_miss", test_check_miss },
	{ "check_teleport", test_check_teleport },
	{ "clear_error", test_clear_error },
	{ "check_then_predict", test_check_then_predict },
	{ "reads_basew", test_reads_basew },
	{ "wide_same_within_16_bits", test_wide_same_within_16_bits },
	{ "wide_past_4096", test_wide_past_4096 },
	{ "check_range_ends", test_check_range_ends },
	{ "check_teleport_wide", test_check_teleport_wide },
	{ "wide_step_far_ring", test_wide_step_far_ring },
	{ NULL, NULL }
};
