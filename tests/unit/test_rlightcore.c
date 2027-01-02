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
// unit tests of the scene's lights' pure functions (ref_gl/gl_rlightcore.c): the checks and the prepared frame
//
//   RL_Check        size, light_size, counts, bytes of the records and of the keys, NULL    set_*
//                   arrays, keys, a valid set
//   RL_LightValid   kind, flags, each number's range and finiteness, axes, holder, flare   light_*
//   RL_LightAt      a stride past the record, a record that ends at flare_origin           light_at_*
//   RL_Grow         a count of 0 with no array, growing by doubling, a count too large     grow_*
//   RL_Prepare      passes, cookies, lights out of view, cells and their order, the atlas   prepare_*
//                   grid, near planes, a block's numbers, a cell's surfaces and entities
//   RL_BoxLit, RL_MaxCells                                                                   box_lit, max_cells
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../qcommon/qfiles.h"
#include "../../ref_gl/gl_rlightcore.h"

#include "../../ref_gl/gl_model.h"

struct image_s { int id; };		// the cookies are only pointers to one

static volatile float	vnan, vinf;		// a NaN and an infinity that the compiler does not fold

static void init_nonfinite (void)
{
	vinf = 3.0e38f;
	vinf = vinf * 10.0f;
	vnan = vinf - vinf;
}

static rlight_t good_point (void)
{
	rlight_t	light;

	memset (&light, 0, sizeof (light));
	light.kind = RLIGHT_POINT;
	light.color[0] = light.color[1] = light.color[2] = 1.0f;
	light.range = 300.0f;
	return light;
}

static rlight_t good_spot (void)
{
	rlight_t	light = good_point ();

	light.kind = RLIGHT_SPOT;
	light.forward[0] = 1.0f;
	light.up[2] = 1.0f;
	light.cone = 60.0f;
	light.cone_inner = 30.0f;
	return light;
}

static rlights_t good_set (const rlight_t *lights, int count, const int *keys, int num_keys)
{
	rlights_t	set;

	set.size = (int)sizeof (set);
	set.light_size = (int)sizeof (rlight_t);
	set.count = count;
	set.num_keys = num_keys;
	set.lights = lights;
	set.keys = keys;
	return set;
}

static void check_refused (const rlight_t *light, rl_reason_t want)
{
	rl_reason_t		why = RL_OK;

	TEST_CHECK (!RL_LightValid (light, &why));
	TEST_CHECK (why == want);
	TEST_MSG ("got %d, want %d", (int)why, (int)want);
}

static void test_set_valid (void)
{
	rlight_t	light = good_point ();
	int			keys[2] = { 0, 5 };
	rlights_t	set = good_set (&light, 1, keys, 2);

	TEST_CHECK (RL_Check (&set) == RL_OK);
	set = good_set (NULL, 0, NULL, 0);
	TEST_CHECK (RL_Check (&set) == RL_OK);
}

static void test_set_size (void)
{
	rlights_t	set = good_set (NULL, 0, NULL, 0);

	set.size = (int)(offsetof (rlights_t, keys) + sizeof (set.keys)) - 1;
	TEST_CHECK (RL_Check (&set) == RL_SET_SIZE);
	set.size = 0;
	TEST_CHECK (RL_Check (&set) == RL_SET_SIZE);
	set.size = (int)sizeof (set) + 64;		// a newer host's set is read as far as ours goes
	TEST_CHECK (RL_Check (&set) == RL_OK);
}

static void test_set_light_size (void)
{
	rlights_t	set = good_set (NULL, 0, NULL, 0);
	int			end = (int)(offsetof (rlight_t, flare_origin) + sizeof (((rlight_t *)0)->flare_origin));

	set.light_size = end - 1;
	TEST_CHECK (RL_Check (&set) == RL_SET_LIGHT_SIZE);
	set.light_size = end;
	TEST_CHECK (RL_Check (&set) == RL_OK);
	set.light_size = 0;
	TEST_CHECK (RL_Check (&set) == RL_SET_LIGHT_SIZE);
}

static void test_set_counts (void)
{
	rlight_t	light = good_point ();
	int			key = 0;
	rlights_t	set = good_set (&light, -1, &key, 0);

	TEST_CHECK (RL_Check (&set) == RL_SET_COUNT);
	set = good_set (&light, 1, &key, -1);
	TEST_CHECK (RL_Check (&set) == RL_SET_COUNT);
}

static void test_set_bytes (void)
{
	rlight_t	light = good_point ();
	rlights_t	set = good_set (&light, 0, NULL, 0);
	int			fit = (int)((INT64_C (1) << 31) / set.light_size);

	set.count = fit;
	set.lights = &light;
	TEST_CHECK (RL_Check (&set) == RL_OK);
	set.count = fit + 1;
	TEST_CHECK (RL_Check (&set) == RL_SET_BYTES);
	set.count = 2147483647;
	TEST_CHECK (RL_Check (&set) == RL_SET_BYTES);
}

// keys past 2^31 bytes are refused before any key is read
static void test_set_key_bytes (void)
{
	int			key = 0;
	rlights_t	set = good_set (NULL, 0, &key, (1 << 29) + 1);

	TEST_CHECK (RL_Check (&set) == RL_SET_BYTES);
	set.num_keys = 2147483647;
	TEST_CHECK (RL_Check (&set) == RL_SET_BYTES);
}

static void test_set_null (void)
{
	rlight_t	light = good_point ();
	int			key = 0;
	rlights_t	set = good_set (NULL, 1, &key, 1);

	TEST_CHECK (RL_Check (&set) == RL_SET_NULL);
	set = good_set (&light, 1, NULL, 1);
	TEST_CHECK (RL_Check (&set) == RL_SET_NULL);
}

static void test_set_key (void)
{
	rlight_t	light = good_point ();
	int			keys[3] = { 0, 7, -1 };
	rlights_t	set = good_set (&light, 1, keys, 3);

	TEST_CHECK (RL_Check (&set) == RL_SET_KEY);
	set.num_keys = 2;
	TEST_CHECK (RL_Check (&set) == RL_OK);
}

static void test_light_valid (void)
{
	rlight_t	point = good_point (), spot = good_spot ();
	rl_reason_t	why = RL_LIGHT_KIND;

	TEST_CHECK (RL_LightValid (&point, &why) && why == RL_OK);
	TEST_CHECK (RL_LightValid (&spot, NULL));
	spot.flags = RLIGHT_SHADOWS;
	spot.holder = 3;
	spot.beam = RLIGHT_MAX_BEAM;
	spot.flare = RLIGHT_MAX_FLARE;
	spot.flare_size = RLIGHT_MAX_FLARE_SIZE;
	spot.flare_origin[0] = RLIGHT_MAX_COORD;
	spot.cone = RLIGHT_MAX_CONE;
	spot.cone_inner = RLIGHT_MAX_CONE;
	spot.range = RLIGHT_MAX_RANGE;
	spot.nearclip = RLIGHT_MAX_RANGE;
	TEST_CHECK (RL_LightValid (&spot, NULL));
}

static void test_light_kind (void)
{
	rlight_t	light = good_point ();

	light.kind = 0;
	check_refused (&light, RL_LIGHT_KIND);
	light.kind = 3;
	check_refused (&light, RL_LIGHT_KIND);
	light = good_point ();
	light.flags = 2;
	check_refused (&light, RL_LIGHT_KIND);
	light.flags = RLIGHT_SHADOWS | 0x80000000u;		// beside a flag that is defined
	check_refused (&light, RL_LIGHT_KIND);
}

static void test_light_numbers (void)
{
	rlight_t	light;

	init_nonfinite ();
	light = good_point ();	light.origin[1] = RLIGHT_MAX_COORD * 2.0f;	check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.origin[2] = vnan;						check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.color[0] = -0.5f;						check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.color[2] = RLIGHT_MAX_COLOR + 1.0f;	check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.color[1] = vinf;						check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.range = 0.5f;							check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.range = RLIGHT_MAX_RANGE * 2.0f;		check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.range = vnan;							check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.nearclip = -1.0f;						check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.nearclip = light.range + 1.0f;		check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.nearclip = vnan;						check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.beam = -1.0f;							check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.beam = RLIGHT_MAX_BEAM + 1.0f;		check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.beam = vnan;							check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.flare = -1.0f;						check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.flare = RLIGHT_MAX_FLARE + 1.0f;		check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.flare = vnan;							check_refused (&light, RL_LIGHT_NUMBER);
}

static void test_light_cone (void)
{
	rlight_t	light;

	init_nonfinite ();
	light = good_spot ();	light.cone = 0.5f;						check_refused (&light, RL_LIGHT_NUMBER);
	light = good_spot ();	light.cone = RLIGHT_MAX_CONE + 1.0f;	check_refused (&light, RL_LIGHT_NUMBER);
	light = good_spot ();	light.cone = vnan;						check_refused (&light, RL_LIGHT_NUMBER);
	light = good_spot ();	light.cone_inner = -1.0f;				check_refused (&light, RL_LIGHT_NUMBER);
	light = good_spot ();	light.cone_inner = light.cone + 1.0f;	check_refused (&light, RL_LIGHT_NUMBER);
	light = good_spot ();	light.cone_inner = vnan;				check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	// a point light's cone is not read
	light.cone = 0.0f;
	light.cone_inner = 99.0f;
	TEST_CHECK (RL_LightValid (&light, NULL));
}

static void test_light_axes (void)
{
	rlight_t	light;

	init_nonfinite ();
	light = good_spot ();	light.forward[0] = 1.002f;			check_refused (&light, RL_LIGHT_AXES);
	light = good_spot ();	light.forward[0] = 0.998f;			check_refused (&light, RL_LIGHT_AXES);
	light = good_spot ();	light.up[2] = 1.002f;				check_refused (&light, RL_LIGHT_AXES);
	light = good_spot ();	light.forward[0] = 0.0f;			check_refused (&light, RL_LIGHT_AXES);
	light = good_spot ();	light.up[0] = 0.002f;				check_refused (&light, RL_LIGHT_AXES);
	light = good_spot ();	light.up[0] = 1.0f;	light.up[2] = 0.0f;		check_refused (&light, RL_LIGHT_AXES);
	light = good_spot ();	light.forward[1] = vnan;			check_refused (&light, RL_LIGHT_AXES);
	light = good_spot ();	light.up[1] = vinf;					check_refused (&light, RL_LIGHT_AXES);
	light = good_spot ();	light.forward[0] = 0.9995f;			// inside the tolerance
	TEST_CHECK (RL_LightValid (&light, NULL));
	light = good_point ();	// a point light's axes are not read
	TEST_CHECK (RL_LightValid (&light, NULL));
}

static void test_light_holder (void)
{
	rlight_t	light = good_point ();

	light.holder = -1;
	check_refused (&light, RL_LIGHT_HOLDER);
	light.holder = 2147483647;
	TEST_CHECK (RL_LightValid (&light, NULL));
}

static void test_light_flare (void)
{
	rlight_t	light;

	init_nonfinite ();
	light = good_point ();	light.flare = 1.0f;
	check_refused (&light, RL_LIGHT_FLARE);					// flare_size 0
	light.flare_size = 0.5f;				check_refused (&light, RL_LIGHT_FLARE);
	light.flare_size = RLIGHT_MAX_FLARE_SIZE + 1.0f;	check_refused (&light, RL_LIGHT_FLARE);
	light.flare_size = vnan;				check_refused (&light, RL_LIGHT_FLARE);
	light.flare_size = 8.0f;
	TEST_CHECK (RL_LightValid (&light, NULL));
	light.flare_origin[1] = RLIGHT_MAX_COORD * 2.0f;	check_refused (&light, RL_LIGHT_FLARE);
	light.flare_origin[1] = vnan;			check_refused (&light, RL_LIGHT_FLARE);
	light.flare_origin[1] = -vinf;			check_refused (&light, RL_LIGHT_FLARE);
	light = good_point ();	// without a flare its size and origin are not read
	light.flare_size = vnan;
	light.flare_origin[0] = vinf;
	TEST_CHECK (RL_LightValid (&light, NULL));
}

// a light whose numbers all differ, from seed; its padding is 0 (filled in place: a copy of a struct may not keep it)
static void numbered_light (float seed, rlight_t *light)
{
	int		i;

	memset (light, 0, sizeof (*light));
	light->kind = RLIGHT_SPOT;
	light->flags = RLIGHT_SHADOWS;
	light->holder = (int)seed + 1;
	for (i = 0; i < 3; i++)
	{
		light->origin[i] = seed + (float)i;
		light->forward[i] = seed + 3.0f + (float)i;
		light->up[i] = seed + 6.0f + (float)i;
		light->color[i] = seed + 9.0f + (float)i;
		light->flare_origin[i] = seed + 12.0f + (float)i;
	}
	light->range = seed + 15.0f;
	light->cone = seed + 16.0f;
	light->cone_inner = seed + 17.0f;
	light->nearclip = seed + 18.0f;
	light->beam = seed + 19.0f;
	light->flare = seed + 20.0f;
	light->flare_size = seed + 21.0f;
}

// whether the first length bytes of two lights are the same: RL_LightAt copies a record's bytes, padding included
static int same_bytes (const rlight_t *a, const rlight_t *b, size_t length)
{
	return !memcmp ((const unsigned char *)a, (const unsigned char *)b, length);
}

// records further apart than a light, with other bytes between them: each light comes back as it was, without them
static void test_light_at_stride (void)
{
	enum { STRIDE = sizeof (rlight_t) + 8 };
	rlight_t		storage[4];		// room for three records STRIDE apart, aligned as a light
	unsigned char	*records = (unsigned char *)storage;
	rlights_t		set;
	rlight_t		want, got;
	int				i;

	_Static_assert (3 * STRIDE <= sizeof (storage), "three records fit");
	memset (records, 0xAB, sizeof (storage));
	for (i = 0; i < 3; i++)
	{
		numbered_light ((float)i, &want);
		memcpy (records + i * STRIDE, &want, sizeof (want));
	}
	set = good_set (storage, 3, NULL, 0);
	set.light_size = STRIDE;
	for (i = 0; i < 3; i++)
	{
		numbered_light ((float)i, &want);
		RL_LightAt (&set, i, &got);
		TEST_CHECK_ (same_bytes (&got, &want, sizeof (got)), "light %d", i);
	}
}

// a host's record that ends at flare_origin: the members past it are 0, whatever the light held
static void test_light_at_short (void)
{
	rlight_t	source, got;
	rlights_t	set;
	int			end = (int)(offsetof (rlight_t, flare_origin) + sizeof (((rlight_t *)0)->flare_origin)), i;

	numbered_light (3, &source);
	set = good_set (&source, 1, NULL, 0);
	set.light_size = end;
	memset (&got, 0xFF, sizeof (got));
	RL_LightAt (&set, 0, &got);
	TEST_CHECK (same_bytes (&got, &source, (size_t)end));
	for (i = end; i < (int)sizeof (got); i++)
		TEST_CHECK_ (((unsigned char *)&got)[i] == 0, "byte %d", i);
}

/* ---- RL_Prepare ---- */

#define NEAR_TOLERANCE	1.0e-5f

static rlsettings_t settings_with (int shadows, int cell_size, int max_cells)
{
	rlsettings_t	settings;

	memset (&settings, 0, sizeof (settings));
	settings.lights = 1;
	settings.shadows = shadows;
	settings.cell_size = cell_size;
	settings.max_cells = max_cells;
	settings.beams = 1.0f;
	return settings;
}

static void free_scratch (rlscratch_t *scratch)
{
	free (scratch->lights);
	free (scratch->passes);
	free (scratch->blocks);
	free (scratch->cells);
	free (scratch->surfaces);
	free (scratch->entities);
	memset (scratch, 0, sizeof (*scratch));
}

// prepares the lights, all in view, with no map and no entity
static int prepare_lights (const rlight_t *lights, int count, rlsettings_t settings, rlframe_t *out, rlscratch_t *scratch)
{
	rlprepare_t		in;

	memset (&in, 0, sizeof (in));
	in.lights = lights;
	in.num_lights = count;
	in.settings = settings;
	return RL_Prepare (&in, out, scratch);
}

static rlight_t shadowed_spot_at (float x)
{
	rlight_t	light = good_spot ();

	light.origin[0] = x;
	light.range = 200.0f;
	light.nearclip = 1.0f;
	light.flags = RLIGHT_SHADOWS;
	return light;
}

static void test_prepare_passes (void)
{
	rlight_t		lights[17];
	rlframe_t		out;
	rlscratch_t		scratch;
	int				i;

	memset (&scratch, 0, sizeof (scratch));
	for (i = 0; i < 17; i++)
		lights[i] = good_point ();
	TEST_CHECK (prepare_lights (lights, 16, settings_with (1, 256, 8), &out, &scratch) == 1);
	TEST_CHECK (out.num_passes == 1 && out.passes[0].first == 0 && out.passes[0].count == 16);
	TEST_CHECK (out.blocks[0].counts[0] == 16.0f);
	TEST_CHECK (prepare_lights (lights, 17, settings_with (1, 256, 8), &out, &scratch) == 1);
	TEST_CHECK (out.num_passes == 2 && out.passes[0].count == 16 && out.passes[1].first == 16 && out.passes[1].count == 1);
	TEST_CHECK (out.blocks[1].counts[0] == 1.0f);
	TEST_CHECK (prepare_lights (lights, 0, settings_with (1, 256, 8), &out, &scratch) == 1 && out.num_passes == 0);
	free_scratch (&scratch);
}

static void test_prepare_cookies (void)
{
	rlight_t		lights[8];
	image_t			images[8];
	rlframe_t		out;
	rlscratch_t		scratch;
	int				i;

	memset (&scratch, 0, sizeof (scratch));
	memset (images, 0, sizeof (images));
	for (i = 0; i < 8; i++)
	{
		lights[i] = good_spot ();
		lights[i].cookie = &images[i];
	}
	// seven different cookies fit one pass, on units 9 to 15; an eighth spot reusing one shares that unit in the same pass
	lights[7].cookie = &images[0];
	TEST_CHECK (prepare_lights (lights, 8, settings_with (0, 256, 8), &out, &scratch) == 1);
	TEST_CHECK (out.num_passes == 1 && out.passes[0].num_cookies == 7);
	for (i = 0; i < 7; i++)
	{
		TEST_CHECK (out.passes[0].cookies[i] == &images[i]);
		TEST_CHECK (out.blocks[0].lights[i].cookie[0] == (float)(RL_FIRST_UNIT + 1 + i));
	}
	TEST_CHECK (out.blocks[0].lights[7].cookie[0] == (float)(RL_FIRST_UNIT + 1));
	// an eighth distinct cookie opens a second pass and is that pass's first cookie
	lights[7].cookie = &images[7];
	TEST_CHECK (prepare_lights (lights, 8, settings_with (0, 256, 8), &out, &scratch) == 1);
	TEST_CHECK (out.num_passes == 2 && out.passes[0].count == 7 && out.passes[1].first == 7 && out.passes[1].count == 1);
	TEST_CHECK (out.blocks[1].lights[0].cookie[0] == (float)(RL_FIRST_UNIT + 1));
	// a light without a cookie and a point light name none
	lights[0].cookie = NULL;
	lights[1] = good_point ();
	lights[1].cookie = &images[3];
	TEST_CHECK (prepare_lights (lights, 2, settings_with (0, 256, 8), &out, &scratch) == 1);
	TEST_CHECK (out.num_passes == 1 && out.passes[0].num_cookies == 0);
	TEST_CHECK (out.blocks[0].lights[0].cookie[0] == -1.0f && out.blocks[0].lights[1].cookie[0] == -1.0f);
	free_scratch (&scratch);
}

// lights out of view are not in the frame; the others keep the set's order
static void test_prepare_in_view (void)
{
	rlight_t		lights[3];
	int				in_view[3] = { 1, 0, 1 };
	rlprepare_t		in;
	rlframe_t		out;
	rlscratch_t		scratch;

	memset (&scratch, 0, sizeof (scratch));
	memset (&in, 0, sizeof (in));
	lights[0] = good_point ();
	lights[1] = good_point ();
	lights[2] = good_point ();
	lights[0].origin[0] = 1;
	lights[1].origin[0] = 2;
	lights[2].origin[0] = 3;
	in.lights = lights;
	in.num_lights = 3;
	in.in_view = in_view;
	in.settings = settings_with (1, 256, 8);
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1);
	TEST_CHECK (out.num_lights == 2 && out.lights[0].origin[0] == 1 && out.lights[1].origin[0] == 3);
	TEST_CHECK (out.blocks[0].lights[1].origin_range[0] == 3.0f);
	in_view[0] = in_view[2] = 0;
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1 && out.num_lights == 0 && out.num_passes == 0);
	free_scratch (&scratch);
}

// the settings: lights off and shadows off
static void test_prepare_settings (void)
{
	rlight_t		lights[2];
	rlframe_t		out;
	rlscratch_t		scratch;
	rlsettings_t	settings = settings_with (1, 256, 8);

	memset (&scratch, 0, sizeof (scratch));
	lights[0] = shadowed_spot_at (0);
	lights[1] = shadowed_spot_at (10);
	settings.lights = 0;
	TEST_CHECK (prepare_lights (lights, 2, settings, &out, &scratch) == 1 && out.num_lights == 0 && out.num_passes == 0);
	settings.lights = 1;
	settings.shadows = 0;
	TEST_CHECK (prepare_lights (lights, 2, settings, &out, &scratch) == 1);
	TEST_CHECK (out.num_passes == 1 && out.num_cells == 0 && out.blocks[0].lights[0].shadow[0] == -1.0f);
	TEST_CHECK (out.settings.beams == 1.0f && out.settings.cell_size == 256);
	settings.shadows = 1;
	settings.max_cells = 0;
	TEST_CHECK (prepare_lights (lights, 2, settings, &out, &scratch) == 1 && out.num_cells == 0);
	settings.max_cells = 8;
	settings.cell_size = 0;
	TEST_CHECK (prepare_lights (lights, 2, settings, &out, &scratch) == 1 && out.num_cells == 0);
	free_scratch (&scratch);
}

// cells in the set's order: a spot takes one, a point light six; one that does not fit is unshadowed, a later spot is not
static void test_prepare_cell_order (void)
{
	rlight_t		lights[4];
	rlframe_t		out;
	rlscratch_t		scratch;
	int				i;

	memset (&scratch, 0, sizeof (scratch));
	lights[0] = shadowed_spot_at (0);
	lights[1] = good_point ();
	lights[1].flags = RLIGHT_SHADOWS;
	lights[1].nearclip = 1.0f;
	lights[2] = good_point ();
	lights[2].flags = RLIGHT_SHADOWS;
	lights[2].nearclip = 1.0f;
	lights[3] = shadowed_spot_at (30);
	lights[3].flags = 0;
	TEST_CHECK (prepare_lights (lights, 4, settings_with (1, 256, 8), &out, &scratch) == 1);
	TEST_CHECK (out.num_cells == 7);		// the spot, the first point light's six; the second does not fit
	TEST_CHECK (out.blocks[0].lights[0].shadow[0] == 0.0f && out.blocks[0].lights[1].shadow[0] == 1.0f);
	TEST_CHECK (out.blocks[0].lights[2].shadow[0] == -1.0f && out.blocks[0].lights[3].shadow[0] == -1.0f);
	for (i = 0; i < 7; i++)
	{
		TEST_CHECK_ (out.cells[i].light == (i == 0 ? 0 : 1), "cell %d", i);
		TEST_CHECK_ (out.cells[i].face == (i == 0 ? 0 : i - 1), "cell %d", i);
	}
	// a single cell left: the point light is unshadowed, the spot after it is shadowed
	lights[1] = shadowed_spot_at (5);
	lights[0] = good_point ();
	lights[0].flags = RLIGHT_SHADOWS;
	lights[0].nearclip = 1.0f;
	TEST_CHECK (prepare_lights (lights, 2, settings_with (1, 256, 5), &out, &scratch) == 1);
	TEST_CHECK (out.num_cells == 1 && out.cells[0].light == 1 && out.blocks[0].lights[0].shadow[0] == -1.0f);
	TEST_CHECK (out.blocks[0].lights[1].shadow[0] == 0.0f);
	free_scratch (&scratch);
}

static void check_grid (int cells, int across, int down)
{
	rlight_t		lights[64];
	rlframe_t		out;
	rlscratch_t		scratch;
	int				i;

	memset (&scratch, 0, sizeof (scratch));
	for (i = 0; i < cells; i++)
		lights[i] = shadowed_spot_at ((float)i);
	TEST_CHECK (prepare_lights (lights, cells, settings_with (1, 64, 64), &out, &scratch) == 1);
	TEST_CHECK_ (out.num_cells == cells, "%d cells, want %d", out.num_cells, cells);
	TEST_CHECK_ (out.cells_across == across && out.cells_down == down, "%d cells: %d x %d, want %d x %d", cells,
		out.cells_across, out.cells_down, across, down);
	TEST_CHECK (out.blocks[0].counts[1] == (float)across && out.blocks[0].counts[2] == 64.0f && out.blocks[0].counts[3] == (float)down);
	for (i = 0; i < cells; i++)
	{
		TEST_CHECK_ (out.cells[i].x == (i % across) * 64 && out.cells[i].y == (i / across) * 64 && out.cells[i].size == 64, "cell %d", i);
	}
	free_scratch (&scratch);
}

// the grid of a frame of cells shadowed spots when an atlas of atlas_across by atlas_down cells was already made
static void check_grid_with_atlas (int cells, int atlas_across, int atlas_down, int across, int down)
{
	rlight_t		lights[64];
	rlprepare_t		in;
	rlframe_t		out;
	rlscratch_t		scratch;
	int				i;

	memset (&scratch, 0, sizeof (scratch));
	memset (&in, 0, sizeof (in));
	for (i = 0; i < cells; i++)
		lights[i] = shadowed_spot_at ((float)i);
	in.lights = lights;
	in.num_lights = cells;
	in.settings = settings_with (1, 64, 64);
	in.atlas_across = atlas_across;
	in.atlas_down = atlas_down;
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1);
	TEST_CHECK_ (out.cells_across == across && out.cells_down == down, "%d cells in a %d x %d atlas: %d x %d, want %d x %d", cells,
		atlas_across, atlas_down, out.cells_across, out.cells_down, across, down);
	for (i = 0; i < cells; i++)
		TEST_CHECK_ (out.cells[i].x == (i % across) * 64 && out.cells[i].y == (i / across) * 64, "cell %d", i);
	free_scratch (&scratch);
}

static void test_prepare_grid (void)
{
	rlight_t	lights[17];
	rlprepare_t	in;
	rlframe_t	out;
	rlscratch_t	scratch;
	int			i;

	check_grid (1, 1, 1);
	check_grid (2, 2, 1);
	check_grid (6, 3, 2);
	check_grid (8, 3, 3);
	check_grid (9, 3, 3);
	check_grid (10, 4, 3);
	// an atlas already made keeps the grid from shrinking
	check_grid_with_atlas (2, 3, 3, 3, 3);
	check_grid_with_atlas (10, 3, 3, 4, 3);
	// a lit frame with no shadow cells leaves the grid 0 x 0 even when an atlas was already made
	memset (&scratch, 0, sizeof (scratch));
	memset (&in, 0, sizeof (in));
	lights[0] = good_point ();
	in.lights = lights;
	in.num_lights = 1;
	in.settings = settings_with (1, 64, 64);
	in.atlas_across = 3;
	in.atlas_down = 3;
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1 && out.num_passes == 1 && out.num_cells == 0);
	TEST_CHECK (out.cells_across == 0 && out.cells_down == 0);
	TEST_CHECK (out.blocks[0].counts[1] == 0.0f && out.blocks[0].counts[2] == 0.0f && out.blocks[0].counts[3] == 0.0f);
	// shadowed lights across two passes write the grid into every pass's block and assign pass 1's shadow cells
	for (i = 0; i < 17; i++)
		lights[i] = shadowed_spot_at ((float)i);
	in.num_lights = 17;
	in.atlas_across = 0;
	in.atlas_down = 0;
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1 && out.num_passes == 2 && out.num_cells == 17);
	TEST_CHECK (out.cells_across == 5 && out.cells_down == 4);
	TEST_CHECK (out.blocks[1].counts[1] == 5.0f && out.blocks[1].counts[2] == 64.0f && out.blocks[1].counts[3] == 4.0f);
	TEST_CHECK (out.blocks[1].lights[0].shadow[0] == 16.0f);
	free_scratch (&scratch);
}

static void test_max_cells (void)
{
	TEST_CHECK (RL_MaxCells (1024, 4096, 8) == 8);
	TEST_CHECK (RL_MaxCells (1024, 4096, 64) == 16);		// a 4 x 4 atlas
	TEST_CHECK (RL_MaxCells (1024, 2048, 64) == 4);
	TEST_CHECK (RL_MaxCells (1024, 1024, 5) == 1);
	TEST_CHECK (RL_MaxCells (1024, 512, 5) == 0);			// not even one cell fits
	TEST_CHECK (RL_MaxCells (256, 16384, 64) == 64);
	TEST_CHECK (RL_MaxCells (0, 4096, 8) == 0 && RL_MaxCells (256, 4096, 0) == 0 && RL_MaxCells (256, 4096, -3) == 0);
	TEST_CHECK (RL_MaxCells (1, INT_MAX, INT_MAX) == INT_MAX);
}

// the numbers of a spot light's block and its cell's matrices, worked by hand
static void test_prepare_spot_block (void)
{
	rlight_t			light = shadowed_spot_at (10.0f);
	rlframe_t			out;
	rlscratch_t			scratch;
	const rlblocklight_t	*b;
	const float			*m;
	float				clip[4], eye_x, eye_y, eye_z;
	const float			point[4] = { 70.0f, 20.0f, 60.0f, 1.0f };		// 60 ahead, 30 above the light
	const float			right_of[4] = { 70.0f, 5.0f, 30.0f, 1.0f };	// 60 ahead, 15 to the right (forward cross up: -y)
	int					i, row;

	memset (&scratch, 0, sizeof (scratch));
	light.origin[1] = 20.0f;
	light.origin[2] = 30.0f;
	light.color[1] = 0.5f;
	light.color[2] = 0.25f;
	light.cone = 90.0f;
	light.cone_inner = 60.0f;
	light.range = 110.0f;
	light.nearclip = 10.0f;
	TEST_CHECK (prepare_lights (&light, 1, settings_with (1, 256, 8), &out, &scratch) == 1 && out.num_cells == 1);
	b = &out.blocks[0].lights[0];
	TEST_CHECK (b->origin_range[0] == 10 && b->origin_range[1] == 20 && b->origin_range[2] == 30 && b->origin_range[3] == 110);
	TEST_CHECK (b->color_nearclip[0] == 1 && b->color_nearclip[1] == 0.5f && b->color_nearclip[2] == 0.25f && b->color_nearclip[3] == 10);
	TEST_CHECK (b->forward_cone[0] == 1 && b->forward_cone[1] == 0 && b->forward_cone[2] == 0);
	TEST_CHECK (fabsf (b->forward_cone[3] - 0.70710678f) < NEAR_TOLERANCE);
	TEST_CHECK (b->up_inner[2] == 1 && fabsf (b->up_inner[3] - 0.8660254f) < NEAR_TOLERANCE);
	TEST_CHECK (b->shadow[0] == 0 && fabsf (b->shadow[1] - 256.0f / 255.0f) < NEAR_TOLERANCE);
	TEST_CHECK (b->cookie[0] == -1.0f);
	// the block's clip matrix takes the point to x 0, y 30 / 60 of the widened view, depth from 10 to 110
	m = b->clip;
	for (row = 0; row < 4; row++)
		clip[row] = m[row] * point[0] + m[4 + row] * point[1] + m[8 + row] * point[2] + m[12 + row] * point[3];
	TEST_CHECK (fabsf (clip[3] - 60.0f) < NEAR_TOLERANCE);
	TEST_CHECK (fabsf (clip[0] / clip[3]) < NEAR_TOLERANCE);
	TEST_CHECK (fabsf (clip[1] / clip[3] - 0.498046875f) < NEAR_TOLERANCE);
	TEST_CHECK (fabsf ((clip[2] / clip[3]) * 0.5f + 0.5f - (1.1f - 11.0f / 60.0f)) < NEAR_TOLERANCE);
	// a point to the light's right lands right of the middle
	for (row = 0; row < 4; row++)
		clip[row] = m[row] * right_of[0] + m[4 + row] * right_of[1] + m[8 + row] * right_of[2] + m[12 + row] * right_of[3];
	TEST_CHECK (fabsf (clip[0] / clip[3] - (15.0f / 60.0f) * 255.0f / 256.0f) < NEAR_TOLERANCE);
	// the cell's own view takes the same point to eye space: right, up, backwards
	m = out.cells[0].view;
	eye_x = m[0] * point[0] + m[4] * point[1] + m[8] * point[2] + m[12];
	eye_y = m[1] * point[0] + m[5] * point[1] + m[9] * point[2] + m[13];
	eye_z = m[2] * point[0] + m[6] * point[1] + m[10] * point[2] + m[14];
	TEST_CHECK (fabsf (eye_x) < NEAR_TOLERANCE && fabsf (eye_y - 30.0f) < NEAR_TOLERANCE && fabsf (eye_z + 60.0f) < NEAR_TOLERANCE);
	TEST_CHECK (out.cells[0].light == 0 && out.cells[0].face == 0 && out.cells[0].size == 256);
	for (i = 0; i < 16; i++)
		TEST_CHECK_ (isfinite (out.cells[0].projection[i]) && isfinite (b->clip[i]), "element %d", i);
	free_scratch (&scratch);
}

// 1 when the cell's view takes the world point to the eye point
static int eye_of (const rlcell_t *cell, const float *world, const float *eye)
{
	const float	*m = cell->view;
	int			row;

	for (row = 0; row < 3; row++)
		if (fabsf (m[row] * world[0] + m[4 + row] * world[1] + m[8 + row] * world[2] + m[12 + row] - eye[row]) >= NEAR_TOLERANCE)
			return 0;
	return 1;
}

// a point light's block carries the depth terms of its faces, and each face looks along its axis
static void test_prepare_point_block (void)
{
	rlight_t			light = good_point ();
	rlframe_t			out;
	rlscratch_t			scratch;
	const rlblocklight_t	*b;
	const float			ahead[6][3] = { { 50, 0, 0 }, { -50, 0, 0 }, { 0, 50, 0 }, { 0, -50, 0 }, { 0, 0, 50 }, { 0, 0, -50 } };
	const float			right_of_x[3] = { 50, -10, 20 }, right_of_z[3] = { 20, 10, 50 }, right_eye[3] = { 10, 20, -50 };
	int					face;

	memset (&scratch, 0, sizeof (scratch));
	light.flags = RLIGHT_SHADOWS;
	light.range = 110.0f;
	light.nearclip = 10.0f;
	TEST_CHECK (prepare_lights (&light, 1, settings_with (1, 256, 8), &out, &scratch) == 1 && out.num_cells == 6);
	b = &out.blocks[0].lights[0];
	TEST_CHECK (b->forward_cone[3] == -2.0f);
	TEST_CHECK (fabsf (b->shadow[2] - 1.1f) < NEAR_TOLERANCE && fabsf (b->shadow[3] + 11.0f) < NEAR_TOLERANCE);
	TEST_CHECK (fabsf (b->shadow[1] - 256.0f / 255.0f) < NEAR_TOLERANCE);
	for (face = 0; face < 6; face++)
	{
		const float	*m = out.cells[face].view;
		float		eye[3];
		int			row;

		for (row = 0; row < 3; row++)
			eye[row] = m[row] * ahead[face][0] + m[4 + row] * ahead[face][1] + m[8 + row] * ahead[face][2] + m[12 + row];
		TEST_CHECK_ (fabsf (eye[0]) < NEAR_TOLERANCE && fabsf (eye[1]) < NEAR_TOLERANCE && fabsf (eye[2] + 50.0f) < NEAR_TOLERANCE,
			"face %d sees %g %g %g", face, eye[0], eye[1], eye[2]);
		TEST_CHECK (out.cells[face].face == face && out.cells[face].light == 0);
	}
	// the sideways faces have +z up, the +z and -z faces +x up
	TEST_CHECK (out.cells[0].view[5] == 0 && out.cells[0].view[9] == 1.0f);
	TEST_CHECK (out.cells[4].view[1] == 1.0f && out.cells[5].view[1] == 1.0f);
	// each face's right is forward cross up: -y for the +x face, +y for the +z face
	TEST_CHECK (eye_of (&out.cells[0], right_of_x, right_eye));
	TEST_CHECK (eye_of (&out.cells[4], right_of_z, right_eye));
	free_scratch (&scratch);
}

// a near plane of 0 is held to RL_NEAR_LEAST; one at the range leaves the light without a cell; every number is finite
static void test_prepare_near_plane (void)
{
	rlight_t		lights[4];
	rlframe_t		out;
	rlscratch_t		scratch;
	int				i, k;
	const float		*numbers;

	memset (&scratch, 0, sizeof (scratch));
	lights[0] = shadowed_spot_at (0);
	lights[0].nearclip = 0.0f;
	lights[1] = shadowed_spot_at (0);
	lights[1].nearclip = lights[1].range;
	lights[2] = good_point ();
	lights[2].flags = RLIGHT_SHADOWS;
	lights[2].nearclip = 0.0f;
	lights[3] = good_point ();
	lights[3].flags = RLIGHT_SHADOWS;
	lights[3].nearclip = lights[3].range;
	TEST_CHECK (prepare_lights (lights, 4, settings_with (1, 256, 16), &out, &scratch) == 1);
	TEST_CHECK (out.num_cells == 7);
	TEST_CHECK (out.blocks[0].lights[0].color_nearclip[3] == RL_NEAR_LEAST && out.blocks[0].lights[0].shadow[0] == 0.0f);
	TEST_CHECK (out.blocks[0].lights[1].shadow[0] == -1.0f && out.blocks[0].lights[3].shadow[0] == -1.0f);
	TEST_CHECK (out.blocks[0].lights[2].shadow[0] == 1.0f);
	numbers = (const float *)out.blocks;
	for (k = 0; k < (int)(sizeof (rlblock_t) / sizeof (float)); k++)
		TEST_CHECK_ (isfinite (numbers[k]), "block number %d", k);
	for (i = 0; i < out.num_cells; i++)
		for (k = 0; k < 16; k++)
			TEST_CHECK_ (isfinite (out.cells[i].view[k]) && isfinite (out.cells[i].projection[k]), "cell %d element %d", i, k);
	free_scratch (&scratch);
}

/* ---- a small map for the cells' surfaces ---- */

#define MAP_SURFACES	8

typedef struct
{
	model_t		model;
	mvertex_t	vertexes[4 * MAP_SURFACES];
	medge_t		edges[4 * MAP_SURFACES + 1];
	int			surfedges[4 * MAP_SURFACES];
	msurface_t	surfaces[MAP_SURFACES];
	cplane_t	planes[MAP_SURFACES];
	mtexinfo_t	texinfos[MAP_SURFACES];
	msurface_t	*marks[2][MAP_SURFACES];
	mnode_t		node;
	mleaf_t		leaves[2];
	mwalk_t		walk[2];
} testmap_t;

// surface n: a square of side 100 centred on (x, 0, 0) in the x = constant plane, its plane's normal along x by normal
static void map_surface (testmap_t *map, int n, float x, float normal, int texinfo_flags)
{
	static const float	corners[4][2] = { { -50, -50 }, { 50, -50 }, { 50, 50 }, { -50, 50 } };
	msurface_t			*surf = &map->surfaces[n];
	int					i;

	for (i = 0; i < 4; i++)
	{
		map->vertexes[n * 4 + i].position[0] = x;
		map->vertexes[n * 4 + i].position[1] = corners[i][0];
		map->vertexes[n * 4 + i].position[2] = corners[i][1];
		map->edges[1 + n * 4 + i].v[0] = n * 4 + i;
		map->edges[1 + n * 4 + i].v[1] = n * 4 + (i + 1) % 4;
		map->surfedges[n * 4 + i] = 1 + n * 4 + i;
	}
	map->planes[n].normal[0] = normal;
	map->planes[n].dist = normal * x;
	map->texinfos[n].flags = texinfo_flags;
	surf->plane = &map->planes[n];
	surf->texinfo = &map->texinfos[n];
	surf->firstedge = n * 4;
	surf->numedges = 4;
	surf->flags = 0;
}

// Eight squares facing a light at the origin looking along +x: 0 faces it, 1 faces away, 2 is a fence facing away,
// 3 is glass, 4 is behind the light, 5 is sky, 6 is past a range of 200, 7 faces it but lies far to the side. Leaf 0
// lists 0, 1, 2; leaf 1 lists 0, 3, 4, 5, 6, 7.
static void build_map (testmap_t *map)
{
	memset (map, 0, sizeof (*map));
	map_surface (map, 0, 100, -1, 0);
	map_surface (map, 1, 100, 1, 0);
	map_surface (map, 2, 120, 1, SURF_ALPHA);
	map_surface (map, 3, 100, -1, SURF_TRANS33);
	map_surface (map, 4, -100, 1, 0);
	map_surface (map, 5, 100, -1, SURF_SKY);
	map_surface (map, 6, 300, -1, 0);
	map_surface (map, 7, 100, -1, 0);
	map->surfaces[7].firstedge = 28;
	{
		int		i;

		for (i = 0; i < 4; i++)
			map->vertexes[28 + i].position[1] += 1000.0f;
	}
	map->marks[0][0] = &map->surfaces[0];
	map->marks[0][1] = &map->surfaces[1];
	map->marks[0][2] = &map->surfaces[2];
	map->marks[1][0] = &map->surfaces[0];
	map->marks[1][1] = &map->surfaces[3];
	map->marks[1][2] = &map->surfaces[4];
	map->marks[1][3] = &map->surfaces[5];
	map->marks[1][4] = &map->surfaces[6];
	map->marks[1][5] = &map->surfaces[7];
	map->leaves[0].contents = map->leaves[1].contents = 1;
	map->leaves[0].firstmarksurface = map->marks[0];
	map->leaves[0].nummarksurfaces = 3;
	map->leaves[1].firstmarksurface = map->marks[1];
	map->leaves[1].nummarksurfaces = 6;
	map->node.contents = -1;
	map->node.children[0] = (mnode_t *)&map->leaves[0];
	map->node.children[1] = (mnode_t *)&map->leaves[1];
	{
		int		i;

		for (i = 0; i < 3; i++)
		{
			map->node.minmaxs[i] = map->leaves[0].minmaxs[i] = map->leaves[1].minmaxs[i] = -2000.0f;
			map->node.minmaxs[3 + i] = map->leaves[0].minmaxs[3 + i] = map->leaves[1].minmaxs[3 + i] = 2000.0f;
		}
	}
	map->model.nodes = &map->node;
	map->model.numnodes = 1;
	map->model.nodedepth = 1;
	map->model.walk = map->walk;
	map->model.surfaces = map->surfaces;
	map->model.numsurfaces = MAP_SURFACES;
	map->model.vertexes = map->vertexes;
	map->model.numvertexes = 4 * MAP_SURFACES;
	map->model.edges = map->edges;
	map->model.numedges = 4 * MAP_SURFACES + 1;
	map->model.surfedges = map->surfedges;
	map->model.numsurfedges = 4 * MAP_SURFACES;
}

static int slice_has (const rlframe_t *out, const rlcell_t *cell, const msurface_t *surf)
{
	int		i;

	for (i = 0; i < cell->num_surfaces; i++)
		if (out->surfaces[cell->first_surface + i] == surf)
			return 1;
	return 0;
}

// a spot at the origin looking along +x sees the surfaces that face it, inside its range and cone, each once, in the map's order
static void test_prepare_cell_surfaces (void)
{
	static testmap_t	map;
	rlight_t			light = shadowed_spot_at (0);
	rlprepare_t			in;
	rlframe_t			out;
	rlscratch_t			scratch;
	const rlcell_t		*cell;

	memset (&scratch, 0, sizeof (scratch));
	build_map (&map);
	light.forward[0] = 1.0f;
	light.cone = 90.0f;
	light.range = 200.0f;
	memset (&in, 0, sizeof (in));
	in.lights = &light;
	in.num_lights = 1;
	in.world = &map.model;
	in.settings = settings_with (1, 256, 8);
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1 && out.num_cells == 1);
	cell = &out.cells[0];
	TEST_CHECK_ (cell->num_surfaces == 2, "%d surfaces", cell->num_surfaces);
	TEST_CHECK (cell->num_surfaces == 2 && out.surfaces[cell->first_surface] == &map.surfaces[0]
		&& out.surfaces[cell->first_surface + 1] == &map.surfaces[2]);
	TEST_CHECK (!slice_has (&out, cell, &map.surfaces[1]));		// faces away
	TEST_CHECK (!slice_has (&out, cell, &map.surfaces[3]));		// glass
	TEST_CHECK (!slice_has (&out, cell, &map.surfaces[4]));		// behind
	TEST_CHECK (!slice_has (&out, cell, &map.surfaces[5]));		// sky
	TEST_CHECK (!slice_has (&out, cell, &map.surfaces[6]));		// past the range
	TEST_CHECK (!slice_has (&out, cell, &map.surfaces[7]));		// outside the cone
	// SURF_PLANEBACK flips a surface's facing, and negative surfedges still build its box
	map.surfaces[1].flags = SURF_PLANEBACK;
	map.surfedges[0] = -map.surfedges[0];
	map.surfedges[1] = -map.surfedges[1];
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1 && out.cells[0].num_surfaces == 3
		&& slice_has (&out, &out.cells[0], &map.surfaces[0])
		&& slice_has (&out, &out.cells[0], &map.surfaces[1]));
	map.surfaces[1].flags = 0;
	map.surfedges[0] = -map.surfedges[0];
	map.surfedges[1] = -map.surfedges[1];
	// with no map there is no surface; a walk stack too short to descend still answers
	in.world = NULL;
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1 && out.num_cells == 1 && out.cells[0].num_surfaces == 0);
	in.world = &map.model;
	map.model.nodedepth = -1;
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1 && out.cells[0].num_surfaces == 0);
	// a surface whose edges lie outside the map's arrays is left out, not read
	map.model.nodedepth = 1;
	map.surfaces[0].firstedge = 1000;
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1 && !slice_has (&out, &out.cells[0], &map.surfaces[0]));
	map.surfaces[0].firstedge = 0;
	free_scratch (&scratch);
}

static void test_prepare_cell_entities (void)
{
	rlight_t		light = shadowed_spot_at (0);
	rlbox_t			boxes[6];
	int				keys[6] = { 0, 0, 0, 7, 8, 0 };
	rlprepare_t		in;
	rlframe_t		out;
	rlscratch_t		scratch;
	const rlcell_t	*cell;
	int				i;

	memset (&scratch, 0, sizeof (scratch));
	memset (boxes, 0, sizeof (boxes));
	for (i = 0; i < 6; i++)
	{
		boxes[i].mins[0] = 40.0f;
		boxes[i].maxs[0] = 60.0f;
		boxes[i].mins[1] = boxes[i].mins[2] = -5.0f;
		boxes[i].maxs[1] = boxes[i].maxs[2] = 5.0f;
		boxes[i].casts = 1;
	}
	boxes[1].casts = 0;									// casts nothing
	boxes[2].mins[0] = -60.0f;							// behind the light
	boxes[2].maxs[0] = -40.0f;
	boxes[5].mins[1] = 1000.0f;							// far outside the cone
	boxes[5].maxs[1] = 1010.0f;
	light.forward[0] = 1.0f;
	light.holder = 7;
	memset (&in, 0, sizeof (in));
	in.lights = &light;
	in.num_lights = 1;
	in.keys = keys;
	in.num_keys = 6;
	in.boxes = boxes;
	in.num_entities = 6;
	in.settings = settings_with (1, 256, 8);
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1 && out.num_cells == 1);
	cell = &out.cells[0];
	TEST_CHECK_ (cell->num_entities == 2, "%d entities", cell->num_entities);
	TEST_CHECK (cell->num_entities == 2 && out.entities[cell->first_entity] == 0 && out.entities[cell->first_entity + 1] == 4);
	// an entity past num_keys has key 0, so it still casts even when the light has a holder
	in.num_keys = 3;
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1 && out.cells[0].num_entities == 3);
	in.num_keys = 6;
	// with no holder the entity 3 casts too
	light.holder = 0;
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1 && out.cells[0].num_entities == 3);
	free_scratch (&scratch);
}

// each cell has its own slice of the surfaces and the entities
static void test_prepare_slices (void)
{
	static testmap_t	map;
	rlight_t			lights[2];
	rlbox_t				box;
	rlprepare_t			in;
	rlframe_t			out;
	rlscratch_t			scratch;

	memset (&scratch, 0, sizeof (scratch));
	build_map (&map);
	memset (&box, 0, sizeof (box));
	box.mins[0] = 40.0f;
	box.maxs[0] = 60.0f;
	box.casts = 1;
	lights[0] = shadowed_spot_at (0);
	lights[1] = shadowed_spot_at (0);
	lights[0].forward[0] = lights[1].forward[0] = 1.0f;
	lights[0].cone = lights[1].cone = 90.0f;
	memset (&in, 0, sizeof (in));
	in.lights = lights;
	in.num_lights = 2;
	in.boxes = &box;
	in.num_entities = 1;
	in.world = &map.model;
	in.settings = settings_with (1, 256, 8);
	TEST_CHECK (RL_Prepare (&in, &out, &scratch) == 1 && out.num_cells == 2);
	TEST_CHECK (out.cells[0].first_surface == 0 && out.cells[0].num_surfaces == 2);
	TEST_CHECK (out.cells[1].first_surface == 2 && out.cells[1].num_surfaces == 2);
	TEST_CHECK (out.cells[0].first_entity == 0 && out.cells[0].num_entities == 1);
	TEST_CHECK (out.cells[1].first_entity == 1 && out.cells[1].num_entities == 1);
	free_scratch (&scratch);
}

static void test_box_lit (void)
{
	rlight_t		lights[2];
	rlframe_t		out;
	rlscratch_t		scratch;
	const float		near_box_min[3] = { 90, -10, -10 }, near_box_max[3] = { 110, 10, 10 };
	const float		far_box_min[3] = { 400, 0, 0 }, far_box_max[3] = { 500, 10, 10 };
	const float		touching_min[3] = { 100, 0, 0 }, touching_max[3] = { 120, 10, 10 };

	memset (&scratch, 0, sizeof (scratch));
	lights[0] = good_point ();
	lights[0].range = 100.0f;
	lights[1] = good_point ();
	lights[1].origin[1] = 50.0f;
	lights[1].range = 20.0f;
	TEST_CHECK (prepare_lights (lights, 2, settings_with (0, 256, 8), &out, &scratch) == 1 && out.num_passes == 1);
	// the pass's box is from (-100, -100, -100) to (100, 100, 100)
	TEST_CHECK (out.passes[0].mins[0] == -100.0f && out.passes[0].maxs[1] == 100.0f);
	TEST_CHECK (RL_BoxLit (&out.passes[0], near_box_min, near_box_max));
	TEST_CHECK (RL_BoxLit (&out.passes[0], touching_min, touching_max));
	TEST_CHECK (!RL_BoxLit (&out.passes[0], far_box_min, far_box_max));
	free_scratch (&scratch);
}

// a set with no lights or no keys needs no array: the answer is 1 and nothing is made
static void test_grow_empty (void)
{
	int		room = 0, *array = NULL;

	TEST_CHECK (RL_Grow (&array, &room, 0, sizeof (int)) == 1);
	TEST_CHECK (array == NULL && room == 0);
}

// growing keeps the entries and raises the room, at least doubling it; a smaller count keeps the same array
static void test_grow_keeps (void)
{
	int		room = 0, *array = NULL, *before;

	TEST_CHECK (RL_Grow (&array, &room, 2, sizeof (int)) == 1);
	if (!TEST_CHECK (array != NULL && room == 2))
		return;
	array[0] = 7;
	array[1] = 9;
	TEST_ASSERT (RL_Grow (&array, &room, 3, sizeof (int)) == 1);
	TEST_CHECK (room == 4);
	TEST_CHECK (array[0] == 7 && array[1] == 9);
	TEST_ASSERT (RL_Grow (&array, &room, 9, sizeof (int)) == 1);
	TEST_CHECK (room == 9);
	before = array;
	TEST_CHECK (RL_Grow (&array, &room, 5, sizeof (int)) == 1 && array == before && room == 9);
	free (array);
}

// a count whose bytes pass SIZE_MAX: 0, with the array and the room as they were
static void test_grow_too_large (void)
{
	int		room = 0, *array = NULL;

	TEST_CHECK (RL_Grow (&array, &room, 4, SIZE_MAX / 2) == 0);
	TEST_CHECK (array == NULL && room == 0);
}

TEST_LIST = {
	{ "set_valid", test_set_valid },
	{ "set_size", test_set_size },
	{ "set_light_size", test_set_light_size },
	{ "set_counts", test_set_counts },
	{ "set_bytes", test_set_bytes },
	{ "set_key_bytes", test_set_key_bytes },
	{ "set_null", test_set_null },
	{ "set_key", test_set_key },
	{ "light_valid", test_light_valid },
	{ "light_kind", test_light_kind },
	{ "light_numbers", test_light_numbers },
	{ "light_cone", test_light_cone },
	{ "light_axes", test_light_axes },
	{ "light_holder", test_light_holder },
	{ "light_flare", test_light_flare },
	{ "light_at_stride", test_light_at_stride },
	{ "light_at_short", test_light_at_short },
	{ "prepare_passes", test_prepare_passes },
	{ "prepare_cookies", test_prepare_cookies },
	{ "prepare_in_view", test_prepare_in_view },
	{ "prepare_settings", test_prepare_settings },
	{ "prepare_cell_order", test_prepare_cell_order },
	{ "prepare_grid", test_prepare_grid },
	{ "max_cells", test_max_cells },
	{ "prepare_spot_block", test_prepare_spot_block },
	{ "prepare_point_block", test_prepare_point_block },
	{ "prepare_near_plane", test_prepare_near_plane },
	{ "prepare_cell_surfaces", test_prepare_cell_surfaces },
	{ "prepare_cell_entities", test_prepare_cell_entities },
	{ "prepare_slices", test_prepare_slices },
	{ "box_lit", test_box_lit },
	{ "grow_empty", test_grow_empty },
	{ "grow_keeps", test_grow_keeps },
	{ "grow_too_large", test_grow_too_large },
	{ NULL, NULL }
};
