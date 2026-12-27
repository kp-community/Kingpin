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
// The oriented tape (kp_trace_oriented) has a probe module of its own, which copies a query of 22 words from its state
// record into a kpm_otrace_t in its memory, calls the import and copies the answer's 15 words back, with integer loads
// and stores only. Its tape is edge records (each limit and one float step past it, NaN and the infinities in every
// member, the tolerance's edges, a left-handed set, mins above maxs, masks) and then seeded random records, most of
// them valid.
// The world of its calls answers from a hash of the call's argument bits as the other does. Every step's result, its
// reason when refused, the state record and the outputs are hashed.
//
// The sphere tape (kp_trace_sphere) runs the probe module of movedecl.h, which copies a query of 8 words from its state
// record into a kpm_strace_t in its memory, calls the import and copies the record back, with integer loads and stores
// only. Its tape is edge records (each limit and one float step past it, NaN and the infinities in every member, the
// radius's ends and -0.0, masks, a position test) and then seeded random records, most of them valid. The world of its
// calls answers from a hash of the call's argument bits (the shape's radius, and that it has no box, included).
//
// To bless (after a change of the module, of qcommon/pmove.c, of qcommon/movecode.c or of the tape): run
// test_movecode_tape, copy the digest that tape_digest (or tape_oriented, tape_sphere) reports into BLESSED_DIGEST
// (BLESSED_ORIENTED, BLESSED_SPHERE), run it again, and say in the commit why it changed. The reasons of refused steps
// are hashed: rewording a kp_trace_oriented refusal reason in qcommon/movecode.c moves BLESSED_ORIENTED, and a
// kp_trace_sphere one moves BLESSED_SPHERE. Both tapes are refused only for a coordinate or a radius, whose reasons hold no float.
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
//   kp_trace_oriented  the oriented tape (edge records, then random ones) in a world of the same kind:
//                      the blessed digest, with steps taken and refused                      tape_oriented
//                      the oriented tape on a second instance and again: the same digest     tape_oriented_instance
//   kp_trace_sphere    the sphere tape (edge records, then random ones) in a world of the same kind:
//                      the blessed digest, with steps taken and refused; a refused step leaves   tape_sphere
//                      the state record and the outputs as they were
//                      the sphere tape on a second instance and again: the same digest           tape_sphere_instance
#include <float.h>
#include <math.h>

#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../qcommon/movecode.h"
#include "../movecode/move_wasm.h"
#include "movedecl.h"

#define BLESSED_DIGEST	"469c70bf049fcd6fe66bcfddb5f12d8fa0095f60d4352dd8b260345804ea74b0"
#define BLESSED_ORIENTED	"6fc136052e2251b282446963d0005c4db7dacd13834488fa4d3654a6160b4637"
#define BLESSED_SPHERE	"1bc83d520880f2d4f7704762eeae1fba45d20c5ca914d43bfebef77178a0cb1d"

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

// the answer to a trace from start to end, from the generator r
static trace_t world_answer (rng_t *r, const vec_t *start, const vec_t *end)
{
	static const int	contents[] = { 0, CONTENTS_SOLID, CONTENTS_SOLID, CONTENTS_WINDOW, CONTENTS_WATER, CONTENTS_LAVA, CONTENTS_SLIME,
		CONTENTS_SOLID | CONTENTS_PLAYERCLIP, CONTENTS_MONSTER, CONTENTS_LADDER };
	trace_t		tr;
	uint32_t	kind;
	int			i;

	memset (&tr, 0, sizeof(tr));
	tr.surface = &world_surfaces[0];
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	kind = rng_below (r, 10);
	if (kind < 3)
	{	// nothing in the way; the server's world names the world entity on a miss too
		if (rng_below (r, 2))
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
	tr.startsolid = rng_below (r, 8) == 0;
	tr.fraction = rng_below (r, 5) == 0 ? 0 : float_of (make_bits (r, 112, 15) & 0x7FFFFFFF);
	for (i = 0; i < 3; i++)
		tr.endpos[i] = float_of (make_bits (r, 100, 39));
	if (rng_below (r, 2))
		VectorSet (tr.plane.normal, 0, 0, 1);
	else
		for (i = 0; i < 3; i++)
			tr.plane.normal[i] = float_of (make_bits (r, 120, 8));
	tr.plane.dist = float_of (make_bits (r, 100, 39));
	tr.plane.type = (byte)rng_below (r, 6);
	tr.plane.signbits = (byte)rng_below (r, 8);
	tr.contents = contents[rng_below (r, sizeof(contents) / sizeof(contents[0]))];
	tr.surface = &world_surfaces[rng_below (r, NUM_SURFACES)];
	if (rng_below (r, 3) == 0)
		tr.ent = (struct edict_s *)&world_ents[rng_below (r, NUM_ENTS)];
	return tr;
}

static trace_t world_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	rng_t		r;

	r.s = fold_args (fold_args (fold_args (fold_args (0x5452414345ULL, start, 3), mins, 3), maxs, 3), end, 3);
	world_chain = mix64 (world_chain ^ r.s);
	world_calls++;
	return world_answer (&r, start, end);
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
	uint32_t	words[128];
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

// ---- the oriented tape ----

#define OQUERY_WORDS	22			// a query: start, end, mins, maxs, the axes (21 floats' bits) and the mask
#define OANSWER_WORDS	15			// the answer: a kpm_trace_t
#define OSTATE_WORDS	(OQUERY_WORDS + OANSWER_WORDS)
#define OPROBE_STATE	4096		// where the probe keeps its state record
#define OPROBE_RECORD	8192		// the kpm_otrace_t the probe builds
#define OEDGE_MAX		256
#define OTAPE_RANDOM	20000
#define OTAPE_REPEAT	2000
#define OTAPE_SEED		0x6B70696E6F726965ULL

_Static_assert (OQUERY_WORDS * 4 == offsetof (kpm_otrace_t, out) && OSTATE_WORDS * 4 == sizeof(kpm_otrace_t)
	&& OANSWER_WORDS * 4 == sizeof(kpm_trace_t), "the probe's state record is a kpm_otrace_t's words");

// the world of the oriented traces: an answer from the argument bits, as the world of the other host calls
static uint64_t fold_word (uint64_t h, uint32_t v)
{
	return mix64 (h ^ v) + 0x9E3779B97F4A7C15ULL;
}

static trace_t world_oriented (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	const cmobox_t	*box = shape->box;
	rng_t			r;
	int				i;

	r.s = fold_args (fold_args (0x4F5249454E54ULL, start, 3), end, 3);
	r.s = fold_args (fold_args (r.s, box->mins, 3), box->maxs, 3);
	for (i = 0; i < 3; i++)
		r.s = fold_args (r.s, box->axis[i], 3);
	r.s = fold_word (fold_word (r.s, (uint32_t)mask), (uint32_t)mover);
	world_chain = mix64 (world_chain ^ r.s);
	world_calls++;
	return world_answer (&r, start, end);
}

// the probe module: kp_move copies the query words of its state record into a kpm_otrace_t at OPROBE_RECORD (the
// answer's words there are 0 from the module's first memory image), calls kp_trace_oriented with it, copies the
// answer's words back
// to the state record and writes the answer's ent as groundentity. It declares mode 0 and 37 integer words
#define OPROBE_MOVE \
	0x01, 0x01, I32, \
	CONST0, 0x21, 0x00, \
	0x03, 0x40, \
		0x20, 0x00, 0x20, 0x00, LOAD (LEB2 (OPROBE_STATE)), STORE (LEB2 (OPROBE_RECORD)), \
		0x20, 0x00, 0x41, 0x04, 0x6A, 0x22, 0x00, \
		0x41, 0xD8, 0x00, 0x47, 0x0D, 0x00,					/* again while i != 88 */ \
	0x0B, \
	0x41, 0x80, 0xC0, 0x00, 0x41, 0x94, 0x01, 0x10, 0x00,		/* kp_trace_oriented (OPROBE_RECORD, 148) */ \
	0x03, 0x40, \
		0x20, 0x00, 0x20, 0x00, LOAD (LEB2 (OPROBE_RECORD)), STORE (LEB2 (OPROBE_STATE)), \
		0x20, 0x00, 0x41, 0x04, 0x6A, 0x22, 0x00, \
		0x41, 0x94, 0x01, 0x47, 0x0D, 0x00,					/* again while i != 148 */ \
	0x0B, \
	CONST0, CONST0, LOAD (LEB2 (OPROBE_RECORD + 144)), STORE (IO_OUT_GROUND), \
	0x0B

#define OPROBE_DATA_BYTES	(4 + (int)sizeof(kpm_decl_t))

static movecode_t *open_probe (void)
{
	static const byte	head[] = {
		HEADER, TYPES_OTRACE, IMPORTS_OTRACE,
		SECTION (3, 0x03, 0x01, 0x00, 0x01),
		MEMORY_ONE,
		SECTION (7, 0x04, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x01, NAME_MOVE, 0x00, 0x02, NAME_DECL, 0x00, 0x03),
		SECTION (10, 0x03, BODY_IO, BODY (OPROBE_MOVE), MOVEDECL_BODY_DECL),
		11, LEB2 (1 + 7 + OPROBE_DATA_BYTES), 0x01, 0x00, 0x41, 0xFC, 0x0F, 0x0B, LEB2 (OPROBE_DATA_BYTES),
	};
	byte				data[sizeof(head) + OPROBE_DATA_BYTES];
	int32_t				at = MOVEDECL_DECL;
	kpm_decl_t			decl;
	char				why[128];

	memset (&decl, 0, sizeof(decl));
	decl.size = sizeof(decl);
	decl.num_modes = 1;
	decl.modes[0] = PM_NORMAL;
	decl.state_ints = OSTATE_WORDS;
	decl.state_offset = OPROBE_STATE;
	memcpy (data, head, sizeof(head));
	memcpy (data + sizeof(head), &at, sizeof(at));
	memcpy (data + sizeof(head) + sizeof(at), &decl, sizeof(decl));
	return Movecode_Open (data, sizeof(data), why, sizeof(why));
}

// ---- the queries ----

typedef struct
{
	uint32_t	w[OQUERY_WORDS];
} oquery_t;

static const float	axis_identity[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };

// start (0, 0, 64), end (0, 0, -64), mins -16 -16 -24, maxs 16 16 32, the upright axes, and a mask
static void oquery_base (oquery_t *q)
{
	static const float	values[12] = { 0, 0, 64, 0, 0, -64, -16, -16, -24, 16, 16, 32 };
	int					i;

	for (i = 0; i < 12; i++)
		q->w[i] = bits_of (values[i]);
	for (i = 0; i < 9; i++)
		q->w[12 + i] = bits_of (axis_identity[i]);
	q->w[21] = CONTENTS_SOLID | CONTENTS_WINDOW | CONTENTS_MONSTER;
}

static void oquery_set (oquery_t *q, int i, float f)
{
	q->w[i] = bits_of (f);
}

static void oquery_axes (oquery_t *q, const float axes[9])
{
	int		i;

	for (i = 0; i < 9; i++)
		q->w[12 + i] = bits_of (axes[i]);
}

typedef struct
{
	oquery_t	q[OEDGE_MAX];
	int			count;
} oedges_t;

static void oedge_add (oedges_t *e, const oquery_t *q)
{
	TEST_ASSERT (e->count < OEDGE_MAX);
	e->q[e->count++] = *q;
}

// base with word i set to f
static void oedge_word (oedges_t *e, int i, float f)
{
	oquery_t	q;

	oquery_base (&q);
	oquery_set (&q, i, f);
	oedge_add (e, &q);
}

// the axes a trace may be given and may not: unit length and right angles within KPM_AXIS_TOLERANCE, or past it
static void oedge_axes (oedges_t *e)
{
	const float		tol = KPM_AXIS_TOLERANCE, scale = 1.0f + 1.0f / 8192;
	oquery_t		q;
	float			axes[9];

	oedge_word (e, 12, 2);
	oedge_word (e, 12, -2);
	oedge_word (e, 12, nextafterf (2, INFINITY));
	oedge_word (e, 12, nextafterf (scale, 0));
	oedge_word (e, 12, nextafterf (scale, INFINITY));
	oedge_word (e, 12, 2 - scale);
	oedge_word (e, 20, 0);
	oedge_word (e, 20, -1);						// a left-handed set
	oedge_word (e, 15, tol);
	oedge_word (e, 15, -tol);
	oedge_word (e, 15, nextafterf (tol, INFINITY));
	oedge_word (e, 15, nextafterf (-tol, -INFINITY));
	oquery_base (&q);
	memcpy (axes, axis_identity, sizeof(axes));
	axes[0] = axes[4] = 0;
	axes[1] = axes[3] = 1;						// axes 0 and 1 swapped: left-handed
	oquery_axes (&q, axes);
	oedge_add (e, &q);
}

// the edge queries: each limit and one float step past it, NaN and the infinities in every float, the order of the box,
// the axes, the masks, a position test
static void oedges_build (oedges_t *e)
{
	static const uint32_t	masks[] = { 0, 1, 0x80000000u, 0xFFFFFFFFu };
	static const uint32_t	nonfinite[] = { 0x7FC00000u, 0x7F800001u, 0x7F800000u, 0xFF800000u };
	oquery_t				q;
	int						i, j;

	e->count = 0;
	oquery_base (&q);
	oedge_add (e, &q);
	for (i = 0; i < 12; i++)
	{
		float	limit = i < 6 ? KPM_MAX_COORD : KPM_MAX_EXTENT;

		oedge_word (e, i, limit);
		oedge_word (e, i, -limit);
		oedge_word (e, i, nextafterf (limit, INFINITY));
		oedge_word (e, i, nextafterf (-limit, -INFINITY));
	}
	for (i = 0; i < 21; i++)
		for (j = 0; j < 4; j++)
		{
			oquery_base (&q);
			q.w[i] = nonfinite[j];
			oedge_add (e, &q);
		}
	for (i = 0; i < 3; i++)
	{
		oquery_base (&q);
		q.w[6 + i] = q.w[9 + i];
		oedge_add (e, &q);						// mins[i] equal to maxs[i]
		oquery_base (&q);
		oquery_set (&q, 6 + i, nextafterf (float_of (q.w[9 + i]), INFINITY));
		oedge_add (e, &q);						// and one float step above it
	}
	oedge_axes (e);
	for (i = 0; i < (int)(sizeof(masks) / sizeof(masks[0])); i++)
	{
		oquery_base (&q);
		q.w[21] = masks[i];
		oedge_add (e, &q);
	}
	oquery_base (&q);
	memcpy (&q.w[3], &q.w[0], 3 * sizeof(q.w[0]));
	oedge_add (e, &q);							// start equal to end
}

// axes that are exact turns of the upright set, near-exact ones (the first OAXES_VALID) and ones past the tolerance
#define OAXES_VALID		11
static const float	axis_table[][9] = {
	{ 1, 0, 0, 0, 1, 0, 0, 0, 1 },
	{ 0, 1, 0, -1, 0, 0, 0, 0, 1 },
	{ 0, 0, 1, 1, 0, 0, 0, 1, 0 },
	{ 0, 0, -1, 0, 1, 0, 1, 0, 0 },
	{ -1, 0, 0, 0, -1, 0, 0, 0, 1 },
	{ 0.6f, 0.8f, 0, -0.8f, 0.6f, 0, 0, 0, 1 },
	{ 0.8f, 0, 0.6f, 0, 1, 0, -0.6f, 0, 0.8f },
	{ 0.70710678f, 0.70710678f, 0, -0.70710678f, 0.70710678f, 0, 0, 0, 1 },
	{ 1.00006103515625f, 0, 0, 0, 1.00006103515625f, 0, 0, 0, 1.00006103515625f },
	{ 1, 0.0001220703125f, 0, 0, 1, 0, 0, 0, 1 },
	{ 0.9999f, 0, 0, 0, 1, 0, 0, 0, 1 },
	{ 1, 0.0005f, 0, 0, 1, 0, 0, 0, 1 },
	{ 1.001f, 0, 0, 0, 1, 0, 0, 0, 1 },
};

// a seeded query: most are valid
static void oquery_random (rng_t *r, oquery_t *q)
{
	int			i;
	uint32_t	swap, axes;

	for (i = 0; i < 6; i++)
		q->w[i] = rng_below (r, 128) ? make_bits (r, 100, 45) : (uint32_t)rng_next (r);
	for (i = 0; i < 3; i++)
	{
		q->w[6 + i] = make_bits (r, 100, 38) | 0x80000000u;
		q->w[9 + i] = make_bits (r, 100, 38) & 0x7FFFFFFFu;
		if (rng_below (r, 96) == 0)
		{
			swap = q->w[6 + i];
			q->w[6 + i] = q->w[9 + i];
			q->w[9 + i] = swap;
		}
		if (rng_below (r, 160) == 0)
			q->w[6 + rng_below (r, 6)] = (uint32_t)rng_next (r);
	}
	axes = rng_below (r, 16) ? OAXES_VALID : (uint32_t)(sizeof(axis_table) / sizeof(axis_table[0]));
	oquery_axes (q, axis_table[rng_below (r, axes)]);
	if (rng_below (r, 4) == 0)
		for (i = 0; i < 3; i++)
			q->w[12 + 3 * rng_below (r, 3) + i] ^= 0x80000000u;		// an axis turned about
	if (rng_below (r, 50) == 0)
		q->w[12 + rng_below (r, 9)] = (uint32_t)rng_next (r);
	q->w[21] = (uint32_t)rng_next (r);
}

// ---- the steps ----

typedef struct
{
	char	digest[SHA256_HEX];
	int		accepted, refused;
	int		changed;				// refused steps that changed the state or an output
} otape_result_t;

// one step of the probe: the command and state it is given, and what it answers
typedef struct
{
	pmove_t		pm;
	pmstep_t	step;
	pmstate_t	state;
	char		why[128];
} ostep_t;

// the step of the probe with query q and the world's mover; the state record is q and zeros before the step
static qboolean oriented_step (movecode_t *m, const oquery_t *q, int mover, ostep_t *s)
{
	pmworld_t	world;

	world.trace_shape = world_oriented;
	world.mover = mover;
	memset (&s->state, 0, sizeof(s->state));
	s->state.mode = PM_NORMAL;
	memcpy (s->state.words, q->w, sizeof(q->w));
	s->why[0] = 0;
	return Movecode_Run (m, &s->pm, &s->step, &s->state, &world, s->why, sizeof(s->why));
}

// the step's result, why when refused, the world's calls, the state record and the outputs, into the hash
static void ohash_step (tape_hash_t *t, qboolean ok, const ostep_t *s)
{
	int		i;

	if (!ok)
		SHA256_Update (&t->sha, s->why, strlen (s->why) + 1);
	put (t, ok ? 1u : 0u);
	put (t, (uint32_t)world_calls);
	put (t, (uint32_t)world_chain);
	put (t, (uint32_t)(world_chain >> 32));
	for (i = 0; i < OSTATE_WORDS; i++)
		put (t, (uint32_t)s->state.words[i]);
	put_outputs (t, &s->pm, &s->step);
	flush (t);
}

// a refused step that changed the state record or an output
static qboolean ostep_changed (const ostep_t *s, const oquery_t *q, const char *before)
{
	char	after[SHA256_HEX];
	int		i;

	outputs_digest (&s->pm, &s->step, after);
	if (strcmp (before, after) || memcmp (s->state.words, q->w, sizeof(q->w)))
		return true;
	for (i = OQUERY_WORDS; i < OSTATE_WORDS; i++)
		if (s->state.words[i])
			return true;
	return false;
}

// the edge queries and then count random ones on m
static void run_oriented (movecode_t *m, int count, otape_result_t *res)
{
	static oedges_t	edges;
	static ostep_t	s;
	tape_hash_t		t;
	rng_t			r;
	oquery_t		q;
	char			before[SHA256_HEX];
	int				i;

	memset (res, 0, sizeof(*res));
	oedges_build (&edges);
	SHA256_Init (&t.sha);
	t.count = 0;
	r.s = OTAPE_SEED;
	world_reset ();
	for (i = 0; i < edges.count + count; i++)
	{
		qboolean	ok;

		if (i < edges.count)
			q = edges.q[i];
		else
			oquery_random (&r, &q);
		base_record (&s.pm, &s.step);
		outputs_digest (&s.pm, &s.step, before);
		ok = oriented_step (m, &q, i & 1 ? 5 : -1, &s);
		if (ok)
			res->accepted++;
		else
		{
			res->refused++;
			res->changed += ostep_changed (&s, &q, before);
		}
		ohash_step (&t, ok, &s);
	}
	SHA256_Hex (&t.sha, res->digest);
}

// ---- the sphere tape ----

#define SQUERY_WORDS	8			// a query: start, end, the radius (7 floats' bits) and the mask
#define SEDGE_MAX		128
#define STAPE_RANDOM	20000
#define STAPE_REPEAT	2000
#define STAPE_SEED		0x6B70696E73706865ULL

_Static_assert (SQUERY_WORDS * 4 == offsetof (kpm_strace_t, out)
	&& SPROBE_QUERY + sizeof(kpm_strace_t) / 4 + SPROBE_AFTER == SPROBE_WORDS,
	"the probe's state record holds a kpm_strace_t's words");

// the world of the sphere traces: an answer from the argument bits, the shape's radius included
static trace_t world_sphere (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	rng_t			r;

	r.s = fold_args (fold_args (0x53504845524EULL, start, 3), end, 3);
	r.s = fold_word (fold_word (r.s, shape->box ? 1u : 0u), bits_of (shape->radius));
	r.s = fold_word (fold_word (r.s, (uint32_t)mask), (uint32_t)mover);
	world_chain = mix64 (world_chain ^ r.s);
	world_calls++;
	return world_answer (&r, start, end);
}

typedef struct
{
	uint32_t	w[SQUERY_WORDS];
} squery_t;

// start (0, 0, 64), end (0, 0, -64), radius 16 and a mask
static void squery_base (squery_t *q)
{
	static const float	values[7] = { 0, 0, 64, 0, 0, -64, 16 };
	int					i;

	for (i = 0; i < 7; i++)
		q->w[i] = bits_of (values[i]);
	q->w[7] = CONTENTS_SOLID | CONTENTS_WINDOW | CONTENTS_MONSTER;
}

typedef struct
{
	squery_t	q[SEDGE_MAX];
	int			count;
} sedges_t;

static void sedge_add (sedges_t *e, const squery_t *q)
{
	TEST_ASSERT (e->count < SEDGE_MAX);
	e->q[e->count++] = *q;
}

// base with word i set to bits
static void sedge_bits (sedges_t *e, int i, uint32_t bits)
{
	squery_t	q;

	squery_base (&q);
	q.w[i] = bits;
	sedge_add (e, &q);
}

// the edge queries: each limit and one float step past it, NaN and the infinities in every float, the radius's ends and
// -0.0, the masks, a position test
static void sedges_build (sedges_t *e)
{
	static const uint32_t	masks[] = { 0, 1, 0x80000000u, 0xFFFFFFFFu };
	static const uint32_t	nonfinite[] = { 0x7FC00000u, 0x7F800001u, 0x7F800000u, 0xFF800000u };
	static const float		radii[] = { 0, -0.0f, KPM_MAX_EXTENT, -KPM_MAX_EXTENT, 1e-30f, -1 };
	squery_t				q;
	int						i, j;

	e->count = 0;
	squery_base (&q);
	sedge_add (e, &q);
	for (i = 0; i < 6; i++)
	{
		sedge_bits (e, i, bits_of (KPM_MAX_COORD));
		sedge_bits (e, i, bits_of (-KPM_MAX_COORD));
		sedge_bits (e, i, bits_of (nextafterf (KPM_MAX_COORD, INFINITY)));
		sedge_bits (e, i, bits_of (nextafterf (-KPM_MAX_COORD, -INFINITY)));
	}
	for (i = 0; i < 7; i++)
		for (j = 0; j < 4; j++)
			sedge_bits (e, i, nonfinite[j]);
	for (i = 0; i < (int)(sizeof(radii) / sizeof(radii[0])); i++)
		sedge_bits (e, 6, bits_of (radii[i]));
	sedge_bits (e, 6, bits_of (nextafterf (KPM_MAX_EXTENT, INFINITY)));
	sedge_bits (e, 6, bits_of (nextafterf (0, -1)));
	for (i = 0; i < (int)(sizeof(masks) / sizeof(masks[0])); i++)
		sedge_bits (e, 7, masks[i]);
	squery_base (&q);
	memcpy (&q.w[3], &q.w[0], 3 * sizeof(q.w[0]));
	sedge_add (e, &q);							// start equal to end
	q.w[6] = 0;
	sedge_add (e, &q);							// and a point
}

// a seeded query: most are valid
static void squery_random (rng_t *r, squery_t *q)
{
	int			i;

	for (i = 0; i < 6; i++)
		q->w[i] = rng_below (r, 128) ? make_bits (r, 100, 45) : (uint32_t)rng_next (r);
	q->w[6] = make_bits (r, 100, 38) & 0x7FFFFFFFu;
	if (rng_below (r, 50) == 0)
		q->w[6] = rng_below (r, 2) ? 0 : 0x80000000u;
	if (rng_below (r, 96) == 0)
		q->w[6] |= 0x80000000u;
	if (rng_below (r, 160) == 0)
		q->w[6] = (uint32_t)rng_next (r);
	if (rng_below (r, 16) == 0)
		for (i = 0; i < 3; i++)
			q->w[3 + i] = q->w[i];				// a position test
	q->w[7] = (uint32_t)rng_next (r);
}

// ---- the sphere steps ----

// the state record of query q: the record's place and size, no kp_trace calls, one sphere call, the query
static void sstate_make (pmstate_t *state, const squery_t *q)
{
	memset (state, 0, sizeof(*state));
	state->mode = PM_NORMAL;
	state->words[0] = SPROBE_RECORD;
	state->words[1] = sizeof(kpm_strace_t);
	state->words[3] = 1;
	memcpy (&state->words[SPROBE_QUERY], q->w, sizeof(q->w));
}

// the step of the probe with query q and the world's mover; s->state is what the module left
static qboolean sphere_step (movecode_t *m, const squery_t *q, int mover, ostep_t *s)
{
	pmworld_t	world;

	world.trace_shape = world_sphere;
	world.mover = mover;
	sstate_make (&s->state, q);
	s->why[0] = 0;
	return Movecode_Run (m, &s->pm, &s->step, &s->state, &world, s->why, sizeof(s->why));
}

// the step's result, why when refused, the world's calls, the state record and the outputs, into the hash
static void shash_step (tape_hash_t *t, qboolean ok, const ostep_t *s)
{
	int		i;

	if (!ok)
		SHA256_Update (&t->sha, s->why, strlen (s->why) + 1);
	put (t, ok ? 1u : 0u);
	put (t, (uint32_t)world_calls);
	put (t, (uint32_t)world_chain);
	put (t, (uint32_t)(world_chain >> 32));
	for (i = 0; i < SPROBE_WORDS; i++)
		put (t, (uint32_t)s->state.words[i]);
	put_outputs (t, &s->pm, &s->step);
	flush (t);
}

// a refused step that changed the state record or an output
static qboolean sstep_changed (const ostep_t *s, const squery_t *q, const char *before)
{
	pmstate_t	state;
	char		after[SHA256_HEX];

	outputs_digest (&s->pm, &s->step, after);
	sstate_make (&state, q);
	return strcmp (before, after) || memcmp (state.words, s->state.words, sizeof(state.words));
}

// the edge queries and then count random ones on m
static void run_sphere (movecode_t *m, int count, otape_result_t *res)
{
	static sedges_t	edges;
	static ostep_t	s;
	tape_hash_t		t;
	rng_t			r;
	squery_t		q;
	char			before[SHA256_HEX];
	int				i;

	memset (res, 0, sizeof(*res));
	sedges_build (&edges);
	SHA256_Init (&t.sha);
	t.count = 0;
	r.s = STAPE_SEED;
	world_reset ();
	for (i = 0; i < edges.count + count; i++)
	{
		qboolean	ok;

		if (i < edges.count)
			q = edges.q[i];
		else
			squery_random (&r, &q);
		base_record (&s.pm, &s.step);
		outputs_digest (&s.pm, &s.step, before);
		ok = sphere_step (m, &q, i & 1 ? 5 : -1, &s);
		if (ok)
			res->accepted++;
		else
		{
			res->refused++;
			res->changed += sstep_changed (&s, &q, before);
		}
		shash_step (&t, ok, &s);
	}
	SHA256_Hex (&t.sha, res->digest);
}

// ---- the cases ----

// the oriented tape: the blessed digest; most steps are taken and many are refused
static void test_tape_oriented (void)
{
	otape_result_t	res;
	movecode_t		*m;

	Fake_Reset ();
	m = open_probe ();
	TEST_ASSERT (m != NULL);
	run_oriented (m, OTAPE_RANDOM, &res);
	Movecode_Close (m);
	TEST_CHECK (res.changed == 0);
	TEST_CHECK (res.accepted > OTAPE_RANDOM / 2 && res.refused > 100);
	TEST_CHECK (!strcmp (res.digest, BLESSED_ORIENTED));
	TEST_MSG ("digest %s, %d steps taken, %d refused", res.digest, res.accepted, res.refused);
}

// the oriented tape on a second instance and again on the first: the same digest
static void test_tape_oriented_instance (void)
{
	otape_result_t	first, second, again;
	movecode_t		*a, *b;

	Fake_Reset ();
	a = open_probe ();
	b = open_probe ();
	TEST_ASSERT (a != NULL && b != NULL);
	run_oriented (a, OTAPE_REPEAT, &first);
	run_oriented (b, OTAPE_REPEAT, &second);
	run_oriented (a, OTAPE_REPEAT, &again);
	Movecode_Close (a);
	Movecode_Close (b);
	TEST_CHECK (!strcmp (first.digest, second.digest) && !strcmp (first.digest, again.digest));
	TEST_MSG ("first %s, second %s, again %s", first.digest, second.digest, again.digest);
}

// the sphere probe module, opened
static movecode_t *open_sphere_probe (void)
{
	byte	data[SPROBE_MAX];
	char	why[128];

	return Movecode_Open (data, Sprobe_Make (data), why, sizeof(why));
}

// the sphere tape: the blessed digest; most steps are taken and many are refused, and a refused step changes nothing
static void test_tape_sphere (void)
{
	otape_result_t	res;
	movecode_t		*m;

	Fake_Reset ();
	m = open_sphere_probe ();
	TEST_ASSERT (m != NULL);
	run_sphere (m, STAPE_RANDOM, &res);
	Movecode_Close (m);
	TEST_CHECK (res.changed == 0);
	TEST_CHECK (res.accepted > STAPE_RANDOM / 2 && res.refused > 100);
	TEST_CHECK (!strcmp (res.digest, BLESSED_SPHERE));
	TEST_MSG ("digest %s, %d steps taken, %d refused", res.digest, res.accepted, res.refused);
}

// the sphere tape on a second instance and again on the first: the same digest
static void test_tape_sphere_instance (void)
{
	otape_result_t	first, second, again;
	movecode_t		*a, *b;

	Fake_Reset ();
	a = open_sphere_probe ();
	b = open_sphere_probe ();
	TEST_ASSERT (a != NULL && b != NULL);
	run_sphere (a, STAPE_REPEAT, &first);
	run_sphere (b, STAPE_REPEAT, &second);
	run_sphere (a, STAPE_REPEAT, &again);
	Movecode_Close (a);
	Movecode_Close (b);
	TEST_CHECK (!strcmp (first.digest, second.digest) && !strcmp (first.digest, again.digest));
	TEST_MSG ("first %s, second %s, again %s", first.digest, second.digest, again.digest);
}

TEST_LIST = {
	{ "empty_refused", test_empty_refused },
	{ "module_opens", test_module_opens },
	{ "tape_digest", test_tape_digest },
	{ "tape_refusals_leave_pm", test_tape_refusals_leave_pm },
	{ "tape_same_instance", test_tape_same_instance },
	{ "tape_second_instance", test_tape_second_instance },
	{ "world_is_pure", test_world_is_pure },
	{ "tape_oriented", test_tape_oriented },
	{ "tape_oriented_instance", test_tape_oriented_instance },
	{ "tape_sphere", test_tape_sphere },
	{ "tape_sphere_instance", test_tape_sphere_instance },
	{ NULL, NULL }
};
