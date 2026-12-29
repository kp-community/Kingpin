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
// unit tests of the renderer's matrix maths (ref_gl/gl_matcore.c). No case yet.
#include "acutest.h"
#include "fakes.h"

static void test_placeholder (void)
{
	TEST_CHECK (1);
}

TEST_LIST = {
	{ "placeholder", test_placeholder },
	{ NULL, NULL }
};
