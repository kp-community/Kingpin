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
// unit tests of the level's junior lights (client/cl_juniorcore.c): how protocol 32 and KPNP number them, the lights an
// entity's bits name, and the clear each level
#include <string.h>

#include "acutest.h"
#include "fakes.h"
#include "../../client/client.h"
#include "../../client/cl_juniorcore.h"

static kp_junior_t	pool[MAX_JUNIOR_STRINGS];
static int			count;

static void Fresh (void)
{
	CL_JuniorsClear (pool, &count);
}

// a light's string whose values all come from n
static const char *LightText (int n)
{
	static char	text[MAX_QPATH];

	snprintf (text, sizeof(text), "%i %i %i 0.5 0.25 1 %i %i", n, n + 1, n + 2, n * 10, n % 4);
	return text;
}

// slot holds the light LightText (n) gave
static void CheckLight (int slot, int n)
{
	const kp_junior_t	*light = &pool[slot];

	TEST_CHECK_ (light->org[0] == (float)n && light->org[1] == (float)(n + 1) && light->org[2] == (float)(n + 2)
		&& light->color[0] == 0.5f && light->color[1] == 0.25f && light->color[2] == 1.0f
		&& light->intensity == (float)(n * 10) && light->style == n % 4, "slot %i holds light %i", slot, n);
}

static void CheckEmpty (int slot)
{
	const kp_junior_t	*light = &pool[slot];

	TEST_CHECK_ (!light->org[0] && !light->org[1] && !light->org[2] && !light->color[0] && !light->color[1]
		&& !light->color[2] && !light->intensity && !light->style, "slot %i is empty", slot);
}

// protocol 32: the lights take the slots in the order they arrive, whatever their entries
static void test_arrival_order (void)
{
	Fresh ();
	TEST_CHECK (CL_JuniorStore (pool, &count, 5, LightText (1), false));
	TEST_CHECK (CL_JuniorStore (pool, &count, 2, LightText (2), false));
	TEST_CHECK (CL_JuniorStore (pool, &count, 9, LightText (3), false));
	TEST_CHECK (count == 3);
	CheckLight (0, 1);
	CheckLight (1, 2);
	CheckLight (2, 3);
	CheckEmpty (3);
	CheckEmpty (5);
}

// protocol 32: a light arriving at a full table is not stored
static void test_arrival_full (void)
{
	Fresh ();
	count = MAX_JUNIOR_STRINGS;
	TEST_CHECK (!CL_JuniorStore (pool, &count, 0, LightText (1), false));
	TEST_CHECK (count == MAX_JUNIOR_STRINGS);
	CheckEmpty (0);
	CheckEmpty (MAX_JUNIOR_STRINGS - 1);
}

// a short string leaves the values it lacks 0
static void test_short_string (void)
{
	Fresh ();
	memset (&pool[0], 0xff, sizeof(pool[0]));
	TEST_CHECK (CL_JuniorStore (pool, &count, 0, "1 2 3", false));
	TEST_CHECK (pool[0].org[0] == 1.0f && pool[0].org[2] == 3.0f);
	TEST_CHECK (pool[0].color[0] == 0 && pool[0].intensity == 0 && pool[0].style == 0);
}

// KPNP: an entry past a gap keeps its own index, and the count reaches it
static void test_index_gap (void)
{
	Fresh ();
	TEST_CHECK (CL_JuniorStore (pool, &count, 0, LightText (1), true));
	TEST_CHECK (CL_JuniorStore (pool, &count, 3, LightText (4), true));
	TEST_CHECK (count == 4);
	CheckLight (0, 1);
	CheckEmpty (1);
	CheckEmpty (2);
	CheckLight (3, 4);
}

// KPNP: an entry set again replaces its light and moves no other; an earlier entry leaves the count as it is
static void test_index_set_twice (void)
{
	Fresh ();
	TEST_CHECK (CL_JuniorStore (pool, &count, 0, LightText (1), true));
	TEST_CHECK (CL_JuniorStore (pool, &count, 1, LightText (2), true));
	TEST_CHECK (CL_JuniorStore (pool, &count, 2, LightText (3), true));
	TEST_CHECK (CL_JuniorStore (pool, &count, 1, LightText (7), true));
	TEST_CHECK (count == 3);
	CheckLight (0, 1);
	CheckLight (1, 7);
	CheckLight (2, 3);
}

// KPNP: a cleared entry (an empty value) leaves an empty light in its slot and moves no other
static void test_index_cleared (void)
{
	Fresh ();
	TEST_CHECK (CL_JuniorStore (pool, &count, 0, LightText (1), true));
	TEST_CHECK (CL_JuniorStore (pool, &count, 1, LightText (2), true));
	TEST_CHECK (CL_JuniorStore (pool, &count, 2, LightText (3), true));
	TEST_CHECK (CL_JuniorStore (pool, &count, 1, "", true));
	TEST_CHECK (count == 3);
	CheckLight (0, 1);
	CheckEmpty (1);
	CheckLight (2, 3);
}

// KPNP: the last entry is stored, and a full count does not refuse it
static void test_index_last (void)
{
	Fresh ();
	TEST_CHECK (CL_JuniorStore (pool, &count, MAX_JUNIOR_STRINGS - 1, LightText (5), true));
	TEST_CHECK (count == MAX_JUNIOR_STRINGS);
	TEST_CHECK (CL_JuniorStore (pool, &count, MAX_JUNIOR_STRINGS - 1, LightText (6), true));
	TEST_CHECK (count == MAX_JUNIOR_STRINGS);
	CheckLight (MAX_JUNIOR_STRINGS - 1, 6);
}

// the light bits naming the lights numbered a, b and c (0: no light), as MSG_ModelLightingBits packs them
static unsigned LightBits (int a, int b, int c)
{
	return (unsigned)a | (unsigned)b << 10 | (unsigned)c << 20;
}

// the bits name lights 1 up: each light's values come from its slot
static void test_lighting (void)
{
	model_lighting_t	ml;

	Fresh ();
	CL_JuniorStore (pool, &count, 0, LightText (1), true);
	CL_JuniorStore (pool, &count, 2, LightText (3), true);
	CL_JuniorStore (pool, &count, 4, LightText (5), true);
	memset (&ml, 0, sizeof(ml));
	CL_JuniorLighting (&ml, LightBits (5, 1, 3), pool, count);
	TEST_CHECK (ml.num_dir_lights == 3);
	TEST_CHECK (ml.light_indexes[0] == 4 && ml.light_indexes[1] == 0 && ml.light_indexes[2] == 2);
	TEST_CHECK (ml.light_orgs[0][0] == 5.0f && ml.light_intensities[0] == 50.0f && ml.light_styles[0] == 1);
	TEST_CHECK (ml.light_orgs[1][1] == 2.0f && ml.light_colors[1][1] == 0.25f);
	TEST_CHECK (ml.light_orgs[2][2] == 5.0f && ml.light_intensities[2] == 30.0f && ml.light_styles[2] == 3);
}

// the list ends at the first number 0, and at a light past the ones the level has given
static void test_lighting_ends (void)
{
	model_lighting_t	ml;

	Fresh ();
	CL_JuniorStore (pool, &count, 0, LightText (1), false);
	CL_JuniorStore (pool, &count, 1, LightText (2), false);
	pool[2].intensity = 99;		// a slot past the count: never read

	CL_JuniorLighting (&ml, LightBits (0, 1, 2), pool, count);
	TEST_CHECK (ml.num_dir_lights == 0);
	CL_JuniorLighting (&ml, LightBits (2, 0, 1), pool, count);
	TEST_CHECK (ml.num_dir_lights == 1);
	CL_JuniorLighting (&ml, LightBits (1, 3, 2), pool, count);
	TEST_CHECK (ml.num_dir_lights == 1);
	CL_JuniorLighting (&ml, LightBits (2, 1, 3), pool, count);
	TEST_CHECK (ml.num_dir_lights == 2);
	CL_JuniorLighting (&ml, LightBits (1023, 1, 1), pool, count);
	TEST_CHECK (ml.num_dir_lights == 0);
	CL_JuniorLighting (&ml, LightBits (1, 1, 1), pool, 0);
	TEST_CHECK (ml.num_dir_lights == 0);
}

// a new level starts with no lights: a gap in its entries holds no light of the last level
static void test_clear (void)
{
	model_lighting_t	ml;
	int					i;

	Fresh ();
	for (i = 0; i < 4; i++)
		CL_JuniorStore (pool, &count, i, LightText (i + 1), true);

	CL_JuniorsClear (pool, &count);
	TEST_CHECK (count == 0);
	for (i = 0; i < 4; i++)
		CheckEmpty (i);
	CL_JuniorLighting (&ml, LightBits (1, 2, 3), pool, count);
	TEST_CHECK (ml.num_dir_lights == 0);

	CL_JuniorStore (pool, &count, 2, LightText (7), true);
	TEST_CHECK (count == 3);
	CheckEmpty (1);
	CheckLight (2, 7);
	CheckEmpty (3);
	CL_JuniorLighting (&ml, LightBits (2, 3, 4), pool, count);
	TEST_CHECK (ml.num_dir_lights == 2);
	TEST_CHECK (ml.light_intensities[0] == 0 && ml.light_intensities[1] == 70.0f);
}

TEST_LIST = {
	{"arrival_order", test_arrival_order},
	{"arrival_full", test_arrival_full},
	{"short_string", test_short_string},
	{"index_gap", test_index_gap},
	{"index_set_twice", test_index_set_twice},
	{"index_cleared", test_index_cleared},
	{"index_last", test_index_last},
	{"lighting", test_lighting},
	{"lighting_ends", test_lighting_ends},
	{"clear", test_clear},
	{NULL, NULL}
};
