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
// unit tests of the entity pose data's checks and posing (ref_gl/gl_rposecore.c)
#include "acutest.h"
#include "../../ref_gl/gl_rposecore.h"

// no set is refused as a whole
static void test_set_null (void)
{
	TEST_CHECK (RP_SetCheck (NULL) == RP_SET_NULL);
}

TEST_LIST = {
	{ "set_null", test_set_null },
	{ NULL, NULL }
};
