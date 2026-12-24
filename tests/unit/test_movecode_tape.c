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
// the movement modules' determinism test: a test module's outputs over a fixed set of inputs and a fixed world
// (qcommon/movecode.c with its runtime)
#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../qcommon/movecode.h"

// an empty buffer is no module
static void test_empty_refused (void)
{
	char	why[128];

	TEST_CHECK (Movecode_Open ((const byte *)"", 0, why, sizeof(why)) == NULL);
	TEST_CHECK (why[0] != 0);
}

TEST_LIST = {
	{ "empty_refused", test_empty_refused },
	{ NULL, NULL }
};
