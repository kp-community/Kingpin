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
// unit tests of the server's movement watch (qcommon/movewatch.c) and the log's rate limit (KPLog_Limit, kplog.h), with
// the fake log
//
// Partitions (what, partition, case):
//
//   KPLog_Limit       a zeroed limit: the first one is logged, skipped 0                       limit_first
//                     within msec of the last logged: not logged, counted; at msec: logged     limit_window
//                     with the count, which is then cleared
//                     a clock that wraps past INT_MAX: still one per msec                      limit_wrap
//   Movewatch_Keys    a KPNP client: slot, client, conn, lev, sv_frame and nothing else        keys_conn
//                     a protocol 32 client (conn 0): no conn key                               keys_no_conn
//                     a buffer too small: cut, terminated                                      keys_cut
//   move.stuck        the end test's entity, the module's last and stop traces' in detail      stuck_describe
//                     after their numbers; the world by name; not in use, a solid with no name
//                     no describe: numbers only                                                stuck_numbers
//                     an entity that is not the game's (number -2): its number only            stuck_foreign
//                     three entities in detail with the longest model names: nothing cut       stuck_budget
//                     longer than the log's line: cut at a field, cut=1 last, nothing over     stuck_cut
//                     an episode a step: one logged a second, the next says how many were not  stuck_rate
//   move.set          a start further than MOVEWATCH_SET_UNITS from the last end: the event    set
//                     and its trail; at MOVEWATCH_SET_UNITS: none; a level's first step: none;
//                     a second one within MOVEWATCH_LOG_MSEC: counted in the next one's skipped
//   move.crash        a drop of MOVEWATCH_CRASH_DROP with the module's stop: the event, the    crash
//                     stop's normal and entity, its trail; one unit less, or no stop: none;
//                     a wall (wall_collision) with no trace: normal=- stop_ent=-1; skipped
//   move.sample       the first step, then once every MOVEWATCH_SAMPLE_MSEC of command time    sample
//   move.trail        oldest first, a frame without a step empty, deltas after the first,      trail
//                     rounded to whole units, the frame's last step kept, leading gaps left out
//                     the window: MOVEWATCH_TRAIL_MSEC of frames, older entries left out       trail_window
//                     128 entries of the largest coordinates: the oldest left out (cut=1), the  trail_cut
//                     first kept absolute, nothing over
//   the debug level   off: no move.set, move.crash, move.sample, move.trail; no trail kept     debug_off
//   Movewatch_Words   none: "-"; floats %g, not finite as -, integers %d                        words
//                     64 words of the longest form: whole, within MOVEWATCH_WORDS               words_longest
//                     a buffer too small: whole words only, terminated, nothing past it        words_cut
//   telemetry         move.sample: tele= last with local words, none without                   tele
//                     move.tele: each step with local words at the trace level; none at the
//                     debug level or without words
#include <limits.h>
#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/movewatch.h"

#define LONG_MODEL	"models/props/a_very_long_model_name_that_fills_the_qpath_xy.md2"	// MAX_QPATH - 1 characters

static int					ents[4];		// the fake entities: 0 the world, 1 a crate, 2 a player not in use, 3 a long name
static qboolean				solid;			// World's tests start in a solid (ents[1])
static const char			*model = "models/props/crate.mdx";	// entity 1's
static float				wide_value;		// nonzero: every vector Describe gives holds it
static const char			*surface_name;	// World's surface's name in a solid; NULL: none
static csurface_t			surface;
static movewatch_t			record;
static pmwide_t				wide;
static pmstep_t				step;
static pmove_t				pm;
static movecode_traces_t	traces;
static const movecode_local_t	*step_local;	// the local words Step gives each step; NULL: none

// a player of slot 2 in level 3, server frame 7; conn its KPNP connection (0: protocol 32)
static movewho_t Who (unsigned conn)
{
	movewho_t	who;

	memset (&who, 0, sizeof(who));
	who.slot = 2;
	who.name = "racer";
	who.conn = conn;
	who.map = "track";
	who.lev = 3;
	who.frame = 7;
	who.frame_msec = 25;
	return who;
}

static struct edict_s *Ent (int number)
{
	return (struct edict_s *)&ents[number];
}

static int Entity (struct edict_s *ent)
{
	return ent ? (int)((int *)ent - ents) : -1;
}

static void Describe (struct edict_s *ent, movewatch_ent_t *out)
{
	int		n = Entity (ent);

	out->number = n;
	out->inuse = n != 2;
	snprintf (out->model, sizeof(out->model), "%s", n == 1 ? model : n == 2 ? "*3" : LONG_MODEL);
	out->solid = n == 2 ? 7 : 2;		// SOLID_BBOX
	VectorSet (out->origin, 1, 2, 3);
	VectorSet (out->absmin, 0, 1, 2);
	VectorSet (out->absmax, 2, 3, 4);
	out->owner = n == 3 ? 1 : -1;
	out->svflags = 0x20;
	out->clipmask = 1;
	if (wide_value)
	{
		VectorSet (out->origin, wide_value, wide_value, wide_value);
		VectorCopy (out->origin, out->absmin);
		VectorCopy (out->origin, out->absmax);
		out->owner = -2;
		out->svflags = out->clipmask = -1;
	}
	out->player = n == 2 ? 0 : -1;
}

// a world that is open, or with solid a solid everywhere (entity 1's)
static trace_t World (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	trace_t	t;

	memset (&t, 0, sizeof(t));
	t.fraction = 1;
	VectorCopy (end, t.endpos);
	if (solid)
	{
		t.startsolid = t.allsolid = true;
		t.contents = CONTENTS_SOLID;
		t.ent = Ent (1);
		if (surface_name)
		{
			snprintf (surface.name, sizeof(surface.name), "%s", surface_name);
			t.surface = &surface;
		}
	}
	return t;
}

// the log on to level, a player in slot 2 of level 3 (Who), with a record of zeros and a wide step
static movewho_t Start (int level)
{
	movewho_t	who = Who (0xc0ffee);

	Fake_Reset ();
	kplog_max[LA_MOVE] = (unsigned char)level;
	memset (&record, 0, sizeof(record));
	memset (&wide, 0, sizeof(wide));
	memset (&step, 0, sizeof(step));
	memset (&pm, 0, sizeof(pm));
	memset (&traces, 0, sizeof(traces));
	step.wide = &wide;
	pm.s.pm_type = PM_NORMAL;
	pm.cmd.msec = 50;
	VectorSet (pm.mins, -16, -16, -24);
	VectorSet (pm.maxs, 16, 16, 32);
	pm.trace = World;
	solid = false;
	model = "models/props/crate.mdx";
	wide_value = 0;
	surface_name = NULL;
	step_local = NULL;
	who.record = &record;
	who.entity = Entity;
	who.trace = World;
	who.describe = Describe;
	return who;
}

// one step of the player in server frame frame from from to to (units), its velocity becoming vel; ran: which step,
// with traces for the module's
static void Step (movewho_t *who, int frame, const vec3_t from, const vec3_t to, const vec3_t vel, movewatch_ran_t ran)
{
	movewatch_step_t	s;
	int					i;

	who->frame = frame;
	for (i = 0; i < 3; i++)
		wide.origin[i] = (int)(from[i] * 8);
	Movewatch_Before (&s, &pm, &step, NULL);
	for (i = 0; i < 3; i++)
	{
		wide.origin[i] = (int)(to[i] * 8);
		wide.velocity[i] = (int)(vel[i] * 8);
	}
	s.ran = ran;
	s.traces = ran == MOVEWATCH_PMOVE ? NULL : &traces;
	s.local = step_local;
	Movewatch_After (who, &s);
}

// a step that stays at p with the velocity it has
static void Stay (movewho_t *who, int frame, const vec3_t p)
{
	vec3_t	vel;
	int		i;

	for (i = 0; i < 3; i++)
		vel[i] = wide.velocity[i] / 8.0f;
	Step (who, frame, p, p, vel, MOVEWATCH_PMOVE);
}

// the lines of event in the log
static int Events (const char *event)
{
	const char	*p;
	char		start[64];
	int			n = 0;

	snprintf (start, sizeof(start), "%s slot=", event);
	for (p = fake_log; (p = strstr (p, start)) != NULL; p++)
		n++;
	return n;
}

// the last line of event in the log, without its newline, in line; "" for none
static const char *Line (const char *event, char *line, size_t size)
{
	const char	*p, *last = NULL;
	char		start[64];
	size_t		n;

	snprintf (start, sizeof(start), "%s slot=", event);
	for (p = fake_log; (p = strstr (p, start)) != NULL; p++)
		last = p;
	line[0] = 0;
	if (!last)
		return line;
	n = strcspn (last, "\n");
	if (n >= size)
		n = size - 1;
	memcpy (line, last, n);
	line[n] = 0;
	return line;
}

static void test_limit_first (void)
{
	kplimit_t	l;
	int			skipped = -1;

	Fake_Reset ();
	memset (&l, 0, sizeof(l));
	TEST_CHECK (KPLog_Limit (&l, 0, 1000, &skipped) && skipped == 0);
	memset (&l, 0, sizeof(l));
	skipped = -1;
	TEST_CHECK (KPLog_Limit (&l, 123456, 1000, &skipped) && skipped == 0);
}

static void test_limit_window (void)
{
	kplimit_t	l;
	int			skipped = -1, i;

	Fake_Reset ();
	memset (&l, 0, sizeof(l));
	TEST_CHECK (KPLog_Limit (&l, 5000, 1000, &skipped));
	for (i = 0; i < 3; i++)
		TEST_CHECK (!KPLog_Limit (&l, 5000 + 300 * i, 1000, &skipped));
	TEST_CHECK (!KPLog_Limit (&l, 5999, 1000, &skipped));
	TEST_CHECK (KPLog_Limit (&l, 6000, 1000, &skipped) && skipped == 4);
	TEST_CHECK (!KPLog_Limit (&l, 6500, 1000, &skipped));
	TEST_CHECK (KPLog_Limit (&l, 9000, 1000, &skipped) && skipped == 1);
	TEST_CHECK (KPLog_Limit (&l, 10000, 1000, &skipped) && skipped == 0);
}

static void test_limit_wrap (void)
{
	kplimit_t	l;
	int			skipped = -1;

	Fake_Reset ();
	memset (&l, 0, sizeof(l));
	TEST_CHECK (KPLog_Limit (&l, INT_MAX - 100, 250, &skipped));
	TEST_CHECK (!KPLog_Limit (&l, INT_MAX, 250, &skipped));
	TEST_CHECK (!KPLog_Limit (&l, INT_MIN + 100, 250, &skipped));
	TEST_CHECK (KPLog_Limit (&l, INT_MIN + 149, 250, &skipped) && skipped == 2);
}

static void test_keys_conn (void)
{
	movewho_t	who = Who (0xc0ffee);
	char		buf[MOVEWATCH_KEYS];

	Fake_Reset ();
	TEST_CHECK (Movewatch_Keys (&who, buf, sizeof(buf)) == buf);
	TEST_CHECK (!strcmp (buf, "slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=7"));
	TEST_MSG ("%s", buf);
}

static void test_keys_no_conn (void)
{
	movewho_t	who = Who (0);
	char		buf[MOVEWATCH_KEYS];

	Fake_Reset ();
	Movewatch_Keys (&who, buf, sizeof(buf));
	TEST_CHECK (!strcmp (buf, "slot=2 client=\"racer\" lev=3 sv_frame=7"));
	TEST_MSG ("%s", buf);
}

static void test_keys_cut (void)
{
	movewho_t	who = Who (0xc0ffee);
	char		buf[12];

	Fake_Reset ();
	Movewatch_Keys (&who, buf, sizeof(buf));
	TEST_CHECK (!strcmp (buf, "slot=2 clie"));
	TEST_MSG ("%s", buf);
}

// the module's step ends inside entity 1: move.stuck describes it after still_ms=, the last trace's world by name and the
// stop trace's player (not in use, a solid with no name) after their numbers, and move.trail follows it
static void test_stuck_describe (void)
{
	movewho_t	who = Start (LL_DEBUG);
	vec3_t		p = { 10, 20, 30 }, zero = { 0, 0, 0 };
	char		line[4096];

	traces.traces = 2;
	traces.stopped = true;
	traces.last.ent = Ent (0);
	traces.stop.ent = Ent (2);
	solid = true;
	Step (&who, 7, p, p, zero, MOVEWATCH_MODULE);
	Line ("move.stuck", line, sizeof(line));
	TEST_CHECK (strstr (line, "move.stuck slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=7 map=\"track\" "
		"episode=1 why=solid ") == line);
	TEST_CHECK (strstr (line, " ent=1 still_ms=0 ent_model=\"models/props/crate.mdx\" ent_solid=bbox ent_origin=1,2,3 "
		"ent_box=0,1,2>2,3,4 ent_owner=-1 ent_svflags=0x20 ent_clipmask=0x1 ent_player=-1 traces=2 ") != NULL);
	TEST_CHECK (strstr (line, " last_ent=0 last_ent_model=world stop_from=") != NULL);
	TEST_CHECK (strstr (line, " stop_ent=2 stop_ent_model=\"*3\" stop_ent_solid=7 stop_ent_origin=1,2,3 "
		"stop_ent_box=0,1,2>2,3,4 stop_ent_owner=-1 stop_ent_svflags=0x20 stop_ent_clipmask=0x1 stop_ent_player=0 "
		"stop_ent_inuse=0 values=") != NULL);
	TEST_CHECK (strstr (line, " ent_inuse") == NULL && strstr (line, " last_ent_inuse") == NULL);
	TEST_MSG ("%s", line);
	TEST_CHECK (strstr (fake_log, "\nmove.trail slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=7 why=stuck ") != NULL);
	TEST_MSG ("%s", fake_log);
}

// with no describe, the entities are numbers only
static void test_stuck_numbers (void)
{
	movewho_t	who = Start (LL_INFO);
	vec3_t		p = { 10, 20, 30 }, zero = { 0, 0, 0 };
	char		line[4096];

	who.describe = NULL;
	traces.traces = 1;
	traces.stopped = true;
	traces.last.ent = Ent (0);
	traces.stop.ent = Ent (2);
	solid = true;
	Step (&who, 7, p, p, zero, MOVEWATCH_MODULE);
	Line ("move.stuck", line, sizeof(line));
	TEST_CHECK (strstr (line, " ent=1 still_ms=0 traces=1 ") && strstr (line, " last_ent=0 stop_from=")
		&& strstr (line, " stop_ent=2 values="));
	TEST_CHECK (strstr (line, "_model=") == NULL && Events ("move.trail") == 0);
	TEST_MSG ("%s", line);
}

// an entity's number as a server that finds ent outside its entities gives it (-2), the others' as Entity
static int Foreign (struct edict_s *ent)
{
	return ent == Ent (3) ? -2 : Entity (ent);
}

// an entity that is not the game's is not described: its number only
static void test_stuck_foreign (void)
{
	movewho_t	who = Start (LL_INFO);
	vec3_t		p = { 10, 20, 30 }, zero = { 0, 0, 0 };
	char		line[4096];

	who.entity = Foreign;
	traces.traces = 1;
	traces.last.ent = Ent (3);
	solid = true;
	Step (&who, 7, p, p, zero, MOVEWATCH_MODULE);
	Line ("move.stuck", line, sizeof(line));
	TEST_CHECK (strstr (line, " last_ent=-2 ") != NULL && strstr (line, " last_ent_model") == NULL);
	TEST_CHECK (strstr (line, " ent=1 still_ms=0 ent_model=") != NULL);
	TEST_MSG ("%s", line);
}

// the widest move.stuck on the map map: the longest names, every number at its widest, the module's values and words all
// declared, three entities in detail; its line in line
static void Widest (const char *map, char *line, size_t size)
{
	movewho_t			who = Start (LL_INFO);
	movewatch_step_t	s;
	movecode_trace_t	*tr[2] = { &traces.last, &traces.stop };
	pmstate_t			state;
	int					i, j;

	TEST_ASSERT (strlen (LONG_MODEL) == MAX_QPATH - 1);
	who.name = "a player's name of thirty-one c";
	who.map = map;
	who.slot = INT_MIN;
	who.lev = who.frame = INT_MIN;
	model = LONG_MODEL;
	wide_value = -123456789.0f;
	surface_name = "a_surface_name_";
	solid = true;
	for (i = 0; i < 2; i++)
	{
		VectorSet (tr[i]->start, wide_value, wide_value, wide_value);
		VectorCopy (tr[i]->start, tr[i]->end);
		VectorCopy (tr[i]->start, tr[i]->mins);
		VectorCopy (tr[i]->start, tr[i]->maxs);
		VectorCopy (tr[i]->start, tr[i]->endpos);
		VectorSet (tr[i]->normal, -0.123456f, -0.123456f, -0.123456f);
		tr[i]->fraction = 0.123456f;
		tr[i]->contents = -1;
	}
	traces.last.ent = Ent (3);
	traces.stop.ent = Ent (1);
	traces.traces = traces.startsolid = traces.allsolid = INT_MIN;
	traces.stopped = true;
	state.mode = INT_MIN;
	for (i = 0; i < PM_STATE_WORDS; i++)
		state.words[i] = -1;
	for (i = 0; i < PM_NUM_VALUES; i++)
		step.values[i] = INT_MIN;
	VectorSet (pm.mins, wide_value, wide_value, wide_value);
	VectorCopy (pm.mins, pm.maxs);
	pm.s.pm_type = PM_NORMAL;
	pm.s.pm_flags = pm.s.pm_time = 255;
	pm.cmd.msec = pm.cmd.buttons = 255;
	pm.cmd.forwardmove = pm.cmd.sidemove = pm.cmd.upmove = -32768;
	for (i = 0; i < 3; i++)
	{
		pm.cmd.angles[i] = -32767;
		wide.origin[i] = wide.velocity[i] = INT_MIN + 1;
	}
	pm.waterlevel = INT_MIN;
	Movewatch_Before (&s, &pm, &step, &state);
	s.ran = MOVEWATCH_HELD;
	s.traces = &traces;
	s.values = PM_NUM_VALUES;
	s.words = PM_STATE_WORDS;
	for (j = 0; j < 3; j++)
		wide.velocity[j] = INT_MAX;
	Movewatch_After (&who, &s);
	Line ("move.stuck", line, size);
}

// the widest move.stuck with a name of thirty-one characters fits in its line and ends with its last key
static void test_stuck_budget (void)
{
	char	line[4096];

	Widest (LONG_MODEL, line, sizeof(line));
	TEST_CHECK (strstr (line, " ent_model=\"" LONG_MODEL "\" ") && strstr (line, " last_ent_model=\"" LONG_MODEL "\" ")
		&& strstr (line, " stop_ent_model=\"" LONG_MODEL "\" "));
	TEST_CHECK (strlen (line) < 3583 && !strcmp (line + strlen (line) - 18, ",ffffffff,ffffffff"));
	TEST_MSG ("%d: %s", (int)strlen (line), line + strlen (line) - 200);
}

// a move.stuck longer than its line (a map name of 500 characters, as the log writes a long name whose every character it
// escapes): cut at a field, which ends with cut=1, within the line
static void test_stuck_cut (void)
{
	char	map[501], line[4096];

	memset (map, 'm', sizeof(map) - 1);
	map[sizeof(map) - 1] = 0;
	Widest (map, line, sizeof(line));
	TEST_CHECK (strlen (line) < strlen ("move.stuck ") + 3584 && !strcmp (line + strlen (line) - 6, " cut=1"));
	TEST_MSG ("%d: %s", (int)strlen (line), line + strlen (line) - 200);
}

// in and out of a solid at every step: one episode logged a second of command time, the next says how many were not
static void test_stuck_rate (void)
{
	movewho_t	who = Start (LL_INFO);
	vec3_t		p = { 0, 0, 0 };
	int			i;

	for (i = 1; i <= 22; i++)
	{
		solid = i & 1;
		Stay (&who, i, p);
	}
	TEST_CHECK (Events ("move.stuck") == 2 && Events ("move.free") == 2 && record.total.episodes == 11);
	TEST_CHECK (strstr (fake_log, " episode=11 why=solid skipped=9 ") != NULL);
	TEST_MSG ("%s", fake_log);
}

// move.set: a start more than MOVEWATCH_SET_UNITS from the last step's end, with its trail; not at MOVEWATCH_SET_UNITS,
// nor at a level's first step; one a second, the next with the count of those not logged
static void test_set (void)
{
	movewho_t	who = Start (LL_DEBUG);
	vec3_t		a = { 0, 0, 0 }, b = { 0, 0, MOVEWATCH_SET_UNITS }, c = { 0, 300, 464 }, away = { 4000, 0, 0 };
	char		line[1024];

	Stay (&who, 1, a);
	Stay (&who, 2, b);
	TEST_CHECK (Events ("move.set") == 0);
	Stay (&who, 5, c);
	TEST_CHECK (Events ("move.set") == 1 && Events ("move.trail") == 1);
	Line ("move.set", line, sizeof(line));
	TEST_CHECK (!strcmp (line, "move.set slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=5 from=0,0,64 to=0,300,464 "
		"dist=500 frames=3 type=0 mode=- skipped=0"));
	TEST_MSG ("%s", line);
	TEST_CHECK (strstr (fake_log, "\nmove.trail slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=5 why=set ") != NULL);

	Stay (&who, 6, away);
	Stay (&who, 7, a);
	TEST_CHECK (Events ("move.set") == 1);
	Movewatch_Level (&record);
	Stay (&who, 1, away);
	TEST_CHECK (Events ("move.set") == 1);
	while (record.clock < 1000)
		Stay (&who, 2, away);
	Stay (&who, 3, a);
	TEST_CHECK (Events ("move.set") == 2 && strstr (Line ("move.set", line, sizeof(line)), " skipped=0") != NULL);
	Movewatch_Level (&record);
	Stay (&who, 1, a);
	Stay (&who, 2, away);
	Stay (&who, 3, a);
	TEST_CHECK (Events ("move.set") == 3);
	while (record.clock < 1050)
		Stay (&who, 4, a);
	Stay (&who, 5, away);
	TEST_CHECK (Events ("move.set") == 4 && strstr (Line ("move.set", line, sizeof(line)), " skipped=1") != NULL);
	TEST_MSG ("%s", fake_log);
}

// move.crash: a drop of MOVEWATCH_CRASH_DROP of horizontal speed with the module's stop, with its trail; one unit less, or
// no stop, gives none; a wall with no trace gives normal=- stop_ent=-1; one a second, with skipped
static void test_crash (void)
{
	movewho_t	who = Start (LL_DEBUG);
	vec3_t		p = { 0, 0, 0 }, fast = { 400, 0, 0 }, slow = { 0, 0, -10 }, almost = { 101, 0, 0 }, zero = { 0, 0, 0 };
	char		line[2048];

	Step (&who, 1, p, p, fast, MOVEWATCH_MODULE);
	traces.stopped = true;
	traces.stop.ent = Ent (1);
	VectorSet (traces.stop.normal, -1, 0, 0);
	Step (&who, 2, p, p, almost, MOVEWATCH_MODULE);
	TEST_CHECK (Events ("move.crash") == 0);
	Step (&who, 3, p, p, fast, MOVEWATCH_MODULE);
	traces.stopped = false;
	Step (&who, 4, p, p, slow, MOVEWATCH_MODULE);
	TEST_CHECK (Events ("move.crash") == 0);
	Step (&who, 5, p, p, fast, MOVEWATCH_MODULE);
	traces.stopped = true;
	Step (&who, 6, p, p, slow, MOVEWATCH_MODULE);
	TEST_CHECK (Events ("move.crash") == 1 && Events ("move.trail") == 1);
	Line ("move.crash", line, sizeof(line));
	TEST_CHECK (!strcmp (line, "move.crash slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=6 speed=400>10 "
		"hspeed=400>0 normal=-1,0,0 pos=0,0,0 type=0 mode=- step=module stop_ent=1 stop_ent_model=\"models/props/crate.mdx\" "
		"stop_ent_solid=bbox stop_ent_origin=1,2,3 stop_ent_box=0,1,2>2,3,4 stop_ent_owner=-1 stop_ent_svflags=0x20 "
		"stop_ent_clipmask=0x1 stop_ent_player=-1 skipped=0"));
	TEST_MSG ("%s", line);
	TEST_CHECK (strstr (fake_log, "\nmove.trail slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=6 why=crash ") != NULL);

	Step (&who, 7, p, p, fast, MOVEWATCH_PMOVE);
	pm.wall_collision = 1;
	Step (&who, 8, p, p, zero, MOVEWATCH_PMOVE);
	TEST_CHECK (Events ("move.crash") == 1);
	while (record.clock < 1250)
		Step (&who, 9, p, p, fast, MOVEWATCH_PMOVE);
	Step (&who, 10, p, p, zero, MOVEWATCH_PMOVE);
	TEST_CHECK (Events ("move.crash") == 2);
	Line ("move.crash", line, sizeof(line));
	TEST_CHECK (strstr (line, " speed=400>0 hspeed=400>0 normal=- pos=0,0,0 type=0 mode=- step=pmove stop_ent=-1 "
		"skipped=1") != NULL && strstr (line, "_model") == NULL);
	TEST_MSG ("%s", line);
}

// move.sample at the first step and once every MOVEWATCH_SAMPLE_MSEC of command time after it
static void test_sample (void)
{
	movewho_t	who = Start (LL_DEBUG);
	vec3_t		p = { 1, 2, 3 };
	char		line[1024];
	int			i;

	pm.cmd.forwardmove = 0;
	pm.cmd.sidemove = -100;
	pm.cmd.buttons = 1;
	pm.cmd.angles[YAW] = ANGLE2SHORT (90.0f);
	wide.velocity[0] = 3 * 8;
	wide.velocity[1] = 4 * 8;
	Stay (&who, 1, p);
	TEST_CHECK (Events ("move.sample") == 1);
	Line ("move.sample", line, sizeof(line));
	TEST_CHECK (!strcmp (line, "move.sample slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=1 pos=1,2,3 vel=3,4,0 "
		"speed=5 type=0 mode=- ground=0 ground_ent=-1 pm_flags=0 waterlevel=0 msec=50 fwd=0 side=-100 up=0 buttons=1 "
		"angles=0,90,0 values=- words=-"));
	TEST_MSG ("%s", line);
	for (i = 2; i <= 41; i++)
		Stay (&who, i, p);
	TEST_CHECK (record.clock == 2050 && Events ("move.sample") == 3);
	TEST_CHECK (strstr (fake_log, " sv_frame=21 pos=") && strstr (fake_log, " sv_frame=41 pos="));
}

// move.trail: oldest first, from the first frame stepped in; a frame with no step empty; whole units, deltas after the
// first; the frame's last step kept
static void test_trail (void)
{
	movewho_t	who = Start (LL_DEBUG);
	vec3_t		a = { 1.5f, 2, -1.5f }, b = { 4, 2.25f, -1.5f }, c = { 4, 10, 3 }, d = { 9, 9, 9 };
	vec3_t		vel = { 30, 40, 0 }, zero = { 0, 0, 0 };
	char		line[1024];

	Step (&who, 10, a, a, vel, MOVEWATCH_PMOVE);
	Step (&who, 11, a, b, zero, MOVEWATCH_PMOVE);
	Step (&who, 13, b, d, zero, MOVEWATCH_PMOVE);
	solid = true;
	Step (&who, 13, d, c, zero, MOVEWATCH_PMOVE);
	Line ("move.trail", line, sizeof(line));
	TEST_CHECK (!strcmp (line, "move.trail slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=13 why=stuck first_frame=10 "
		"entries=4 span_ms=100 frame_ms=25 cut=0 trail=2,2,-1,50,0,0,0,-,0;2,0,0,0,0,0,0,-,0;;0,8,4,0,0,0,0,-,0"));
	TEST_MSG ("%s", line);
}

// move.trail at a mark (Movewatch_Trail): the entries carry the command's heading, keys and buttons, and the trail
// reaches the mark's frame
static void test_trail_mark (void)
{
	movewho_t	who = Start (LL_DEBUG);
	vec3_t		a = { 0, 0, 0 }, b = { 10, 0, 0 }, vel = { 100, 0, 0 };
	char		line[1024];

	pm.cmd.angles[YAW] = 16384;
	pm.cmd.forwardmove = 200;
	pm.cmd.sidemove = -200;
	pm.cmd.buttons = 3;
	Step (&who, 10, a, b, vel, MOVEWATCH_PMOVE);
	pm.cmd.angles[YAW] = -16384;
	pm.cmd.forwardmove = -200;
	pm.cmd.sidemove = 200;
	pm.cmd.upmove = 200;
	pm.cmd.buttons = 0;
	Step (&who, 11, b, b, vel, MOVEWATCH_PMOVE);
	who.frame = 12;
	TEST_CHECK (Events ("move.trail") == 0);
	Movewatch_Trail (&who, "mark");
	TEST_CHECK (Events ("move.trail") == 1);
	Line ("move.trail", line, sizeof(line));
	TEST_CHECK (!strcmp (line, "move.trail slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=12 why=mark first_frame=10 "
		"entries=3 span_ms=75 frame_ms=25 cut=0 trail=10,0,0,100,0,0,90,FL,3;0,0,0,100,0,0,-90,BRU,0;"));
	TEST_MSG ("%s", line);
}

// the window: MOVEWATCH_TRAIL_MSEC of server frames, the older ones left out
static void test_trail_window (void)
{
	movewho_t	who = Start (LL_DEBUG);
	vec3_t		p;
	char		line[1024];
	int			i;

	who.frame_msec = 1000;
	for (i = 1; i <= 10; i++)
	{
		VectorSet (p, (float)i, 0, 0);
		solid = i == 10;
		Stay (&who, i, p);
	}
	Line ("move.trail", line, sizeof(line));
	TEST_CHECK (strstr (line, " sv_frame=10 why=stuck first_frame=8 entries=3 span_ms=3000 frame_ms=1000 cut=0 "
		"trail=8,0,0,0,0,0,0,-,0;1,0,0,0,0,0,0,-,0;1,0,0,0,0,0,0,-,0") != NULL);
	TEST_MSG ("%s", line);
}

// MOVEWATCH_TRAIL entries of the largest coordinates and speeds a wide step holds: the oldest are left out (cut=1), the
// first kept is absolute, the line stays within the log's
static void test_trail_cut (void)
{
	movewho_t	who = Start (LL_DEBUG);
	movewatch_step_t	s;
	char		line[4096];
	const char	*trail;
	int			i, j, first = 0, entries = 0;

	who.frame_msec = 1;
	pm.cmd.msec = 1;
	for (i = 1; i <= MOVEWATCH_TRAIL; i++)
	{
		if (i == MOVEWATCH_TRAIL)
		{
			fake_log[0] = 0;
			solid = true;
		}
		who.frame = i;
		Movewatch_Before (&s, &pm, &step, NULL);
		for (j = 0; j < 3; j++)
		{
			wide.origin[j] = i & 1 ? INT_MAX : INT_MIN;
			wide.velocity[j] = INT_MIN;
		}
		Movewatch_After (&who, &s);
	}
	Line ("move.trail", line, sizeof(line));
	trail = strstr (line, " trail=");
	TEST_CHECK (sscanf (strstr (line, " first_frame="), " first_frame=%d entries=%d", &first, &entries) == 2);
	TEST_CHECK (first > 1 && first + entries - 1 == MOVEWATCH_TRAIL);
	TEST_CHECK (strstr (line, first & 1 ? " cut=1 trail=268435456,268435456,268435456,"
		: " cut=1 trail=-268435456,-268435456,-268435456,") != NULL);
	TEST_CHECK (trail && strlen (line) < 3584 && line[strlen (line) - 1] == '0' && line[strlen (line) - 2] == ',');
	TEST_CHECK (strstr (line, ";-536870912,-536870912,-536870912,464943840,0,0,0,-,0;") != NULL);
	TEST_MSG ("%d: %s", (int)strlen (line), line);
}

// with the move area at info: move.stuck, but no move.set, move.crash, move.sample or move.trail, and no trail kept
static void test_debug_off (void)
{
	movewho_t	who = Start (LL_INFO);
	vec3_t		a = { 0, 0, 0 }, away = { 4000, 0, 0 }, fast = { 400, 0, 0 }, zero = { 0, 0, 0 };
	int			i;

	Step (&who, 1, a, a, fast, MOVEWATCH_MODULE);
	traces.stopped = true;
	Step (&who, 2, away, away, zero, MOVEWATCH_MODULE);
	solid = true;
	Stay (&who, 3, away);
	TEST_CHECK (Events ("move.stuck") == 1);
	TEST_CHECK (!Events ("move.set") && !Events ("move.crash") && !Events ("move.sample") && !Events ("move.trail"));
	for (i = 1; i <= 3; i++)
		TEST_CHECK (record.trail[i].frame != i);
	TEST_MSG ("%s", fake_log);
}

// local words: count float words (the first of bits), then the integers ints
static movecode_local_t Local (int count, const int32_t *bits, int ints)
{
	movecode_local_t	local;

	memset (&local, 0, sizeof(local));
	local.floats = count - ints;
	local.ints = ints;
	memcpy (local.words, bits, (size_t)count * sizeof(bits[0]));
	return local;
}

static void test_words (void)
{
	static const int32_t	bits[] = { 0x3FC00000, 0x7FC00000, 0x7F800000, (int32_t)0xFF800000, (int32_t)0x80000000,
		INT_MIN, 0, 7 };	// 1.5, NaN, infinity, -infinity, -0; three integers
	movecode_local_t		local = Local (0, bits, 0);
	char					buf[MOVEWATCH_WORDS];

	TEST_CHECK (!strcmp (Movewatch_Words (NULL, buf, sizeof(buf)), "-"));
	TEST_CHECK (!strcmp (Movewatch_Words (&local, buf, sizeof(buf)), "-"));
	local = Local (8, bits, 3);
	TEST_CHECK (!strcmp (Movewatch_Words (&local, buf, sizeof(buf)), "1.5,-,-,-,-0,-2147483648,0,7"));
	TEST_MSG ("%s", buf);
	local = Local (2, bits + 5, 2);
	TEST_CHECK (!strcmp (Movewatch_Words (&local, buf, sizeof(buf)), "-2147483648,0"));
}

// the longest text: 64 floats of 12 characters (-1.17549e-38) or 64 integers of 11, comma-separated
static void test_words_longest (void)
{
	int32_t				bits[KPM_MAX_LOCAL];
	movecode_local_t	local;
	char				buf[MOVEWATCH_WORDS];
	int					i;

	for (i = 0; i < KPM_MAX_LOCAL; i++)
		bits[i] = (int32_t)0x80800000;		// -FLT_MIN
	local = Local (KPM_MAX_LOCAL, bits, 0);
	Movewatch_Words (&local, buf, sizeof(buf));
	TEST_CHECK_ (strlen (buf) == KPM_MAX_LOCAL * 13 - 1 && !strcmp (buf + strlen (buf) - 13, ",-1.17549e-38"), "%d: %s",
		(int)strlen (buf), buf);
	for (i = 0; i < KPM_MAX_LOCAL; i++)
		bits[i] = INT_MIN;
	local = Local (KPM_MAX_LOCAL, bits, KPM_MAX_LOCAL);
	Movewatch_Words (&local, buf, sizeof(buf));
	TEST_CHECK_ (strlen (buf) == KPM_MAX_LOCAL * 12 - 1, "%d", (int)strlen (buf));
}

// a buffer too small: the words that fit whole, terminated, nothing written past it
static void test_words_cut (void)
{
	static const int32_t	bits[] = { 0x3FC00000, 0x7FC00000, 0x7F800000, 0x7F800000, INT_MIN };
	movecode_local_t		local = Local (5, bits, 1);
	char					buf[16];

	memset (buf, 'x', sizeof(buf));
	TEST_CHECK (!strcmp (Movewatch_Words (&local, buf, 10), "1.5,-,-,-") && buf[10] == 'x');
	TEST_MSG ("%s", buf);
	memset (buf, 'x', sizeof(buf));
	TEST_CHECK (!strcmp (Movewatch_Words (&local, buf, 3), "") && buf[3] == 'x');
	memset (buf, 'x', sizeof(buf));
	Movewatch_Words (&local, buf, 0);
	TEST_CHECK (buf[0] == 'x');
}

#define TELE_END	" words=- tele=1.5,-7"		// move.sample's end with test_tele's words

// move.sample's tele= (debug) and move.tele (trace): with the step's local words only
static void test_tele (void)
{
	static const int32_t	bits[] = { 0x3FC00000, -7 };
	movecode_local_t		local = Local (2, bits, 1);
	movewho_t				who = Start (LL_DEBUG);
	vec3_t					p = { 1, 2, 3 };
	char					line[1024];

	step_local = &local;
	Stay (&who, 1, p);
	Line ("move.sample", line, sizeof(line));
	TEST_CHECK (strlen (line) > strlen (TELE_END) && !strcmp (line + strlen (line) - strlen (TELE_END), TELE_END));
	TEST_MSG ("%s", line);
	TEST_CHECK (!strstr (fake_log, "move.tele"));

	who = Start (LL_TRACE);
	Stay (&who, 1, p);
	TEST_CHECK (!strstr (fake_log, "move.tele"));
	step_local = &local;
	Stay (&who, 2, p);
	Stay (&who, 3, p);
	TEST_CHECK (strstr (fake_log, "move.tele side=server slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=2 "
		"msec=50 tele=1.5,-7\n") != NULL);
	TEST_CHECK (strstr (fake_log, " sv_frame=3 msec=50 tele=1.5,-7\n") != NULL);
	TEST_MSG ("%s", fake_log);
	step_local = NULL;
	Stay (&who, 4, p);
	TEST_CHECK (!strstr (fake_log, " sv_frame=4 msec=") && !strstr (fake_log, "tele=-"));
}

TEST_LIST = {
	{ "limit_first", test_limit_first },
	{ "limit_window", test_limit_window },
	{ "limit_wrap", test_limit_wrap },
	{ "keys_conn", test_keys_conn },
	{ "keys_no_conn", test_keys_no_conn },
	{ "keys_cut", test_keys_cut },
	{ "stuck_describe", test_stuck_describe },
	{ "stuck_numbers", test_stuck_numbers },
	{ "stuck_foreign", test_stuck_foreign },
	{ "stuck_budget", test_stuck_budget },
	{ "stuck_cut", test_stuck_cut },
	{ "stuck_rate", test_stuck_rate },
	{ "set", test_set },
	{ "crash", test_crash },
	{ "sample", test_sample },
	{ "trail", test_trail },
	{ "trail_mark", test_trail_mark },
	{ "trail_window", test_trail_window },
	{ "trail_cut", test_trail_cut },
	{ "debug_off", test_debug_off },
	{ "words", test_words },
	{ "words_longest", test_words_longest },
	{ "words_cut", test_words_cut },
	{ "tele", test_tele },
	{ NULL, NULL }
};
