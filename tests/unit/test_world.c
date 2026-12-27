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
// Partitions of CL_WorldShapeTrace for a turned box (the oriented_* cases) and for a sphere (the sphere_* cases, which
// repeat them and add the start in solid); the shaped calls of fakes_cm.c record what they are given and answer from
// a table:
//
//   what is hit            partition                               representative input                               case
//   the map                a hit, a miss                           an answer for head node 0                          oriented_map_hit
//   a box entity           the packed box, upright                 head node of its bounds, origin, no angles        oriented_box_entity
//   a brush model          the entity's origin and angles          angles {0, 90, 0}                                  oriented_brush_model_angles
//   the local player       left out, as the box trace does         an entity numbered ignore                          oriented_ignore_leaves_the_player_out
//   several                the nearest, in any order               map 0.5, box 0.25, model 0.75                      oriented_nearest_wins
//   the two masks          the map's and the entities'             different masks                                    oriented_masks_are_separate
//   a start in solid       kept when a nearer entity stops the sphere;    a box holding the start, then a nearer one        sphere_start_solid
//                          all solid ends the clip
//   the shape given        a sphere: no box, the radius's bits, a radius  radius 20.5 and 0                                  sphere_map_hit
//                          of 0 included; each entity's call has it too
//   CL_WorldTrace          the box branch                          a box entity                                       box_trace_takes_the_box_branch
//   the entities' places   their states' (origins NULL), or the    drawn places in the range's order, across the      drawn_origins_*
//                          view's origins                          ring's end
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

// a sweep along x from 0 to 200 of the box turned
static trace_t oriented_x (const cl_world_t *w, const cl_clip_t *clip)
{
	vec3_t	start = {0, 0, 0}, end = {200, 0, 0};

	return CL_WorldShapeTrace (w, start, end, &turned_shape, clip);
}

static void test_oriented_map_hit (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	FakeCM_ShapeAnswer (0, 0.5f, CONTENTS_SOLID);
	w = view (0, 0);
	t = oriented_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 0.5f && t.endpos[0] == 100 && t.ent == (struct edict_s *)1);
	TEST_CHECK (fake_shapecall_count == 1);
	TEST_CHECK (!fake_shapecalls[0].transformed && fake_shapecalls[0].headnode == 0);
	TEST_CHECK (fake_shapecalls[0].mask == MASK_PLAYERSOLID);
	TEST_CHECK (is_turned (&fake_shapecalls[0].box));
	TEST_CHECK (fake_shapecalls[0].start[0] == 0 && fake_shapecalls[0].end[0] == 200);

	world_open ();
	w = view (0, 0);
	t = oriented_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 1 && t.ent == NULL);
}

static void test_oriented_box_entity (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};
	int			headnode;

	world_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	ents[0].angles[1] = 45;
	headnode = CM_HeadnodeForBox (bmins, bmaxs);
	FakeCM_ShapeAnswer (headnode, 0.25f, CONTENTS_MONSTER);
	w = view (0, 1);
	t = oriented_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 0.25f && t.ent == (struct edict_s *)&ents[0]);
	TEST_CHECK (fake_shapecall_count == 2);		// the map, then the box
	TEST_CHECK (fake_shapecalls[1].transformed && fake_shapecalls[1].headnode == headnode);
	TEST_CHECK (fake_shapecalls[1].origin[0] == 100);
	TEST_CHECK (VectorCompare (fake_shapecalls[1].angles, vec3_origin));
	TEST_CHECK (is_turned (&fake_shapecalls[1].box));
}

static void test_oriented_brush_model_angles (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	ent_model (0, 7, 50, 8, CONTENTS_SOLID);
	ents[0].angles[1] = 90;
	FakeCM_ShapeAnswer (models[1].headnode, 0.2f, CONTENTS_SOLID);
	w = view (0, 1);
	t = oriented_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 0.2f && t.ent == (struct edict_s *)&ents[0]);
	TEST_CHECK (fake_shapecall_count == 2);
	TEST_CHECK (fake_shapecalls[1].transformed && fake_shapecalls[1].headnode == models[1].headnode);
	TEST_CHECK (fake_shapecalls[1].origin[0] == 50);
	TEST_CHECK (fake_shapecalls[1].angles[0] == 0 && fake_shapecalls[1].angles[1] == 90
		&& fake_shapecalls[1].angles[2] == 0);
}

static void test_oriented_ignore_leaves_the_player_out (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};

	world_open ();
	ent_box (0, PLAYER, 100, 16, 24, 40);
	FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
	w = view (0, 1);
	t = oriented_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 1 && t.ent == NULL);
	TEST_CHECK (fake_shapecall_count == 1);		// the map only
}

static void test_oriented_nearest_wins (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};

	world_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	ent_model (1, 7, 150, 8, CONTENTS_SOLID);
	FakeCM_ShapeAnswer (0, 0.5f, CONTENTS_SOLID);
	FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
	FakeCM_ShapeAnswer (models[1].headnode, 0.75f, CONTENTS_SOLID);
	w = view (0, 2);
	t = oriented_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 0.25f && t.ent == (struct edict_s *)&ents[0]);
	TEST_CHECK (fake_shapecall_count == 3);

	world_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	FakeCM_ShapeAnswer (0, 0.1f, CONTENTS_SOLID);
	FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
	w = view (0, 1);
	t = oriented_x (&w, &player_clip);
	TEST_CHECK (t.fraction == 0.1f && t.ent == (struct edict_s *)1);
}

static void test_oriented_masks_are_separate (void)
{
	cl_world_t		w;
	vec3_t			bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};
	cl_clip_t		clip = {CONTENTS_SOLID, CONTENTS_MONSTER, PLAYER};

	world_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
	w = view (0, 1);
	oriented_x (&w, &clip);
	TEST_CHECK (fake_shapecall_count == 2);
	TEST_CHECK (fake_shapecalls[0].mask == CONTENTS_SOLID && fake_shapecalls[1].mask == CONTENTS_MONSTER);
}

static const cmshape_t	ball = { NULL, 20.5f };
static const cmshape_t	point_ball = { NULL, 0 };

// the call was given the sphere of shape: no box, and the radius's bits
static qboolean is_sphere (const fake_shapecall_t *call, const cmshape_t *shape)
{
	uint32_t	given, want;

	memcpy (&given, &call->radius, sizeof (given));
	memcpy (&want, &shape->radius, sizeof (want));
	return call->sphere && given == want;
}

// a sweep along x from 0 to 200 of a sphere
static trace_t sphere_x (const cmshape_t *shape, const cl_world_t *w, const cl_clip_t *clip)
{
	vec3_t	start = {0, 0, 0}, end = {200, 0, 0};

	return CL_WorldShapeTrace (w, start, end, shape, clip);
}

static void test_sphere_map_hit (void)
{
	const cmshape_t	*shapes[2] = { &ball, &point_ball };
	cl_world_t		w;
	trace_t			t;
	int				i;

	for (i = 0 ; i < 2 ; i++)
	{
		world_open ();
		FakeCM_ShapeAnswer (0, 0.5f, CONTENTS_SOLID);
		w = view (0, 0);
		t = sphere_x (shapes[i], &w, &player_clip);
		TEST_CHECK (t.fraction == 0.5f && t.endpos[0] == 100 && t.ent == (struct edict_s *)1);
		TEST_CHECK (fake_shapecall_count == 1);
		TEST_CHECK (!fake_shapecalls[0].transformed && fake_shapecalls[0].headnode == 0);
		TEST_CHECK (fake_shapecalls[0].mask == MASK_PLAYERSOLID);
		TEST_CHECK (is_sphere (&fake_shapecalls[0], shapes[i]));
		TEST_CHECK (fake_shapecalls[0].start[0] == 0 && fake_shapecalls[0].end[0] == 200);

		world_open ();
		w = view (0, 0);
		t = sphere_x (shapes[i], &w, &player_clip);
		TEST_CHECK (t.fraction == 1 && t.ent == NULL);
		TEST_MSG ("shape %d", i);
	}
}

static void test_sphere_box_entity (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};
	int			headnode;

	world_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	ents[0].angles[1] = 45;
	headnode = CM_HeadnodeForBox (bmins, bmaxs);
	FakeCM_ShapeAnswer (headnode, 0.25f, CONTENTS_MONSTER);
	w = view (0, 1);
	t = sphere_x (&ball, &w, &player_clip);
	TEST_CHECK (t.fraction == 0.25f && t.ent == (struct edict_s *)&ents[0]);
	TEST_CHECK (fake_shapecall_count == 2);		// the map, then the box
	TEST_CHECK (fake_shapecalls[1].transformed && fake_shapecalls[1].headnode == headnode);
	TEST_CHECK (fake_shapecalls[1].origin[0] == 100);
	TEST_CHECK (VectorCompare (fake_shapecalls[1].angles, vec3_origin));		// boxes are not turned
	TEST_CHECK (is_sphere (&fake_shapecalls[1], &ball));
}

static void test_sphere_brush_model_angles (void)
{
	cl_world_t	w;
	trace_t		t;

	world_open ();
	ent_model (0, 7, 50, 8, CONTENTS_SOLID);
	ents[0].angles[1] = 90;
	FakeCM_ShapeAnswer (models[1].headnode, 0.2f, CONTENTS_SOLID);
	w = view (0, 1);
	t = sphere_x (&ball, &w, &player_clip);
	TEST_CHECK (t.fraction == 0.2f && t.ent == (struct edict_s *)&ents[0]);
	TEST_CHECK (fake_shapecall_count == 2);
	TEST_CHECK (fake_shapecalls[1].transformed && fake_shapecalls[1].headnode == models[1].headnode);
	TEST_CHECK (fake_shapecalls[1].origin[0] == 50);
	TEST_CHECK (fake_shapecalls[1].angles[0] == 0 && fake_shapecalls[1].angles[1] == 90
		&& fake_shapecalls[1].angles[2] == 0);
	TEST_CHECK (is_sphere (&fake_shapecalls[1], &ball));
}

static void test_sphere_ignore_leaves_the_player_out (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};

	world_open ();
	ent_box (0, PLAYER, 100, 16, 24, 40);
	FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
	w = view (0, 1);
	t = sphere_x (&ball, &w, &player_clip);
	TEST_CHECK (t.fraction == 1 && t.ent == NULL);
	TEST_CHECK (fake_shapecall_count == 1);		// the map only
}

static void test_sphere_nearest_wins (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};

	world_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	ent_model (1, 7, 150, 8, CONTENTS_SOLID);
	FakeCM_ShapeAnswer (0, 0.5f, CONTENTS_SOLID);
	FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
	FakeCM_ShapeAnswer (models[1].headnode, 0.75f, CONTENTS_SOLID);
	w = view (0, 2);
	t = sphere_x (&ball, &w, &player_clip);
	TEST_CHECK (t.fraction == 0.25f && t.ent == (struct edict_s *)&ents[0]);
	TEST_CHECK (fake_shapecall_count == 3);

	world_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	FakeCM_ShapeAnswer (0, 0.1f, CONTENTS_SOLID);
	FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
	w = view (0, 1);
	t = sphere_x (&ball, &w, &player_clip);
	TEST_CHECK (t.fraction == 0.1f && t.ent == (struct edict_s *)1);
}

static void test_sphere_masks_are_separate (void)
{
	cl_world_t		w;
	vec3_t			bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};
	cl_clip_t		clip = {CONTENTS_SOLID, CONTENTS_MONSTER, PLAYER};

	world_open ();
	ent_box (0, 5, 100, 16, 24, 40);
	FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.25f, CONTENTS_MONSTER);
	w = view (0, 1);
	sphere_x (&ball, &w, &clip);
	TEST_CHECK (fake_shapecall_count == 2);
	TEST_CHECK (fake_shapecalls[0].mask == CONTENTS_SOLID && fake_shapecalls[1].mask == CONTENTS_MONSTER);
}

// a start in solid stays when a later, nearer entity stops the sphere; an all solid answer ends the clip
static void test_sphere_start_solid (void)
{
	cl_world_t	w;
	trace_t		t;
	vec3_t		bmins = {-16, -16, -24}, bmaxs = {16, 16, 40};
	int			first;

	world_open ();
	ent_box (0, 5, 0, 16, 24, 40);
	ent_box (1, 6, 100, 8, 8, 24);
	first = CM_HeadnodeForBox (bmins, bmaxs);
	FakeCM_ShapeAnswer (first, 0.9f, CONTENTS_MONSTER);
	FakeCM_ShapeSolid (first, false);
	bmins[0] = bmins[1] = bmins[2] = -8;
	bmaxs[0] = bmaxs[1] = 8;
	bmaxs[2] = 24;
	FakeCM_ShapeAnswer (CM_HeadnodeForBox (bmins, bmaxs), 0.4f, CONTENTS_MONSTER);
	w = view (0, 2);
	t = sphere_x (&ball, &w, &player_clip);
	TEST_CHECK (t.startsolid && !t.allsolid && t.fraction == 0.4f && t.ent == (struct edict_s *)&ents[1]);
	TEST_CHECK (fake_shapecall_count == 3);

	FakeCM_ShapeSolid (first, true);
	fake_shapecall_count = 0;
	t = sphere_x (&ball, &w, &player_clip);
	TEST_CHECK (t.allsolid && t.fraction == 0 && t.ent == (struct edict_s *)&ents[0]);
	TEST_CHECK (fake_shapecall_count == 2);		// the map, then the box that holds the start: the next is not asked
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
	t = oriented_x (&w, &player_clip);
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
	{ "oriented_map_hit", test_oriented_map_hit },
	{ "oriented_box_entity", test_oriented_box_entity },
	{ "oriented_brush_model_angles", test_oriented_brush_model_angles },
	{ "oriented_ignore_leaves_the_player_out", test_oriented_ignore_leaves_the_player_out },
	{ "oriented_nearest_wins", test_oriented_nearest_wins },
	{ "oriented_masks_are_separate", test_oriented_masks_are_separate },
	{ "sphere_map_hit", test_sphere_map_hit },
	{ "sphere_box_entity", test_sphere_box_entity },
	{ "sphere_brush_model_angles", test_sphere_brush_model_angles },
	{ "sphere_ignore_leaves_the_player_out", test_sphere_ignore_leaves_the_player_out },
	{ "sphere_nearest_wins", test_sphere_nearest_wins },
	{ "sphere_masks_are_separate", test_sphere_masks_are_separate },
	{ "sphere_start_solid", test_sphere_start_solid },
	{ "box_trace_takes_the_box_branch", test_box_trace_takes_the_box_branch },
	{ "drawn_origins_box_trace", test_drawn_origins_box_trace },
	{ "drawn_origins_oriented_trace", test_drawn_origins_oriented_trace },
	{ "drawn_origins_through_alpha", test_drawn_origins_through_alpha },
	{ "drawn_origins_point_contents", test_drawn_origins_point_contents },
	{ NULL, NULL }
};
