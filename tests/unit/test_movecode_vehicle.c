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
// unit tests of the example vehicle movement module (tests/movecode/vehicle/, its bytes in vehicle_wasm.h) run through
// the movement modules' bridge and runtime (qcommon/movecode.c).
//
// The tape: EDGE_COUNT edge records (limits of the command, the values, the position and velocity of both widths, the
// gravity, and state records of extreme words), then TAPE_RANDOM records from a seeded integer generator, of both
// modes. One state record is carried from step to step as the server carries it, and becomes zeros of the new mode
// where the tape changes mode; most random records also carry the previous step's movement state. The world answers
// each trace, the body's oriented sweeps too, from a hash of the call's argument bits (the calls' number and order are
// hashed too), with no floating point arithmetic: every float it returns is built from bits and is finite. Every
// step's result, its outputs and the record's words are hashed with SHA-256; the hash must be the blessed one on every
// compiler and every platform.
//
// To bless (after a change of the module or of the tape): run test_movecode_vehicle, copy the digest that tape_digest
// reports into BLESSED_DIGEST, run it again, and say in the commit why it changed.
//
// Partitions (what, partition, case):
//
//   Movecode_Open  the vehicle module                   opens; runs 16 and 17, not 0; 3 values, 16 words  module_opens
//   Movecode_Run   the tape on a new instance           the blessed digest, no step refused               tape_digest
//                  the tape again on the same instance  the same digest                          tape_same_instance
//                  a flat floor, three power to weight  speeds ordered as power over weight, all above 0  three_cars
//                  the record zeroed before each step   another end position than with it kept       record_matters
//                  the bike up a ramp's foot and crest  onto the platform, no sweep from a solid      bike_climbs
//                  the body's sweeps                    oriented: kp_trace only for points                bike_climbs
//                  the bike turning, then straight on   leans into the turn, then stands up               bike_leans
//                  traces of the largest finite floats  every step taken, every float word finite    nonfinite_world
#include <float.h>
#include <limits.h>
#include <stdio.h>

#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../qcommon/movecode.h"
#include "../movecode/vehicle/vehicle_wasm.h"

#define BLESSED_DIGEST	"1289c6ee32f122c4811df574c5269685436f7a10652c6e997294ac2e23bf5861"

#define MODE_CAR		16
#define MODE_BIKE		17
#define NUM_VALUES		3			// the values the module declares
#define NUM_WORDS		16			// its record's words: 14 floats, 2 integers
#define NUM_FLOATS		14
#define WORD_LEAN		12			// the bike's lean, radians, to the right
#define EDGE_COUNT		24			// records of edge values, before the random ones
#define TAPE_RANDOM		20000		// records from the generator
#define REPEAT_RECORDS	2000		// the repeat run uses this many random records
#define TAPE_SEED		0x76656869636C6573ULL
#define NUM_ENTS		8			// the entities the world's traces can name
#define RAMP_X0			256			// the ramp (bike_climbs) rises a quarter of a unit a unit from here to RAMP_X1
#define RAMP_X1			512
#define RAMP_TOP		64			// the platform's height from RAMP_X1 on
#define FLOOR_Z			194			// eighths: a body's bottom a quarter unit above a floor at 0

// ---- the integer generator ----

typedef struct { uint64_t s; } rng_t;

static uint64_t scramble (uint64_t x)
{
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
	return x ^ (x >> 31);
}

static uint64_t next (rng_t *r)
{
	r->s += 0x9E3779B97F4A7C15ULL;
	return scramble (r->s);
}

static uint32_t below (rng_t *r, uint32_t n)
{
	return (uint32_t)(next (r) >> 32) % n;
}

static short any_short (rng_t *r)
{
	return (short)(uint16_t)next (r);
}

// ---- floats as bits ----

static float from_bits (uint32_t bits)
{
	float	f;

	memcpy (&f, &bits, sizeof(f));
	return f;
}

static uint32_t to_bits (float f)
{
	uint32_t	bits;

	memcpy (&bits, &f, sizeof(bits));
	return bits;
}

// a finite float of either sign with its exponent in lo .. lo + span - 1
static float some_float (rng_t *r, uint32_t lo, uint32_t span)
{
	uint32_t	sign = (uint32_t)(next (r) >> 63);

	return from_bits ((sign << 31) | ((lo + below (r, span)) << 23) | (uint32_t)(next (r) & 0x7FFFFF));
}

// ---- the tape's world: a pure function of the call's argument bits ----

static struct { int dummy; }	world_ents[NUM_ENTS];
static csurface_t				world_surface;
static uint64_t					world_chain;		// the calls so far, in order
static int						world_calls;

static uint64_t fold (uint64_t h, const vec_t *v)
{
	int		i;

	for (i = 0; i < 3; i++)
		h = scramble (h ^ to_bits (v[i])) + 0x9E3779B97F4A7C15ULL;
	return h;
}

static void world_reset (void)
{
	world_chain = 0;
	world_calls = 0;
}

static void some_normal (rng_t *r, trace_t *tr)
{
	int		i;

	if (below (r, 2))
		VectorSet (tr->plane.normal, 0, 0, 1);
	else
		for (i = 0; i < 3; i++)
			tr->plane.normal[i] = some_float (r, 100, 40);
}

// the answer for a call whose argument bits seeded r: a miss, a solid, a floor where the trace ends (a wheel touching)
// or starts, or anything finite
static trace_t world_answer (rng_t *r, const vec3_t start, const vec3_t end)
{
	trace_t		tr;
	uint32_t	kind;
	int			i;

	world_chain = scramble (world_chain ^ r->s);
	world_calls++;
	memset (&tr, 0, sizeof(tr));
	tr.surface = &world_surface;
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	kind = below (r, 8);
	if (below (r, 3) == 0)
		tr.ent = (struct edict_s *)&world_ents[below (r, NUM_ENTS)];
	if (kind < 2)
		return tr;
	tr.contents = CONTENTS_SOLID;
	if (kind == 2 || kind == 6)
	{	// a solid at the start: all the way, or only there
		tr.allsolid = kind == 2;
		tr.startsolid = true;
		tr.fraction = 0;
		VectorCopy (start, tr.endpos);
		some_normal (r, &tr);
		return tr;
	}
	if (kind < 6)
	{	// a floor where the trace ends: a fraction of 0.5 to 1
		tr.fraction = from_bits (0x3F000000 | (uint32_t)(next (r) & 0x7FFFFF));
		VectorSet (tr.plane.normal, 0, 0, 1);
		return tr;
	}
	tr.fraction = below (r, 4) == 0 ? 0 : from_bits (0x3F7FFFFF & (uint32_t)(next (r) | 0x3000000));
	for (i = 0; i < 3; i++)
		tr.endpos[i] = some_float (r, 100, 40);
	some_normal (r, &tr);
	return tr;
}

static trace_t world_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	rng_t	r;

	r.s = fold (fold (fold (fold (0x5645484943ULL, start), mins), maxs), end);
	return world_answer (&r, start, end);
}

static trace_t world_oriented (const vec3_t start, const vec3_t end, const cmobox_t *box, int mask, int mover)
{
	rng_t	r;
	int		i;

	r.s = fold (fold (fold (fold (0x4F5249454E54ULL, start), end), box->mins), box->maxs);
	for (i = 0; i < 3; i++)
		r.s = fold (r.s, box->axis[i]);
	r.s = scramble (scramble (r.s ^ (uint32_t)mask) ^ (uint32_t)mover);
	return world_answer (&r, start, end);
}

static int world_pointcontents (vec3_t point)
{
	uint64_t	h = fold (0x504F494E54ULL, point);

	world_chain = scramble (world_chain ^ h);
	world_calls++;
	return (h >> 40) & 1 ? CONTENTS_WATER : 0;
}

// ---- the tape ----

typedef struct
{
	pmove_t		pm;
	pmstep_t	step;
	pmwide_t	w;
	pmstate_t	state;
	pmworld_t	world;
} tape_step_t;

// a car standing on a floor at 0 with zeros in its record, full throttle ahead
static void base_record (tape_step_t *t, int mode)
{
	memset (t, 0, sizeof(*t));
	PM_SetType (&t->pm.s, mode);
	t->pm.s.origin[2] = FLOOR_Z;
	t->pm.s.gravity = 800;
	t->pm.cmd.msec = 25;
	t->pm.cmd.forwardmove = 400;
	t->pm.trace = world_trace;
	t->pm.pointcontents = world_pointcontents;
	t->world.trace_oriented = world_oriented;
	t->world.mover = -1;
	t->state.mode = mode;
}

static void fill_words (pmstate_t *state, uint32_t floats, uint32_t ints)
{
	int		i;

	for (i = 0; i < NUM_WORDS; i++)
		state->words[i] = (int)(i < NUM_FLOATS ? floats : ints);
}

static void wide_at (tape_step_t *t, int v)
{
	int		i;

	t->step.wide = &t->w;
	for (i = 0; i < 3; i++)
		t->w.origin[i] = t->w.velocity[i] = v;
}

// edge record i: limits of the command, the values, the state and the world's width, and records of extreme words
static void edge_record (int i, tape_step_t *t)
{
	base_record (t, i < 20 ? MODE_CAR : MODE_BIKE);
	switch (i % 20)
	{
	case 0: t->pm.cmd.msec = 0; break;
	case 1: t->pm.cmd.msec = 1; break;
	case 2: t->pm.cmd.msec = 255; t->pm.cmd.sidemove = 400; break;
	case 3: t->pm.cmd.forwardmove = 32767; t->pm.cmd.sidemove = -32768; break;
	case 4: t->pm.cmd.forwardmove = -32768; t->pm.cmd.sidemove = 32767; break;
	case 5: t->step.values[0] = t->step.values[1] = t->step.values[2] = INT_MAX; break;
	case 6: t->step.values[0] = t->step.values[1] = t->step.values[2] = INT_MIN; break;
	case 7: t->step.values[0] = t->step.values[1] = t->step.values[2] = -1; break;
	case 8: VectorSet (t->pm.s.origin, 32767, 32767, 32767); VectorSet (t->pm.s.velocity, 32767, 32767, 32767); break;
	case 9:
		VectorSet (t->pm.s.origin, -32768, -32768, -32768);
		VectorSet (t->pm.s.velocity, -32768, -32768, -32768);
		break;
	case 10: wide_at (t, INT_MAX); break;
	case 11: wide_at (t, INT_MIN); break;
	case 12: t->pm.s.gravity = 0; break;
	case 13: t->pm.s.gravity = -32768; break;
	case 14: t->pm.s.gravity = 32767; t->pm.snapinitial = true; break;
	case 15:
		VectorSet (t->pm.s.delta_angles, 32767, -32768, 32767);
		VectorSet (t->pm.cmd.angles, 32767, 32767, -32768);
		break;
	case 16: fill_words (&t->state, 0x7F7FFFFF, (uint32_t)INT_MIN); break;		// the largest floats
	case 17: fill_words (&t->state, 0xFF7FFFFF, (uint32_t)INT_MAX); break;
	case 18: fill_words (&t->state, 0x80000000, 0); break;						// minus zeros
	default: fill_words (&t->state, 0x00000001, 0xFFFFFFFF); break;				// the least denormals
	}
}

static void random_command (rng_t *r, usercmd_t *cmd)
{
	static const short	moves[] = { -400, -200, 0, 0, 200, 400, 400, 400 };
	int		i;

	cmd->msec = (byte)(below (r, 20) ? 1 + below (r, 100) : below (r, 256));
	cmd->forwardmove = below (r, 10) ? moves[below (r, 8)] : any_short (r);
	cmd->sidemove = below (r, 10) ? moves[below (r, 8)] : any_short (r);
	cmd->upmove = moves[below (r, 8)];
	cmd->buttons = (byte)below (r, 256);
	for (i = 0; i < 3; i++)
		cmd->angles[i] = below (r, 4) ? (short)(cmd->angles[i] + (int)below (r, 2001) - 1000) : any_short (r);
}

static int some_value (rng_t *r)
{
	static const int	values[] = { 0, 0, 0, 1, 60, 150, 400, 1000, 1200, 2000, 5000, 100000, -5, INT_MAX, INT_MIN };

	return below (r, 4) ? values[below (r, sizeof(values) / sizeof(values[0]))] : (int)(uint32_t)next (r);
}

// a new player: a mode, a position near the floor (now and then anywhere, or wide), a velocity, values
static void fresh_record (rng_t *r, tape_step_t *t)
{
	int		i;

	base_record (t, MODE_CAR + (int)below (r, 2));
	for (i = 0; i < 3; i++)
	{
		t->pm.s.origin[i] = below (r, 10) ? (short)((int)below (r, 20001) - 10000) : any_short (r);
		t->pm.s.velocity[i] = below (r, 10) ? (short)((int)below (r, 6401) - 3200) : any_short (r);
		t->pm.s.delta_angles[i] = any_short (r);
	}
	t->pm.s.origin[2] = below (r, 2) ? FLOOR_Z : (short)(FLOOR_Z + below (r, 400));
	t->pm.s.gravity = below (r, 10) ? 800 : any_short (r);
	t->pm.s.pm_flags = (byte)below (r, 256);
	t->pm.snapinitial = below (r, 10) == 0;
	t->step.snap_nearest = below (r, 2) != 0;
	if (below (r, 5) == 0)
	{
		t->step.wide = &t->w;
		for (i = 0; i < 3; i++)
		{
			t->w.origin[i] = below (r, 2) ? (int)(uint32_t)next (r) : t->pm.s.origin[i];
			t->w.velocity[i] = below (r, 4) ? t->pm.s.velocity[i] : (int)(uint32_t)next (r);
		}
	}
	for (i = 0; i < PM_NUM_VALUES; i++)
		t->step.values[i] = some_value (r);
}

// the next random record: mostly the same player with a new command, the state and record as the last step left them,
// now and then in the other mode; else a new player
static void random_record (rng_t *r, tape_step_t *t)
{
	if (below (r, 8) == 0)
		fresh_record (r, t);
	else
	{
		t->pm.snapinitial = false;
		if (below (r, 50) == 0)
			PM_SetType (&t->pm.s, MODE_CAR + MODE_BIKE - t->pm.s.pm_type);
	}
	random_command (r, &t->pm.cmd);
}

// ---- the digest ----

typedef struct
{
	sha256_t	sha;
	uint32_t	words[128];
	int			count;
} tape_hash_t;

static void put (tape_hash_t *h, uint32_t v)
{
	h->words[h->count++] = v;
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

// the words so far, as little-endian bytes, into the hash
static void flush (tape_hash_t *h)
{
	uint8_t		bytes[sizeof(h->words)];
	int			i;

	for (i = 0; i < h->count; i++)
	{
		bytes[4 * i] = (uint8_t)h->words[i];
		bytes[4 * i + 1] = (uint8_t)(h->words[i] >> 8);
		bytes[4 * i + 2] = (uint8_t)(h->words[i] >> 16);
		bytes[4 * i + 3] = (uint8_t)(h->words[i] >> 24);
	}
	SHA256_Update (&h->sha, bytes, (size_t)h->count * 4);
	h->count = 0;
}

// the step's result, the world's calls, every output when it was taken, and the record
static void hash_step (tape_hash_t *h, qboolean ok, const tape_step_t *t)
{
	const pmove_t	*pm = &t->pm;
	int				i;

	put (h, ok ? 1u : 0u);
	put (h, (uint32_t)world_calls);
	put (h, (uint32_t)world_chain);
	put (h, (uint32_t)(world_chain >> 32));
	if (ok)
	{
		put (h, (uint32_t)pm->s.pm_type);
		for (i = 0; i < 3; i++)
		{
			put (h, (uint32_t)(t->step.wide ? t->w.origin[i] : pm->s.origin[i]));
			put (h, (uint32_t)(t->step.wide ? t->w.velocity[i] : pm->s.velocity[i]));
			put (h, (uint32_t)(int32_t)pm->s.delta_angles[i]);
			put (h, to_bits (pm->viewangles[i]));
			put (h, to_bits (pm->mins[i]));
			put (h, to_bits (pm->maxs[i]));
			put (h, to_bits (t->step.vehicle_vec[i]));
		}
		put (h, pm->s.pm_flags);
		put (h, pm->s.pm_time);
		put (h, (uint32_t)(int32_t)pm->s.gravity);
		put (h, (uint32_t)pm->numtouch);
		put (h, to_bits (pm->viewheight));
		put (h, (uint32_t)ent_index (pm->groundentity));
		put (h, (uint32_t)pm->watertype);
		put (h, (uint32_t)pm->waterlevel);
		put (h, (uint32_t)pm->footsteptype);
		put (h, (uint32_t)pm->wall_collision);
	}
	put (h, (uint32_t)t->state.mode);
	for (i = 0; i < PM_STATE_WORDS; i++)
		put (h, (uint32_t)t->state.words[i]);
	flush (h);
}

// one step as the server takes it: a record of another mode becomes zeros of this one first
static qboolean step (movecode_t *m, tape_step_t *t)
{
	char	why[128];

	if (t->state.mode != t->pm.s.pm_type)
	{
		memset (t->state.words, 0, sizeof(t->state.words));
		t->state.mode = t->pm.s.pm_type;
	}
	return Movecode_Run (m, &t->pm, &t->step, &t->state, &t->world, why, sizeof(why));
}

typedef struct
{
	char	digest[SHA256_HEX];
	int		refused;
} tape_result_t;

static void run_tape (movecode_t *m, int count, tape_result_t *res)
{
	tape_hash_t	h;
	tape_step_t	t;
	rng_t		r;
	int			i;

	memset (res, 0, sizeof(*res));
	SHA256_Init (&h.sha);
	h.count = 0;
	r.s = TAPE_SEED;
	world_reset ();
	for (i = 0; i < count; i++)
	{
		qboolean	ok;

		if (i < EDGE_COUNT)
			edge_record (i, &t);
		else if (i == EDGE_COUNT)
			fresh_record (&r, &t);
		else
			random_record (&r, &t);
		ok = step (m, &t);
		res->refused += !ok;
		hash_step (&h, ok, &t);
	}
	SHA256_Hex (&h.sha, res->digest);
}

static movecode_t *open_module (void)
{
	char	why[128];

	return Movecode_Open (vehicle_wasm, VEHICLE_WASM_LENGTH, why, sizeof(why));
}

// ---- a flat floor at 0, for the cases that compare movements ----

static trace_t floor_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	trace_t	tr;
	float	from = start[2] + mins[2], to = end[2] + mins[2];
	int		i;

	memset (&tr, 0, sizeof(tr));
	tr.surface = &world_surface;
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	if (to >= 0)
		return tr;
	VectorSet (tr.plane.normal, 0, 0, 1);
	tr.startsolid = from < 0;
	tr.allsolid = from < 0;
	tr.fraction = from < 0 ? 0 : from / (from - to);
	for (i = 0; i < 3; i++)
		tr.endpos[i] = start[i] + tr.fraction * (end[i] - start[i]);
	tr.ent = (struct edict_s *)&world_ents[0];
	return tr;
}

// the floor's answer to a box turned to any axes: the lowest corner of the box is what meets it
static trace_t floor_oriented (const vec3_t start, const vec3_t end, const cmobox_t *box, int mask, int mover)
{
	vec3_t	mins = { 0, 0, 0 }, maxs = { 0, 0, 0 }, from, to;
	float	a, b;
	int		i;

	for (i = 0; i < 3; i++)
	{
		a = box->mins[i] * box->axis[i][2];
		b = box->maxs[i] * box->axis[i][2];
		mins[2] += a < b ? a : b;
	}
	VectorCopy (start, from);
	VectorCopy (end, to);
	return floor_trace (from, mins, maxs, to);
}

// count commands of 25 ms on the floor with the given command, from where t is; the record kept, or zeroed before each
static void drive (movecode_t *m, tape_step_t *t, int count, int forward, int side, qboolean keep)
{
	int		i;

	for (i = 0; i < count; i++)
	{
		t->pm.cmd.msec = 25;
		t->pm.cmd.forwardmove = (short)forward;
		t->pm.cmd.sidemove = (short)side;
		if (!keep)
			memset (t->state.words, 0, sizeof(t->state.words));
		TEST_CHECK (step (m, t));
	}
}

static void on_floor (tape_step_t *t, int mode)
{
	base_record (t, mode);
	t->pm.trace = floor_trace;
	t->world.trace_oriented = floor_oriented;
}

static float speed_of (const tape_step_t *t)
{
	return sqrtf ((float)(t->pm.s.velocity[0] * t->pm.s.velocity[0] + t->pm.s.velocity[1] * t->pm.s.velocity[1])) / 8;
}

static float word_float (const pmstate_t *state, int i)
{
	return from_bits ((uint32_t)state->words[i]);
}

// ---- the cases ----

static void test_module_opens (void)
{
	char		hash[SHA256_HEX];
	movecode_t	*m;
	int			values, words, blocks;

	Fake_Reset ();
	FakeFS_Reset ();
	blocks = fake_zone_blocks;
	SHA256_Of (vehicle_wasm, VEHICLE_WASM_LENGTH, hash);
	TEST_CHECK (!strcmp (hash, VEHICLE_WASM_SHA256));
	m = open_module ();
	TEST_ASSERT (m != NULL);
	TEST_CHECK (Movecode_Declares (m));
	TEST_CHECK (Movecode_Runs (m, MODE_CAR) && Movecode_Runs (m, MODE_BIKE));
	TEST_CHECK (!Movecode_Runs (m, PM_NORMAL) && !Movecode_Runs (m, 18));
	Movecode_Records (m, &values, &words);
	TEST_CHECK (values == NUM_VALUES && words == NUM_WORDS);
	TEST_MSG ("values %d, words %d", values, words);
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
	TEST_CHECK (res.refused == 0);		// the module holds every output and word to what the bridge takes
	TEST_CHECK (!strcmp (res.digest, BLESSED_DIGEST));
	TEST_MSG ("digest %s, %d of %d steps refused", res.digest, res.refused, EDGE_COUNT + TAPE_RANDOM);
}

// the tape twice on one instance: the memory is restored before every call, and the record is the only state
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

// five seconds of full throttle from rest: more power to the kilogram, more speed
static void test_three_cars (void)
{
	static const int	cars[3][NUM_VALUES] = { { 60, 1500, 0 }, { 150, 1200, 0 }, { 400, 1000, 0 } };
	tape_step_t	t;
	movecode_t	*m;
	float		speed[3];
	int			i;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	for (i = 0; i < 3; i++)
	{
		on_floor (&t, MODE_CAR);
		memcpy (t.step.values, cars[i], sizeof(cars[i]));
		drive (m, &t, 200, 400, 0, true);
		speed[i] = speed_of (&t);
	}
	Movecode_Close (m);
	TEST_CHECK (speed[0] > 0 && speed[0] < speed[1] && speed[1] < speed[2]);
	TEST_MSG ("speeds %.1f, %.1f, %.1f units a second", speed[0], speed[1], speed[2]);
}

// the record carries the car: the same commands with it zeroed before every step end elsewhere
static void test_record_matters (void)
{
	tape_step_t	kept, zeroed;
	movecode_t	*m;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	on_floor (&kept, MODE_CAR);
	on_floor (&zeroed, MODE_CAR);
	drive (m, &kept, 80, 400, 200, true);
	drive (m, &zeroed, 80, 400, 200, false);
	Movecode_Close (m);
	TEST_CHECK (kept.pm.s.origin[0] != zeroed.pm.s.origin[0] || kept.pm.s.origin[1] != zeroed.pm.s.origin[1]);
	TEST_MSG ("kept at %d %d, zeroed at %d %d", kept.pm.s.origin[0], kept.pm.s.origin[1], zeroed.pm.s.origin[0],
		zeroed.pm.s.origin[1]);
}

// a turn to the right at speed leans the bike to the right (the lean word and the roll it gives), and straight on it
// stands up again
static void test_bike_leans (void)
{
	tape_step_t	t;
	movecode_t	*m;
	float		turning, roll, straight;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	on_floor (&t, MODE_BIKE);
	drive (m, &t, 80, 400, 0, true);
	drive (m, &t, 40, 200, 400, true);
	turning = word_float (&t.state, WORD_LEAN);
	roll = t.step.vehicle_vec[2];
	drive (m, &t, 80, 200, 0, true);
	straight = word_float (&t.state, WORD_LEAN);
	Movecode_Close (m);
	TEST_CHECK (turning > 0.05f && roll > 2);
	TEST_CHECK (fabsf (straight) < 0.01f);
	TEST_MSG ("lean %.3f (roll %.1f) turning, %.4f straight on", turning, roll, straight);
}

// ---- a ramp: solid below z = 0, and below the slope z = (x - RAMP_X0) / 4 up to the platform at RAMP_TOP ----

// the box's lowest reach along the unit n: the support of its corners, from mins, maxs and axes
static float low_along (const float *n, const float *mins, const float *maxs, const vec3_t *axis)
{
	float	low = 0, a, b;
	int		i;

	for (i = 0; i < 3; i++)
	{
		float	along = DotProduct (n, axis[i]);

		a = mins[i] * along;
		b = maxs[i] * along;
		low += a < b ? a : b;
	}
	return low;
}

// how far above the ramp the box is when its origin is at p: clear of the floor and of the slope or the platform
static float ramp_gap (const vec3_t p, const float *mins, const float *maxs, const vec3_t *axis, vec3_t normal)
{
	static const float	up[3] = { 0, 0, 1 }, slope[3] = { -0.2425356f, 0, 0.9701425f };	// the slope's unit normal
	float	flat = p[2] + low_along (up, mins, maxs, axis);
	float	ramp = DotProduct (slope, p) + 0.2425356f * RAMP_X0 + low_along (slope, mins, maxs, axis);
	float	top = p[2] - RAMP_TOP + low_along (up, mins, maxs, axis);

	if (flat <= (ramp > top ? ramp : top))
	{
		VectorSet (normal, 0, 0, 1);
		return flat;
	}
	if (ramp > top)
		VectorCopy (slope, normal);
	else
		VectorSet (normal, 0, 0, 1);
	return ramp > top ? ramp : top;
}

static int	ramp_solid;		// ramp_sweep's answers that start inside the solid
static int	ramp_boxes;		// ramp_trace's calls with a box of some size: the body's, which must be oriented
static int	ramp_oriented_calls;

// a box swept from start to end: where the gap above the ramp first goes below 0 (found by sampling, then halving)
static trace_t ramp_sweep (const vec3_t start, const vec3_t end, const float *mins, const float *maxs,
	const vec3_t *axis)
{
	trace_t	tr;
	vec3_t	p, normal;
	float	lo = 0, hi = 1, t;
	int		i, k;

	memset (&tr, 0, sizeof(tr));
	tr.surface = &world_surface;
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	if (ramp_gap (start, mins, maxs, axis, normal) < 0)
	{
		ramp_solid++;
		tr.startsolid = true;
		tr.fraction = 0;
		VectorCopy (start, tr.endpos);
		VectorCopy (normal, tr.plane.normal);
		tr.contents = CONTENTS_SOLID;
		return tr;
	}
	for (k = 1; k <= 64; k++)
	{
		for (i = 0; i < 3; i++)
			p[i] = start[i] + (float)k / 64 * (end[i] - start[i]);
		if (ramp_gap (p, mins, maxs, axis, normal) < 0)
		{
			hi = (float)k / 64;
			lo = (float)(k - 1) / 64;
			break;
		}
	}
	if (hi == 1 && lo == 0)
		return tr;
	for (k = 0; k < 24; k++)
	{
		t = (lo + hi) / 2;
		for (i = 0; i < 3; i++)
			p[i] = start[i] + t * (end[i] - start[i]);
		if (ramp_gap (p, mins, maxs, axis, normal) < 0)
			hi = t;
		else
			lo = t;
	}
	for (i = 0; i < 3; i++)
	{
		tr.endpos[i] = start[i] + lo * (end[i] - start[i]);
		p[i] = start[i] + hi * (end[i] - start[i]);
	}
	ramp_gap (p, mins, maxs, axis, tr.plane.normal);
	tr.fraction = lo;
	tr.contents = CONTENTS_SOLID;
	tr.ent = (struct edict_s *)&world_ents[0];
	return tr;
}

static trace_t ramp_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	static const vec3_t	upright[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };

	if (mins[0] || mins[1] || mins[2] || maxs[0] || maxs[1] || maxs[2])
		ramp_boxes++;
	return ramp_sweep (start, end, mins, maxs, upright);
}

static trace_t ramp_oriented (const vec3_t start, const vec3_t end, const cmobox_t *box, int mask, int mover)
{
	ramp_oriented_calls++;
	return ramp_sweep (start, end, box->mins, box->maxs, box->axis);
}

// the bike at full throttle from rest on the flat, over the ramp's foot and its crest and on to the platform: it ends
// at the platform's height, 24.25 above it (the body rides that far above the ground), and no sweep or ray of any step
// starts inside the solid
static void test_bike_climbs (void)
{
	tape_step_t	t;
	movecode_t	*m;
	float		z;
	int			i;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	base_record (&t, MODE_BIKE);
	t.pm.trace = ramp_trace;
	t.world.trace_oriented = ramp_oriented;
	t.pm.s.origin[0] = 64 * 8;
	ramp_solid = ramp_boxes = ramp_oriented_calls = 0;
	for (i = 0; i < 260; i++)
		drive (m, &t, 1, 400, 0, true);
	Movecode_Close (m);
	z = t.pm.s.origin[2] / 8.0f;
	TEST_CHECK (t.pm.s.origin[0] > (RAMP_X1 + 64) * 8);
	TEST_CHECK (z > RAMP_TOP + 23 && z < RAMP_TOP + 26);
	TEST_CHECK (ramp_solid == 0);
	TEST_CHECK (ramp_oriented_calls > 0 && ramp_boxes == 0);
	TEST_MSG ("ends at x %.1f, z %.2f, speed %.1f; %d traces from a solid; %d oriented sweeps, %d upright boxes",
		t.pm.s.origin[0] / 8.0f, z, speed_of (&t), ramp_solid, ramp_oriented_calls, ramp_boxes);
}

// the largest finite floats in every float a trace gives
static trace_t largest_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	trace_t	tr;
	float	f = (to_bits (start[0]) ^ to_bits (end[1])) & 1 ? -FLT_MAX : FLT_MAX;

	memset (&tr, 0, sizeof(tr));
	tr.surface = &world_surface;
	tr.fraction = FLT_MAX;
	VectorSet (tr.endpos, f, -f, f);
	VectorSet (tr.plane.normal, FLT_MAX, f, FLT_MAX);
	tr.plane.dist = f;
	return tr;
}

static trace_t largest_oriented (const vec3_t start, const vec3_t end, const cmobox_t *box, int mask, int mover)
{
	vec3_t	mins = { 0, 0, 0 }, maxs = { 0, 0, 0 }, from, to;

	VectorCopy (start, from);
	VectorCopy (end, to);
	return largest_trace (from, mins, maxs, to);
}

static void test_nonfinite_world (void)
{
	tape_step_t	t;
	movecode_t	*m;
	rng_t		r;
	int			i, refused = 0, bad = 0;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	r.s = TAPE_SEED;
	fresh_record (&r, &t);
	for (i = 0; i < 500; i++)
	{
		random_record (&r, &t);
		t.pm.trace = largest_trace;
		t.world.trace_oriented = largest_oriented;
		refused += !step (m, &t);
		bad += Movecode_StateRefused (m, t.state.words) != -1;
	}
	Movecode_Close (m);
	TEST_CHECK (refused == 0 && bad == 0);
	TEST_MSG ("%d steps refused, %d records with a word that is not finite", refused, bad);
}

static int	floor_traces;		// floor_trace's and floor_oriented's calls, through counted_trace and counted_oriented

static trace_t counted_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	floor_traces++;
	return floor_trace (start, mins, maxs, end);
}

static trace_t counted_oriented (const vec3_t start, const vec3_t end, const cmobox_t *box, int mask, int mover)
{
	floor_traces++;
	return floor_oriented (start, end, box, mask, mover);
}

// a step's traces as the server's movement watch reads them (Movecode_Traces): every one of the step counted, none of the
// step before, the last one and its end, and on the floor a stopped one on the floor's plane
static void test_step_traces (void)
{
	const movecode_traces_t	*tr;
	const float				*end;
	tape_step_t				t;
	movecode_t				*m;
	int						i;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	on_floor (&t, MODE_BIKE);
	t.pm.trace = counted_trace;
	t.world.trace_oriented = counted_oriented;
	for (i = 0; i < 3; i++)
	{
		floor_traces = 0;
		drive (m, &t, 1, 400, 0, true);
		tr = Movecode_Traces (m);
		TEST_CHECK (tr->traces > 0 && tr->traces == floor_traces);
		end = tr->ends[(tr->traces - 1) % MOVECODE_ENDS];
		TEST_CHECK (tr->last.endpos[0] == end[0] && tr->last.endpos[1] == end[1] && tr->last.endpos[2] == end[2]);
		TEST_CHECK (tr->stopped && tr->stop.fraction < 1 && tr->stop.normal[2] == 1);
		TEST_MSG ("step %d: %d traces, %d counted", i, tr->traces, floor_traces);
	}
	Movecode_Close (m);
}

TEST_LIST = {
	{ "module_opens", test_module_opens },
	{ "tape_digest", test_tape_digest },
	{ "tape_same_instance", test_tape_same_instance },
	{ "three_cars", test_three_cars },
	{ "record_matters", test_record_matters },
	{ "bike_leans", test_bike_leans },
	{ "bike_climbs", test_bike_climbs },
	{ "nonfinite_world", test_nonfinite_world },
	{ "step_traces", test_step_traces },
	{ NULL, NULL }
};
