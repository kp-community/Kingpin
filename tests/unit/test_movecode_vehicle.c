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
// unit tests of the example vehicle movement module (tests/movecode/vehicle/) run through the movement modules' bridge
// and runtime
#include <stddef.h>

#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/kpmovecode.h"

// the declaration the module keeps in its memory has the places the interface gives it on every compiler
static void test_decl_layout (void)
{
	TEST_CHECK (offsetof (kpm_decl_t, num_modes) == 4 && offsetof (kpm_decl_t, modes) == 8);
	TEST_CHECK (offsetof (kpm_decl_t, num_values) == 8 + 4 * KPM_MAX_MODES);
	TEST_CHECK (offsetof (kpm_decl_t, state_floats) == 76 && offsetof (kpm_decl_t, state_ints) == 80);
	TEST_CHECK (offsetof (kpm_decl_t, state_offset) == 84 && sizeof(kpm_decl_t) == 88);
}

TEST_LIST = {
	{ "decl_layout", test_decl_layout },
	{ NULL, NULL }
};
