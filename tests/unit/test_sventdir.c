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
// unit tests of the server's side of an entity's direction (server/sv_entdir.c, game/kp_entity_direction.h). The game
// library is a fake here: ge points at a game of MAX_EDICTS edicts (allocated to exactly that size, so that a read
// past it is one a sanitizer sees) whose num_edicts each test sets, above MAX_EDICTS too. The extension registry and
// its entity check are the server's own (server/sv_ext.c): each test is a load of its own, the library's lookup by name
// marks the extension requested.
//
// Partitions (function, partition, case):
//
//   SV_EntityDirectionRegister   the name and both functions                                       registered
//   Set, Clear                   entity 0, -1, num_edicts, MAX_EDICTS with num_edicts above it,     statuses,
//                                an entity not in use, no game: BAD_ENTITY (before BAD_VALUE)       clear
//                                Set: NaN, +inf, -inf in either angle: BAD_VALUE; finite: OK
//                                a refused Set keeps the direction the entity had                   refused_keeps
//                                Set's angles kept from -180 to 180 (725, -190, 180, -180, 1e9)     angles
//                                Clear of an entity with a direction and of one without             clear, count_kept
//   SV_EntityDirection           -1, MAX_EDICTS: none; 0 and MAX_EDICTS - 1: by what was set         lookup_edges
//   SV_EntityDirectionBegin      every direction cleared                                            begin
//   SV_EntityDirectionSweep      only an entity not in use loses its direction; nothing with none   sweep
//                                with num_edicts above MAX_EDICTS, up to MAX_EDICTS - 1 only        sweep_cap
//   SV_EntityDirectionUsed       false before a lookup of the name, true after                      used
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_entity_direction.h"

#define TEST_EDICTS		8		// the fake game's num_edicts in most tests
#define TEST_UNUSED		5		// an entity below it that is not in use

game_export_t			*ge;
static game_export_t	test_ge;
static edict_t			*test_edicts;		// MAX_EDICTS of them
static kp_get_extension_t	lookup;		// the server's GetExtension, as the library got it

qboolean SV_GameLoaded (void)
{
	return ge != NULL;
}

static void KP_EXT_CALL SetGameExtensions (kp_get_extension_t GetExtension)
{
	lookup = GetExtension;
}

// the server's GetExtension, as a library calls it
static const void *Lookup (const char *name)
{
	return lookup (name);
}

// a load of the library, once the extension is registered: its table, looked up by a load before, so that in this one
// nothing is looked up yet
static const kp_entity_direction_draft1_t *Load (void)
{
	static qboolean	registered;
	const void		*table;

	if (!registered)
		SV_EntityDirectionRegister ();
	registered = true;
	fake_game_extension_entry = SetGameExtensions;
	SV_GameExtensionsInit ();
	table = Lookup (KP_ENTITY_DIRECTION_DRAFT1);
	SV_GameExtensionsInit ();
	return table;
}

// a game of num_edicts edicts, every one in use but TEST_UNUSED, with no direction; the table
static const kp_entity_direction_draft1_t *Start (int num_edicts)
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
	SV_EntityDirectionBegin ();
	return Load ();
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

// the extension is registered under its name, with both functions
static void test_registered (void)
{
	const kp_entity_direction_draft1_t	*t;

	t = Start (TEST_EDICTS);
	TEST_CHECK (Lookup ("KP_DRAFT_ENTITY_DIRECTION_1") == t);
	TEST_CHECK (t && t->Set && t->Clear);
}

// Set's statuses in the header's order: the entity first, then the angles; a refused call gives no direction
static void test_statuses (void)
{
	const kp_entity_direction_draft1_t	*t = Start (TEST_EDICTS);
	static const int	bad[] = { 0, -1, TEST_EDICTS, TEST_UNUSED, MAX_EDICTS, MAX_EDICTS + 1 };
	const float			inf = INFINITY;
	size_t				i;

	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		test_ge.num_edicts = bad[i] >= MAX_EDICTS ? MAX_EDICTS + 2 : TEST_EDICTS;
		TEST_CHECK_ (t->Set (bad[i], 0, 0) == KP_ENTITY_DIRECTION_BAD_ENTITY, "entity %d", bad[i]);
		TEST_CHECK_ (t->Set (bad[i], NAN, 0) == KP_ENTITY_DIRECTION_BAD_ENTITY, "entity %d with NaN", bad[i]);
	}
	test_ge.num_edicts = TEST_EDICTS;
	TEST_CHECK (t->Set (2, NAN, 0) == KP_ENTITY_DIRECTION_BAD_VALUE);
	TEST_CHECK (t->Set (2, 0, NAN) == KP_ENTITY_DIRECTION_BAD_VALUE);
	TEST_CHECK (t->Set (2, inf, 0) == KP_ENTITY_DIRECTION_BAD_VALUE);
	TEST_CHECK (t->Set (2, 0, inf) == KP_ENTITY_DIRECTION_BAD_VALUE);
	TEST_CHECK (t->Set (2, -inf, 0) == KP_ENTITY_DIRECTION_BAD_VALUE);
	TEST_CHECK (t->Set (2, 0, -inf) == KP_ENTITY_DIRECTION_BAD_VALUE);
	for (i = 0; i < TEST_EDICTS; i++)
		Check ((int)i, false, 0, 0);
	TEST_CHECK (t->Set (2, 30, 10) == KP_ENTITY_DIRECTION_OK);
	Check (2, true, 10, 30);
	test_ge.edicts = NULL;		// no game running: no edicts
	TEST_CHECK (t->Set (2, 0, 0) == KP_ENTITY_DIRECTION_BAD_ENTITY);
	TEST_CHECK (t->Clear (2) == KP_ENTITY_DIRECTION_BAD_ENTITY);
	ge = NULL;
	TEST_CHECK (t->Set (2, 0, 0) == KP_ENTITY_DIRECTION_BAD_ENTITY);
	TEST_CHECK (t->Clear (2) == KP_ENTITY_DIRECTION_BAD_ENTITY);
	SV_EntityDirectionSweep ();
	Check (2, true, 10, 30);
}

// a refused Set leaves the entity's direction as it was
static void test_refused_keeps (void)
{
	const kp_entity_direction_draft1_t	*t = Start (TEST_EDICTS);

	TEST_CHECK (t->Set (3, 45, -20) == KP_ENTITY_DIRECTION_OK);
	TEST_CHECK (t->Set (3, NAN, 5) == KP_ENTITY_DIRECTION_BAD_VALUE);
	TEST_CHECK (t->Set (3, 5, INFINITY) == KP_ENTITY_DIRECTION_BAD_VALUE);
	Check (3, true, -20, 45);
}

// each angle is kept from -180 to 180: a whole number of turns changes nothing, 180 is kept as -180
static void test_angles (void)
{
	const kp_entity_direction_draft1_t	*t = Start (TEST_EDICTS);

	TEST_CHECK (t->Set (2, 725, -190) == KP_ENTITY_DIRECTION_OK);
	Check (2, true, 170, 5);
	TEST_CHECK (t->Set (2, 180, -180) == KP_ENTITY_DIRECTION_OK);
	Check (2, true, -180, -180);
	TEST_CHECK (t->Set (2, 1e9f, -1e9f) == KP_ENTITY_DIRECTION_OK);		// 1e9 is 280 past a whole number of turns
	Check (2, true, 80, -80);
	TEST_CHECK (t->Set (2, -0.5f, 179.5f) == KP_ENTITY_DIRECTION_OK);
	Check (2, true, 179.5f, -0.5f);
}

// Clear's statuses, and an entity without a direction after it; Clear of one without a direction is OK
static void test_clear (void)
{
	const kp_entity_direction_draft1_t	*t = Start (TEST_EDICTS);
	static const int	bad[] = { 0, -1, TEST_EDICTS, TEST_UNUSED, MAX_EDICTS };
	size_t				i;

	TEST_CHECK (t->Set (2, 30, 10) == KP_ENTITY_DIRECTION_OK);
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		test_ge.num_edicts = bad[i] >= MAX_EDICTS ? MAX_EDICTS + 2 : TEST_EDICTS;
		TEST_CHECK_ (t->Clear (bad[i]) == KP_ENTITY_DIRECTION_BAD_ENTITY, "entity %d", bad[i]);
	}
	test_ge.num_edicts = TEST_EDICTS;
	Check (2, true, 10, 30);
	TEST_CHECK (t->Clear (2) == KP_ENTITY_DIRECTION_OK);
	Check (2, false, 0, 0);
	TEST_CHECK (t->Clear (2) == KP_ENTITY_DIRECTION_OK);
	TEST_CHECK (t->Clear (3) == KP_ENTITY_DIRECTION_OK);
	Check (3, false, 0, 0);
}

// Clear of an entity without a direction, and a second Set of one, leave the count of those with one right: the
// sweep still finds the entity that has one
static void test_count_kept (void)
{
	const kp_entity_direction_draft1_t	*t = Start (TEST_EDICTS);

	TEST_CHECK (t->Set (2, 30, 10) == KP_ENTITY_DIRECTION_OK);
	TEST_CHECK (t->Set (2, 40, 10) == KP_ENTITY_DIRECTION_OK);
	TEST_CHECK (t->Set (3, 50, 10) == KP_ENTITY_DIRECTION_OK);
	TEST_CHECK (t->Clear (3) == KP_ENTITY_DIRECTION_OK);
	TEST_CHECK (t->Clear (3) == KP_ENTITY_DIRECTION_OK);
	TEST_CHECK (t->Clear (4) == KP_ENTITY_DIRECTION_OK);
	test_edicts[2].inuse = false;
	SV_EntityDirectionSweep ();
	Check (2, false, 0, 0);
}

// the snapshot's lookup: none outside 0 to MAX_EDICTS - 1, and the last entity's direction at the end of the range
static void test_lookup_edges (void)
{
	const kp_entity_direction_draft1_t	*t = Start (MAX_EDICTS + 2);

	TEST_CHECK (t->Set (MAX_EDICTS - 1, 90, 45) == KP_ENTITY_DIRECTION_OK);
	Check (-1, false, 0, 0);
	Check (0, false, 0, 0);
	Check (MAX_EDICTS - 1, true, 45, 90);
	Check (MAX_EDICTS, false, 0, 0);
}

// a level starts with no direction
static void test_begin (void)
{
	const kp_entity_direction_draft1_t	*t = Start (TEST_EDICTS);

	TEST_CHECK (t->Set (1, 30, 10) == KP_ENTITY_DIRECTION_OK);
	TEST_CHECK (t->Set (TEST_EDICTS - 1, 30, 10) == KP_ENTITY_DIRECTION_OK);
	SV_EntityDirectionBegin ();
	Check (1, false, 0, 0);
	Check (TEST_EDICTS - 1, false, 0, 0);
	test_edicts[1].inuse = false;
	SV_EntityDirectionSweep ();
	Check (1, false, 0, 0);
}

// after the library's frame, an entity not in use loses its direction and one in use keeps it; with none, nothing
static void test_sweep (void)
{
	const kp_entity_direction_draft1_t	*t = Start (TEST_EDICTS);

	SV_EntityDirectionSweep ();
	Check (2, false, 0, 0);
	TEST_CHECK (t->Set (2, 30, 10) == KP_ENTITY_DIRECTION_OK);
	TEST_CHECK (t->Set (3, 60, 20) == KP_ENTITY_DIRECTION_OK);
	TEST_CHECK (t->Set (TEST_EDICTS - 1, 90, 30) == KP_ENTITY_DIRECTION_OK);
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
	const kp_entity_direction_draft1_t	*t = Start (MAX_EDICTS + 2);

	TEST_CHECK (t->Set (MAX_EDICTS - 2, 30, 10) == KP_ENTITY_DIRECTION_OK);
	TEST_CHECK (t->Set (MAX_EDICTS - 1, 30, 10) == KP_ENTITY_DIRECTION_OK);
	test_edicts[MAX_EDICTS - 1].inuse = false;
	SV_EntityDirectionSweep ();
	Check (MAX_EDICTS - 2, true, 10, 30);
	Check (MAX_EDICTS - 1, false, 0, 0);
}

// the snapshot declares the fields once the library has looked the name up
static void test_used (void)
{
	const kp_entity_direction_draft1_t	*t = Start (TEST_EDICTS);

	TEST_CHECK (!SV_EntityDirectionUsed ());
	TEST_CHECK (Lookup ("KP_DRAFT_ENTITY_DIRECTION_2") == NULL);
	TEST_CHECK (!SV_EntityDirectionUsed ());
	TEST_CHECK (Lookup (KP_ENTITY_DIRECTION_DRAFT1) == t);
	TEST_CHECK (SV_EntityDirectionUsed ());
}

TEST_LIST =
{
	{ "registered", test_registered },
	{ "statuses", test_statuses },
	{ "refused_keeps", test_refused_keeps },
	{ "angles", test_angles },
	{ "clear", test_clear },
	{ "count_kept", test_count_kept },
	{ "lookup_edges", test_lookup_edges },
	{ "begin", test_begin },
	{ "sweep", test_sweep },
	{ "sweep_cap", test_sweep_cap },
	{ "used", test_used },
	{ NULL, NULL }
};
