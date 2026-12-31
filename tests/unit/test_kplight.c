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
// unit tests of a light's rule, its wire text and the text a game library or a map writes it in (qcommon/kplight.c)
#include "acutest.h"
#include "../../qcommon/kplight.h"

// the empty text is no light
static void test_empty (void)
{
	TEST_CHECK (KL_ParseText ("", 0, NULL, 0) == 0);
}

TEST_LIST = {
	{ "empty", test_empty },
	{ NULL, NULL }
};
