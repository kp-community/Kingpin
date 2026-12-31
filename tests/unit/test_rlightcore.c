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
// unit tests of the checks of the scene's lights (ref_gl/gl_rlightcore.c)
//
//   RL_Check        size, light_size, counts, bytes, NULL arrays, keys, a valid set       set_*
//   RL_LightValid   kind, flags, each number's range and finiteness, axes, holder, flare   light_*
#include <math.h>
#include <stddef.h>
#include <string.h>
#include "acutest.h"
#include "../../ref_gl/gl_rlightcore.h"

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
	int			fit = (int)(2147483648.0 / (double)set.light_size);

	set.count = fit;
	set.lights = &light;
	TEST_CHECK (RL_Check (&set) == RL_OK);
	set.count = fit + 1;
	TEST_CHECK (RL_Check (&set) == RL_SET_BYTES);
	set.count = 2147483647;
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
	memset (&light, 0, sizeof (light));
	TEST_CHECK (!RL_LightValid (&light, NULL));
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
	light = good_point ();	light.beam = -1.0f;							check_refused (&light, RL_LIGHT_NUMBER);
	light = good_point ();	light.beam = RLIGHT_MAX_BEAM + 1.0f;		check_refused (&light, RL_LIGHT_NUMBER);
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

TEST_LIST = {
	{ "set_valid", test_set_valid },
	{ "set_size", test_set_size },
	{ "set_light_size", test_set_light_size },
	{ "set_counts", test_set_counts },
	{ "set_bytes", test_set_bytes },
	{ "set_null", test_set_null },
	{ "set_key", test_set_key },
	{ "light_valid", test_light_valid },
	{ "light_kind", test_light_kind },
	{ "light_numbers", test_light_numbers },
	{ "light_cone", test_light_cone },
	{ "light_axes", test_light_axes },
	{ "light_holder", test_light_holder },
	{ "light_flare", test_light_flare },
	{ NULL, NULL }
};
