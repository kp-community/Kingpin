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
// unit tests of an entity's own shape in collision (qcommon/cmodel.c: CM_EntityShapeTrace, CM_EntityShapeBounds and
// CM_EntityAxes; qcommon/cmsphere.c: CMS_ClipBall)
#include "acutest.h"
#include "fakes.h"

// the engine services qcommon/cmodel.c calls that fakes.c and fakes_fs.c do not give
void Com_DPrintfArea (int area, char *fmt, ...)
{
}

int Com_ServerState (void)
{
	return 0;
}

float Cvar_VariableValue (char *var_name)
{
	return 0;
}

void FS_Read (void *buffer, int len, FILE *f)
{
}

// the frame of angles 0 is the world's
static void test_axes_zero (void)
{
	static const vec3_t	zero = {0, 0, 0};
	vec3_t				axis[3];

	CM_EntityAxes (zero, axis);
	TEST_CHECK (axis[0][0] == 1 && axis[0][1] == 0 && axis[0][2] == 0);
	TEST_CHECK (axis[1][0] == 0 && axis[1][1] == 1 && axis[1][2] == 0);
	TEST_CHECK (axis[2][0] == 0 && axis[2][1] == 0 && axis[2][2] == 1);
}

TEST_LIST =
{
	{ "axes_zero", test_axes_zero },
	{ NULL, NULL }
};
