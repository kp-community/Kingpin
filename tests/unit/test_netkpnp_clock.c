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
// unit tests of the KPNP clock (Netkpnp_ClockStart, Netkpnp_Now, Netkpnp_AdvanceTo and Netkpnp_SleepMs in
// qcommon/net_kpnp.c): a step of curtime, or under fixedtime of the frames' game time (com_fixed_ms), counts in full up
// to a second and as a second past it, as the time the process was blocked; moving the clock on to a wake time and the
// sleep before it are not held to that second. The expected values are written here by hand.
//
// Partitions (id, function, class, representatives, case):
//
//   P01 Netkpnp_Now        no step                    curtime unchanged: the clock unchanged     step_none
//   P02 Netkpnp_Now        a step under the second    1, 999 ms: in full                         step_under
//   P03 Netkpnp_Now        a step of the second       1000 ms: in full                           step_at
//   P04 Netkpnp_Now        a step over the second     1001 ms, 31 s, INT_MAX ms: a second        step_over
//   P05 Netkpnp_Now        the step after a long one  100 ms after a capped one: in full         step_after
//   P06 Netkpnp_Now        steps under the second     310 steps of 100 ms: 31 s in full          step_many
//   P07 Netkpnp_Now        curtime wraps              a 20 ms step: in full; 5000 ms: a second   step_wrap
//   P08 Netkpnp_AdvanceTo  a wake 31 s on             the clock moved to it whole, true          advance_far
//   P09 Netkpnp_AdvanceTo  a wake now, past or never  false, the clock as it was                 advance_not
//   P10 Netkpnp_SleepMs    a wake 31 s on             msec                                       sleep_far
//   P11 Netkpnp_SleepMs    a wake sooner than msec    5 ms on: 5; 1 us on, past: 1; never: msec  sleep_near
//   P12 Netkpnp_Now        fixedtime, no frame        curtime 700 ms, then 31 s on: unchanged    fixed_no_frame
//   P13 Netkpnp_Now        fixedtime, a frame         com_fixed_ms 10 on: 10 ms, two clocks same fixed_frame
//   P14 Netkpnp_Now        fixedtime on, then off     no jump at either change; real steps full  fixed_switch
//   P15 Netkpnp_Now        fixedtime, a long frame    com_fixed_ms 5000 on: a second             fixed_long
//   P16 Netkpnp_Now        fixedtime, remote peer     curtime 250 ms, then 5 s on: in full       fixed_remote
#include <limits.h>
#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/net_kpnp.h"

#define	SECOND_US	1000000u	// the most one step counts (NETKPNP_STEP_MAX_MS), in microseconds

static netkpnp_clock_t	test_clock;
static unsigned			test_start;		// test_clock.last when it was started

// the library's random port, which these tests never call
void Sys_RandomBytes (void *buffer, size_t size)
{
	memset (buffer, 0, size);
}

// a clock at now microseconds, started at curtime start, with fixedtime 0
static void setup (uint64_t now, int start)
{
	Fake_Reset ();
	curtime = start;
	Netkpnp_ClockStart (&test_clock, true);
	test_clock.now = now;
	test_start = test_clock.last;
}

// the milliseconds the clock's last read is past its start
static unsigned moved (void)
{
	return test_clock.last - test_start;
}

// the clock read with curtime at ms: the microseconds it moved
static uint64_t step (int ms)
{
	const uint64_t	before = test_clock.now;

	curtime = ms;
	return Netkpnp_Now (&test_clock).v - before;
}

static void test_step_none (void)
{
	setup (5000, 100);
	TEST_CHECK (step (100) == 0 && test_clock.now == 5000 && moved () == 0);
}

static void test_step_under (void)
{
	setup (0, 0);
	TEST_CHECK (step (1) == 1000);
	TEST_CHECK (step (1000) == 999000);
	TEST_CHECK (test_clock.now == 1000000 && moved () == 1000);
}

static void test_step_at (void)
{
	setup (0, 0);
	TEST_CHECK (step (1000) == SECOND_US);
}

static void test_step_over (void)
{
	setup (0, 0);
	TEST_CHECK (step (1001) == SECOND_US && moved () == 1001);
	setup (0, 0);
	TEST_CHECK (step (31000) == SECOND_US && moved () == 31000);
	setup (0, 0);
	TEST_CHECK (step (INT_MAX) == SECOND_US && moved () == (unsigned)INT_MAX);
}

static void test_step_after (void)
{
	setup (0, 0);
	TEST_CHECK (step (31000) == SECOND_US);
	TEST_CHECK (step (31100) == 100000);
	TEST_CHECK (test_clock.now == SECOND_US + 100000);
}

static void test_step_many (void)
{
	int		i;

	setup (0, 0);
	for (i = 1; i <= 310; i++)
		step (i * 100);
	TEST_CHECK (test_clock.now == 31 * SECOND_US);
}

static void test_step_wrap (void)
{
	setup (0, INT_MAX - 10);
	TEST_CHECK (step (INT_MIN + 9) == 20000 && moved () == 20);
	setup (0, INT_MAX - 10);
	TEST_CHECK (step (INT_MIN + 4989) == SECOND_US);
}

static void test_advance_far (void)
{
	setup (7 * SECOND_US, 0);
	TEST_CHECK (Netkpnp_AdvanceTo (&test_clock, kpnp_time_of (38 * SECOND_US)));
	TEST_CHECK (test_clock.now == 38 * SECOND_US && moved () == 0);
}

static void test_advance_not (void)
{
	setup (7 * SECOND_US, 0);
	TEST_CHECK (!Netkpnp_AdvanceTo (&test_clock, kpnp_time_of (7 * SECOND_US)));
	TEST_CHECK (!Netkpnp_AdvanceTo (&test_clock, kpnp_time_of (6 * SECOND_US)));
	TEST_CHECK (!Netkpnp_AdvanceTo (&test_clock, kpnp_time_of (KPNP_TIME_NEVER)));
	TEST_CHECK (test_clock.now == 7 * SECOND_US);
}

static void test_sleep_far (void)
{
	setup (0, 0);
	TEST_CHECK (Netkpnp_SleepMs (&test_clock, kpnp_time_of (31 * SECOND_US), 100) == 100);
}

static void test_sleep_near (void)
{
	setup (SECOND_US, 0);
	TEST_CHECK (Netkpnp_SleepMs (&test_clock, kpnp_time_of (SECOND_US + 5000), 100) == 5);
	TEST_CHECK (Netkpnp_SleepMs (&test_clock, kpnp_time_of (SECOND_US + 1), 100) == 1);
	TEST_CHECK (Netkpnp_SleepMs (&test_clock, kpnp_time_of (SECOND_US - 1), 100) == 1);
	TEST_CHECK (Netkpnp_SleepMs (&test_clock, kpnp_time_of (KPNP_TIME_NEVER), 100) == 100);
}

static void test_fixed_no_frame (void)
{
	setup (0, 0);
	fixedtime->value = 10;
	TEST_CHECK (step (700) == 0);
	TEST_CHECK (step (31700) == 0 && test_clock.now == 0);
}

static void test_fixed_frame (void)
{
	netkpnp_clock_t	other;

	setup (0, 0);
	Netkpnp_ClockStart (&other, true);
	other.now = 0;
	fixedtime->value = 10;
	com_fixed_ms += 10;
	TEST_CHECK (step (1234) == 10000);
	TEST_CHECK (Netkpnp_Now (&other).v == 10000 && test_clock.now == other.now);
}

static void test_fixed_switch (void)
{
	setup (0, 0);
	TEST_CHECK (step (100) == 100000);
	fixedtime->value = 10;
	com_fixed_ms += 10;
	TEST_CHECK (step (5100) == 10000);		// the real time of the frame is not counted
	fixedtime->value = 0;
	com_fixed_ms += 10;
	TEST_CHECK (step (5150) == 50000);		// nor the game time once fixedtime is 0
	TEST_CHECK (step (5300) == 150000);
}

static void test_fixed_long (void)
{
	setup (0, 0);
	fixedtime->value = 10;
	com_fixed_ms += 5000;
	TEST_CHECK (step (0) == SECOND_US);
}

// a clock with a peer on another machine counts real time in full, under fixedtime and past a second: KPNP's
// time-outs, pacing and CLOSE repeats hold to real seconds
static void test_fixed_remote (void)
{
	netkpnp_clock_t	remote;

	setup (0, 0);
	Netkpnp_ClockStart (&remote, false);
	remote.now = 0;
	fixedtime->value = 10;
	com_fixed_ms += 10;
	curtime = 250;
	TEST_CHECK (Netkpnp_Now (&remote).v == 250000);
	curtime = 5250;
	TEST_CHECK (Netkpnp_Now (&remote).v == 5250000);
}

TEST_LIST = {
	{ "step_none", test_step_none },
	{ "step_under", test_step_under },
	{ "step_at", test_step_at },
	{ "step_over", test_step_over },
	{ "step_after", test_step_after },
	{ "step_many", test_step_many },
	{ "step_wrap", test_step_wrap },
	{ "advance_far", test_advance_far },
	{ "advance_not", test_advance_not },
	{ "sleep_far", test_sleep_far },
	{ "sleep_near", test_sleep_near },
	{ "fixed_no_frame", test_fixed_no_frame },
	{ "fixed_frame", test_fixed_frame },
	{ "fixed_switch", test_fixed_switch },
	{ "fixed_long", test_fixed_long },
	{ "fixed_remote", test_fixed_remote },
	{ NULL, NULL }
};
