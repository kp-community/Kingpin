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
// unit tests of the client's prediction watch (client/cl_predwatch.c), with a fake world and the fake log
//
// Partitions (what, partition, case):
//
//   CL_PredWatchClear   a watch with an open episode, counts and limits: all zero, no event   clear
//   a check's len       0: nothing; 1 to PRED_TELEPORT: a miss; over it: a reset            exact, miss_episode, reset
//   a miss episode      opened by the first miss (pred.miss); the next ones count            miss_episode
//                       settles at a check PREDWATCH_SETTLE_MSEC after its last miss, not    miss_episode
//                       before; a miss after that time settles it and opens the next        settle_on_late_miss
//                       episodes within MOVEWATCH_LOG_MSEC: not logged, nor their end;      miss_limit
//                       the next one logged says skipped
//   a reset             teleport from PMF_TIME_TELEPORT; within the limit: not logged       reset
//                       against a command nothing was predicted for (0,0,0): not logged    reset_unpredicted
//   a step's end        in a solid: why=solid, until a step ends clear                       stuck_solid
//                       asking to move, the same end for MOVEWATCH_BLOCKED_MSEC: blocked;    stuck_blocked
//                       ends only when the player moves
//                       the time is the commands' msec: a long gap between two steps is    blocked_gap
//                       not blocked
//                       a dead player's command does not ask; the spectator does not clip   not_watched
//                       and ends an episode
//   stuck episodes      within MOVEWATCH_LOG_MSEC: not logged, nor their end; skipped        stuck_limit
//   move.tele           a step with local words at the trace level: one line, its command   tele
//                       and the words; at the debug level, or with no words: none
#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/movewatch.h"
#include "../../client/cl_predcore.h"
#include "../../client/cl_predwatch.h"

#define SOLID_X		100		// the fake world is solid from this x on
#define SOLID_ENT	7		// the entity a test in it hits

// ---- the world ----

static trace_t solid_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	trace_t	tr;

	memset (&tr, 0, sizeof(tr));
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	if (start[0] >= SOLID_X)
	{
		tr.startsolid = tr.allsolid = true;
		tr.fraction = 0;
		tr.contents = CONTENTS_SOLID;
		tr.ent = (struct edict_s *)(size_t)SOLID_ENT;
	}
	return tr;
}

static int ent_number (struct edict_s *ent)
{
	return ent ? (int)(size_t)ent : -1;
}

// ---- the input ----

static predcheck_t check_at (int realtime, int dx)
{
	predcheck_t	c;

	memset (&c, 0, sizeof(c));
	c.srv_frame = realtime / 25;
	c.ack = realtime / 10;
	c.realtime = realtime;
	c.server[0] = 800;
	c.server[2] = 192;
	c.delta[0] = dx;
	c.predicted[0] = c.server[0] - dx;
	c.predicted[2] = c.server[2];
	c.len = dx < 0 ? -dx : dx;
	return c;
}

#define STEP_MSEC	25		// a step's command time

static predstep_t step_at (int realtime, float x, qboolean asks)
{
	predstep_t	s;

	memset (&s, 0, sizeof(s));
	s.srv_frame = realtime / 25;
	s.ack = realtime / 10;
	s.realtime = realtime;
	s.msec = STEP_MSEC;
	s.at[0] = x;
	s.at[2] = 24;
	VectorSet (s.mins, -16, -16, -24);
	VectorSet (s.maxs, 16, 16, 48);
	s.velocity[0] = 300;
	s.pm_type = PM_NORMAL;
	s.ground = true;
	s.asks = asks;
	s.server[0] = (int)(x * 8);
	s.server[2] = 192;
	s.trace = solid_trace;
	s.entity = ent_number;
	return s;
}

static void watch_reset (predwatch_t *w)
{
	Fake_Reset ();
	kplog_max[LA_MOVE] = LL_DEBUG;
	CL_PredWatchClear (w);
}

// how many lines of the fake log start with event (with its space)
static int count_of (const char *event)
{
	const char	*p = fake_log;
	size_t		n = strlen (event);
	int			count = 0;

	while (*p)
	{
		if (!strncmp (p, event, n) && p[n] == ' ')
			count++;
		p = strchr (p, '\n');
		if (!p)
			break;
		p++;
	}
	return count;
}

static void test_clear (void)
{
	predwatch_t	w;
	const byte	*b = (const byte *)&w;
	size_t		i, set = 0;

	Fake_Reset ();
	kplog_max[LA_MOVE] = LL_DEBUG;
	memset (&w, 0x5a, sizeof(w));
	w.stuck = "solid";
	CL_PredWatchClear (&w);
	for (i = 0; i < sizeof(w); i++)
		set += b[i] != 0;
	TEST_CHECK (set == 0);
	TEST_CHECK (fake_log[0] == 0);
}

// ---- misses ----

static void test_exact (void)
{
	predwatch_t	w;
	predcheck_t	c = check_at (1000, 0);

	watch_reset (&w);
	CL_PredWatchCheck (&w, &c);
	TEST_CHECK (fake_log[0] == 0);
	TEST_CHECK (!w.missing && w.episode == 0);
}

static void test_miss_episode (void)
{
	predwatch_t	w;
	predcheck_t	c = check_at (1000, 12);

	watch_reset (&w);
	c.pm_type = PM_NORMAL;
	c.mode = 3;
	c.pm_flags = PMF_ON_GROUND;
	CL_PredWatchCheck (&w, &c);
	TEST_CHECK (strstr (fake_log, "pred.miss srv_frame=40 ack=100 predicted=98.5,0,24 server=100,0,24 delta=1.5,0,0 "
		"len=1.5 type=0 mode=3 pm_flags=4 episode=1 skipped=0\n") == fake_log);
	TEST_MSG ("%s", fake_log);

	c = check_at (1100, -40);
	CL_PredWatchCheck (&w, &c);
	c = check_at (1200, 0);
	CL_PredWatchCheck (&w, &c);
	c = check_at (1250, 8);
	CL_PredWatchCheck (&w, &c);
	c = check_at (1749, 0);
	CL_PredWatchCheck (&w, &c);
	TEST_CHECK (count_of ("pred.miss") == 1 && count_of ("pred.settled") == 0);
	TEST_CHECK (w.missing && w.misses == 3 && w.max == 40);

	c = check_at (1750, 0);
	CL_PredWatchCheck (&w, &c);
	TEST_CHECK (strstr (fake_log, "pred.settled srv_frame=70 episode=1 misses=3 max=5 span_ms=250 first_frame=40 "
		"last_frame=50\n") != NULL);
	TEST_MSG ("%s", fake_log);
	TEST_CHECK (!w.missing);
}

static void test_settle_on_late_miss (void)
{
	predwatch_t	w;
	predcheck_t	c = check_at (1000, 8);

	watch_reset (&w);
	CL_PredWatchCheck (&w, &c);
	c = check_at (2600, 16);
	CL_PredWatchCheck (&w, &c);
	TEST_CHECK (count_of ("pred.settled") == 1 && count_of ("pred.miss") == 2);
	TEST_CHECK (strstr (fake_log, "pred.settled srv_frame=104 episode=1 misses=1 max=1 span_ms=0 ") != NULL);
	TEST_CHECK (strstr (fake_log, "pred.miss srv_frame=104 ") != NULL && strstr (fake_log, "episode=2 skipped=0\n"));
	TEST_MSG ("%s", fake_log);
	TEST_CHECK (w.missing && w.episode == 2 && w.misses == 1);
}

static void test_miss_limit (void)
{
	predwatch_t	w;
	predcheck_t	c;
	int			t;

	watch_reset (&w);
	for (t = 1000; t < 2000; t += 500)		// two episodes in a second: the second is not logged, nor its end
	{
		c = check_at (t, 8);
		CL_PredWatchCheck (&w, &c);
		c = check_at (t + 400, 0);
		CL_PredWatchCheck (&w, &c);
	}
	c = check_at (2000, 0);		// settles the second
	CL_PredWatchCheck (&w, &c);
	TEST_CHECK (w.episode == 2 && !w.missing);
	TEST_CHECK (count_of ("pred.miss") == 1 && count_of ("pred.settled") == 1);
	TEST_MSG ("%s", fake_log);

	c = check_at (2100, 8);
	CL_PredWatchCheck (&w, &c);
	TEST_CHECK (count_of ("pred.miss") == 2 && strstr (fake_log, "episode=3 skipped=1\n") != NULL);
	TEST_MSG ("%s", fake_log);
}

static void test_reset (void)
{
	predwatch_t	w;
	predcheck_t	c = check_at (1000, PRED_TELEPORT + 8);

	watch_reset (&w);
	c.pm_flags = PMF_TIME_TELEPORT;
	CL_PredWatchCheck (&w, &c);
	TEST_CHECK (strstr (fake_log, "pred.reset srv_frame=40 ack=100 predicted=19,0,24 server=100,0,24 len=81 teleport=1 "
		"type=0 mode=0 skipped=0\n") == fake_log);
	TEST_MSG ("%s", fake_log);
	TEST_CHECK (!w.missing && w.episode == 0);

	c = check_at (1500, -(PRED_TELEPORT + 1));
	CL_PredWatchCheck (&w, &c);
	TEST_CHECK (count_of ("pred.reset") == 1);
	c = check_at (2000, -(PRED_TELEPORT + 1));
	CL_PredWatchCheck (&w, &c);
	TEST_CHECK (count_of ("pred.reset") == 2 && strstr (fake_log, "teleport=0 type=0 mode=0 skipped=1\n") != NULL);
	TEST_MSG ("%s", fake_log);

	c = check_at (2100, PRED_TELEPORT);		// at the limit: a miss
	CL_PredWatchCheck (&w, &c);
	TEST_CHECK (count_of ("pred.miss") == 1);
}

static void test_reset_unpredicted (void)
{
	predwatch_t	w;
	predcheck_t	c = check_at (1000, PRED_TELEPORT + 8);

	watch_reset (&w);
	VectorClear (c.predicted);
	CL_PredWatchCheck (&w, &c);
	TEST_CHECK (fake_log[0] == 0);
	TEST_MSG ("%s", fake_log);
}

// ---- stuck ----

static void test_stuck_solid (void)
{
	predwatch_t	w;
	predstep_t	s = step_at (1000, 90, true);

	watch_reset (&w);
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (fake_log[0] == 0);
	s = step_at (1010, 100, true);
	s.mode = 2;
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (strstr (fake_log, "move.stuck side=client srv_frame=40 ack=101 why=solid episode=1 skipped=0 at=100,0,24 "
		"box=-16,-16,-24>16,16,48 vel=300,0,0 type=0 mode=2 ground=1 contents=0x1 ent=7 server_at=100,0,24\n")
		== fake_log);
	TEST_MSG ("%s", fake_log);
	s = step_at (1020, 101, true);
	CL_PredWatchStep (&w, &s);
	s = step_at (1030, 101, false);
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (count_of ("move.stuck") == 1 && count_of ("move.free") == 0 && w.stuck_steps == 3);

	s = step_at (1060, 99.5f, true);
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (strstr (fake_log, "move.free side=client srv_frame=42 episode=1 steps=3 span_ms=50 stuck_at=100,0,24 "
		"free_at=99.5,0,24\n") != NULL);
	TEST_MSG ("%s", fake_log);
	TEST_CHECK (w.stuck == NULL);
}

static void test_stuck_blocked (void)
{
	predwatch_t	w;
	predstep_t	s;
	int			t;

	watch_reset (&w);
	for (t = 1000; t < 1500; t += 25)		// asking to move, going nowhere: 475 ms
	{
		s = step_at (t, 50, true);
		CL_PredWatchStep (&w, &s);
	}
	TEST_CHECK (fake_log[0] == 0);
	s = step_at (1500, 50, true);			// 500 ms
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (strstr (fake_log, "move.stuck side=client srv_frame=60 ack=150 why=blocked episode=1 ") == fake_log);
	TEST_CHECK (strstr (fake_log, " contents=0x0 ent=-1 ") != NULL);
	TEST_MSG ("%s", fake_log);

	s = step_at (1600, 50, false);			// no longer asking, still there: not free
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (count_of ("move.free") == 0 && w.stuck != NULL);
	s = step_at (1625, 51, true);			// it moves
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (strstr (fake_log, "move.free side=client srv_frame=65 episode=1 steps=2 span_ms=125 stuck_at=50,0,24 "
		"free_at=51,0,24\n") != NULL);
	TEST_MSG ("%s", fake_log);
}

static void test_blocked_gap (void)
{
	predwatch_t	w;
	predstep_t	s;

	watch_reset (&w);
	s = step_at (1000, 50, true);
	CL_PredWatchStep (&w, &s);
	s = step_at (3000, 50, true);			// two seconds later (a hitch, a pause): one command's time
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (fake_log[0] == 0 && w.still_msec == STEP_MSEC && w.stuck == NULL);
	TEST_MSG ("%s", fake_log);
}

static void test_not_watched (void)
{
	predwatch_t	w;
	predstep_t	s;
	int			t;

	watch_reset (&w);
	for (t = 1000; t <= 2000; t += 25)		// the dead do not ask to move
	{
		s = step_at (t, 50, true);
		s.pm_type = PM_DEAD;
		CL_PredWatchStep (&w, &s);
	}
	TEST_CHECK (fake_log[0] == 0 && w.still_msec == 0);

	s = step_at (2100, 100, true);
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (count_of ("move.stuck") == 1);
	s = step_at (2110, 100, true);			// the spectator in the same solid: the episode ends
	s.pm_type = PM_SPECTATOR;
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (count_of ("move.free") == 1 && w.stuck == NULL);
	s = step_at (2120, 100, true);
	s.pm_type = PM_FREEZE;
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (count_of ("move.stuck") == 1);
	TEST_MSG ("%s", fake_log);
}

static void test_stuck_limit (void)
{
	predwatch_t	w;
	predstep_t	s;
	int			t;

	watch_reset (&w);
	for (t = 1000; t < 2000; t += 100)		// in and out of the solid: five episodes in a second, one logged
	{
		s = step_at (t, t % 200 ? 90 : 100, true);
		CL_PredWatchStep (&w, &s);
	}
	TEST_CHECK (w.stuck_episode == 5);
	TEST_CHECK (count_of ("move.stuck") == 1 && count_of ("move.free") == 1);
	s = step_at (2000, 100, true);
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (count_of ("move.stuck") == 2 && strstr (fake_log, "why=solid episode=6 skipped=4 ") != NULL);
	TEST_MSG ("%s", fake_log);
}

// ---- telemetry ----

static void test_tele (void)
{
	movecode_local_t	local;
	predwatch_t			w;
	predstep_t			s = step_at (1000, 10, false);

	memset (&local, 0, sizeof(local));
	local.floats = 2;
	local.ints = 1;
	local.words[0] = 0x3FC00000;		// 1.5
	local.words[1] = 0x7FC00000;		// NaN
	local.words[2] = -7;
	s.local = &local;
	s.seq = 123;
	s.pending = true;
	watch_reset (&w);
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (count_of ("move.tele") == 0);
	kplog_max[LA_MOVE] = LL_TRACE;
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (!strcmp (fake_log, "move.tele side=client srv_frame=40 seq=123 pending=1 tele=1.5,-,-7\n"));
	TEST_MSG ("%s", fake_log);
	s.pending = false;
	s.seq = 124;
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (strstr (fake_log, "move.tele side=client srv_frame=40 seq=124 pending=0 tele=1.5,-,-7\n") != NULL);
	s.local = NULL;
	CL_PredWatchStep (&w, &s);
	TEST_CHECK (count_of ("move.tele") == 2);
}

TEST_LIST = {
	{ "clear", test_clear },
	{ "exact", test_exact },
	{ "miss_episode", test_miss_episode },
	{ "settle_on_late_miss", test_settle_on_late_miss },
	{ "miss_limit", test_miss_limit },
	{ "reset", test_reset },
	{ "reset_unpredicted", test_reset_unpredicted },
	{ "stuck_solid", test_stuck_solid },
	{ "stuck_blocked", test_stuck_blocked },
	{ "blocked_gap", test_blocked_gap },
	{ "not_watched", test_not_watched },
	{ "stuck_limit", test_stuck_limit },
	{ "tele", test_tele },
	{ NULL, NULL }
};
