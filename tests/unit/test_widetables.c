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
// unit tests of the server's wide resource tables (server/sv_widetables.c, game/kp_tables.h)
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_tables.h"

extern const char	*fake_ext_name;
extern const void	*fake_ext_table;
extern int			fake_sent_index;
extern char			fake_sent_value[MAX_QPATH];
extern int			fake_kpnp_count, fake_kpnp_table, fake_kpnp_index;
extern int			fake_alloc_pass;
extern int			fake_layout_entries;
extern int			fake_light_entries;
extern int64_t		fake_reserve_entries, fake_reserve_bytes;

static const kp_tables_draft1_t	*ext;

#define	CS_FIRST_MODEL		CS_MODELS

// the level's start as SV_InlineModels makes it: the world and the brush models "*1".. at their model indexes, in sv.models
// as well, for a server with or without room for wide tables; false when the tables could not be had
static qboolean Level (int brush, qboolean can_serve)
{
	char	name[MAX_QPATH];
	int		i, index;

	SV_WideTablesShutdown ();
	free (sv.models);
	memset (&sv, 0, sizeof(sv));
	sv.state = ss_loading;
	if (!SV_WideTablesBegin (can_serve, brush))
		return false;
	sv.num_models = brush + 2 + (brush >= 254);
	sv.models = calloc ((size_t)sv.num_models, sizeof(*sv.models));
	sv.models[1] = (void *)&sv;
	TEST_ASSERT (SV_TableSet (RT_MODELS, 1, "maps/test.bsp"));
	for (i = 1; i <= brush; i++)
	{
		index = RT_BrushIndex (brush, i);
		snprintf (name, sizeof(name), "*%i", i);
		TEST_ASSERT (SV_TableSet (RT_MODELS, index, name));
		sv.models[index] = (void *)(sv.models + index);
	}
	return true;
}

static void Setup (void)
{
	fake_alloc_pass = -1;
	fake_layout_entries = 0;
	fake_light_entries = 0;
	fake_reserve_entries = fake_reserve_bytes = 0;
	SV_WideTablesRegister ();
	ext = fake_ext_table;
	fake_kpnp_count = 0;
	fake_sent_index = -1;
}

static void Spawned (void)
{
	SV_WideTablesSpawned ();
	sv.state = ss_game;
}

// the extension is offered under its name; size is the table's, every call is there, and a NULL table has none
static void test_registered (void)
{
	const kp_tables_draft1_t	*t;
	const kp_tables_draft1_t	*none = NULL;

	SV_WideTablesRegister ();
	t = fake_ext_table;
	TEST_CHECK (fake_ext_name && !strcmp (fake_ext_name, KP_TABLES_DRAFT1));
	TEST_ASSERT (t != NULL);
	TEST_CHECK (t->size == (int32_t)sizeof(kp_tables_draft1_t));
	TEST_CHECK (KP_TABLES_HAS (t, SizesDeclare) && t->SizesDeclare && KP_TABLES_HAS (t, SizesGet) && t->SizesGet);
	TEST_CHECK (KP_TABLES_HAS (t, EntrySet) && t->EntrySet && KP_TABLES_HAS (t, EntryGet) && t->EntryGet);
	TEST_CHECK (!KP_TABLES_HAS (none, SizesDeclare) && !KP_TABLES_HAS (none, EntryGet));
}

// the statuses of SizesDeclare, in the header's order
static void test_declare_statuses (void)
{
	Setup ();
	TEST_CHECK (ext->SizesDeclare (1000, 600, 400) == KP_TABLES_BAD_TIME);		// before any level
	TEST_ASSERT (Level (10, true));
	TEST_CHECK (ext->SizesDeclare (255, 384, 256) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->SizesDeclare (256, 383, 256) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->SizesDeclare (256, 384, 255) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->SizesDeclare (INT_MAX, 384, 256) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->SizesDeclare (256, INT_MAX, INT_MAX) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->SizesDeclare (-1, -1, -1) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (!SV_WideTablesLevel ());
	TEST_CHECK (ext->SizesDeclare (1000, 600, 400) == KP_TABLES_OK);
	TEST_CHECK (SV_WideTablesLevel ());
	TEST_CHECK (ext->SizesDeclare (999, 600, 400) == KP_TABLES_BAD_VALUE);		// a second call may only grow
	TEST_CHECK (ext->SizesDeclare (1000, 599, 400) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->SizesDeclare (1200, 600, 400) == KP_TABLES_OK);
	TEST_CHECK (SV_TableSize (RT_MODELS) == 1200 && SV_TableSize (RT_MODELSKINS) == 1200);
	TEST_CHECK (SV_TableSize (RT_SOUNDS) == 600 && SV_TableSize (RT_IMAGES) == 400);
	SV_WideTablesSpawned ();
	TEST_CHECK (ext->SizesDeclare (1200, 600, 400) == KP_TABLES_BAD_TIME);
	TEST_CHECK (SV_WideTablesLevel () && SV_TableSize (RT_MODELS) == 1200);
	SV_WideTablesShutdown ();
}

// the sum of the level's entries: exactly the bound is taken, one past it is not
static void test_declare_sum (void)
{
	Setup ();
	TEST_ASSERT (Level (10, true));
	TEST_CHECK (ext->SizesDeclare (20000, 12000, 11585) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->SizesDeclare (20001, 12000, 11584) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->SizesDeclare (20000, 12000, 11584) == KP_TABLES_OK);
	TEST_CHECK (RT_LevelEntries ((int[RT_NUM]){ 0, 20000, 12000, 11584, 20000 }) == KPNP_TABLE_ENTRIES);
	SV_WideTablesShutdown ();
}

// SV_TablesFit adds the layouts' entries to the tables' (at the given sizes, or the level's own) and the layouts' bytes
// to those of every value set now; each sum may reach its bound and not pass it
static void test_tables_fit (void)
{
	static const int	bound[RT_NUM] = { 0, 20000, 12000, 11584, 20000 };
	const int64_t		level = 13 + 9 * 2 + 3;		// "maps/test.bsp", "*1" to "*9", "*10"
	char				bar[100];

	Setup ();
	TEST_ASSERT (Level (10, true));
	TEST_CHECK (SV_TablesFit (bound, 0, 0) && !SV_TablesFit (bound, 1, 0));
	TEST_CHECK (SV_TablesFit (NULL, 0, 0));
	TEST_CHECK (SV_TablesFit (NULL, KPNP_TABLE_ENTRIES - MAX_CONFIGSTRINGS, 0));
	TEST_CHECK (!SV_TablesFit (NULL, KPNP_TABLE_ENTRIES - MAX_CONFIGSTRINGS + 1, 0));

	TEST_CHECK (SV_TablesFit (NULL, 0, KPNP_TABLE_BYTES - level));
	TEST_CHECK (!SV_TablesFit (NULL, 0, KPNP_TABLE_BYTES - level + 1));
	memset (bar, 'b', sizeof(bar) - 1);
	bar[sizeof(bar) - 1] = 0;
	memcpy (sv.configstrings[CS_STATUSBAR], bar, sizeof(bar));		// as the game's status bar runs on
	TEST_CHECK (SV_TablesFit (NULL, 0, KPNP_TABLE_BYTES - level - 99));
	TEST_CHECK (!SV_TablesFit (NULL, 0, KPNP_TABLE_BYTES - level - 98));
	TEST_ASSERT (ext->SizesDeclare (300, 500, 300) == KP_TABLES_OK);
	TEST_CHECK (SV_TablesFit (NULL, KPNP_TABLE_ENTRIES - RT_LevelEntries ((int[RT_NUM]){ 0, 300, 500, 300, 300 }), 0));
	TEST_CHECK (!SV_TablesFit (NULL, KPNP_TABLE_ENTRIES - RT_LevelEntries ((int[RT_NUM]){ 0, 300, 500, 300, 300 }) + 1,
		0));
	TEST_ASSERT (SV_TableSet (RT_MODELS, 280, "models/wide.md2"));
	TEST_CHECK (SV_TablesFit (NULL, 0, KPNP_TABLE_BYTES - level - 99 - 15));
	TEST_CHECK (!SV_TablesFit (NULL, 0, KPNP_TABLE_BYTES - level - 99 - 14));
	SV_WideTablesShutdown ();
}

// what KP_hud_binding will take (SV_HudTableReserve) counts in both sums, and nothing while it answers 0 and 0
static void test_tables_fit_reserve (void)
{
	const int64_t	level = 13 + 9 * 2 + 3;

	Setup ();
	TEST_ASSERT (Level (10, true));
	TEST_CHECK (SV_TablesFit (NULL, KPNP_TABLE_ENTRIES - MAX_CONFIGSTRINGS, KPNP_TABLE_BYTES - level));
	fake_reserve_entries = 1024;
	TEST_CHECK (SV_TablesFit (NULL, KPNP_TABLE_ENTRIES - MAX_CONFIGSTRINGS - 1024, 0));
	TEST_CHECK (!SV_TablesFit (NULL, KPNP_TABLE_ENTRIES - MAX_CONFIGSTRINGS - 1023, 0));
	TEST_CHECK (SV_TablesFit (NULL, 0, KPNP_TABLE_BYTES - level));
	fake_reserve_entries = 0;
	fake_reserve_bytes = 1024 * 116;
	TEST_CHECK (SV_TablesFit (NULL, 0, KPNP_TABLE_BYTES - level - 1024 * 116));
	TEST_CHECK (!SV_TablesFit (NULL, 0, KPNP_TABLE_BYTES - level - 1024 * 116 + 1));
	TEST_CHECK (SV_TablesFit (NULL, KPNP_TABLE_ENTRIES - MAX_CONFIGSTRINGS, 0));
	fake_reserve_bytes = 0;
	TEST_CHECK (SV_TablesFit (NULL, 0, KPNP_TABLE_BYTES - level));
	SV_WideTablesShutdown ();
}

// a server that cannot serve a level with wide tables: a valid declaration is UNAVAILABLE, an invalid one still BAD_VALUE
static void test_declare_unavailable (void)
{
	Setup ();
	TEST_ASSERT (Level (10, false));
	TEST_CHECK (ext->SizesDeclare (255, 384, 256) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->SizesDeclare (300, 384, 256) == KP_TABLES_UNAVAILABLE);
	TEST_CHECK (!SV_WideTablesLevel () && SV_TableSize (RT_MODELS) == MAX_MODELS);
	SV_WideTablesShutdown ();
}

// SizesGet: the classic sizes before the first level, then the level's
static void test_get_tables (void)
{
	kp_tables_info_t	info;

	Setup ();
	SV_WideTablesShutdown ();
	TEST_CHECK (ext->SizesGet (NULL) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->SizesGet (&info) == KP_TABLES_OK);
	TEST_CHECK (info.models == 256 && info.sounds == 384 && info.images == 256 && info.brush_models == 0);
	TEST_CHECK (SV_WideTablesBegin (true, -1) && ext->SizesGet (&info) == KP_TABLES_OK && info.brush_models == 0);
	TEST_ASSERT (Level (300, true));
	TEST_CHECK (ext->SizesGet (&info) == KP_TABLES_OK);
	TEST_CHECK (info.models == 303 && info.sounds == 384 && info.images == 256 && info.brush_models == 300);
	SV_WideTablesShutdown ();
}

// brush models past a classic table are held from the start, 255 skipped; SizesDeclare needs at least brush_models + 3
static void test_brush_held (void)
{
	TEST_CHECK (RT_BrushIndex (10, 1) == 2 && RT_BrushIndex (254, 253) == 254 && RT_BrushIndex (254, 254) == 255);
	TEST_CHECK (RT_BrushIndex (255, 253) == 254 && RT_BrushIndex (255, 254) == 256 && RT_BrushIndex (255, 255) == 257);
	TEST_CHECK (RT_BrushIndex (300, 300) == 302);
	Setup ();
	TEST_ASSERT (Level (300, true));
	TEST_CHECK (SV_TableSize (RT_MODELS) == 303);
	TEST_CHECK (!strcmp (SV_TableName (RT_MODELS, 302), "*300"));
	TEST_CHECK (!strcmp (SV_TableName (RT_MODELS, 256), "*254"));
	TEST_CHECK (!strcmp (SV_TableName (RT_MODELS, 254), "*253"));
	TEST_CHECK (!SV_TableName (RT_MODELS, 255)[0]);
	TEST_CHECK (SV_TableFreeIndex (RT_MODELS) == 303);								// full
	TEST_CHECK (!SV_TableSet (RT_MODELS, 255, "x"));
	TEST_CHECK (ext->SizesDeclare (302, 384, 256) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->SizesDeclare (303, 384, 256) == KP_TABLES_OK);
	TEST_CHECK (SV_TableFreeIndex (RT_MODELS) == 303);
	TEST_CHECK (ext->SizesDeclare (310, 384, 256) == KP_TABLES_OK);
	TEST_CHECK (SV_TableFreeIndex (RT_MODELS) == 303);
	SV_WideTablesShutdown ();
}

// the table a game that declared nothing, or was refused, fills: the words that end the level
static void test_table_full (void)
{
	Setup ();
	TEST_ASSERT (Level (300, true));
	fake_error_armed = 1;
	if (!setjmp (fake_error_jump))
		SV_TableFull (RT_MODELS);
	TEST_CHECK (fake_error_code == ERR_DROP);
	TEST_CHECK (strstr (fake_error_text, "map has too many inline models (301 >= 256) for a game that does not declare wide tables") != NULL);

	TEST_ASSERT (Level (300, false));
	TEST_CHECK (ext->SizesDeclare (303, 384, 256) == KP_TABLES_UNAVAILABLE);
	fake_error_armed = 1;
	if (!setjmp (fake_error_jump))
		SV_TableFull (RT_MODELS);
	TEST_CHECK (strstr (fake_error_text, "(301 >= 256): this server cannot serve wide tables") != NULL);

	TEST_ASSERT (Level (10, true));
	fake_error_armed = 1;
	if (!setjmp (fake_error_jump))
		SV_TableFull (RT_MODELS);
	TEST_CHECK (!strcmp (fake_error_text, "*Index: overflow [32]"));
	fake_error_armed = 1;
	if (!setjmp (fake_error_jump))
		SV_TableFull (RT_SOUNDS);
	TEST_CHECK (!strcmp (fake_error_text, "*Index: overflow [288]"));
	SV_WideTablesShutdown ();
}

// a map of exactly 254 brush models has "*254" at 255 until a declaration moves it to 256
static void test_brush_254 (void)
{
	void	*door;

	Setup ();
	TEST_ASSERT (Level (254, true));
	TEST_CHECK (SV_TableSize (RT_MODELS) == 256 && !strcmp (SV_TableName (RT_MODELS, 255), "*254"));
	door = sv.models[255];
	TEST_CHECK (ext->SizesDeclare (256, 384, 256) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (!strcmp (SV_TableName (RT_MODELS, 255), "*254"));
	TEST_CHECK (ext->SizesDeclare (257, 384, 256) == KP_TABLES_OK);
	TEST_CHECK (!SV_TableName (RT_MODELS, 255)[0] && !strcmp (SV_TableName (RT_MODELS, 256), "*254"));
	TEST_CHECK (sv.num_models == 257 && sv.models[255] == NULL && sv.models[256] == door);
	TEST_CHECK (SV_TableFreeIndex (RT_MODELS) == 257);
	SV_WideTablesShutdown ();
}

// index 255 is reserved once a level has wide tables, and given as any other on a level without
static void test_reserved (void)
{
	char	name[MAX_QPATH], out[MAX_QPATH];
	int		i;

	Setup ();
	TEST_ASSERT (Level (10, true));
	for (i = 12; i < 255; i++)
	{
		snprintf (name, sizeof(name), "models/m%d.md2", i);
		TEST_ASSERT (SV_TableSet (RT_MODELS, i, name));
	}
	TEST_CHECK (SV_TableFreeIndex (RT_MODELS) == 255);								// no wide tables: 255 is next
	TEST_CHECK (SV_TableSet (RT_MODELS, 255, "models/last.md2"));
	TEST_CHECK (!strcmp (SV_TableName (RT_MODELS, 255), "models/last.md2"));
	TEST_CHECK (SV_TableFreeIndex (RT_MODELS) == 256);								// the table is full
	TEST_CHECK (SV_TableSet (RT_MODELSKINS, 255, "skin"));

	TEST_ASSERT (ext->SizesDeclare (600, 384, 256) == KP_TABLES_OK);
	// the 255th name, registered before the declaration, is no longer an entry: its next index is past 255
	TEST_CHECK (!sv.configstrings[CS_MODELS + 255][0] && !sv.configstrings[CS_MODELSKINS + 255][0]);
	TEST_CHECK (SV_TableFreeIndex (RT_MODELS) == 256);								// 255 is stepped over
	TEST_CHECK (SV_TableSet (RT_MODELS, 256, "models/first_wide.md2"));
	TEST_CHECK (!SV_TableSet (RT_MODELS, 255, "x") && !SV_TableSet (RT_MODELSKINS, 255, "x"));
	TEST_CHECK (!SV_TableName (RT_MODELS, 255)[0]);
	TEST_CHECK (RT_WalkOn (RT_MODELS, 255, SV_TableName (RT_MODELS, 255)));
	TEST_CHECK (ext->EntrySet (KP_TABLES_MODELS, 255, "x") == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->EntrySet (KP_TABLES_MODELSKINS, 255, "x") == KP_TABLES_BAD_VALUE);
	strcpy (out, "junk");
	TEST_CHECK (ext->EntryGet (KP_TABLES_MODELS, 255, out, sizeof(out)) == KP_TABLES_OK && !out[0]);
	SV_WideTablesShutdown ();
}

// EntrySet and EntryGet: every status, the classic range and the wide one
static void test_config_string (void)
{
	char	out[MAX_QPATH], longname[MAX_QPATH + 1];

	Setup ();
	TEST_ASSERT (Level (10, true));
	TEST_CHECK (ext->EntrySet (KP_TABLES_SOUNDS, 400, "x") == KP_TABLES_NOT_WIDE);
	TEST_CHECK (ext->EntryGet (KP_TABLES_SOUNDS, 400, out, sizeof(out)) == KP_TABLES_NOT_WIDE);
	TEST_ASSERT (ext->SizesDeclare (300, 500, 300) == KP_TABLES_OK);
	memset (longname, 'a', MAX_QPATH);
	longname[MAX_QPATH] = 0;
	TEST_CHECK (ext->EntrySet (0, 1, "x") == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->EntrySet (5, 1, "x") == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->EntrySet (KP_TABLES_MODELS, 0, "x") == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->EntrySet (KP_TABLES_MODELS, 300, "x") == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->EntrySet (KP_TABLES_MODELS, 299, NULL) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->EntrySet (KP_TABLES_MODELS, 299, longname) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->EntrySet (KP_TABLES_MODELS, 299, longname + 1) == KP_TABLES_OK);		// 63 bytes
	TEST_CHECK (ext->EntrySet (KP_TABLES_MODELSKINS, 299, "abc") == KP_TABLES_OK);
	TEST_CHECK (ext->EntryGet (KP_TABLES_MODELSKINS, 299, out, sizeof(out)) == KP_TABLES_OK && !strcmp (out, "abc"));
	strcpy (out, "junk");
	TEST_CHECK (ext->EntryGet (KP_TABLES_MODELSKINS, 299, out, 3) == KP_TABLES_BAD_VALUE && !strcmp (out, "junk"));
	TEST_CHECK (ext->EntryGet (KP_TABLES_MODELSKINS, 299, out, 4) == KP_TABLES_OK);
	TEST_CHECK (ext->EntryGet (KP_TABLES_MODELSKINS, 299, NULL, 4) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->EntryGet (KP_TABLES_MODELSKINS, 0, out, 4) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->EntryGet (KP_TABLES_SOUNDS, 500, out, 4) == KP_TABLES_BAD_VALUE);
	// a classic index is the configuration string
	SV_WideTablesSpawned ();
	sv.state = ss_game;
	TEST_CHECK (ext->EntrySet (KP_TABLES_SOUNDS, 1, "sound/a.wav") == KP_TABLES_OK);
	TEST_CHECK (!strcmp (sv.configstrings[CS_SOUNDS + 1], "sound/a.wav") && fake_sent_index == CS_SOUNDS + 1);
	TEST_CHECK (fake_kpnp_count == 0);
	// a wide one goes to KPNP
	TEST_CHECK (ext->EntrySet (KP_TABLES_SOUNDS, 450, "sound/b.wav") == KP_TABLES_OK);
	TEST_CHECK (fake_kpnp_count == 1 && fake_kpnp_table == RT_SOUNDS && fake_kpnp_index == 450);
	TEST_CHECK (!strcmp (SV_TableName (RT_SOUNDS, 450), "sound/b.wav"));
	SV_WideTablesShutdown ();
}

// setting while the level loads sends nothing
static void test_set_loading (void)
{
	Setup ();
	TEST_ASSERT (Level (10, true));
	TEST_ASSERT (ext->SizesDeclare (300, 500, 300) == KP_TABLES_OK);
	TEST_CHECK (SV_TableSet (RT_SOUNDS, 3, "sound/c.wav") && SV_TableSet (RT_SOUNDS, 450, "sound/d.wav"));
	TEST_CHECK (fake_sent_index == -1 && fake_kpnp_count == 0);
	Spawned ();
	TEST_CHECK (SV_TableSet (RT_SOUNDS, 4, "sound/e.wav") && fake_sent_index == CS_SOUNDS + 4);
	TEST_CHECK (!SV_TableSet (RT_SOUNDS, 500, "x") && !SV_TableSet (RT_SOUNDS, -1, "x"));
	TEST_CHECK (!SV_TableSet (RT_SOUNDS, 5, NULL));
	TEST_CHECK (SV_TableName (RT_SOUNDS, -1)[0] == 0 && SV_TableName (RT_SOUNDS, 500)[0] == 0);
	SV_WideTablesShutdown ();
}

// a temporary file for a trailer, holding fill when it is given
static FILE *Trailer (const char *fill)
{
	FILE	*f = tmpfile ();

	TEST_ASSERT (f != NULL);
	if (f && fill)
		fputs (fill, f);
	return f;
}

// a level with wide tables written and read back, into a level that declares the same
static void test_trailer_round_trip (void)
{
	FILE	*f;
	char	buf[4096];
	long	size;

	Setup ();
	TEST_ASSERT (Level (10, true));
	f = Trailer (NULL);
	SV_WideTablesWrite (f);
	TEST_CHECK (ftell (f) == 0);					// a level without wide tables adds nothing to the file
	TEST_ASSERT (ext->SizesDeclare (300, 500, 300) == KP_TABLES_OK);
	TEST_ASSERT (SV_TableSet (RT_MODELS, 280, "models/wide.md2") && SV_TableSet (RT_SOUNDS, 400, "sound/wide.wav")
		&& SV_TableSet (RT_IMAGES, 299, "pics/wide.tga") && SV_TableSet (RT_MODELSKINS, 290, "skin"));
	SV_WideTablesWrite (f);
	size = ftell (f);
	TEST_CHECK (size == 4 + 16 + (44 + 116 + 44 + 44) * MAX_QPATH);
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (fread (buf, 1, 4, f) == 4 && !memcmp (buf, "KPWT", 4));
	TEST_CHECK (fread (buf, 1, 4, f) == 4 && buf[0] == 44 && buf[1] == 1 && buf[2] == 0);	// 300, little-endian
	fseek (f, 0, SEEK_SET);

	TEST_ASSERT (Level (10, true));
	TEST_ASSERT (ext->SizesDeclare (256, 384, 256) == KP_TABLES_OK);
	TEST_CHECK (SV_WideTablesRead (f));
	TEST_CHECK (SV_TableSize (RT_MODELS) == 300 && SV_TableSize (RT_SOUNDS) == 500 && SV_TableSize (RT_IMAGES) == 300);
	TEST_CHECK (!strcmp (SV_TableName (RT_MODELS, 280), "models/wide.md2"));
	TEST_CHECK (!strcmp (SV_TableName (RT_SOUNDS, 400), "sound/wide.wav"));
	TEST_CHECK (!strcmp (SV_TableName (RT_IMAGES, 299), "pics/wide.tga"));
	TEST_CHECK (!strcmp (SV_TableName (RT_MODELSKINS, 290), "skin"));
	TEST_CHECK (ftell (f) == size);
	fclose (f);
	SV_WideTablesShutdown ();
}

static void test_trailer_refused (void)
{
	FILE	*f;
	char	buf[MAX_QPATH];
	int		sizes[4] = { 300, 500, 300, 300 }, i;

	Setup ();
	TEST_ASSERT (Level (10, true));
	TEST_ASSERT (ext->SizesDeclare (300, 500, 300) == KP_TABLES_OK);
	sv.configstrings[CS_MODELSKINS + 255][0] = 'x';				// the reserved index's skins the file's strings held
	f = Trailer (NULL);
	TEST_CHECK (SV_WideTablesRead (f));							// no bytes: a save of the level without wide tables
	TEST_CHECK (!sv.configstrings[CS_MODELSKINS + 255][0]);
	sv.configstrings[CS_MODELS + 255][0] = 'x';					// a model at the reserved index: refused
	TEST_CHECK (!SV_WideTablesRead (f));
	sv.configstrings[CS_MODELS + 255][0] = 0;
	fclose (f);

	f = Trailer ("KPWX");										// another tag
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (!SV_WideTablesRead (f));
	fclose (f);
	f = Trailer ("KP");											// a short tag
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (!SV_WideTablesRead (f));
	fclose (f);
	f = Trailer ("KPWT\x2c\x01");								// short sizes
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (!SV_WideTablesRead (f));
	fclose (f);

	f = Trailer ("KPWT");										// sizes below the classic ones, and then ones that differ
	for (i = 0; i < 4; i++)
		fwrite ((int[]){ 255, 0, 0, 0 }, 1, 4, f);
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (!SV_WideTablesRead (f));
	fclose (f);
	f = Trailer ("KPWT");
	sizes[3] = 301;
	for (i = 0; i < 4; i++)
		fwrite (&sizes[i], 4, 1, f);
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (!SV_WideTablesRead (f));						// skins not the models'
	fclose (f);
	f = Trailer ("KPWT");
	sizes[0] = INT_MAX;
	sizes[3] = INT_MAX;
	for (i = 0; i < 4; i++)
		fwrite (&sizes[i], 4, 1, f);
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (!SV_WideTablesRead (f));						// past the bound
	fclose (f);

	f = Trailer ("KPWT");										// the entries cut short
	sizes[0] = sizes[3] = 300;
	for (i = 0; i < 4; i++)
		fwrite (&sizes[i], 4, 1, f);
	memset (buf, 'a', sizeof(buf));
	fwrite (buf, 1, sizeof(buf), f);
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (!SV_WideTablesRead (f));
	fclose (f);

	TEST_ASSERT (Level (10, true));								// a trailer on a level without wide tables
	f = Trailer ("KPWT");
	sizes[0] = sizes[3] = 256;
	sizes[1] = 384;
	sizes[2] = 256;
	for (i = 0; i < 4; i++)
		fwrite (&sizes[i], 4, 1, f);
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (!SV_WideTablesRead (f));
	fclose (f);
	SV_WideTablesShutdown ();
}

// a trailer larger than the declaration grows the tables; a string without its zero is cut
static void test_trailer_grows (void)
{
	FILE	*f;
	char	entry[MAX_QPATH];
	int		sizes[4] = { 257, 384, 256, 257 }, i;

	Setup ();
	TEST_ASSERT (Level (10, true));
	TEST_ASSERT (ext->SizesDeclare (256, 384, 256) == KP_TABLES_OK);
	f = Trailer ("KPWT");
	for (i = 0; i < 4; i++)
		fwrite (&sizes[i], 4, 1, f);
	memset (entry, 'z', sizeof(entry));
	fwrite (entry, 1, sizeof(entry), f);						// the model's entry, no terminating zero
	memset (entry, 0, sizeof(entry));
	fwrite (entry, 1, sizeof(entry), f);						// its skins
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (SV_WideTablesRead (f));
	TEST_CHECK (SV_TableSize (RT_MODELS) == 257 && strlen (SV_TableName (RT_MODELS, 256)) == MAX_QPATH - 1);
	fclose (f);
	SV_WideTablesShutdown ();
}

// a trailer smaller than the declaration: the level keeps its sizes, and its entries past the file's are emptied
static void test_trailer_smaller (void)
{
	FILE	*f;
	char	entry[MAX_QPATH] = "models/saved.md2";
	int		sizes[4] = { 257, 384, 256, 257 }, i;

	Setup ();
	TEST_ASSERT (Level (10, true));
	TEST_ASSERT (ext->SizesDeclare (300, 400, 256) == KP_TABLES_OK);
	TEST_ASSERT (SV_TableSet (RT_MODELS, 256, "models/spawned.md2") && SV_TableSet (RT_MODELS, 280, "models/late.md2"));
	TEST_ASSERT (SV_TableSet (RT_SOUNDS, 390, "sound/late.wav"));
	f = Trailer ("KPWT");
	for (i = 0; i < 4; i++)
		fwrite (&sizes[i], 4, 1, f);
	fwrite (entry, 1, sizeof(entry), f);						// the model at 256
	memset (entry, 0, sizeof(entry));
	fwrite (entry, 1, sizeof(entry), f);						// its skins
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (SV_WideTablesRead (f));
	TEST_CHECK (SV_TableSize (RT_MODELS) == 300 && SV_TableSize (RT_SOUNDS) == 400);
	TEST_CHECK (!strcmp (SV_TableName (RT_MODELS, 256), "models/saved.md2"));
	TEST_CHECK (!SV_TableName (RT_MODELS, 280)[0] && !SV_TableName (RT_SOUNDS, 390)[0]);
	fclose (f);

	f = Trailer (NULL);											// no trailer: classic save empties every wide entry
	TEST_CHECK (SV_WideTablesRead (f));
	TEST_CHECK (!SV_TableName (RT_MODELS, 256)[0]);
	fclose (f);
	SV_WideTablesShutdown ();
}

// once the level's part layouts take entries, a declaration, a second one and a save's trailer are held to the bound
// with them: the sum that fit without them is refused
static void test_declare_with_layouts (void)
{
	const int	room = KPNP_TABLE_ENTRIES - (int)RT_LevelEntries ((int[RT_NUM]){ 0, 300, 500, 300, 300 });
	FILE		*f;

	Setup ();
	TEST_ASSERT (Level (10, true));
	fake_layout_entries = 2;
	TEST_CHECK (ext->SizesDeclare (20000, 12000, 11584) == KP_TABLES_BAD_VALUE);
	TEST_CHECK (ext->SizesDeclare (20000, 12000, 11582) == KP_TABLES_OK);
	// a second declaration may not grow past it
	TEST_CHECK (ext->SizesDeclare (20000, 12000, 11583) == KP_TABLES_BAD_VALUE);

	fake_layout_entries = 0;
	TEST_ASSERT (Level (10, true));
	TEST_ASSERT (ext->SizesDeclare (300, 500, 300) == KP_TABLES_OK);
	f = Trailer (NULL);
	SV_WideTablesWrite (f);
	TEST_ASSERT (Level (10, true));
	TEST_ASSERT (ext->SizesDeclare (256, 384, 256) == KP_TABLES_OK);
	fake_layout_entries = room + 1;
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (!SV_WideTablesRead (f));
	fake_layout_entries = room;
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (SV_WideTablesRead (f) && SV_TableSize (RT_SOUNDS) == 500);
	fclose (f);
	fake_layout_entries = 0;
	SV_WideTablesShutdown ();
}

// the level's lights take entries as its part layouts do: alone, and with the layouts, a trailer that fit without
// them is refused once their sum passes the room
static void test_declare_with_lights (void)
{
	const int	room = KPNP_TABLE_ENTRIES - (int)RT_LevelEntries ((int[RT_NUM]){ 0, 300, 500, 300, 300 });
	FILE		*f;

	Setup ();
	TEST_ASSERT (Level (10, true));
	TEST_ASSERT (ext->SizesDeclare (300, 500, 300) == KP_TABLES_OK);
	f = Trailer (NULL);
	SV_WideTablesWrite (f);
	TEST_ASSERT (Level (10, true));
	TEST_ASSERT (ext->SizesDeclare (256, 384, 256) == KP_TABLES_OK);
	fake_light_entries = room + 1;
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (!SV_WideTablesRead (f));
	fake_light_entries = room;
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (SV_WideTablesRead (f) && SV_TableSize (RT_SOUNDS) == 500);
	TEST_ASSERT (Level (10, true));
	TEST_ASSERT (ext->SizesDeclare (256, 384, 256) == KP_TABLES_OK);
	fake_light_entries = room / 2;
	fake_layout_entries = room - room / 2 + 1;		// each fits alone, their sum does not
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (!SV_WideTablesRead (f));
	fake_layout_entries = room - room / 2;
	fseek (f, 0, SEEK_SET);
	TEST_CHECK (SV_WideTablesRead (f) && SV_TableSize (RT_SOUNDS) == 500);
	fclose (f);
	fake_layout_entries = fake_light_entries = 0;
	SV_WideTablesShutdown ();
}

// memory that cannot be had: a declaration is UNAVAILABLE, a trailer is refused, a level whose brush models pass a classic table cannot begin, and nothing changed
static void test_no_memory (void)
{
	FILE	*f;
	int		sizes[4] = { 400, 384, 256, 400 }, i;

	Setup ();
	TEST_ASSERT (Level (10, true));
	fake_alloc_pass = 0;
	TEST_CHECK (ext->SizesDeclare (400, 384, 256) == KP_TABLES_UNAVAILABLE);
	TEST_CHECK (!SV_WideTablesLevel () && SV_TableSize (RT_MODELS) == MAX_MODELS);
	fake_alloc_pass = 1;										// the first table grows, the second does not: all or nothing
	TEST_CHECK (ext->SizesDeclare (400, 500, 256) == KP_TABLES_UNAVAILABLE);
	TEST_CHECK (!SV_WideTablesLevel () && SV_TableSize (RT_MODELS) == MAX_MODELS && SV_TableSize (RT_SOUNDS) == MAX_SOUNDS);
	fake_alloc_pass = -1;
	TEST_CHECK (ext->SizesDeclare (400, 500, 256) == KP_TABLES_OK);

	f = Trailer ("KPWT");
	sizes[0] = sizes[3] = 600;
	for (i = 0; i < 4; i++)
		fwrite (&sizes[i], 4, 1, f);
	fseek (f, 0, SEEK_SET);
	fake_alloc_pass = 0;
	TEST_CHECK (!SV_WideTablesRead (f));
	TEST_CHECK (SV_TableSize (RT_MODELS) == 400);
	fclose (f);
	fake_alloc_pass = -1;

	fake_alloc_pass = 0;										// a map that fits a classic table needs no memory
	TEST_CHECK (Level (10, true));
	TEST_CHECK (!Level (300, true));							// the held brush models do not fit
	TEST_CHECK (SV_TableSize (RT_MODELS) == MAX_MODELS && !SV_WideTablesLevel ());
	fake_alloc_pass = 1;										// the models' names fit, their skins' do not
	TEST_CHECK (!Level (300, true));
	TEST_CHECK (SV_TableSize (RT_MODELS) == MAX_MODELS && !SV_WideTablesLevel ());
	fake_alloc_pass = -1;
	SV_WideTablesShutdown ();
}

// a level that ends frees everything (the sanitizer build sees a leak), and the next starts from the classic sizes
static void test_shutdown (void)
{
	kp_tables_info_t	info;

	Setup ();
	SV_WideTablesShutdown ();
	TEST_ASSERT (Level (300, true));
	TEST_ASSERT (ext->SizesDeclare (400, 500, 600) == KP_TABLES_OK);
	TEST_ASSERT (Level (10, true));								// a next level frees the last one's
	TEST_CHECK (SV_TableSize (RT_MODELS) == MAX_MODELS && SV_TableSize (RT_IMAGES) == MAX_IMAGES && !SV_WideTablesLevel ());
	SV_WideTablesShutdown ();
	TEST_CHECK (ext->SizesGet (&info) == KP_TABLES_OK && info.models == MAX_MODELS && info.brush_models == 0);
	TEST_CHECK (ext->SizesDeclare (400, 500, 600) == KP_TABLES_BAD_TIME);
	free (sv.models);
	sv.models = NULL;
}

TEST_LIST = {
	{"registered", test_registered},
	{"declare_statuses", test_declare_statuses},
	{"declare_sum", test_declare_sum},
	{"tables_fit", test_tables_fit},
	{"tables_fit_reserve", test_tables_fit_reserve},
	{"declare_with_layouts", test_declare_with_layouts},
	{"declare_with_lights", test_declare_with_lights},
	{"declare_unavailable", test_declare_unavailable},
	{"get_tables", test_get_tables},
	{"brush_held", test_brush_held},
	{"table_full", test_table_full},
	{"brush_254", test_brush_254},
	{"reserved", test_reserved},
	{"config_string", test_config_string},
	{"set_loading", test_set_loading},
	{"trailer_round_trip", test_trailer_round_trip},
	{"trailer_refused", test_trailer_refused},
	{"trailer_grows", test_trailer_grows},
	{"trailer_smaller", test_trailer_smaller},
	{"no_memory", test_no_memory},
	{"shutdown", test_shutdown},
	{NULL, NULL}
};
