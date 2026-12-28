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
// unit tests of each entity's own shape on the server's side (server/sv_shapes.c, the store; server/sv_world.c, what
// collides with it), over the collision model of fakes_cm.c
#include "acutest.h"
#include "fakes.h"
#include "fakes_cm.h"
#include "../../server/server.h"

// the server's state sv_world.c reads, and the engine services it calls that fakes.c and fakes_cm.c do not give
server_t		sv;
game_export_t	*ge;
cvar_t			*maxclients;

void Com_DPrintfArea (int area, char *fmt, ...)
{
}

void SV_AntilagClear (void)
{
}

qboolean SV_AntilagBegin (edict_t *shooter, const vec3_t start, const vec3_t mins, const vec3_t maxs, int contentmask)
{
	return false;
}

void SV_AntilagEnd (trace_t *trace)
{
}

int CM_BoxLeafnums (vec3_t mins, vec3_t maxs, int *list, int listsize, int *topnode)
{
	*topnode = 0;
	return 0;
}

int CM_LeafCluster (int leafnum)
{
	return -1;
}

int CM_LeafArea (int leafnum)
{
	return 0;
}

// a number outside the entities has no shape
static void test_record_outside (void)
{
	TEST_CHECK (SV_EntityShapeRecord (-1)->kind == CM_ENTSHAPE_NONE);
	TEST_CHECK (SV_EntityShapeRecord (MAX_EDICTS)->kind == CM_ENTSHAPE_NONE);
}

TEST_LIST =
{
	{ "record_outside", test_record_outside },
	{ NULL, NULL }
};
