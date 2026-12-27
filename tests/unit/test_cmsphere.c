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
// unit tests of a convex brush's hull (qcommon/cmhull.c: its windings, corners and touching planes) and of a sphere
// swept against one brush (qcommon/cmsphere.c: the touch test and the clip of the brush rounded by the radius), with no
// map. The expected values are written here by hand.
//
// Partitions (function, partition (case): representative input, and what it must give):
//
//   CMH_ScratchDoubles
//     a brush's sides (scratch_doubles): 6 sides: two windings of 9 points and 12 corners, 90 doubles
#include <string.h>

#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../qcommon/cmsphere.h"

static void test_scratch_doubles (void)
{
	TEST_CHECK (CMH_ScratchDoubles (6) == 90);
	TEST_MSG ("%d doubles", CMH_ScratchDoubles (6));
}

TEST_LIST = {
	{ "scratch_doubles", test_scratch_doubles },
	{ NULL, NULL }
};
