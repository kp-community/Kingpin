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
// unit tests of the effects a movement module's presentation gives off each frame (client/cl_modview.c:
// CL_ModuleEffects and CL_ModuleViewClear), over the frame's presentation of client/cl_present.c, with fake particle
// calls that record the puffs and can run out, a fake movelevel for the local words, and a presentation the test builds
// in a small image
//
// The frame time is a quarter of a second, so a rate of 6 is 1.5 emissions a frame, exactly.
//
// Partitions (what, partition, case):
//
//   CL_ModuleEffects  the puffs a frame: whole emissions of the rate times the frame time, the
//                     fraction carried to the next frame; a rate under one a frame                     effects_carry
//                     smoke or dust by the effect's kind, each effect with its own fraction            effects_kinds
//                     the fixed sequence: each puff's offset and velocity from the table, the
//                     sequence continuing across frames and effects and wrapping                       effects_sequence
//                     the point turned by the heading, and by the pitch and roll of the view flags     effects_points
//                     a gate that clears, a rate of 0 and a signal that cannot be read drop the
//                     carried fraction                                                                 effects_drop
//                     a huge rate: a frame emits at most MAX_PARTICLES                                 effects_hold
//                     a pool that runs out: the puffs it could give, the fraction dropped              effects_pool
//                     no presentation, or no effects: nothing emitted, no block kept                   effects_none
//   CL_ModuleViewClear the block sized for the entry's effects is freed, and the fractions and the
//                     sequence start again; a clear with no block                                      effects_block
//                     a block re-sized when the entry's effects table or its count changes             effects_block
#include <float.h>
#include <math.h>
#include <string.h>

#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../client/client.h"
#include "../../qcommon/movelevel.h"
#include "../../client/cl_present.h"
#include "../../client/cl_modview.h"

client_state_t	cl;
centity_t		cl_entities[MAX_EDICTS];		// cl_present.c reads the player entity's loop sound
client_static_t	cls;
cvar_t			*cl_predict;
cvar_t			*cam_motion;
cvar_t			*cam_aim;
vec3_t			cam_hull_mins, cam_hull_maxs;
float			cl_pred_ms;

#define MODE			16
#define MAX_RECORDED	9000		// the puffs the fakes keep

typedef struct
{
	vec3_t		org, vel;
	qboolean	dust;
} fakepuff_t;

static fakepuff_t		puffs[MAX_RECORDED];
static int				numpuffs;
static int				pool_left;		// puffs the fake pool still gives; below 0: any number
static movecode_local_t	fake_local;
static int32_t			fake_words[4];	// local float 0, then local integer 0
static int				fake_local_mode;

// ---- the engine's calls cl_modview.c and cl_present.c make ----

trace_t CM_BoxTrace (vec3_t start, vec3_t end, vec3_t mins, vec3_t maxs, int headnode, int brushmask)
{
	trace_t	tr;

	(void)start; (void)end; (void)mins; (void)maxs; (void)headnode; (void)brushmask;
	memset (&tr, 0, sizeof(tr));
	return tr;
}

// the aim line's world (the chase camera's, which these tests do not draw)
void CL_WorldView (cl_world_t *w)
{
	memset (w, 0, sizeof(*w));
}

void CL_EntityDrawnOrigin (const centity_t *cent, int renderfx, vec3_t origin)
{
	(void)renderfx;
	VectorCopy (cent->current.origin, origin);
}

trace_t CL_WorldTraceThroughAlpha (const cl_world_t *w, vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end,
	const cl_clip_t *clip)
{
	trace_t	tr;

	(void)w; (void)start; (void)mins; (void)maxs; (void)clip;
	memset (&tr, 0, sizeof(tr));
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	return tr;
}

qboolean Movelevel_ClientModuleView (qboolean predict, int pm_type, movecode_view_t *view)
{
	(void)predict; (void)pm_type;
	memset (view, 0, sizeof(*view));
	return false;
}

// the level's sound table, which cl_present.c searches for a layer's names: none of these tests has a layer of names
int CL_TableSize (restable_t t)
{
	(void)t;
	return 0;
}

const char *CL_TableName (restable_t t, int index)
{
	(void)t; (void)index;
	return "";
}

const movecode_local_t *Movelevel_ClientLocalWords (int *mode)
{
	*mode = fake_local_mode;
	return &fake_local;
}

static qboolean record_puff (const vec3_t org, const vec3_t vel, qboolean dust)
{
	if (pool_left == 0 || numpuffs >= MAX_RECORDED)
		return false;
	if (pool_left > 0)
		pool_left--;
	VectorCopy (org, puffs[numpuffs].org);
	VectorCopy (vel, puffs[numpuffs].vel);
	puffs[numpuffs].dust = dust;
	numpuffs++;
	return true;
}

qboolean CL_SmokePuff (const vec3_t org, const vec3_t vel)
{
	return record_puff (org, vel, false);
}

qboolean CL_DustPuff (const vec3_t org, const vec3_t vel)
{
	return record_puff (org, vel, true);
}

// ---- the presentation under test ----

#define SLOT_POINTS		8			// each rate's points: 8 bytes a point, two points a slot
#define SLOTS			8

static union { kpm_point_t points[SLOTS * 2]; double aligned; } store;
#define IMAGE			((const byte *)store.points)

static kpm_effect_t	effects[3];
static clpresent_t	pres;

// a rate of y for the effect's curve in slot, with no input: one point
static kpm_curve_t constant_rate (int slot, float y)
{
	kpm_curve_t	c;

	memset (&c, 0, sizeof(c));
	store.points[2 * slot].x = 0;
	store.points[2 * slot].y = y;
	c.points.offset = 2 * slot * (int)sizeof(kpm_point_t);
	c.points.count = 1;
	c.points.size = sizeof(kpm_point_t);
	return c;
}

// a rate of 6 times local float word 0, from 0 to 1, in slot: two points
static kpm_curve_t local_rate (int slot)
{
	kpm_curve_t	c = constant_rate (slot, 0);

	store.points[2 * slot + 1].x = 1;
	store.points[2 * slot + 1].y = 6;
	c.points.count = 2;
	c.input.source = KPM_SIGNAL_LOCAL;
	c.input.index = 0;
	return c;
}

// an effect of kind at (10, 5, -2), always (no gate), with rate
static kpm_effect_t effect_with (int kind, kpm_curve_t rate)
{
	kpm_effect_t	e;

	memset (&e, 0, sizeof(e));
	e.effect = kind;
	VectorSet (e.point, 10, 5, -2);
	e.rate = rate;
	return e;
}

// a player at (100, 200, 300) on the module's type, the quarter-second frames, the fake pool without a limit, and one
// smoke effect at a constant rate of 6
static void reset (void)
{
	Fake_Reset ();
	FakeFS_Reset ();
	CL_ModuleViewClear ();
	memset (&cl, 0, sizeof(cl));
	memset (&cls, 0, sizeof(cls));
	memset (&fake_local, 0, sizeof(fake_local));
	memset (fake_words, 0, sizeof(fake_words));
	memset (&store, 0, sizeof(store));
	memset (puffs, 0, sizeof(puffs));
	numpuffs = 0;
	pool_left = -1;
	fake_local_mode = MODE;
	fake_local.floats = 1;
	fake_local.ints = 1;
	fake_local.words = fake_words;
	PM_SetType (&cl.frame.playerstate.pmove, MODE);
	cl.pred.state.mode = MODE;
	VectorSet (cl.pred.origin, 100, 200, 300);
	cls.frametime = 0.25f;
	effects[0] = effect_with (KPM_EFFECT_SMOKE, constant_rate (0, 6));
	memset (&pres, 0, sizeof(pres));
	pres.module.image = IMAGE;
	pres.module.state_floats = 0;
	pres.module.state_ints = 0;
	pres.effects = effects;
	pres.num_effects = 1;
}

// one frame's effects: the puffs it gave
static int frame (void)
{
	int		before = numpuffs;

	CL_ModuleEffects (&pres, cl.pred.origin);
	return numpuffs - before;
}

static qboolean near_vec (const vec3_t a, float x, float y, float z)
{
	return fabsf (a[0] - x) < 1e-3f && fabsf (a[1] - y) < 1e-3f && fabsf (a[2] - z) < 1e-3f;
}

// ---- the cases ----

// the puffs a frame are the whole emissions of the carried fraction and the rate times the frame time; a rate of 6 is
// 1, 2, 1, 2 over four frames, 6 in all, and a rate of 1 gives one puff every fourth frame
static void test_effects_carry (void)
{
	static const int	six[] = { 1, 2, 1, 2, 1, 2 };
	int					i, total = 0;

	reset ();
	for (i = 0; i < 6; i++)
	{
		TEST_CASE_ ("frame %d", i);
		TEST_CHECK_ (frame () == six[i], "%d puffs", numpuffs);
		total += six[i];
	}
	TEST_CHECK (numpuffs == total);

	reset ();
	effects[0] = effect_with (KPM_EFFECT_SMOKE, constant_rate (0, 1));
	for (i = 0; i < 8; i++)
	{
		TEST_CASE_ ("a rate of 1, frame %d", i);
		TEST_CHECK_ (frame () == (i % 4 == 3), "%d puffs", numpuffs);
	}
	TEST_CHECK (numpuffs == 2);
	CL_ModuleViewClear ();
}

// smoke and dust calls by the effect's kind, and each effect's own fraction: rates 6 and 2 give 6 and 2 puffs in four
// frames
static void test_effects_kinds (void)
{
	int		i, smoke = 0, dust = 0;

	reset ();
	effects[1] = effect_with (KPM_EFFECT_DUST, constant_rate (1, 2));
	pres.num_effects = 2;
	for (i = 0; i < 4; i++)
		frame ();
	for (i = 0; i < numpuffs; i++)
	{
		smoke += !puffs[i].dust;
		dust += puffs[i].dust;
	}
	TEST_CHECK_ (smoke == 6 && dust == 2, "%d smoke, %d dust", smoke, dust);
	TEST_CHECK (!puffs[0].dust && !puffs[1].dust && !puffs[2].dust && puffs[3].dust);	// smoke 1; smoke 2, dust 1
	CL_ModuleViewClear ();

	reset ();
	effects[0] = effect_with (KPM_EFFECT_DUST, constant_rate (0, 6));
	TEST_CHECK (frame () == 1 && puffs[0].dust);
	CL_ModuleViewClear ();
}

// the puffs' offsets and velocities come from one fixed sequence that goes on across frames and effects and wraps
static void test_effects_sequence (void)
{
	vec3_t	first, second;
	int		i;

	reset ();
	TEST_CHECK (frame () == 1);
	VectorSubtract (puffs[0].org, cl.pred.origin, first);
	TEST_CHECK (near_vec (puffs[0].org, 112, 202, 299) && near_vec (puffs[0].vel, 6, -9, 12));	// point + (2, -3, 1)
	TEST_CHECK (frame () == 2);
	TEST_CHECK (near_vec (puffs[1].org, 107, 207, 300) && near_vec (puffs[1].vel, -10, 5, 8));
	TEST_CHECK (near_vec (puffs[2].org, 111, 209, 298) && near_vec (puffs[2].vel, 3, 11, 15));
	CL_ModuleViewClear ();

	// nine puffs in one frame: the ninth is the first again
	reset ();
	effects[0] = effect_with (KPM_EFFECT_SMOKE, constant_rate (0, 36));
	TEST_CHECK (frame () == 9);
	VectorSubtract (puffs[8].org, cl.pred.origin, second);
	TEST_CHECK (near_vec (second, first[0], first[1], first[2]) && near_vec (puffs[8].vel, 6, -9, 12));
	for (i = 1; i < 8; i++)
		TEST_CHECK_ (puffs[i].vel[0] != puffs[0].vel[0] || puffs[i].vel[1] != puffs[0].vel[1], "puff %d", i);

	// two effects take from the one sequence in turn
	reset ();
	effects[1] = effect_with (KPM_EFFECT_DUST, constant_rate (1, 6));
	pres.num_effects = 2;
	TEST_CHECK (frame () == 2);
	TEST_CHECK (near_vec (puffs[0].vel, 6, -9, 12) && near_vec (puffs[1].vel, -10, 5, 8));
	CL_ModuleViewClear ();
}

// the point is forward, left and up of the body, turned by the heading, and by the pitch and roll of the view flags;
// the first puff's offset (2, -3, 1) is added after the turn
static void test_effects_points (void)
{
	reset ();
	pres.heading = 0;
	TEST_CHECK (frame () == 1 && near_vec (puffs[0].org, 100 + 10 + 2, 200 + 5 - 3, 300 - 2 + 1));
	CL_ModuleViewClear ();

	reset ();
	pres.heading = 90;													// forward is +y, left is -x
	TEST_CHECK (frame () == 1 && near_vec (puffs[0].org, 100 - 5 + 2, 200 + 10 - 3, 300 - 2 + 1));
	CL_ModuleViewClear ();

	// pitch and roll count only with their view flags
	reset ();
	cl.pred.step_vehicle_vec[0] = 90;
	cl.pred.step_vehicle_vec[2] = 90;
	TEST_CHECK (frame () == 1 && near_vec (puffs[0].org, 112, 202, 299));
	CL_ModuleViewClear ();

	reset ();
	pres.view = KPM_VIEW_PITCH;
	cl.pred.step_vehicle_vec[0] = 90;									// forward points down, up forward
	cl.pred.step_vehicle_vec[2] = 90;
	TEST_CHECK (frame () == 1 && near_vec (puffs[0].org, 100 - 2 + 2, 200 + 5 - 3, 300 - 10 + 1));
	CL_ModuleViewClear ();

	reset ();
	pres.view = KPM_VIEW_ROLL;
	cl.pred.step_vehicle_vec[0] = 90;
	cl.pred.step_vehicle_vec[2] = 90;									// right points down, up is -y
	TEST_CHECK (frame () == 1 && near_vec (puffs[0].org, 100 + 10 + 2, 200 + 2 - 3, 300 + 5 + 1));
	CL_ModuleViewClear ();

	reset ();
	pres.view = KPM_VIEW_ROLL | KPM_VIEW_PITCH | KPM_VIEW_HEADING;		// the heading is the presentation's
	pres.heading = 90;
	TEST_CHECK (frame () == 1 && near_vec (puffs[0].org, 100 - 5 + 2, 200 + 10 - 3, 300 - 2 + 1));
	CL_ModuleViewClear ();
}

// a gate that clears, a rate of 0 and a signal that cannot be read each drop the fraction: after one, the same rate
// starts again from nothing (1 puff, not the 2 a carried half would give)
static void test_effects_drop (void)
{
	reset ();
	effects[0].gate.source = KPM_SIGNAL_LOCAL_INT;
	effects[0].gate.index = 0;
	effects[0].gate_bit = 31;
	fake_words[1] = INT32_MIN;											// bit 31 set
	TEST_CHECK (frame () == 1);											// 0.5 carried
	fake_words[1] = 0;
	TEST_CHECK (frame () == 0);											// the gate clear: dropped
	fake_words[1] = INT32_MIN;
	TEST_CHECK_ (frame () == 1, "the dropped half came back");
	TEST_CHECK (frame () == 2);											// and a kept one is still carried
	CL_ModuleViewClear ();

	reset ();
	effects[0].rate = local_rate (0);									// 6 times local float word 0
	fake_words[0] = 0x3F800000;											// 1.0
	TEST_CHECK (frame () == 1);
	fake_words[0] = 0;													// a rate of 0
	TEST_CHECK (frame () == 0);
	fake_words[0] = 0x3F800000;
	TEST_CHECK_ (frame () == 1, "the dropped half came back");
	fake_local_mode = MODE + 1;											// the words are another type's: no rate
	TEST_CHECK (frame () == 0);
	fake_local_mode = MODE;
	TEST_CHECK_ (frame () == 1, "the dropped half came back");
	fake_words[0] = 0x7FC00000;											// a rate signal that is not a number
	TEST_CHECK (frame () == 0);
	fake_words[0] = 0x3F800000;
	TEST_CHECK (frame () == 1);
	CL_ModuleViewClear ();

	// a gate that cannot be read
	reset ();
	effects[0].gate.source = KPM_SIGNAL_LOCAL_INT;
	fake_words[1] = 1;
	TEST_CHECK (frame () == 1);
	fake_local_mode = MODE + 1;
	TEST_CHECK (frame () == 0);
	fake_local_mode = MODE;
	TEST_CHECK_ (frame () == 1, "the dropped half came back");
	CL_ModuleViewClear ();
}

// a huge rate gives at most MAX_PARTICLES in a frame, however large, and again the next frame
static void test_effects_hold (void)
{
	static const float	rates[] = { 1e9f, 1e30f, FLT_MAX };
	int					i;

	for (i = 0; i < 3; i++)
	{
		reset ();
		effects[0] = effect_with (KPM_EFFECT_SMOKE, constant_rate (0, rates[i]));
		TEST_CASE_ ("rate %g", rates[i]);
		TEST_CHECK_ (frame () == MAX_PARTICLES, "%d puffs", numpuffs);
		TEST_CHECK (frame () == MAX_PARTICLES);
		CL_ModuleViewClear ();
	}
}

// a pool that runs out: the puffs it gave, the fraction dropped (the next frame's 5 are 5, not 5 and what was due)
static void test_effects_pool (void)
{
	reset ();
	effects[0] = effect_with (KPM_EFFECT_SMOKE, constant_rate (0, 22));	// 5.5 a frame
	pool_left = 3;
	TEST_CHECK (frame () == 3);
	pool_left = -1;
	TEST_CHECK_ (frame () == 5, "%d puffs", numpuffs);					// 5.5 and a carried 0.5 would be 6
	TEST_CHECK (frame () == 6);											// 0.5 + 5.5
	CL_ModuleViewClear ();

	reset ();
	effects[0] = effect_with (KPM_EFFECT_DUST, constant_rate (0, 22));	// dust, too
	pool_left = 0;
	TEST_CHECK (frame () == 0);
	pool_left = -1;
	TEST_CHECK (frame () == 5);
	CL_ModuleViewClear ();

	// two effects, the pool runs out in the first: the second still tries, and takes what is left (none)
	reset ();
	effects[1] = effect_with (KPM_EFFECT_DUST, constant_rate (1, 6));
	pres.num_effects = 2;
	pool_left = 1;
	TEST_CHECK (frame () == 1 && !puffs[0].dust);
	CL_ModuleViewClear ();
}

// no presentation (all 0, as CL_ModulePresent leaves it), or one with no effects: nothing is emitted and no block is
// kept
static void test_effects_none (void)
{
	clpresent_t	none;
	int			blocks;

	reset ();
	memset (&none, 0, sizeof(none));
	blocks = fake_zone_blocks;
	CL_ModuleEffects (&none, cl.pred.origin);
	pres.num_effects = 0;
	pres.effects = NULL;
	TEST_CHECK (frame () == 0 && numpuffs == 0);
	TEST_CHECK (fake_zone_blocks == blocks);

	pres.effects = effects;												// a table with a count of 0
	TEST_CHECK (frame () == 0 && fake_zone_blocks == blocks);

	// the block of a presentation that goes away is let go
	pres.num_effects = 1;
	TEST_CHECK (frame () == 1 && fake_zone_blocks == blocks + 1);
	CL_ModuleEffects (&none, cl.pred.origin);
	TEST_CHECK (fake_zone_blocks == blocks && numpuffs == 1);
	TEST_CHECK_ (frame () == 1, "the dropped half came back");
	CL_ModuleViewClear ();
	TEST_CHECK (fake_zone_blocks == blocks);
}

// the block of fractions is sized for the entry's table and count, kept while they are the same and made again when
// either changes; CL_ModuleViewClear frees it and the sequence starts again; clearing with none is safe
static void test_effects_block (void)
{
	kpm_effect_t	other[1];
	int				blocks;

	reset ();
	blocks = fake_zone_blocks;
	CL_ModuleViewClear ();												// none yet
	CL_ModuleViewClear ();
	TEST_CHECK (fake_zone_blocks == blocks);

	TEST_CHECK (frame () == 1 && fake_zone_blocks == blocks + 1);
	TEST_CHECK (frame () == 2 && fake_zone_blocks == blocks + 1);		// the same table: the block and fractions kept
	TEST_CHECK (frame () == 1);											// 0.5 carried again
	CL_ModuleViewClear ();
	TEST_CHECK (fake_zone_blocks == blocks);
	TEST_CHECK (frame () == 1);											// the fraction is gone
	TEST_CHECK (near_vec (puffs[numpuffs - 1].vel, 6, -9, 12));			// and the sequence starts again
	CL_ModuleViewClear ();

	// another table of the same count: a new block, the fraction 0, the sequence from its start
	reset ();
	other[0] = effect_with (KPM_EFFECT_SMOKE, constant_rate (0, 6));
	TEST_CHECK (frame () == 1);
	pres.effects = other;
	TEST_CHECK_ (frame () == 1 && near_vec (puffs[numpuffs - 1].vel, 6, -9, 12), "%d puffs", numpuffs);
	TEST_CHECK (fake_zone_blocks == blocks + 1);
	CL_ModuleViewClear ();

	// the same table with another count
	reset ();
	effects[1] = effect_with (KPM_EFFECT_DUST, constant_rate (1, 6));
	TEST_CHECK (frame () == 1);
	pres.num_effects = 2;
	TEST_CHECK (frame () == 2 && fake_zone_blocks == blocks + 1);		// effect 0: 1.5 from nothing, effect 1: 1.5
	CL_ModuleViewClear ();
	TEST_CHECK (fake_zone_blocks == blocks);
}

TEST_LIST = {
	{ "effects_carry", test_effects_carry },
	{ "effects_kinds", test_effects_kinds },
	{ "effects_sequence", test_effects_sequence },
	{ "effects_points", test_effects_points },
	{ "effects_drop", test_effects_drop },
	{ "effects_hold", test_effects_hold },
	{ "effects_pool", test_effects_pool },
	{ "effects_none", test_effects_none },
	{ "effects_block", test_effects_block },
	{ NULL, NULL }
};
