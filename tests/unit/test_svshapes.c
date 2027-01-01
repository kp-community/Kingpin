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
// collides with it; server/sv_antilag.c, a shaped player rewound), over the collision model of fakes_cm.c, which records
// the shaped calls and answers them from a table: the tests check which calls are made with which arguments and what
// the world does with the answers
//
// Partitions (what is tested, the classes, case):
//
//   the store            set, kind none clears, numbers outside the store, clear all           store_set_and_clear
//   Drop                 the entity's shape lost, the others' kept; one without a shape: none  store_drop
//   when a shape applies SOLID_BBOX, SOLID_TRIGGER: the shape; SOLID_BSP, SOLID_NOT, not in use,   shape_applies
//                        an angle NaN or infinite: none, the record kept
//   linking              every solid kind without a shape: its box's abs box and packed solid      link_without_shapes
//                        a shape: its bounds (BBOX, TRIGGER); held unused (BSP, NOT, NaN angle)    link_with_shape
//   clipping             without shapes: the hull's calls (a box unturned, a brush model turned)   clip_without_shapes
//                        a shape: CM_EntityShapeTrace with the sphere, the box upright, the point  clip_with_shapes
//   point contents       without a shape the hull's; a shape: a position test of the point         point_contents
//   the touch hull       a trigger's inline model or box, others SV_HullForEntity's (unchanged)    touch_hull
//   Touching             boxes apart and overlapping; SOLID_NOT; unlinked; an inline-model         touching_boxes
//                        trigger; a shaped mover (box, ball) and a shaped other                    touching_shapes
//   Sweep                no shape and NaN angles: SV_Trace's answer; a box: its axes, the pass      sweep
//                        entity and its own; a ball: from its centre, endpos back to the origin
//   a capsule mover      Touching and Sweep: its segment turned, the radius, offset 0 (from the    capsule_mover
//                        origin, endpos as swept); the entities gathered are those within the
//                        ends' bounds with the radius
//   lag compensation     no shapes: by the box (a turned player is not moved, a start inside the antilag_without_shapes
//                        box is not rewound); a shape: a changed angle or shape alone moves him     antilag_with_shapes
//                        (a capsule's ends alone too), put back with angles and shape, the hit
//                        carried by the offset; the start tested exactly against the rewound
//                        shape, both ways                                                          antilag_start_inside
//   cost                 64 boxed entities: point and box traces with no shapes, all shaped in      timing (prints)
//                        reach, all shaped out of reach
#include <time.h>
#include "acutest.h"
#include "fakes.h"
#include "fakes_cm.h"
#include "../../server/server.h"

// the server's state sv_world.c and sv_antilag.c read, and the engine services they call that fakes.c and fakes_cm.c
// do not give
server_t		sv;
server_static_t	svs;
game_export_t	*ge;
cvar_t			*maxclients;

void Com_DPrintfArea (int area, char *fmt, ...)
{
}

cvar_t *Cvar_FindVar (char *var_name)
{
	return NULL;		// the game library has no antilag of its own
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

#define PLAYERS			2		// maxclients: entities 1 and 2 are players
#define SHOOTER			1
#define TARGET			2
#define MODEL_INDEX		2		// the brush model's inline model (1 is the map's)
#define NUM_EDICTS		(MAX_EDICTS + 1)	// the store's numbers and one past them

static edict_t			edicts[NUM_EDICTS];
static gclient_t		clients[PLAYERS + 1];
static game_export_t	game;
static cvar_t			maxclients_cvar;
static cmodel_t			map_model, brush_model;
static cmodel_t			*model_table[MODEL_INDEX + 1];

static vec3_t			stand_mins = {-16, -16, -24}, stand_maxs = {16, 16, 32};
static vec3_t			model_mins = {-8, -8, -8}, model_maxs = {8, 8, 8};

// an empty level of 100 entities on a map 8192 wide, with the brush model at MODEL_INDEX, at time 0
static void world (void)
{
	Fake_Reset ();
	FakeCM_Reset ();
	memset (edicts, 0, sizeof(edicts));
	memset (clients, 0, sizeof(clients));
	memset (&game, 0, sizeof(game));
	game.edicts = edicts;
	game.edict_size = sizeof(edicts[0]);
	game.num_edicts = 100;
	game.max_edicts = NUM_EDICTS;
	ge = &game;
	maxclients_cvar.value = PLAYERS;
	maxclients = &maxclients_cvar;

	memset (&sv, 0, sizeof(sv));
	memset (&svs, 0, sizeof(svs));
	sv.state = ss_game;
	svs.frame_msec = 25;
	sv.models = model_table;
	sv.num_models = MODEL_INDEX + 1;
	VectorSet (map_model.mins, -4096, -4096, -4096);
	VectorSet (map_model.maxs, 4096, 4096, 4096);
	model_table[1] = &map_model;
	model_table[MODEL_INDEX] = &brush_model;
	brush_model.headnode = FakeCM_Box (model_mins, model_maxs, CONTENTS_SOLID);
	SV_AntilagInit ();
	SV_ClearWorld ();
}

// entity e in use with this solid at x, y, z, the box mins..maxs and angles 0, linked
static edict_t *entity (int e, solid_t solid, float x, float y, float z, const vec3_t mins, const vec3_t maxs)
{
	edict_t	*ent = &edicts[e];

	ent->inuse = true;
	ent->solid = solid;
	ent->s.number = e;
	VectorSet (ent->s.origin, x, y, z);
	VectorCopy (mins, ent->mins);
	VectorCopy (maxs, ent->maxs);
	SV_LinkEdict (ent);
	return ent;
}

static edict_t *standing (int e, float x, float y, float z)
{
	return entity (e, SOLID_BBOX, x, y, z, stand_mins, stand_maxs);
}

static cmentshape_t shape_box (float half)
{
	cmentshape_t	s;

	memset (&s, 0, sizeof(s));
	s.kind = CM_ENTSHAPE_BOX;
	VectorSet (s.mins, -half, -half, -half);
	VectorSet (s.maxs, half, half, half);
	return s;
}

// a ball about centre x, y, z of radius r, held as its cube
static cmentshape_t shape_ball (float x, float y, float z, float r)
{
	cmentshape_t	s;

	memset (&s, 0, sizeof(s));
	s.kind = CM_ENTSHAPE_BALL;
	VectorSet (s.mins, x - r, y - r, z - r);
	VectorSet (s.maxs, x + r, y + r, z + r);
	return s;
}

// the record of a capsule of radius r about the segment a..b
static cmentshape_t shape_capsule (const vec3_t a, const vec3_t b, float r)
{
	cmentshape_t	s;
	int				i;

	memset (&s, 0, sizeof(s));
	s.kind = CM_ENTSHAPE_CAPSULE;
	VectorCopy (a, s.a);
	VectorCopy (b, s.b);
	for (i = 0 ; i < 3 ; i++)
	{
		s.mins[i] = (a[i] < b[i] ? a[i] : b[i]) - r;
		s.maxs[i] = (a[i] < b[i] ? b[i] : a[i]) + r;
	}
	return s;
}

// ent gets the shape and these angles, and is linked again
static void give (edict_t *ent, const cmentshape_t *shape, float pitch, float yaw, float roll)
{
	SV_SetEntityShape (ent->s.number, shape);
	VectorSet (ent->s.angles, pitch, yaw, roll);
	SV_LinkEdict (ent);
}

static qboolean same_vec (const vec3_t a, const vec3_t b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

static qboolean near_vec (const vec3_t a, const vec3_t b)
{
	return fabsf (a[0] - b[0]) < 1e-3f && fabsf (a[1] - b[1]) < 1e-3f && fabsf (a[2] - b[2]) < 1e-3f;
}

// the recorded shaped call at this origin, NULL when none was made
static const fake_shapecall_t *call_at (const vec3_t origin)
{
	int		i;

	for (i = 0 ; i < fake_shapecall_count ; i++)
	{
		if (fake_shapecalls[i].transformed && same_vec (fake_shapecalls[i].origin, origin))
			return &fake_shapecalls[i];
	}
	return NULL;
}

// ---- the store ----

// a number outside the entities has no shape
static void test_record_outside (void)
{
	TEST_CHECK (SV_EntityShapeRecord (-1)->kind == CM_ENTSHAPE_NONE);
	TEST_CHECK (SV_EntityShapeRecord (MAX_EDICTS)->kind == CM_ENTSHAPE_NONE);
}

static void test_store_set_and_clear (void)
{
	cmentshape_t	box = shape_box (8), none;
	edict_t			*ent;

	world ();
	memset (&none, 0, sizeof(none));
	ent = standing (5, 0, 0, 0);
	SV_SetEntityShape (5, &box);
	SV_SetEntityShape (6, &box);
	TEST_CHECK (CM_EntityShapesEqual (SV_EntityShapeRecord (5), &box));
	TEST_CHECK (SV_EntityShape (ent) == SV_EntityShapeRecord (5));

	SV_SetEntityShape (5, &none);
	TEST_CHECK (SV_EntityShapeRecord (5)->kind == CM_ENTSHAPE_NONE);
	TEST_CHECK (SV_EntityShape (ent) == NULL);
	SV_SetEntityShape (5, &none);		// none again: nothing to clear
	TEST_CHECK (SV_EntityShapeRecord (6)->kind == CM_ENTSHAPE_BOX);

	SV_SetEntityShape (-1, &box);
	SV_SetEntityShape (MAX_EDICTS, &box);
	TEST_CHECK (SV_EntityShapeRecord (-1)->kind == CM_ENTSHAPE_NONE);
	TEST_CHECK (SV_EntityShapeRecord (MAX_EDICTS)->kind == CM_ENTSHAPE_NONE);

	SV_EntityShapesClear ();
	TEST_CHECK (SV_EntityShapeRecord (6)->kind == CM_ENTSHAPE_NONE);
	SV_SetEntityShape (5, &box);
	SV_ClearWorld ();		// a level starts
	TEST_CHECK (SV_EntityShapeRecord (5)->kind == CM_ENTSHAPE_NONE);
}

// Drop takes one entity's shape and keeps the others; dropping one without a shape keeps the count, so a shaped entity
// still collides as its shape
static void test_store_drop (void)
{
	cmentshape_t	box = shape_box (8);
	edict_t			*ent;

	world ();
	ent = standing (3, 0, 0, 0);
	standing (4, 100, 0, 0);
	SV_SetEntityShape (3, &box);
	SV_SetEntityShape (4, &box);
	SV_EntityShapeDrop (4);
	SV_EntityShapeDrop (5);
	SV_EntityShapeDrop (4);
	TEST_CHECK (SV_EntityShapeRecord (4)->kind == CM_ENTSHAPE_NONE);
	TEST_CHECK (SV_EntityShapeRecord (3)->kind == CM_ENTSHAPE_BOX);
	TEST_CHECK (SV_EntityShape (ent) == SV_EntityShapeRecord (3));
	SV_EntityShapeDrop (3);
	TEST_CHECK (SV_EntityShape (ent) == NULL);
}

static void test_shape_applies (void)
{
	static const solid_t	solids[] = {SOLID_NOT, SOLID_TRIGGER, SOLID_BBOX, SOLID_BSP};
	static const qboolean	shaped[] = {false, true, true, false};
	cmentshape_t	box = shape_box (8);
	float			bad[] = {NAN, INFINITY, -INFINITY};
	edict_t			*ent;
	int				i, j;

	world ();
	ent = standing (5, 0, 0, 0);
	SV_SetEntityShape (5, &box);
	for (i = 0 ; i < 4 ; i++)
	{
		ent->solid = solids[i];
		TEST_CHECK ((SV_EntityShape (ent) != NULL) == shaped[i]);
		TEST_MSG ("solid %d", solids[i]);
	}

	ent->solid = SOLID_BBOX;
	for (i = 0 ; i < 3 ; i++)
	{
		for (j = 0 ; j < 3 ; j++)
		{
			VectorClear (ent->s.angles);
			ent->s.angles[j] = bad[i];
			TEST_CHECK (SV_EntityShape (ent) == NULL);
			TEST_MSG ("angle %d %g", j, bad[i]);
		}
	}
	VectorSet (ent->s.angles, 0, 720, -45);
	TEST_CHECK (SV_EntityShape (ent) != NULL);

	ent->inuse = false;
	TEST_CHECK (SV_EntityShape (ent) == NULL);
	TEST_CHECK (SV_EntityShapeRecord (5)->kind == CM_ENTSHAPE_BOX);		// held, unused
	ent->inuse = true;
	TEST_CHECK (SV_EntityShape (ent) != NULL);
}

// ---- linking ----

// without a shape SV_LinkEdict gives each solid kind the abs box and packed solid written out here
static void test_link_without_shapes (void)
{
	static const struct
	{
		solid_t	solid;
		int		svflags;
		float	origin[3], mins[3], maxs[3], angles[3];
		float	absmin[3], absmax[3];
		int		packed;
		qboolean	linked;
	} cases[] =
	{
		{ SOLID_BBOX, 0, {100, 200, 300}, {-16, -16, -24}, {16, 16, 32}, {0, 45, 0},
			{83, 183, 275}, {117, 217, 333}, (8 << 10) | (3 << 5) | 2, true },
		{ SOLID_BBOX, SVF_DEADMONSTER, {100, 200, 300}, {-16, -16, -24}, {16, 16, 32}, {0, 45, 0},
			{83, 183, 275}, {117, 217, 333}, 0, true },
		{ SOLID_BSP, 0, {100, 0, 0}, {-10, -20, -5}, {30, 5, 5}, {0, 45, 0},
			{69, -31, -31}, {131, 31, 31}, 31, true },		// turned: the reach of its farthest side
		{ SOLID_BSP, 0, {0, 0, 0}, {-10, -20, -5}, {30, 5, 5}, {0, 0, 0},
			{-11, -21, -6}, {31, 6, 6}, 31, true },
		{ SOLID_TRIGGER, 0, {0, 0, 0}, {-8, -8, -8}, {8, 8, 8}, {0, 90, 0},
			{-9, -9, -9}, {9, 9, 9}, 0, true },
		{ SOLID_NOT, 0, {0, 0, 0}, {-8, -8, -8}, {8, 8, 8}, {30, 0, 0},
			{-9, -9, -9}, {9, 9, 9}, 0, false },
	};
	int		i;

	for (i = 0 ; i < (int)(sizeof(cases) / sizeof(cases[0])) ; i++)
	{
		edict_t	*ent = &edicts[5];

		world ();
		ent->inuse = true;
		ent->solid = cases[i].solid;
		ent->svflags = cases[i].svflags;
		ent->s.number = 5;
		VectorCopy (cases[i].origin, ent->s.origin);
		VectorCopy (cases[i].mins, ent->mins);
		VectorCopy (cases[i].maxs, ent->maxs);
		VectorCopy (cases[i].angles, ent->s.angles);
		SV_LinkEdict (ent);
		TEST_CHECK (same_vec (ent->absmin, cases[i].absmin) && same_vec (ent->absmax, cases[i].absmax));
		TEST_CHECK (ent->s.solid == cases[i].packed);
		TEST_CHECK ((ent->area.prev != NULL) == cases[i].linked);
		TEST_CHECK (fake_boundscall_count == 0);
		TEST_MSG ("case %d: abs %g %g %g to %g %g %g, packed %d", i, ent->absmin[0], ent->absmin[1], ent->absmin[2],
			ent->absmax[0], ent->absmax[1], ent->absmax[2], ent->s.solid);
	}
}

static void test_link_with_shape (void)
{
	static const solid_t	solids[] = {SOLID_BBOX, SOLID_TRIGGER, SOLID_BSP, SOLID_NOT};
	cmentshape_t	box = shape_box (8);
	const vec3_t	origin = {10, 20, 30}, angles = {0, 30, 45};
	const vec3_t	shaped_min = {1, 11, 21}, shaped_max = {19, 29, 39};		// the fake's bounds, unturned, plus 1
	const vec3_t	box_min = {-7, 3, 5}, box_max = {27, 37, 63};
	edict_t			*ent;
	int				i;

	for (i = 0 ; i < 4 ; i++)
	{
		world ();
		ent = entity (5, solids[i], 10, 20, 30, stand_mins, stand_maxs);
		if (i < 2)
			give (ent, &box, 0, 30, 45);
		else
			give (ent, &box, 0, 0, 0);		// a turned SOLID_BSP model's reach would differ from its box
		if (i < 2)
		{
			TEST_CHECK (fake_boundscall_count == 1);
			TEST_CHECK (CM_EntityShapesEqual (&fake_boundscalls[0].entity, &box));
			TEST_CHECK (same_vec (fake_boundscalls[0].origin, origin) && same_vec (fake_boundscalls[0].angles, angles));
			TEST_CHECK (same_vec (ent->absmin, shaped_min) && same_vec (ent->absmax, shaped_max));
		}
		else
		{
			TEST_CHECK (fake_boundscall_count == 0);
			TEST_CHECK (same_vec (ent->absmin, box_min) && same_vec (ent->absmax, box_max));
		}
		TEST_CHECK (ent->s.solid == (solids[i] == SOLID_BBOX ? (8 << 10) | (3 << 5) | 2 : solids[i] == SOLID_BSP ? 31 : 0));
		TEST_MSG ("solid %d", solids[i]);
	}

	// angles that are not finite: the box
	world ();
	ent = standing (5, 10, 20, 30);
	give (ent, &box, NAN, 0, 0);
	TEST_CHECK (fake_boundscall_count == 0);
	TEST_CHECK (same_vec (ent->absmin, box_min) && same_vec (ent->absmax, box_max));
}

// ---- clipping and contents ----

// the world of the clip tests: the mover (player 1) at the origin, a box turned 45 degrees at x 100, the brush model
// turned 30 degrees at x 200, a trigger at x 150 and a SOLID_NOT box at x 250, all on the line of the sweep
static void clip_world (void)
{
	edict_t	*ent;

	world ();
	standing (1, 0, 0, 0);
	ent = standing (2, 100, 0, 0);
	VectorSet (ent->s.angles, 0, 45, 0);
	SV_LinkEdict (ent);
	ent = entity (3, SOLID_BSP, 200, 0, 0, model_mins, model_maxs);
	ent->s.modelindex = MODEL_INDEX;
	VectorSet (ent->s.angles, 0, 30, 0);
	SV_LinkEdict (ent);
	entity (4, SOLID_TRIGGER, 150, 0, 0, model_mins, model_maxs);
	entity (5, SOLID_NOT, 250, 0, 0, model_mins, model_maxs);
}

static void test_clip_without_shapes (void)
{
	const cmshape_t		sphere = { NULL, 4 };
	const vec3_t		start = {0, 0, 0}, end = {300, 0, 0}, at_box = {100, 0, 0}, at_model = {200, 0, 0};
	const vec3_t		zero = {0, 0, 0}, turned = {0, 30, 0};
	vec3_t				pmins = {-1, -1, -1}, pmaxs = {1, 1, 1}, from = {0, 0, 0}, to = {300, 0, 0};
	const fake_shapecall_t	*c;
	trace_t				trace;

	clip_world ();
	trace = SV_MoveShapeTrace (start, end, &sphere, MASK_SHOT, 0);
	TEST_CHECK (fake_shapecall_count == 3);		// the map, the box, the brush model
	TEST_CHECK (!fake_shapecalls[0].transformed && fake_shapecalls[0].headnode == 0);
	c = call_at (at_box);
	TEST_CHECK (c && c->headnode == CM_HeadnodeForBox (stand_mins, stand_maxs) && same_vec (c->angles, zero));
	TEST_CHECK (c && c->sphere && c->radius == 4 && c->mask == MASK_SHOT && c->entity.kind == CM_ENTSHAPE_NONE);
	c = call_at (at_model);
	TEST_CHECK (c && c->headnode == brush_model.headnode && same_vec (c->angles, turned));
	TEST_CHECK (trace.fraction == 1 && trace.ent == ge->edicts);

	// a box: the fake's box clip, against the box at x 100 (its face at 84, the clip's at 83)
	clip_world ();
	trace = SV_Trace (from, pmins, pmaxs, to, &edicts[1], MASK_SHOT);
	TEST_CHECK (trace.ent == &edicts[2] && trace.fraction == 83.0f / 300.0f);
	TEST_CHECK (fake_shapecall_count == 0);
}

static void test_clip_with_shapes (void)
{
	const cmshape_t		sphere = { NULL, 4 };
	const vec3_t		start = {0, 0, 0}, end = {300, 0, 0}, at_box = {100, 0, 0}, at_model = {200, 0, 0};
	const vec3_t		turned = {0, 30, 20};
	const vec3_t		identity[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
	vec3_t				pmins = {-1, -1, -2}, pmaxs = {1, 1, 3}, from = {0, 0, 0}, to = {300, 0, 0};
	cmentshape_t		box = shape_box (8), ball = shape_ball (0, 0, 4, 6);
	const fake_shapecall_t	*c;
	trace_t				trace;
	int					i;

	// the sphere against a shaped box and a brush model holding a shape it does not use
	clip_world ();
	give (&edicts[2], &box, 0, 30, 20);
	SV_SetEntityShape (3, &ball);
	trace = SV_MoveShapeTrace (start, end, &sphere, MASK_SHOT, 0);
	TEST_CHECK (fake_shapecall_count == 3);
	c = call_at (at_box);
	TEST_CHECK (c && c->headnode == -1 && CM_EntityShapesEqual (&c->entity, &box) && same_vec (c->angles, turned));
	TEST_CHECK (c && c->sphere && c->radius == 4 && c->mask == MASK_SHOT);
	TEST_CHECK (c && same_vec (c->start, start) && same_vec (c->end, end));
	c = call_at (at_model);
	TEST_CHECK (c && c->headnode == brush_model.headnode && c->entity.kind == CM_ENTSHAPE_NONE);

	// gi.trace's box: made upright; a point: a box of no size; the answer is the entity's
	clip_world ();
	give (&edicts[2], &box, 0, 30, 20);
	FakeCM_EntityShapeAnswer (at_box, 0.25f, CONTENTS_MONSTER);
	trace = SV_Trace (from, pmins, pmaxs, to, &edicts[1], MASK_SHOT);
	TEST_CHECK (trace.ent == &edicts[2] && trace.fraction == 0.25f && trace.contents == CONTENTS_MONSTER);
	c = call_at (at_box);
	TEST_CHECK (c && !c->sphere && same_vec (c->box.mins, pmins) && same_vec (c->box.maxs, pmaxs));
	for (i = 0 ; i < 3 ; i++)
		TEST_CHECK (c && same_vec (c->box.axis[i], identity[i]));
	trace = SV_Trace (from, NULL, NULL, to, &edicts[1], MASK_SHOT);
	c = &fake_shapecalls[fake_shapecall_count - 1];
	TEST_CHECK (!c->sphere && same_vec (c->box.mins, vec3_origin) && same_vec (c->box.maxs, vec3_origin));
	TEST_CHECK (trace.ent == &edicts[2] && trace.fraction == 0.25f);

	// a shape on a SOLID_NOT entity is not met; angles that are not finite: the box
	clip_world ();
	give (&edicts[2], &box, 0, INFINITY, 0);
	SV_SetEntityShape (5, &box);
	trace = SV_MoveShapeTrace (start, end, &sphere, MASK_SHOT, 0);
	c = call_at (at_box);
	TEST_CHECK (fake_shapecall_count == 3 && c && c->headnode != -1 && c->entity.kind == CM_ENTSHAPE_NONE);
}

static void test_point_contents (void)
{
	vec3_t			inside = {100, 0, 0}, beside = {100, 14, 0};
	cmentshape_t	box = shape_box (16);
	const fake_shapecall_t	*c;

	clip_world ();
	TEST_CHECK (SV_PointContents (inside) == CONTENTS_MONSTER);
	TEST_CHECK (SV_PointContents (beside) == CONTENTS_MONSTER);
	TEST_CHECK (fake_shapecall_count == 0);

	// a shape: a position test of the point, whose answer decides (the fake answers by the entity's origin)
	clip_world ();
	give (&edicts[2], &box, 0, 45, 0);
	TEST_CHECK (SV_PointContents (beside) == 0);
	c = &fake_shapecalls[0];
	TEST_CHECK (fake_shapecall_count == 1 && c->headnode == -1 && CM_EntityShapesEqual (&c->entity, &box));
	TEST_CHECK (same_vec (c->start, beside) && same_vec (c->end, beside) && c->sphere && c->radius == 0);
	TEST_CHECK (c->mask == MASK_ALL && same_vec (c->origin, edicts[2].s.origin) && same_vec (c->angles, edicts[2].s.angles));
	FakeCM_EntityShapeAnswer (edicts[2].s.origin, 0, CONTENTS_MONSTER);
	FakeCM_EntityShapeSolid (edicts[2].s.origin, false);
	TEST_CHECK (SV_PointContents (inside) == CONTENTS_MONSTER);
}

// ---- the touch hull, Touching and Sweep ----

static void test_touch_hull (void)
{
	edict_t	*trigger, *model, *box;
	int		headnode, boxnode;

	world ();
	trigger = entity (5, SOLID_TRIGGER, 0, 0, 0, stand_mins, stand_maxs);
	boxnode = CM_HeadnodeForBox (stand_mins, stand_maxs);

	trigger->s.modelindex = MODEL_INDEX;
	TEST_CHECK (SV_TouchHullForEntity (trigger, &headnode) && headnode == brush_model.headnode);
	TEST_CHECK (SV_HullForEntity (trigger, &headnode) && headnode == boxnode);		// gi.trace's: unchanged
	trigger->s.modelindex = 0;		// no model
	TEST_CHECK (SV_TouchHullForEntity (trigger, &headnode) && headnode == boxnode);
	trigger->s.modelindex = MODEL_INDEX + 1;		// a model that is not the map's
	TEST_CHECK (SV_TouchHullForEntity (trigger, &headnode) && headnode == boxnode);

	model = entity (6, SOLID_BSP, 0, 0, 0, model_mins, model_maxs);
	model->s.modelindex = MODEL_INDEX;
	TEST_CHECK (SV_TouchHullForEntity (model, &headnode) && headnode == brush_model.headnode);
	model->s.modelindex = MODEL_INDEX + 1;
	TEST_CHECK (!SV_TouchHullForEntity (model, &headnode));

	box = standing (7, 0, 0, 0);
	box->s.modelindex = MODEL_INDEX;
	TEST_CHECK (SV_TouchHullForEntity (box, &headnode) && headnode == boxnode);
}

static void test_touching_boxes (void)
{
	edict_t	*ent, *other, *trigger;

	world ();
	ent = standing (5, 0, 0, 0);
	other = standing (6, 20, 0, 0);
	TEST_CHECK (SV_EntitiesTouch (ent, other));
	other->s.origin[0] = 40;
	SV_LinkEdict (other);
	TEST_CHECK (!SV_EntitiesTouch (ent, other));

	other->s.origin[0] = 20;
	other->solid = SOLID_NOT;
	SV_LinkEdict (other);
	TEST_CHECK (!SV_EntitiesTouch (ent, other));
	other->solid = SOLID_BBOX;
	SV_UnlinkEdict (other);
	TEST_CHECK (!SV_EntitiesTouch (ent, other));
	TEST_CHECK (fake_shapecall_count == 0);

	// a trigger of the brush model (-8 to 8) whose box is larger: its model decides
	trigger = entity (7, SOLID_TRIGGER, 100, 0, 0, stand_mins, stand_maxs);
	trigger->s.modelindex = MODEL_INDEX;
	ent->s.origin[0] = 120;
	SV_LinkEdict (ent);
	TEST_CHECK (SV_EntitiesTouch (ent, trigger));
	ent->s.origin[0] = 126;			// its box would still overlap
	SV_LinkEdict (ent);
	TEST_CHECK (!SV_EntitiesTouch (ent, trigger));
}

static void test_touching_shapes (void)
{
	cmentshape_t	box = shape_box (8), ball = shape_ball (8, 0, 0, 4);
	vec3_t			axis[3], centre;
	edict_t			*ent, *other;
	const fake_shapecall_t	*c;
	int				i;

	// a shaped mover against a box: its box along its own axes, at its origin, every contents bit
	world ();
	ent = standing (5, 0, 0, 0);
	other = standing (6, 20, 0, 0);
	give (ent, &box, 0, 90, 30);
	TEST_CHECK (!SV_EntitiesTouch (ent, other));		// the fake's shaped answers miss unless told
	c = &fake_shapecalls[0];
	TEST_CHECK (fake_shapecall_count == 1 && c->transformed && c->headnode == CM_HeadnodeForBox (other->mins, other->maxs));
	TEST_CHECK (same_vec (c->start, ent->s.origin) && same_vec (c->end, ent->s.origin) && c->mask == MASK_ALL);
	TEST_CHECK (same_vec (c->origin, other->s.origin) && same_vec (c->angles, vec3_origin));
	CMO_EntityAxes (ent->s.angles, axis);
	for (i = 0 ; i < 3 ; i++)
		TEST_CHECK (same_vec (c->box.axis[i], axis[i]));
	TEST_CHECK (same_vec (c->box.mins, box.mins) && same_vec (c->box.maxs, box.maxs));
	FakeCM_ShapeAnswer (c->headnode, 0, CONTENTS_MONSTER);
	FakeCM_ShapeSolid (c->headnode, false);
	TEST_CHECK (SV_EntitiesTouch (ent, other));

	// a ball: a sphere about its centre, turned with the entity (yaw 90: its x along the world's y)
	world ();
	ent = standing (5, 0, 0, 0);
	other = standing (6, 20, 0, 0);
	give (ent, &ball, 0, 90, 0);
	SV_EntitiesTouch (ent, other);
	c = &fake_shapecalls[0];
	VectorSet (centre, 0, 8, 0);
	TEST_CHECK (c->sphere && c->radius == 4 && near_vec (c->start, centre) && same_vec (c->start, c->end));

	// a shaped other: CM_EntityShapeTrace with the mover's box upright
	world ();
	ent = standing (5, 0, 0, 0);
	other = standing (6, 20, 0, 0);
	give (other, &box, 10, 20, 30);
	TEST_CHECK (!SV_EntitiesTouch (ent, other));
	c = &fake_shapecalls[0];
	TEST_CHECK (fake_shapecall_count == 1 && c->headnode == -1 && CM_EntityShapesEqual (&c->entity, &box));
	TEST_CHECK (same_vec (c->box.mins, stand_mins) && same_vec (c->box.maxs, stand_maxs) && c->box.axis[0][0] == 1);
	TEST_CHECK (same_vec (c->angles, other->s.angles) && c->mask == MASK_ALL);

	// a brush model is turned by its angles
	world ();
	ent = standing (5, 0, 0, 0);
	give (ent, &box, 0, 0, 0);
	other = entity (6, SOLID_BSP, 10, 0, 0, model_mins, model_maxs);
	other->s.modelindex = MODEL_INDEX;
	VectorSet (other->s.angles, 0, 30, 0);
	SV_LinkEdict (other);
	SV_EntitiesTouch (ent, other);
	c = &fake_shapecalls[0];
	TEST_CHECK (c->headnode == brush_model.headnode && same_vec (c->angles, other->s.angles));
}

static void test_sweep (void)
{
	cmentshape_t	box = shape_box (8), ball = shape_ball (8, 0, 0, 4);
	vec3_t			end = {300, 0, 0}, from = {0, 0, 0}, axis[3], half = {150, 0, 0};
	const vec3_t	centre_from = {0, 8, 0}, centre_to = {300, 8, 0};
	edict_t			*ent, *wall, *owned;
	const fake_shapecall_t	*c;
	trace_t			swept, traced;
	int				i;

	// no shape, and a shape with angles that are not finite: gi.trace's answer
	for (i = 0 ; i < 2 ; i++)
	{
		world ();
		ent = standing (5, 0, 0, 0);
		wall = standing (6, 100, 0, 0);
		if (i)
			give (ent, &box, 0, NAN, 0);
		swept = SV_SweepEntity (ent, end, MASK_PLAYERSOLID);
		traced = SV_Trace (ent->s.origin, ent->mins, ent->maxs, end, ent, MASK_PLAYERSOLID);
		TEST_CHECK (swept.ent == wall && swept.ent == traced.ent && swept.fraction == traced.fraction);
		TEST_CHECK (same_vec (swept.endpos, traced.endpos) && fake_shapecall_count == 0);
	}

	// a box: along its own axes from its origin; it and what it owns are not clipped
	world ();
	ent = standing (5, 0, 0, 0);
	wall = standing (6, 100, 0, 0);
	owned = standing (7, 50, 0, 0);
	owned->owner = ent;
	give (ent, &box, 0, 30, 0);
	FakeCM_ShapeAnswer (CM_HeadnodeForBox (wall->mins, wall->maxs), 0.5f, CONTENTS_MONSTER);
	swept = SV_SweepEntity (ent, end, MASK_PLAYERSOLID);
	TEST_CHECK (fake_shapecall_count == 2);		// the map, the wall
	c = &fake_shapecalls[0];
	CMO_EntityAxes (ent->s.angles, axis);
	TEST_CHECK (!c->transformed && same_vec (c->start, from) && same_vec (c->end, end) && c->mask == MASK_PLAYERSOLID);
	for (i = 0 ; i < 3 ; i++)
		TEST_CHECK (same_vec (c->box.axis[i], axis[i]));
	TEST_CHECK (same_vec (c->box.mins, box.mins) && same_vec (c->box.maxs, box.maxs));
	TEST_CHECK (same_vec (fake_shapecalls[1].origin, wall->s.origin));
	TEST_CHECK (swept.ent == wall && swept.fraction == 0.5f && same_vec (swept.endpos, half));

	// a ball: from its centre (yaw 90: 8 along the world's y), endpos back at the origin's place
	world ();
	ent = standing (5, 0, 0, 0);
	give (ent, &ball, 0, 90, 0);
	swept = SV_SweepEntity (ent, end, MASK_PLAYERSOLID);
	c = &fake_shapecalls[0];
	TEST_CHECK (c->sphere && c->radius == 4 && near_vec (c->start, centre_from)
		&& near_vec (c->end, centre_to));
	TEST_CHECK (swept.fraction == 1 && same_vec (swept.endpos, end));
	FakeCM_ShapeAnswer (0, 0.5f, CONTENTS_SOLID);
	swept = SV_SweepEntity (ent, end, MASK_PLAYERSOLID);
	TEST_CHECK (swept.fraction == 0.5f && swept.ent == ge->edicts && near_vec (swept.endpos, half));
}

// a capsule mover: its segment turned with the entity (yaw 90: its x along the world's y), offset 0 (it moves from the
// origin), and the server gathers the entities within the segment's bounds with the radius, not the radius alone
static void test_capsule_mover (void)
{
	const vec3_t	seg_a = {0, 0, 0}, seg_b = {16, 0, 0}, turned_b = {0, 16, 0}, end = {300, 0, 0}, half = {150, 0, 0};
	cmentshape_t	capsule = shape_capsule (seg_a, seg_b, 4);
	edict_t			*ent, *other;
	const fake_shapecall_t	*c;
	trace_t			swept;
	int				i, asked;

	// Touching: the turned segment and the radius, from the origin itself
	world ();
	ent = standing (5, 0, 0, 0);
	other = standing (6, 20, 0, 0);
	give (ent, &capsule, 0, 90, 0);
	SV_EntitiesTouch (ent, other);
	TEST_CHECK (fake_shapecall_count == 1);
	c = &fake_shapecalls[0];
	TEST_CHECK (c->capsule && !c->sphere && c->radius == 4 && c->mask == MASK_ALL);
	TEST_CHECK (same_vec (c->start, ent->s.origin) && same_vec (c->end, ent->s.origin));
	TEST_CHECK (near_vec (c->segment.a, seg_a) && near_vec (c->segment.b, turned_b));

	// Sweep: from the origin to end, endpos not moved by an offset; the entities asked are the ones within the
	// segment's bounds (y from -4 to 20, one more for the grid): the box at y 36 (its bounds from 20) is, the one at
	// y 40 (from 24) is not
	world ();
	ent = standing (5, 0, 0, 0);
	give (ent, &capsule, 0, 90, 0);
	standing (6, 100, 36, 0);
	standing (7, 100, 40, 0);
	swept = SV_SweepEntity (ent, end, MASK_PLAYERSOLID);
	asked = 0;
	for (i = 0 ; i < fake_shapecall_count ; i++)
		asked += fake_shapecalls[i].headnode == CM_HeadnodeForBox (stand_mins, stand_maxs);
	TEST_CHECK (fake_shapecall_count == 2 && asked == 1);		// the map, and one of the two boxes
	c = &fake_shapecalls[0];
	TEST_CHECK (c->capsule && c->radius == 4 && same_vec (c->start, ent->s.origin) && same_vec (c->end, end));
	TEST_CHECK (near_vec (c->segment.a, seg_a) && near_vec (c->segment.b, turned_b));
	TEST_CHECK (swept.fraction == 1 && same_vec (swept.endpos, end));
	FakeCM_ShapeAnswer (0, 0.5f, CONTENTS_SOLID);
	swept = SV_SweepEntity (ent, end, MASK_PLAYERSOLID);
	TEST_CHECK (swept.fraction == 0.5f && swept.ent == ge->edicts && near_vec (swept.endpos, half));
}

// ---- lag compensation ----

typedef struct
{
	float			origin[3], angles[3];
	cmentshape_t	shape;
} pose_t;

static edict_t *player (int e, const pose_t *pose)
{
	edict_t	*ent = &edicts[e];

	ent->client = &clients[e];
	ent->inuse = true;
	ent->solid = SOLID_BBOX;
	ent->s.number = e;
	VectorCopy (stand_mins, ent->mins);
	VectorCopy (stand_maxs, ent->maxs);
	VectorCopy (pose->origin, ent->s.origin);
	VectorCopy (pose->angles, ent->s.angles);
	SV_SetEntityShape (e, &pose->shape);
	SV_LinkEdict (ent);
	return ent;
}

// the shooter at the origin, its view at time 100; the target recorded at time 100 in pose then and at time 200 (now)
// in pose now
static edict_t *antilag_world (const pose_t *then, const pose_t *now)
{
	static const pose_t	still;
	edict_t				*target;

	world ();
	player (SHOOTER, &still);
	player (TARGET, then);
	sv.time = 100;
	SV_AntilagRecord ();
	target = player (TARGET, now);
	sv.time = 200;
	SV_AntilagRecord ();
	SV_AntilagAck (&edicts[SHOOTER], 100, SV_BASE_MSEC);
	SV_AntilagThink (&edicts[SHOOTER], 100);
	fake_shapecall_count = 0;
	return target;
}

// the shooter's shot from (x, y, 0) along x to x 300; moved is set when the target was rewound for it (linked twice)
static trace_t shoot (float x, float y, qboolean *moved)
{
	vec3_t	start = {0, 0, 0}, end = {300, 0, 0};
	int		links = edicts[TARGET].linkcount;
	trace_t	trace;

	start[0] = x;
	start[1] = end[1] = y;
	trace = SV_Trace (start, NULL, NULL, end, &edicts[SHOOTER], MASK_SHOT);
	*moved = edicts[TARGET].linkcount == links + 2;
	return trace;
}

static void test_antilag_without_shapes (void)
{
	pose_t		then = {{100, 0, 0}, {0, 0, 0}}, now = {{100, 50, 0}, {0, 0, 0}}, turned = {{100, 0, 0}, {0, 90, 0}};
	const vec3_t	hit = {84, 50, 0};		// the rewound box's face, carried onto the body now
	edict_t		*target;
	qboolean	moved;
	trace_t		trace;

	target = antilag_world (&then, &now);
	trace = shoot (0, 0, &moved);
	TEST_CHECK (moved && trace.ent == target && trace.fraction == 84.0f / 300.0f && same_vec (trace.endpos, hit));
	TEST_CHECK (same_vec (target->s.origin, now.origin) && target->area.prev != NULL);

	// turned alone: nothing a box shows differs, so he is not moved
	target = antilag_world (&then, &turned);
	shoot (0, 0, &moved);
	TEST_CHECK (!moved && same_vec (target->s.angles, turned.angles));

	// a start inside the rewound box: not rewound
	target = antilag_world (&then, &now);
	shoot (100, 0, &moved);
	TEST_CHECK (!moved);
	TEST_CHECK (fake_shapecall_count == 0);
}

static void test_antilag_with_shapes (void)
{
	pose_t		then = {{100, 0, 0}, {0, 0, 30}}, now;
	const vec3_t	hit = {150, 50, 0};
	const vec3_t	a1 = {0, -4, 0}, b1 = {16, 4, 0}, a2 = {0, 4, 0}, b2 = {16, -4, 0};
	edict_t		*target;
	const fake_shapecall_t	*c;
	qboolean	moved;
	trace_t		trace;

	then.shape = shape_box (8);

	// a changed angle alone moves him: the start's test and the clip at the rewound angles, then his own back
	now = then;
	now.angles[ROLL] = -30;
	target = antilag_world (&then, &now);
	trace = shoot (0, 0, &moved);
	TEST_CHECK (moved && fake_shapecall_count == 2);
	c = &fake_shapecalls[0];
	TEST_CHECK (same_vec (c->start, vec3_origin) && same_vec (c->end, vec3_origin) && c->sphere && c->radius == 0);
	TEST_CHECK (same_vec (c->origin, then.origin) && same_vec (c->angles, then.angles) && CM_EntityShapesEqual (&c->entity, &then.shape));
	c = &fake_shapecalls[1];
	TEST_CHECK (same_vec (c->angles, then.angles) && c->end[0] == 300);
	TEST_CHECK (same_vec (target->s.angles, now.angles) && CM_EntityShapesEqual (SV_EntityShapeRecord (TARGET), &now.shape));

	// a changed shape alone moves him; the hit on the rewound shape is carried onto his body now by the offset
	now = then;
	now.shape = shape_box (12);
	now.origin[1] = 50;
	target = antilag_world (&then, &now);
	FakeCM_EntityShapeAnswer (then.origin, 0.5f, CONTENTS_MONSTER);
	trace = shoot (0, 0, &moved);
	TEST_CHECK (moved && trace.ent == target && trace.fraction == 0.5f && same_vec (trace.endpos, hit));
	TEST_CHECK (CM_EntityShapesEqual (&fake_shapecalls[1].entity, &then.shape));
	TEST_CHECK (same_vec (target->s.origin, now.origin) && CM_EntityShapesEqual (SV_EntityShapeRecord (TARGET), &now.shape));

	// a capsule's ends alone differ (the same bounds): he is moved, and the record put back is his own
	then.shape = shape_capsule (a1, b1, 4);
	now = then;
	now.shape = shape_capsule (a2, b2, 4);
	TEST_CHECK (!CM_EntityShapesEqual (&then.shape, &now.shape));
	target = antilag_world (&then, &now);
	shoot (0, 0, &moved);
	TEST_CHECK (moved && CM_EntityShapesEqual (SV_EntityShapeRecord (TARGET), &now.shape));
	TEST_CHECK (CM_EntityShapesEqual (&fake_shapecalls[1].entity, &then.shape));
	then.shape = shape_box (8);

	// nothing differs: not moved
	target = antilag_world (&then, &then);
	shoot (0, 0, &moved);
	TEST_CHECK (!moved && fake_shapecall_count == 2);		// the start's test, the clip where he is

	// a shape only now, none then: the record's box is tested by its bounds, and he is moved to it
	now = then;
	memset (&then.shape, 0, sizeof(then.shape));
	target = antilag_world (&then, &now);
	shoot (0, 0, &moved);
	TEST_CHECK (moved && fake_shapecall_count == 0);		// his box then: CM_TransformedBoxTrace
	TEST_CHECK (CM_EntityShapesEqual (SV_EntityShapeRecord (TARGET), &now.shape));
}

// the start of the shot tested against the rewound shape exactly, not its bounds, both ways
static void test_antilag_start_inside (void)
{
	pose_t		then = {{100, 0, 0}, {0, 45, 30}}, now;
	qboolean	moved;

	then.shape = shape_box (16);
	now = then;
	now.origin[1] = 50;

	// outside the box's bounds (16 from the origin: from 84), inside the turned shape: not rewound
	antilag_world (&then, &now);
	FakeCM_EntityShapeAnswer (then.origin, 0, CONTENTS_MONSTER);
	FakeCM_EntityShapeSolid (then.origin, false);
	shoot (80, 0, &moved);
	TEST_CHECK (!moved && fake_shapecall_count == 1 && same_vec (fake_shapecalls[0].origin, then.origin));
	TEST_CHECK (fake_shapecalls[0].start[0] == 80 && fake_shapecalls[0].end[0] == 80);

	// inside the box's bounds, outside the turned shape: rewound
	antilag_world (&then, &now);
	shoot (90, 0, &moved);
	TEST_CHECK (moved && fake_shapecall_count == 2 && same_vec (fake_shapecalls[1].origin, then.origin));
	TEST_CHECK (same_vec (edicts[TARGET].s.origin, now.origin));

	// angles that are not finite then: the record's box, by its bounds
	then.angles[0] = NAN;
	antilag_world (&then, &now);
	shoot (90, 0, &moved);
	TEST_CHECK (!moved && fake_shapecall_count == 0);
}

// ---- cost ----

// 1000 point and 1000 box traces along x at this y, past 64 boxed entities in two rows of 32 (at y 0 and 1000); the
// fake answers every shaped call, so the times are sv_world's share, not the collision's
static void time_traces (const char *what, float y)
{
	vec3_t			from = {0, 0, 0}, to = {2200, 0, 0}, mins = {-4, -4, -4}, maxs = {4, 4, 4};
	struct timespec	start, stop;
	int				i;

	from[1] = to[1] = y;
	timespec_get (&start, TIME_UTC);
	for (i = 0 ; i < 1000 ; i++)
	{
		fake_shapecall_count = 0;
		SV_Trace (from, NULL, NULL, to, NULL, MASK_SHOT);
		fake_shapecall_count = 0;
		SV_Trace (from, mins, maxs, to, NULL, MASK_SHOT);
	}
	timespec_get (&stop, TIME_UTC);
	printf ("  %s: %.3f ms for 1000 point and 1000 box traces\n", what,
		(stop.tv_sec - start.tv_sec) * 1e3 + (stop.tv_nsec - start.tv_nsec) / 1e6);
}

static void test_timing (void)
{
	cmentshape_t	box = shape_box (12);
	int				i;

	world ();
	for (i = 0 ; i < 64 ; i++)
		standing (10 + i, 100 + 64 * (i % 32), i < 32 ? 0 : 1000, 0);
	time_traces ("no shapes, 32 in the way", 0);
	for (i = 0 ; i < 64 ; i++)
	{
		fake_boundscall_count = 0;		// the fake keeps a few
		give (&edicts[10 + i], &box, 0, 30, 20);
	}
	time_traces ("all shaped, 32 in the way", 0);
	time_traces ("all shaped, none in the way", 500);
	TEST_CHECK (true);
}

TEST_LIST =
{
	{ "record_outside", test_record_outside },
	{ "store_set_and_clear", test_store_set_and_clear },
	{ "store_drop", test_store_drop },
	{ "shape_applies", test_shape_applies },
	{ "link_without_shapes", test_link_without_shapes },
	{ "link_with_shape", test_link_with_shape },
	{ "clip_without_shapes", test_clip_without_shapes },
	{ "clip_with_shapes", test_clip_with_shapes },
	{ "point_contents", test_point_contents },
	{ "touch_hull", test_touch_hull },
	{ "touching_boxes", test_touching_boxes },
	{ "touching_shapes", test_touching_shapes },
	{ "sweep", test_sweep },
	{ "capsule_mover", test_capsule_mover },
	{ "antilag_without_shapes", test_antilag_without_shapes },
	{ "antilag_with_shapes", test_antilag_with_shapes },
	{ "antilag_start_inside", test_antilag_start_inside },
	{ "timing", test_timing },
	{ NULL, NULL }
};
