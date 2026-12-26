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
// unit tests of the client's resource tables (client/cl_tables.c): the blocks cl's table members point at
#include <string.h>

#include "acutest.h"
#include "fakes.h"
#include "../../client/client.h"

client_state_t	cl;

// ---- the client services cl_tables.c calls ----

_Noreturn void Sys_Error (char *error, ...)
{
	(void)error;
	abort ();
}

void CL_ConfigString (int index, const char *s, int skinlen)
{
	(void)skinlen;
	snprintf (cl.configstrings[index], sizeof(cl.configstrings[index]), "%s", s);
}

void CL_CopyString (char *dst, const char *src, int size)
{
	snprintf (dst, size, "%s", src);
}

static int	update_calls, update_table, update_index, update_skinlen;

void CL_TableUpdate (restable_t t, int index, int skinlen)
{
	update_calls++;
	update_table = t;
	update_index = index;
	update_skinlen = skinlen;
}

// ---- the tests ----

// a level's clear, as CL_ClearState does it
static void Fresh (void)
{
	memset (&cl, 0, sizeof(cl));
	CL_TablesReset ();
	update_calls = 0;
}

// the tables start at protocol 32's sizes and every block exists; a second start keeps them whole
static void test_init (void)
{
	CL_TablesInit ();
	CL_TablesInit ();
	TEST_CHECK (cl.model_draw && cl.model_missing && cl.model_clip && cl.sound_precache && cl.image_precache);
	TEST_CHECK (cl.num_models == MAX_MODELS && cl.num_sounds == MAX_SOUNDS && cl.num_images == MAX_IMAGES
		&& cl.num_modelskins == MAX_MODELS);
}

// the models grow, their skins separately; the new entries are zero and the blocks hold them
static void test_grow_models (void)
{
	CL_TablesInit ();
	Fresh ();
	TEST_CHECK (CL_TablesGrow (RT_MODELS, 600));
	TEST_CHECK (cl.num_models == 600 && cl.num_modelskins == MAX_MODELS);
	TEST_CHECK (CL_TablesGrow (RT_MODELSKINS, 600));
	TEST_CHECK (cl.num_modelskins == 600);
	TEST_CHECK (cl.model_draw[599] == NULL && !cl.model_missing[599] && cl.model_clip[599] == NULL);
	cl.model_draw[599] = (struct model_s *)&cl;
	cl.model_missing[599] = true;
	cl.model_clip[599] = (struct cmodel_s *)&cl;
	TEST_CHECK (cl.model_draw[599] && cl.model_missing[599] && cl.model_clip[599]);
	TEST_CHECK (cl.num_sounds == MAX_SOUNDS && cl.num_images == MAX_IMAGES);
}

// the skins table may arrive before the models': it holds its entries on its own
static void test_grow_skins_first (void)
{
	Fresh ();
	TEST_CHECK (CL_TablesGrow (RT_MODELSKINS, 300));
	TEST_CHECK (cl.num_modelskins == 300 && cl.num_models == MAX_MODELS);
	CL_TableEntry (RT_MODELSKINS, 290, "abc", 3);
	TEST_CHECK (!strcmp (CL_TableName (RT_MODELSKINS, 290), "abc") && !strcmp (CL_TableName (RT_MODELS, 290), ""));
	TEST_CHECK (CL_TablesGrow (RT_MODELS, 300) && cl.num_models == 300);
	TEST_CHECK (!strcmp (CL_TableName (RT_MODELSKINS, 290), "abc"));
}

static void test_grow_sounds_images (void)
{
	Fresh ();
	TEST_CHECK (CL_TablesGrow (RT_SOUNDS, 1000));
	TEST_CHECK (cl.num_sounds == 1000 && cl.sound_precache[999] == NULL);
	cl.sound_precache[999] = (struct sfx_s *)&cl;
	TEST_CHECK (CL_TablesGrow (RT_IMAGES, 900));
	TEST_CHECK (cl.num_images == 900 && cl.image_precache[899] == NULL);
	cl.image_precache[899] = (struct image_s *)&cl;
	TEST_CHECK (cl.num_models == MAX_MODELS && cl.sound_precache[999] && cl.image_precache[899]);
}

// growth far past the first blocks (which then move): cl's members follow the blocks, and every entry of every table
// is written and read back through them
static void test_grow_far (void)
{
	enum { GROWN = 60000 };
	static const int	steps[] = { 300, 2000, 20000, GROWN };
	char				name[MAX_QPATH];
	int					s, t, i;

	Fresh ();
	for (s = 0; s < (int)(sizeof(steps) / sizeof(steps[0])); s++)
		for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
			TEST_CHECK (CL_TablesGrow ((restable_t)t, steps[s]));
	TEST_CHECK (cl.num_models == GROWN && cl.num_sounds == GROWN && cl.num_images == GROWN && cl.num_modelskins == GROWN);
	for (i = 0; i < GROWN; i++)
	{
		cl.model_draw[i] = (struct model_s *)&cl.model_draw[i];
		cl.model_missing[i] = true;
		cl.model_clip[i] = (struct cmodel_s *)&cl.model_clip[i];
		cl.sound_precache[i] = (struct sfx_s *)&cl.sound_precache[i];
		cl.image_precache[i] = (struct image_s *)&cl.image_precache[i];
		snprintf (name, sizeof(name), "n%i", i);
		for (t = RT_MODELS; t <= RT_MODELSKINS; t++)
			CL_TableEntry ((restable_t)t, i, name, 0);
	}
	for (i = 0; i < GROWN; i++)
	{
		snprintf (name, sizeof(name), "n%i", i);
		if (!TEST_CHECK (cl.model_draw[i] == (struct model_s *)&cl.model_draw[i] && cl.model_missing[i]
			&& cl.model_clip[i] == (struct cmodel_s *)&cl.model_clip[i]
			&& cl.sound_precache[i] == (struct sfx_s *)&cl.sound_precache[i]
			&& cl.image_precache[i] == (struct image_s *)&cl.image_precache[i]
			&& !strcmp (CL_TableName (RT_MODELS, i), name) && !strcmp (CL_TableName (RT_SOUNDS, i), name)
			&& !strcmp (CL_TableName (RT_IMAGES, i), name) && !strcmp (CL_TableName (RT_MODELSKINS, i), name)))
		{
			TEST_MSG ("entry %i", i);
			break;
		}
	}
	Fresh ();
	TEST_CHECK (cl.num_models == MAX_MODELS && cl.model_draw[MAX_MODELS - 1] == NULL);
}

// a table at or below its size is accepted and unchanged; a bad table or count is refused
static void test_grow_noop_and_bad (void)
{
	Fresh ();
	TEST_CHECK (CL_TablesGrow (RT_MODELS, MAX_MODELS));
	TEST_CHECK (CL_TablesGrow (RT_SOUNDS, 10));
	TEST_CHECK (cl.num_models == MAX_MODELS && cl.num_sounds == MAX_SOUNDS);
	TEST_CHECK (CL_TablesGrow (RT_MODELS, 400));
	TEST_CHECK (CL_TablesGrow (RT_MODELS, 300));		// never shrinks within a level
	TEST_CHECK (cl.num_models == 400);
	TEST_CHECK (!CL_TablesGrow (RT_MODELS, -1));
	TEST_CHECK (!CL_TablesGrow (RT_NUM, 300));
	TEST_CHECK (cl.num_models == 400);
}

// names: the classic range is the configuration strings, past it the table's own; an index outside reads ""
static void test_names (void)
{
	Fresh ();
	CL_TableEntry (RT_MODELS, 255, "models/a.mdx", 0);
	TEST_CHECK (!strcmp (cl.configstrings[CS_MODELS + 255], "models/a.mdx"));
	TEST_CHECK (!strcmp (CL_TableName (RT_MODELS, 255), "models/a.mdx"));
	TEST_CHECK (!strcmp (CL_TableName (RT_MODELS, 256), ""));
	CL_TableEntry (RT_MODELS, 256, "models/b.mdx", 0);		// outside the table: nothing
	TEST_CHECK (update_calls == 0 && !strcmp (CL_TableName (RT_MODELS, 256), ""));

	TEST_CHECK (CL_TablesGrow (RT_MODELS, 300) && CL_TablesGrow (RT_MODELSKINS, 300));
	CL_TableEntry (RT_MODELS, 256, "models/b.mdx", 0);
	CL_TableEntry (RT_MODELS, 299, "models/c.mdx", 0);
	TEST_CHECK (!strcmp (CL_TableName (RT_MODELS, 255), "models/a.mdx"));
	TEST_CHECK (!strcmp (CL_TableName (RT_MODELS, 256), "models/b.mdx"));
	TEST_CHECK (!strcmp (CL_TableName (RT_MODELS, 299), "models/c.mdx"));
	TEST_CHECK (!strcmp (CL_TableName (RT_MODELS, 300), "") && !strcmp (CL_TableName (RT_MODELS, -1), ""));
	TEST_CHECK (update_calls == 2 && update_table == RT_MODELS && update_index == 299 && update_skinlen == 0);

	CL_TableEntry (RT_MODELSKINS, 280, "abcdef", 3);
	TEST_CHECK (!strcmp (CL_TableName (RT_MODELSKINS, 280), "abcdef") && update_skinlen == 3);
	TEST_CHECK (!strcmp (CL_TableName (RT_MODELS, 280), ""));
	TEST_CHECK (!strcmp (CL_TableSlot (RT_MODELS, 299), "models/c.mdx") && CL_TableSlot (RT_MODELS, 300) == NULL);

	TEST_CHECK (CL_TablesGrow (RT_SOUNDS, 500));
	CL_TableEntry (RT_SOUNDS, 499, "sound/x.wav", 0);
	TEST_CHECK (!strcmp (CL_TableName (RT_SOUNDS, 499), "sound/x.wav"));
	TEST_CHECK (!strcmp (CL_TableName (RT_SOUNDS, 383), "") && !strcmp (CL_TableName (RT_SOUNDS, 384), ""));
}

// a name too long for an entry is cut, not run over the next
static void test_long_name (void)
{
	char	name[MAX_QPATH * 2];

	Fresh ();
	TEST_CHECK (CL_TablesGrow (RT_IMAGES, 300));
	memset (name, 'a', sizeof(name));
	name[sizeof(name) - 1] = 0;
	CL_TableEntry (RT_IMAGES, 256, name, 0);
	CL_TableEntry (RT_IMAGES, 257, "/b", 0);
	TEST_CHECK (strlen (CL_TableName (RT_IMAGES, 256)) == MAX_QPATH - 1);
	TEST_CHECK (!strcmp (CL_TableName (RT_IMAGES, 257), "/b"));
}

// once the level is loaded a table that would change size is refused; one that would not is accepted
static void test_grow_after_load (void)
{
	Fresh ();
	TEST_CHECK (CL_TablesGrow (RT_MODELS, 300));
	cl.refresh_prepped = true;
	TEST_CHECK (!CL_TablesGrow (RT_MODELS, 301));
	TEST_CHECK (!CL_TablesGrow (RT_SOUNDS, 400));
	TEST_CHECK (CL_TablesGrow (RT_MODELS, 300) && CL_TablesGrow (RT_SOUNDS, MAX_SOUNDS));
	TEST_CHECK (cl.num_models == 300 && cl.num_sounds == MAX_SOUNDS);
	cl.refresh_prepped = false;
	cl.sound_prepped = true;
	TEST_CHECK (!CL_TablesGrow (RT_IMAGES, 300) && cl.num_images == MAX_IMAGES);
}

// memory that cannot be had: the table as it was (only where a count of entries can outgrow the address space)
static void test_grow_no_memory (void)
{
	Fresh ();
	TEST_CHECK (CL_TablesGrow (RT_MODELS, 300));
	cl.model_draw[299] = (struct model_s *)&cl;
	if (sizeof(size_t) == 4)
	{
		TEST_CHECK (!CL_TablesGrow (RT_MODELS, 0x7ffffff0));
		TEST_CHECK (!CL_TablesGrow (RT_SOUNDS, 0x40000000));
		TEST_CHECK (cl.num_models == 300 && cl.num_sounds == MAX_SOUNDS && cl.model_draw[299]);
		TEST_CHECK (CL_TablesGrow (RT_MODELS, 310));
	}
}

// a level's clear gives back the classic sizes, zeroed, and the blocks are never NULL
static void test_reset (void)
{
	Fresh ();
	TEST_CHECK (CL_TablesGrow (RT_MODELS, 300) && CL_TablesGrow (RT_SOUNDS, 400) && CL_TablesGrow (RT_IMAGES, 300));
	cl.model_draw[MAX_MODELS - 1] = (struct model_s *)&cl;
	cl.sound_precache[5] = (struct sfx_s *)&cl;
	CL_TableEntry (RT_MODELS, 270, "models/z.mdx", 0);
	Fresh ();
	TEST_CHECK (cl.model_draw && cl.model_missing && cl.model_clip && cl.sound_precache && cl.image_precache);
	TEST_CHECK (cl.num_models == MAX_MODELS && cl.num_modelskins == MAX_MODELS && cl.num_sounds == MAX_SOUNDS
		&& cl.num_images == MAX_IMAGES);
	TEST_CHECK (cl.model_draw[MAX_MODELS - 1] == NULL && cl.sound_precache[5] == NULL);
	TEST_CHECK (!strcmp (CL_TableName (RT_MODELS, 270), "") && CL_TableSlot (RT_MODELS, 270) == NULL);
	TEST_CHECK (CL_TablesGrow (RT_MODELS, 300));		// and a level can grow them again, zeroed
	TEST_CHECK (cl.model_draw[299] == NULL && !strcmp (CL_TableName (RT_MODELS, 270), ""));
}

TEST_LIST = {
	{"init", test_init},
	{"grow_models", test_grow_models},
	{"grow_skins_first", test_grow_skins_first},
	{"grow_sounds_images", test_grow_sounds_images},
	{"grow_far", test_grow_far},
	{"grow_noop_and_bad", test_grow_noop_and_bad},
	{"names", test_names},
	{"long_name", test_long_name},
	{"grow_after_load", test_grow_after_load},
	{"grow_no_memory", test_grow_no_memory},
	{"reset", test_reset},
	{NULL, NULL}
};
