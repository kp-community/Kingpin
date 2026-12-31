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
// unit tests of a light placed in the world as the scene draws it, and of a map's kp_light entities read into lights
// (client/cl_lightcore.c)
#include "acutest.h"
#include "../../client/cl_lightcore.h"

// a map with no entity has no light
static void test_no_entities (void)
{
	TEST_CHECK (CL_MapLightsParse ("", NULL, 0, NULL) == 0);
}

TEST_LIST = {
	{ "no_entities", test_no_entities },
	{ NULL, NULL }
};
