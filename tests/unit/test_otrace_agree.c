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
// unit tests of the two worlds of a movement module's oriented traces: the server's (server/sv_world.c,
// SV_MoveOrientedTrace) and the client's (client/cl_world.c, CL_WorldOrientedTrace), over the collision model of
// fakes_cm.c with no wall and no boxes, so that each answers a miss
//
// Partitions (function, partition, representative input, case):
//
//   SV_MoveOrientedTrace    nothing in the way    a box with identity axes: fraction 1 at the end,    miss
//   CL_WorldOrientedTrace                         the world entity on the server, none on the client
#include "acutest.h"
#include "fakes.h"
#include "fakes_cm.h"
#include "../../server/server.h"
#include "../../client/cl_world.h"

// the server's state sv_world.c reads, and the engine services it calls that fakes.c and fakes_cm.c do not give
server_t		sv;
game_export_t	*ge;

static edict_t			edicts[1];
static game_export_t	game;

void Com_DPrintfArea (int area, char *fmt, ...)
{
	(void)area;
	(void)fmt;
}

void SV_AntilagClear (void)
{
}

qboolean SV_AntilagBegin (edict_t *shooter, const vec3_t start, const vec3_t mins, const vec3_t maxs, int contentmask)
{
	(void)shooter;
	(void)start;
	(void)mins;
	(void)maxs;
	(void)contentmask;
	return false;
}

void SV_AntilagEnd (trace_t *trace)
{
	(void)trace;
}

int CM_BoxLeafnums (vec3_t mins, vec3_t maxs, int *list, int listsize, int *topnode)
{
	(void)mins;
	(void)maxs;
	(void)list;
	(void)listsize;
	*topnode = 0;
	return 0;
}

int CM_LeafCluster (int leafnum)
{
	(void)leafnum;
	return -1;
}

int CM_LeafArea (int leafnum)
{
	(void)leafnum;
	return 0;
}

// the collision model's oriented trace, which fakes_cm.c does not answer: nothing hit
trace_t CM_OrientedBoxTrace (const vec3_t start, const vec3_t end, const cmobox_t *box, int headnode, int brushmask)
{
	trace_t		t;

	(void)start;
	(void)box;
	(void)headnode;
	(void)brushmask;
	memset (&t, 0, sizeof(t));
	t.fraction = 1;
	VectorCopy (end, t.endpos);
	return t;
}

static void test_miss (void)
{
	static const cmobox_t	box = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, { -16, -16, -24 }, { 16, 16, 32 } };
	vec3_t		start = { 0, 0, 0 }, end = { 64, 0, 0 };
	cl_world_t	w;
	cl_clip_t	clip = { MASK_PLAYERSOLID, MASK_PLAYERSOLID, 1 };
	trace_t		t;

	Fake_Reset ();
	FakeCM_Reset ();
	memset (&game, 0, sizeof(game));
	game.edicts = edicts;
	ge = &game;
	memset (&w, 0, sizeof(w));

	t = SV_MoveOrientedTrace (start, end, &box, MASK_PLAYERSOLID, 0);
	TEST_CHECK (t.fraction == 1 && VectorCompare (t.endpos, end) && t.ent == edicts);
	t = CL_WorldOrientedTrace (&w, start, end, &box, &clip);
	TEST_CHECK (t.fraction == 1 && VectorCompare (t.endpos, end) && !t.ent);
}

TEST_LIST = {
	{ "miss", test_miss },
	{ NULL, NULL }
};
