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
// unit tests of where the pieces of a body join (ref_gl/gl_rposejoin.c)
#include "acutest.h"
#include "../../ref_gl/gl_rposecore.h"

// no work memory: the search gives up
static void test_no_work_memory (void)
{
	rp_join_in_t	in = { 0 };
	rp_seam_t		seams[1];

	TEST_CHECK (RP_JoinSeams (&in, NULL, 0, seams, 1) == -1);
}

TEST_LIST = {
	{ "no_work_memory", test_no_work_memory },
	{ NULL, NULL }
};
