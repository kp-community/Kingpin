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
// The game library is a fake: ge points at a game of MAX_EDICTS edicts (allocated to exactly that size, so that a read
// past it is one a sanitizer sees) whose num_edicts each test sets. Each test is a load of its own and a level of its
// own (sv.lev one more, then SV_PartLayoutBegin, as SV_SpawnEntities does). The level's KPNP table budget is a fake
// (fakes_partlayout.c): SV_TablesFit answers what a test sets and keeps what it was asked.
//
// Partitions (function, partition, case):
//
//   SV_PartLayoutRegister   the name and both functions                                            registered
//   SV_PartLayoutUsed       false before a lookup of the name, true after                          used
//   the limits              the engine's part bits and real limits are the header's                limits
//   SetLayout               NOT_NOW after Spawned with every other argument bad; open again at the   window
//                           next Begin
//                           BAD_LAYOUT 0, 256, -1, INT_MIN, INT_MAX, with a bad count and NULL     bad_layout
//                           groups too (before BAD_VALUE)
//                           BAD_VALUE: count -1, 11, INT_MAX; NULL with count 1; a value each     bad_value
//                           member's rule refuses, in the first and in the last group; parts two
//                           groups name; before NO_ROOM (the budget not asked)
//                           NO_ROOM: the budget asked with sizes NULL, the table's entries and     no_room
//                           bytes with this layout (above the highest, below it); an emptying call
//                           never asks it
//                           OK: values kept bit for bit (-0, a denormal, every range's ends)       values
//                           count 0 with groups or NULL empties; NULL groups with count 0 is OK    empty
//                           a refused call (BAD_VALUE, NO_ROOM) keeps the layout as it was          refused_keeps
//   SetEntity               BAD_ENTITY 0, -1, num_edicts, MAX_EDICTS with num_edicts above it,     entity_statuses
//                           not in use, no game (before BAD_LAYOUT); BAD_LAYOUT 256, -1; OK 0 to
//                           255, a layout not set, outside the window; a refused call keeps
//   SV_PartLayoutEntries    none 0; layout 1: 2; 255: 256; the highest emptied lowers it           entries
//   SV_PartLayoutBegin      every layout and number cleared                                        begin
//   the level               sv cleared for the next level (serial 0): no layout, entries 0, no     next_level
//                           number, until the next Begin
//   SV_PartLayoutSweep      an entity not in use loses its number, one in use keeps it; the count   sweep
//                           kept through a second set, a 0 and a 0 of one without
//                           nothing read when no entity carries one                                sweep_none
//                           with num_edicts above MAX_EDICTS, up to MAX_EDICTS - 1 only            sweep_cap
//   SV_PartLayout,          0, -1, 256: none; SV_EntityPartLayout -1, MAX_EDICTS: 0; 0 and         lookup_edges
//   SV_EntityPartLayout     MAX_EDICTS - 1 by what was set
#include <limits.h>

#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_part_layout.h"

#define TEST_EDICTS		8		// the fake game's num_edicts in most tests
#define TEST_UNUSED		5		// an entity below it that is not in use

extern qboolean	fake_tables_fit;	// fakes_partlayout.c
extern int		fake_fit_calls;
extern qboolean	fake_fit_sizes;
extern int64_t	fake_fit_entries;
extern int64_t	fake_fit_bytes;

game_export_t			*ge;
server_t				sv;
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
static const kp_part_layout_draft1_t *Load (void)
{
	static qboolean	registered;
	const void		*table;

	if (!registered)
		SV_PartLayoutRegister ();
	registered = true;
	fake_game_extension_entry = SetGameExtensions;
	SV_GameExtensionsInit ();
	table = Lookup (KP_PART_LAYOUT_DRAFT1);
	SV_GameExtensionsInit ();
	return table;
}

// a game of num_edicts edicts, every one in use but TEST_UNUSED, at a new level's SpawnEntities (the window open, the
// budget answering yes); the table
static const kp_part_layout_draft1_t *Start (int num_edicts)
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
	fake_tables_fit = true;
	fake_fit_calls = 0;
	sv.lev++;
	SV_PartLayoutBegin ();
	return Load ();
}

// a valid group holding parts: turned by the direction within clamps, at fixed frame 1
static kp_part_group_draft1_t Group (uint32_t parts)
{
	kp_part_group_draft1_t	g;

	memset (&g, 0, sizeof(g));
	g.parts = parts;
	g.turn = KP_PART_LAYOUT_TURN_DIRECTION;
	g.yaw_factor = g.pitch_factor = 1;
	g.yaw_min = -60;
	g.yaw_max = 60;
	g.pitch_min = -45;
	g.pitch_max = 45;
	g.pivot[2] = 24;
	g.offset[0] = 8;
	g.frame_rule = KP_PART_LAYOUT_FRAME_FIXED;
	g.frame = 1;
	return g;
}

// a float's bits
static uint32_t Bits (float f)
{
	uint32_t	u;

	memcpy (&u, &f, sizeof(u));
	return u;
}

// whether a float has b's bits
static qboolean SameBits (float a, float b)
{
	return Bits (a) == Bits (b);
}

// whether the engine's group holds the library's, every member bit for bit
static qboolean Same (const kp_part_group_draft1_t *in, const partgroup_t *g)
{
	int		i;

	if (g->parts != in->parts || g->turn != in->turn || g->frame_rule != in->frame_rule || g->frame != in->frame)
		return false;
	if (!SameBits (g->yaw_factor, in->yaw_factor) || !SameBits (g->pitch_factor, in->pitch_factor)
		|| !SameBits (g->yaw_min, in->yaw_min) || !SameBits (g->yaw_max, in->yaw_max)
		|| !SameBits (g->pitch_min, in->pitch_min) || !SameBits (g->pitch_max, in->pitch_max))
		return false;
	for (i = 0; i < 3; i++)
		if (!SameBits (g->pivot[i], in->pivot[i]) || !SameBits (g->offset[i], in->offset[i]))
			return false;
	return true;
}

// layout holds the count groups at in (none for count 0)
static void CheckLayout (int layout, const kp_part_group_draft1_t *in, int count)
{
	const partgroup_t	*g;
	int					n = 99, i;

	g = SV_PartLayout (layout, &n);
	TEST_CHECK_ (n == count, "layout %d: %d groups, not %d", layout, n, count);
	TEST_CHECK_ ((g != NULL) == (count > 0), "layout %d: groups %s", layout, g ? "given" : "NULL");
	for (i = 0; g && i < count && i < n; i++)
		TEST_CHECK_ (Same (&in[i], &g[i]), "layout %d group %d", layout, i);
}

// the extension is registered under its name, with both functions
static void test_registered (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);

	TEST_CHECK (Lookup ("KP_DRAFT_PART_LAYOUT_1") == t);
	TEST_CHECK (t && t->SetLayout && t->SetEntity);
}

// the level declares the field once the library has looked the name up
static void test_used (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);

	TEST_CHECK (!SV_PartLayoutUsed ());
	TEST_CHECK (Lookup ("KP_DRAFT_PART_LAYOUT_2") == NULL);
	TEST_CHECK (!SV_PartLayoutUsed ());
	TEST_CHECK (Lookup (KP_PART_LAYOUT_DRAFT1) == t);
	TEST_CHECK (SV_PartLayoutUsed ());
}

// the engine's record gives the header's numbers: the part bits and the real limits here, the integer constants at
// compile time in sv_partlayout.c
static void test_limits (void)
{
	int		n;

	for (n = 0; n < 8; n++)
		TEST_CHECK_ (KP_PART_LAYOUT_PART (n) == 1u << n, "part %d", n);
	TEST_CHECK (PL_PART_MODEL == KP_PART_LAYOUT_MODEL && PL_PART_ATTACHED == KP_PART_LAYOUT_ATTACHED);
	TEST_CHECK (PL_PART_ALL == (1u << PL_PART_BITS) - 1);
	TEST_CHECK (Bits (PL_MAX_FACTOR) == Bits (KP_PART_LAYOUT_MAX_FACTOR));
	TEST_CHECK (Bits (PL_MAX_LENGTH) == Bits (KP_PART_LAYOUT_MAX_LENGTH));
	TEST_CHECK (PL_TABLE_ENTRIES == KP_PART_LAYOUT_MAX + 1);
	TEST_CHECK (PL_GROUP_TEXT == 128 && PL_TEXT_MAX == 1280);
}

// SetLayout only within the level's SpawnEntities: NOT_NOW first, whatever else the call gets wrong; the next level's
// Begin opens the window again
static void test_window (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);
	kp_part_group_draft1_t			g = Group (1);

	SV_PartLayoutSpawned ();
	TEST_CHECK (t->SetLayout (1, &g, 1) == KP_PART_LAYOUT_NOT_NOW);
	TEST_CHECK (t->SetLayout (0, NULL, KP_PART_LAYOUT_GROUPS + 1) == KP_PART_LAYOUT_NOT_NOW);
	fake_tables_fit = false;
	TEST_CHECK (t->SetLayout (1, &g, 1) == KP_PART_LAYOUT_NOT_NOW);
	TEST_CHECK (fake_fit_calls == 0);
	CheckLayout (1, NULL, 0);
	fake_tables_fit = true;
	sv.lev++;
	SV_PartLayoutBegin ();
	TEST_CHECK (t->SetLayout (1, &g, 1) == KP_PART_LAYOUT_OK);
	CheckLayout (1, &g, 1);
}

// a layout number outside 1 to 255, before the count and the groups
static void test_bad_layout (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);
	static const int32_t			bad[] = { 0, KP_PART_LAYOUT_MAX + 1, -1, INT32_MIN, INT32_MAX };
	kp_part_group_draft1_t			g = Group (1);
	size_t							i;

	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		TEST_CHECK_ (t->SetLayout (bad[i], &g, 1) == KP_PART_LAYOUT_BAD_LAYOUT, "layout %d", bad[i]);
		TEST_CHECK_ (t->SetLayout (bad[i], NULL, 1) == KP_PART_LAYOUT_BAD_LAYOUT, "layout %d, NULL", bad[i]);
		TEST_CHECK_ (t->SetLayout (bad[i], &g, -1) == KP_PART_LAYOUT_BAD_LAYOUT, "layout %d, count -1", bad[i]);
	}
	TEST_CHECK (SV_PartLayoutEntries () == 0 && fake_fit_calls == 0);
}

// a member of a group set to a value its rule refuses
typedef struct
{
	size_t		offset;
	qboolean	real;
	float		value;		// for a real
	uint32_t	word;		// for an integer
} badmember_t;

static const badmember_t	bad_members[] =
{
	{ offsetof (kp_part_group_draft1_t, parts), false, 0, 0 },
	{ offsetof (kp_part_group_draft1_t, parts), false, 0, 0x400 },
	{ offsetof (kp_part_group_draft1_t, turn), false, 0, 2 },
	{ offsetof (kp_part_group_draft1_t, yaw_factor), true, NAN, 0 },
	{ offsetof (kp_part_group_draft1_t, pitch_factor), true, 16.5f, 0 },
	{ offsetof (kp_part_group_draft1_t, yaw_min), true, -181, 0 },
	{ offsetof (kp_part_group_draft1_t, yaw_max), true, INFINITY, 0 },
	{ offsetof (kp_part_group_draft1_t, pitch_min), true, -91, 0 },
	{ offsetof (kp_part_group_draft1_t, pitch_max), true, 91, 0 },
	{ offsetof (kp_part_group_draft1_t, pitch_min), true, 46, 0 },		// above its max
	{ offsetof (kp_part_group_draft1_t, pivot), true, 4097, 0 },
	{ offsetof (kp_part_group_draft1_t, pivot) + sizeof(float), true, -INFINITY, 0 },
	{ offsetof (kp_part_group_draft1_t, pivot) + 2 * sizeof(float), true, NAN, 0 },
	{ offsetof (kp_part_group_draft1_t, offset), true, NAN, 0 },
	{ offsetof (kp_part_group_draft1_t, offset) + sizeof(float), true, -4097, 0 },
	{ offsetof (kp_part_group_draft1_t, offset) + 2 * sizeof(float), true, 4097, 0 },
	{ offsetof (kp_part_group_draft1_t, frame_rule), false, 0, 2 },
	{ offsetof (kp_part_group_draft1_t, frame), false, 0, 65536 }
};

// BAD_VALUE: the count, NULL groups, and each member's rule, in the first group and in the last of ten (so every member
// reaches the rule as the library gave it); parts two groups name; all before the budget is asked
static void test_bad_value (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);
	kp_part_group_draft1_t			g[KP_PART_LAYOUT_GROUPS + 1];
	size_t							i;
	int								at, n;

	for (n = 0; n < KP_PART_LAYOUT_GROUPS + 1; n++)
		g[n] = Group (1u << (n % PL_PART_BITS));
	fake_tables_fit = false;
	TEST_CHECK (t->SetLayout (1, g, -1) == KP_PART_LAYOUT_BAD_VALUE);
	TEST_CHECK (t->SetLayout (1, g, KP_PART_LAYOUT_GROUPS + 1) == KP_PART_LAYOUT_BAD_VALUE);
	TEST_CHECK (t->SetLayout (1, g, INT32_MAX) == KP_PART_LAYOUT_BAD_VALUE);
	TEST_CHECK (t->SetLayout (1, NULL, 1) == KP_PART_LAYOUT_BAD_VALUE);
	for (at = 0; at < KP_PART_LAYOUT_GROUPS; at += KP_PART_LAYOUT_GROUPS - 1)
		for (i = 0; i < sizeof(bad_members) / sizeof(bad_members[0]); i++)
		{
			g[at] = Group (1u << at);
			memcpy ((byte *)&g[at] + bad_members[i].offset, bad_members[i].real ? (const void *)&bad_members[i].value
				: (const void *)&bad_members[i].word, sizeof(uint32_t));
			TEST_CHECK_ (t->SetLayout (1, g, KP_PART_LAYOUT_GROUPS) == KP_PART_LAYOUT_BAD_VALUE,
				"group %d, member %d", at, (int)i);
			g[at] = Group (1u << at);
		}
	g[1].parts |= 1u << 4;
	TEST_CHECK (t->SetLayout (1, g, 5) == KP_PART_LAYOUT_BAD_VALUE);
	TEST_CHECK (fake_fit_calls == 0);
	CheckLayout (1, NULL, 0);
	g[1] = Group (1u << 1);
	TEST_CHECK (t->SetLayout (1, g, KP_PART_LAYOUT_GROUPS) == KP_PART_LAYOUT_NO_ROOM);
	fake_tables_fit = true;
	TEST_CHECK (t->SetLayout (1, g, KP_PART_LAYOUT_GROUPS) == KP_PART_LAYOUT_OK);
	CheckLayout (1, g, KP_PART_LAYOUT_GROUPS);
}

// the budget, last: asked with the resource tables as they are (sizes NULL), the layouts' table's entries and bytes
// with this layout in place of what it held
static void test_no_room (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);
	kp_part_group_draft1_t			g[2] = { Group (1), Group (2) };

	TEST_CHECK (t->SetLayout (7, g, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (fake_fit_calls == 1 && !fake_fit_sizes && fake_fit_entries == 8 && fake_fit_bytes == 128);
	fake_tables_fit = false;
	TEST_CHECK (t->SetLayout (3, g, 2) == KP_PART_LAYOUT_NO_ROOM);		// below the highest
	TEST_CHECK (fake_fit_calls == 2 && !fake_fit_sizes && fake_fit_entries == 8 && fake_fit_bytes == 3 * 128);
	TEST_CHECK (t->SetLayout (KP_PART_LAYOUT_MAX, g, 2) == KP_PART_LAYOUT_NO_ROOM);		// above it
	TEST_CHECK (fake_fit_entries == 256 && fake_fit_bytes == 3 * 128);
	TEST_CHECK (t->SetLayout (7, g, 2) == KP_PART_LAYOUT_NO_ROOM);		// in place of what it held
	TEST_CHECK (fake_fit_entries == 8 && fake_fit_bytes == 2 * 128);
	CheckLayout (3, NULL, 0);
	CheckLayout (KP_PART_LAYOUT_MAX, NULL, 0);
	CheckLayout (7, g, 1);
	TEST_CHECK (SV_PartLayoutEntries () == 8);
	fake_tables_fit = true;
	TEST_CHECK (t->SetLayout (3, g, 2) == KP_PART_LAYOUT_OK);
	TEST_CHECK (fake_fit_calls == 5 && fake_fit_entries == 8 && fake_fit_bytes == 3 * 128);
	TEST_CHECK (t->SetLayout (7, NULL, 0) == KP_PART_LAYOUT_OK);		// the highest emptied: the budget not asked
	TEST_CHECK (fake_fit_calls == 5);
	TEST_CHECK (SV_PartLayoutEntries () == 4);
	fake_tables_fit = false;
	TEST_CHECK (t->SetLayout (3, g, 0) == KP_PART_LAYOUT_OK);		// emptying is never refused for room
	TEST_CHECK (fake_fit_calls == 5);
	CheckLayout (3, NULL, 0);
	TEST_CHECK (SV_PartLayoutEntries () == 0);
	fake_tables_fit = true;
}

// the groups are kept as given, every value bit for bit: -0, a denormal and each range's ends
static void test_values (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);
	kp_part_group_draft1_t			g[3] = { Group (KP_PART_LAYOUT_PART (0) | KP_PART_LAYOUT_PART (7)),
		Group (KP_PART_LAYOUT_MODEL), Group (KP_PART_LAYOUT_ATTACHED) };

	g[0].turn = KP_PART_LAYOUT_TURN_ENTITY;
	g[0].yaw_factor = -16;
	g[0].pitch_factor = 16;
	g[0].yaw_min = -180;
	g[0].yaw_max = 180;
	g[0].pitch_min = -90;
	g[0].pitch_max = 90;
	g[0].pivot[0] = -4096;
	g[0].pivot[1] = 4096;
	g[0].pivot[2] = -0.0f;
	g[0].frame_rule = KP_PART_LAYOUT_FRAME_ENTITY;
	g[0].frame = KP_PART_LAYOUT_MAX_FRAME;
	g[1].offset[0] = 1e-40f;		// a denormal
	g[1].offset[1] = -1e-40f;
	g[1].offset[2] = 0.1f;
	g[1].yaw_factor = -0.0f;
	g[1].yaw_min = g[1].yaw_max = 33.3f;	// a clamp of no width
	g[2].parts = KP_PART_LAYOUT_ATTACHED | KP_PART_LAYOUT_PART (3);
	g[2].frame = 0;
	TEST_CHECK (t->SetLayout (KP_PART_LAYOUT_MAX, g, 3) == KP_PART_LAYOUT_OK);
	CheckLayout (KP_PART_LAYOUT_MAX, g, 3);
	TEST_CHECK (t->SetLayout (1, g + 1, 1) == KP_PART_LAYOUT_OK);
	CheckLayout (1, g + 1, 1);
	CheckLayout (KP_PART_LAYOUT_MAX, g, 3);
}

// count 0 empties a layout, with groups or NULL; emptying one not set is OK too
static void test_empty (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);
	kp_part_group_draft1_t			g = Group (1);

	TEST_CHECK (t->SetLayout (2, NULL, 0) == KP_PART_LAYOUT_OK);
	CheckLayout (2, NULL, 0);
	TEST_CHECK (SV_PartLayoutEntries () == 0);
	TEST_CHECK (t->SetLayout (2, &g, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetLayout (2, &g, 0) == KP_PART_LAYOUT_OK);
	CheckLayout (2, NULL, 0);
	TEST_CHECK (t->SetLayout (2, &g, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetLayout (2, NULL, 0) == KP_PART_LAYOUT_OK);
	CheckLayout (2, NULL, 0);
	TEST_CHECK (SV_PartLayoutEntries () == 0);
}

// a refused call changes nothing: the layout keeps the groups it had
static void test_refused_keeps (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);
	kp_part_group_draft1_t			g[2] = { Group (1), Group (2) }, bad[2] = { Group (4), Group (4) };

	TEST_CHECK (t->SetLayout (4, g, 2) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetLayout (4, bad, 2) == KP_PART_LAYOUT_BAD_VALUE);
	CheckLayout (4, g, 2);
	TEST_CHECK (t->SetLayout (4, NULL, 1) == KP_PART_LAYOUT_BAD_VALUE);
	CheckLayout (4, g, 2);
	fake_tables_fit = false;
	TEST_CHECK (t->SetLayout (4, bad, 1) == KP_PART_LAYOUT_NO_ROOM);
	CheckLayout (4, g, 2);
	TEST_CHECK (SV_PartLayoutEntries () == 5);
}

// SetEntity: the entity first, then the layout number; any number from 0 to 255, set or not, at any time of the level
static void test_entity_statuses (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);
	static const int	bad[] = { 0, -1, TEST_EDICTS, TEST_UNUSED, MAX_EDICTS, MAX_EDICTS + 1 };
	size_t				i;

	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		test_ge.num_edicts = bad[i] >= MAX_EDICTS ? MAX_EDICTS + 2 : TEST_EDICTS;
		TEST_CHECK_ (t->SetEntity (bad[i], 1) == KP_PART_LAYOUT_BAD_ENTITY, "entity %d", bad[i]);
		TEST_CHECK_ (t->SetEntity (bad[i], -1) == KP_PART_LAYOUT_BAD_ENTITY, "entity %d, layout -1", bad[i]);
	}
	test_ge.num_edicts = TEST_EDICTS;
	TEST_CHECK (t->SetEntity (2, KP_PART_LAYOUT_MAX + 1) == KP_PART_LAYOUT_BAD_LAYOUT);
	TEST_CHECK (t->SetEntity (2, -1) == KP_PART_LAYOUT_BAD_LAYOUT);
	TEST_CHECK (t->SetEntity (2, INT32_MIN) == KP_PART_LAYOUT_BAD_LAYOUT);
	TEST_CHECK (SV_EntityPartLayout (2) == 0);
	SV_PartLayoutSpawned ();
	TEST_CHECK (t->SetEntity (2, KP_PART_LAYOUT_MAX) == KP_PART_LAYOUT_OK);		// not set
	TEST_CHECK (SV_EntityPartLayout (2) == KP_PART_LAYOUT_MAX);
	TEST_CHECK (t->SetEntity (2, 256) == KP_PART_LAYOUT_BAD_LAYOUT);
	TEST_CHECK (SV_EntityPartLayout (2) == KP_PART_LAYOUT_MAX);
	TEST_CHECK (t->SetEntity (2, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (SV_EntityPartLayout (2) == 1);
	TEST_CHECK (t->SetEntity (2, 0) == KP_PART_LAYOUT_OK);
	TEST_CHECK (SV_EntityPartLayout (2) == 0);
	TEST_CHECK (t->SetEntity (TEST_EDICTS - 1, 9) == KP_PART_LAYOUT_OK);
	test_ge.edicts = NULL;		// no game running: no edicts
	TEST_CHECK (t->SetEntity (TEST_EDICTS - 1, 0) == KP_PART_LAYOUT_BAD_ENTITY);
	ge = NULL;
	TEST_CHECK (t->SetEntity (TEST_EDICTS - 1, 0) == KP_PART_LAYOUT_BAD_ENTITY);
	SV_PartLayoutSweep ();
	TEST_CHECK (SV_EntityPartLayout (TEST_EDICTS - 1) == 9);
}

// the table's entries: one more than the highest layout set, 0 for none; emptying the highest lowers it to the next
static void test_entries (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);
	kp_part_group_draft1_t			g = Group (1);

	TEST_CHECK (SV_PartLayoutEntries () == 0);
	TEST_CHECK (t->SetLayout (1, &g, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (SV_PartLayoutEntries () == 2);
	TEST_CHECK (t->SetLayout (KP_PART_LAYOUT_MAX, &g, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (SV_PartLayoutEntries () == 256);
	TEST_CHECK (t->SetLayout (9, &g, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetLayout (KP_PART_LAYOUT_MAX, NULL, 0) == KP_PART_LAYOUT_OK);
	TEST_CHECK (SV_PartLayoutEntries () == 10);
	TEST_CHECK (t->SetLayout (9, NULL, 0) == KP_PART_LAYOUT_OK);
	TEST_CHECK (SV_PartLayoutEntries () == 2);
	TEST_CHECK (t->SetLayout (1, NULL, 0) == KP_PART_LAYOUT_OK);
	TEST_CHECK (SV_PartLayoutEntries () == 0);
}

// a level starts with no layout and no entity's number
static void test_begin (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);
	kp_part_group_draft1_t			g = Group (1);

	TEST_CHECK (t->SetLayout (3, &g, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetEntity (1, 3) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetEntity (TEST_EDICTS - 1, 3) == KP_PART_LAYOUT_OK);
	SV_PartLayoutSpawned ();
	SV_PartLayoutBegin ();
	CheckLayout (3, NULL, 0);
	TEST_CHECK (SV_PartLayoutEntries () == 0);
	TEST_CHECK (SV_EntityPartLayout (1) == 0 && SV_EntityPartLayout (TEST_EDICTS - 1) == 0);
	test_edicts[1].inuse = false;
	SV_PartLayoutSweep ();
	TEST_CHECK (SV_EntityPartLayout (1) == 0);
}

// once the next level's server is set up (sv cleared, its serial 0), before that level's Begin: the last level's
// layouts and numbers are none, so the next level's tables are sized without them; its Begin starts anew
static void test_next_level (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);
	kp_part_group_draft1_t			g = Group (1);
	int								lev = sv.lev;

	TEST_CHECK (t->SetLayout (KP_PART_LAYOUT_MAX, &g, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetEntity (2, KP_PART_LAYOUT_MAX) == KP_PART_LAYOUT_OK);
	SV_PartLayoutSpawned ();
	sv.lev = 0;
	TEST_CHECK (SV_PartLayoutEntries () == 0);
	CheckLayout (KP_PART_LAYOUT_MAX, NULL, 0);
	TEST_CHECK (SV_EntityPartLayout (2) == 0);
	sv.lev = lev;		// the same level's: as it was
	TEST_CHECK (SV_PartLayoutEntries () == 256);
	TEST_CHECK (SV_EntityPartLayout (2) == KP_PART_LAYOUT_MAX);
	sv.lev = lev + 1;
	SV_PartLayoutBegin ();
	TEST_CHECK (SV_PartLayoutEntries () == 0 && SV_EntityPartLayout (2) == 0);
}

// after the library's frame, an entity not in use loses its number and one in use keeps it; a second set, a 0 and a 0
// of an entity without one keep the count of those with one right, so the sweep still finds them
static void test_sweep (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);

	TEST_CHECK (t->SetEntity (2, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetEntity (2, 4) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetEntity (3, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetEntity (3, 0) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetEntity (3, 0) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetEntity (4, 0) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetEntity (TEST_EDICTS - 1, 2) == KP_PART_LAYOUT_OK);
	test_edicts[TEST_EDICTS - 1].inuse = false;
	SV_PartLayoutSweep ();
	TEST_CHECK (SV_EntityPartLayout (2) == 4);
	TEST_CHECK (SV_EntityPartLayout (TEST_EDICTS - 1) == 0);
	test_edicts[2].inuse = false;
	SV_PartLayoutSweep ();
	TEST_CHECK (SV_EntityPartLayout (2) == 0);
	test_edicts[2].inuse = true;		// the number used again: it has none
	TEST_CHECK (SV_EntityPartLayout (2) == 0);
}

// with no entity carrying a number the sweep reads no edict: the game here has one edict and claims more (a read past
// it is one a sanitizer sees)
static void test_sweep_none (void)
{
	const kp_part_layout_draft1_t	*t = Start (TEST_EDICTS);
	edict_t							*one = calloc (1, sizeof(edict_t));

	TEST_ASSERT (one != NULL);
	TEST_CHECK (t->SetEntity (2, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetEntity (2, 0) == KP_PART_LAYOUT_OK);
	test_ge.edicts = one;
	test_ge.num_edicts = MAX_EDICTS + 2;
	SV_PartLayoutSweep ();
	test_ge.edicts = test_edicts;
	free (one);
}

// with num_edicts above MAX_EDICTS the sweep reads the edicts up to MAX_EDICTS - 1 only (the fake game has no more)
static void test_sweep_cap (void)
{
	const kp_part_layout_draft1_t	*t = Start (MAX_EDICTS + 2);

	TEST_CHECK (t->SetEntity (MAX_EDICTS - 2, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetEntity (MAX_EDICTS - 1, 1) == KP_PART_LAYOUT_OK);
	test_edicts[MAX_EDICTS - 1].inuse = false;
	SV_PartLayoutSweep ();
	TEST_CHECK (SV_EntityPartLayout (MAX_EDICTS - 2) == 1);
	TEST_CHECK (SV_EntityPartLayout (MAX_EDICTS - 1) == 0);
}

// the queries outside their ranges answer none; the ends of the entity range by what was set
static void test_lookup_edges (void)
{
	const kp_part_layout_draft1_t	*t = Start (MAX_EDICTS + 2);
	kp_part_group_draft1_t			g = Group (1);

	TEST_CHECK (t->SetLayout (1, &g, 1) == KP_PART_LAYOUT_OK);
	TEST_CHECK (t->SetLayout (KP_PART_LAYOUT_MAX, &g, 1) == KP_PART_LAYOUT_OK);
	CheckLayout (0, NULL, 0);
	CheckLayout (-1, NULL, 0);
	CheckLayout (KP_PART_LAYOUT_MAX + 1, NULL, 0);
	CheckLayout (INT_MIN, NULL, 0);
	CheckLayout (KP_PART_LAYOUT_MAX, &g, 1);
	TEST_CHECK (t->SetEntity (MAX_EDICTS - 1, 7) == KP_PART_LAYOUT_OK);
	TEST_CHECK (SV_EntityPartLayout (-1) == 0);
	TEST_CHECK (SV_EntityPartLayout (0) == 0);
	TEST_CHECK (SV_EntityPartLayout (MAX_EDICTS - 1) == 7);
	TEST_CHECK (SV_EntityPartLayout (MAX_EDICTS) == 0);
	TEST_CHECK (SV_EntityPartLayout (INT_MAX) == 0);
}

TEST_LIST =
{
	{ "registered", test_registered },
	{ "used", test_used },
	{ "limits", test_limits },
	{ "window", test_window },
	{ "bad_layout", test_bad_layout },
	{ "bad_value", test_bad_value },
	{ "no_room", test_no_room },
	{ "values", test_values },
	{ "empty", test_empty },
	{ "refused_keeps", test_refused_keeps },
	{ "entity_statuses", test_entity_statuses },
	{ "entries", test_entries },
	{ "begin", test_begin },
	{ "next_level", test_next_level },
	{ "sweep", test_sweep },
	{ "sweep_none", test_sweep_none },
	{ "sweep_cap", test_sweep_cap },
	{ "lookup_edges", test_lookup_edges },
	{ NULL, NULL }
};
