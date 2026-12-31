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
// unit tests of the parts of lag compensation that hold no engine state (server/sv_lagcore.c): the box history of a
// player (its box, angles and shape), its lookup by time, the shot clock and the window of an acknowledged frame
#include <limits.h>
#include <string.h>
#include "acutest.h"
#include "fakes.h"
#include "../../server/sv_lagcore.h"

#define FRAME		100			// a game frame in milliseconds
#define WINDOW		(16 * FRAME)	// the stale-ack window of a client sent every frame
#define NO_BOX		-100000.0f	// x_at: no box at that time (no test records this x)

static const vec3_t	stand_mins = {-16, -16, -24}, stand_maxs = {16, 16, 48};

static laghistory_t history (void)
{
	laghistory_t	h;

	memset (&h, 0xff, sizeof(h));
	SV_LagClear (&h);
	return h;
}

// a record of a box at this time, with angles 0 and no shape
static void record_box (laghistory_t *h, int time, const vec3_t origin, const vec3_t mins, const vec3_t maxs)
{
	lagbox_t	box;

	memset (&box, 0, sizeof(box));
	box.time = time;
	VectorCopy (origin, box.origin);
	VectorCopy (mins, box.mins);
	VectorCopy (maxs, box.maxs);
	SV_LagRecord (h, &box);
}

// a standing player at x at this time
static void record_x (laghistory_t *h, int time, float x)
{
	vec3_t	origin = {0, 0, 0};

	origin[0] = x;
	record_box (h, time, origin, stand_mins, stand_maxs);
}

// the x of the box at time, or NO_BOX when there is none
static float x_at (const laghistory_t *h, int time)
{
	lagbox_t	box;

	if (!SV_LagBoxAt (h, time, &box))
		return NO_BOX;
	return box.origin[0];
}

static qboolean same_vec (const vec3_t a, const vec3_t b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

static void test_cleared_history_has_no_box (void)
{
	laghistory_t	h = history ();
	int				t;

	for (t = -FRAME ; t <= 3000 ; t += 50)
	{
		TEST_CHECK (x_at (&h, t) == NO_BOX);
		TEST_MSG ("time %d", t);
	}
}

static void test_one_record (void)
{
	laghistory_t	h = history ();
	lagbox_t		box;

	record_x (&h, 1000, 64);
	TEST_CHECK (x_at (&h, 999) == NO_BOX);
	TEST_CHECK (x_at (&h, 900) == NO_BOX);
	TEST_CHECK (SV_LagBoxAt (&h, 1000, &box));
	TEST_CHECK (box.time == 1000 && box.origin[0] == 64 && box.origin[1] == 0 && box.origin[2] == 0);
	TEST_CHECK (same_vec (box.mins, stand_mins) && same_vec (box.maxs, stand_maxs));
	TEST_CHECK (x_at (&h, 1100) == 64);
	TEST_CHECK (SV_LagBoxAt (&h, 1100, &box) && box.time == 1000);
}

static void test_interpolation (void)
{
	laghistory_t	h = history ();
	vec3_t			from = {0, 0, 0}, to = {100, -200, 40};
	const vec3_t	to_mins = {-32, -8, -40}, to_maxs = {16, 16, 24};
	lagbox_t		box;

	record_box (&h, 1000, from, stand_mins, stand_maxs);
	record_box (&h, 1100, to, to_mins, to_maxs);

	TEST_CHECK (SV_LagBoxAt (&h, 1050, &box));
	TEST_CHECK (box.time == 1050);
	TEST_CHECK (box.origin[0] == 50 && box.origin[1] == -100 && box.origin[2] == 20);
	TEST_CHECK (box.mins[0] == -24 && box.mins[1] == -12 && box.mins[2] == -32);
	TEST_CHECK (box.maxs[0] == 16 && box.maxs[1] == 16 && box.maxs[2] == 36);

	TEST_CHECK (SV_LagBoxAt (&h, 1000, &box));
	TEST_CHECK (same_vec (box.origin, from) && same_vec (box.mins, stand_mins) && same_vec (box.maxs, stand_maxs));
	TEST_CHECK (SV_LagBoxAt (&h, 1100, &box));
	TEST_CHECK (same_vec (box.origin, to) && same_vec (box.mins, to_mins) && same_vec (box.maxs, to_maxs));
	TEST_CHECK (x_at (&h, 1075) == 75);
}

// a path that is not a straight line: each time between two records takes those two, not the newest
static void test_interpolation_between_older_records (void)
{
	laghistory_t	h = history ();
	int				i;

	for (i = 0 ; i <= 5 ; i++)
		record_x (&h, 1000 + i * FRAME, (float)(i * i * 10));
	for (i = 0 ; i < 5 ; i++)
	{
		TEST_CHECK (x_at (&h, 1000 + i * FRAME + 50) == (float)(i * i * 10 + (i + 1) * (i + 1) * 10) / 2);
		TEST_MSG ("between records %d and %d", i, i + 1);
	}
}

// two records of one time (no frame between them): that time and later give the newer one, earlier ones a finite box
static void test_records_sharing_a_time (void)
{
	laghistory_t	h = history ();

	record_x (&h, 1000, 10);
	record_x (&h, 1100, 20);
	record_x (&h, 1100, 30);
	record_x (&h, 1200, 40);
	TEST_CHECK (x_at (&h, 1100) == 30);
	TEST_CHECK (x_at (&h, 1150) == 35);
	TEST_CHECK (x_at (&h, 1050) == 15);
}

static void test_break_hides_what_came_before (void)
{
	laghistory_t	h = history ();

	record_x (&h, 1000, 10);
	record_x (&h, 1100, 20);
	SV_LagBreak (&h);
	record_x (&h, 1300, 30);
	record_x (&h, 1400, 40);

	TEST_CHECK (x_at (&h, 1000) == NO_BOX);
	TEST_CHECK (x_at (&h, 1100) == NO_BOX);
	TEST_CHECK (x_at (&h, 1200) == NO_BOX);
	TEST_CHECK (x_at (&h, 1299) == NO_BOX);
	TEST_CHECK (x_at (&h, 1300) == 30);
	TEST_CHECK (x_at (&h, 1350) == 35);
	TEST_CHECK (x_at (&h, 1500) == 40);
}

// a player solid again before his next record: the newest record is the break
static void test_newest_break_has_no_box (void)
{
	laghistory_t	h = history ();
	int				t;

	record_x (&h, 1000, 10);
	record_x (&h, 1100, 20);
	SV_LagBreak (&h);
	for (t = 0 ; t <= 2000 ; t += 50)
	{
		TEST_CHECK (x_at (&h, t) == NO_BOX);
		TEST_MSG ("time %d", t);
	}
}

static void test_wrap_around (void)
{
	laghistory_t	h = history ();
	lagbox_t		box;
	int				i;

	int				t;
	float			expected;

	for (i = 1 ; i <= LAG_HISTORY + 4 ; i++)
		record_x (&h, i * FRAME, i);

	// the oldest record held is frame 5, the newest frame LAG_HISTORY + 4; every pair of slots between them, across the
	// array's end
	for (t = 0 ; t <= (LAG_HISTORY + 6) * FRAME ; t += 50)
	{
		expected = (float)t / FRAME;
		if (expected < 5)
			expected = 5;
		if (expected > LAG_HISTORY + 4)
			expected = LAG_HISTORY + 4;
		TEST_CHECK (x_at (&h, t) == expected);
		TEST_MSG ("time %d", t);
	}
	TEST_CHECK (SV_LagBoxAt (&h, 50, &box) && box.time == 5 * FRAME);
}

// a player who joined later: nothing before his first record, whatever the slot held before
static void test_joined_later (void)
{
	laghistory_t	h = history ();
	int				i;

	for (i = 1 ; i <= LAG_HISTORY + 4 ; i++)
		record_x (&h, i * FRAME, 1000 + i);
	SV_LagClear (&h);
	record_x (&h, 30 * FRAME, 1);
	record_x (&h, 31 * FRAME, 2);

	TEST_CHECK (x_at (&h, 20 * FRAME) == NO_BOX);
	TEST_CHECK (x_at (&h, 30 * FRAME - 1) == NO_BOX);
	TEST_CHECK (x_at (&h, 30 * FRAME) == 1);
	TEST_CHECK (x_at (&h, 31 * FRAME) == 2);
}

static void test_teleport_event_breaks_every_time (void)
{
	laghistory_t	h = history ();
	int				i;

	record_x (&h, 1000, 10);
	for (i = 1 ; i <= 3 ; i++)
	{
		SV_LagTeleport (&h, true, false);
		record_x (&h, 1000 + i * FRAME, 10 + i);
		TEST_CHECK (x_at (&h, 1000 + i * FRAME) == 10 + i);
		TEST_CHECK (x_at (&h, 1000 + i * FRAME - 50) == NO_BOX);
		TEST_MSG ("event %d", i);
	}
}

static void test_teleport_flag_breaks_on_its_rising_edge (void)
{
	laghistory_t	h = history ();
	int				i;

	record_x (&h, 1000, 10);
	SV_LagTeleport (&h, false, true);
	record_x (&h, 1100, 20);
	TEST_CHECK (x_at (&h, 1050) == NO_BOX);

	// still set while the player sends no commands: the records accumulate
	for (i = 2 ; i <= 5 ; i++)
	{
		SV_LagTeleport (&h, false, true);
		record_x (&h, 1000 + i * FRAME, 20);
	}
	TEST_CHECK (x_at (&h, 1250) == 20);
	TEST_CHECK (x_at (&h, 1100) == 20);
	TEST_CHECK (x_at (&h, 1050) == NO_BOX);

	// cleared, then set again: a break again
	SV_LagTeleport (&h, false, false);
	record_x (&h, 1600, 30);
	TEST_CHECK (x_at (&h, 1550) == 25);
	SV_LagTeleport (&h, false, true);
	record_x (&h, 1700, 40);
	TEST_CHECK (x_at (&h, 1700) == 40);
	TEST_CHECK (x_at (&h, 1650) == NO_BOX);
}

static void test_clear_resets_the_teleport_flag (void)
{
	laghistory_t	h = history ();

	TEST_CHECK (!h.teleport_flag);
	SV_LagTeleport (&h, false, true);
	TEST_CHECK (h.teleport_flag);
	SV_LagClear (&h);
	TEST_CHECK (!h.teleport_flag);

	// so the flag set at the first record after the clear breaks
	record_x (&h, 1000, 10);
	SV_LagTeleport (&h, false, true);
	record_x (&h, 1100, 20);
	TEST_CHECK (x_at (&h, 1050) == NO_BOX);
}

static void test_contains (void)
{
	lagbox_t	box;
	vec3_t		p;
	int			axis;

	memset (&box, 0, sizeof(box));
	VectorSet (box.origin, 100, 200, 300);
	VectorCopy (stand_mins, box.mins);
	VectorCopy (stand_maxs, box.maxs);

	TEST_CHECK (SV_LagBoxContains (&box, box.origin));
	for (axis = 0 ; axis < 3 ; axis++)
	{
		VectorCopy (box.origin, p);
		p[axis] = box.origin[axis] + box.mins[axis];
		TEST_CHECK (SV_LagBoxContains (&box, p));
		TEST_MSG ("low face of axis %d", axis);
		p[axis] -= 0.5f;
		TEST_CHECK (!SV_LagBoxContains (&box, p));
		TEST_MSG ("below axis %d", axis);
		p[axis] = box.origin[axis] + box.maxs[axis];
		TEST_CHECK (SV_LagBoxContains (&box, p));
		TEST_MSG ("high face of axis %d", axis);
		p[axis] += 0.5f;
		TEST_CHECK (!SV_LagBoxContains (&box, p));
		TEST_MSG ("above axis %d", axis);
	}
}

static lagclock_t clock_unset (void)
{
	lagclock_t	c;

	memset (&c, 0x55, sizeof(c));
	SV_LagClockClear (&c);
	return c;
}

static void test_clock_unset_until_acked (void)
{
	lagclock_t	c = clock_unset ();

	TEST_CHECK (c.acked == -1);
	TEST_CHECK (SV_LagShotTime (&c, 5000, WINDOW, 500) == -1);
	SV_LagThink (&c, FRAME, 30);
	TEST_CHECK (SV_LagShotTime (&c, 5000, WINDOW, 500) == -1);

	SV_LagAck (&c, 5000);
	SV_LagThink (&c, FRAME, 30);
	TEST_CHECK (SV_LagShotTime (&c, 5000, WINDOW, 500) == 4900);

	SV_LagAck (&c, -1);
	TEST_CHECK (SV_LagShotTime (&c, 5000, WINDOW, 500) == -1);
}

// early in a level, where the window alone would not refuse it
static void test_clock_unset_early_in_a_level (void)
{
	lagclock_t	c = clock_unset ();

	SV_LagThink (&c, FRAME, 30);
	TEST_CHECK (SV_LagShotTime (&c, 100, WINDOW, 500) == -1);
	TEST_CHECK (SV_LagShotTime (&c, 1500, WINDOW, 1500) == -1);
}

static void test_think_does_nothing_while_unset (void)
{
	lagclock_t	c = clock_unset ();

	c.shot = 1234;
	SV_LagThink (&c, FRAME, 30);
	TEST_CHECK (c.shot == 1234 && c.acked == -1);
}

// the view advances with the commands, held within a frame behind the acknowledged frame
static void test_think_clamps (void)
{
	lagclock_t	c = clock_unset ();

	SV_LagAck (&c, 5000);
	SV_LagThink (&c, FRAME, 30);
	TEST_CHECK (c.shot == 4900);
	SV_LagThink (&c, FRAME, 30);
	TEST_CHECK (c.shot == 4930);
	SV_LagThink (&c, FRAME, 50);
	TEST_CHECK (c.shot == 4980);
	SV_LagThink (&c, FRAME, 50);
	TEST_CHECK (c.shot == 5000);
	SV_LagThink (&c, FRAME, 255);
	TEST_CHECK (c.shot == 5000);

	// a newer frame: the view moves on from where it stood, at least to a frame behind it
	SV_LagAck (&c, 5100);
	SV_LagThink (&c, FRAME, 30);
	TEST_CHECK (c.shot == 5030);
	SV_LagAck (&c, 5500);
	SV_LagThink (&c, FRAME, 0);
	TEST_CHECK (c.shot == 5400);

	// an older one (a reordered move): held at it
	SV_LagAck (&c, 5200);
	SV_LagThink (&c, FRAME, 10);
	TEST_CHECK (c.shot == 5200);
}

static void test_shot_time_bounds (void)
{
	lagclock_t	c = clock_unset ();

	SV_LagAck (&c, 5000);
	SV_LagThink (&c, FRAME, 30);
	SV_LagThink (&c, FRAME, 30);		// 4930
	TEST_CHECK (SV_LagShotTime (&c, 5000, WINDOW, 500) == 4930);
	TEST_CHECK (SV_LagShotTime (&c, 5100, WINDOW, 500) == 4930);
	TEST_CHECK (SV_LagShotTime (&c, 5100, WINDOW, 100) == 5000);
	TEST_CHECK (SV_LagShotTime (&c, 5300, WINDOW, 300) == 5000);
	TEST_CHECK (SV_LagShotTime (&c, 4900, WINDOW, 500) == 4900);
	TEST_CHECK (SV_LagShotTime (&c, 6400, WINDOW, 1500) == 4930);
}

// an acknowledged frame a window or more before now is no bound; the window is the client's, 16 of its frames
static void test_shot_time_old_ack (void)
{
	lagclock_t	c = clock_unset ();

	SV_LagAck (&c, 5000);
	SV_LagThink (&c, FRAME, 100);

	// a client sent 10 frames a second: 1600 ms
	TEST_CHECK (SV_LagShotTime (&c, 6599, 1600, 1500) == 6599 - 1500);
	TEST_CHECK (SV_LagShotTime (&c, 6600, 1600, 1500) == -1);
	TEST_CHECK (SV_LagShotTime (&c, 6700, 1600, 1500) == -1);

	// a client sent 40 frames a second: 400 ms
	TEST_CHECK (SV_LagShotTime (&c, 5399, 400, 100) == 5399 - 100);
	TEST_CHECK (SV_LagShotTime (&c, 5400, 400, 100) == -1);
}

// a frame among the 16 up to now gives its time; any other frame gives -1, and so does one whose time does not fit an
// int
static void test_acked_time_window (void)
{
	const int	max_frame = INT_MAX / FRAME;

	TEST_CHECK (SV_LagAckedTime (50, 50, 16, FRAME) == 50 * FRAME);
	TEST_CHECK (SV_LagAckedTime (35, 50, 16, FRAME) == 35 * FRAME);
	TEST_CHECK (SV_LagAckedTime (34, 50, 16, FRAME) == -1);
	TEST_CHECK (SV_LagAckedTime (51, 50, 16, FRAME) == -1);
	TEST_CHECK (SV_LagAckedTime (0, 50, 16, FRAME) == -1);
	TEST_CHECK (SV_LagAckedTime (UINT64_MAX, 50, 16, FRAME) == -1);
	TEST_CHECK (SV_LagAckedTime (1, 1, 16, FRAME) == FRAME);
	TEST_CHECK (SV_LagAckedTime ((uint64_t)max_frame, (uint64_t)max_frame, 16, FRAME) == max_frame * FRAME);
	TEST_CHECK (SV_LagAckedTime ((uint64_t)max_frame + 1, (uint64_t)max_frame + 1, 16, FRAME) == -1);
}

static void test_clock_clear_unsets (void)
{
	lagclock_t	c = clock_unset ();

	SV_LagAck (&c, 5000);
	SV_LagThink (&c, FRAME, 30);
	TEST_CHECK (SV_LagShotTime (&c, 5000, WINDOW, 500) != -1);
	SV_LagClockClear (&c);
	TEST_CHECK (c.acked == -1);
	TEST_CHECK (SV_LagShotTime (&c, 5000, WINDOW, 500) == -1);
}

// a record of a turned, shaped body at this time: at the origin, standing, with these angles and a box of half size half
static void record_turned (laghistory_t *h, int time, float pitch, float yaw, float roll, float half)
{
	lagbox_t	box;

	memset (&box, 0, sizeof(box));
	box.time = time;
	VectorCopy (stand_mins, box.mins);
	VectorCopy (stand_maxs, box.maxs);
	VectorSet (box.angles, pitch, yaw, roll);
	box.shape.kind = CM_ENTSHAPE_BOX;
	VectorSet (box.shape.mins, -half, -half, -half);
	VectorSet (box.shape.maxs, half, half, half);
	SV_LagRecord (h, &box);
}

// a record keeps every member it was given, the angles and the shape too
static void test_record_keeps_angles_and_shape (void)
{
	laghistory_t	h = history ();
	lagbox_t		box;
	const vec3_t	angles = {-10.5f, 270.25f, 33};

	record_turned (&h, 1000, -10.5f, 270.25f, 33, 12.125f);
	TEST_CHECK (SV_LagBoxAt (&h, 1000, &box));
	TEST_CHECK (box.time == 1000 && same_vec (box.angles, angles));
	TEST_CHECK (box.shape.kind == CM_ENTSHAPE_BOX && box.shape.mins[2] == -12.125f && box.shape.maxs[0] == 12.125f);
	TEST_CHECK (SV_LagBoxAt (&h, 1200, &box) && same_vec (box.angles, angles));		// after the newest: the newest
}

// between two records each angle takes the short way round, across 180 and -180 too
static void test_angles_lerped_the_short_way (void)
{
	static const struct
	{
		float	from[3], to[3];
		float	half[3];		// halfway
	} cases[] =
	{
		{ {10, 0, -20}, {30, 0, 20}, {20, 0, 0} },				// no wrap
		{ {0, 170, 0}, {0, -170, 0}, {0, 180, 0} },				// across 180
		{ {0, -170, 0}, {0, 170, 0}, {0, -180, 0} },			// across -180
		{ {0, 350, 0}, {0, 10, 0}, {0, 360, 0} },				// across 0 from above
		{ {-170, 0, 175}, {170, 0, -175}, {-180, 0, 180} },		// pitch and roll the same way
	};
	int		i, j;

	for (i = 0 ; i < (int)(sizeof(cases) / sizeof(cases[0])) ; i++)
	{
		laghistory_t	h = history ();
		lagbox_t		box;

		record_turned (&h, 1000, cases[i].from[0], cases[i].from[1], cases[i].from[2], 8);
		record_turned (&h, 1100, cases[i].to[0], cases[i].to[1], cases[i].to[2], 8);
		TEST_CHECK (SV_LagBoxAt (&h, 1050, &box));
		for (j = 0 ; j < 3 ; j++)
		{
			TEST_CHECK (box.angles[j] == cases[i].half[j]);
			TEST_MSG ("case %d, angle %d: %g, expected %g", i, j, box.angles[j], cases[i].half[j]);
		}
		TEST_CHECK (SV_LagBoxAt (&h, 1000, &box) && same_vec (box.angles, cases[i].from));
	}
}

// between two records the shape is the earlier record's, until the later record's time
static void test_shape_from_the_earlier_record (void)
{
	laghistory_t	h = history ();
	lagbox_t		box;

	record_turned (&h, 1000, 0, 0, 0, 8);
	record_turned (&h, 1100, 0, 90, 0, 24);
	TEST_CHECK (SV_LagBoxAt (&h, 1000, &box) && box.shape.maxs[0] == 8);
	TEST_CHECK (SV_LagBoxAt (&h, 1099, &box) && box.shape.maxs[0] == 8 && box.shape.kind == CM_ENTSHAPE_BOX);
	TEST_CHECK (SV_LagBoxAt (&h, 1100, &box) && box.shape.maxs[0] == 24);

	// a record without a shape after one with: none from that record's time on, the shape before it
	record_x (&h, 1200, 0);
	TEST_CHECK (SV_LagBoxAt (&h, 1150, &box) && box.shape.kind == CM_ENTSHAPE_BOX && box.shape.maxs[0] == 24);
	TEST_CHECK (SV_LagBoxAt (&h, 1200, &box) && box.shape.kind == CM_ENTSHAPE_NONE);
}

// a break between two shaped records: no body before the later record, as for a box
static void test_break_between_shaped_records (void)
{
	laghistory_t	h = history ();
	lagbox_t		box;

	record_turned (&h, 1000, 0, 0, 30, 8);
	SV_LagBreak (&h);
	record_turned (&h, 1100, 0, 0, -30, 16);
	TEST_CHECK (!SV_LagBoxAt (&h, 1050, &box));
	TEST_CHECK (!SV_LagBoxAt (&h, 1000, &box));
	TEST_CHECK (SV_LagBoxAt (&h, 1100, &box) && box.angles[ROLL] == -30 && box.shape.maxs[0] == 16);
}

TEST_LIST = {
	{ "cleared_history_has_no_box", test_cleared_history_has_no_box },
	{ "one_record", test_one_record },
	{ "interpolation", test_interpolation },
	{ "interpolation_between_older_records", test_interpolation_between_older_records },
	{ "records_sharing_a_time", test_records_sharing_a_time },
	{ "break_hides_what_came_before", test_break_hides_what_came_before },
	{ "newest_break_has_no_box", test_newest_break_has_no_box },
	{ "wrap_around", test_wrap_around },
	{ "joined_later", test_joined_later },
	{ "teleport_event_breaks_every_time", test_teleport_event_breaks_every_time },
	{ "teleport_flag_breaks_on_its_rising_edge", test_teleport_flag_breaks_on_its_rising_edge },
	{ "clear_resets_the_teleport_flag", test_clear_resets_the_teleport_flag },
	{ "contains", test_contains },
	{ "clock_unset_until_acked", test_clock_unset_until_acked },
	{ "clock_unset_early_in_a_level", test_clock_unset_early_in_a_level },
	{ "think_does_nothing_while_unset", test_think_does_nothing_while_unset },
	{ "think_clamps", test_think_clamps },
	{ "shot_time_bounds", test_shot_time_bounds },
	{ "shot_time_old_ack", test_shot_time_old_ack },
	{ "clock_clear_unsets", test_clock_clear_unsets },
	{ "acked_time_window", test_acked_time_window },
	{ "record_keeps_angles_and_shape", test_record_keeps_angles_and_shape },
	{ "angles_lerped_the_short_way", test_angles_lerped_the_short_way },
	{ "shape_from_the_earlier_record", test_shape_from_the_earlier_record },
	{ "break_between_shaped_records", test_break_between_shaped_records },
	{ NULL, NULL }
};
