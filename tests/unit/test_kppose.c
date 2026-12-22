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
// unit tests of the client's table of the scene's poses (client/kppose.c)
#include "acutest.h"
#include "../../client/client.h"
#include "fakes.h"

// outside the scene events every call is refused
static void test_refused_outside_scene (void)
{
	kppose_t	pose = { KPPOSE_INIT };

	TEST_CHECK (KP_ScenePoseAdd (&pose) == 0);
	TEST_CHECK (KP_SceneEntityPose (0, 1, 0) == 0);
}

TEST_LIST = {
	{ "refused_outside_scene", test_refused_outside_scene },
	{ NULL, NULL }
};
