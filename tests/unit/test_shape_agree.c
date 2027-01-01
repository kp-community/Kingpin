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
// unit tests that the two worlds of a movement module's shaped traces agree, for a turned box, a sphere and (though no
// module can sweep one yet) a capsule: the server's (server/sv_world.c, SV_MoveShapeTrace) and the client's
// (client/cl_world.c, CL_WorldShapeTrace with the clip CL_PMShapeTrace makes). One world is built twice, as server
// edicts linked into the server's area grid and as the snapshot of the same entities (their entity states as the server
// linked them, so the packed boxes are the server's), and a query is made on each over the collision model of
// fakes_cm.c, which records every call and answers from a table
//
// What the two sides share and this test therefore checks: the same set of collision calls (each entity once, the same
// head node, origin, angles, shape, sweep and mask) and the same answer. What they do not share (kp_trace has the same
// differences): the server's owner rules, which no entity here uses, its early return when the map blocks at once, and
// its area grid, which asks only the entities within the shape's bounds (the client asks every solid entity)
//
// Partitions (what the query meets, what is checked, case):
//
//   the shape              a turned box, a sphere (radius 20.5), a        every case below, once for each shape         all
//                          capsule (radius 20.5)
//   entities               map nearest, the other player nearest, a box    four answers in four orders                   agree_nearest
//                          nearest, the brush model nearest, nothing hit
//   the mover              left out on both sides                          the mover's entity in the world, not called   agree_nearest
//   the map blocks at once the server stops, the client does not           map answer at fraction 0                      server_stops_when_the_map_blocks
//   no player's step       no entity box, the brush model still            mover -1                                      server_no_player_clips_no_boxes
//   a mover out of range   the same as no player's step                    maxclients, far above, below -1               server_mover_out_of_range
//                          slot 7, the top one in range, is a player      mover 7                                       server_top_slot_is_a_player
//   a box beside the line  inside the shape's reach: both call it         centre 28 off the line, face at 20 (the turned box
//                                                                          reaches 22.4, the sphere 20.5, the capsule     agree_nearest (the last two queries)
//                                                                          23.5)
//                          the server's bounds are the radius's           radius 17 (not asked), 18 (asked)              server_sphere_bounds_are_the_radius
//                          a capsule's: the ends' with the radius         ends 10 apart on y, radius 7 (not asked), 8    server_capsule_bounds_are_the_ends
//                                                                          (asked)
//   a rider's head         a small sphere above the mover's box never     the other player's box above the mover:        head_above_the_movers_box
//                          asks for it and meets the player above         the token names that entity
//   a box the sweep starts in  the box's answer wins on both sides       starts in solid: every call; all in solid: the  agree_start_solid
//                                                                          answer (each side stops at its next entity)
//
// An entity's own shape (the eshape_* cases): the box entity on the line is given a turned box, a ball or a capsule on
// both sides, the server's through its store (SV_SetEntityShape, then linked again, as the game's table does) and the
// client's in the view's shapes beside the snapshot, at angles {10, 30, 20}. Both sides make the same
// CM_EntityShapeTrace calls (origin, angles, the entity's shape, the mover, the mask) and give the same answer.
//
//   the mover              a point, an upright box (SV_Trace against      the shape nearest, missed, the sweep         eshape_agree_upright
//                          CL_WorldTrace: gi.trace's and Pmove's path)     starting in it
//                          a turned box, a sphere, a capsule              the same                                     eshape_agree_shaped
//                          (SV_MoveShapeTrace against CL_WorldShapeTrace:
//                          the module's path)
// The collision model is the fake's: the geometry of a capsule is cmodel.c's, tested by unit.cmentshape. Here both
// sides must make the same calls with the same record.
#include "acutest.h"
#include "fakes.h"
#include "fakes_cm.h"
#include "../../server/server.h"
#include "../../client/cl_world.h"

// the server's state sv_world.c reads, and the engine services it calls that fakes.c and fakes_cm.c do not give
server_t		sv;
game_export_t	*ge;
cvar_t			*maxclients;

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

enum { E_WORLD, E_MOVER, E_OTHER, E_BOX, E_MODEL, E_SIDE, E_COUNT };		// the edict of each entity: the mover is client slot 0

#define MODEL_INDEX		2		// the brush model's inline model (1 is the map's)

static edict_t			edicts[1 + 8];		// the world and the 8 slots (maxclients), which hold the entities after them too
static game_export_t	game;
static cvar_t			maxclients_cvar;
static cmodel_t			map_model, brush_model;
static cmodel_t			*models[MODEL_INDEX + 1];	// sv.models: none, the map's and the brush model's
static entity_state_t	snapshot[E_COUNT];		// the ring: the solid entities' states, in edict order
static cmentshape_t		snapshot_shapes[E_COUNT];	// each one's shape, beside the ring
static cl_world_t		view;

// what the answer table holds for each head node of a query: a fraction below 1, or 1 for a miss
typedef struct
{
	float	map, other, box, model;
	float	start_x, end_x;
	int		mover;
	float	side;		// the box beside the sweep, at 20 to 36 on y: inside the turned box's reach (22.4), outside 16
} query_t;

static const cmobox_t	box_turned = { { { 0.8f, 0.6f, 0 }, { -0.6f, 0.8f, 0 }, { 0, 0, 1 } }, { -16, -16, -24 }, { 16, 16, 32 } };
static const cmshape_t	shape_turned = { &box_turned, 0 };
static const cmshape_t	shape_ball = { NULL, 20.5f };
static const cmsegment_t	capsule_ends = { { -14, 3, -6 }, { 22, -7, 10 } };
static const cmshape_t	shape_capsule = { NULL, 20.5f, &capsule_ends };
static const cmshape_t	*const shapes[] = { &shape_turned, &shape_ball, &shape_capsule };
#define NUM_SHAPES	((int)(sizeof(shapes) / sizeof(shapes[0])))

static const cmshape_t	*shape_now = &shape_turned;		// the shape the queries sweep

static void solid_box (int e, float x, float y, float half, float below, float above)
{
	edicts[e].inuse = true;
	edicts[e].solid = SOLID_BBOX;
	edicts[e].s.number = e;
	VectorSet (edicts[e].s.origin, x, y, 0);
	VectorSet (edicts[e].mins, -half, -half, -below);
	VectorSet (edicts[e].maxs, half, half, above);
	SV_LinkEdict (&edicts[e]);
}

// the solid entities' states, as the server linked them
static void copy_snapshot (void)
{
	int		e;

	for (e = E_MOVER ; e < E_COUNT ; e++)
		snapshot[e - 1] = edicts[e].s;
}

// the entity moved to origin, in the server's grid and in the snapshot
static void move_entity (int e, float x, float y, float z)
{
	VectorSet (edicts[e].s.origin, x, y, z);
	SV_LinkEdict (&edicts[e]);
	copy_snapshot ();
}

// the entity taken out of both worlds
static void remove_entity (int e)
{
	edicts[e].inuse = false;
	SV_LinkEdict (&edicts[e]);
	edicts[e].s.solid = 0;
	copy_snapshot ();
}

static void answer (int headnode, float fraction)
{
	if (fraction < 1)
		FakeCM_ShapeAnswer (headnode, fraction, CONTENTS_SOLID);
}

// the world of a query on both sides: the mover at x 0, the other player at 100, a box at 200, a box beside the line at
// 250, a brush model turned 30 degrees at 300, the rest on the line of the sweep; the answers the fake gives for the
// map and for each of them
static void build_world (const query_t *q)
{
	vec3_t	mins = {-16, -16, -24}, maxs = {16, 16, 32}, bmins = {-8, -8, -8}, bmaxs = {8, 8, 24}, smins = {-8, -8, -16};

	Fake_Reset ();
	FakeCM_Reset ();
	memset (edicts, 0, sizeof(edicts));
	memset (&game, 0, sizeof(game));
	game.edicts = edicts;
	game.edict_size = sizeof(edicts[0]);
	game.num_edicts = game.max_edicts = E_COUNT;
	ge = &game;
	maxclients_cvar.value = 8;
	maxclients = &maxclients_cvar;

	memset (&sv, 0, sizeof(sv));
	sv.state = ss_game;
	VectorSet (map_model.mins, -4096, -4096, -4096);
	VectorSet (map_model.maxs, 4096, 4096, 4096);
	sv.models = models;
	sv.num_models = MODEL_INDEX + 1;
	sv.models[1] = &map_model;
	sv.models[MODEL_INDEX] = &brush_model;
	SV_ClearWorld ();

	solid_box (E_MOVER, 0, 0, 16, 24, 40);
	solid_box (E_OTHER, 100, 0, 16, 24, 32);
	solid_box (E_BOX, 200, 0, 8, 8, 24);
	solid_box (E_SIDE, 250, 28, 8, 16, 24);
	edicts[E_MODEL].inuse = true;
	edicts[E_MODEL].solid = SOLID_BSP;
	edicts[E_MODEL].s.number = E_MODEL;
	edicts[E_MODEL].s.modelindex = MODEL_INDEX;
	VectorSet (edicts[E_MODEL].s.origin, 300, 0, 0);
	VectorSet (edicts[E_MODEL].s.angles, 0, 30, 0);
	VectorSet (edicts[E_MODEL].mins, -32, -32, -32);
	VectorSet (edicts[E_MODEL].maxs, 32, 32, 32);
	brush_model.headnode = FakeCM_Box (edicts[E_MODEL].mins, edicts[E_MODEL].maxs, CONTENTS_SOLID);
	SV_LinkEdict (&edicts[E_MODEL]);

	copy_snapshot ();

	view.ents = snapshot;
	view.ring_mask = 7;		// a power of two past the four entities
	view.first = 0;
	view.count = E_COUNT - 1;
	view.models = sv.models;
	view.num_models = sv.num_models;
	view.shapes = NULL;
	memset (snapshot_shapes, 0, sizeof(snapshot_shapes));

	answer (0, q->map);
	answer (CM_HeadnodeForBox (mins, maxs), q->other);
	answer (CM_HeadnodeForBox (bmins, bmaxs), q->box);
	answer (CM_HeadnodeForBox (smins, bmaxs), q->side);
	answer (brush_model.headnode, q->model);
}

static trace_t server_sweep (const vec3_t start, const vec3_t end, int mover)
{
	return SV_MoveShapeTrace (start, end, shape_now, MASK_PLAYERSOLID, mover);
}

// as CL_PMShapeTrace asks the world: the moving player left out, both masks the module's
static trace_t client_sweep (const vec3_t start, const vec3_t end, int mover)
{
	cl_clip_t	clip = {MASK_PLAYERSOLID, MASK_PLAYERSOLID, mover + 1};

	return CL_WorldShapeTrace (&view, start, end, shape_now, &clip);
}

static trace_t server_trace (const query_t *q)
{
	vec3_t	start = {q->start_x, 0, 0}, end = {q->end_x, 0, 0};

	return server_sweep (start, end, q->mover);
}

static trace_t client_trace (const query_t *q)
{
	vec3_t	start = {q->start_x, 0, 0}, end = {q->end_x, 0, 0};

	return client_sweep (start, end, q->mover);
}

static qboolean same_vec (const vec3_t a, const vec3_t b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

// whether two radii have the same bits, compared as integers
static qboolean same_radius (float a, float b)
{
	uint32_t	bits_a, bits_b;

	memcpy (&bits_a, &a, sizeof(bits_a));
	memcpy (&bits_b, &b, sizeof(bits_b));
	return bits_a == bits_b;
}

// whether the call was given shape: a box's axes and bounds, a sphere's radius bit for bit, a capsule's radius and ends
static qboolean call_has_shape (const fake_shapecall_t *call, const cmshape_t *shape)
{
	int		i;

	if (shape->segment)
		return call->capsule && same_radius (call->radius, shape->radius) && same_vec (call->segment.a, shape->segment->a)
			&& same_vec (call->segment.b, shape->segment->b);
	if (!shape->box)
		return call->sphere && same_radius (call->radius, shape->radius);
	if (call->sphere)
		return false;
	for (i = 0 ; i < 3 ; i++)
	{
		if (!same_vec (call->box.axis[i], shape->box->axis[i]))
			return false;
	}
	return same_vec (call->box.mins, shape->box->mins) && same_vec (call->box.maxs, shape->box->maxs);
}

static qboolean calls_have_shape (const fake_shapecall_t *calls, int n, const cmshape_t *shape)
{
	int		i;

	for (i = 0 ; i < n ; i++)
	{
		if (!call_has_shape (&calls[i], shape))
			return false;
	}
	return true;
}

static qboolean same_call (const fake_shapecall_t *a, const fake_shapecall_t *b)
{
	return a->transformed == b->transformed && a->headnode == b->headnode && a->mask == b->mask
		&& CM_EntityShapesEqual (&a->entity, &b->entity)
		&& a->sphere == b->sphere && a->capsule == b->capsule && same_radius (a->radius, b->radius)
		&& same_vec (a->segment.a, b->segment.a) && same_vec (a->segment.b, b->segment.b)
		&& same_vec (a->origin, b->origin) && same_vec (a->angles, b->angles)
		&& same_vec (a->start, b->start) && same_vec (a->end, b->end)
		&& same_vec (a->box.axis[0], b->box.axis[0]) && same_vec (a->box.axis[1], b->box.axis[1])
		&& same_vec (a->box.axis[2], b->box.axis[2])
		&& same_vec (a->box.mins, b->box.mins) && same_vec (a->box.maxs, b->box.maxs);
}

// every call of a is a call of b not yet taken, and the other way round (the sides ask in their own orders)
static qboolean same_calls (const fake_shapecall_t *a, int na, const fake_shapecall_t *b, int nb)
{
	qboolean	taken[FAKE_MAX_SHAPECALLS] = {false};
	int			i, j;

	if (na != nb)
		return false;
	for (i = 0 ; i < na ; i++)
	{
		for (j = 0 ; j < nb ; j++)
		{
			if (!taken[j] && same_call (&a[i], &b[j]))
				break;
		}
		if (j == nb)
			return false;
		taken[j] = true;
	}
	return true;
}

// the entity number a trace stopped at: 0 for the map (and, on the client, for no hit)
static int server_stopped_at (const trace_t *t)
{
	return t->ent == edicts ? 0 : (int)(((edict_t *)t->ent) - edicts);
}

static int client_stopped_at (const trace_t *t)
{
	return t->ent == (struct edict_s *)1 || !t->ent ? 0 : ((const entity_state_t *)t->ent)->number;
}

// the same answer on both sides, from the same entity
static qboolean same_answer (const trace_t *ts, const trace_t *tc)
{
	return ts->fraction == tc->fraction && same_vec (ts->endpos, tc->endpos)
		&& same_vec (ts->plane.normal, tc->plane.normal) && ts->contents == tc->contents
		&& ts->startsolid == tc->startsolid && ts->allsolid == tc->allsolid
		&& server_stopped_at (ts) == client_stopped_at (tc);
}

// the query on both sides of the world build_world made: the server's calls copied into calls (n of them), the client's
// left in fake_shapecalls
static void trace_both (const query_t *q, trace_t *ts, trace_t *tc, fake_shapecall_t *calls, int *n)
{
	*ts = server_trace (q);
	*n = fake_shapecall_count;
	memcpy (calls, fake_shapecalls, sizeof(fake_shapecalls));
	fake_shapecall_count = 0;
	*tc = client_trace (q);
}

static void test_agree_nearest (void)
{
	// no two answers at one fraction: the nearest is one entity
	static const query_t	queries[] = {
		{ 0.9f, 0.6f, 0.3f, 0.8f, 0, 400, 0, 1 },		// the box
		{ 0.2f, 0.6f, 0.3f, 0.8f, 0, 400, 0, 1 },		// the map
		{ 0.9f, 0.1f, 0.3f, 0.8f, 0, 400, 0, 1 },		// the other player
		{ 0.9f, 0.6f, 0.3f, 0.05f, 0, 400, 0, 1 },		// the brush model
		{ 1, 1, 1, 1, 0, 400, 0, 1 },				// nothing
		{ 0.9f, 0.6f, 0.3f, 0.8f, 400, 0, 0, 1 },		// the other way
		{ 0.9f, 0.6f, 1, 0.8f, 0, 400, 0, 1 },			// the box missed
		{ 0.9f, 0.6f, 0.3f, 0.8f, 0, 400, 0, 0.05f },	// the box beside the line, in the box's reach
		{ 0.9f, 0.6f, 0.3f, 0.8f, 400, 0, 0, 0.5f },	// the same, the other way
	};
	fake_shapecall_t	server_calls[FAKE_MAX_SHAPECALLS];
	int				n, i, s;
	trace_t			ts, tc;

	for (s = 0 ; s < NUM_SHAPES ; s++)
	{
		shape_now = shapes[s];
		for (i = 0 ; i < (int)(sizeof(queries) / sizeof(queries[0])) ; i++)
		{
			build_world (&queries[i]);
			trace_both (&queries[i], &ts, &tc, server_calls, &n);

			TEST_CHECK (same_calls (server_calls, n, fake_shapecalls, fake_shapecall_count));
			TEST_CHECK (same_answer (&ts, &tc));
			TEST_MSG ("shape %d, query %d: server calls %d, client calls %d", s, i, n, fake_shapecall_count);
			// the mover's entity is in both worlds and in neither's calls: the map, the other player, the two boxes and
			// the model
			TEST_CHECK (n == 5);
			TEST_CHECK (calls_have_shape (server_calls, n, shape_now) && calls_have_shape (fake_shapecalls, fake_shapecall_count, shape_now));
			TEST_MSG ("shape %d, query %d", s, i);
		}
	}
}

static void test_agree_start_solid (void)
{
	static const query_t	q = { 0.9f, 0.6f, 0.3f, 0.8f, 0, 400, 0, 1 };
	vec3_t			bmins = {-8, -8, -8}, bmaxs = {8, 8, 24};
	fake_shapecall_t	server_calls[FAKE_MAX_SHAPECALLS];
	trace_t			ts, tc;
	int				n, all, s;

	for (s = 0 ; s < NUM_SHAPES ; s++)
	{
		shape_now = shapes[s];
		for (all = 0 ; all < 2 ; all++)
		{
			build_world (&q);
			FakeCM_ShapeSolid (CM_HeadnodeForBox (bmins, bmaxs), all);
			trace_both (&q, &ts, &tc, server_calls, &n);

			TEST_CHECK (same_answer (&ts, &tc));
			TEST_CHECK (ts.startsolid && ts.allsolid == all && server_stopped_at (&ts) == E_BOX);
			// a start in solid goes on through every entity; all in solid stops each side at the next one in its own
			// order
			if (!all)
				TEST_CHECK (same_calls (server_calls, n, fake_shapecalls, fake_shapecall_count));
			TEST_MSG ("shape %d, allsolid %d: server calls %d, client calls %d", s, all, n, fake_shapecall_count);
		}
	}
}

static void test_server_stops_when_the_map_blocks (void)
{
	static const query_t	q = { 0, 0.6f, 0.3f, 0.8f, 0, 400, 0, 1 };
	trace_t		t;
	int			s;

	for (s = 0 ; s < NUM_SHAPES ; s++)
	{
		shape_now = shapes[s];
		build_world (&q);
		t = server_trace (&q);
		TEST_CHECK (t.fraction == 0 && t.ent == edicts);
		TEST_CHECK (fake_shapecall_count == 1 && fake_shapecalls[0].headnode == 0 && !fake_shapecalls[0].transformed);
		TEST_CHECK (calls_have_shape (fake_shapecalls, fake_shapecall_count, shape_now));
		TEST_MSG ("shape %d", s);
	}
}

static void test_server_no_player_clips_no_boxes (void)
{
	static const query_t	q = { 0.9f, 0.1f, 0.3f, 0.8f, 0, 400, -1, 0.2f };
	trace_t		t;
	int			s;

	for (s = 0 ; s < NUM_SHAPES ; s++)
	{
		shape_now = shapes[s];
		build_world (&q);
		t = server_trace (&q);
		TEST_CHECK (fake_shapecall_count == 2);			// the map, then the brush model
		TEST_CHECK (fake_shapecalls[0].headnode == 0);
		TEST_CHECK (fake_shapecalls[1].headnode == brush_model.headnode && fake_shapecalls[1].transformed);
		TEST_CHECK (fake_shapecalls[1].angles[1] == 30 && fake_shapecalls[1].origin[0] == 300);
		TEST_CHECK (t.fraction == 0.8f && t.ent == (struct edict_s *)&edicts[E_MODEL]);
		TEST_CHECK (calls_have_shape (fake_shapecalls, fake_shapecall_count, shape_now));
		TEST_MSG ("shape %d", s);
	}
}

static void test_server_mover_out_of_range (void)
{
	static const int	movers[] = { 8, 1000, -2 };		// maxclients is 8: slots 0 to 7 are players
	query_t				q = { 0.9f, 0.1f, 0.3f, 0.8f, 0, 400, 0, 0.2f };
	trace_t				t;
	int					i, s;

	for (s = 0 ; s < NUM_SHAPES ; s++)
	{
		shape_now = shapes[s];
		for (i = 0 ; i < (int)(sizeof(movers) / sizeof(movers[0])) ; i++)
		{
			q.mover = movers[i];
			build_world (&q);
			t = server_trace (&q);
			TEST_CHECK (fake_shapecall_count == 2 && fake_shapecalls[1].headnode == brush_model.headnode);
			TEST_CHECK (t.fraction == 0.8f && t.ent == (struct edict_s *)&edicts[E_MODEL]);
			TEST_MSG ("shape %d, mover %d: %d calls", s, movers[i], fake_shapecall_count);
		}
	}
}

static void test_server_top_slot_is_a_player (void)
{
	static const query_t	q = { 0.9f, 0.1f, 0.3f, 0.8f, 0, 400, 7, 0.2f };
	int			s;

	for (s = 0 ; s < NUM_SHAPES ; s++)
	{
		shape_now = shapes[s];
		build_world (&q);
		server_trace (&q);
		TEST_CHECK (fake_shapecall_count == 6);			// slot 7 is not the mover here: every box is clipped, the one of slot 0 too
		TEST_MSG ("shape %d", s);
	}
}

// the server's grid asks the entities whose bounds meet the sweep's, grown by 1: for a sphere the bounds are the radius
// each way. The box beside the line has its face at y 20 and its bounds at 19: a sphere of radius 17 reaches 18 (not
// asked), one of 18 reaches 19 (asked)
static void test_server_sphere_bounds_are_the_radius (void)
{
	static const query_t	q = { 0.9f, 0.6f, 0.3f, 0.8f, 0, 400, 0, 0.05f };
	static const float		radii[] = { 17, 18 };
	vec3_t					smins = {-8, -8, -16}, bmaxs = {8, 8, 24};
	cmshape_t				sphere = { NULL, 0 };
	int						side, i, j;

	for (i = 0 ; i < (int)(sizeof(radii) / sizeof(radii[0])) ; i++)
	{
		sphere.radius = radii[i];
		shape_now = &sphere;
		build_world (&q);
		server_trace (&q);
		side = 0;
		for (j = 0 ; j < fake_shapecall_count ; j++)
			side += fake_shapecalls[j].headnode == CM_HeadnodeForBox (smins, bmaxs);
		TEST_CHECK (side == i);
		TEST_CHECK (fake_shapecall_count == 4 + i);		// the map, the other player, the box, the model, and the box beside the line
		TEST_MSG ("radius %g: %d calls, the side box %d times", radii[i], fake_shapecall_count, side);
	}
}

// the same for a capsule: its bounds are its ends' with the radius each way. The ends lie 10 apart on y, so with the
// grid's 1 a radius of 7 reaches 18 (the box beside the line, its bounds at 19, is not asked) and one of 8 reaches 19
// (asked)
static void test_server_capsule_bounds_are_the_ends (void)
{
	static const query_t	q = { 0.9f, 0.6f, 0.3f, 0.8f, 0, 400, 0, 0.05f };
	static const float		radii[] = { 7, 8 };
	static const cmsegment_t	ends = { { 0, 0, 0 }, { 0, 10, 0 } };
	vec3_t					smins = {-8, -8, -16}, bmaxs = {8, 8, 24};
	cmshape_t				capsule = { NULL, 0, &ends };
	int						side, i, j;

	for (i = 0 ; i < (int)(sizeof(radii) / sizeof(radii[0])) ; i++)
	{
		capsule.radius = radii[i];
		shape_now = &capsule;
		build_world (&q);
		server_trace (&q);
		side = 0;
		for (j = 0 ; j < fake_shapecall_count ; j++)
			side += fake_shapecalls[j].headnode == CM_HeadnodeForBox (smins, bmaxs);
		TEST_CHECK (side == i);
		TEST_CHECK (fake_shapecall_count == 4 + i);
		TEST_MSG ("radius %g: %d calls, the side box %d times", radii[i], fake_shapecall_count, side);
	}
}

// a rider's head: a sphere well above the mover's own box asks neither side for that box (the server's grid does not
// meet it, the client leaves the mover out), and meets the box of another player above it, which both sides name as the
// token
static void test_head_above_the_movers_box (void)
{
	static const query_t	q = { 1, 1, 1, 1, 0, 400, 0, 1 };
	const cmshape_t			head = { NULL, 12 };
	vec3_t					start = {0, 0, 90}, end = {0, 0, 300}, mins = {-16, -16, -24}, maxs = {16, 16, 40};
	fake_shapecall_t		server_calls[FAKE_MAX_SHAPECALLS];
	trace_t					ts, tc;
	int						n, i, mover_node;

	shape_now = &head;
	build_world (&q);
	remove_entity (E_BOX);		// the client has no grid: the entities the server would not ask are not there to ask
	remove_entity (E_SIDE);
	remove_entity (E_MODEL);
	move_entity (E_OTHER, 0, 0, 160);		// its box 136 to 192, over the mover's, which is 24 below to 40 above
	mover_node = CM_HeadnodeForBox (mins, maxs);
	maxs[2] = 32;
	FakeCM_ShapeAnswer (CM_HeadnodeForBox (mins, maxs), 0.5f, CONTENTS_SOLID);		// the other player's box

	ts = server_sweep (start, end, 0);
	n = fake_shapecall_count;
	memcpy (server_calls, fake_shapecalls, sizeof(fake_shapecalls));
	fake_shapecall_count = 0;
	tc = client_sweep (start, end, 0);

	TEST_CHECK (same_calls (server_calls, n, fake_shapecalls, fake_shapecall_count));
	TEST_CHECK (same_answer (&ts, &tc));
	TEST_CHECK (n == 2);		// the map and the other player's box
	TEST_CHECK (ts.fraction == 0.5f && server_stopped_at (&ts) == E_OTHER && client_stopped_at (&tc) == E_OTHER);
	TEST_CHECK (calls_have_shape (server_calls, n, &head) && calls_have_shape (fake_shapecalls, fake_shapecall_count, &head));
	for (i = 0 ; i < n ; i++)
		TEST_CHECK (server_calls[i].headnode != mover_node);
	for (i = 0 ; i < fake_shapecall_count ; i++)
		TEST_CHECK (fake_shapecalls[i].headnode != mover_node);
}

static const vec3_t	eshape_box[2] = { {-24, -6, -10}, {24, 6, 30} };		// a long, low box
static const vec3_t	eshape_ball[2] = { {-4, -12, -12}, {20, 12, 12} };		// a ball of radius 12 about (8, 0, 0)
static const vec3_t	eshape_capsule_ends[2] = { {-12, -2, -4}, {16, 6, 4} };	// the ends of a capsule of radius 4
static const vec3_t	eshape_capsule[2] = { {-16, -6, -8}, {20, 10, 8} };		// its bounds

// the box entity on the line given its own shape of kind (CM_ENTSHAPE_BOX, _BALL or _CAPSULE) on both sides, at angles
// {10, 30, 20}; whether the server collides it as that shape
static qboolean give_shape (int kind)
{
	const vec3_t	*bounds = kind == CM_ENTSHAPE_BOX ? eshape_box
							: kind == CM_ENTSHAPE_BALL ? eshape_ball : eshape_capsule;
	cmentshape_t	shape = { 0 };

	shape.kind = kind;
	VectorCopy (bounds[0], shape.mins);
	VectorCopy (bounds[1], shape.maxs);
	if (kind == CM_ENTSHAPE_CAPSULE)
	{
		VectorCopy (eshape_capsule_ends[0], shape.a);
		VectorCopy (eshape_capsule_ends[1], shape.b);
	}
	VectorSet (edicts[E_BOX].s.angles, 10, 30, 20);
	SV_SetEntityShape (E_BOX, &shape);
	SV_LinkEdict (&edicts[E_BOX]);
	copy_snapshot ();
	snapshot_shapes[E_BOX - 1] = shape;
	view.shapes = snapshot_shapes;
	return SV_EntityShape (&edicts[E_BOX]) != NULL;
}

// whether the server's store keeps a shape given to the box entity (a failed check when it does not)
static qboolean store_keeps_shape (void)
{
	static const query_t	q = { 1, 1, 1, 1, 0, 400, 0, 1 };

	build_world (&q);
	return TEST_CHECK_ (give_shape (CM_ENTSHAPE_BOX), "the server collides the box entity as its shape");
}

#define ESHAPE_NEAREST	0		// the shape is the nearest thing the sweep meets
#define ESHAPE_MISSED	1		// the shape is not met: the next nearest entity
#define ESHAPE_INSIDE	2		// the sweep starts inside the shape, and goes on to the next nearest entity
#define ESHAPE_CASES	3

// the answer the fake gives for the shaped entity in each case
static void answer_shape (int which)
{
	if (which == ESHAPE_MISSED)
		return;
	FakeCM_EntityShapeAnswer (edicts[E_BOX].s.origin, 0.1f, CONTENTS_MONSTER);
	if (which == ESHAPE_INSIDE)
		FakeCM_EntityShapeSolid (edicts[E_BOX].s.origin, false);
}

// both sides' calls are the same, each side's CM_EntityShapeTrace calls are the shaped entity's once, and the answers
// are the same: from the shape when it is met or holds the start, else from the other player
static void check_agree (const trace_t *ts, const trace_t *tc, const fake_shapecall_t *server_calls, int n, int which)
{
	int		i, shaped = 0;

	TEST_CHECK (same_calls (server_calls, n, fake_shapecalls, fake_shapecall_count));
	TEST_CHECK (same_answer (ts, tc));
	for (i = 0 ; i < n ; i++)
	{
		if (server_calls[i].headnode != -1)
			continue;
		shaped++;
		TEST_CHECK (CM_EntityShapesEqual (&server_calls[i].entity, &snapshot_shapes[E_BOX - 1]));
		TEST_CHECK (same_vec (server_calls[i].origin, edicts[E_BOX].s.origin));
		TEST_CHECK (same_vec (server_calls[i].angles, edicts[E_BOX].s.angles));
		TEST_CHECK (server_calls[i].mask == MASK_PLAYERSOLID);
	}
	TEST_CHECK (shaped == 1);
	TEST_CHECK (server_stopped_at (ts) == (which == ESHAPE_MISSED ? E_OTHER : E_BOX));
	TEST_CHECK (ts->startsolid == (which == ESHAPE_INSIDE));
}

// a point and an upright box: gi.trace (SV_Trace) against the client's CL_WorldTrace, the mover's own entity left out.
// Each side makes one CM_EntityShapeTrace call, with the mover as an upright box; the other entities are boxes
static void test_eshape_agree_upright (void)
{
	static const query_t	q = { 1, 1, 1, 1, 0, 400, 0, 1 };
	vec3_t				start = {0, 0, 0}, end = {400, 0, 0}, none = {0, 0, 0};
	vec3_t				box[2] = { {-16, -16, -24}, {16, 16, 32} };
	cl_clip_t			clip = {MASK_PLAYERSOLID, MASK_PLAYERSOLID, E_MOVER};
	fake_shapecall_t	server_calls[FAKE_MAX_SHAPECALLS];
	trace_t				ts, tc;
	int					kind, mover, which, n;
	float				*mins, *maxs;

	if (!store_keeps_shape ())
		return;
	for (kind = CM_ENTSHAPE_BOX ; kind <= CM_ENTSHAPE_CAPSULE ; kind++)
	{
		for (mover = 0 ; mover < 2 ; mover++)
		{
			mins = mover ? box[0] : none;
			maxs = mover ? box[1] : none;
			for (which = 0 ; which < ESHAPE_CASES ; which++)
			{
				build_world (&q);
				give_shape (kind);
				answer_shape (which);

				ts = SV_Trace (start, mins, maxs, end, &edicts[E_MOVER], MASK_PLAYERSOLID);
				n = fake_shapecall_count;
				memcpy (server_calls, fake_shapecalls, sizeof(fake_shapecalls));
				fake_shapecall_count = 0;
				tc = CL_WorldTrace (&view, start, mins, maxs, end, &clip);

				check_agree (&ts, &tc, server_calls, n, which);
				TEST_CHECK (n == 1 && !server_calls[0].sphere && same_vec (server_calls[0].box.mins, mins)
					&& same_vec (server_calls[0].box.maxs, maxs) && server_calls[0].box.axis[0][0] == 1
					&& server_calls[0].box.axis[1][1] == 1 && server_calls[0].box.axis[2][2] == 1);
				TEST_MSG ("kind %d, mover %d, case %d: server calls %d, client calls %d", kind, mover, which, n,
					fake_shapecall_count);
			}
		}
	}
}

// a turned box, a sphere and a capsule: the module's shaped traces (SV_MoveShapeTrace and CL_WorldShapeTrace)
static void test_eshape_agree_shaped (void)
{
	static const query_t	q = { 0.9f, 0.6f, 0.3f, 0.8f, 0, 400, 0, 1 };
	fake_shapecall_t	server_calls[FAKE_MAX_SHAPECALLS];
	trace_t				ts, tc;
	int					kind, s, which, n;

	if (!store_keeps_shape ())
		return;
	for (kind = CM_ENTSHAPE_BOX ; kind <= CM_ENTSHAPE_CAPSULE ; kind++)
	{
		for (s = 0 ; s < NUM_SHAPES ; s++)
		{
			shape_now = shapes[s];
			for (which = 0 ; which < ESHAPE_CASES ; which++)
			{
				build_world (&q);
				give_shape (kind);
				answer_shape (which);
				trace_both (&q, &ts, &tc, server_calls, &n);

				check_agree (&ts, &tc, server_calls, n, which);
				TEST_CHECK (n == 5);		// the map, the other player, the shape, the box beside the line, the model
				TEST_CHECK (calls_have_shape (server_calls, n, shape_now));
				TEST_MSG ("kind %d, shape %d, case %d: server calls %d, client calls %d", kind, s, which, n,
					fake_shapecall_count);
			}
		}
	}
}

TEST_LIST = {
	{ "agree_nearest", test_agree_nearest },
	{ "agree_start_solid", test_agree_start_solid },
	{ "server_stops_when_the_map_blocks", test_server_stops_when_the_map_blocks },
	{ "server_no_player_clips_no_boxes", test_server_no_player_clips_no_boxes },
	{ "server_mover_out_of_range", test_server_mover_out_of_range },
	{ "server_top_slot_is_a_player", test_server_top_slot_is_a_player },
	{ "server_sphere_bounds_are_the_radius", test_server_sphere_bounds_are_the_radius },
	{ "server_capsule_bounds_are_the_ends", test_server_capsule_bounds_are_the_ends },
	{ "head_above_the_movers_box", test_head_above_the_movers_box },
	{ "eshape_agree_upright", test_eshape_agree_upright },
	{ "eshape_agree_shaped", test_eshape_agree_shaped },
	{ NULL, NULL }
};
