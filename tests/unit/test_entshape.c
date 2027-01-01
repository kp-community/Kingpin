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
// unit tests of the shape calls of KP_DRAFT_ENTITY_1 (server/sv_entshape.c, game/kp_entity.h), called directly
// (unit.sventity tests the table that holds them), and of KP_DRAFT_COLLISION_1's TraceEntity with shapes
// (server/sv_collision.c). The extension registry and its entity check are the server's own (server/sv_ext.c); the game
// library is a fake: ge points at a game of MAX_EDICTS edicts whose num_edicts each test sets. The world is a fake too:
// the store, the link, the touch test, the sweep, the touch hull and the collision code's two traces record what they
// are given and answer what the test set, so the tests check what the calls hand the world and what they make of the
// answers.
//
// Partitions (function, partition, case):
//
//   SV_ShapeSetBox,          entity 0, -1, num_edicts, MAX_EDICTS with num_edicts above it, an      entities
//   SV_ShapeSetBall,         entity not in use, no edicts, no game: BAD_ENTITY before BAD_VALUE;
//   SV_ShapeSetCapsule,      nothing set
//   SV_ShapeClear
//   SV_ShapeSetBox           NULL mins or maxs; NaN, +inf, -inf; past the bound: BAD_VALUE         box_values
//                            rounding: 0.06, 0.07, -0.07, 0.0625, -0.0625, 4095.97 kept, 4096.01   rounding
//                            thickness: equal, 0.06 above, 0.125 above (kept)                      thickness
//   SV_ShapeSetBall          NULL centre; NaN and +inf radius; a radius rounding to 0 or below;    ball
//                            a cube past the bound; the cube from the rounded centre and radius
//   SV_ShapeSetCapsule       NULL a or b; NaN, +inf in an end or the radius; a length past 4096;   capsule_values
//                            a radius rounding to 0 or below; an end plus or minus the radius
//                            past 4096 (each axis, each end): BAD_VALUE, nothing stored
//                            all seven numbers rounded to 1/8; the ends kept; the bounds from      capsule
//                            the rounded ends and radius
//                            ends equal once rounded: the ball about a, a and b zero, the same     capsule_ball
//                            record from ShapeSetBall
//   SV_ShapeSetBox,          linked: the world's store then one link; not linked: no link          relink
//   SV_ShapeSetBall,
//   SV_ShapeSetCapsule,
//   SV_ShapeClear
//   SV_ShapeTouching         either entity bad, other the same: BAD_ENTITY; NULL out: BAD_VALUE;   touching
//                            entity SOLID_BSP: BAD_SOLID; *touching 0 on each; the world's answer
//   SV_ShapeSweep            BAD_ENTITY, BAD_VALUE (NULL end or out, end not finite), BAD_SOLID:    sweep_refused
//                            out clear, endpos end or zeros
//                            the world's sweep from end and the mask; the hit entity's number, 0    sweep
//                            the world; -1 a miss; allsolid at the origin; out holding end          sweep_through
//   SV_CollisionResult       allsolid; a miss; a hit (normal, contents, surface cut to 15)         result
//   TraceEntity              an entity without a shape: the base's call and answer, before and     trace_unshaped
//                            after the library looked KP_DRAFT_ENTITY_1 up; a shaped entity:
//                            CM_EntityShapeTrace with the box upright, at its origin and angles    trace_shaped
//                            a SOLID_BSP entity turned; no model, SOLID_NOT, not linked: skipped   trace_skipped
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../server/sv_entity.h"

#define TEST_EDICTS		8		// the fake game's num_edicts in most tests
#define TEST_UNUSED		5		// an entity below it that is not in use
#define TEST_BSP		6		// a SOLID_BSP entity
#define TEST_HEADNODE	42		// what SV_TouchHullForEntity answers

game_export_t			*ge;
static game_export_t	test_ge;
static edict_t			*test_edicts;		// MAX_EDICTS of them
static qboolean			test_running;		// what SV_GameLoaded answers while ge is set
static link_t			test_link;			// what a linked entity's area.prev points at

static kp_get_extension_t		lookup;				// the server's GetExtension, as the library got it
static const kp_collision_draft1_t	*collision_table;	// looked up by the first load
// a table with no calls, registered under KP_DRAFT_ENTITY_1 so that the library can look the name up
static const kp_entity_draft1_t		entity_table = { 0 };

// what the world was given and answers
static int				set_calls, set_number, link_calls;
static cmentshape_t		set_shape, test_store[MAX_EDICTS];
static const edict_t	*link_ent, *touch_ent, *touch_other, *sweep_ent;
static qboolean			touch_answer;
static vec3_t			sweep_end;
static int				sweep_mask, sweep_calls;
static trace_t			sweep_answer;

// the collision code's two traces: the last call's arguments, and the answer
static int				box_calls, shape_calls, box_headnode, trace_mask;
static vec3_t			trace_start, trace_end, box_mins, box_maxs, trace_origin, trace_angles;
static cmobox_t			shape_box;
static cmshape_t		shape_mover;
static cmentshape_t		shape_entity;
static trace_t			trace_answer;
static csurface_t		test_surface;		// a name of 16 characters, with no NUL in the record (test_result)

qboolean SV_GameLoaded (void)
{
	return ge && test_running;
}

static void KP_EXT_CALL SetGameExtensions (kp_get_extension_t GetExtension)
{
	lookup = GetExtension;
}

// the server's GetExtension, as a library calls it
static const void *Lookup (const char *name)
{
	return lookup (name);
}

// a fresh load of the library, which has looked nothing up yet; the first call also registers the two extensions
// and looks the collision table up in a load of its own
static void Load (void)
{
	fake_game_extension_entry = SetGameExtensions;
	if (!collision_table)
	{
		SV_RegisterExtension (KP_ENTITY_DRAFT1, &entity_table);
		SV_CollisionRegister ();
		SV_GameExtensionsInit ();
		collision_table = Lookup (KP_COLLISION_DRAFT1);
	}
	SV_GameExtensionsInit ();
}

void SV_SetEntityShape (int number, const cmentshape_t *shape)
{
	set_calls++;
	set_number = number;
	set_shape = *shape;
	test_store[number] = *shape;
}

void SV_LinkEdict (edict_t *ent)
{
	TEST_CHECK_ (set_calls > 0, "linked after the store");
	link_calls++;
	link_ent = ent;
}

qboolean SV_EntitiesTouch (edict_t *ent, edict_t *other)
{
	touch_ent = ent;
	touch_other = other;
	return touch_answer;
}

trace_t SV_SweepEntity (edict_t *ent, const vec3_t end, int contentmask)
{
	sweep_calls++;
	sweep_ent = ent;
	VectorCopy (end, sweep_end);
	sweep_mask = contentmask;
	return sweep_answer;
}

const cmentshape_t *SV_EntityShape (const edict_t *ent)
{
	const cmentshape_t	*s = &test_store[ent - test_edicts];

	return s->kind != CM_ENTSHAPE_NONE && (ent->solid == SOLID_BBOX || ent->solid == SOLID_TRIGGER) ? s : NULL;
}

qboolean SV_TouchHullForEntity (edict_t *ent, int *headnode)
{
	*headnode = TEST_HEADNODE;
	return ent - test_edicts != TEST_BSP || ent->s.modelindex;	// a SOLID_BSP entity with no model has none
}

trace_t CM_TransformedBoxTrace (vec3_t start, vec3_t end, vec3_t mins, vec3_t maxs, int headnode, int brushmask,
	vec3_t origin, vec3_t angles)
{
	box_calls++;
	VectorCopy (start, trace_start);
	VectorCopy (end, trace_end);
	VectorCopy (mins, box_mins);
	VectorCopy (maxs, box_maxs);
	VectorCopy (origin, trace_origin);
	VectorCopy (angles, trace_angles);
	box_headnode = headnode;
	trace_mask = brushmask;
	return trace_answer;
}

trace_t CM_EntityShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, const cmentshape_t *entity,
	const vec3_t origin, const vec3_t angles, int brushmask)
{
	shape_calls++;
	VectorCopy (start, trace_start);
	VectorCopy (end, trace_end);
	shape_mover = *shape;
	if (shape->box)
		shape_box = *shape->box;
	shape_entity = *entity;
	VectorCopy (origin, trace_origin);
	VectorCopy (angles, trace_angles);
	trace_mask = brushmask;
	return trace_answer;
}

// cmobox.c's: identity axes and the box
void CMO_Upright (cmobox_t *box, const vec3_t mins, const vec3_t maxs)
{
	int		j;

	for (j = 0; j < 3; j++)
	{
		VectorClear (box->axis[j]);
		box->axis[j][j] = 1;
	}
	VectorCopy (mins, box->mins);
	VectorCopy (maxs, box->maxs);
}

// a running game of num_edicts edicts, each in use, linked and SOLID_BBOX at (100 * e, 0, 0) but TEST_UNUSED (free)
// and TEST_BSP (SOLID_BSP, with a model); no shape, nothing recorded, nothing looked up
static void Start (int num_edicts)
{
	int		e;

	if (!test_edicts)
		test_edicts = calloc (MAX_EDICTS, sizeof(edict_t));
	TEST_ASSERT (test_edicts != NULL);
	memset (test_edicts, 0, MAX_EDICTS * sizeof(edict_t));
	for (e = 0; e < MAX_EDICTS; e++)
	{
		test_edicts[e].inuse = e != TEST_UNUSED;
		test_edicts[e].solid = e == TEST_BSP ? SOLID_BSP : SOLID_BBOX;
		test_edicts[e].area.prev = e == TEST_UNUSED ? NULL : &test_link;
		test_edicts[e].s.origin[0] = 100.0f * e;
		VectorSet (test_edicts[e].mins, -16, -16, -24);
		VectorSet (test_edicts[e].maxs, 16, 16, 32);
	}
	test_edicts[TEST_BSP].s.modelindex = 1;
	memset (&test_ge, 0, sizeof(test_ge));
	test_ge.edicts = test_edicts;
	test_ge.edict_size = (int)sizeof(edict_t);
	test_ge.num_edicts = num_edicts;
	test_ge.max_edicts = MAX_EDICTS;
	ge = &test_ge;
	test_running = true;
	memset (test_store, 0, sizeof(test_store));
	set_calls = link_calls = sweep_calls = box_calls = shape_calls = 0;
	set_number = -1;
	link_ent = touch_ent = touch_other = sweep_ent = NULL;
	touch_answer = false;
	memset (&sweep_answer, 0, sizeof(sweep_answer));
	memset (&trace_answer, 0, sizeof(trace_answer));
	Load ();
}

static const kp_collision_draft1_t *Collision (void)
{
	return collision_table;
}

// a and b hold the same three values
static qboolean Same (const float *a, const float *b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

// a and b are the same result, member by member
static qboolean SameResult (const kp_trace_draft1_t *a, const kp_trace_draft1_t *b)
{
	return a->allsolid == b->allsolid && a->startsolid == b->startsolid && a->fraction == b->fraction
		&& Same (a->endpos, b->endpos) && Same (a->plane_normal, b->plane_normal) && a->contents == b->contents
		&& a->entity == b->entity && !memcmp (a->surface_name, b->surface_name, sizeof(a->surface_name))
		&& a->surface_flags == b->surface_flags && a->surface_value == b->surface_value;
}

// a clear trace that ended at end (NULL: zeros)
static qboolean IsClear (const kp_trace_draft1_t *r, const float *end)
{
	kp_trace_draft1_t	clear;

	memset (&clear, 0, sizeof(clear));
	clear.fraction = 1;
	if (end)
		VectorCopy (end, clear.endpos);
	clear.entity = -1;
	return SameResult (r, &clear);
}

// SV_ShapeSetBox of entity 2 with box (mins, then maxs): its status
static int SetBox2 (const float box[6])
{
	set_calls = 0;
	return SV_ShapeSetBox (2, box, box + 3);
}

// one box was kept for entity 2, box (mins, then maxs)
static void CheckKept (const float box[6])
{
	TEST_CHECK_ (set_calls == 1 && set_number == 2 && set_shape.kind == CM_ENTSHAPE_BOX, "one box kept for 2");
	TEST_CHECK_ (Same (set_shape.mins, box) && Same (set_shape.maxs, box + 3), "kept %g %g %g, %g %g %g",
		set_shape.mins[0], set_shape.mins[1], set_shape.mins[2], set_shape.maxs[0], set_shape.maxs[1], set_shape.maxs[2]);
}

#define BOX(...)	((const float[6]) { __VA_ARGS__ })	// mins, then maxs

// the entity is checked first: a number outside the library's entities, one not in use, or no game is BAD_ENTITY, even
// with values that are bad too; nothing is stored and nothing linked
static void test_entities (void)
{
	static const int	bad[] = { 0, -1, TEST_EDICTS, TEST_UNUSED, MAX_EDICTS, MAX_EDICTS + 1 };
	const float			shape_mins[3] = { -1, -1, -1 }, shape_maxs[3] = { 1, 1, 1 };
	size_t				i;

	Start (TEST_EDICTS);
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		test_ge.num_edicts = bad[i] >= MAX_EDICTS ? MAX_EDICTS + 2 : TEST_EDICTS;
		TEST_CHECK_ (SV_ShapeSetBox (bad[i], shape_mins, shape_maxs) == KP_ENTITY_BAD_ENTITY, "SetBox %d", bad[i]);
		TEST_CHECK_ (SV_ShapeSetBox (bad[i], NULL, NULL) == KP_ENTITY_BAD_ENTITY, "SetBox %d, NULL", bad[i]);
		TEST_CHECK_ (SV_ShapeSetBall (bad[i], shape_mins, 4) == KP_ENTITY_BAD_ENTITY, "SetBall %d", bad[i]);
		TEST_CHECK_ (SV_ShapeSetBall (bad[i], shape_mins, NAN) == KP_ENTITY_BAD_ENTITY, "SetBall %d, NaN", bad[i]);
		TEST_CHECK_ (SV_ShapeSetCapsule (bad[i], shape_mins, shape_maxs, 4) == KP_ENTITY_BAD_ENTITY, "SetCapsule %d", bad[i]);
		TEST_CHECK_ (SV_ShapeSetCapsule (bad[i], NULL, NULL, NAN) == KP_ENTITY_BAD_ENTITY, "SetCapsule %d, NULL", bad[i]);
		TEST_CHECK_ (SV_ShapeClear (bad[i]) == KP_ENTITY_BAD_ENTITY, "Clear %d", bad[i]);
	}
	test_ge.num_edicts = TEST_EDICTS;
	test_ge.edicts = NULL;
	TEST_CHECK (SV_ShapeSetBox (2, shape_mins, shape_maxs) == KP_ENTITY_BAD_ENTITY);
	test_ge.edicts = test_edicts;
	test_running = false;		// no game running, as during a cinematic
	TEST_CHECK (SV_ShapeClear (2) == KP_ENTITY_BAD_ENTITY);
	ge = NULL;
	TEST_CHECK (SV_ShapeSetBall (2, shape_mins, 4) == KP_ENTITY_BAD_ENTITY);
	TEST_CHECK (SV_ShapeSetCapsule (2, shape_mins, shape_maxs, 4) == KP_ENTITY_BAD_ENTITY);
	TEST_CHECK (set_calls == 0 && link_calls == 0);
	ge = &test_ge;
	test_running = true;
	TEST_CHECK (SV_ShapeSetBox (TEST_EDICTS - 1, shape_mins, shape_maxs) == KP_ENTITY_OK);		// the last one
	TEST_CHECK (SV_ShapeSetBox (TEST_BSP, shape_mins, shape_maxs) == KP_ENTITY_OK);			// held for SOLID_BSP too
}

// a box's values: NULL, not finite or past the bound is BAD_VALUE, and nothing is stored
static void test_box_values (void)
{
	const float	shape_mins[3] = { -1, -1, -1 }, shape_maxs[3] = { 1, 1, 1 };

	Start (TEST_EDICTS);
	TEST_CHECK (SV_ShapeSetBox (2, NULL, shape_maxs) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetBox (2, shape_mins, NULL) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SetBox2 (BOX (NAN, 0, 0, 1, 1, 1)) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SetBox2 (BOX (0, 0, 0, 1, 1, NAN)) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SetBox2 (BOX (-INFINITY, 0, 0, 1, 1, 1)) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SetBox2 (BOX (0, 0, 0, 1, INFINITY, 1)) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SetBox2 (BOX (0, -4096.01f, 0, 1, 1, 1)) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SetBox2 (BOX (0, 0, 0, 1, 1, 1e30f)) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (set_calls == 0 && link_calls == 0);
	TEST_CHECK (SetBox2 (BOX (-4096, -4096, -4096, 4096, 4096, 4096)) == KP_ENTITY_OK);
	CheckKept (BOX (-4096, -4096, -4096, 4096, 4096, 4096));
}

// each length is rounded to the nearest 1/8, halves away from zero, after the bound check
static void test_rounding (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (SetBox2 (BOX (0.06f, 0.07f, -0.07f, 1, 1, 1)) == KP_ENTITY_OK);
	CheckKept (BOX (0, 0.125f, -0.125f, 1, 1, 1));
	TEST_CHECK (SetBox2 (BOX (0.0625f, -0.0625f, -3.9375f, 1, 1, 1)) == KP_ENTITY_OK);
	CheckKept (BOX (0.125f, -0.125f, -4, 1, 1, 1));
	TEST_CHECK (SetBox2 (BOX (-4095.97f, 0, 0, 4095.97f, 1, 1)) == KP_ENTITY_OK);	// kept: rounds to the bound
	CheckKept (BOX (-4096, 0, 0, 4096, 1, 1));
	TEST_CHECK (SetBox2 (BOX (0, 0, 0, 4096.01f, 1, 1)) == KP_ENTITY_BAD_VALUE);	// refused before rounding
	TEST_CHECK (set_calls == 0);
}

// each max must lie above its min by 1/8 or more after rounding
static void test_thickness (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (SetBox2 (BOX (0, 0, 0, 1, 0, 1)) == KP_ENTITY_BAD_VALUE);			// equal
	TEST_CHECK (SetBox2 (BOX (0, 0, 0, 1, 1, 0.06f)) == KP_ENTITY_BAD_VALUE);		// 0.06 above: rounds to equal
	TEST_CHECK (SetBox2 (BOX (2, 0, 0, 1, 1, 1)) == KP_ENTITY_BAD_VALUE);			// below
	TEST_CHECK (SetBox2 (BOX (0, 0, 0.94f, 1, 1, 1)) == KP_ENTITY_BAD_VALUE);		// 0.94 rounds to 1, equal
	TEST_CHECK (set_calls == 0);
	TEST_CHECK (SetBox2 (BOX (0, 0, 0, 0.125f, 1, 1)) == KP_ENTITY_OK);			// 0.125 above: kept
	CheckKept (BOX (0, 0, 0, 0.125f, 1, 1));
}

// a ball: its centre and radius checked and rounded as lengths, the radius 1/8 or more, its cube within the bound;
// kept as the cube
static void test_ball (void)
{
	const float	c[3] = { 8.06f, -0.07f, 4000 }, edge[3] = { 0, 4000, 0 }, nan_c[3] = { 0, NAN, 0 };

	Start (TEST_EDICTS);
	TEST_CHECK (SV_ShapeSetBall (2, NULL, 4) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetBall (2, nan_c, 4) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetBall (2, c, NAN) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetBall (2, c, INFINITY) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetBall (2, c, 0.06f) == KP_ENTITY_BAD_VALUE);		// rounds to 0
	TEST_CHECK (SV_ShapeSetBall (2, c, -4) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetBall (2, edge, 96.125f) == KP_ENTITY_BAD_VALUE);	// the cube reaches 4096.125
	TEST_CHECK (SV_ShapeSetBall (2, c, 4097) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (set_calls == 0 && link_calls == 0);
	TEST_CHECK (SV_ShapeSetBall (2, edge, 96.06f) == KP_ENTITY_OK);			// rounds to 96: the cube reaches 4096
	TEST_CHECK (set_shape.kind == CM_ENTSHAPE_BALL && set_shape.maxs[1] == 4096 && set_shape.mins[1] == 3904);
	TEST_CHECK (SV_ShapeSetBall (2, c, 0.0625f) == KP_ENTITY_OK);				// rounds to 0.125
	TEST_CHECK (set_shape.kind == CM_ENTSHAPE_BALL && set_number == 2);
	TEST_CHECK (set_shape.mins[0] == 7.875f && set_shape.maxs[0] == 8.125f);	// centre 8.06 -> 8
	TEST_CHECK (set_shape.mins[1] == -0.25f && set_shape.maxs[1] == 0);		// centre -0.07 -> -0.125
	TEST_CHECK (set_shape.mins[2] == 3999.875f && set_shape.maxs[2] == 4000.125f);
}

// refused capsules: a NULL end; a number that is not finite or lies past 4096; a radius that rounds below 1/8; an
// end that the radius takes past 4096. Each is BAD_VALUE and nothing is stored
static void test_capsule_values (void)
{
	const float	a[3] = { 0, 0, 0 }, b[3] = { 8, 0, 0 }, nan_end[3] = { 0, NAN, 0 }, inf_end[3] = { 0, 0, INFINITY };
	const float	far_end[3] = { 4096.01f, 0, 0 };
	float		edge[3];
	int			i;

	Start (TEST_EDICTS);
	TEST_CHECK (SV_ShapeSetCapsule (2, NULL, b, 4) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetCapsule (2, a, NULL, 4) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetCapsule (2, nan_end, b, 4) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetCapsule (2, a, inf_end, 4) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetCapsule (2, a, far_end, 4) == KP_ENTITY_BAD_VALUE);		// past 4096 before the radius
	TEST_CHECK (SV_ShapeSetCapsule (2, a, b, NAN) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetCapsule (2, a, b, INFINITY) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetCapsule (2, a, b, 0.06f) == KP_ENTITY_BAD_VALUE);		// rounds to 0
	TEST_CHECK (SV_ShapeSetCapsule (2, a, b, -4) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSetCapsule (2, a, b, 4097) == KP_ENTITY_BAD_VALUE);
	for (i = 0; i < 3; i++)
	{
		VectorClear (edge);
		edge[i] = 4000;
		TEST_CHECK_ (SV_ShapeSetCapsule (2, edge, b, 96.125f) == KP_ENTITY_BAD_VALUE, "a high end, axis %d", i);
		TEST_CHECK_ (SV_ShapeSetCapsule (2, b, edge, 96.125f) == KP_ENTITY_BAD_VALUE, "b high end, axis %d", i);
		edge[i] = -4000;
		TEST_CHECK_ (SV_ShapeSetCapsule (2, edge, b, 96.125f) == KP_ENTITY_BAD_VALUE, "a low end, axis %d", i);
		TEST_CHECK_ (SV_ShapeSetCapsule (2, b, edge, 96.125f) == KP_ENTITY_BAD_VALUE, "b low end, axis %d", i);
	}
	TEST_CHECK (set_calls == 0 && link_calls == 0);
	edge[0] = 4000;
	edge[1] = edge[2] = 0;
	TEST_CHECK (SV_ShapeSetCapsule (2, edge, b, 96) == KP_ENTITY_OK);				// plus the radius: 4096
	TEST_CHECK (set_shape.maxs[0] == 4096);
}

// a capsule: the seven numbers rounded as lengths, the ends kept, the bounds the lower and higher end minus and plus
// the radius
static void test_capsule (void)
{
	const float	a[3] = { 8.06f, -0.07f, 4 }, b[3] = { -2.0625f, 3.9f, 4 };

	Start (TEST_EDICTS);
	TEST_CHECK (SV_ShapeSetCapsule (2, a, b, 1.0625f) == KP_ENTITY_OK);			// a rounds to 8, -0.125, 4; r to 1.125
	TEST_CHECK (set_calls == 1 && set_number == 2 && set_shape.kind == CM_ENTSHAPE_CAPSULE);
	TEST_CHECK (set_shape.a[0] == 8 && set_shape.a[1] == -0.125f && set_shape.a[2] == 4);
	TEST_CHECK (set_shape.b[0] == -2.125f && set_shape.b[1] == 3.875f && set_shape.b[2] == 4);	// -2.0625 away from 0
	TEST_CHECK (set_shape.mins[0] == -3.25f && set_shape.maxs[0] == 9.125f);
	TEST_CHECK (set_shape.mins[1] == -1.25f && set_shape.maxs[1] == 5);
	TEST_CHECK (set_shape.mins[2] == 2.875f && set_shape.maxs[2] == 5.125f);
	TEST_CHECK (link_calls == 1 && link_ent == &test_edicts[2]);
	TEST_CHECK (SV_ShapeSetCapsule (2, b, a, 1.0625f) == KP_ENTITY_OK);			// the ends the other way round
	TEST_CHECK (set_shape.a[0] == -2.125f && set_shape.b[0] == 8 && set_shape.mins[0] == -3.25f);
}

// ends equal once rounded make the ball about a, with a and b zero; ShapeSetBall stores the same record
static void test_capsule_ball (void)
{
	const float	a[3] = { 8.06f, -0.07f, 4 }, near_a[3] = { 8.04f, -0.07f, 4.05f }, far_a[3] = { 8.07f, -0.07f, 4 };
	const float	c[3] = { 1, 2, 3 }, ball_mins[3] = { -3, -2, -1 }, ball_maxs[3] = { 5, 6, 7 };
	cmentshape_t	from_ball;

	Start (TEST_EDICTS);
	TEST_CHECK (SV_ShapeSetCapsule (2, a, near_a, 0.0625f) == KP_ENTITY_OK);	// the ends round to one point
	TEST_CHECK (set_shape.kind == CM_ENTSHAPE_BALL);
	TEST_CHECK (set_shape.a[0] == 0 && set_shape.a[1] == 0 && set_shape.a[2] == 0);
	TEST_CHECK (set_shape.b[0] == 0 && set_shape.b[1] == 0 && set_shape.b[2] == 0);
	TEST_CHECK (set_shape.mins[0] == 7.875f && set_shape.maxs[0] == 8.125f);
	TEST_CHECK (SV_ShapeSetCapsule (2, a, far_a, 0.0625f) == KP_ENTITY_OK);	// 8.07 rounds to 8.125: a capsule
	TEST_CHECK (set_shape.kind == CM_ENTSHAPE_CAPSULE);
	TEST_CHECK (SV_ShapeSetBall (2, c, 4) == KP_ENTITY_OK);
	from_ball = set_shape;
	TEST_CHECK (SV_ShapeSetCapsule (2, c, c, 4) == KP_ENTITY_OK);
	TEST_CHECK (CM_EntityShapesEqual (&from_ball, &set_shape));
	TEST_CHECK (from_ball.kind == CM_ENTSHAPE_BALL && Same (from_ball.a, vec3_origin) && Same (from_ball.b, vec3_origin));
	TEST_CHECK (Same (from_ball.mins, ball_mins) && Same (from_ball.maxs, ball_maxs));
}

// an accepted shape is stored, then a linked entity is linked again (once); an entity that is not linked is not
static void test_relink (void)
{
	const float	shape_mins[3] = { -1, -1, -1 }, shape_maxs[3] = { 1, 1, 1 };

	Start (TEST_EDICTS);
	TEST_CHECK (SV_ShapeSetBox (2, shape_mins, shape_maxs) == KP_ENTITY_OK);
	TEST_CHECK (link_calls == 1 && link_ent == &test_edicts[2]);
	TEST_CHECK (SV_ShapeSetBall (3, shape_mins, 2) == KP_ENTITY_OK);
	TEST_CHECK (link_calls == 2 && link_ent == &test_edicts[3]);
	TEST_CHECK (SV_ShapeSetCapsule (3, shape_mins, shape_maxs, 2) == KP_ENTITY_OK);
	TEST_CHECK (link_calls == 3 && link_ent == &test_edicts[3]);
	TEST_CHECK (SV_ShapeClear (2) == KP_ENTITY_OK);
	TEST_CHECK (link_calls == 4 && set_number == 2 && set_shape.kind == CM_ENTSHAPE_NONE);
	test_edicts[4].area.prev = NULL;
	TEST_CHECK (SV_ShapeSetBox (4, shape_mins, shape_maxs) == KP_ENTITY_OK);
	TEST_CHECK (SV_ShapeSetBall (4, shape_mins, 2) == KP_ENTITY_OK);
	TEST_CHECK (SV_ShapeSetCapsule (4, shape_mins, shape_maxs, 2) == KP_ENTITY_OK);
	TEST_CHECK (SV_ShapeClear (4) == KP_ENTITY_OK);
	TEST_CHECK (link_calls == 4 && set_calls == 8 && set_number == 4);
}

// Touching: the entities, the pointer, the solid in that order, *touching 0 on each refusal; then the world's answer
// for the two entities
static void test_touching (void)
{
	int32_t	touching;

	Start (TEST_EDICTS);
	touching = 7;
	TEST_CHECK (SV_ShapeTouching (0, 2, &touching) == KP_ENTITY_BAD_ENTITY && touching == 0);
	touching = 7;
	TEST_CHECK (SV_ShapeTouching (2, TEST_UNUSED, &touching) == KP_ENTITY_BAD_ENTITY && touching == 0);
	touching = 7;
	TEST_CHECK (SV_ShapeTouching (2, TEST_EDICTS, &touching) == KP_ENTITY_BAD_ENTITY && touching == 0);
	touching = 7;
	TEST_CHECK (SV_ShapeTouching (2, 2, &touching) == KP_ENTITY_BAD_ENTITY && touching == 0);
	TEST_CHECK (SV_ShapeTouching (2, 2, NULL) == KP_ENTITY_BAD_ENTITY);
	TEST_CHECK (SV_ShapeTouching (2, 3, NULL) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeTouching (TEST_BSP, 3, NULL) == KP_ENTITY_BAD_VALUE);
	touching = 7;
	TEST_CHECK (SV_ShapeTouching (TEST_BSP, 3, &touching) == KP_ENTITY_BAD_SOLID && touching == 0);
	TEST_CHECK (touch_ent == NULL);
	touch_answer = true;
	// a SOLID_BSP other is allowed
	TEST_CHECK (SV_ShapeTouching (3, TEST_BSP, &touching) == KP_ENTITY_OK && touching == 1);
	TEST_CHECK (touch_ent == &test_edicts[3] && touch_other == &test_edicts[TEST_BSP]);
	touch_answer = false;
	touching = 7;
	TEST_CHECK (SV_ShapeTouching (2, 4, &touching) == KP_ENTITY_OK && touching == 0);
	TEST_CHECK (touch_ent == &test_edicts[2] && touch_other == &test_edicts[4]);
}

// Sweep's refusals, in order: out (when not NULL) is a clear trace that ended at end, or at zeros for an end that is
// NULL or not finite; the world is not asked
static void test_sweep_refused (void)
{
	const float			end[3] = { 1, 2, 3 }, nan_end[3] = { 1, NAN, 3 };
	kp_trace_draft1_t	r;

	Start (TEST_EDICTS);
	memset (&r, 0x55, sizeof(r));
	TEST_CHECK (SV_ShapeSweep (TEST_UNUSED, end, MASK_ALL, &r) == KP_ENTITY_BAD_ENTITY && IsClear (&r, end));
	TEST_CHECK (SV_ShapeSweep (0, NULL, MASK_ALL, NULL) == KP_ENTITY_BAD_ENTITY);
	memset (&r, 0x55, sizeof(r));
	TEST_CHECK (SV_ShapeSweep (2, NULL, MASK_ALL, &r) == KP_ENTITY_BAD_VALUE && IsClear (&r, NULL));
	memset (&r, 0x55, sizeof(r));
	TEST_CHECK (SV_ShapeSweep (2, nan_end, MASK_ALL, &r) == KP_ENTITY_BAD_VALUE && IsClear (&r, NULL));
	TEST_CHECK (SV_ShapeSweep (2, end, MASK_ALL, NULL) == KP_ENTITY_BAD_VALUE);
	TEST_CHECK (SV_ShapeSweep (TEST_BSP, end, MASK_ALL, NULL) == KP_ENTITY_BAD_VALUE);
	memset (&r, 0x55, sizeof(r));
	TEST_CHECK (SV_ShapeSweep (TEST_BSP, end, MASK_ALL, &r) == KP_ENTITY_BAD_SOLID && IsClear (&r, end));
	TEST_CHECK (sweep_calls == 0);
}

// Sweep hands the world the entity, end and mask, and gives its answer as TraceEntity's result: the number of what
// stopped it, 0 for the world
static void test_sweep (void)
{
	const float			end[3] = { 1, 2, 3 };
	kp_trace_draft1_t	r;

	Start (TEST_EDICTS);
	sweep_answer.fraction = 0.25f;
	VectorSet (sweep_answer.endpos, 50, 0, 0);
	VectorSet (sweep_answer.plane.normal, -1, 0, 0);
	sweep_answer.contents = CONTENTS_MONSTER;
	sweep_answer.ent = &test_edicts[3];
	TEST_CHECK (SV_ShapeSweep (2, end, MASK_SHOT, &r) == KP_ENTITY_OK);
	TEST_CHECK (sweep_calls == 1 && sweep_ent == &test_edicts[2] && sweep_mask == MASK_SHOT);
	TEST_CHECK (Same (sweep_end, end));
	TEST_CHECK (r.fraction == 0.25f && r.endpos[0] == 50 && r.plane_normal[0] == -1 && r.entity == 3);
	TEST_CHECK (r.contents == CONTENTS_MONSTER && !r.surface_name[0] && !r.allsolid && !r.startsolid);

	sweep_answer.ent = test_edicts;			// the world stopped it
	TEST_CHECK (SV_ShapeSweep (2, end, MASK_ALL, &r) == KP_ENTITY_OK && r.entity == 0);
}

// a sweep that nothing stopped names no entity; one inside throughout stops at the origin; out may hold end
static void test_sweep_through (void)
{
	const float			end[3] = { 1, 2, 3 };
	kp_trace_draft1_t	r;

	Start (TEST_EDICTS);
	memset (&sweep_answer, 0, sizeof(sweep_answer));	// nothing stopped it
	sweep_answer.fraction = 1;
	VectorCopy (end, sweep_answer.endpos);
	sweep_answer.ent = test_edicts;
	TEST_CHECK (SV_ShapeSweep (2, end, MASK_ALL, &r) == KP_ENTITY_OK && IsClear (&r, end));

	sweep_answer.allsolid = sweep_answer.startsolid = true;		// inside throughout: stops at the origin
	sweep_answer.ent = &test_edicts[4];
	TEST_CHECK (SV_ShapeSweep (2, end, MASK_ALL, &r) == KP_ENTITY_OK);
	TEST_CHECK (r.allsolid == 1 && r.startsolid == 1 && r.fraction == 0 && r.entity == 4);
	TEST_CHECK (r.endpos[0] == 200 && r.endpos[1] == 0 && r.endpos[2] == 0);

	memset (&sweep_answer, 0, sizeof(sweep_answer));	// out holding end: end is read first
	sweep_answer.fraction = 1;
	VectorSet (r.endpos, 7, 8, 9);
	TEST_CHECK (SV_ShapeSweep (2, r.endpos, MASK_ALL, &r) == KP_ENTITY_OK);
	TEST_CHECK (sweep_end[0] == 7 && sweep_end[1] == 8 && sweep_end[2] == 9);
}

// the result of a trace: allsolid stops at the start with the entity named; a miss names none; a hit gives the plane,
// the contents and the surface, its name cut to 15 characters
static void test_result (void)
{
	const vec3_t		start = { 1, 2, 3 };
	kp_trace_draft1_t	r;
	trace_t				tr;

	memset (&tr, 0, sizeof(tr));
	tr.allsolid = tr.startsolid = true;
	tr.fraction = 0.5f;
	memset (&r, 0, sizeof(r));
	r.entity = -1;
	SV_CollisionResult (&r, &tr, start, 9);
	TEST_CHECK (r.allsolid == 1 && r.startsolid == 1 && r.fraction == 0 && r.entity == 9 && Same (r.endpos, start));

	memset (&tr, 0, sizeof(tr));
	tr.fraction = 1;
	VectorSet (tr.endpos, 4, 5, 6);
	memset (&r, 0, sizeof(r));
	r.entity = -1;
	SV_CollisionResult (&r, &tr, start, 9);
	TEST_CHECK (r.fraction == 1 && r.entity == -1 && r.endpos[2] == 6 && !r.contents);

	tr.startsolid = true;
	SV_CollisionResult (&r, &tr, start, 9);
	TEST_CHECK (r.startsolid == 1 && r.entity == 9 && !r.plane_normal[0]);

	memset (&tr, 0, sizeof(tr));
	memcpy (test_surface.name, "gen/wall/longerX", sizeof(test_surface.name));
	test_surface.flags = 7;
	test_surface.value = 9;
	tr.fraction = 0.75f;
	VectorSet (tr.plane.normal, 0, 0, 1);
	tr.contents = CONTENTS_SOLID;
	tr.surface = &test_surface;
	memset (&r, 0, sizeof(r));
	r.entity = -1;
	SV_CollisionResult (&r, &tr, start, 0);
	TEST_CHECK (r.fraction == 0.75f && r.plane_normal[2] == 1 && r.contents == CONTENTS_SOLID && r.entity == 0);
	TEST_CHECK (!strcmp (r.surface_name, "gen/wall/longer") && r.surface_flags == 7 && r.surface_value == 9);
}

// TraceEntity of a box through entity 3, which has no shape: the hull SV_TouchHullForEntity gives, upright, through
// CM_TransformedBoxTrace with the sweep as given, and the answer made into the result; r gets it
static void TraceUnshaped (kp_trace_draft1_t *r)
{
	const float	start[3] = { 10, 20, 30 }, end[3] = { 400, 20, 30 }, mins[3] = { -1, -2, -3 }, maxs[3] = { 4, 5, 6 };

	box_calls = shape_calls = 0;
	TEST_CHECK (Collision ()->TraceEntity (start, mins, maxs, end, 3, MASK_SHOT, r) == KP_COLLISION_TRACED);
	TEST_CHECK (box_calls == 1 && shape_calls == 0 && box_headnode == TEST_HEADNODE && trace_mask == MASK_SHOT);
	TEST_CHECK (Same (trace_start, start) && Same (trace_end, end));
	TEST_CHECK (Same (box_mins, mins) && Same (box_maxs, maxs));
	TEST_CHECK (Same (trace_origin, test_edicts[3].s.origin) && Same (trace_angles, vec3_origin));
}

// an entity without a shape answers as it did before the extension: the same call and the same result before and
// after the library looked KP_DRAFT_ENTITY_1 up, and while another entity has a shape
static void test_trace_unshaped (void)
{
	const float			shape_mins[3] = { -8, -8, -8 }, shape_maxs[3] = { 8, 8, 8 };
	kp_trace_draft1_t	before, after, expect;

	Start (TEST_EDICTS);
	test_edicts[3].s.angles[YAW] = 30;			// a box is never turned
	trace_answer.fraction = 0.5f;
	VectorSet (trace_answer.endpos, 205, 20, 30);
	VectorSet (trace_answer.plane.normal, -1, 0, 0);
	trace_answer.contents = CONTENTS_MONSTER;
	TraceUnshaped (&before);
	memset (&expect, 0, sizeof(expect));
	expect.fraction = 0.5f;
	VectorSet (expect.endpos, 205, 20, 30);
	VectorSet (expect.plane_normal, -1, 0, 0);
	expect.contents = CONTENTS_MONSTER;
	expect.entity = 3;
	TEST_CHECK (SameResult (&before, &expect));

	TEST_CHECK (!SV_ExtensionRequested (KP_ENTITY_DRAFT1));
	TEST_CHECK (Lookup (KP_ENTITY_DRAFT1) == &entity_table && SV_ExtensionRequested (KP_ENTITY_DRAFT1));
	TEST_CHECK (SV_ShapeSetBox (2, shape_mins, shape_maxs) == KP_ENTITY_OK);
	TraceUnshaped (&after);
	TEST_CHECK (SameResult (&before, &after));

	TEST_CHECK (SV_ShapeSetBox (3, shape_mins, shape_maxs) == KP_ENTITY_OK);	// a shape, cleared again
	TEST_CHECK (SV_ShapeClear (3) == KP_ENTITY_OK);
	TraceUnshaped (&after);
	TEST_CHECK (SameResult (&before, &after));

	test_edicts[3].solid = SOLID_TRIGGER;		// a trigger's hull is SV_TouchHullForEntity's too
	TraceUnshaped (&after);
	TEST_CHECK (SameResult (&before, &after));
}

// a shaped entity is swept as its shape, met by the box upright, at its origin and turned by its angles
static void test_trace_shaped (void)
{
	const float			start[3] = { 10, 20, 30 }, end[3] = { 400, 20, 30 }, mins[3] = { -1, -2, -3 };
	const float			maxs[3] = { 4, 5, 6 }, shape_mins[3] = { -32, -8, -8 }, shape_maxs[3] = { 32, 8, 8 };
	kp_trace_draft1_t	r;

	Start (TEST_EDICTS);
	VectorSet (test_edicts[3].s.angles, 10, 45, 30);
	TEST_CHECK (SV_ShapeSetBox (3, shape_mins, shape_maxs) == KP_ENTITY_OK);
	trace_answer.fraction = 0.25f;
	VectorSet (trace_answer.plane.normal, -0.5f, -0.5f, 0.7071f);
	trace_answer.contents = CONTENTS_MONSTER;
	TEST_CHECK (Collision ()->TraceEntity (start, mins, maxs, end, 3, MASK_ALL, &r) == KP_COLLISION_TRACED);
	TEST_CHECK (shape_calls == 1 && box_calls == 0 && trace_mask == MASK_ALL);
	TEST_CHECK (Same (trace_start, start) && Same (trace_end, end));
	TEST_CHECK (shape_mover.box && shape_mover.radius == 0);
	TEST_CHECK (Same (shape_box.mins, mins) && Same (shape_box.maxs, maxs));
	TEST_CHECK (shape_box.axis[0][0] == 1 && shape_box.axis[1][1] == 1 && shape_box.axis[2][2] == 1);
	TEST_CHECK (shape_box.axis[0][1] == 0 && shape_box.axis[1][2] == 0 && shape_box.axis[2][0] == 0);
	TEST_CHECK (shape_entity.kind == CM_ENTSHAPE_BOX && shape_entity.maxs[0] == 32);
	TEST_CHECK (Same (trace_origin, test_edicts[3].s.origin));
	TEST_CHECK (Same (trace_angles, test_edicts[3].s.angles));
	TEST_CHECK (r.fraction == 0.25f && r.entity == 3 && r.contents == CONTENTS_MONSTER && r.plane_normal[2] == 0.7071f);
}

// a SOLID_BSP entity keeps its tree, turned by its angles; a SOLID_BSP one with no model, a SOLID_NOT one and one that
// is not linked are skipped, a shape or not
static void test_trace_skipped (void)
{
	const float			start[3] = { 10, 20, 30 }, end[3] = { 400, 20, 30 };
	const float			shape_mins[3] = { -32, -8, -8 }, shape_maxs[3] = { 32, 8, 8 };
	kp_trace_draft1_t	r;

	Start (TEST_EDICTS);
	TEST_CHECK (SV_ShapeSetBox (3, shape_mins, shape_maxs) == KP_ENTITY_OK);
	VectorSet (test_edicts[TEST_BSP].s.angles, 0, 90, 0);
	TEST_CHECK (Collision ()->TraceEntity (start, NULL, NULL, end, TEST_BSP, MASK_ALL, &r) == KP_COLLISION_TRACED);
	TEST_CHECK (box_calls == 1 && Same (trace_angles, test_edicts[TEST_BSP].s.angles));

	test_edicts[TEST_BSP].s.modelindex = 0;
	TEST_CHECK (Collision ()->TraceEntity (start, NULL, NULL, end, TEST_BSP, MASK_ALL, &r) == KP_COLLISION_SKIPPED);
	test_edicts[3].solid = SOLID_NOT;
	TEST_CHECK (Collision ()->TraceEntity (start, NULL, NULL, end, 3, MASK_ALL, &r) == KP_COLLISION_SKIPPED);
	test_edicts[3].solid = SOLID_BBOX;
	test_edicts[3].area.prev = NULL;
	TEST_CHECK (Collision ()->TraceEntity (start, NULL, NULL, end, 3, MASK_ALL, &r) == KP_COLLISION_SKIPPED);
	TEST_CHECK (shape_calls == 0 && box_calls == 1 && IsClear (&r, end));
}

TEST_LIST =
{
	{ "entities", test_entities },
	{ "box_values", test_box_values },
	{ "rounding", test_rounding },
	{ "thickness", test_thickness },
	{ "ball", test_ball },
	{ "capsule_values", test_capsule_values },
	{ "capsule", test_capsule },
	{ "capsule_ball", test_capsule_ball },
	{ "relink", test_relink },
	{ "touching", test_touching },
	{ "sweep_refused", test_sweep_refused },
	{ "sweep", test_sweep },
	{ "sweep_through", test_sweep_through },
	{ "result", test_result },
	{ "trace_unshaped", test_trace_unshaped },
	{ "trace_shaped", test_trace_shaped },
	{ "trace_skipped", test_trace_skipped },
	{ NULL, NULL }
};
