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
// unit tests of the client's world queries (client/cl_world.c): traces and point contents against the map and the solid
// entities of a snapshot, over a collision model of one wall and boxes (fakes_cm.c)
//
// Partitions of CL_WorldShapeTrace (the shape_* cases, each for a turned box and for a sphere); the shaped calls of
// fakes_cm.c record what they are given and answer from a table:
//
//   what is hit            partition                               representative input                               case
//   the map                a hit, a miss                           an answer for head node 0                          shape_map_hit
//   a box entity           the packed box, upright                 head node of its bounds, origin, no angles        shape_box_entity
//   a brush model          the entity's origin and angles          angles {0, 90, 0}                                  shape_brush_model_angles
//   the local player       left out, as the box trace does         an entity numbered ignore                          shape_ignore_leaves_the_player_out
//   several                the nearest, in any order               map 0.5, box 0.25, model 0.75                      shape_nearest_wins
//   the two masks          the map's and the entities'             different masks                                    shape_masks_are_separate
//   a start in solid       kept when a nearer entity stops it;     a box holding the start, then a nearer one        shape_start_solid
//                          all solid ends the clip
//   the shape given        the box turned; a sphere: no box, the   the box, radius 20.5 and 0                         shape_map_hit
//                          radius's bits, a radius of 0 included;
//                          each entity's call has it too
//   CL_WorldTrace          the box branch                          a box entity                                       box_trace_takes_the_box_branch
//   the entities' places   their states' (origins NULL), or the    drawn places in the range's order, across the      drawn_origins_*
//                          view's origins                          ring's end
//
// Partitions of an entity's own shape (the view's shapes; the eshape_* cases). CM_EntityShapeTrace is recorded with the
// entity's shape and answered by its origin:
//
//   what                   partition                               representative input                               case
//   the target             a turned box, a ball                    kind BOX at angles {10, 30, 20}; kind BALL          eshape_target_*
//   the mover              a point, an upright box (made upright   CL_WorldTrace with no size and with a box;         eshape_target_*
//                          by CMO_Upright), a turned box, a        CL_WorldShapeTrace with each shape
//                          sphere; the entities' mask
//   which entities         packed solid 0: never asked; 31: its    a shape beside a packed solid of 0 and of 31       eshape_ignored_by_solid
//                          inline model, the shape ignored
//   the angles             not finite: the packed box              NaN, +inf, -inf in each angle                      eshape_angles_not_finite
//   no shape               shapes NULL, or every kind none: the    a box entity and a brush model, every trace        eshape_none_is_the_hull
//                          hull, the same calls and answers
//   the entities' places   the view's origins, the ring's slot     a shape in the ring's last slot and its first      eshape_drawn_origins
//   the see-through trace  a shaped alpha entity passed, a shaped  an alpha shape at 0.25, a solid one at 0.6         eshape_through_alpha
//                          solid one met
#include <math.h>
#include <stdint.h>
#include "acutest.h"
#include "fakes.h"
#include "fakes_cm.h"
#include "../../client/cl_world.h"

#define RING		16
#define PLAYER		1		// the entity number a trace leaves out for the local player

static entity_state_t	ents[RING];
static cmodel_t			models[4];
static cmodel_t			*model_ptrs[4];

static void world_open (void)
{
	int		i;

	Fake_Reset ();
	FakeCM_Reset ();
	memset (ents, 0, sizeof(ents));
	memset (models, 0, sizeof(models));
	for (i = 0 ; i < 4 ; i++)
		model_ptrs[i] = NULL;
}

// a view of the first count states of the ring
static cl_world_t view (int first, int count)
{
	cl_world_t	w;

	w.ents = ents;
	w.ring_mask = RING - 1;
	w.first = first;
	w.count = count;
	w.models = model_ptrs;
	w.num_models = (int)(sizeof(model_ptrs) / sizeof(model_ptrs[0]));
	w.origins = NULL;
	w.shapes = NULL;
	return w;
}

// an entity whose bounding box is the packed form of half_width, below and above (all multiples of 8) at x, y 0, z 0
static void ent_box (int slot, int number, float x, int half_width, int below, int above)
{
	ents[slot].number = number;
	ents[slot].origin[0] = x;
	ents[slot].solid = (half_width / 8) | ((below / 8) << 5) | (((above + 32) / 8) << 10);
}

// an entity that is an inline model: a box of these bounds with these contents, as model number 1
static void ent_model (int slot, int number, float x, float half, int contents)
{
	vec3_t	mins = {-half, -half, -half}, maxs = {half, half, half};

	models[1].headnode = FakeCM_Box (mins, maxs, contents);
	model_ptrs[1] = &models[1];
	ents[slot].number = number;
	ents[slot].origin[0] = x;
	ents[slot].solid = 31;
	ents[slot].modelindex = 1;
}

static const cl_clip_t	player_clip = {MASK_PLAYERSOLID, MASK_PLAYERSOLID, PLAYER};

// a trace along x from 0 to 200 of a point
static trace_t trace_x (const cl_world_t *w, const cl_clip_t *clip)
{
	vec3_t	start = {0, 0, 0}, end = {200, 0, 0}, none = {0, 0, 0};

	return CL_WorldTrace (w, start, none, none, end, clip);
}

static trace_t alpha_x (const cl_world_t *w, const cl_clip_t *clip)
{
	vec3_t	start = {0, 0, 0}, end = {200, 0, 0}, none = {0, 0, 0};

	return CL_WorldTraceThroughAlpha (w, start, none, none, end, clip);
}

static void test_map_only_hit (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	fake_wall_x = 100;
	w = view (0, 0);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 0.5f);
	TEST_CHECK (t.endpos[0] == 100);
	TEST_CHECK (t.plane.normal[0] == -1);
	TEST_CHECK (t.ent == (struct edict_s *)1);
	TEST_CHECK (!t.startsolid && !t.allsolid);
}

static void test_no_hit_leaves_the_trace_alone (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	w = view (0, 0);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 1 && t.ent == NULL && t.endpos[0] == 200);
}

static void test_inline_model_nearer_than_the_wall (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	fake_wall_x = 150;
	ent_model (0, 7, 50, 8, CONTENTS_SOLID);
	w = view (0, 1);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 0.21f);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[0]);
	TEST_CHECK (t.endpos[0] == 42);
}

static void test_inline_model_behind_the_wall_is_not_hit (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	fake_wall_x = 100;
	ent_model (0, 7, 150, 8, CONTENTS_SOLID);
	w = view (0, 1);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 0.5f && t.ent == (struct edict_s *)1);
}

static void test_missing_model_is_skipped (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	ent_model (0, 7, 50, 8, CONTENTS_SOLID);
	model_ptrs[1] = NULL;
	w = view (0, 1);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 1);
}

static void test_packed_box_entity (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	w = view (0, 1);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (fake_box_mins[0] == -16 && fake_box_mins[1] == -16 && fake_box_mins[2] == -24);
	TEST_CHECK (fake_box_maxs[0] == 16 && fake_box_maxs[1] == 16 && fake_box_maxs[2] == 40);
	TEST_CHECK (t.endpos[0] == 84);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[0]);
}

static void test_entity_that_is_not_solid_is_skipped (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	ents[0].solid = 0;
	w = view (0, 1);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 1);
}

static void test_ignore_leaves_the_player_out (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	fake_wall_x = 150;
	ent_box (0, PLAYER, 50, 16, 24, 40);
	w = view (0, 1);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 0.75f && t.ent == (struct edict_s *)1);
	ents[0].number = 9;
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.endpos[0] == 34 && t.ent == (struct edict_s *)&ents[0]);
}

static void test_the_masks_are_separate (void)
{
	cl_world_t		w;
	trace_t			t;
	cl_clip_t		clip = {CONTENTS_WATER, MASK_PLAYERSOLID, PLAYER};

	world_open ();
	fake_wall_x = 100;
	fake_wall_contents = CONTENTS_WATER;
	w = view (0, 0);
	t = trace_x (&w, &clip);
	TEST_CHECK (t.fraction == 0.5f);
	clip.world_mask = MASK_PLAYERSOLID;
	t = trace_x (&w, &clip);
	TEST_CHECK (t.fraction == 1);

	// an inline model of water: the entity mask decides, not the world mask
	world_open ();
	ent_model (0, 7, 50, 8, CONTENTS_WATER);
	w = view (0, 1);
	clip.world_mask = CONTENTS_WATER;
	clip.ent_mask = MASK_PLAYERSOLID;
	t = trace_x (&w, &clip);
	TEST_CHECK (t.fraction == 1);
	clip.ent_mask = CONTENTS_WATER;
	t = trace_x (&w, &clip);
	TEST_CHECK (t.fraction == 0.21f && t.ent == (struct edict_s *)&ents[0]);
}

static void test_start_solid_stays_when_a_later_entity_is_nearer (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	ent_box (0, 5, 0, 16, 24, 40);		// the trace starts inside it
	ent_box (1, 6, 100, 16, 24, 40);
	w = view (0, 2);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.startsolid);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[1]);
	TEST_CHECK (t.endpos[0] == 84);
}

static void test_all_solid_ends_the_clip (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		start = {0, 0, 0}, end = {4, 0, 0}, none = {0, 0, 0};

	world_open ();
	ent_box (0, 5, 0, 16, 24, 40);
	ent_box (1, 6, 100, 16, 24, 40);
	w = view (0, 2);
	t = CL_WorldTrace (&w, start, none, none, end, &player_clip);
	TEST_CHECK (t.allsolid && t.fraction == 0);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[0]);
}

static void test_alpha_entity_is_passed (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	ent_box (0, 5, 50, 8, 24, 40);
	ents[0].renderfx2 = RF2_SURF_ALPHA;
	ent_box (1, 6, 120, 8, 24, 40);
	w = view (0, 2);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[0]);
	t = alpha_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[1] && t.endpos[0] == 112);
}

static void test_alpha_entity_alone_lets_the_trace_through (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	ent_box (0, 5, 50, 8, 24, 40);
	ents[0].renderfx2 = RF2_SURF_ALPHA;
	w = view (0, 1);
	t = alpha_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 1 && t.ent == NULL);
}

static void test_alpha_stops_at_the_ninth (void)
{
	cl_world_t	w;
	trace_t		t;
	int			i;

	world_open ();
	for (i = 0 ; i < 8 ; i++)
	{
		ent_box (i, 10 + i, 20 + 16 * i, 8, 24, 40);
		ents[i].renderfx2 = RF2_SURF_ALPHA;
	}
	w = view (0, 8);
	t = alpha_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 1 && t.ent == NULL);		// eight alpha entities are all passed

	ent_box (8, 18, 20 + 16 * 8, 8, 24, 40);
	ents[8].renderfx2 = RF2_SURF_ALPHA;
	w = view (0, 9);
	t = alpha_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[8]);		// the ninth is not passed
	TEST_CHECK (t.contents & CONTENTS_ALPHA);
}

static void test_the_entities_are_not_written (void)
{
	cl_world_t		w;
	entity_state_t	before[RING];
	int				i;

	world_open ();
	ent_box (0, 5, 50, 8, 24, 40);
	ents[0].renderfx2 = RF2_SURF_ALPHA;
	ent_box (1, 6, 120, 8, 24, 40);
	ent_model (2, 7, 160, 8, CONTENTS_SOLID);
	memcpy (before, ents, sizeof(ents));
	w = view (0, 3);
	alpha_x (&w, &player_clip);
	trace_x (&w, &player_clip);
	CL_WorldPointContents (&w, ents[2].origin);
	for (i = 0 ; i < RING ; i++)
	{
		TEST_CHECK (before[i].number == ents[i].number && before[i].solid == ents[i].solid && before[i].modelindex == ents[i].modelindex);
		TEST_CHECK (before[i].renderfx2 == ents[i].renderfx2 && VectorCompare (before[i].origin, ents[i].origin)
			&& VectorCompare (before[i].angles, ents[i].angles));
	}
}

static void test_point_contents (void)
{
	cl_world_t	w;
	vec3_t		in_water = {50, 0, 0}, in_wall = {150, 0, 0}, dry = {10, 0, 0};

	world_open ();
	fake_wall_x = 100;
	ent_model (0, 7, 50, 8, CONTENTS_WATER);
	w = view (0, 1);
	TEST_CHECK (CL_WorldPointContents (&w, in_water) == CONTENTS_WATER);
	TEST_CHECK (CL_WorldPointContents (&w, in_wall) == CONTENTS_SOLID);
	TEST_CHECK (CL_WorldPointContents (&w, dry) == 0);
}

static void test_point_contents_adds_the_map_and_the_model (void)
{
	cl_world_t	w;
	vec3_t		p = {50, 0, 0};

	world_open ();
	fake_wall_x = 40;
	ent_model (0, 7, 50, 8, CONTENTS_WATER);
	w = view (0, 1);
	TEST_CHECK (CL_WorldPointContents (&w, p) == (CONTENTS_SOLID | CONTENTS_WATER));
}

static void test_point_contents_skips_boxes (void)
{
	cl_world_t	w;
	vec3_t		p = {100, 0, 0};

	world_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	w = view (0, 1);
	TEST_CHECK (CL_WorldPointContents (&w, p) == 0);
}

// the flame's trace goes on past a see-through brush of the map, 4 units on from where it hit, and takes what it reaches next
static void test_flame_walks_through_a_see_through_brush (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	fake_slab_x = 100;
	fake_slab_x2 = 102;
	fake_slab_contents = CONTENTS_SOLID | CONTENTS_ALPHA;
	fake_wall_x = 150;
	w = view (0, 0);
	t = alpha_x (&w, &player_clip);
	TEST_CHECK (fabs (t.fraction - 0.75) < 1e-5 && fabs (t.endpos[0] - 150) < 1e-3);		// 100 + 4 = 104 on, then 46 of the 96 left to the wall
	TEST_CHECK (!(t.contents & CONTENTS_ALPHA) && t.ent == NULL);
	t = trace_x (&w, &player_clip);		// the ordinary trace stops at the see-through brush
	TEST_CHECK (t.fraction == 0.5f && t.contents == (CONTENTS_SOLID | CONTENTS_ALPHA));
}

// nothing behind it: the trace goes the whole way
static void test_flame_through_a_see_through_brush_to_the_end (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	fake_slab_x = 100;
	fake_slab_x2 = 102;
	fake_slab_contents = CONTENTS_SOLID | CONTENTS_ALPHA;
	w = view (0, 0);
	t = alpha_x (&w, &player_clip);
	TEST_CHECK (fabs (t.fraction - 1) < 1e-5 && t.endpos[0] == 200);
}

// the 4 units on are past the end of the trace: it reaches the end, with nothing hit
static void test_flame_brush_at_the_end (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	fake_slab_x = 197;
	fake_slab_x2 = 199.5f;
	fake_slab_contents = CONTENTS_SOLID | CONTENTS_ALPHA;
	w = view (0, 0);
	t = alpha_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 1 && t.endpos[0] == 200 && t.contents == 0 && !t.startsolid && !t.allsolid);
}

// a trace of no length is the trace of the map and nothing more
static void test_flame_trace_of_no_length (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		p = {50, 0, 0}, none = {0, 0, 0};

	world_open ();
	fake_slab_x = 100;
	fake_slab_x2 = 102;
	fake_slab_contents = CONTENTS_SOLID | CONTENTS_ALPHA;
	w = view (0, 0);
	t = CL_WorldTraceThroughAlpha (&w, p, none, none, p, &player_clip);
	TEST_CHECK (t.fraction == 1 && t.endpos[0] == 50 && t.ent == NULL);
}

// an entity whose model is missing adds nothing to the contents of a point
static void test_point_contents_missing_model (void)
{
	cl_world_t	w;
	vec3_t		p = {50, 0, 0};

	world_open ();
	ent_model (0, 7, 50, 8, CONTENTS_WATER);
	w = view (0, 1);
	TEST_CHECK (CL_WorldPointContents (&w, p) == CONTENTS_WATER);
	model_ptrs[1] = NULL;
	TEST_CHECK (CL_WorldPointContents (&w, p) == 0);
}

static void test_ring_wrap (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	ent_box (RING - 2, 5, 120, 8, 24, 40);
	ent_box (RING - 1, 6, 60, 8, 24, 40);
	ent_box (0, 7, 90, 8, 24, 40);
	w = view (RING - 2, 3);		// the last two slots and the first
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[RING - 1] && t.endpos[0] == 52);
	ents[RING - 1].solid = 0;
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[0] && t.endpos[0] == 82);
	w = view (RING - 2, 2);		// slot 0 is outside the snapshot
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[RING - 2] && t.endpos[0] == 112);
}

static const cmobox_t	turned = { { { 0, 1, 0 }, { -1, 0, 0 }, { 0, 0, 1 } }, { -16, -16, -24 }, { 16, 16, 32 } };
static const cmshape_t	turned_shape = { &turned, 0 };
static const cmshape_t	ball = { NULL, 20.5f };
static const cmshape_t	point_ball = { NULL, 0 };

// the shapes each case sweeps: the box turned and the sphere
static const cmshape_t	*const shapes[] = { &turned_shape, &ball };
#define NUM_SHAPES	((int)(sizeof(shapes) / sizeof(shapes[0])))

static qboolean is_turned (const cmobox_t *b)
{
	int		i, j;

	for (i = 0 ; i < 3 ; i++)
	{
		if (b->mins[i] != turned.mins[i] || b->maxs[i] != turned.maxs[i])
			return false;
		for (j = 0 ; j < 3 ; j++)
		{
			if (b->axis[i][j] != turned.axis[i][j])
				return false;
		}
	}
	return true;
}

// the call was given shape: the box turned, or a sphere (no box) with the radius's bits
static qboolean is_shape (const fake_shapecall_t *call, const cmshape_t *shape)
{
	uint32_t	given, want;

	if (shape->box)
		return !call->sphere && is_turned (&call->box);
	memcpy (&given, &call->radius, sizeof (given));
	memcpy (&want, &shape->radius, sizeof (want));
	return call->sphere && given == want;
}

// a sweep along x from 0 to 200 of the shape
static trace_t shape_x (const cmshape_t *shape, const cl_world_t *w, const cl_clip_t *clip)
{
	vec3_t	start = {0, 0, 0}, end = {200, 0, 0};

	return CL_WorldShapeTrace (w, start, end, shape, clip);
}

static void test_shape_map_hit (void)
{
	const cmshape_t	*given[] = { &turned_shape, &ball, &point_ball };
	cl_world_t		w;
	trace_t			t;
	int				i;

	for (i = 0 ; i < (int)(sizeof(given) / sizeof(given[0])) ; i++)
	{
		world_open ();
		FakeCM_ShapeAnswer (0, 0.5f, CONTENTS_SOLID);
		w = view (0, 0);
		t = shape_x (given[i], &w, &player_clip);
		TEST_CHECK (t.fraction == 0.5f && t.endpos[0] == 100 && t.ent == (struct edict_s *)1);
		TEST_CHECK (fake_shapecall_count == 1);
		TEST_CHECK (!fake_shapecalls[0].transformed && fake_shapecalls[0].headnode == 0);
		TEST_CHECK (fake_shapecalls[0].mask == MASK_PLAYERSOLID);
		TEST_CHECK (is_shape (&fake_shapecalls[0], given[i]));
		TEST_CHECK (fake_shapecalls[0].start[0] == 0 && fake_shapecalls[0].end[0] == 200);

		world_open ();
		w = view (0, 0);
		t = shape_x (given[i], &w, &player_clip);
		TEST_CHECK (t.fraction == 1 && t.ent == NULL);
		TEST_MSG ("shape %d", i);
	}
}

static void test_shape_box_entity (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};
	int			headnode, i;

	for (i = 0 ; i < NUM_SHAPES ; i++)
	{
		world_open ();
		ent_box (0, 5, 100, 16, 24, 40);
		ents[0].angles[1] = 45;
		headnode = CM_HeadnodeForBox (bmins, bmaxs);
		FakeCM_ShapeAnswer (headnode, 0.25f, CONTENTS_MONSTER);
		w = view (0, 1);
		t = shape_x (shapes[i], &w, &player_clip);
		TEST_CHECK (t.fraction == 0.25f && t.ent == (struct edict_s *)&ents[0]);
		TEST_CHECK (fake_shapecall_count == 2);		// the map, then the box
		TEST_CHECK (fake_shapecalls[1].transformed && fake_shapecalls[1].headnode == headnode);
		TEST_CHECK (fake_shapecalls[1].origin[0] == 100);
		TEST_CHECK (VectorCompare (fake_shapecalls[1].angles, vec3_origin));		// boxes are not turned
		TEST_CHECK (is_shape (&fake_shapecalls[1], shapes[i]));
		TEST_MSG ("shape %d", i);
	}
}

static void test_shape_brush_model_angles (void)
{
	cl_world_t	w;
	trace_t		t;
	int			i;

	for (i = 0 ; i < NUM_SHAPES ; i++)
	{
		world_open ();
		ent_model (0, 7, 50, 8, CONTENTS_SOLID);
		ents[0].angles[1] = 90;
		FakeCM_ShapeAnswer (models[1].headnode, 0.2f, CONTENTS_SOLID);
		w = view (0, 1);
		t = shape_x (shapes[i], &w, &player_clip);
		TEST_CHECK (t.fraction == 0.2f && t.ent == (struct edict_s *)&ents[0]);
		TEST_CHECK (fake_shapecall_count == 2);
		TEST_CHECK (fake_shapecalls[1].transformed && fake_shapecalls[1].headnode == models[1].headnode);
		TEST_CHECK (fake_shapecalls[1].origin[0] == 50);
		TEST_CHECK (fake_shapecalls[1].angles[0] == 0 && fake_shapecalls[1].angles[1] == 90
			&& fake_shapecalls[1].angles[2] == 0);
		TEST_CHECK (is_shape (&fake_shapecalls[1], shapes[i]));
		TEST_MSG ("shape %d", i);
	}
}

static void test_shape_ignore_leaves_the_player_out (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};
	int			i;

	for (i = 0 ; i < NUM_SHAPES ; i++)
	{
		world_open ();
		ent_box (0, PLAYER, 100, 16, 24, 40);
		FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
		w = view (0, 1);
		t = shape_x (shapes[i], &w, &player_clip);
		TEST_CHECK (t.fraction == 1 && t.ent == NULL);
		TEST_CHECK (fake_shapecall_count == 1);		// the map only
		TEST_MSG ("shape %d", i);
	}
}

static void test_shape_nearest_wins (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};
	int			i;

	for (i = 0 ; i < NUM_SHAPES ; i++)
	{
		world_open ();
		ent_box (0, 5, 100, 16, 24, 40);
		ent_model (1, 7, 150, 8, CONTENTS_SOLID);
		FakeCM_ShapeAnswer (0, 0.5f, CONTENTS_SOLID);
		FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
		FakeCM_ShapeAnswer (models[1].headnode, 0.75f, CONTENTS_SOLID);
		w = view (0, 2);
		t = shape_x (shapes[i], &w, &player_clip);
		TEST_CHECK (t.fraction == 0.25f && t.ent == (struct edict_s *)&ents[0]);
		TEST_CHECK (fake_shapecall_count == 3);

		world_open ();
		ent_box (0, 5, 100, 16, 24, 40);
		FakeCM_ShapeAnswer (0, 0.1f, CONTENTS_SOLID);
		FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
		w = view (0, 1);
		t = shape_x (shapes[i], &w, &player_clip);
		TEST_CHECK (t.fraction == 0.1f && t.ent == (struct edict_s *)1);
		TEST_MSG ("shape %d", i);
	}
}

static void test_shape_masks_are_separate (void)
{
	cl_world_t		w;
	vec3_t			bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};
	cl_clip_t		clip = {CONTENTS_SOLID, CONTENTS_MONSTER, PLAYER};
	int				i;

	for (i = 0 ; i < NUM_SHAPES ; i++)
	{
		world_open ();
		ent_box (0, 5, 100, 16, 24, 40);
		FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
		w = view (0, 1);
		shape_x (shapes[i], &w, &clip);
		TEST_CHECK (fake_shapecall_count == 2);
		TEST_CHECK (fake_shapecalls[0].mask == CONTENTS_SOLID && fake_shapecalls[1].mask == CONTENTS_MONSTER);
		TEST_MSG ("shape %d", i);
	}
}

// a start in solid stays when a later, nearer entity stops the shape; an all solid answer ends the clip
static void test_shape_start_solid (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		bmins, bmaxs;
	int			first, i;

	for (i = 0 ; i < NUM_SHAPES ; i++)
	{
		world_open ();
		ent_box (0, 5, 0, 16, 24, 40);
		ent_box (1, 6, 100, 8, 8, 24);
		VectorSet (bmins, -16, -16, -24);
		VectorSet (bmaxs, 16, 16, 40);
		first = CM_HeadnodeForBox (bmins, bmaxs);
		FakeCM_ShapeAnswer (first, 0.9f, CONTENTS_MONSTER);
		FakeCM_ShapeSolid (first, false);
		VectorSet (bmins, -8, -8, -8);
		VectorSet (bmaxs, 8, 8, 24);
		FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.4f, CONTENTS_MONSTER);
		w = view (0, 2);
		t = shape_x (shapes[i], &w, &player_clip);
		TEST_CHECK (t.startsolid && !t.allsolid && t.fraction == 0.4f && t.ent == (struct edict_s *)&ents[1]);
		TEST_CHECK (fake_shapecall_count == 3);

		FakeCM_ShapeSolid (first, true);
		fake_shapecall_count = 0;
		t = shape_x (shapes[i], &w, &player_clip);
		TEST_CHECK (t.allsolid && t.fraction == 0 && t.ent == (struct edict_s *)&ents[0]);
		TEST_CHECK (fake_shapecall_count == 2);		// the map, then the box that holds the start: the next is not asked
		TEST_MSG ("shape %d", i);
	}
}

static void test_box_trace_takes_the_box_branch (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	w = view (0, 1);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.endpos[0] == 84 && t.ent == (struct edict_s *)&ents[0]);
	TEST_CHECK (fake_shapecall_count == 0);
}

// the drawn places of a view of the ring's last slot and its first, in the range's order: x of each, y 0, z 0
static const float	drawn[2 * 3] = { 60, 0, 0, 180, 0, 0 };

// a box entity in the ring's last slot, drawn nearer than its state, and one in the first, drawn farther: the box trace
// meets the first where it is drawn, and the second not at its state's place
static void test_drawn_origins_box_trace (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	ent_box (RING - 1, 5, 100, 16, 24, 40);
	ent_box (0, 6, 30, 8, 24, 40);
	w = view (RING - 1, 2);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[0] && t.endpos[0] == 22);		// the states' places
	w.origins = drawn;
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[RING - 1] && t.endpos[0] == 44);
}

// the oriented trace is given each entity's drawn place
static void test_drawn_origins_oriented_trace (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};

	world_open ();
	ent_box (RING - 1, 5, 100, 16, 24, 40);
	ent_box (0, 6, 30, 16, 24, 40);
	FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
	w = view (RING - 1, 2);
	w.origins = drawn;
	t = shape_x (&turned_shape, &w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[RING - 1]);
	TEST_CHECK (fake_shapecall_count == 3);		// the map, then the two boxes in the range's order
	TEST_CHECK (fake_shapecalls[1].transformed && fake_shapecalls[1].origin[0] == 60
		&& fake_shapecalls[1].origin[1] == 0);
	TEST_CHECK (fake_shapecalls[2].transformed && fake_shapecalls[2].origin[0] == 180
		&& fake_shapecalls[2].origin[1] == 0);
}

// the see-through trace passes an alpha entity where it is drawn and stops at the solid one where it is drawn
static void test_drawn_origins_through_alpha (void)
{
	cl_world_t	w;
	trace_t		t;
	const float	places[2 * 3] = { 60, 0, 0, 120, 0, 0 };

	world_open ();
	ent_box (RING - 1, 5, 100, 8, 24, 40);
	ents[RING - 1].renderfx2 = RF2_SURF_ALPHA;
	ent_box (0, 6, 30, 8, 24, 40);
	w = view (RING - 1, 2);
	t = alpha_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[0] && t.endpos[0] == 22);		// the states' places
	w.origins = places;
	t = alpha_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[0] && t.endpos[0] == 112);
}

// the contents of a point are the inline model's where it is drawn, not at its state's place
static void test_drawn_origins_point_contents (void)
{
	cl_world_t	w;
	vec3_t		at_state = {50, 0, 0}, at_drawn = {180, 0, 0};

	world_open ();
	ent_box (RING - 1, 5, 100, 16, 24, 40);
	ent_model (0, 7, 50, 8, CONTENTS_WATER);
	w = view (RING - 1, 2);
	TEST_CHECK (CL_WorldPointContents (&w, at_state) == CONTENTS_WATER);
	w.origins = drawn;
	TEST_CHECK (CL_WorldPointContents (&w, at_drawn) == CONTENTS_WATER);
	TEST_CHECK (CL_WorldPointContents (&w, at_state) == 0);
}

// each slot's own shape, the view's shapes when a case gives it
static cmentshape_t	ent_shapes[RING];

static const vec3_t	eshape_mins = {-32, -8, -12}, eshape_maxs = {32, 8, 20};		// a long, narrow box
static const vec3_t	eball_mins = {-4, -12, -12}, eball_maxs = {20, 12, 12};		// a ball of radius 12 about (8, 0, 0)

// the entity in slot has its own shape of this kind and mins..maxs; the view gets the shapes
static void ent_shape (cl_world_t *w, int slot, int kind, const vec3_t mins, const vec3_t maxs)
{
	ent_shapes[slot].kind = kind;
	VectorCopy (mins, ent_shapes[slot].mins);
	VectorCopy (maxs, ent_shapes[slot].maxs);
	w->shapes = ent_shapes;
}

static qboolean same_vec (const vec3_t a, const vec3_t b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

static void eshape_open (void)
{
	world_open ();
	memset (ent_shapes, 0, sizeof(ent_shapes));
}

// the call is CM_EntityShapeTrace's against the slot's shape at origin x, y 0, z 0 and the slot's angles, under mask
static qboolean is_entity_call (const fake_shapecall_t *call, int slot, float x, int mask)
{
	const cmentshape_t	*e = &ent_shapes[slot];
	vec3_t				origin = {x, 0, 0};

	return call->transformed && call->headnode == -1 && call->entity.kind == e->kind
		&& same_vec (call->entity.mins, e->mins) && same_vec (call->entity.maxs, e->maxs)
		&& same_vec (call->origin, origin) && same_vec (call->angles, ents[slot].angles) && call->mask == mask;
}

// the mover of the call is the box mins..maxs, upright
static qboolean is_upright (const fake_shapecall_t *call, const vec3_t mins, const vec3_t maxs)
{
	int		i;

	if (call->sphere)
		return false;
	for (i = 0 ; i < 3 ; i++)
	{
		if (call->box.axis[i][0] != (i == 0) || call->box.axis[i][1] != (i == 1) || call->box.axis[i][2] != (i == 2))
			return false;
	}
	return same_vec (call->box.mins, mins) && same_vec (call->box.maxs, maxs);
}

// one target: a point and an upright box (CL_WorldTrace), the turned box and the sphere (CL_WorldShapeTrace) each make one
// CM_EntityShapeTrace call with the mover, the entity's shape, origin and angles and the entities' mask, and the packed box
// is never made; the answer is the entity's
static void eshape_target (int kind, const vec3_t mins, const vec3_t maxs)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		start = {0, 0, 0}, end = {200, 0, 0}, none = {0, 0, 0}, bmins = {-16, -16, -24}, bmaxs = {16, 16, 32};
	vec3_t		at = {100, 0, 0};
	cl_clip_t	clip = {CONTENTS_SOLID, CONTENTS_MONSTER, PLAYER};
	int			mover;

	for (mover = 0 ; mover < 2 + NUM_SHAPES ; mover++)
	{
		eshape_open ();
		ent_box (0, 5, 100, 16, 24, 40);
		VectorSet (ents[0].angles, 10, 30, 20);
		w = view (0, 1);
		ent_shape (&w, 0, kind, mins, maxs);
		FakeCM_EntityShapeAnswer (at, 0.25f, CONTENTS_MONSTER);
		if (mover == 0)
			t = CL_WorldTrace (&w, start, none, none, end, &clip);
		else if (mover == 1)
			t = CL_WorldTrace (&w, start, bmins, bmaxs, end, &clip);
		else
			t = shape_x (shapes[mover - 2], &w, &clip);

		TEST_CHECK (t.fraction == 0.25f && t.endpos[0] == 50 && t.ent == (struct edict_s *)&ents[0]);
		TEST_CHECK (t.contents == CONTENTS_MONSTER);
		TEST_CHECK (fake_shapecall_count == (mover < 2 ? 1 : 2));		// a shape trace asks the map first
		TEST_CHECK (is_entity_call (&fake_shapecalls[fake_shapecall_count - 1], 0, 100, CONTENTS_MONSTER));
		if (mover == 0)
			TEST_CHECK (is_upright (&fake_shapecalls[0], none, none));
		else if (mover == 1)
			TEST_CHECK (is_upright (&fake_shapecalls[0], bmins, bmaxs));
		else
			TEST_CHECK (is_shape (&fake_shapecalls[1], shapes[mover - 2]));
		TEST_CHECK (same_vec (fake_box_mins, vec3_origin) && same_vec (fake_box_maxs, vec3_origin));
		TEST_MSG ("kind %d, mover %d", kind, mover);
	}
}

static void test_eshape_target_turned_box (void)
{
	eshape_target (CM_ENTSHAPE_BOX, eshape_mins, eshape_maxs);
}

static void test_eshape_target_ball (void)
{
	eshape_target (CM_ENTSHAPE_BALL, eball_mins, eball_maxs);
}

// a packed solid of 0 is never asked, shape or not; 31 is its inline model, turned by its angles, whatever its shape
static void test_eshape_ignored_by_solid (void)
{
	cl_world_t	w;
	trace_t		t;
	int			i;

	eshape_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	ents[0].solid = 0;
	w = view (0, 1);
	ent_shape (&w, 0, CM_ENTSHAPE_BOX, eshape_mins, eshape_maxs);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 1 && t.ent == NULL && fake_shapecall_count == 0);

	for (i = 0 ; i < NUM_SHAPES ; i++)
	{
		eshape_open ();
		ent_model (0, 7, 50, 8, CONTENTS_SOLID);
		ents[0].angles[1] = 90;
		w = view (0, 1);
		ent_shape (&w, 0, CM_ENTSHAPE_BALL, eball_mins, eball_maxs);
		t = trace_x (&w, &player_clip);
		TEST_CHECK (t.fraction == 0.21f && t.ent == (struct edict_s *)&ents[0] && fake_shapecall_count == 0);

		FakeCM_ShapeAnswer (models[1].headnode, 0.2f, CONTENTS_SOLID);
		t = shape_x (shapes[i], &w, &player_clip);
		TEST_CHECK (t.fraction == 0.2f && t.ent == (struct edict_s *)&ents[0]);
		TEST_CHECK (fake_shapecall_count == 2 && fake_shapecalls[1].headnode == models[1].headnode);
		TEST_CHECK (fake_shapecalls[1].angles[1] == 90 && fake_shapecalls[1].entity.kind == CM_ENTSHAPE_NONE);
		TEST_MSG ("shape %d", i);
	}
}

// angles that are not finite: the entity is its packed box, upright
static void test_eshape_angles_not_finite (void)
{
	const float	bad[] = { NAN, INFINITY, -INFINITY };
	cl_world_t	w;
	trace_t		t;
	vec3_t		at = {100, 0, 0};
	int			i, axis;

	for (i = 0 ; i < (int)(sizeof(bad) / sizeof(bad[0])) ; i++)
	{
		for (axis = 0 ; axis < 3 ; axis++)
		{
			eshape_open ();
			ent_box (0, 5, 100, 16, 24, 40);
			ents[0].angles[axis] = bad[i];
			w = view (0, 1);
			ent_shape (&w, 0, CM_ENTSHAPE_BOX, eshape_mins, eshape_maxs);
			FakeCM_EntityShapeAnswer (at, 0.1f, CONTENTS_MONSTER);
			t = trace_x (&w, &player_clip);
			TEST_CHECK (t.endpos[0] == 84 && t.ent == (struct edict_s *)&ents[0] && fake_shapecall_count == 0);
			TEST_CHECK (fake_box_maxs[0] == 16 && fake_box_mins[2] == -24 && fake_box_maxs[2] == 40);
			TEST_MSG ("value %d, angle %d", i, axis);
		}
	}
}

// the same call: the same head node, entity, mover, sweep and mask
static qboolean same_shapecall (const fake_shapecall_t *a, const fake_shapecall_t *b)
{
	return a->transformed == b->transformed && a->headnode == b->headnode && a->entity.kind == b->entity.kind
		&& same_vec (a->origin, b->origin) && same_vec (a->angles, b->angles) && a->sphere == b->sphere
		&& a->radius == b->radius && same_vec (a->box.mins, b->box.mins) && same_vec (a->box.maxs, b->box.maxs)
		&& same_vec (a->start, b->start) && same_vec (a->end, b->end) && a->mask == b->mask;
}

// a view without shapes and a view whose every shape is none give the same calls and answers
static void test_eshape_none_is_the_hull (void)
{
	cl_world_t			w;
	trace_t				t[2][2 + NUM_SHAPES];
	fake_shapecall_t	calls[2][FAKE_MAX_SHAPECALLS];
	int					counts[2], with, k;
	vec3_t				bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};

	for (with = 0 ; with < 2 ; with++)
	{
		eshape_open ();
		ent_box (0, 5, 100, 16, 24, 40);
		VectorSet (ents[0].angles, 10, 30, 20);
		ent_model (1, 7, 150, 8, CONTENTS_SOLID);
		FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.6f, CONTENTS_MONSTER);
		FakeCM_ShapeAnswer (models[1].headnode, 0.3f, CONTENTS_SOLID);
		w = view (0, 2);
		if (with)
			w.shapes = ent_shapes;		// every kind none
		t[with][0] = trace_x (&w, &player_clip);
		t[with][1] = alpha_x (&w, &player_clip);
		for (k = 0 ; k < NUM_SHAPES ; k++)
			t[with][2 + k] = shape_x (shapes[k], &w, &player_clip);
		counts[with] = fake_shapecall_count;
		memcpy (calls[with], fake_shapecalls, sizeof(fake_shapecalls));
	}

	TEST_CHECK (counts[0] == counts[1] && counts[0] == 2 * (1 + 2));		// each shape trace: the map, the box, the model
	for (k = 0 ; k < counts[0] ; k++)
		TEST_CHECK (same_shapecall (&calls[0][k], &calls[1][k]));
	for (k = 0 ; k < 2 + NUM_SHAPES ; k++)
	{
		TEST_CHECK (t[0][k].fraction == t[1][k].fraction && same_vec (t[0][k].endpos, t[1][k].endpos));
		TEST_CHECK (t[0][k].ent == t[1][k].ent && t[0][k].contents == t[1][k].contents);
		TEST_CHECK (same_vec (t[0][k].plane.normal, t[1][k].plane.normal));
		TEST_CHECK (t[0][k].startsolid == t[1][k].startsolid && t[0][k].allsolid == t[1][k].allsolid);
		TEST_MSG ("trace %d", k);
	}
}

// a shape in the ring's last slot and one in its first: each is read from its own slot and met where it is drawn
static void test_eshape_drawn_origins (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		at = {60, 0, 0};

	eshape_open ();
	ent_box (RING - 1, 5, 100, 16, 24, 40);
	ent_box (0, 6, 30, 8, 24, 40);
	w = view (RING - 1, 2);
	ent_shape (&w, RING - 1, CM_ENTSHAPE_BOX, eshape_mins, eshape_maxs);
	ent_shape (&w, 0, CM_ENTSHAPE_BALL, eball_mins, eball_maxs);
	w.origins = drawn;
	FakeCM_EntityShapeAnswer (at, 0.25f, CONTENTS_MONSTER);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[RING - 1] && t.fraction == 0.25f);
	TEST_CHECK (fake_shapecall_count == 2);
	TEST_CHECK (is_entity_call (&fake_shapecalls[0], RING - 1, 60, MASK_PLAYERSOLID));
	TEST_CHECK (is_entity_call (&fake_shapecalls[1], 0, 180, MASK_PLAYERSOLID));
}

// the see-through trace passes a shaped entity drawn with alpha surfaces and stops at the shaped solid one behind it
static void test_eshape_through_alpha (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		at_alpha = {50, 0, 0}, at_solid = {120, 0, 0};

	eshape_open ();
	ent_box (0, 5, 50, 8, 24, 40);
	ents[0].renderfx2 = RF2_SURF_ALPHA;
	ent_box (1, 6, 120, 8, 24, 40);
	w = view (0, 2);
	ent_shape (&w, 0, CM_ENTSHAPE_BOX, eshape_mins, eshape_maxs);
	ent_shape (&w, 1, CM_ENTSHAPE_BALL, eball_mins, eball_maxs);
	FakeCM_EntityShapeAnswer (at_alpha, 0.25f, CONTENTS_MONSTER);
	FakeCM_EntityShapeAnswer (at_solid, 0.6f, CONTENTS_MONSTER);
	t = trace_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[0] && t.fraction == 0.25f);

	fake_shapecall_count = 0;
	t = alpha_x (&w, &player_clip);
	TEST_CHECK (t.ent == (struct edict_s *)&ents[1] && t.fraction == 0.6f);
	TEST_CHECK (fake_shapecall_count == 3);		// both, then the solid one alone
	TEST_CHECK (is_entity_call (&fake_shapecalls[0], 0, 50, MASK_PLAYERSOLID));
	TEST_CHECK (is_entity_call (&fake_shapecalls[1], 1, 120, MASK_PLAYERSOLID));
	TEST_CHECK (is_entity_call (&fake_shapecalls[2], 1, 120, MASK_PLAYERSOLID));
}

TEST_LIST = {
	{ "map_only_hit", test_map_only_hit },
	{ "no_hit_leaves_the_trace_alone", test_no_hit_leaves_the_trace_alone },
	{ "inline_model_nearer_than_the_wall", test_inline_model_nearer_than_the_wall },
	{ "inline_model_behind_the_wall_is_not_hit", test_inline_model_behind_the_wall_is_not_hit },
	{ "missing_model_is_skipped", test_missing_model_is_skipped },
	{ "packed_box_entity", test_packed_box_entity },
	{ "entity_that_is_not_solid_is_skipped", test_entity_that_is_not_solid_is_skipped },
	{ "ignore_leaves_the_player_out", test_ignore_leaves_the_player_out },
	{ "the_masks_are_separate", test_the_masks_are_separate },
	{ "start_solid_stays_when_a_later_entity_is_nearer", test_start_solid_stays_when_a_later_entity_is_nearer },
	{ "all_solid_ends_the_clip", test_all_solid_ends_the_clip },
	{ "alpha_entity_is_passed", test_alpha_entity_is_passed },
	{ "alpha_entity_alone_lets_the_trace_through", test_alpha_entity_alone_lets_the_trace_through },
	{ "alpha_stops_at_the_ninth", test_alpha_stops_at_the_ninth },
	{ "the_entities_are_not_written", test_the_entities_are_not_written },
	{ "point_contents", test_point_contents },
	{ "point_contents_adds_the_map_and_the_model", test_point_contents_adds_the_map_and_the_model },
	{ "point_contents_skips_boxes", test_point_contents_skips_boxes },
	{ "flame_walks_through_a_see_through_brush", test_flame_walks_through_a_see_through_brush },
	{ "flame_through_a_see_through_brush_to_the_end", test_flame_through_a_see_through_brush_to_the_end },
	{ "flame_brush_at_the_end", test_flame_brush_at_the_end },
	{ "flame_trace_of_no_length", test_flame_trace_of_no_length },
	{ "point_contents_missing_model", test_point_contents_missing_model },
	{ "ring_wrap", test_ring_wrap },
	{ "shape_map_hit", test_shape_map_hit },
	{ "shape_box_entity", test_shape_box_entity },
	{ "shape_brush_model_angles", test_shape_brush_model_angles },
	{ "shape_ignore_leaves_the_player_out", test_shape_ignore_leaves_the_player_out },
	{ "shape_nearest_wins", test_shape_nearest_wins },
	{ "shape_masks_are_separate", test_shape_masks_are_separate },
	{ "shape_start_solid", test_shape_start_solid },
	{ "box_trace_takes_the_box_branch", test_box_trace_takes_the_box_branch },
	{ "drawn_origins_box_trace", test_drawn_origins_box_trace },
	{ "drawn_origins_oriented_trace", test_drawn_origins_oriented_trace },
	{ "drawn_origins_through_alpha", test_drawn_origins_through_alpha },
	{ "drawn_origins_point_contents", test_drawn_origins_point_contents },
	{ "eshape_target_turned_box", test_eshape_target_turned_box },
	{ "eshape_target_ball", test_eshape_target_ball },
	{ "eshape_ignored_by_solid", test_eshape_ignored_by_solid },
	{ "eshape_angles_not_finite", test_eshape_angles_not_finite },
	{ "eshape_none_is_the_hull", test_eshape_none_is_the_hull },
	{ "eshape_drawn_origins", test_eshape_drawn_origins },
	{ "eshape_through_alpha", test_eshape_through_alpha },
	{ NULL, NULL }
};
