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
// unit tests of the server's side of wide movement (server/sv_movewide.c, game/kp_move_wide.h), with the engine's
// move, against the fakes of fakes_movewide.c: the statuses of the three calls, the slots kept by connection, the
// world's callbacks and what the move gives back. The move's own arithmetic is test_pmove's.
#include <setjmp.h>
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_move_wide.h"

extern const char	*fake_ext_name;
extern const void	*fake_ext_table;
extern const movewatch_player_t	*fake_who;

#define TEST_SLOTS		4
#define TEST_EDICTS		8

static client_t			test_clients[TEST_SLOTS];
static edict_t			test_edicts[TEST_EDICTS];
static game_export_t	test_game;
static const kp_move_wide_draft1_t	*table;

static const kp_move_wide_level_t	corridor = { { -40000, 0, 0 }, { 40000, 256, 256 } };

// the world: a floor at z = 0 under everything, given as entity floor_entity with surface flags floor_flags, and water
// below water_below; or a Trace that calls Pmove, long-jumps, leaves its record alone, or answers all in solid; or the
// floor, with an entity outside the game's for the movement watch's test (a box whose bottom is at WATCH_BOTTOM)
enum { TRACE_FLOOR, TRACE_REENTER, TRACE_JUMP, TRACE_SILENT, TRACE_SOLID, TRACE_WATCH_BAD };

#define WATCH_BOTTOM	-99		// as fakes_movewide.c's

static int			trace_mode;
static int32_t		floor_entity;
static int32_t		floor_flags;
static float		water_below;
static void			*contents_user;			// what the last PointContents was given
static int			trace_calls;
static void			*trace_user;			// what the last Trace was given
static qboolean		trace_snap;				// pm_snap_nearest during the last Trace
static int32_t		reenter_status;			// what a Pmove from inside a Trace answered
static jmp_buf		trace_jump;				// TRACE_JUMP long-jumps here, as a server error would
static int			world_user;

static void KP_EXT_CALL world_trace (void *user, const float start[3], const float mins[3], const float maxs[3],
	const float end[3], kp_move_wide_trace_t *out);
static int32_t KP_EXT_CALL world_contents (void *user, const float point[3]);

static const kp_move_wide_world_t	move_world = { &world_user, world_trace, world_contents };

static void KP_EXT_CALL world_trace (void *user, const float start[3], const float mins[3], const float maxs[3],
	const float end[3], kp_move_wide_trace_t *out)
{
	float			from, to, f;
	int				i;
	kp_pmove_wide_t	inner;

	if (mins[2] == WATCH_BOTTOM)
	{	// the watch's test, which the other checks leave out: clear, or with a bad entity
		memset (out, 0, sizeof(*out));
		out->fraction = 1;
		for (i = 0; i < 3; i++)
			out->endpos[i] = end[i];
		out->entity = trace_mode == TRACE_WATCH_BAD ? 5000 : KP_MOVE_WIDE_NO_ENTITY;
		return;
	}
	trace_calls++;
	trace_user = user;
	trace_snap = pm_snap_nearest;
	if (trace_mode == TRACE_JUMP)
		longjmp (trace_jump, 1);
	if (trace_mode == TRACE_SILENT)
		return;
	if (trace_mode == TRACE_REENTER)
	{
		memset (&inner, 0, sizeof(inner));
		reenter_status = table->Pmove (-1, &inner, &move_world);
	}

	memset (out, 0, sizeof(*out));
	if (trace_mode == TRACE_SOLID)
	{
		out->allsolid = out->startsolid = 1;
		for (i = 0; i < 3; i++)
			out->endpos[i] = start[i];
		out->entity = 0;
		return;
	}
	out->fraction = 1;
	for (i = 0; i < 3; i++)
		out->endpos[i] = end[i];
	out->entity = KP_MOVE_WIDE_NO_ENTITY;
	from = start[2] + mins[2];
	to = end[2] + mins[2];
	if (from < 0 || to >= 0)
		return;
	f = from / (from - to);
	out->fraction = f;
	for (i = 0; i < 3; i++)
		out->endpos[i] = start[i] + f * (end[i] - start[i]);
	out->normal[2] = 1;
	out->surface_flags = floor_flags;
	out->contents = CONTENTS_SOLID;
	out->entity = floor_entity;
}

static int32_t KP_EXT_CALL world_contents (void *user, const float point[3])
{
	contents_user = user;
	return point[2] < water_below ? CONTENTS_WATER : 0;
}

// a new level whose SpawnEntities calls DeclareLevel (level)
static int32_t declare (qboolean can_serve, const kp_move_wide_level_t *level)
{
	int32_t		status;

	SV_MoveWideBegin (can_serve);
	status = table->DeclareLevel (level);
	SV_MoveWideSpawned ();
	return status;
}

// a new game with four slots (0 spawned, 1 connected over KPNP, 2 a zombie, 3 free) and a level; wide: declared wide
static void setup (qboolean can_serve, qboolean wide)
{
	Fake_Reset ();
	SV_MoveWideShutdown ();
	memset (test_clients, 0, sizeof(test_clients));
	memset (test_edicts, 0, sizeof(test_edicts));
	memset (&test_game, 0, sizeof(test_game));
	test_game.edicts = test_edicts;
	test_game.edict_size = sizeof(edict_t);
	test_game.num_edicts = TEST_EDICTS;
	test_game.max_edicts = TEST_EDICTS;
	ge = &test_game;
	svs.clients = test_clients;
	test_clients[0].state = cs_spawned;
	test_clients[0].connection = 1;
	test_clients[1].state = cs_connected;
	test_clients[1].connection = 2;
	test_clients[1].kpnp.id = 7;
	test_clients[2].state = cs_zombie;
	test_clients[3].state = cs_free;
	maxclients = Cvar_Get ("maxclients", "4", 0);
	trace_mode = TRACE_FLOOR;
	floor_entity = 0;
	floor_flags = 0;
	water_below = -1e9f;
	contents_user = NULL;
	trace_calls = 0;
	pm_snap_nearest = false;

	SV_MoveWideRegister ();
	table = (const kp_move_wide_draft1_t *)fake_ext_table;
	if (wide)
		TEST_CHECK (declare (can_serve, &corridor) == KP_MOVE_WIDE_OK);
	else
	{
		SV_MoveWideBegin (can_serve);
		SV_MoveWideSpawned ();
	}
}

// a player standing on the floor at x (units), still
static void stand (kp_pmove_wide_t *pm, int x)
{
	memset (pm, 0, sizeof(*pm));
	pm->s.pos.origin[0] = x * 8;
	pm->s.pos.origin[1] = 128 * 8;
	pm->s.pos.origin[2] = 24 * 8;
	pm->s.gravity = 800;
	pm->s.delta_angles[1] = 1234;
	pm->cmd.msec = 25;
}

// the table is offered under its name
static void test_register (void)
{
	Fake_Reset ();
	SV_MoveWideRegister ();
	TEST_CHECK (fake_ext_name && !strcmp (fake_ext_name, KP_MOVE_WIDE_DRAFT1) && fake_ext_table);
}

// DeclareLevel's statuses in their order; a level starts classic
static void test_declare (void)
{
	kp_move_wide_level_t	level;

	setup (true, false);
	TEST_CHECK (table->DeclareLevel (&corridor) == KP_MOVE_WIDE_BAD_TIME);
	TEST_CHECK (declare (true, NULL) == KP_MOVE_WIDE_BAD_VALUE);
	level = corridor;
	level.maxs[1] = level.mins[1];
	TEST_CHECK (declare (true, &level) == KP_MOVE_WIDE_BAD_VALUE);
	level = corridor;
	level.maxs[0] = KP_MOVE_WIDE_BOUND + 1;
	TEST_CHECK (declare (true, &level) == KP_MOVE_WIDE_BAD_VALUE);
	level = corridor;
	level.mins[2] = -KP_MOVE_WIDE_BOUND - 1;
	TEST_CHECK (declare (true, &level) == KP_MOVE_WIDE_BAD_VALUE);
	TEST_CHECK (!SV_MoveWideLevel ());
	level.mins[2] = -KP_MOVE_WIDE_BOUND;
	TEST_CHECK (declare (true, &level) == KP_MOVE_WIDE_OK);
	TEST_CHECK (SV_MoveWideLevel ());
	TEST_CHECK (strstr (fake_log, "(-40000 0 -268435455) to (40000 256 256)") != NULL);
	TEST_CHECK (table->DeclareLevel (&corridor) == KP_MOVE_WIDE_BAD_TIME);

	SV_MoveWideBegin (false);
	TEST_CHECK (!SV_MoveWideLevel ());
	SV_MoveWideSpawned ();
	TEST_CHECK (declare (false, NULL) == KP_MOVE_WIDE_BAD_VALUE);
	TEST_CHECK (declare (false, &corridor) == KP_MOVE_WIDE_UNAVAILABLE);
	TEST_CHECK (!SV_MoveWideLevel ());
}

// SetPos's statuses in their order, and a position outside the declared bounds kept
static void test_setpos (void)
{
	kp_move_wide_pos_t	pos = { { 1 << 30, -5, 7 }, { 100000, 0, -3 } };
	pmwide_t			w;

	setup (true, false);
	TEST_CHECK (table->SetPos (0, &pos) == KP_MOVE_WIDE_NOT_WIDE);
	TEST_CHECK (table->SetPos (0, NULL) == KP_MOVE_WIDE_NOT_WIDE);

	setup (true, true);
	TEST_CHECK (table->SetPos (-1, &pos) == KP_MOVE_WIDE_BAD_CLIENT);
	TEST_CHECK (table->SetPos (TEST_SLOTS, &pos) == KP_MOVE_WIDE_BAD_CLIENT);
	TEST_CHECK (table->SetPos (2, &pos) == KP_MOVE_WIDE_BAD_CLIENT);
	TEST_CHECK (table->SetPos (3, NULL) == KP_MOVE_WIDE_BAD_CLIENT);
	TEST_CHECK (table->SetPos (0, NULL) == KP_MOVE_WIDE_BAD_VALUE);
	TEST_CHECK (!SV_MoveWidePos (0, &w));
	TEST_CHECK (table->SetPos (0, &pos) == KP_MOVE_WIDE_OK);
	TEST_CHECK (table->SetPos (1, &pos) == KP_MOVE_WIDE_OK);
	TEST_CHECK (SV_MoveWidePos (0, &w));
	TEST_CHECK (w.origin[0] == 1 << 30 && w.origin[1] == -5 && w.origin[2] == 7);
	TEST_CHECK (w.velocity[0] == 100000 && w.velocity[1] == 0 && w.velocity[2] == -3);
	TEST_CHECK (SV_MoveWidePos (1, &w) && w.origin[0] == 1 << 30);
	TEST_CHECK (!SV_MoveWidePos (2, &w) && !SV_MoveWidePos (-1, &w) && !SV_MoveWidePos (TEST_SLOTS, &w));
}

// a slot's position belongs to the connection it was given for, and to the level
static void test_slot_connection (void)
{
	kp_move_wide_pos_t	pos = { { 160000, 1024, 192 }, { 0, 0, 0 } };
	pmwide_t			w;

	setup (true, true);
	TEST_CHECK (table->SetPos (0, &pos) == KP_MOVE_WIDE_OK);
	TEST_CHECK (table->SetPos (1, &pos) == KP_MOVE_WIDE_OK);

	test_clients[0].connection = 3;			// the slot given to another connection
	TEST_CHECK (!SV_MoveWidePos (0, &w));
	TEST_CHECK (SV_MoveWidePos (1, &w));
	TEST_CHECK (table->SetPos (0, &pos) == KP_MOVE_WIDE_OK);
	TEST_CHECK (SV_MoveWidePos (0, &w) && w.origin[0] == 160000);

	SV_MoveWideBegin (true);				// the next level: nothing kept, and classic until declared
	TEST_CHECK (!SV_MoveWidePos (0, &w));
	SV_MoveWideSpawned ();
	TEST_CHECK (declare (true, &corridor) == KP_MOVE_WIDE_OK);
	TEST_CHECK (!SV_MoveWidePos (0, &w));
}

// Pmove's statuses before the move, in their order; none calls the world or keeps a position
static void test_pmove_refused (void)
{
	kp_pmove_wide_t			pm;
	kp_move_wide_world_t	partial;
	pmwide_t				w;

	setup (true, false);
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_NOT_WIDE);
	TEST_CHECK (table->Pmove (0, NULL, NULL) == KP_MOVE_WIDE_NOT_WIDE);

	setup (true, true);
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (-2, &pm, &move_world) == KP_MOVE_WIDE_BAD_CLIENT);
	TEST_CHECK (table->Pmove (TEST_SLOTS, &pm, &move_world) == KP_MOVE_WIDE_BAD_CLIENT);
	TEST_CHECK (table->Pmove (3, NULL, &move_world) == KP_MOVE_WIDE_BAD_CLIENT);
	TEST_CHECK (table->Pmove (0, NULL, &move_world) == KP_MOVE_WIDE_BAD_VALUE);
	TEST_CHECK (table->Pmove (0, &pm, NULL) == KP_MOVE_WIDE_BAD_VALUE);
	partial = move_world;
	partial.Trace = NULL;
	TEST_CHECK (table->Pmove (0, &pm, &partial) == KP_MOVE_WIDE_BAD_VALUE);
	partial = move_world;
	partial.PointContents = NULL;
	TEST_CHECK (table->Pmove (-1, &pm, &partial) == KP_MOVE_WIDE_BAD_VALUE);
	pm.s.pm_type = PM_FREEZE + 1;
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_BAD_VALUE);
	pm.s.pm_type = -1;
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_BAD_VALUE);
	TEST_CHECK (trace_calls == 0);
	TEST_CHECK (!SV_MoveWidePos (0, &w));
}

// a move of a slot: through the library's world, the state and outputs given back, entities as numbers, the result kept
static void test_pmove_slot (void)
{
	kp_pmove_wide_t	pm;
	pmwide_t		w;
	int				i;
	int				touched;

	setup (true, true);
	floor_entity = 3;
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (trace_calls > 0 && trace_user == &world_user);
	TEST_CHECK (pm.s.pos.origin[0] == 512 && pm.s.pos.origin[1] == 1024 && pm.s.pos.origin[2] == 192);
	TEST_CHECK (pm.s.pm_type == PM_NORMAL && (pm.s.pm_flags & PMF_ON_GROUND));
	TEST_CHECK (pm.s.gravity == 800 && pm.s.delta_angles[1] == 1234);
	TEST_CHECK (pm.groundentity == 3);
	touched = false;
	for (i = 0; i < pm.numtouch; i++)
		touched |= pm.touchents[i] == 3;
	TEST_CHECK (touched);
	TEST_CHECK (pm.viewheight > 0 && pm.mins[2] == -24);
	TEST_CHECK (SV_MoveWidePos (0, &w));
	TEST_CHECK (!memcmp (w.origin, pm.s.pos.origin, sizeof(w.origin)));
	TEST_CHECK (!memcmp (w.velocity, pm.s.pos.velocity, sizeof(w.velocity)));

	// in the air: no ground entity
	stand (&pm, 64);
	pm.s.pos.origin[2] = 100 * 8;
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (pm.groundentity == KP_MOVE_WIDE_NO_ENTITY && !(pm.s.pm_flags & PMF_ON_GROUND));
	TEST_CHECK (pm.s.pos.velocity[2] < 0);
}

// a move of no slot: done, and kept for none
static void test_pmove_noslot (void)
{
	kp_pmove_wide_t	pm;
	pmwide_t		w;
	int				i;

	setup (true, true);
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (-1, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (pm.groundentity == 0);
	for (i = 0; i < TEST_SLOTS; i++)
		TEST_CHECK (!SV_MoveWidePos (i, &w));
}

// an entity outside -1 to num_edicts - 1 from Trace: read as none, the move written, BAD_VALUE, nothing kept
static void test_pmove_bad_entity (void)
{
	static const int32_t	bad[] = { 5000, TEST_EDICTS, -2 };
	kp_move_wide_pos_t	pos = { { 4096, 1024, 192 }, { 0, 0, 0 } };
	kp_pmove_wide_t	pm;
	pmwide_t		w;
	size_t			i;

	setup (true, true);
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		floor_entity = bad[i];
		stand (&pm, 64);
		TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_BAD_VALUE);
		TEST_CHECK (pm.groundentity == KP_MOVE_WIDE_NO_ENTITY && pm.viewheight > 0);
		TEST_CHECK (!SV_MoveWidePos (0, &w));
	}
	TEST_CHECK (table->SetPos (0, &pos) == KP_MOVE_WIDE_OK);		// a kept position stays as it was
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_BAD_VALUE);
	TEST_CHECK (SV_MoveWidePos (0, &w) && w.origin[0] == 4096);
	floor_entity = TEST_EDICTS - 1;
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (pm.groundentity == TEST_EDICTS - 1);
	TEST_CHECK (SV_MoveWidePos (0, &w));
}

// a named client's step is watched, and a bad entity from the watch's own test does not change the answer; -1's is not
// watched
static void test_pmove_watch (void)
{
	kp_pmove_wide_t	pm;
	pmwide_t		w;

	setup (true, true);
	trace_mode = TRACE_WATCH_BAD;
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (fake_who && fake_who->slot == 0);
	TEST_CHECK (SV_MoveWidePos (0, &w));
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (-1, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (!fake_who);
}

// a Pmove from inside a world callback is refused, and the outer move goes on
static void test_pmove_reentrant (void)
{
	kp_pmove_wide_t	pm;

	setup (true, true);
	trace_mode = TRACE_REENTER;
	reenter_status = -1;
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (reenter_status == KP_MOVE_WIDE_BAD_TIME);
}

// a callback that never returns (a server error's long jump out of gi.trace): the next level's moves are not refused
static void test_pmove_long_jump (void)
{
	kp_pmove_wide_t	pm;

	setup (true, true);
	test_clients[0].snapfix = true;
	trace_mode = TRACE_JUMP;
	stand (&pm, 64);
	if (!setjmp (trace_jump))
		table->Pmove (0, &pm, &move_world);
	trace_mode = TRACE_FLOOR;
	TEST_CHECK (table->Pmove (-1, &pm, &move_world) == KP_MOVE_WIDE_BAD_TIME);	// as the jump left it

	SV_MoveWideBegin (true);
	TEST_CHECK (!pm_snap_nearest);
	SV_MoveWideSpawned ();
	TEST_CHECK (declare (true, &corridor) == KP_MOVE_WIDE_OK);
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (-1, &pm, &move_world) == KP_MOVE_WIDE_OK);

	setup (true, true);						// a game loaded after a shutdown
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (-1, &pm, &move_world) == KP_MOVE_WIDE_OK);
}

// rounding to the nearest eighth is the named client's own, off for -1, for the call only
static void test_pmove_snap (void)
{
	kp_pmove_wide_t	pm;

	setup (true, true);
	test_clients[0].snapfix = true;
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK && trace_snap);
	TEST_CHECK (!pm_snap_nearest);
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (1, &pm, &move_world) == KP_MOVE_WIDE_OK && !trace_snap);
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (-1, &pm, &move_world) == KP_MOVE_WIDE_OK && !trace_snap);

	pm_snap_nearest = true;					// within the ClientThink of a client that rounds
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (1, &pm, &move_world) == KP_MOVE_WIDE_OK && !trace_snap);
	TEST_CHECK (pm_snap_nearest);
	pm_snap_nearest = false;
}

// what the world says reaches the move: the water's contents (to the world's user), the floor's surface flags (a
// slick floor keeps the velocity, its footsteps are wood's), a trace all in solid (the player does not move), and a
// record the Trace leaves alone (nothing hit: the player falls)
static void test_pmove_world (void)
{
	kp_pmove_wide_t	pm;

	setup (true, true);
	water_below = 100;
	stand (&pm, 64);
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (pm.waterlevel > 0 && (pm.watertype & CONTENTS_WATER) && contents_user == &world_user);

	water_below = -1e9f;
	stand (&pm, 64);
	pm.s.pos.velocity[0] = 800;
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK && pm.s.pos.velocity[0] < 800);
	floor_flags = SURF_SLICK | SURF_WOOD;
	stand (&pm, 64);
	pm.s.pos.velocity[0] = 800;
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK && pm.s.pos.velocity[0] == 800);
	TEST_CHECK (pm.footsteptype == 7);

	trace_mode = TRACE_SOLID;
	stand (&pm, 64);
	pm.cmd.forwardmove = 400;
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (pm.s.pos.origin[0] == 512 && pm.s.pos.origin[1] == 1024 && pm.s.pos.origin[2] == 192);

	trace_mode = TRACE_SILENT;
	stand (&pm, 64);
	pm.s.pos.origin[2] = 100 * 8;
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (pm.groundentity == KP_MOVE_WIDE_NO_ENTITY && pm.s.pos.origin[2] < 800 && pm.s.pos.velocity[2] < 0);
}

// the command reaches the move (a quarter turn and forward: along +y only, the view's yaw 90), and a teleport's time
// holds the player still
static void test_pmove_command (void)
{
	kp_pmove_wide_t	pm;
	int				i;

	setup (true, true);
	stand (&pm, 64);
	pm.s.delta_angles[1] = 0;
	pm.cmd.forwardmove = 400;
	pm.cmd.angles[YAW] = (int16_t)ANGLE2SHORT (90.0f);
	for (i = 0; i < 4; i++)
		TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (pm.s.pos.origin[0] == 512 && pm.s.pos.origin[1] > 1024);
	TEST_CHECK (fabsf (pm.viewangles[YAW] - 90) < 0.01f);

	stand (&pm, 64);
	pm.cmd.forwardmove = 400;
	pm.s.pm_flags = PMF_TIME_TELEPORT;
	pm.s.pm_time = 50;
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (pm.s.pos.origin[0] == 512 && pm.s.pos.origin[1] == 1024 && pm.s.pm_time < 50);
}

// a player standing past 16 bits stays where it is, in 32 bits (the wide move)
static void test_pmove_far (void)
{
	kp_pmove_wide_t	pm;
	pmwide_t		w;

	setup (true, true);
	stand (&pm, 20000);
	TEST_CHECK (table->Pmove (0, &pm, &move_world) == KP_MOVE_WIDE_OK);
	TEST_CHECK (pm.s.pos.origin[0] == 160000 && pm.s.pos.origin[2] == 192);
	TEST_MSG ("origin %d %d %d", (int)pm.s.pos.origin[0], (int)pm.s.pos.origin[1], (int)pm.s.pos.origin[2]);
	TEST_CHECK (SV_MoveWidePos (0, &w) && w.origin[0] == 160000);
}

TEST_LIST = {
	{ "register", test_register },
	{ "declare", test_declare },
	{ "setpos", test_setpos },
	{ "slot_connection", test_slot_connection },
	{ "pmove_refused", test_pmove_refused },
	{ "pmove_slot", test_pmove_slot },
	{ "pmove_noslot", test_pmove_noslot },
	{ "pmove_bad_entity", test_pmove_bad_entity },
	{ "pmove_watch", test_pmove_watch },
	{ "pmove_reentrant", test_pmove_reentrant },
	{ "pmove_long_jump", test_pmove_long_jump },
	{ "pmove_snap", test_pmove_snap },
	{ "pmove_world", test_pmove_world },
	{ "pmove_command", test_pmove_command },
	{ "pmove_far", test_pmove_far },
	{ NULL, NULL }
};
