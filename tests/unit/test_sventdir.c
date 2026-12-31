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
// unit tests of the direction calls of KP_DRAFT_ENTITY_1 (server/sv_entdir.c, game/kp_entity.h), called directly
// (unit.sventity tests the table that holds them), with the server's own entity check (SV_LibraryEntity, sv_ext.c).
// The game library is a fake: ge points at a game of MAX_EDICTS edicts (allocated to exactly that size, so that a read
// past it is one a sanitizer sees) whose num_edicts each test sets, above MAX_EDICTS too.
//
// Partitions (function, partition, case):
//
//   SV_DirectionSet,             entity 0, -1, num_edicts, MAX_EDICTS with num_edicts above it,     statuses,
//   SV_DirectionClear            an entity not in use, a game not running, no edicts, no game:      clear
//                                BAD_ENTITY (before BAD_VALUE)
//                                Set: NaN, +inf, -inf in either angle: BAD_VALUE; finite: OK
//                                a refused Set keeps the direction the entity had                   refused_keeps
//                                Set's angles kept from -180 to 180 (725, -190, 180, -180, 1e9)     angles
//                                Clear of an entity with a direction and of one without             clear, count_kept
//   SV_EntityDirection           -1, MAX_EDICTS: none; 0 and MAX_EDICTS - 1: by what was set        lookup_edges
//   SV_EntityDirectionsClear     every direction cleared                                            begin
//   SV_EntityDirectionSweep      only an entity not in use loses its direction; nothing with none   sweep
//                                no game: nothing                                                   statuses
//                                with num_edicts above MAX_EDICTS, up to MAX_EDICTS - 1 only        sweep_cap
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../server/sv_entity.h"

#define TEST_EDICTS		8		// the fake game's num_edicts in most tests
#define TEST_UNUSED		5		// an entity below it that is not in use

game_export_t			*ge;
static game_export_t	test_ge;
static edict_t			*test_edicts;		// MAX_EDICTS of them
static qboolean			test_running;		// the game is running: what SV_GameLoaded answers while ge is set

qboolean SV_GameLoaded (void)
{
	return ge && test_running;
}

// a game of num_edicts edicts, every one in use but TEST_UNUSED, with no direction
static void Start (int num_edicts)
{
	int		e;

	if (!test_edicts)
		test_edicts = calloc (MAX_EDICTS, sizeof(edict_t));
	TEST_ASSERT (test_edicts != NULL);
	memset (test_edicts, 0, MAX_EDICTS * sizeof(edict_t));
	for (e = 0; e < MAX_EDICTS; e++)
		test_edicts[e].inuse = e != TEST_UNUSED;
	memset (&test_ge, 0, sizeof(test_ge));
	test_ge.edicts = test_edicts;
	test_ge.edict_size = (int)sizeof(edict_t);
	test_ge.num_edicts = num_edicts;
	test_ge.max_edicts = MAX_EDICTS;
	ge = &test_ge;
	test_running = true;
	SV_EntityDirectionsClear ();
}

// entity's direction is (pitch, yaw), or none when set is false
static void Check (int entity, qboolean set, float pitch, float yaw)
{
	float		angles[2] = { 99, 99 };
	qboolean	got = SV_EntityDirection (entity, angles);

	TEST_CHECK_ (got == set, "entity %d has a direction: %d", entity, got);
	TEST_CHECK_ (angles[PITCH] == pitch && angles[YAW] == yaw, "entity %d: %g %g, not %g %g", entity, angles[PITCH],
		angles[YAW], pitch, yaw);
}

// Set's statuses in the header's order: the entity first, then the angles; a refused call gives no direction
static void test_statuses (void)
{
	static const int	bad[] = { 0, -1, TEST_EDICTS, TEST_UNUSED, MAX_EDICTS, MAX_EDICTS + 1 };
	const float			inf = INFINITY;
	size_t				i;

	Start (TEST_EDICTS);
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		test_ge.num_edicts = bad[i] >= MAX_EDICTS ? MAX_EDICTS + 2 : TEST_EDICTS;
		TEST_CHECK_ (SV_DirectionSet (bad[i], 0, 0) == KP_ENTITY_BAD_ENTITY, "entity %d", bad[i]);
		TEST_CHECK_ (SV_DirectionSet (bad[i], NAN, 0) == KP_ENTITY_BAD_ENTITY, "entity %d with NaN", bad[i]);
	}
	test_ge.num_edicts = TEST_EDICTS;
	TEST_CHECK (SV_DirectionSet (2, NAN, 0) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_DirectionSet (2, 0, NAN) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_DirectionSet (2, inf, 0) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_DirectionSet (2, 0, inf) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_DirectionSet (2, -inf, 0) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_DirectionSet (2, 0, -inf) == KP_ENTITY_BAD_VALUE);
	for (i = 0; i < TEST_EDICTS; i++)
		Check ((int)i, false, 0, 0);
	TEST_CHECK (SV_DirectionSet (2, 30, 10) == KP_ENTITY_OK);
	Check (2, true, 10, 30);
	test_running = false;		// no game running, as during a cinematic
	TEST_CHECK (SV_DirectionSet (2, 0, 0) == KP_ENTITY_BAD_ENTITY);
	TEST_CHECK (SV_DirectionClear (2) == KP_ENTITY_BAD_ENTITY);
	test_running = true;
	test_ge.edicts = NULL;		// a game without edicts
	TEST_CHECK (SV_DirectionSet (2, 0, 0) == KP_ENTITY_BAD_ENTITY);
	TEST_CHECK (SV_DirectionClear (2) == KP_ENTITY_BAD_ENTITY);
	ge = NULL;
	TEST_CHECK (SV_DirectionSet (2, 0, 0) == KP_ENTITY_BAD_ENTITY);
	TEST_CHECK (SV_DirectionClear (2) == KP_ENTITY_BAD_ENTITY);
	SV_EntityDirectionSweep ();
	Check (2, true, 10, 30);
}

// a refused Set leaves the entity's direction as it was
static void test_refused_keeps (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (SV_DirectionSet (3, 45, -20) == KP_ENTITY_OK);
	TEST_CHECK (SV_DirectionSet (3, NAN, 5) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_DirectionSet (3, 5, INFINITY) == KP_ENTITY_BAD_VALUE);
	Check (3, true, -20, 45);
}

// each angle is kept from -180 to 180: a whole number of turns changes nothing, 180 is kept as -180
static void test_angles (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (SV_DirectionSet (2, 725, -190) == KP_ENTITY_OK);
	Check (2, true, 170, 5);
	TEST_CHECK (SV_DirectionSet (2, 180, -180) == KP_ENTITY_OK);
	Check (2, true, -180, -180);
	TEST_CHECK (SV_DirectionSet (2, 1e9f, -1e9f) == KP_ENTITY_OK);		// 1e9 is 280 past a whole number of turns
	Check (2, true, 80, -80);
	TEST_CHECK (SV_DirectionSet (2, -0.5f, 179.5f) == KP_ENTITY_OK);
	Check (2, true, 179.5f, -0.5f);
}

// Clear's statuses, and an entity without a direction after it; Clear of one without a direction is OK
static void test_clear (void)
{
	static const int	bad[] = { 0, -1, TEST_EDICTS, TEST_UNUSED, MAX_EDICTS };
	size_t				i;

	Start (TEST_EDICTS);
	TEST_CHECK (SV_DirectionSet (2, 30, 10) == KP_ENTITY_OK);
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		test_ge.num_edicts = bad[i] >= MAX_EDICTS ? MAX_EDICTS + 2 : TEST_EDICTS;
		TEST_CHECK_ (SV_DirectionClear (bad[i]) == KP_ENTITY_BAD_ENTITY, "entity %d", bad[i]);
	}
	test_ge.num_edicts = TEST_EDICTS;
	Check (2, true, 10, 30);
	TEST_CHECK (SV_DirectionClear (2) == KP_ENTITY_OK);
	Check (2, false, 0, 0);
	TEST_CHECK (SV_DirectionClear (2) == KP_ENTITY_OK);
	TEST_CHECK (SV_DirectionClear (3) == KP_ENTITY_OK);
	Check (3, false, 0, 0);
}

// Clear of an entity without a direction, and a second Set of one, leave the count of those with one right: the
// sweep still finds the entity that has one
static void test_count_kept (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (SV_DirectionSet (2, 30, 10) == KP_ENTITY_OK);
	TEST_CHECK (SV_DirectionSet (2, 40, 10) == KP_ENTITY_OK);
	TEST_CHECK (SV_DirectionSet (3, 50, 10) == KP_ENTITY_OK);
	TEST_CHECK (SV_DirectionClear (3) == KP_ENTITY_OK);
	TEST_CHECK (SV_DirectionClear (3) == KP_ENTITY_OK);
	TEST_CHECK (SV_DirectionClear (4) == KP_ENTITY_OK);
	test_edicts[2].inuse = false;
	SV_EntityDirectionSweep ();
	Check (2, false, 0, 0);
}

// the snapshot's lookup: none outside 0 to MAX_EDICTS - 1, and the last entity's direction at the end of the range
static void test_lookup_edges (void)
{
	Start (MAX_EDICTS + 2);
	TEST_CHECK (SV_DirectionSet (MAX_EDICTS - 1, 90, 45) == KP_ENTITY_OK);
	Check (-1, false, 0, 0);
	Check (0, false, 0, 0);
	Check (MAX_EDICTS - 1, true, 45, 90);
	Check (MAX_EDICTS, false, 0, 0);
}

// a level starts with no direction
static void test_begin (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (SV_DirectionSet (1, 30, 10) == KP_ENTITY_OK);
	TEST_CHECK (SV_DirectionSet (TEST_EDICTS - 1, 30, 10) == KP_ENTITY_OK);
	SV_EntityDirectionsClear ();
	Check (1, false, 0, 0);
	Check (TEST_EDICTS - 1, false, 0, 0);
	test_edicts[1].inuse = false;
	SV_EntityDirectionSweep ();
	Check (1, false, 0, 0);
}

// after the library's frame, an entity not in use loses its direction and one in use keeps it; with none, nothing
static void test_sweep (void)
{
	Start (TEST_EDICTS);
	SV_EntityDirectionSweep ();
	Check (2, false, 0, 0);
	TEST_CHECK (SV_DirectionSet (2, 30, 10) == KP_ENTITY_OK);
	TEST_CHECK (SV_DirectionSet (3, 60, 20) == KP_ENTITY_OK);
	TEST_CHECK (SV_DirectionSet (TEST_EDICTS - 1, 90, 30) == KP_ENTITY_OK);
	test_edicts[3].inuse = false;
	test_edicts[TEST_EDICTS - 1].inuse = false;
	SV_EntityDirectionSweep ();
	Check (2, true, 10, 30);
	Check (3, false, 0, 0);
	Check (TEST_EDICTS - 1, false, 0, 0);
	test_edicts[3].inuse = true;		// the number used again: it has no direction
	Check (3, false, 0, 0);
}

// with num_edicts above MAX_EDICTS the sweep reads the edicts up to MAX_EDICTS - 1 only (the fake game has no more)
static void test_sweep_cap (void)
{
	Start (MAX_EDICTS + 2);
	TEST_CHECK (SV_DirectionSet (MAX_EDICTS - 2, 30, 10) == KP_ENTITY_OK);
	TEST_CHECK (SV_DirectionSet (MAX_EDICTS - 1, 30, 10) == KP_ENTITY_OK);
	test_edicts[MAX_EDICTS - 1].inuse = false;
	SV_EntityDirectionSweep ();
	Check (MAX_EDICTS - 2, true, 10, 30);
	Check (MAX_EDICTS - 1, false, 0, 0);
}

TEST_LIST =
{
	{ "statuses", test_statuses },
	{ "refused_keeps", test_refused_keeps },
	{ "angles", test_angles },
	{ "clear", test_clear },
	{ "count_kept", test_count_kept },
	{ "lookup_edges", test_lookup_edges },
	{ "begin", test_begin },
	{ "sweep", test_sweep },
	{ "sweep_cap", test_sweep_cap },
	{ NULL, NULL }
};
