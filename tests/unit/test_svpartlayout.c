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
// unit tests of the server's side of an entity's part layout (server/sv_partlayout.c, game/kp_part_layout.h), with the
// extension registry and its entity check (server/sv_ext.c) and the rule of a layout's groups (qcommon/partlayout.c).
// The game library is a fake: ge points at a game of MAX_EDICTS edicts. The level's KPNP table budget is a fake too
// (fakes_partlayout.c): SV_TablesFit answers what a test sets and keeps what it was asked.
//
// Partitions (function, partition, case):
//
//   every query      a level with no layout: none                                             none
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_part_layout.h"

game_export_t			*ge;
static game_export_t	test_ge;
static edict_t			*test_edicts;		// MAX_EDICTS of them

qboolean SV_GameLoaded (void)
{
	return ge != NULL;
}

// a game of num_edicts edicts, every one in use, at a level's start
static void Start (int num_edicts)
{
	int		e;

	if (!test_edicts)
		test_edicts = calloc (MAX_EDICTS, sizeof(edict_t));
	TEST_ASSERT (test_edicts != NULL);
	memset (test_edicts, 0, MAX_EDICTS * sizeof(edict_t));
	for (e = 0; e < MAX_EDICTS; e++)
		test_edicts[e].inuse = true;
	memset (&test_ge, 0, sizeof(test_ge));
	test_ge.edicts = test_edicts;
	test_ge.edict_size = (int)sizeof(edict_t);
	test_ge.num_edicts = num_edicts;
	test_ge.max_edicts = MAX_EDICTS;
	ge = &test_ge;
	SV_PartLayoutBegin ();
}

// a level with no layout set: every query answers none
static void test_none (void)
{
	int		count = 99;

	Start (8);
	TEST_CHECK (SV_PartLayout (1, &count) == NULL && count == 0);
	TEST_CHECK (SV_PartLayoutEntries () == 0);
	TEST_CHECK (SV_EntityPartLayout (1) == 0);
	TEST_CHECK (!SV_PartLayoutUsed ());
	SV_PartLayoutSpawned ();
	SV_PartLayoutSweep ();
}

TEST_LIST = {
	{ "none", test_none },
	{ NULL, NULL }
};
