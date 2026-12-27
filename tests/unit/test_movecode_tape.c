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
// the movement modules' determinism test (qcommon/movecode.c with its runtime): the test module of tests/movecode runs a
// tape of input records in a world that is a pure function of its arguments' bits, and the checked outputs of every
// step, with its result, are hashed with SHA-256; the hash must be the blessed one on every compiler and every platform.
//
// The tape: EDGE_COUNT edge records (the limits of every field, each movement type, the flags) and TAPE_RANDOM records
// from a seeded integer generator. The world answers each trace and point contents call from a hash of the call's
// argument bits (the number of calls and their order are hashed too), with no floating point arithmetic: every float it
// returns is built from bits and is finite.
//
// To bless (after a change of the module, of qcommon/pmove.c or of the tape): run test_movecode_tape, copy the digest
// that tape_digest reports into BLESSED_DIGEST, run it again, and say in the commit why it changed.
//
// Partitions (what, partition, case):
//
//   Movecode_Open   the test module                           opens, and Movecode_Close frees every block       module_opens
//                   an empty buffer                           refused with a reason                             empty_refused
//   Movecode_Run    the tape on a new instance                the blessed digest                                tape_digest
//                   the tape again on the same instance       the same digest (memory restored before a call)   tape_same_instance
//                   the tape on a second instance             the same digest                                   tape_second_instance
//                   a refused step                            pm and step as they were                          tape_refusals_leave_pm
//                   the world's answers                       a fixed function of the arguments' bits           world_is_pure
#include <float.h>

#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../qcommon/movecode.h"
#include "../movecode/move_wasm.h"

#define BLESSED_DIGEST	"469c70bf049fcd6fe66bcfddb5f12d8fa0095f60d4352dd8b260345804ea74b0"

#define EDGE_COUNT		33			// records of edge values, before the random ones
#define TAPE_RANDOM		20000		// records from the generator
#define REPEAT_RECORDS	2000		// the repeat runs use this many random records
#define TAPE_SEED		0x6B70696E6D6F7665ULL
#define NUM_ENTS		8			// the entities the world's traces can hit
#define NUM_SURFACES	8

// ---- the integer generator ----

typedef struct { uint64_t s; } rng_t;

static uint64_t mix64 (uint64_t x)
{
	x ^= x >> 30;
	x *= 0xBF58476D1CE4E5B9ULL;
	x ^= x >> 27;
	x *= 0x94D049BB133111EBULL;
	x ^= x >> 31;
	return x;
}

static uint64_t rng_next (rng_t *r)
{
	r->s += 0x9E3779B97F4A7C15ULL;
	return mix64 (r->s);
}

static uint32_t rng_below (rng_t *r, uint32_t n)
{
	return (uint32_t)(rng_next (r) >> 32) % n;
}

// ---- floats built from bits ----

static float float_of (uint32_t bits)
{
	float	f;

	memcpy (&f, &bits, sizeof(f));
	return f;
}

static uint32_t bits_of (float f)
{
	uint32_t	bits;

	memcpy (&bits, &f, sizeof(bits));
	return bits;
}

// a finite float of either sign with the exponent in lo .. lo + span - 1
static uint32_t make_bits (rng_t *r, uint32_t lo, uint32_t span)
{
	uint32_t	sign = (uint32_t)(rng_next (r) >> 63);
	uint32_t	exponent = lo + rng_below (r, span);
	uint32_t	mantissa = (uint32_t)(rng_next (r) & 0x7FFFFF);

	return (sign << 31) | (exponent << 23) | mantissa;
}

// ---- the world: a pure function of the call's argument bits ----

static struct { int dummy; }	world_ents[NUM_ENTS];
static csurface_t				world_surfaces[NUM_SURFACES];
static uint64_t					world_chain;		// the calls so far, in order
static int						world_calls;

static uint64_t fold_args (uint64_t h, const vec_t *v, int n)
{
	int		i;

	for (i = 0; i < n; i++)
		h = mix64 (h ^ bits_of (v[i])) + 0x9E3779B97F4A7C15ULL;
	return h;
}

static void world_reset (void)
{
	static const int	flags[NUM_SURFACES] = { 0, SURF_SLICK, SURF_SKY, SURF_WARP, SURF_TRANS33, SURF_FLOWING, SURF_WATER, SURF_CONCRETE };
	int		i;

	for (i = 0; i < NUM_SURFACES; i++)
		world_surfaces[i].flags = flags[i];
	world_chain = 0;
	world_calls = 0;
}

static trace_t world_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	static const int	contents[] = { 0, CONTENTS_SOLID, CONTENTS_SOLID, CONTENTS_WINDOW, CONTENTS_WATER, CONTENTS_LAVA, CONTENTS_SLIME,
		CONTENTS_SOLID | CONTENTS_PLAYERCLIP, CONTENTS_MONSTER, CONTENTS_LADDER };
	trace_t		tr;
	rng_t		r;
	uint32_t	kind;
	int			i;

	r.s = fold_args (fold_args (fold_args (fold_args (0x5452414345ULL, start, 3), mins, 3), maxs, 3), end, 3);
	world_chain = mix64 (world_chain ^ r.s);
	world_calls++;
	memset (&tr, 0, sizeof(tr));
	tr.surface = &world_surfaces[0];
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	kind = rng_below (&r, 10);
	if (kind < 3)
	{	// nothing in the way; the server's world names the world entity on a miss too
		if (rng_below (&r, 2))
			tr.ent = (struct edict_s *)&world_ents[0];
		return tr;
	}
	if (kind == 3)
	{
		tr.allsolid = tr.startsolid = true;
		tr.fraction = 0;
		VectorCopy (start, tr.endpos);
		tr.contents = CONTENTS_SOLID;
		return tr;
	}
	tr.startsolid = rng_below (&r, 8) == 0;
	tr.fraction = rng_below (&r, 5) == 0 ? 0 : float_of (make_bits (&r, 112, 15) & 0x7FFFFFFF);
	for (i = 0; i < 3; i++)
		tr.endpos[i] = float_of (make_bits (&r, 100, 39));
	if (rng_below (&r, 2))
		VectorSet (tr.plane.normal, 0, 0, 1);
	else
		for (i = 0; i < 3; i++)
			tr.plane.normal[i] = float_of (make_bits (&r, 120, 8));
	tr.plane.dist = float_of (make_bits (&r, 100, 39));
	tr.plane.type = (byte)rng_below (&r, 6);
	tr.plane.signbits = (byte)rng_below (&r, 8);
	tr.contents = contents[rng_below (&r, sizeof(contents) / sizeof(contents[0]))];
	tr.surface = &world_surfaces[rng_below (&r, NUM_SURFACES)];
	if (rng_below (&r, 3) == 0)
		tr.ent = (struct edict_s *)&world_ents[rng_below (&r, NUM_ENTS)];
	return tr;
}

static int world_pointcontents (vec3_t point)
{
	static const int	contents[] = { 0, 0, 0, 0, CONTENTS_WATER, CONTENTS_WATER, CONTENTS_SLIME, CONTENTS_LAVA, CONTENTS_SOLID,
		CONTENTS_WATER | CONTENTS_CURRENT_0 };
	uint64_t	h = fold_args (0x504F494E54ULL, point, 3);

	world_chain = mix64 (world_chain ^ h);
	world_calls++;
	return contents[(h >> 32) % (sizeof(contents) / sizeof(contents[0]))];
}

// ---- the tape ----

// a record: a walking player a little above a floor, standing still
static void base_record (pmove_t *pm, pmstep_t *step)
{
	memset (pm, 0, sizeof(*pm));
	memset (step, 0, sizeof(*step));
	pm->s.origin[2] = 200;
	pm->s.gravity = 800;
	pm->s.runscale = 128;
	pm->cmd.msec = 25;
	pm->cmd.forwardmove = 200;
	pm->trace = world_trace;
	pm->pointcontents = world_pointcontents;
}

// fills every field of the state and the command with lo (the limits of the wire), or with hi
static void limit_record (pmove_t *pm, int hi)
{
	int		i;

	for (i = 0; i < 3; i++)
	{
		pm->s.origin[i] = pm->s.velocity[i] = pm->s.delta_angles[i] = pm->cmd.angles[i] = (short)(hi ? 32767 : -32768);
	}
	pm->s.gravity = pm->cmd.forwardmove = pm->cmd.sidemove = pm->cmd.upmove = (short)(hi ? 32767 : -32768);
	pm->s.pm_flags = pm->s.pm_time = pm->s.runscale = pm->cmd.msec = pm->cmd.buttons = pm->cmd.impulse = pm->cmd.lightlevel = (byte)(hi ? 255 : 0);
}

// edge record i: 0 all minimum, 1 all maximum, 2 to 11 each pm_type, then single fields at their limits
static void edge_record (int i, pmove_t *pm, pmstep_t *step)
{
	base_record (pm, step);
	if (i < 2)
		limit_record (pm, i);
	else if (i < 12)
		pm->s.pm_type = (pmtype_t)(i - 2);
	else switch (i - 12)
	{
	case 0: pm->cmd.msec = 0; break;
	case 1: pm->cmd.msec = 255; break;
	case 2: pm->s.runscale = 0; break;
	case 3: pm->s.runscale = 255; break;
	case 4: pm->s.pm_flags = 255; break;
	case 5: pm->s.pm_flags = PMF_DUCKED; break;
	case 6: pm->s.pm_flags = PMF_ON_GROUND | PMF_JUMP_HELD; break;
	case 7: pm->s.pm_flags = PMF_TIME_WATERJUMP; pm->s.pm_time = 255; break;
	case 8: pm->s.pm_flags = PMF_TIME_TELEPORT; pm->s.pm_time = 255; break;
	case 9: pm->snapinitial = true; break;
	case 10: step->snap_nearest = true; break;
	case 11: pm->snapinitial = true; step->snap_nearest = true; break;
	case 12: pm->cmd.upmove = 400; pm->cmd.buttons = 255; break;
	case 13: pm->s.gravity = 0; break;
	case 14: pm->s.gravity = -32768; break;
	case 15: pm->s.origin[0] = pm->s.origin[1] = pm->s.origin[2] = 0; break;
	case 16: pm->s.velocity[0] = pm->s.velocity[1] = pm->s.velocity[2] = 32767; break;
	case 17: pm->cmd.angles[0] = 32767; pm->cmd.angles[1] = -32768; break;
	case 18: pm->s.delta_angles[0] = 32767; pm->s.delta_angles[2] = -32768; break;
	case 19: pm->cmd.forwardmove = pm->cmd.sidemove = 0; break;
	default: pm->s.pm_type = PM_CAR; pm->cmd.forwardmove = -400; pm->cmd.sidemove = 400; break;
	}
}

static short pick_short (rng_t *r, int wide, int span)
{
	return wide ? (short)(uint16_t)rng_next (r) : (short)((int)rng_below (r, (uint32_t)(2 * span + 1)) - span);
}

// a random record: mostly walking and the vehicles, positions near the floor, the usual commands with some wild ones
static void random_record (rng_t *r, pmove_t *pm, pmstep_t *step)
{
	static const short	moves[] = { -400, -200, 0, 0, 200, 400 };
	int			i;

	base_record (pm, step);
	pm->s.pm_type = rng_below (r, 100) < 55 ? PM_NORMAL : (pmtype_t)rng_below (r, PM_FREEZE + 1);
	for (i = 0; i < 3; i++)
	{
		pm->s.origin[i] = pick_short (r, rng_below (r, 10) == 0, i == 2 ? 3000 : 32000);
		pm->s.velocity[i] = pick_short (r, rng_below (r, 20) == 0, 3200);
		pm->s.delta_angles[i] = pick_short (r, 1, 0);
		pm->cmd.angles[i] = pick_short (r, 1, 0);
	}
	if (rng_below (r, 2))
		pm->s.origin[2] = (short)rng_below (r, 64 * 8);
	pm->s.pm_flags = (byte)(rng_below (r, 3) ? rng_next (r) & 0x3F : rng_below (r, 256));
	pm->s.pm_time = (byte)(rng_below (r, 4) ? 0 : rng_below (r, 256));
	pm->s.gravity = rng_below (r, 10) ? 800 : pick_short (r, 1, 0);
	pm->s.runscale = (byte)rng_below (r, 256);
	pm->cmd.msec = (byte)(rng_below (r, 20) ? 1 + rng_below (r, 100) : rng_below (r, 256));
	pm->cmd.buttons = (byte)rng_below (r, 256);
	pm->cmd.forwardmove = rng_below (r, 10) ? moves[rng_below (r, 6)] : pick_short (r, 1, 0);
	pm->cmd.sidemove = rng_below (r, 10) ? moves[rng_below (r, 6)] : pick_short (r, 1, 0);
	pm->cmd.upmove = rng_below (r, 10) ? moves[rng_below (r, 6)] : pick_short (r, 1, 0);
	pm->cmd.impulse = (byte)rng_below (r, 256);
	pm->cmd.lightlevel = (byte)rng_below (r, 256);
	pm->snapinitial = rng_below (r, 10) == 0;
	step->snap_nearest = rng_below (r, 2) != 0;
}

// ---- the digest of a step ----

typedef struct
{
	sha256_t	sha;
	uint32_t	words[96];
	int			count;
} tape_hash_t;

static void put (tape_hash_t *t, uint32_t v)
{
	t->words[t->count++] = v;
}

static void put_float (tape_hash_t *t, float f)
{
	put (t, bits_of (f));
}

static int ent_index (const struct edict_s *e)
{
	const char	*p = (const char *)e;
	const char	*base = (const char *)world_ents;

	if (!e)
		return -1;
	if (p < base || p >= base + sizeof(world_ents))
		return -2;
	return (int)((p - base) / sizeof(world_ents[0]));
}

// every output of a step
static void put_outputs (tape_hash_t *t, const pmove_t *pm, const pmstep_t *step)
{
	int		i;

	put (t, (uint32_t)pm->s.pm_type);
	for (i = 0; i < 3; i++)
	{
		put (t, (uint32_t)(int32_t)pm->s.origin[i]);
		put (t, (uint32_t)(int32_t)pm->s.velocity[i]);
		put (t, (uint32_t)(int32_t)pm->s.delta_angles[i]);
		put_float (t, pm->viewangles[i]);
		put_float (t, pm->mins[i]);
		put_float (t, pm->maxs[i]);
		put_float (t, step->vehicle_vec[i]);
	}
	put (t, pm->s.pm_flags);
	put (t, pm->s.pm_time);
	put (t, (uint32_t)(int32_t)pm->s.gravity);
	put (t, pm->s.runscale);
	put (t, (uint32_t)pm->numtouch);
	for (i = 0; i < pm->numtouch && i < MAXTOUCH; i++)
		put (t, (uint32_t)ent_index (pm->touchents[i]));
	put_float (t, pm->viewheight);
	put (t, (uint32_t)ent_index (pm->groundentity));
	put (t, (uint32_t)pm->watertype);
	put (t, (uint32_t)pm->waterlevel);
	put (t, (uint32_t)pm->footsteptype);
	put (t, (uint32_t)pm->wall_collision);
}

// the words so far, as little-endian bytes, into the hash; none left
static void flush (tape_hash_t *t)
{
	uint8_t		bytes[sizeof(t->words)];
	int			i;

	for (i = 0; i < t->count; i++)
	{
		bytes[4 * i] = (uint8_t)t->words[i];
		bytes[4 * i + 1] = (uint8_t)(t->words[i] >> 8);
		bytes[4 * i + 2] = (uint8_t)(t->words[i] >> 16);
		bytes[4 * i + 3] = (uint8_t)(t->words[i] >> 24);
	}
	SHA256_Update (&t->sha, bytes, (size_t)t->count * 4);
	t->count = 0;
}

// the result, and when the step was accepted every output of it
static void hash_step (tape_hash_t *t, qboolean ok, const pmove_t *pm, const pmstep_t *step)
{
	put (t, ok ? 1u : 0u);
	put (t, (uint32_t)world_calls);
	put (t, (uint32_t)world_chain);
	put (t, (uint32_t)(world_chain >> 32));
	if (ok)
		put_outputs (t, pm, step);
	flush (t);
}

// the SHA-256 of a step's outputs: two equal ones are two equal states
static void outputs_digest (const pmove_t *pm, const pmstep_t *step, char *hex)
{
	tape_hash_t	t;

	SHA256_Init (&t.sha);
	t.count = 0;
	put_outputs (&t, pm, step);
	flush (&t);
	SHA256_Hex (&t.sha, hex);
}

typedef struct
{
	char	digest[SHA256_HEX];		// of every record's checked outputs
	int		refused;				// steps the module or the checks refused
	int		changed;				// refused steps that changed pm or step (none may)
} tape_result_t;

// runs the first count records of the tape on m
static void run_tape (movecode_t *m, int count, tape_result_t *res)
{
	tape_hash_t	t;
	rng_t		r;
	pmove_t		pm;
	pmstep_t	step;
	char		why[128], before[SHA256_HEX], after[SHA256_HEX];
	int			i;

#if defined(_MSC_VER) && defined(_M_IX86)
	_controlfp (_PC_24, _MCW_PC);	// the engine's x87 precision (win32/sys_win.c)
#endif
	memset (res, 0, sizeof(*res));
	SHA256_Init (&t.sha);
	t.count = 0;
	r.s = TAPE_SEED;
	world_reset ();
	for (i = 0; i < count; i++)
	{
		qboolean	ok;

		if (i < EDGE_COUNT)
			edge_record (i, &pm, &step);
		else
			random_record (&r, &pm, &step);
		outputs_digest (&pm, &step, before);
		ok = Movecode_Run (m, &pm, &step, NULL, NULL, why, sizeof(why));
		if (!ok)
		{
			res->refused++;
			outputs_digest (&pm, &step, after);
			if (strcmp (before, after))
				res->changed++;
		}
		hash_step (&t, ok, &pm, &step);
	}
	SHA256_Hex (&t.sha, res->digest);
}

static movecode_t *open_module (void)
{
	char	why[128];

	return Movecode_Open (move_wasm, MOVE_WASM_LENGTH, why, sizeof(why));
}

// ---- the cases ----

// an empty buffer is no module
static void test_empty_refused (void)
{
	char	why[128];

	Fake_Reset ();
	TEST_CHECK (Movecode_Open ((const byte *)"", 0, why, sizeof(why)) == NULL);
	TEST_CHECK (why[0] != 0);
}

static void test_module_opens (void)
{
	char		hash[SHA256_HEX];
	movecode_t	*m;
	int			blocks;

	Fake_Reset ();
	FakeFS_Reset ();
	blocks = fake_zone_blocks;
	SHA256_Of (move_wasm, MOVE_WASM_LENGTH, hash);
	TEST_CHECK (!strcmp (hash, MOVE_WASM_SHA256));
	m = open_module ();
	TEST_ASSERT (m != NULL);
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

static void test_tape_digest (void)
{
	tape_result_t	res;
	movecode_t		*m;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	run_tape (m, EDGE_COUNT + TAPE_RANDOM, &res);
	Movecode_Close (m);
	TEST_CHECK (res.refused == 0);		// the module is Pmove, whose every output the bridge takes
	TEST_CHECK (!strcmp (res.digest, BLESSED_DIGEST));
	TEST_MSG ("digest %s, %d of %d steps refused", res.digest, res.refused, EDGE_COUNT + TAPE_RANDOM);
}

static void test_tape_refusals_leave_pm (void)
{
	tape_result_t	res;
	movecode_t		*m;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	run_tape (m, EDGE_COUNT + REPEAT_RECORDS, &res);
	Movecode_Close (m);
	TEST_CHECK (res.changed == 0);
	TEST_MSG ("%d refused steps changed pm or step", res.changed);
}

// the tape twice on one instance: the memory is restored before every call, so the second run starts as the first did
static void test_tape_same_instance (void)
{
	tape_result_t	first, second;
	movecode_t		*m;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	run_tape (m, EDGE_COUNT + REPEAT_RECORDS, &first);
	run_tape (m, EDGE_COUNT + REPEAT_RECORDS, &second);
	Movecode_Close (m);
	TEST_CHECK (!strcmp (first.digest, second.digest));
	TEST_MSG ("first %s, second %s", first.digest, second.digest);
}

// a second instance of the module, opened while the first is open, gives the digest of the first
static void test_tape_second_instance (void)
{
	tape_result_t	first, second;
	movecode_t		*a, *b;

	Fake_Reset ();
	a = open_module ();
	b = open_module ();
	TEST_ASSERT (a != NULL && b != NULL);
	run_tape (a, EDGE_COUNT + REPEAT_RECORDS, &first);
	run_tape (b, EDGE_COUNT + REPEAT_RECORDS, &second);
	Movecode_Close (a);
	Movecode_Close (b);
	TEST_CHECK (!strcmp (first.digest, second.digest));
	TEST_MSG ("first %s, second %s", first.digest, second.digest);
}

// the world's answers do not depend on anything but the arguments' bits: the same call twice is answered twice alike
static void test_world_is_pure (void)
{
	vec3_t	a = { 1, 2, 3 }, b = { -4, 5, 6 }, c = { 7, 8, 9 }, d = { 10, 11, 12 };
	trace_t	one, two;
	int		i;

	Fake_Reset ();
	world_reset ();
	for (i = 0; i < 200; i++)
	{
		a[0] = (float)i;
		one = world_trace (a, b, c, d);
		two = world_trace (a, b, c, d);
		TEST_CHECK (VectorCompare (one.endpos, two.endpos) && one.fraction == two.fraction && one.ent == two.ent);
		TEST_CHECK (world_pointcontents (a) == world_pointcontents (a));
		TEST_CHECK (one.fraction >= 0 && one.fraction <= 1);
	}
	TEST_CHECK (world_calls == 200 * 4);
}

TEST_LIST = {
	{ "empty_refused", test_empty_refused },
	{ "module_opens", test_module_opens },
	{ "tape_digest", test_tape_digest },
	{ "tape_refusals_leave_pm", test_tape_refusals_leave_pm },
	{ "tape_same_instance", test_tape_same_instance },
	{ "tape_second_instance", test_tape_second_instance },
	{ "world_is_pure", test_world_is_pure },
	{ NULL, NULL }
};
