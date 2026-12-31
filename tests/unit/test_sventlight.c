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
// unit tests of the light calls of KP_DRAFT_ENTITY_1 (server/sv_entlight.c, game/kp_entity.h), called directly
// (unit.sventity tests the table that holds them), with the server's own entity check (SV_LibraryEntity, sv_ext.c) and
// the light's rule and texts (qcommon/kplight.c). The game library is a fake: ge points at a game of MAX_EDICTS edicts
// whose num_edicts each test sets. Each test is a level of its own (sv.lev one more, then SV_EntityLightBegin, as
// SV_SpawnEntities does). The level's KPNP table budget, the part layouts' table and zone memory are fakes
// (fakes_entlight.c): SV_TablesFit answers what a test sets and keeps what it was asked.
//
// Partitions (function, partition, case):
//
//   SV_LightDefine          BAD_TIME after Spawned and after Shutdown, with every other argument     window
//                           bad; open again at the next Begin
//                           BAD_LIGHT 0, 256, -1, INT_MIN, INT_MAX, with NULL and bad text too       bad_light
//                           BAD_VALUE: NULL; not blocks (unclosed, outside, "{}"); a key twice, an    bad_value
//                           unknown key, a map's key, not a number, each range the rule refuses, a
//                           cookie with "..", 65 pairs, a word of 128 characters; in the last of 257
//                           blocks (before NO_ROOM); the budget not asked
//                           the developer line: the block and the key, once a call                   refusal_line
//                           NO_ROOM: the budget asked with sizes NULL, the lights' entries and bytes  no_room
//                           with this number's, plus the layouts' entries and bytes; an emptying
//                           call never asks it
//                           NO_ROOM for an entry past KL_ENTRY_MAX: 255 lights at the bound taken,    entry_bound
//                           256 and 254 with a cookie refused, without asking the budget
//                           OK: every key's value kept, intensity in the colour, the defaults        values
//                           "", space and a comment empty a number; empty one not defined            empty
//                           a refused call (BAD_VALUE, NO_ROOM) keeps the lights; a replaced         refused_keeps
//                           number's memory freed
//   SV_LightSet             BAD_ENTITY 0, -1, num_edicts, not in use, MAX_EDICTS, no game (before    entity_statuses
//                           BAD_LIGHT); BAD_LIGHT 256, -1, INT_MIN; OK 0 to 255, not defined, outside
//                           the window
//   SV_EntityLightEntries,  none 0; light 1: 2; 255: 256; the highest emptied lowers it; the         entries
//   SV_EntityLightLongest,  longest entry and the sum of the entries' bytes
//   SV_EntityLightTableBytes
//   SV_EntityLightBegin     every light and number cleared, the memory freed                         begin
//   SV_EntityLightShutdown  everything cleared and freed (the game's text too), the window closed    shutdown
//   SV_EntityLightNumbersClear  every number cleared; lights and the closed window kept              numbers_clear
//   the level               sv cleared for the next level (serial 0): none until the next Begin      next_level
//   SV_EntityLightDrop      the entity's number dropped, the others' kept                            drop
//   SV_EntityLights,        0, -1, 256, INT_MIN: none; SV_EntityLight -1, MAX_EDICTS, INT_MAX: 0;    lookup_edges
//   SV_EntityLight          0 and MAX_EDICTS - 1 by what was set
//   SV_EntityLightGameText  no kp_light: the same text, no copy; NULL and a text that is not blocks:  game_text_same
//                           as given
//                           kp_light blocks (first, middle, last, quoted, after a comment, of 65      game_text_lights
//                           pairs) blanked in a copy, every other byte kept; a classname given
//                           as another key's value kept; the copy replaced by the next call and
//                           freed at the next Begin
#include <limits.h>

#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../server/sv_entity.h"

#define TEST_EDICTS		8		// the fake game's num_edicts in most tests
#define TEST_UNUSED		5		// an entity below it that is not in use
#define TEST_BLOCK		"{ } "	// a block of LightDefine's text: a light of the defaults, KL_TEXT_MIN bytes on the wire

extern qboolean	fake_tables_fit;	// fakes_entlight.c
extern int		fake_fit_calls;
extern qboolean	fake_fit_sizes;
extern int64_t	fake_fit_entries;
extern int64_t	fake_fit_bytes;
extern int		fake_layout_entries;
extern int64_t	fake_layout_bytes;
extern int		fake_zone_blocks;

game_export_t			*ge;
server_t				sv;
static game_export_t	test_ge;
static edict_t			*test_edicts;		// MAX_EDICTS of them

qboolean SV_GameLoaded (void)
{
	return ge != NULL;
}

// a game of num_edicts edicts, every one in use but TEST_UNUSED, at a new level's SpawnEntities (the window open, the
// budget answering yes, the layouts' table empty)
static void Start (int num_edicts)
{
	int		e;

	Fake_Reset ();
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
	fake_layout_entries = 0;
	fake_layout_bytes = 0;
	sv.lev++;
	SV_EntityLightBegin ();
	TEST_CHECK_ (fake_zone_blocks == 0, "%d blocks held at a level's start", fake_zone_blocks);
}

// count blocks of the defaults, then tail; the text is the caller's to free
static char *Blocks (int count, const char *tail)
{
	size_t	block = strlen (TEST_BLOCK);
	char	*text = malloc ((size_t)count * block + strlen (tail) + 1), *at = text;
	int		i;

	TEST_ASSERT (text != NULL);
	for (i = 0; i < count; i++, at += block)
		strcpy (at, TEST_BLOCK);
	strcpy (at, tail);
	return text;
}

// LightDefine of count blocks of the defaults, then tail
static int DefineBlocks (int light, int count, const char *tail)
{
	char	*text = Blocks (count, tail);
	int		status = SV_LightDefine (light, text);

	free (text);
	return status;
}

// light holds count lights (none for count 0)
static void CheckCount (int light, int count)
{
	const kplight_t	*l;
	int				n = 99;

	l = SV_EntityLights (light, &n);
	TEST_CHECK_ (n == count, "light %d: %d lights, not %d", light, n, count);
	TEST_CHECK_ ((l != NULL) == (count > 0), "light %d: lights %s", light, l ? "given" : "NULL");
}

static qboolean Same3 (const vec3_t v, float x, float y, float z)
{
	return v[0] == x && v[1] == y && v[2] == z;
}

// LightDefine only within the level's SpawnEntities: BAD_TIME first, whatever else the call gets wrong; the next
// level's Begin opens the window again
static void test_window (void)
{
	Start (TEST_EDICTS);
	SV_EntityLightSpawned ();
	fake_tables_fit = false;
	TEST_CHECK (SV_LightDefine (1, TEST_BLOCK) == KP_ENTITY_BAD_TIME);
	TEST_CHECK (SV_LightDefine (0, NULL) == KP_ENTITY_BAD_TIME);
	TEST_CHECK (SV_LightDefine (KP_ENTITY_LIGHT_MAX + 1, "{") == KP_ENTITY_BAD_TIME);
	TEST_CHECK (fake_fit_calls == 0);
	CheckCount (1, 0);
	fake_tables_fit = true;
	sv.lev++;
	SV_EntityLightBegin ();
	TEST_CHECK (SV_LightDefine (1, TEST_BLOCK) == KP_ENTITY_OK);
	CheckCount (1, 1);
	SV_EntityLightShutdown ();
	TEST_CHECK (SV_LightDefine (1, TEST_BLOCK) == KP_ENTITY_BAD_TIME);
	TEST_CHECK (fake_zone_blocks == 0);
}

// a light number outside 1 to 255, before the text
static void test_bad_light (void)
{
	static const int32_t	bad[] = { 0, KP_ENTITY_LIGHT_MAX + 1, -1, INT32_MIN, INT32_MAX };
	size_t					i;

	Start (TEST_EDICTS);
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		TEST_CHECK_ (SV_LightDefine (bad[i], TEST_BLOCK) == KP_ENTITY_BAD_LIGHT, "light %d", bad[i]);
		TEST_CHECK_ (SV_LightDefine (bad[i], NULL) == KP_ENTITY_BAD_LIGHT, "light %d, NULL", bad[i]);
		TEST_CHECK_ (SV_LightDefine (bad[i], "{ range far }") == KP_ENTITY_BAD_LIGHT, "light %d, bad text", bad[i]);
	}
	TEST_CHECK (SV_EntityLightEntries () == 0 && fake_fit_calls == 0 && fake_zone_blocks == 0);
	TEST_CHECK (fake_log[0] == 0);
}

// the texts LightDefine refuses: one for each kind of refusal of the header's rules
static const char *const bad_texts[] =
{
	"{ kind spot",
	"kind spot",
	"{ } x",
	"{}",
	"{ kind spot kind point }",
	"{ brightness 2 }",
	"{ origin \"0 0 0\" }",
	"{ range far }",
	"{ range \"300 1\" }",
	"{ range 65537 }",
	"{ range 0.5 }",
	"{ kind spot cone 171 }",
	"{ kind spot cone 40 cone_inner 41 }",
	"{ color \"1 1 16.5\" }",
	"{ intensity 16.5 }",
	"{ color \"8 1 1\" intensity 2.5 }",
	"{ shadows 2 }",
	"{ nearclip 301 }",
	"{ beam -1 }",
	"{ flare 17 }",
	"{ flare_size 1025 }",
	"{ flare_offset \"0 0 4097\" }",
	"{ style 256 }",
	"{ cookie pics/../lens.png }",
	"{ cookie c:lens.png }",
	"{ cookie /pics/lens.png }",
	"{ attach \"part 10\" }",
	"{ attach world }",
	"{ offset \"0 -4097 0\" }",
	"{ aim up }",
	"{ converge \"400 40\" }",
	"{ angles \"0 361 0\" }",
	"{ view_offset \"nan 0 0\" }",
	"{ kind sun }"
};

// a block of 65 pairs, KL_MAX_PAIRS + 1, after a good block; the caller frees it
static char *Pairs65 (void)
{
	char	*text = malloc (16 * (KL_MAX_PAIRS + 1) + 16);
	size_t	n;
	int		i;

	TEST_ASSERT (text != NULL);
	n = (size_t)sprintf (text, "%s{", TEST_BLOCK);
	for (i = 0; i <= KL_MAX_PAIRS; i++)
		n += (size_t)sprintf (text + n, " k%d v", i);
	strcpy (text + n, " }");
	return text;
}

// a block whose value is a word of 128 characters, one more than COM_Parse holds
static char *LongWord (void)
{
	char	*text = malloc (MAX_TOKEN_CHARS + 16);

	TEST_ASSERT (text != NULL);
	strcpy (text, "{ cookie ");
	memset (text + 9, 'a', MAX_TOKEN_CHARS);
	strcpy (text + 9 + MAX_TOKEN_CHARS, " }");
	return text;
}

// BAD_VALUE for NULL and each text the rules refuse, also in the last of 257 blocks (which would pass KL_ENTRY_MAX);
// the budget is never asked, and the number keeps the light it had
static void test_bad_value (void)
{
	char	*text;
	size_t	i;

	Start (TEST_EDICTS);
	TEST_CHECK (SV_LightDefine (KP_ENTITY_LIGHT_MAX, TEST_BLOCK) == KP_ENTITY_OK);
	fake_fit_calls = 0;
	fake_tables_fit = false;
	TEST_CHECK (SV_LightDefine (KP_ENTITY_LIGHT_MAX, NULL) == KP_ENTITY_BAD_VALUE);
	for (i = 0; i < sizeof(bad_texts) / sizeof(bad_texts[0]); i++)
		TEST_CHECK_ (SV_LightDefine (KP_ENTITY_LIGHT_MAX, bad_texts[i]) == KP_ENTITY_BAD_VALUE, "%s", bad_texts[i]);
	text = Pairs65 ();
	TEST_CHECK (SV_LightDefine (KP_ENTITY_LIGHT_MAX, text) == KP_ENTITY_BAD_VALUE);
	free (text);
	text = LongWord ();
	TEST_CHECK (SV_LightDefine (KP_ENTITY_LIGHT_MAX, text) == KP_ENTITY_BAD_VALUE);
	free (text);
	TEST_CHECK (DefineBlocks (KP_ENTITY_LIGHT_MAX, KL_TABLE_ENTRIES, "{ range far }") == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (fake_fit_calls == 0);
	CheckCount (KP_ENTITY_LIGHT_MAX, 1);
	TEST_CHECK (SV_EntityLightEntries () == KL_TABLE_ENTRIES && fake_zone_blocks == 1);
}

// a refusal prints one developer line: the light, the block from 1 and the key (or why the block is no light), and
// nothing for the blocks after it
static void test_refusal_line (void)
{
	char	*text;

	Start (TEST_EDICTS);
	TEST_CHECK (SV_LightDefine (9, "{ } { range far } { brightness 2 }") == KP_ENTITY_BAD_VALUE);
	TEST_CHECK_ (!strcmp (fake_log, "LightDefine: light 9, block 2: range is refused\n"), "%s", fake_log);
	Fake_Reset ();
	TEST_CHECK (SV_LightDefine (9, "{ kind spot\ncone 171 }") == KP_ENTITY_BAD_VALUE);
	TEST_CHECK_ (!strcmp (fake_log, "LightDefine: light 9, block 1: cone is refused\n"), "%s", fake_log);
	Fake_Reset ();
	TEST_CHECK (SV_LightDefine (9, "{ brightness 2 }") == KP_ENTITY_BAD_VALUE);
	TEST_CHECK_ (!strcmp (fake_log, "LightDefine: light 9, block 1: brightness is refused\n"), "%s", fake_log);
	Fake_Reset ();
	TEST_CHECK (SV_LightDefine (9, "{ range 1 range 2 }") == KP_ENTITY_BAD_VALUE);
	TEST_CHECK_ (!strcmp (fake_log, "LightDefine: light 9, block 1: a key named twice\n"), "%s", fake_log);
	Fake_Reset ();
	text = Pairs65 ();
	TEST_CHECK (SV_LightDefine (9, text) == KP_ENTITY_BAD_VALUE);
	free (text);
	TEST_CHECK_ (!strcmp (fake_log, "LightDefine: light 9, block 2: more than 64 pairs, or a word of 128 characters or "
		"more\n"), "%s", fake_log);
	Fake_Reset ();
	TEST_CHECK (SV_LightDefine (9, "{ range 1 } {") == KP_ENTITY_BAD_VALUE);
	TEST_CHECK_ (!strcmp (fake_log, "LightDefine: light 9: the text is not blocks of keys and values\n"), "%s",
		fake_log);
	Fake_Reset ();
	TEST_CHECK (SV_LightDefine (9, NULL) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_LightDefine (9, "{ range 20 }") == KP_ENTITY_OK);
	TEST_CHECK (fake_log[0] == 0);
}

// NO_ROOM is checked last. The budget is asked with sizes NULL and with the lights' table as this call would leave it
// (its entries, and its bytes with this number's entry in place of what the number held), plus the part layouts'
// table's entries and bytes, which the same budget holds
static void test_no_room (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (SV_LightDefine (7, TEST_BLOCK) == KP_ENTITY_OK);
	TEST_CHECK (fake_fit_calls == 1 && !fake_fit_sizes && fake_fit_entries == 8 && fake_fit_bytes == KL_TEXT_MIN);
	fake_layout_entries = 11;
	fake_layout_bytes = 1000;
	TEST_CHECK (DefineBlocks (3, 2, "") == KP_ENTITY_OK);		// below the highest
	TEST_CHECK (fake_fit_calls == 2 && !fake_fit_sizes && fake_fit_entries == 8 + 11
		&& fake_fit_bytes == 3 * KL_TEXT_MIN + 1000);
	fake_tables_fit = false;
	TEST_CHECK (DefineBlocks (KP_ENTITY_LIGHT_MAX, 2, "") == KP_ENTITY_NO_ROOM);		// above it
	TEST_CHECK (fake_fit_entries == KL_TABLE_ENTRIES + 11 && fake_fit_bytes == 5 * KL_TEXT_MIN + 1000);
	TEST_CHECK (DefineBlocks (7, 3, "") == KP_ENTITY_NO_ROOM);		// in place of what it held
	TEST_CHECK (fake_fit_entries == 8 + 11 && fake_fit_bytes == 5 * KL_TEXT_MIN + 1000);
	TEST_CHECK (SV_LightDefine (3, "{ cookie pics/a.png }") == KP_ENTITY_NO_ROOM);		// two bytes a character
	TEST_CHECK (fake_fit_bytes == 2 * KL_TEXT_MIN + 2 * 10 + 1000);
	CheckCount (KP_ENTITY_LIGHT_MAX, 0);
	CheckCount (7, 1);
	CheckCount (3, 2);
	TEST_CHECK (SV_EntityLightEntries () == 8 && SV_EntityLightTableBytes () == 3 * KL_TEXT_MIN);
	TEST_CHECK (fake_fit_calls == 5);
	TEST_CHECK (SV_LightDefine (7, "") == KP_ENTITY_OK);		// emptying is never refused for room
	TEST_CHECK (SV_LightDefine (3, " // none\n") == KP_ENTITY_OK);
	TEST_CHECK (fake_fit_calls == 5);
	TEST_CHECK (SV_EntityLightEntries () == 0 && fake_zone_blocks == 0);
}

// a number's own entry is at most KL_ENTRY_MAX bytes, so one TABLESET of it fits the protocol's default message: 255
// lights of the defaults are taken, 256, or 254 and one with a cookie, are NO_ROOM without the budget being asked
static void test_entry_bound (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (KL_ENTRY_MAX == 255 * KL_TEXT_MIN);
	TEST_CHECK (DefineBlocks (1, KL_MAX_NUMBER, "") == KP_ENTITY_OK);
	TEST_CHECK (fake_fit_calls == 1 && fake_fit_bytes == KL_ENTRY_MAX);
	CheckCount (1, KL_MAX_NUMBER);
	TEST_CHECK (SV_EntityLightLongest () == KL_ENTRY_MAX);
	TEST_CHECK (DefineBlocks (2, KL_MAX_NUMBER + 1, "") == KP_ENTITY_NO_ROOM);
	TEST_CHECK (DefineBlocks (2, KL_MAX_NUMBER - 1, "{ cookie a }") == KP_ENTITY_NO_ROOM);
	TEST_CHECK (DefineBlocks (1, KL_MAX_NUMBER + 1, "") == KP_ENTITY_NO_ROOM);
	TEST_CHECK (fake_fit_calls == 1);
	CheckCount (1, KL_MAX_NUMBER);
	CheckCount (2, 0);
	TEST_CHECK (DefineBlocks (2, KL_MAX_NUMBER - 1, "{ }") == KP_ENTITY_OK);
	TEST_CHECK (fake_fit_calls == 2 && fake_fit_entries == 3 && fake_fit_bytes == 2 * (int64_t)KL_ENTRY_MAX);
}

// test_values' first light: every key given, intensity folded into the colour
static void CheckEveryKey (const kplight_t *l)
{
	TEST_CHECK (l->kind == KL_KIND_SPOT && l->flags == (KL_SHADOWS | KL_VIEW));
	TEST_CHECK (Same3 (l->color, 2, 1, 0.5f) && l->range == 900 && l->cone == 60 && l->cone_inner == 18);
	TEST_CHECK (l->nearclip == 8 && l->beam == 0.25f && l->style == 6 && !strcmp (l->cookie, "pics/lights/lens.png"));
	TEST_CHECK (l->attach == KL_ATTACH_PART && l->part == 3 && Same3 (l->offset, 0, -6, 18));
	TEST_CHECK (Same3 (l->view_offset, 10, -7, -6) && l->aim == KL_AIM_CONVERGE && l->converge[0] == 50
		&& l->converge[1] == 400 && Same3 (l->angles, 10, 20, -30));
	TEST_CHECK (l->flare == 2 && l->flare_size == 16 && Same3 (l->flare_offset, 1, 2, 3));
}

// test_values' second light: the keys not given take the header's defaults
static void CheckDefaults (const kplight_t *l)
{
	TEST_CHECK (l->kind == KL_KIND_POINT && l->flags == 0 && Same3 (l->color, 1, 1, 1) && l->range == 100);
	TEST_CHECK (l->cone == 60 && l->cone_inner == 0 && l->nearclip == 4 && l->beam == 0 && l->style == 0);
	TEST_CHECK (l->attach == KL_ATTACH_DIRECTION && l->aim == KL_AIM_DIRECTION && l->converge[0] == 40
		&& l->converge[1] == 380 && l->flare == 0 && l->flare_size == 8 && !l->cookie[0]);
}

// every value is kept as KL_FromPairs reads it, and a block's keys not given take the header's defaults; the entry's
// bytes are the wire text's
static void test_values (void)
{
	static const char	text[] = "{ kind spot color \"1 0.5 0.25\" intensity 2 range 900 cone 60 cone_inner 18 "
		"shadows 1 nearclip 8 beam 0.25 cookie pics/lights/lens.png attach \"part 3\" offset \"0 -6 18\" "
		"view_offset \"10 -7 -6\" aim converge converge \"50 400\" angles \"10 20 -30\" flare 2 flare_size 16 "
		"flare_offset \"1 2 3\" style 5 }\n// the second\n{ range 100 attach direction aim direction }";
	const kplight_t		*l;
	int					n;

	Start (TEST_EDICTS);
	TEST_CHECK (SV_LightDefine (KP_ENTITY_LIGHT_MAX, text) == KP_ENTITY_OK);
	l = SV_EntityLights (KP_ENTITY_LIGHT_MAX, &n);
	TEST_ASSERT (l != NULL && n == 2);
	CheckEveryKey (&l[0]);
	CheckDefaults (&l[1]);
	TEST_CHECK (SV_EntityLightLongest () == 2 * KL_TEXT_MIN + 2 * 20);
	TEST_CHECK (SV_EntityLightTableBytes () == 2 * KL_TEXT_MIN + 2 * 20);
	TEST_CHECK (fake_fit_bytes == 2 * KL_TEXT_MIN + 2 * 20 && fake_zone_blocks == 1);
}

// a text with no block empties a number: "", space, a comment; emptying a number with no lights is OK too
static void test_empty (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (SV_LightDefine (2, "") == KP_ENTITY_OK);
	CheckCount (2, 0);
	TEST_CHECK (SV_LightDefine (2, TEST_BLOCK) == KP_ENTITY_OK);
	TEST_CHECK (SV_LightDefine (2, " \n\t") == KP_ENTITY_OK);
	CheckCount (2, 0);
	TEST_CHECK (SV_LightDefine (2, TEST_BLOCK) == KP_ENTITY_OK);
	TEST_CHECK (SV_LightDefine (2, "// no light\n") == KP_ENTITY_OK);
	CheckCount (2, 0);
	TEST_CHECK (SV_EntityLightEntries () == 0 && SV_EntityLightLongest () == 0 && fake_zone_blocks == 0);
}

// a refused call changes nothing: the number keeps its lights; a number defined again frees what it held
static void test_refused_keeps (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (DefineBlocks (4, 2, "") == KP_ENTITY_OK);
	TEST_CHECK (SV_LightDefine (4, "{ range far }") == KP_ENTITY_BAD_VALUE);
	CheckCount (4, 2);
	TEST_CHECK (DefineBlocks (4, KL_MAX_NUMBER + 1, "") == KP_ENTITY_NO_ROOM);
	CheckCount (4, 2);
	fake_tables_fit = false;
	TEST_CHECK (SV_LightDefine (4, TEST_BLOCK) == KP_ENTITY_NO_ROOM);
	CheckCount (4, 2);
	TEST_CHECK (SV_EntityLightEntries () == 5 && SV_EntityLightTableBytes () == 2 * KL_TEXT_MIN);
	fake_tables_fit = true;
	TEST_CHECK (DefineBlocks (4, 3, "") == KP_ENTITY_OK);
	CheckCount (4, 3);
	TEST_CHECK (fake_zone_blocks == 1);
}

// LightSet: the entity first, then the light number; any number from 0 to 255, defined or not, at any time of the
// level
static void test_entity_statuses (void)
{
	static const int	bad[] = { 0, -1, TEST_EDICTS, TEST_UNUSED, MAX_EDICTS, MAX_EDICTS + 1 };
	size_t				i;

	Start (TEST_EDICTS);
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		test_ge.num_edicts = bad[i] >= MAX_EDICTS ? MAX_EDICTS + 2 : TEST_EDICTS;
		TEST_CHECK_ (SV_LightSet (bad[i], 1) == KP_ENTITY_BAD_ENTITY, "entity %d", bad[i]);
		TEST_CHECK_ (SV_LightSet (bad[i], -1) == KP_ENTITY_BAD_ENTITY, "entity %d, light -1", bad[i]);
	}
	test_ge.num_edicts = TEST_EDICTS;
	TEST_CHECK (SV_LightSet (2, KP_ENTITY_LIGHT_MAX + 1) == KP_ENTITY_BAD_LIGHT);
	TEST_CHECK (SV_LightSet (2, -1) == KP_ENTITY_BAD_LIGHT);
	TEST_CHECK (SV_LightSet (2, INT32_MIN) == KP_ENTITY_BAD_LIGHT);
	TEST_CHECK (SV_EntityLight (2) == 0);
	SV_EntityLightSpawned ();
	TEST_CHECK (SV_LightSet (2, KP_ENTITY_LIGHT_MAX) == KP_ENTITY_OK);		// not defined
	TEST_CHECK (SV_EntityLight (2) == KP_ENTITY_LIGHT_MAX);
	TEST_CHECK (SV_LightSet (2, 256) == KP_ENTITY_BAD_LIGHT);
	TEST_CHECK (SV_EntityLight (2) == KP_ENTITY_LIGHT_MAX);
	TEST_CHECK (SV_LightSet (2, 1) == KP_ENTITY_OK);
	TEST_CHECK (SV_EntityLight (2) == 1);
	TEST_CHECK (SV_LightSet (2, 0) == KP_ENTITY_OK);
	TEST_CHECK (SV_EntityLight (2) == 0);
	TEST_CHECK (SV_LightSet (TEST_EDICTS - 1, 9) == KP_ENTITY_OK);
	test_ge.edicts = NULL;		// no game running: no edicts
	TEST_CHECK (SV_LightSet (TEST_EDICTS - 1, 0) == KP_ENTITY_BAD_ENTITY);
	ge = NULL;
	TEST_CHECK (SV_LightSet (TEST_EDICTS - 1, 0) == KP_ENTITY_BAD_ENTITY);
	TEST_CHECK (SV_EntityLight (TEST_EDICTS - 1) == 9);
}

// the table's entries (one more than the highest number with lights, 0 for none), its longest entry and its bytes;
// emptying the highest lowers the entries to the next
static void test_entries (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (SV_EntityLightEntries () == 0 && SV_EntityLightLongest () == 0 && SV_EntityLightTableBytes () == 0);
	TEST_CHECK (SV_LightDefine (1, TEST_BLOCK) == KP_ENTITY_OK);
	TEST_CHECK (SV_EntityLightEntries () == 2);
	TEST_CHECK (DefineBlocks (KP_ENTITY_LIGHT_MAX, 3, "") == KP_ENTITY_OK);
	TEST_CHECK (SV_EntityLightEntries () == KL_TABLE_ENTRIES);
	TEST_CHECK (SV_LightDefine (9, "{ cookie pics/b.tga } { }") == KP_ENTITY_OK);
	TEST_CHECK (SV_EntityLightLongest () == 3 * KL_TEXT_MIN);
	TEST_CHECK (SV_EntityLightTableBytes () == 6 * KL_TEXT_MIN + 2 * 10);
	TEST_CHECK (SV_LightDefine (KP_ENTITY_LIGHT_MAX, "") == KP_ENTITY_OK);
	TEST_CHECK (SV_EntityLightEntries () == 10 && SV_EntityLightLongest () == 2 * KL_TEXT_MIN + 2 * 10);
	TEST_CHECK (SV_LightDefine (9, "") == KP_ENTITY_OK);
	TEST_CHECK (SV_EntityLightEntries () == 2 && SV_EntityLightTableBytes () == KL_TEXT_MIN);
	TEST_CHECK (SV_LightDefine (1, "") == KP_ENTITY_OK);
	TEST_CHECK (SV_EntityLightEntries () == 0 && SV_EntityLightLongest () == 0);
}

// a level starts with no light and no entity's number, and the last level's lights are freed
static void test_begin (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (DefineBlocks (3, 2, "") == KP_ENTITY_OK);
	TEST_CHECK (SV_LightDefine (KP_ENTITY_LIGHT_MAX, TEST_BLOCK) == KP_ENTITY_OK);
	TEST_CHECK (SV_LightSet (1, 3) == KP_ENTITY_OK);
	TEST_CHECK (SV_LightSet (TEST_EDICTS - 1, 3) == KP_ENTITY_OK);
	TEST_CHECK (fake_zone_blocks == 2);
	SV_EntityLightSpawned ();
	SV_EntityLightBegin ();
	CheckCount (3, 0);
	CheckCount (KP_ENTITY_LIGHT_MAX, 0);
	TEST_CHECK (SV_EntityLightEntries () == 0 && fake_zone_blocks == 0);
	TEST_CHECK (SV_EntityLight (1) == 0 && SV_EntityLight (TEST_EDICTS - 1) == 0);
}

// shutting the game down clears and frees every light, number and the game's text, and closes LightDefine's window
// even if SpawnEntities did not return (an error during SpawnEntities)
static void test_shutdown (void)
{
	char	map[] = "{ classname worldspawn } { classname kp_light }";

	Start (TEST_EDICTS);
	TEST_CHECK (SV_EntityLightGameText (map) != map);
	TEST_CHECK (SV_LightDefine (3, TEST_BLOCK) == KP_ENTITY_OK);
	TEST_CHECK (SV_LightSet (1, 3) == KP_ENTITY_OK);
	TEST_CHECK (fake_zone_blocks == 2);
	SV_EntityLightShutdown ();
	TEST_CHECK (fake_zone_blocks == 0);
	TEST_CHECK (SV_LightDefine (2, TEST_BLOCK) == KP_ENTITY_BAD_TIME);
	CheckCount (3, 0);
	TEST_CHECK (SV_EntityLightEntries () == 0 && SV_EntityLight (1) == 0);
}

// the level's saved entities are read: every entity's number is cleared, and the lights and the closed window stay
static void test_numbers_clear (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (SV_LightDefine (3, TEST_BLOCK) == KP_ENTITY_OK);
	TEST_CHECK (SV_LightSet (1, 3) == KP_ENTITY_OK);
	TEST_CHECK (SV_LightSet (TEST_EDICTS - 1, 3) == KP_ENTITY_OK);
	SV_EntityLightSpawned ();
	SV_EntityLightNumbersClear ();
	TEST_CHECK (SV_EntityLight (1) == 0 && SV_EntityLight (TEST_EDICTS - 1) == 0);
	CheckCount (3, 1);
	TEST_CHECK (SV_EntityLightEntries () == 4);
	TEST_CHECK (SV_LightDefine (2, TEST_BLOCK) == KP_ENTITY_BAD_TIME);
	TEST_CHECK (SV_LightSet (1, 3) == KP_ENTITY_OK);
	TEST_CHECK (SV_EntityLight (1) == 3);
}

// once the next level's server is set up (sv cleared, its serial 0), before that level's Begin: the last level's lights
// and numbers are none, so the next level's tables are sized without them; its Begin starts anew
static void test_next_level (void)
{
	int		lev;

	Start (TEST_EDICTS);
	lev = sv.lev;
	TEST_CHECK (SV_LightDefine (KP_ENTITY_LIGHT_MAX, TEST_BLOCK) == KP_ENTITY_OK);
	TEST_CHECK (SV_LightSet (2, KP_ENTITY_LIGHT_MAX) == KP_ENTITY_OK);
	SV_EntityLightSpawned ();
	sv.lev = 0;
	TEST_CHECK (SV_EntityLightEntries () == 0 && SV_EntityLightLongest () == 0 && SV_EntityLightTableBytes () == 0);
	CheckCount (KP_ENTITY_LIGHT_MAX, 0);
	TEST_CHECK (SV_EntityLight (2) == 0);
	sv.lev = lev;		// the same level's: as it was
	TEST_CHECK (SV_EntityLightEntries () == KL_TABLE_ENTRIES && SV_EntityLightLongest () == KL_TEXT_MIN);
	TEST_CHECK (SV_EntityLight (2) == KP_ENTITY_LIGHT_MAX);
	sv.lev = lev + 1;
	SV_EntityLightBegin ();
	TEST_CHECK (SV_EntityLightEntries () == 0 && SV_EntityLight (2) == 0);
}

// Drop takes one entity's number and leaves the others'; dropping an entity without one changes nothing
static void test_drop (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (SV_LightSet (2, 4) == KP_ENTITY_OK);
	TEST_CHECK (SV_LightSet (TEST_EDICTS - 1, 2) == KP_ENTITY_OK);
	SV_EntityLightDrop (TEST_EDICTS - 1);
	SV_EntityLightDrop (3);
	TEST_CHECK (SV_EntityLight (2) == 4);
	TEST_CHECK (SV_EntityLight (3) == 0);
	TEST_CHECK (SV_EntityLight (TEST_EDICTS - 1) == 0);
}

// the queries outside their ranges answer none; the ends of the entity range by what was set
static void test_lookup_edges (void)
{
	Start (MAX_EDICTS + 2);
	TEST_CHECK (SV_LightDefine (1, TEST_BLOCK) == KP_ENTITY_OK);
	TEST_CHECK (SV_LightDefine (KP_ENTITY_LIGHT_MAX, TEST_BLOCK) == KP_ENTITY_OK);
	CheckCount (0, 0);
	CheckCount (-1, 0);
	CheckCount (KP_ENTITY_LIGHT_MAX + 1, 0);
	CheckCount (INT_MIN, 0);
	CheckCount (KP_ENTITY_LIGHT_MAX, 1);
	TEST_CHECK (SV_LightSet (MAX_EDICTS - 1, 7) == KP_ENTITY_OK);
	TEST_CHECK (SV_EntityLight (-1) == 0);
	TEST_CHECK (SV_EntityLight (0) == 0);
	TEST_CHECK (SV_EntityLight (MAX_EDICTS - 1) == 7);
	TEST_CHECK (SV_EntityLight (MAX_EDICTS) == 0);
	TEST_CHECK (SV_EntityLight (INT_MAX) == 0);
}

// a map with no kp_light, NULL and a text that is not blocks are handed to the game as they are, with nothing copied
static void test_game_text_same (void)
{
	char	none[] = "{ classname worldspawn }\n{ classname light origin \"0 0 0\" targetname kp_light }";
	char	unclosed[] = "{ classname worldspawn }\n{ classname kp_light";
	char	outside[] = "classname kp_light { }";
	char	missing[] = "{ classname kp_light origin }";
	char	brace[] = "{ classname kp_light \"}\" }";
	char	empty[] = "";

	Start (TEST_EDICTS);
	TEST_CHECK (SV_EntityLightGameText (none) == none);
	TEST_CHECK (SV_EntityLightGameText (unclosed) == unclosed);
	TEST_CHECK (SV_EntityLightGameText (outside) == outside);
	TEST_CHECK (SV_EntityLightGameText (missing) == missing);
	TEST_CHECK (SV_EntityLightGameText (brace) == brace);
	TEST_CHECK (SV_EntityLightGameText (empty) == empty);
	TEST_CHECK (SV_EntityLightGameText (NULL) == NULL);
	TEST_CHECK (fake_zone_blocks == 0);
	TEST_CHECK (!strcmp (none, "{ classname worldspawn }\n{ classname light origin \"0 0 0\" targetname kp_light }"));
}

// the pieces of a map's entities: each a block with what comes before it, and whether it is a kp_light
typedef struct
{
	const char	*text;
	qboolean	light;
} piece_t;

// the pieces' text, and what the game is given: the same with each kp_light piece blanked; the caller frees both
static void Map (const piece_t *pieces, int count, char **text, char **expect)
{
	size_t	n = 0, at = 0;
	int		i;

	for (i = 0; i < count; i++)
		n += strlen (pieces[i].text);
	*text = malloc (n + 1);
	*expect = malloc (n + 1);
	TEST_ASSERT (*text && *expect);
	for (i = 0; i < count; i++)
	{
		n = strlen (pieces[i].text);
		memcpy (*text + at, pieces[i].text, n);
		if (pieces[i].light)
			memset (*expect + at, ' ', n);
		else
			memcpy (*expect + at, pieces[i].text, n);
		at += n;
	}
	(*text)[at] = (*expect)[at] = 0;
}

// a quoted string of '}' and 130 more characters: COM_Parse cuts it, and its first character still ends a block
#define	TEST_X10		"xxxxxxxxxx"
#define	TEST_CUT_BRACE	"\"}" TEST_X10 TEST_X10 TEST_X10 TEST_X10 TEST_X10 TEST_X10 TEST_X10 TEST_X10 TEST_X10 TEST_X10 \
	TEST_X10 TEST_X10 TEST_X10 "\""

// a map's kp_light blocks are blanked in a copy, with what came before each since the last block: first, between
// others, quoted, after a comment, of more than KL_MAX_PAIRS pairs, with a word too long, ended or opened by a token
// that only starts with a brace, with two classnames (the last counts), last; every other byte is kept. The copy is
// kept until the next call or the next Begin
static void test_game_text_lights (void)
{
	static const piece_t	pieces[] =
	{
		{ "\"{\" classname kp_light range 100 }", true },
		{ "\n{\n\"classname\" \"worldspawn\"\n\"message\" \"{ classname kp_light }\"\n}", false },
		{ "\n// a lamp\n{\n\"origin\" \"0 0 64\"\n\"classname\" \"kp_light\"\n\"range\" \"200\"\n}", true },
		{ "\n{ classname info_player_start targetname kp_light }", false },
		{ "\n{ k0 v k1 v k2 v k3 v k4 v k5 v k6 v k7 v k8 v k9 v ka v kb v kc v kd v ke v kf v k10 v k11 v k12 v k13 v "
			"k14 v k15 v k16 v k17 v k18 v k19 v k1a v k1b v k1c v k1d v k1e v k1f v k20 v k21 v k22 v k23 v k24 v "
			"k25 v k26 v k27 v k28 v k29 v k2a v k2b v k2c v k2d v k2e v k2f v k30 v k31 v k32 v k33 v k34 v k35 v "
			"k36 v k37 v k38 v k39 v k3a v k3b v k3c v k3d v k3e v k3f v classname kp_light }", true },
		{ "\n{ classname KP_LIGHT }", false },
		{ "\n{ classname kp_light }x", true },
		{ "\n{ classname info_player_start }", false },
		{ "\n{x classname kp_light }", true },
		{ "\n{ classname kp_light " TEST_CUT_BRACE, true },
		{ "\n{ classname info_null }", false },
		{ "\n{ classname kp_light classname func_wall }", false },
		{ "\n{ classname func_wall classname kp_light }", true },
		{ "\n{ targetname classname kp_light x }", false },
		{ "\n{ classname kp_light k " TEST_X10 TEST_X10 TEST_X10 TEST_X10 TEST_X10 TEST_X10 TEST_X10 TEST_X10 TEST_X10
			TEST_X10 TEST_X10 TEST_X10 "xxxxxxxx }", true },
		{ "\n{ classname kp_light \"}\"", true },
		{ "\n", false }
	};
	char	*text, *expect, *given, *text2, *expect2;
	char	world[] = "{ classname worldspawn }";
	char	lights_only[] = "{ classname kp_light }\n{ classname kp_light range 10 }";
	int		count = (int)(sizeof(pieces) / sizeof(pieces[0]));

	Start (TEST_EDICTS);
	Map (pieces, count, &text, &expect);
	given = SV_EntityLightGameText (text);
	TEST_CHECK (given != text && fake_zone_blocks == 1);
	TEST_CHECK_ (!strcmp (given, expect), "%s", given);
	TEST_CHECK (KL_ParseBlocks (given, NULL, NULL) == 7);
	given = SV_EntityLightGameText (lights_only);
	TEST_CHECK (given != lights_only && strspn (given, " ") == strlen (lights_only));
	TEST_CHECK (KL_ParseBlocks (given, NULL, NULL) == 0);
	Map (pieces + 1, 2, &text2, &expect2);
	TEST_CHECK (!strcmp (SV_EntityLightGameText (text2), expect2));		// the first copy freed
	TEST_CHECK (fake_zone_blocks == 1);
	TEST_CHECK (SV_EntityLightGameText (world) == world && fake_zone_blocks == 0);
	TEST_CHECK (SV_EntityLightGameText (text) != text && fake_zone_blocks == 1);
	sv.lev++;
	SV_EntityLightBegin ();
	TEST_CHECK (fake_zone_blocks == 0);
	free (text);
	free (expect);
	free (text2);
	free (expect2);
}

TEST_LIST =
{
	{ "window", test_window },
	{ "bad_light", test_bad_light },
	{ "bad_value", test_bad_value },
	{ "refusal_line", test_refusal_line },
	{ "no_room", test_no_room },
	{ "entry_bound", test_entry_bound },
	{ "values", test_values },
	{ "empty", test_empty },
	{ "refused_keeps", test_refused_keeps },
	{ "entity_statuses", test_entity_statuses },
	{ "entries", test_entries },
	{ "begin", test_begin },
	{ "shutdown", test_shutdown },
	{ "numbers_clear", test_numbers_clear },
	{ "next_level", test_next_level },
	{ "drop", test_drop },
	{ "lookup_edges", test_lookup_edges },
	{ "game_text_same", test_game_text_same },
	{ "game_text_lights", test_game_text_lights },
	{ NULL, NULL }
};
