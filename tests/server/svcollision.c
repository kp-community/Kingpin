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
// the entity collision query extension of the server (server/sv_collision.c) with a world made up here: the arguments it
// refuses, the entities it skips, what it hands the clip (the head node of a brush model or of a box, the angles of a
// SOLID_BSP entity only, the mask as given) and how it turns the clip's trace into its result. The geometry is the clip's
// own: the stub game library's probe (tests/game/gamelib.c) sweeps real brushes through kphost.
// sv_collision.c and sv_ext.c are linked as the engine builds them; the engine's other functions they call are stubs.
#include "../../server/server.h"
#include "../../game/kp_collision.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int		failures;
static char		printed[512];

// the world: the entities, the game's tables, the one inline model
static edict_t			edicts[8];
static game_export_t	game;
static cmodel_t			model = { .headnode = 42 };
server_t				sv;
game_export_t			*ge = &game;
vec3_t					vec3_origin;

// what the clip got and what it answers
static struct
{
	int		calls, headnode, mask;
	vec3_t	start, end, mins, maxs, origin, angles;
	int		box_calls, box_head;
	vec3_t	box_mins, box_maxs;
}	clip;
static trace_t	scripted;

int CM_HeadnodeForBox (vec3_t mins, vec3_t maxs)
{
	clip.box_calls++;
	VectorCopy (mins, clip.box_mins);
	VectorCopy (maxs, clip.box_maxs);
	return clip.box_head = 777;
}

trace_t CM_TransformedBoxTrace (vec3_t start, vec3_t end, vec3_t mins, vec3_t maxs, int headnode, int brushmask,
	vec3_t origin, vec3_t angles)
{
	int		i;

	clip.calls++;
	clip.headnode = headnode;
	clip.mask = brushmask;
	VectorCopy (start, clip.start);
	VectorCopy (end, clip.end);
	VectorCopy (mins, clip.mins);
	VectorCopy (maxs, clip.maxs);
	VectorCopy (origin, clip.origin);
	VectorCopy (angles, clip.angles);
	for (i = 0; i < 3; i++)
		scripted.endpos[i] = start[i] + scripted.fraction * (end[i] - start[i]);	// the end point, as the clip makes it
	return scripted;
}

qboolean SV_GameLoaded (void) { return true; }

// a module that only takes the server's table (KP-RFC 0001)
static const kp_engine_base_t	*engine;
static const kp_game_base_t		module_base = { sizeof(kp_game_base_t), KP_EXT_SPEC_VERSION };

static const kp_game_base_t *KP_EXT_CALL GetGameExtensions (const kp_engine_base_t *e)
{
	engine = e;
	return &module_base;
}

void *Sys_GetGameProc (const char *name)
{
	return !strcmp (name, KP_GET_GAME_EXTENSIONS_NAME) ? (void *)GetGameExtensions : NULL;
}
void Com_Error (int code, char *fmt, ...) { (void) code; fprintf (stderr, "Com_Error: %s\n", fmt); exit (2); }
void Com_sprintf (char *dest, int size, char *fmt, ...)
{
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (dest, size, fmt, ap);
	va_end (ap);
}
void Com_Printf (char *fmt, ...)
{
	va_list	ap;
	size_t	len = strlen (printed);

	va_start (ap, fmt);
	vsnprintf (printed + len, sizeof(printed) - len, fmt, ap);
	va_end (ap);
}

static void Check (int ok, const char *what)
{
	if (!ok)
	{
		printf ("FAIL: %s\n", what);
		failures++;
	}
}

static const kp_collision_v1_t	*coll;

static const float	S[3] = {0, 0, 0}, E[3] = {100, 0, 0};

// the result of a clear trace for end e
static int IsClear (const kp_trace_v1_t *r, const float *e)
{
	static const kp_trace_v1_t	zero;
	kp_trace_v1_t	expect = zero;

	expect.fraction = 1;
	expect.entity = -1;
	VectorCopy (e, expect.endpos);
	return !memcmp (r, &expect, sizeof(expect));
}

static void Entity (int n, solid_t solid, int modelindex)
{
	edict_t	*e = &edicts[n];

	memset (e, 0, sizeof(*e));
	e->inuse = true;
	e->solid = solid;
	e->s.modelindex = modelindex;
	e->area.prev = e->area.next = &e->area;		// linked
	VectorSet (e->mins, -16, -16, -24);
	VectorSet (e->maxs, 16, 16, 32);
	VectorSet (e->s.origin, 10, 20, 30);
	VectorSet (e->s.angles, 0, 90, 0);
	memset (&scripted, 0, sizeof(scripted));
	scripted.fraction = 1;
	memset (&clip, 0, sizeof(clip));
}

static int32_t Trace (int n, int mask, kp_trace_v1_t *r)
{
	return coll->TraceEntity (S, NULL, NULL, E, n, mask, r);
}

static void TestArguments (void)
{
	kp_trace_v1_t	r;
	float			nan = (float)NAN, inf = (float)INFINITY, bad[3] = {0, nan, 0}, big[3] = {inf, 0, 0};
	float			mn[3] = {-1, -1, -1}, mx[3] = {1, 1, 1}, inv[3] = {2, -2, 1};

	Entity (1, SOLID_BBOX, 0);
	Check (coll->TraceEntity (S, NULL, NULL, E, 1, -1, NULL) == KP_COLLISION_INVALID, "a NULL out");
	memset (&r, 0x55, sizeof(r));
	Check (coll->TraceEntity (NULL, NULL, NULL, E, 1, -1, &r) == KP_COLLISION_INVALID && IsClear (&r, E), "a NULL start: a clear trace");
	memset (&r, 0x55, sizeof(r));
	Check (coll->TraceEntity (S, NULL, NULL, NULL, 1, -1, &r) == KP_COLLISION_INVALID && IsClear (&r, vec3_origin), "a NULL end");
	Check (coll->TraceEntity (bad, NULL, NULL, E, 1, -1, &r) == KP_COLLISION_INVALID, "a NaN in start");
	Check (coll->TraceEntity (S, NULL, NULL, big, 1, -1, &r) == KP_COLLISION_INVALID, "an infinity in end");
	Check (coll->TraceEntity (S, bad, mx, E, 1, -1, &r) == KP_COLLISION_INVALID, "a NaN in mins");
	Check (coll->TraceEntity (S, mn, big, E, 1, -1, &r) == KP_COLLISION_INVALID, "an infinity in maxs");
	Check (coll->TraceEntity (S, inv, mx, E, 1, -1, &r) == KP_COLLISION_INVALID, "an element of mins above maxs");
	Check (coll->TraceEntity (S, mn, mx, E, -1, -1, &r) == KP_COLLISION_INVALID, "a negative entity number");
	Check (coll->TraceEntity (S, mn, mx, E, 8, -1, &r) == KP_COLLISION_INVALID && IsClear (&r, E), "an entity number past num_edicts");
	Check (clip.calls == 0, "nothing was clipped for an invalid argument");
	Check (coll->TraceEntity (S, mn, mn, E, 1, -1, &r) == KP_COLLISION_TRACED, "mins equal to maxs is valid");
}

static void TestSkipped (void)
{
	kp_trace_v1_t	r;

	Check (Trace (0, -1, &r) == KP_COLLISION_SKIPPED && IsClear (&r, E), "the world");
	Entity (1, SOLID_BBOX, 0);
	edicts[1].inuse = false;
	Check (Trace (1, -1, &r) == KP_COLLISION_SKIPPED && IsClear (&r, E), "an entity that is not in use");
	Entity (1, SOLID_BBOX, 0);
	edicts[1].area.prev = NULL;
	Check (Trace (1, -1, &r) == KP_COLLISION_SKIPPED, "an unlinked entity");
	Entity (1, SOLID_NOT, 0);
	Check (Trace (1, -1, &r) == KP_COLLISION_SKIPPED, "SOLID_NOT");
	printed[0] = 0;
	sv.models[3] = &model;
	Entity (1, SOLID_BSP, 0);
	Check (Trace (1, -1, &r) == KP_COLLISION_SKIPPED && IsClear (&r, E), "a SOLID_BSP entity with model index 0");
	Check (strstr (printed, "entity 1 is SOLID_BSP") != NULL, "one console line about it");
	printed[0] = 0;
	Check (Trace (1, -1, &r) == KP_COLLISION_SKIPPED && !printed[0], "and not a second");
	SV_CollisionNewMap ();
	Check (Trace (1, -1, &r) == KP_COLLISION_SKIPPED && strstr (printed, "entity 1 is SOLID_BSP") != NULL, "again on the next map");
	Entity (2, SOLID_BSP, 5);
	Check (Trace (2, -1, &r) == KP_COLLISION_SKIPPED && strstr (printed, "entity 2") != NULL, "a model index that names no model");
	Entity (2, SOLID_BSP, 300);
	Check (Trace (2, -1, &r) == KP_COLLISION_SKIPPED, "a model index past the table");
	Entity (2, SOLID_BSP, -1);
	Check (Trace (2, -1, &r) == KP_COLLISION_SKIPPED, "a negative model index");
	Check (clip.calls == 0, "nothing was clipped for a skipped entity");
}

static void TestClip (void)
{
	kp_trace_v1_t	r;
	float			mn[3] = {-1, -2, -3}, mx[3] = {4, 5, 6};

	// a brush entity: its model's head node, its origin and its angles
	Entity (1, SOLID_BSP, 3);
	Check (coll->TraceEntity (S, mn, mx, E, 1, 0x1234, &r) == KP_COLLISION_TRACED, "a SOLID_BSP entity");
	Check (clip.calls == 1 && clip.headnode == 42 && clip.mask == 0x1234 && !clip.box_calls, "the model's head node and the mask as given");
	Check (clip.origin[0] == 10 && clip.angles[1] == 90, "the entity's origin and angles");
	Check (clip.mins[2] == -3 && clip.maxs[1] == 5 && clip.start[0] == 0 && clip.end[0] == 100, "the sweep as given");
	// a trigger volume with a model: the same shape, never rotated
	Entity (1, SOLID_TRIGGER, 3);
	Check (Trace (1, -1, &r) == KP_COLLISION_TRACED && clip.headnode == 42 && clip.angles[1] == 0 && clip.origin[0] == 10,
		"a trigger volume is clipped by its model and never rotated");
	// a trigger volume without a model, and a box entity: the box, never rotated
	Entity (1, SOLID_TRIGGER, 0);
	Check (Trace (1, -1, &r) == KP_COLLISION_TRACED && clip.headnode == 777 && clip.box_mins[0] == -16 && clip.angles[1] == 0,
		"a trigger volume with no model is its box");
	Entity (1, SOLID_BBOX, 3);
	Check (Trace (1, -1, &r) == KP_COLLISION_TRACED && clip.headnode == 777 && clip.box_maxs[2] == 32 && clip.angles[1] == 0,
		"a SOLID_BBOX entity is its box, whatever its model index");
	// no special case for a dead body: the mask is given as it is, the entity is clipped
	Entity (1, SOLID_BBOX, 0);
	edicts[1].svflags = SVF_DEADMONSTER;
	Check (Trace (1, CONTENTS_MONSTER, &r) == KP_COLLISION_TRACED && clip.calls == 1 && clip.mask == CONTENTS_MONSTER,
		"a dead body is clipped with the mask unchanged");
	// NULL mins and maxs are zeros
	Entity (1, SOLID_BBOX, 0);
	Check (Trace (1, -1, &r) == KP_COLLISION_TRACED && !clip.mins[0] && !clip.mins[1] && !clip.maxs[2], "NULL mins and maxs");
}

static void TestResult (void)
{
	kp_trace_v1_t	r, *guard;
	char			buffer[sizeof(*guard) + 16];

	// nothing hit
	Entity (1, SOLID_BBOX, 0);
	Check (Trace (1, -1, &r) == KP_COLLISION_TRACED && IsClear (&r, E), "a sweep that touches nothing");

	// a hit: the fraction, the end point, the normal, the contents, the surface
	Entity (1, SOLID_BBOX, 0);
	scripted.fraction = 0.25f;
	VectorSet (scripted.plane.normal, 0, -1, 0);
	scripted.contents = CONTENTS_MONSTER;
	scripted.surface = &(csurface_t) { "metal", 12, 34 };
	memset (&r, 0x55, sizeof(r));
	Check (Trace (1, -1, &r) == KP_COLLISION_TRACED && r.fraction == 0.25f && r.endpos[0] == 25 && r.endpos[1] == 0, "the hit");
	Check (r.plane_normal[1] == -1 && r.contents == CONTENTS_MONSTER && r.entity == 1 && !r.allsolid && !r.startsolid, "its normal, contents and entity");
	Check (!strcmp (r.surface_name, "metal") && r.surface_flags == 12 && r.surface_value == 34, "its surface");
	Check (r.surface_name[5] == 0 && r.surface_name[15] == 0, "the rest of the name is 0");
	{
		csurface_t	full = { "", 1, 2 };

		memset (full.name, 'a', sizeof(full.name));		// 16 bytes and no terminator
		scripted.surface = &full;
		Trace (1, -1, &r);
		Check (r.surface_name[15] == 0 && !strncmp (r.surface_name, "aaaaaaaaaaaaaaa", 15), "a name of 16 bytes keeps its terminator");
	}

	// the box entity's surface is empty
	scripted.surface = &(csurface_t) { "", 0, 0 };
	Trace (1, -1, &r);
	Check (r.surface_name[0] == 0 && r.surface_flags == 0, "a box entity's surface is empty");

	// started inside and left: startsolid, fraction 1, the entity, no plane
	Entity (1, SOLID_BBOX, 0);
	scripted.startsolid = true;
	scripted.contents = CONTENTS_MONSTER;
	VectorSet (scripted.plane.normal, 0, 0, 1);
	Check (Trace (1, -1, &r) == KP_COLLISION_TRACED && r.startsolid == 1 && r.fraction == 1 && r.entity == 1 && r.plane_normal[2] == 0
		&& r.contents == 0 && r.endpos[0] == 100, "started inside and left");
	// started inside and stopped
	scripted.fraction = 0.5f;
	Trace (1, -1, &r);
	Check (r.startsolid == 1 && r.fraction == 0.5f && r.plane_normal[2] == 1 && r.contents == CONTENTS_MONSTER && r.entity == 1,
		"started inside and stopped");

	// all solid: fraction 0, startsolid, nothing else
	Entity (1, SOLID_BBOX, 0);
	scripted.allsolid = scripted.startsolid = true;
	scripted.fraction = 0.3f;
	VectorSet (scripted.plane.normal, 1, 0, 0);
	scripted.contents = CONTENTS_MONSTER;
	Check (Trace (1, -1, &r) == KP_COLLISION_TRACED && r.allsolid == 1 && r.startsolid == 1 && r.fraction == 0 && r.entity == 1
		&& r.plane_normal[0] == 0 && r.contents == 0 && r.surface_name[0] == 0 && r.endpos[0] == 0, "wholly inside");

	// nothing is written beyond the result
	Entity (1, SOLID_BBOX, 0);
	memset (buffer, 0x7a, sizeof(buffer));
	Check (coll->TraceEntity (S, NULL, NULL, E, 1, -1, (kp_trace_v1_t *)buffer) == KP_COLLISION_TRACED, "a result in a larger buffer");
	Check (buffer[sizeof(kp_trace_v1_t)] == 0x7a && buffer[sizeof(buffer) - 1] == 0x7a, "no write past the result");
}

int main (void)
{
	game.edicts = edicts;
	game.edict_size = sizeof(edict_t);
	game.num_edicts = 8;
	SV_CollisionInit ();
	SV_GameExtensionsInit ();
	coll = engine ? (const kp_collision_v1_t *)engine->GetExtension (KP_COLLISION_EXTENSION) : NULL;
	Check (coll && coll->TraceEntity, "the table has TraceEntity");
	if (!coll)
		return 1;
	TestArguments ();
	TestSkipped ();
	TestClip ();
	TestResult ();
	if (failures)
	{
		printf ("%d checks failed\n", failures);
		return 1;
	}
	printf ("entity collision: ok\n");
	return 0;
}
