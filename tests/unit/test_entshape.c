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
// unit tests of the game library's table of KP_DRAFT_ENTITY_SHAPE_1 (server/sv_entshape.c, game/kp_entity_shape.h)
// and of KP_DRAFT_COLLISION_1's TraceEntity with shapes (server/sv_collision.c). The game library is a fake: ge points
// at a game of MAX_EDICTS edicts whose num_edicts each test sets. The world is a fake too: the store, the link, the
// touch test, the sweep, the touch hull and the collision code's two traces record what they are given and answer
// what the test set, so the tests check what the table hands the world and what it makes of the answers.
//
// Partitions (function, partition, case):
//
//   SV_EntityShapeRegister   the name and the five functions                                      registered
//   SetBox, SetBall, Clear   entity 0, -1, num_edicts, MAX_EDICTS with num_edicts above it, an      entities
//                            entity not in use, no game: BAD_ENTITY before BAD_VALUE; nothing set
//   SetBox                   NULL mins or maxs; NaN, +inf, -inf; past the bound: BAD_VALUE         box_values
//                            rounding: 0.06, 0.07, -0.07, 0.0625, -0.0625, 4095.97 kept, 4096.01   rounding
//                            thickness: equal, 0.06 above, 0.125 above (kept)                      thickness
//   SetBall                  NULL centre; NaN and +inf radius; a radius rounding to 0 or below;    ball
//                            a cube past the bound; the cube from the rounded centre and radius
//   SetBox, SetBall, Clear   linked: the world's store then one link; not linked: no link          relink
//   Touching                 either entity bad, other the same: BAD_ENTITY; NULL out: BAD_VALUE;   touching
//                            entity SOLID_BSP: BAD_SOLID; *touching 0 on each; the world's answer
//   Sweep                    BAD_ENTITY, BAD_VALUE (NULL end or out, end not finite), BAD_SOLID:    sweep_refused
//                            out clear, endpos end or zeros
//                            the world's sweep from end and the mask; the hit entity's number, 0    sweep
//                            the world; -1 a miss; allsolid at the origin; out holding end          sweep_through
//   SV_CollisionResult       allsolid; a miss; a hit (normal, contents, surface cut to 15)         result
//   SV_EntityShapeUsed       false before a lookup of the name, true after                         used
//   TraceEntity              an entity without a shape: the base's call and answer, before and     trace_unshaped
//                            after the lookup; a shaped entity: CM_EntityShapeTrace with the box
//                            upright, at its origin and angles                                     trace_shaped
//                            a SOLID_BSP entity turned; no model, SOLID_NOT, not linked: skipped   trace_skipped
#include "acutest.h"
#include "fakes.h"
// the second unit under test, with server.h (which has no include guard) and kp_collision.h
#include "../../server/sv_collision.c"	// NOLINT(bugprone-suspicious-include)
#include "../../game/kp_entity_shape.h"

#define TEST_EDICTS		8		// the fake game's num_edicts in most tests
#define TEST_UNUSED		5		// an entity below it that is not in use
#define TEST_BSP		6		// a SOLID_BSP entity
#define TEST_HEADNODE	42		// what SV_TouchHullForEntity answers

game_export_t			*ge;
static game_export_t	test_ge;
static edict_t			*test_edicts;		// MAX_EDICTS of them
static qboolean			test_running;		// SV_GameLoaded
static link_t			test_link;			// what a linked entity's area.prev points at

// the extension list: what was registered, and the names a library looked up
static struct { const char *name; const void *table; qboolean looked; } test_ext[4];
static int				test_ext_count;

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

void SV_RegisterExtension (const char *name, const void *table)
{
	if (test_ext_count < 4)
	{
		test_ext[test_ext_count].name = name;
		test_ext[test_ext_count].table = table;
		test_ext[test_ext_count++].looked = false;
	}
}

qboolean SV_ExtensionRequested (const char *name)
{
	int		i;

	for (i = 0; i < test_ext_count; i++)
		if (!strcmp (test_ext[i].name, name))
			return test_ext[i].looked;
	return false;
}

// the server's GetExtension, as a library calls it: the registered table for its name
static const void *Lookup (const char *name)
{
	int		i;

	for (i = 0; i < test_ext_count; i++)
		if (!strcmp (test_ext[i].name, name))
		{
			test_ext[i].looked = true;
			return test_ext[i].table;
		}
	return NULL;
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
// and TEST_BSP (SOLID_BSP, with a model); no shape, nothing recorded; the shape table
static const kp_entity_shape_draft1_t *Start (int num_edicts)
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
	test_ext_count = 0;
	SV_EntityShapeRegister ();
	SV_CollisionRegister ();
	return test_ext[0].table;
}

static const kp_collision_draft1_t *Collision (void)
{
	return test_ext[1].table;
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

// SetBox of entity 2 with box (mins, then maxs): its status
static int Box (const kp_entity_shape_draft1_t *t, const float box[6])
{
	set_calls = 0;
	return t->SetBox (2, box, box + 3);
}

// one box was kept for entity 2, box (mins, then maxs)
static void CheckKept (const float box[6])
{
	TEST_CHECK_ (set_calls == 1 && set_number == 2 && set_shape.kind == CM_ENTSHAPE_BOX, "one box kept for 2");
	TEST_CHECK_ (Same (set_shape.mins, box) && Same (set_shape.maxs, box + 3), "kept %g %g %g, %g %g %g",
		set_shape.mins[0], set_shape.mins[1], set_shape.mins[2], set_shape.maxs[0], set_shape.maxs[1], set_shape.maxs[2]);
}

#define BOX(...)	((const float[6]) { __VA_ARGS__ })	// mins, then maxs

// the table is registered under the header's name, with the five functions
static void test_registered (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);

	TEST_CHECK (!strcmp (test_ext[0].name, "KP_DRAFT_ENTITY_SHAPE_1"));
	TEST_CHECK (t && t->SetBox && t->SetBall && t->Clear && t->Touching && t->Sweep);
}

// the entity is checked first: a number outside the library's entities, one not in use, or no game is BAD_ENTITY, even
// with values that are bad too; nothing is stored and nothing linked
static void test_entities (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);
	static const int	bad[] = { 0, -1, TEST_EDICTS, TEST_UNUSED, MAX_EDICTS, MAX_EDICTS + 1 };
	const float			v[3] = { -1, -1, -1 }, w[3] = { 1, 1, 1 };
	size_t				i;

	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		test_ge.num_edicts = bad[i] >= MAX_EDICTS ? MAX_EDICTS + 2 : TEST_EDICTS;
		TEST_CHECK_ (t->SetBox (bad[i], v, w) == KP_ENTITY_SHAPE_BAD_ENTITY, "SetBox %d", bad[i]);
		TEST_CHECK_ (t->SetBox (bad[i], NULL, NULL) == KP_ENTITY_SHAPE_BAD_ENTITY, "SetBox %d, NULL", bad[i]);
		TEST_CHECK_ (t->SetBall (bad[i], v, 4) == KP_ENTITY_SHAPE_BAD_ENTITY, "SetBall %d", bad[i]);
		TEST_CHECK_ (t->SetBall (bad[i], v, NAN) == KP_ENTITY_SHAPE_BAD_ENTITY, "SetBall %d, NaN", bad[i]);
		TEST_CHECK_ (t->Clear (bad[i]) == KP_ENTITY_SHAPE_BAD_ENTITY, "Clear %d", bad[i]);
	}
	test_ge.num_edicts = TEST_EDICTS;
	test_ge.edicts = NULL;
	TEST_CHECK (t->SetBox (2, v, w) == KP_ENTITY_SHAPE_BAD_ENTITY);
	test_ge.edicts = test_edicts;
	test_running = false;		// no game running (a cinematic's)
	TEST_CHECK (t->Clear (2) == KP_ENTITY_SHAPE_BAD_ENTITY);
	ge = NULL;
	TEST_CHECK (t->SetBall (2, v, 4) == KP_ENTITY_SHAPE_BAD_ENTITY);
	TEST_CHECK (set_calls == 0 && link_calls == 0);
	ge = &test_ge;
	test_running = true;
	TEST_CHECK (t->SetBox (TEST_EDICTS - 1, v, w) == KP_ENTITY_SHAPE_OK);		// the last one
	TEST_CHECK (t->SetBox (TEST_BSP, v, w) == KP_ENTITY_SHAPE_OK);			// held for SOLID_BSP too
}

// a box's values: NULL, not finite or past the bound is BAD_VALUE, and nothing is stored
static void test_box_values (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);
	const float	v[3] = { -1, -1, -1 }, w[3] = { 1, 1, 1 };

	TEST_CHECK (t->SetBox (2, NULL, w) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (t->SetBox (2, v, NULL) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (Box (t, BOX (NAN, 0, 0, 1, 1, 1)) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (Box (t, BOX (0, 0, 0, 1, 1, NAN)) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (Box (t, BOX (-INFINITY, 0, 0, 1, 1, 1)) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (Box (t, BOX (0, 0, 0, 1, INFINITY, 1)) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (Box (t, BOX (0, -4096.01f, 0, 1, 1, 1)) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (Box (t, BOX (0, 0, 0, 1, 1, 1e30f)) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (set_calls == 0 && link_calls == 0);
	TEST_CHECK (Box (t, BOX (-4096, -4096, -4096, 4096, 4096, 4096)) == KP_ENTITY_SHAPE_OK);
	CheckKept (BOX (-4096, -4096, -4096, 4096, 4096, 4096));
}

// each length is rounded to the nearest 1/8, halves away from zero, after the bound check
static void test_rounding (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);

	TEST_CHECK (Box (t, BOX (0.06f, 0.07f, -0.07f, 1, 1, 1)) == KP_ENTITY_SHAPE_OK);
	CheckKept (BOX (0, 0.125f, -0.125f, 1, 1, 1));
	TEST_CHECK (Box (t, BOX (0.0625f, -0.0625f, -3.9375f, 1, 1, 1)) == KP_ENTITY_SHAPE_OK);
	CheckKept (BOX (0.125f, -0.125f, -4, 1, 1, 1));
	TEST_CHECK (Box (t, BOX (-4095.97f, 0, 0, 4095.97f, 1, 1)) == KP_ENTITY_SHAPE_OK);	// kept: rounds to the bound
	CheckKept (BOX (-4096, 0, 0, 4096, 1, 1));
	TEST_CHECK (Box (t, BOX (0, 0, 0, 4096.01f, 1, 1)) == KP_ENTITY_SHAPE_BAD_VALUE);	// refused before rounding
	TEST_CHECK (set_calls == 0);
}

// each max must lie above its min by 1/8 or more after rounding
static void test_thickness (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);

	TEST_CHECK (Box (t, BOX (0, 0, 0, 1, 0, 1)) == KP_ENTITY_SHAPE_BAD_VALUE);			// equal
	TEST_CHECK (Box (t, BOX (0, 0, 0, 1, 1, 0.06f)) == KP_ENTITY_SHAPE_BAD_VALUE);		// 0.06 above: rounds to equal
	TEST_CHECK (Box (t, BOX (2, 0, 0, 1, 1, 1)) == KP_ENTITY_SHAPE_BAD_VALUE);			// below
	TEST_CHECK (Box (t, BOX (0, 0, 0.94f, 1, 1, 1)) == KP_ENTITY_SHAPE_BAD_VALUE);		// 0.94 rounds to 1, equal
	TEST_CHECK (set_calls == 0);
	TEST_CHECK (Box (t, BOX (0, 0, 0, 0.125f, 1, 1)) == KP_ENTITY_SHAPE_OK);			// 0.125 above: kept
	CheckKept (BOX (0, 0, 0, 0.125f, 1, 1));
}

// a ball: its centre and radius checked and rounded as lengths, the radius 1/8 or more, its cube within the bound;
// kept as the cube
static void test_ball (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);
	const float	c[3] = { 8.06f, -0.07f, 4000 }, edge[3] = { 0, 4000, 0 }, nan_c[3] = { 0, NAN, 0 };

	TEST_CHECK (t->SetBall (2, NULL, 4) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (t->SetBall (2, nan_c, 4) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (t->SetBall (2, c, NAN) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (t->SetBall (2, c, INFINITY) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (t->SetBall (2, c, 0.06f) == KP_ENTITY_SHAPE_BAD_VALUE);		// rounds to 0
	TEST_CHECK (t->SetBall (2, c, -4) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (t->SetBall (2, edge, 96.125f) == KP_ENTITY_SHAPE_BAD_VALUE);	// the cube reaches 4096.125
	TEST_CHECK (t->SetBall (2, c, 4097) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (set_calls == 0 && link_calls == 0);
	TEST_CHECK (t->SetBall (2, edge, 96.06f) == KP_ENTITY_SHAPE_OK);			// rounds to 96: the cube reaches 4096
	TEST_CHECK (set_shape.kind == CM_ENTSHAPE_BALL && set_shape.maxs[1] == 4096 && set_shape.mins[1] == 3904);
	TEST_CHECK (t->SetBall (2, c, 0.0625f) == KP_ENTITY_SHAPE_OK);				// rounds to 0.125
	TEST_CHECK (set_shape.kind == CM_ENTSHAPE_BALL && set_number == 2);
	TEST_CHECK (set_shape.mins[0] == 7.875f && set_shape.maxs[0] == 8.125f);	// centre 8.06 -> 8
	TEST_CHECK (set_shape.mins[1] == -0.25f && set_shape.maxs[1] == 0);		// centre -0.07 -> -0.125
	TEST_CHECK (set_shape.mins[2] == 3999.875f && set_shape.maxs[2] == 4000.125f);
}

// an accepted shape is stored, then a linked entity is linked again (once); an entity that is not linked is not
static void test_relink (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);
	const float	v[3] = { -1, -1, -1 }, w[3] = { 1, 1, 1 };

	TEST_CHECK (t->SetBox (2, v, w) == KP_ENTITY_SHAPE_OK);
	TEST_CHECK (link_calls == 1 && link_ent == &test_edicts[2]);
	TEST_CHECK (t->SetBall (3, v, 2) == KP_ENTITY_SHAPE_OK);
	TEST_CHECK (link_calls == 2 && link_ent == &test_edicts[3]);
	TEST_CHECK (t->Clear (2) == KP_ENTITY_SHAPE_OK);
	TEST_CHECK (link_calls == 3 && set_number == 2 && set_shape.kind == CM_ENTSHAPE_NONE);
	test_edicts[4].area.prev = NULL;
	TEST_CHECK (t->SetBox (4, v, w) == KP_ENTITY_SHAPE_OK);
	TEST_CHECK (t->SetBall (4, v, 2) == KP_ENTITY_SHAPE_OK);
	TEST_CHECK (t->Clear (4) == KP_ENTITY_SHAPE_OK);
	TEST_CHECK (link_calls == 3 && set_calls == 6 && set_number == 4);
}

// Touching: the entities, the pointer, the solid in that order, *touching 0 on each refusal; then the world's answer
// for the two entities
static void test_touching (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);
	int32_t	v;

	v = 7;
	TEST_CHECK (t->Touching (0, 2, &v) == KP_ENTITY_SHAPE_BAD_ENTITY && v == 0);
	v = 7;
	TEST_CHECK (t->Touching (2, TEST_UNUSED, &v) == KP_ENTITY_SHAPE_BAD_ENTITY && v == 0);
	v = 7;
	TEST_CHECK (t->Touching (2, TEST_EDICTS, &v) == KP_ENTITY_SHAPE_BAD_ENTITY && v == 0);
	v = 7;
	TEST_CHECK (t->Touching (2, 2, &v) == KP_ENTITY_SHAPE_BAD_ENTITY && v == 0);
	TEST_CHECK (t->Touching (2, 2, NULL) == KP_ENTITY_SHAPE_BAD_ENTITY);
	TEST_CHECK (t->Touching (2, 3, NULL) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (t->Touching (TEST_BSP, 3, NULL) == KP_ENTITY_SHAPE_BAD_VALUE);
	v = 7;
	TEST_CHECK (t->Touching (TEST_BSP, 3, &v) == KP_ENTITY_SHAPE_BAD_SOLID && v == 0);
	TEST_CHECK (touch_ent == NULL);
	touch_answer = true;
	TEST_CHECK (t->Touching (3, TEST_BSP, &v) == KP_ENTITY_SHAPE_OK && v == 1);	// a SOLID_BSP other is allowed
	TEST_CHECK (touch_ent == &test_edicts[3] && touch_other == &test_edicts[TEST_BSP]);
	touch_answer = false;
	v = 7;
	TEST_CHECK (t->Touching (2, 4, &v) == KP_ENTITY_SHAPE_OK && v == 0);
	TEST_CHECK (touch_ent == &test_edicts[2] && touch_other == &test_edicts[4]);
}

// Sweep's refusals, in order: out (when not NULL) is a clear trace that ended at end, or at zeros for an end that is
// NULL or not finite; the world is not asked
static void test_sweep_refused (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);
	const float			end[3] = { 1, 2, 3 }, nan_end[3] = { 1, NAN, 3 };
	kp_trace_draft1_t	r;

	memset (&r, 0x55, sizeof(r));
	TEST_CHECK (t->Sweep (TEST_UNUSED, end, MASK_ALL, &r) == KP_ENTITY_SHAPE_BAD_ENTITY && IsClear (&r, end));
	TEST_CHECK (t->Sweep (0, NULL, MASK_ALL, NULL) == KP_ENTITY_SHAPE_BAD_ENTITY);
	memset (&r, 0x55, sizeof(r));
	TEST_CHECK (t->Sweep (2, NULL, MASK_ALL, &r) == KP_ENTITY_SHAPE_BAD_VALUE && IsClear (&r, NULL));
	memset (&r, 0x55, sizeof(r));
	TEST_CHECK (t->Sweep (2, nan_end, MASK_ALL, &r) == KP_ENTITY_SHAPE_BAD_VALUE && IsClear (&r, NULL));
	TEST_CHECK (t->Sweep (2, end, MASK_ALL, NULL) == KP_ENTITY_SHAPE_BAD_VALUE);
	TEST_CHECK (t->Sweep (TEST_BSP, end, MASK_ALL, NULL) == KP_ENTITY_SHAPE_BAD_VALUE);
	memset (&r, 0x55, sizeof(r));
	TEST_CHECK (t->Sweep (TEST_BSP, end, MASK_ALL, &r) == KP_ENTITY_SHAPE_BAD_SOLID && IsClear (&r, end));
	TEST_CHECK (sweep_calls == 0);
}

// Sweep hands the world the entity, end and mask, and gives its answer as TraceEntity's result: the number of what
// stopped it, 0 for the world
static void test_sweep (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);
	const float			end[3] = { 1, 2, 3 };
	kp_trace_draft1_t	r;

	sweep_answer.fraction = 0.25f;
	VectorSet (sweep_answer.endpos, 50, 0, 0);
	VectorSet (sweep_answer.plane.normal, -1, 0, 0);
	sweep_answer.contents = CONTENTS_MONSTER;
	sweep_answer.ent = &test_edicts[3];
	TEST_CHECK (t->Sweep (2, end, MASK_SHOT, &r) == KP_ENTITY_SHAPE_OK);
	TEST_CHECK (sweep_calls == 1 && sweep_ent == &test_edicts[2] && sweep_mask == MASK_SHOT);
	TEST_CHECK (Same (sweep_end, end));
	TEST_CHECK (r.fraction == 0.25f && r.endpos[0] == 50 && r.plane_normal[0] == -1 && r.entity == 3);
	TEST_CHECK (r.contents == CONTENTS_MONSTER && !r.surface_name[0] && !r.allsolid && !r.startsolid);

	sweep_answer.ent = test_edicts;			// the world stopped it
	TEST_CHECK (t->Sweep (2, end, MASK_ALL, &r) == KP_ENTITY_SHAPE_OK && r.entity == 0);
}

// a sweep that nothing stopped names no entity; one inside throughout stops at the origin; out may hold end
static void test_sweep_through (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);
	const float			end[3] = { 1, 2, 3 };
	kp_trace_draft1_t	r;

	memset (&sweep_answer, 0, sizeof(sweep_answer));	// nothing stopped it
	sweep_answer.fraction = 1;
	VectorCopy (end, sweep_answer.endpos);
	sweep_answer.ent = test_edicts;
	TEST_CHECK (t->Sweep (2, end, MASK_ALL, &r) == KP_ENTITY_SHAPE_OK && IsClear (&r, end));

	sweep_answer.allsolid = sweep_answer.startsolid = true;		// inside throughout: stops at the origin
	sweep_answer.ent = &test_edicts[4];
	TEST_CHECK (t->Sweep (2, end, MASK_ALL, &r) == KP_ENTITY_SHAPE_OK);
	TEST_CHECK (r.allsolid == 1 && r.startsolid == 1 && r.fraction == 0 && r.entity == 4);
	TEST_CHECK (r.endpos[0] == 200 && r.endpos[1] == 0 && r.endpos[2] == 0);

	memset (&sweep_answer, 0, sizeof(sweep_answer));	// out holding end: end is read first
	sweep_answer.fraction = 1;
	VectorSet (r.endpos, 7, 8, 9);
	TEST_CHECK (t->Sweep (2, r.endpos, MASK_ALL, &r) == KP_ENTITY_SHAPE_OK);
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

// the extension counts as used once the library has looked it up
static void test_used (void)
{
	Start (TEST_EDICTS);
	TEST_CHECK (!SV_EntityShapeUsed ());
	TEST_CHECK (Lookup (KP_COLLISION_DRAFT1) != NULL);
	TEST_CHECK (!SV_EntityShapeUsed ());
	TEST_CHECK (Lookup (KP_ENTITY_SHAPE_DRAFT1) != NULL);
	TEST_CHECK (SV_EntityShapeUsed ());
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

// an entity without a shape answers as it did before the extension: the same call and the same result whether the
// library has looked the shape table up or not, and while another entity has a shape
static void test_trace_unshaped (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);
	const float			v[3] = { -8, -8, -8 }, w[3] = { 8, 8, 8 };
	kp_trace_draft1_t	before, after, expect;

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

	TEST_CHECK (Lookup (KP_ENTITY_SHAPE_DRAFT1) == t);
	TEST_CHECK (t->SetBox (2, v, w) == KP_ENTITY_SHAPE_OK);
	TraceUnshaped (&after);
	TEST_CHECK (SameResult (&before, &after));

	TEST_CHECK (t->SetBox (3, v, w) == KP_ENTITY_SHAPE_OK);	// a shape, cleared again
	TEST_CHECK (t->Clear (3) == KP_ENTITY_SHAPE_OK);
	TraceUnshaped (&after);
	TEST_CHECK (SameResult (&before, &after));

	test_edicts[3].solid = SOLID_TRIGGER;		// a trigger's hull is SV_TouchHullForEntity's too
	TraceUnshaped (&after);
	TEST_CHECK (SameResult (&before, &after));
}

// a shaped entity is swept as its shape, met by the box upright, at its origin and turned by its angles
static void test_trace_shaped (void)
{
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);
	const float			start[3] = { 10, 20, 30 }, end[3] = { 400, 20, 30 }, mins[3] = { -1, -2, -3 };
	const float			maxs[3] = { 4, 5, 6 }, v[3] = { -32, -8, -8 }, w[3] = { 32, 8, 8 };
	kp_trace_draft1_t	r;

	Lookup (KP_ENTITY_SHAPE_DRAFT1);
	VectorSet (test_edicts[3].s.angles, 10, 45, 30);
	TEST_CHECK (t->SetBox (3, v, w) == KP_ENTITY_SHAPE_OK);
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
	const kp_entity_shape_draft1_t	*t = Start (TEST_EDICTS);
	const float			start[3] = { 10, 20, 30 }, end[3] = { 400, 20, 30 }, v[3] = { -32, -8, -8 }, w[3] = { 32, 8, 8 };
	kp_trace_draft1_t	r;

	Lookup (KP_ENTITY_SHAPE_DRAFT1);
	TEST_CHECK (t->SetBox (3, v, w) == KP_ENTITY_SHAPE_OK);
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
	{ "registered", test_registered },
	{ "entities", test_entities },
	{ "box_values", test_box_values },
	{ "rounding", test_rounding },
	{ "thickness", test_thickness },
	{ "ball", test_ball },
	{ "relink", test_relink },
	{ "touching", test_touching },
	{ "sweep_refused", test_sweep_refused },
	{ "sweep", test_sweep },
	{ "sweep_through", test_sweep_through },
	{ "result", test_result },
	{ "used", test_used },
	{ "trace_unshaped", test_trace_unshaped },
	{ "trace_shaped", test_trace_shaped },
	{ "trace_skipped", test_trace_skipped },
	{ NULL, NULL }
};
