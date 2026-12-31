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
#include <string.h>
#include "acutest.h"
#include "../../ref_gl/gl_rlightcore.h"

// a light of no kind is refused
static void test_no_kind (void)
{
	rlight_t	light;

	memset (&light, 0, sizeof(light));
	TEST_CHECK (!RL_LightValid (&light, NULL));
}

TEST_LIST = {
	{ "no_kind", test_no_kind },
	{ NULL, NULL }
};
