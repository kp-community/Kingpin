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
// unit tests of a game library's sounds (server/sv_sound.c, game/kp_sound.h): the table offered under its name, its
// size and Start, and SV_SoundUsed following the registry. The extension registry is a fake that keeps the table and
// answers whether the name was looked up.
//
// Partitions (function, partition, representative input, case):
//
//   SV_SoundRegister   one registration                the name, the table                    table
//   the table          its size and its calls          size covers Start; KP_SOUND_HAS true   table
//   SV_SoundUsed       the name looked up or not       true, false                            sound_used
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_sound.h"

static const char				*registered;	// what SV_RegisterExtension was given last
static const kp_sound_draft1_t	*table;
static qboolean					requested;		// SV_ExtensionRequested's answer for the sound extension

void SV_RegisterExtension (const char *name, const void *t)
{
	registered = name;
	table = t;
}

qboolean SV_ExtensionRequested (const char *name)
{
	return !strcmp (name, KP_SOUND_DRAFT1) && requested;
}

// the table is registered under KP_DRAFT_SOUND_1, its size is its own and Start is in it
static void test_table (void)
{
	Fake_Reset ();
	registered = NULL;
	table = NULL;
	SV_SoundRegister ();
	TEST_ASSERT (registered && table);
	TEST_CHECK (!strcmp (registered, "KP_DRAFT_SOUND_1"));
	TEST_CHECK (table->size == (int32_t)sizeof(kp_sound_draft1_t));
	TEST_CHECK (KP_SOUND_HAS (table, Start) && table->Start != NULL);
	TEST_CHECK (!KP_SOUND_HAS ((const kp_sound_draft1_t *)NULL, Start));
}

// SV_SoundUsed is whether the loaded library has looked the name up
static void test_sound_used (void)
{
	Fake_Reset ();
	requested = false;
	TEST_CHECK (!SV_SoundUsed ());
	requested = true;
	TEST_CHECK (SV_SoundUsed ());
}

TEST_LIST =
{
	{ "table", test_table },
	{ "sound_used", test_sound_used },
	{ NULL, NULL }
};
