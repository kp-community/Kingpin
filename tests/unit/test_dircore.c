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
// unit tests of an entity's direction as the scene draws it (client/cl_dircore.c). The header is included alone: it
// compiles with nothing but game/q_shared.h, which it includes itself.
#include "acutest.h"
#include "../../client/cl_dircore.h"

// the header gives the direction's type and the share of the pitch
static void test_header (void)
{
	entdir_t	dir = {true, {10, -20}};

	TEST_CHECK (dir.set && dir.angles[PITCH] == 10 && dir.angles[YAW] == -20);
	TEST_CHECK (CL_DIR_PITCH_SHARE > 0 && CL_DIR_PITCH_SHARE < 1);
}

TEST_LIST =
{
	{ "header", test_header },
	{ NULL, NULL }
};
