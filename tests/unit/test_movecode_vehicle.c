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
// each trace, the body's oriented sweeps and the wheels' and the head's sphere sweeps too, from a hash of the call's
// argument bits (the calls' number and order are hashed too), with no floating point arithmetic: every float it
// returns is built from bits and is finite. Every
// step's result, its outputs and the record's words are hashed with SHA-256; the hash must be the blessed one on every
// compiler and every platform.
//
// To bless (after a change of the module or of the tape): run test_movecode_vehicle, copy the digest that tape_digest
// reports into BLESSED_DIGEST, run it again, and say in the commit why it changed.
//
// Partitions (what, partition, case):
//
//   Movecode_Open  the vehicle module                   opens; runs 16 and 17, not 0; 6 values, 24 words  module_opens
//   Movecode_View  both modes' presentations            one entry each, the numbers it declares            presentation
//   Movecode_Run   the tape on a new instance           the blessed digest, no step refused               tape_digest
//                  a step's sweeps                      the body's oriented; the wheels' and the head's spheres, one
//                                                       each a body sweep                                  step_traces
//                  the tape again on the same instance  the same digest                          tape_same_instance
//                  a flat floor, three power to weight  speeds ordered as power over weight, all above 0  three_cars
//                  the record zeroed before each step   another end position than with it kept       record_matters
//                  the bike up a ramp's foot and crest  onto the platform, no sweep from a solid      bike_climbs
//                  the bike turning, then straight on   leans into the turn, then stands up               bike_leans
//                  traces of the largest finite floats  every step taken, every float word finite    nonfinite_world
//                  commands of 3 ms                     whole steps only: the carry runs 3, 6, 1; the origin is drawn
//                                                       between the last two steps' positions              carry_draws
//                  the same ride in 3, 7, 8, 13, 16 and the same final state (a command's rate is not a
//                  33 ms commands                       handling)                                          command_rates
//                  commands that hold no whole step     the wheels' contact and the ground entity as the
//                                                       step before                                        short_commands
//                  the local words after steps          each in its range, the rider's own                 local_words
//                  the bike dropped onto the floor      a shake from the landing, which decays             landing_shakes
//                  presets 0 and 1, grip override       preset 1 grips less; override 700 is preset 1      presets
//                  the bike over a kerb lower than a    the wheel's height rises smoothly, its normal tilts and comes
//                  wheel's radius; a floor of two       back, no sweep from a solid, ends on the kerb; the seam
//                  brushes; steps of 4 and 6, and of    changes nothing; it climbs 4 and 6 at speed; it stops at 12
//                  12 and 16, crawling and at speed     and 16 crawling, and crashes at them at speed      wheel_kerb
//                  the bike under an overhang above     at speed: a crash where the head meets it, held; crawling:
//                  its box: at speed, crawling, and     blocked, no crash; brushing its side at speed: no crash
//                  brushing its side                                                                       head_crash
#include <float.h>
#include <limits.h>
#include <stdio.h>

#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../qcommon/movecode.h"
#include "../movecode/vehicle/vehicle_wasm.h"

#define BLESSED_DIGEST	"1f324f22fadeaa372865b6acb12b625f2333dee62aac49eebf2a7782902543cc"

#define MODE_CAR		16
#define MODE_BIKE		17
#define NUM_VALUES		9			// the values the module declares
#define NUM_WORDS		24			// its record's words: 21 floats, 3 integers
#define NUM_FLOATS		21
#define WORD_VELREM		4			// the record's words: the velocity's remainder (3), the position's (3)
#define WORD_POSREM		7
#define WORD_LEAN		12			// the bike's lean, radians, to the right
#define WORD_PREVREM	14			// the position before the last step, less the origin written (3)
#define WORD_SHAKE		17
#define WORD_GEAR		21
#define WORD_CONTACT	22			// the wheels' contact bits, KEPT, CRASHED
#define WORD_CARRY		23			// the command time left over, milliseconds
#define CRASHED			0x200		// word WORD_CONTACT: a crash holds the bike
#define VALUE_PRESET	4			// the movement values past power, weight and grip
#define VALUE_GRIP		5
#define STEP_MSEC		8			// the module's fixed step
#define LOCAL_FLOATS	22			// the local words
#define LOCAL_WORDS		27
#define LAYER_VOICES	4			// the car's list voices: voices 0, 1, 4 and 5
#define NUM_LAYERS		3			// the layers on load, and off load
#define LW_SPEED		0
#define LW_TOTAL		1
#define LW_YAW_RATE		2
#define LW_SLIP			5
#define LW_SHAKE		6
#define LW_ENGINE_PITCH	7
#define LW_ENGINE_VOLUME	8
#define LW_SKID_PITCH	9
#define LW_SKID_VOLUME	10
#define LW_LEAN			11
#define LW_GEAR			13
#define LW_LAYERS		14			// the list voices' pitch and volume, each in turn
#define LW_CONTACT		22
#define LW_ENTRY		23			// the list voices' entries
#define EDGE_COUNT		24			// records of edge values, before the random ones
#define TAPE_RANDOM		20000		// records from the generator
#define REPEAT_RECORDS	2000		// the repeat run uses this many random records
#define TAPE_SEED		0x76656869636C6573ULL
#define NUM_ENTS		8			// the entities the world's traces can name
#define RAMP_X0			256			// the ramp (bike_climbs) rises a quarter of a unit a unit from here to RAMP_X1
#define RAMP_X1			512
#define RAMP_TOP		64			// the platform's height from RAMP_X1 on
#define FLOOR_Z			194			// eighths: a body's bottom a quarter unit above a floor at 0
#define WHEEL_RADIUS	8			// the module's spheres: a wheel's, and the bike rider's head's
#define HEAD_RADIUS		12
#define HEAD_HEIGHT		64			// the head's centre above the origin
#define BODY_TOP		48			// the body's box: its top above the origin, its bottom below it
#define BODY_BOTTOM		24
#define CRASH_SPEED		250			// units a second into what the head or a wheel meets: faster is a crash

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

static trace_t world_shape (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	const cmobox_t	*box = shape->box;
	rng_t			r;
	int				i;

	if (!box)
	{	// a sphere: its radius's bits
		const vec3_t	radius = { shape->radius, 0, 0 };

		r.s = fold (fold (fold (0x535048455245ULL, start), end), radius);
	}
	else
	{
		r.s = fold (fold (fold (fold (0x4F5249454E54ULL, start), end), box->mins), box->maxs);
		for (i = 0; i < 3; i++)
			r.s = fold (r.s, box->axis[i]);
	}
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
	t->world.trace_shape = world_shape;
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

// the floor's answer to a box turned to any axes or a sphere: the box's lowest corner, or the sphere's lowest point, is
// what meets it
static trace_t floor_shape (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	const cmobox_t	*box = shape->box;
	vec3_t			mins = { 0, 0, 0 }, maxs = { 0, 0, 0 }, from, to;
	float			a, b;
	int				i;

	if (!box)
		mins[2] = -shape->radius;
	for (i = 0; box && i < 3; i++)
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
	t->world.trace_shape = floor_shape;
}

static float speed_of (const tape_step_t *t)
{
	return sqrtf ((float)(t->pm.s.velocity[0] * t->pm.s.velocity[0] + t->pm.s.velocity[1] * t->pm.s.velocity[1])) / 8;
}

static float word_float (const pmstate_t *state, int i)
{
	return from_bits ((uint32_t)state->words[i]);
}

static float local_float (const movecode_local_t *local, int i)
{
	return from_bits ((uint32_t)local->words[i]);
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
	TEST_CHECK (Movecode_Presents (m));		// its declaration is the long one: a client needs KP_DRAFT_MOVE_PRESENT_1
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

// the shape's lowest reach along the unit n: a box's support of its corners, from mins, maxs and axes; a sphere's
// radius
static float low_along (const float *n, const cmshape_t *shape)
{
	const cmobox_t	*box = shape->box;
	float			low = 0, a, b;
	int				i;

	if (!box)
		return -shape->radius;
	for (i = 0; i < 3; i++)
	{
		float	along = DotProduct (n, box->axis[i]);

		a = box->mins[i] * along;
		b = box->maxs[i] * along;
		low += a < b ? a : b;
	}
	return low;
}

// how far above the ramp the shape is when its origin is at p: clear of the floor and of the slope or the platform
// (the planes moved out by the shape: a sphere meets the crest's edge a little early)
static float ramp_gap (const vec3_t p, const cmshape_t *shape, vec3_t normal)
{
	static const float	up[3] = { 0, 0, 1 }, slope[3] = { -0.2425356f, 0, 0.9701425f };	// the slope's unit normal
	float	flat = p[2] + low_along (up, shape);
	float	ramp = DotProduct (slope, p) + 0.2425356f * RAMP_X0 + low_along (slope, shape);
	float	top = p[2] - RAMP_TOP + low_along (up, shape);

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

// a shape swept from start to end: where the gap above the ramp first goes below 0 (found by sampling, then halving)
static trace_t ramp_sweep (const vec3_t start, const vec3_t end, const cmshape_t *shape)
{
	trace_t	tr;
	vec3_t	p, normal;
	float	lo = 0, hi = 1, t;
	int		i, k;

	memset (&tr, 0, sizeof(tr));
	tr.surface = &world_surface;
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	if (ramp_gap (start, shape, normal) < 0)
	{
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
		if (ramp_gap (p, shape, normal) < 0)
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
		if (ramp_gap (p, shape, normal) < 0)
			hi = t;
		else
			lo = t;
	}
	for (i = 0; i < 3; i++)
	{
		tr.endpos[i] = start[i] + lo * (end[i] - start[i]);
		p[i] = start[i] + hi * (end[i] - start[i]);
	}
	ramp_gap (p, shape, tr.plane.normal);
	tr.fraction = lo;
	tr.contents = CONTENTS_SOLID;
	tr.ent = (struct edict_s *)&world_ents[0];
	return tr;
}

// an upright box: one with identity axes
static void upright (cmobox_t *box, cmshape_t *shape, const vec3_t mins, const vec3_t maxs)
{
	memset (box, 0, sizeof(*box));
	VectorSet (box->axis[0], 1, 0, 0);
	VectorSet (box->axis[1], 0, 1, 0);
	VectorSet (box->axis[2], 0, 0, 1);
	VectorCopy (mins, box->mins);
	VectorCopy (maxs, box->maxs);
	shape->box = box;
	shape->radius = 0;
}

static trace_t ramp_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	cmobox_t	box;
	cmshape_t	shape;

	upright (&box, &shape, mins, maxs);
	return ramp_sweep (start, end, &shape);
}

static trace_t ramp_shape (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	return ramp_sweep (start, end, shape);
}

// the bike at full throttle from rest on the flat, over the ramp's foot and its crest and on to the platform: it ends
// at the platform's height, 24.25 above it (the body rides that far above the ground), and no sweep or ray of any step
// starts inside the solid
static void test_bike_climbs (void)
{
	tape_step_t	t;
	movecode_t	*m;
	float		z;
	int			i, solid = 0;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	base_record (&t, MODE_BIKE);
	t.pm.trace = ramp_trace;
	t.world.trace_shape = ramp_shape;
	t.pm.s.origin[0] = 64 * 8;
	for (i = 0; i < 260; i++)
	{
		drive (m, &t, 1, 400, 0, true);
		solid += Movecode_Traces (m)->startsolid + Movecode_Traces (m)->allsolid;
	}
	Movecode_Close (m);
	z = t.pm.s.origin[2] / 8.0f;
	TEST_CHECK (t.pm.s.origin[0] > (RAMP_X1 + 64) * 8);
	TEST_CHECK (z > RAMP_TOP + 23 && z < RAMP_TOP + 26);
	TEST_CHECK (solid == 0);
	TEST_MSG ("ends at x %.1f, z %.2f, speed %.1f; %d traces from a solid", t.pm.s.origin[0] / 8.0f, z, speed_of (&t),
		solid);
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

static trace_t largest_shape (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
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
		t.world.trace_shape = largest_shape;
		refused += !step (m, &t);
		bad += Movecode_StateRefused (m, t.state.words) != -1;
	}
	Movecode_Close (m);
	TEST_CHECK (refused == 0 && bad == 0);
	TEST_MSG ("%d steps refused, %d records with a word that is not finite", refused, bad);
}

// the presentation of each mode, as the module declares it: the numbers the bike and the car are tuned to, each within
// the interface's ranges (the load checks refused the module otherwise)
static void test_presentation (void)
{
	static const int	all = KPM_PRESENT_CAMERA | KPM_PRESENT_FOV | KPM_PRESENT_SHAKE | KPM_PRESENT_LOOK | KPM_PRESENT_SMOKE
		| KPM_PRESENT_AIM;
	static const int	bike_voices = KPM_PRESENT_VOICE0 | KPM_PRESENT_VOICE0 << 1;
	static const int	car_voices = KPM_PRESENT_VOICE0 | KPM_PRESENT_VOICE0 << 1 | KPM_PRESENT_VOICE0 << 2
		| KPM_PRESENT_VOICE0 << 4 | KPM_PRESENT_VOICE0 << 5;
	static const char	*const names[2 * NUM_LAYERS] =
		{ "gen/on0.wav", "gen/on1.wav", "gen/on2.wav", "gen/off0.wav", "gen/off1.wav", "gen/off2.wav" };
	static const int	list_voices[LAYER_VOICES] = { 0, 1, 4, 5 };
	int					i;
	const kpm_present_t	*c, *b;
	movecode_view_t	car, bike;
	movecode_t		*m;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	Movecode_View (m, MODE_CAR, &car);
	Movecode_View (m, MODE_BIKE, &bike);
	c = car.present;
	b = bike.present;
	if (!c || !b)
	{
		TEST_CHECK (c && b);
		Movecode_Close (m);
		return;
	}
	TEST_CHECK (c->mode == MODE_CAR && b->mode == MODE_BIKE);
	TEST_CHECK (c->flags == (all | car_voices) && b->flags == (all | bike_voices | KPM_PRESENT_STAT));
	TEST_CHECK (b->stat_value == 6 && c->stat_value == 0);
	TEST_CHECK (bike.rules == (KPM_VIEW_ROLL | KPM_VIEW_PITCH | KPM_VIEW_CHASE_HEADING) && bike.heading_word == 0);
	TEST_CHECK (b->num_wheels == 2 && c->num_wheels == 4);
	TEST_CHECK (b->roll == 0.4f && c->roll == 0);
	TEST_CHECK (b->speed[0] > 0 && b->speed[0] < b->speed[1]);		// the course is in use
	TEST_CHECK (b->distance[0] == 80 && b->distance[1] == 120);
	TEST_CHECK (b->height[0] == 20 && b->height[1] == 28);
	TEST_CHECK (b->look == 6 && b->shake_hz == 8 && b->smoke_slip == 0.05f);
	TEST_CHECK (b->fov[0] == 0 && b->fov[1] == 12);
	TEST_CHECK (b->voice[0].sound == KPM_VOICE_ENTITY && b->voice[1].sound == 4);	// movement value 3
	TEST_CHECK (b->voice[0].pitch_word == LW_ENGINE_PITCH && b->voice[1].volume_word == LW_SKID_VOLUME);
	TEST_CHECK (b->contact_word == LW_CONTACT && c->contact_word == LW_CONTACT);
	TEST_CHECK (car.num_sounds == 2 * NUM_LAYERS && car.sounds != NULL);
	for (i = 0; i < car.num_sounds && car.sounds; i++)
		TEST_CHECK_ (strcmp (car.sounds[i].name, names[i]) == 0, "sound list entry %d is %s", i, names[i]);
	TEST_CHECK (c->voice[2].sound == 4 && c->voice[2].volume_word == LW_SKID_VOLUME);		// the skid, movement value 3
	for (i = 0; i < LAYER_VOICES; i++)
	{
		const kpm_voice_t	*v = &c->voice[list_voices[i]];

		TEST_CHECK_ (v->sound == KPM_VOICE_LIST && v->pitch_word == LW_LAYERS + 2 * i
			&& v->volume_word == LW_LAYERS + 2 * i + 1 && v->sound_word == LW_ENTRY + i, "car list voice %d", i);
	}
	TEST_CHECK (b->aim_hold == 0.6f && b->aim_follow == 12 && c->aim_hold == 0.6f && c->aim_follow == 12);
	Movecode_Close (m);
}

// a ride of total milliseconds in commands of chunk (the last one shorter), the throttle and steering held
static void ride (movecode_t *m, tape_step_t *t, int total, int chunk, int forward, int side)
{
	while (total > 0)
	{
		t->pm.cmd.msec = (byte)(chunk < total ? chunk : total);
		t->pm.cmd.forwardmove = (short)forward;
		t->pm.cmd.sidemove = (short)side;
		TEST_CHECK (step (m, t));
		total -= chunk;
	}
}

// the true position (the origin written and the record's remainder, units) and the carry
static float true_at (const tape_step_t *t, int axis)
{
	return t->pm.s.origin[axis] / 8.0f + word_float (&t->state, WORD_POSREM + axis);
}

static float before_at (const tape_step_t *t, int axis)
{
	return t->pm.s.origin[axis] / 8.0f + word_float (&t->state, WORD_PREVREM + axis);
}

// a command of 3 ms holds no whole step: the carry runs 3, 6, then 9 less a step of 8; the origin written lies on the
// line between the last two steps' positions, the carry over a step from the first
static void test_carry_draws (void)
{
	static const int	carries[6] = { 3, 6, 1, 4, 7, 2 };
	tape_step_t	t;
	movecode_t	*m;
	int			i, k;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	on_floor (&t, MODE_CAR);
	ride (m, &t, 400, 25, 400, 0);			// moving
	for (i = 0; i < 6; i++)
	{
		float	prev[2], pos[2];
		float	along;

		ride (m, &t, 3, 3, 400, 0);
		TEST_CHECK (t.state.words[WORD_CARRY] == carries[i]);
		for (k = 0; k < 2; k++)
		{
			prev[k] = before_at (&t, k);
			pos[k] = true_at (&t, k);
		}
		along = pos[0] - prev[0];
		TEST_CHECK (along > 0 && fabsf (t.pm.s.origin[0] / 8.0f - (prev[0] + along * carries[i] / STEP_MSEC)) < 0.07f);
		TEST_MSG ("carry %d: drawn %.3f, from %.3f to %.3f", t.state.words[WORD_CARRY], t.pm.s.origin[0] / 8.0f, prev[0],
			pos[0]);
	}
	Movecode_Close (m);
}

// the same ride of 1056 ms in commands of 8, 3, 7, 13, 16 and 33 ms ends in the same state: the module takes the same
// steps
static void test_command_rates (void)
{
	static const int	chunks[6] = { 8, 3, 7, 13, 16, 33 };
	tape_step_t	t[6];
	movecode_t	*m;
	int			i, k, same;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	for (i = 0; i < 6; i++)
	{
		on_floor (&t[i], MODE_CAR);
		ride (m, &t[i], 1056, chunks[i], 400, 150);
	}
	Movecode_Close (m);
	for (i = 1; i < 6; i++)
	{
		same = 1;
		for (k = 0; k < 3; k++)
		{
			same &= fabsf (true_at (&t[i], k) - true_at (&t[0], k)) < 0.05f;
			same &= fabsf (t[i].pm.s.velocity[k] / 8.0f + word_float (&t[i].state, WORD_VELREM + k)
				- t[0].pm.s.velocity[k] / 8.0f - word_float (&t[0].state, WORD_VELREM + k)) < 0.05f;
		}
		same &= fabsf (word_float (&t[i].state, 0) - word_float (&t[0].state, 0)) < 0.001f;		// the heading
		same &= fabsf (word_float (&t[i].state, 10) - word_float (&t[0].state, 10)) < 1;		// the engine's speed
		same &= t[i].state.words[WORD_CARRY] == 0 && t[i].state.words[WORD_GEAR] == t[0].state.words[WORD_GEAR];
		TEST_CHECK_ (same, "%d ms commands end as %d ms commands", chunks[i], chunks[0]);
		TEST_MSG ("%d ms commands: at %.3f %.3f, %.2f %.2f; %d ms commands: at %.3f %.3f, %.2f %.2f", chunks[0],
			true_at (&t[0], 0), true_at (&t[0], 1), word_float (&t[0].state, 0), word_float (&t[0].state, 10),
			chunks[i], true_at (&t[i], 0), true_at (&t[i], 1), word_float (&t[i].state, 0), word_float (&t[i].state, 10));
	}
	TEST_CHECK (true_at (&t[0], 0) > 64 || true_at (&t[0], 1) > 64);		// the ride went somewhere
}

// a command with no whole step in it leaves the wheels on the ground and the ground's entity as the step before
static void test_short_commands (void)
{
	tape_step_t	t;
	movecode_t	*m;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	on_floor (&t, MODE_BIKE);
	ride (m, &t, 200, 25, 400, 0);
	TEST_CHECK (t.pm.groundentity != NULL && (t.pm.s.pm_flags & PMF_ON_GROUND) && (t.state.words[WORD_CONTACT] & 3) == 3);
	ride (m, &t, 3, 3, 400, 0);
	TEST_CHECK (t.pm.groundentity != NULL && (t.pm.s.pm_flags & PMF_ON_GROUND) && (t.state.words[WORD_CONTACT] & 3) == 3);
	Movecode_Close (m);
}

// the local words after steps: each in the range the presentation reads it in, the rider's own motion
static void test_local_words (void)
{
	const movecode_local_t	*local;
	tape_step_t	t;
	movecode_t	*m;
	float		speed, turn_slip;
	int			i;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	TEST_CHECK (Movecode_Local (m) == NULL);		// no step yet
	on_floor (&t, MODE_BIKE);
	ride (m, &t, 2000, 25, 400, 0);
	local = Movecode_Local (m);
	TEST_ASSERT (local != NULL);
	TEST_CHECK (local->floats == LOCAL_FLOATS && local->ints == LOCAL_WORDS - LOCAL_FLOATS);
	speed = local_float (local, LW_SPEED);
	TEST_CHECK (fabsf (speed - speed_of (&t)) < 1 && speed > 100);
	TEST_CHECK (local_float (local, LW_TOTAL) >= speed - 0.01f);
	TEST_CHECK (local->words[LW_CONTACT] == 3);
	TEST_CHECK (local_float (local, LW_GEAR) >= 1);
	for (i = 0; i < LOCAL_FLOATS; i++)
		TEST_CHECK (isfinite (local_float (local, i)));
	TEST_CHECK (local_float (local, LW_ENGINE_PITCH) >= 0.25f
		&& local_float (local, LW_ENGINE_PITCH) <= 4);
	TEST_CHECK (local_float (local, LW_ENGINE_VOLUME) > 0.99f);		// full throttle
	TEST_CHECK (local_float (local, LW_SKID_PITCH) >= 0.8f
		&& local_float (local, LW_SKID_PITCH) <= 1.2f);
	TEST_CHECK (local_float (local, LW_SLIP) < 0.05f);		// straight on: no smoke
	ride (m, &t, 1000, 25, 400, 400);		// a hard turn to the right
	local = Movecode_Local (m);
	turn_slip = local_float (local, LW_SLIP);
	TEST_CHECK (local_float (local, LW_YAW_RATE) < -0.1f);
	TEST_CHECK (local_float (local, LW_LEAN) > 0.05f);
	TEST_CHECK (turn_slip > 0.05f && turn_slip <= 1);		// the turn smokes
	TEST_CHECK (local_float (local, LW_SKID_VOLUME) == turn_slip);
	TEST_MSG ("speed %.1f, in the turn: yaw rate %.2f, slip %.3f", speed, local_float (local, LW_YAW_RATE),
		turn_slip);
	Movecode_Close (m);
}

// one command of the car's ride, and its list voices' words read back: the volume and entry of each
typedef struct
{
	float		volume[LAYER_VOICES];
	int			entry[LAYER_VOICES];
} layer_words_t;

static void layer_step (movecode_t *m, tape_step_t *t, int forward, layer_words_t *w)
{
	const movecode_local_t	*local;
	int						i;

	t->pm.cmd.msec = 25;
	t->pm.cmd.forwardmove = (short)forward;
	TEST_CHECK (step (m, t));
	local = Movecode_Local (m);
	TEST_ASSERT (local != NULL);
	for (i = 0; i < LAYER_VOICES; i++)
	{
		float	pitch = local_float (local, LW_LAYERS + 2 * i);

		w->volume[i] = local_float (local, LW_LAYERS + 2 * i + 1);
		w->entry[i] = local->words[LW_ENTRY + i];
		TEST_CHECK_ (pitch >= 0.25f && pitch <= 4, "voice %d pitch %.3f", i, pitch);
		TEST_CHECK_ (w->volume[i] >= 0 && w->volume[i] <= 1, "voice %d volume %.3f", i, w->volume[i]);
		TEST_CHECK_ (w->entry[i] / NUM_LAYERS == i / 2, "voice %d entry %d", i, w->entry[i]);
	}
}

// the car's engine layers over a ride through the speeds, on the throttle, off it and on the brake: each list voice holds
// a layer of its own pair from the first step, the layers of a pair keep the voices' parity, a voice's entry moves only
// while its volume is 0, the pair on load is silent off the throttle and the other on it, and every layer plays
static void test_layers (void)
{
	static const int	phases[3][2] = { { 400, 8000 }, { 0, 3000 }, { -400, 6000 } };		// throttle, milliseconds
	layer_words_t		w, last;
	tape_step_t			t;
	movecode_t			*m;
	int					heard[2 * NUM_LAYERS] = { 0 };
	int					p, n, i, steps = 0;
	float				sum;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	on_floor (&t, MODE_CAR);
	for (p = 0; p < 3; p++)
		for (n = 0; n < phases[p][1] / 25; n++, steps++)
		{
			layer_step (m, &t, phases[p][0], &w);
			if (!steps)
				TEST_CHECK (w.entry[0] == 0 && w.entry[1] == 1 && w.entry[2] == 3 && w.entry[3] == 4);
			for (i = 0; i < LAYER_VOICES; i++)
			{
				TEST_CHECK_ (w.entry[i] % NUM_LAYERS % 2 == i % 2,
					"voice %d holds entry %d", i, w.entry[i]);
				if (steps && w.entry[i] != last.entry[i])
					TEST_CHECK_ (w.volume[i] == 0, "voice %d moved from %d to %d at volume %.3f", i,
						last.entry[i], w.entry[i], w.volume[i]);
				if (w.volume[i] > 0)
					heard[w.entry[i]] = 1;
			}
			sum = w.volume[0] + w.volume[1];
			if (p == 1)		// off the throttle: the pair on load is silent, the other plays whole
				TEST_CHECK (sum == 0 && w.volume[2] + w.volume[3] <= 1.0001f);
			if (p == 0)		// full throttle: the pair off load is silent
				TEST_CHECK (w.volume[2] == 0 && w.volume[3] == 0);
			last = w;
		}
	for (i = 0; i < 2 * NUM_LAYERS; i++)
		TEST_CHECK_ (heard[i], "layer %d played", i);
	Movecode_Close (m);
}

// a drop onto the floor: no shake in the air, a shake at the landing, and a quarter of a second later it is mostly gone
static void test_landing_shakes (void)
{
	const movecode_local_t	*local;
	tape_step_t	t;
	movecode_t	*m;
	float		peak = 0, later;
	int			i;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	on_floor (&t, MODE_BIKE);
	t.pm.s.origin[2] += 8 * 200;		// 200 units up
	t.pm.s.velocity[0] = 8 * 100;
	for (i = 0; i < 80; i++)
	{
		ride (m, &t, 25, 25, 0, 0);
		local = Movecode_Local (m);
		TEST_ASSERT (local != NULL);
		if (local_float (local, LW_SHAKE) > peak)
			peak = local_float (local, LW_SHAKE);
		if (i == 0)
			TEST_CHECK (local_float (local, LW_SHAKE) == 0 && local->words[LW_CONTACT] == 0);
	}
	ride (m, &t, 25, 25, 0, 0);
	later = local_float (Movecode_Local (m), LW_SHAKE);
	Movecode_Close (m);
	TEST_CHECK (peak > 4 && peak <= 16);
	TEST_CHECK (later < 0.05f * peak);
	TEST_MSG ("peak %.2f, at the end %.4f", peak, later);
}

// presets: preset 1 has less grip, and grip 700 (a thousandth of it each) overrides to the same, in the car's turn
static void test_presets (void)
{
	tape_step_t	loose, override, normal;
	movecode_t	*m;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	on_floor (&normal, MODE_CAR);
	on_floor (&loose, MODE_CAR);
	on_floor (&override, MODE_CAR);
	loose.step.values[VALUE_PRESET] = 1;
	override.step.values[VALUE_GRIP] = 700;
	ride (m, &normal, 1500, 25, 400, 400);
	ride (m, &loose, 1500, 25, 400, 400);
	ride (m, &override, 1500, 25, 400, 400);
	Movecode_Close (m);
	TEST_CHECK (true_at (&normal, 0) != true_at (&loose, 0) || true_at (&normal, 1) != true_at (&loose, 1));
	TEST_CHECK (fabsf (true_at (&override, 0) - true_at (&loose, 0)) < 0.001f
		&& fabsf (true_at (&override, 1) - true_at (&loose, 1)) < 0.001f);
	TEST_MSG ("normal at %.2f %.2f, loose %.2f %.2f, override %.2f %.2f", true_at (&normal, 0), true_at (&normal, 1),
		true_at (&loose, 0), true_at (&loose, 1), true_at (&override, 0), true_at (&override, 1));
}

static int	floor_traces;		// floor_trace's calls, through counted_trace and counted_shape
static int	floor_bodies, floor_wheels, floor_heads;	// counted_shape's: boxes; spheres of a wheel's, the head's radius

static trace_t counted_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	floor_traces++;
	return floor_trace (start, mins, maxs, end);
}

static trace_t counted_shape (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	floor_traces++;
	floor_bodies += shape->box != NULL;
	floor_wheels += !shape->box && shape->radius == WHEEL_RADIUS;
	floor_heads += !shape->box && shape->radius == HEAD_RADIUS;
	return floor_shape (start, end, shape, mask, mover);
}

// a step's traces as the server's stuck watch reads them (Movecode_Traces): every one of the step counted, none of the
// step before, the last one and its end, and on the floor a stopped one on the floor's plane. The bike's sweeps: for
// each of the body's (kp_trace_oriented), one of its head's and one of each wheel's (kp_trace_sphere), and a fresh
// start's first step looks for the ground once more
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
	t.world.trace_shape = counted_shape;
	for (i = 0; i < 3; i++)
	{
		floor_traces = floor_bodies = floor_wheels = floor_heads = 0;
		drive (m, &t, 1, 400, 0, true);
		tr = Movecode_Traces (m);
		TEST_CHECK (tr->traces > 0 && tr->traces == floor_traces);
		TEST_CHECK (floor_bodies == 3 && floor_heads == floor_bodies && floor_wheels == 2 * floor_bodies + (i ? 0 : 2));
		TEST_MSG ("%d body sweeps, %d of the head, %d of the wheels", floor_bodies, floor_heads, floor_wheels);
		end = tr->ends[(tr->traces - 1) % MOVECODE_ENDS];
		TEST_CHECK (tr->last.endpos[0] == end[0] && tr->last.endpos[1] == end[1] && tr->last.endpos[2] == end[2]);
		TEST_CHECK (tr->stopped && tr->stop.fraction < 1 && tr->stop.normal[2] == 1);
		TEST_MSG ("step %d: %d traces, %d counted", i, tr->traces, floor_traces);
	}
	Movecode_Close (m);
}

// ---- a world of upright blocks (wheel_kerb, head_crash): a floor below z = 0, and what a case adds ----

#define BLOCK_STOP		0.03125f	// a sweep stops this far before a block, as the engine's stops before a brush
#define MAX_SWEEPS		8192		// the wheels' sweeps block_shape keeps
#define BLOCKS_FAR				4096		// the floor and the blocks reach this far
#define RUN_UP			64			// where a ride starts: x, units
#define KERB_X			512			// a kerb's or a step's face; the bike starts RUN_UP, its front wheel's sphere 30 on
#define KERB_HEIGHT		6			// below a wheel's radius and the body box's lift
#define OVERHANG_X		1024		// the overhang's face
#define OVERHANG_Z		80			// its underside: above the body's box's top, below the head's centre

_Static_assert (OVERHANG_Z > BODY_BOTTOM + BODY_TOP + 1 && OVERHANG_Z < BODY_BOTTOM + HEAD_HEIGHT,
	"the overhang passes over the body's box and meets the head's face");
#define CRAWL			100			// units a second: a crawl holds the throttle only below this speed
#define FLAT_OUT		0			// a ride that holds the throttle at every speed
#define SHALLOW_YAW		4			// degrees: the bike's heading toward the overhang's side

typedef struct
{
	vec3_t	mins, maxs;
} block_t;

typedef struct
{
	float		height;			// a wheel's sphere's lowest point where it stopped
	float		nz;				// the answer's normal's z
	qboolean	hit;
} wheel_sweep_t;

#define GROUND	{ { -BLOCKS_FAR, -BLOCKS_FAR, -64 }, { BLOCKS_FAR, BLOCKS_FAR, 0 } }	// the floor, one brush

static const block_t	*blocks;		// the case's world
static int				num_blocks;
static wheel_sweep_t	sweeps[MAX_SWEEPS];		// in order: a step's front wheel's, then its rear wheel's
static int				num_sweeps;

// how far the shape at p is from b (below 0: inside it), and the unit normal from b toward it: a sphere's distance
// less its radius, a box's largest separation along the world's axes (the upright bounds of its corners)
static float block_gap (const block_t *b, const vec3_t p, const cmshape_t *shape, vec3_t normal)
{
	float	lo, hi, below, above, gap = -FLT_MAX;
	vec3_t	d;
	double	len;
	int		i, j;

	VectorSet (normal, 0, 0, 1);
	if (!shape->box)
	{
		for (i = 0; i < 3; i++)
			d[i] = p[i] < b->mins[i] ? p[i] - b->mins[i] : p[i] > b->maxs[i] ? p[i] - b->maxs[i] : 0;
		len = sqrt ((double)DotProduct (d, d));
		if (len > 0)
			VectorScale (d, (float)(1 / len), normal);
		return (float)len - shape->radius;
	}
	for (i = 0; i < 3; i++)
	{
		lo = hi = p[i];
		for (j = 0; j < 3; j++)
		{
			float	a = shape->box->mins[j] * shape->box->axis[j][i], c = shape->box->maxs[j] * shape->box->axis[j][i];

			lo += a < c ? a : c;
			hi += a < c ? c : a;
		}
		below = b->mins[i] - hi;
		above = lo - b->maxs[i];
		if ((below > above ? below : above) > gap)
		{
			gap = below > above ? below : above;
			VectorClear (normal);
			normal[i] = below > above ? -1 : 1;
		}
	}
	return gap;
}

// the shape's gap to the nearest block, and the normal there
static float world_gap (const vec3_t p, const cmshape_t *shape, vec3_t normal)
{
	float	best = FLT_MAX, gap;
	vec3_t	n;
	int		i;

	for (i = 0; i < num_blocks; i++)
	{
		gap = block_gap (&blocks[i], p, shape, n);
		if (gap < best)
		{
			best = gap;
			VectorCopy (n, normal);
		}
	}
	return best;
}

// the point fraction f of the way from start to end
static void along (const vec3_t start, const vec3_t end, float f, vec3_t p)
{
	int		i;

	for (i = 0; i < 3; i++)
		p[i] = start[i] + f * (end[i] - start[i]);
}

// a shape swept from start to end: where its gap first goes below BLOCK_STOP, or below the start's when that is less
// (found by sampling, then halving), so that a sweep from a surface along it or away is not stopped; one that starts
// inside a block stops at once, a start in a solid
static trace_t block_sweep (const vec3_t start, const vec3_t end, const cmshape_t *shape)
{
	trace_t	tr;
	vec3_t	p, normal;
	float	lo = 0, hi = 0, mid, gap, stop;
	int		k;

	memset (&tr, 0, sizeof(tr));
	tr.surface = &world_surface;
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	gap = world_gap (start, shape, normal);
	stop = gap < 0 ? 0 : gap < BLOCK_STOP ? gap : BLOCK_STOP;
	for (k = 1; gap >= stop && k <= 64; k++)
	{
		lo = hi;
		hi = (float)k / 64;
		along (start, end, hi, p);
		gap = world_gap (p, shape, normal);
	}
	if (gap >= stop)
		return tr;
	for (k = 0; hi > 0 && k < 24; k++)
	{
		mid = (lo + hi) / 2;
		along (start, end, mid, p);
		if (world_gap (p, shape, normal) < stop)
			hi = mid;
		else
			lo = mid;
	}
	along (start, end, hi, p);
	world_gap (p, shape, tr.plane.normal);
	along (start, end, lo, tr.endpos);
	tr.fraction = lo;
	tr.startsolid = world_gap (start, shape, normal) < 0;
	tr.allsolid = tr.startsolid && world_gap (end, shape, normal) < 0;
	tr.contents = CONTENTS_SOLID;
	tr.ent = (struct edict_s *)&world_ents[0];
	return tr;
}

static trace_t block_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	cmobox_t	box;
	cmshape_t	shape;

	upright (&box, &shape, mins, maxs);
	return block_sweep (start, end, &shape);
}

// a sweep of the world; a wheel's is kept in sweeps
static trace_t block_shape (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	trace_t	tr = block_sweep (start, end, shape);

	if (!shape->box && shape->radius == WHEEL_RADIUS && num_sweeps < MAX_SWEEPS)
	{
		sweeps[num_sweeps].height = tr.endpos[2] - WHEEL_RADIUS;
		sweeps[num_sweeps].nz = tr.plane.normal[2];
		sweeps[num_sweeps].hit = tr.fraction < 1;
		num_sweeps++;
	}
	return tr;
}

// the world of count blocks; no sweeps kept yet
static void set_blocks (const block_t *world, int count)
{
	blocks = world;
	num_blocks = count;
	num_sweeps = 0;
}

// the bike standing on the floor at (x, y), heading yaw degrees from x, in the world of blocks
static void on_blocks (tape_step_t *t, float x, float y, float yaw)
{
	base_record (t, MODE_BIKE);
	t->pm.trace = block_trace;
	t->world.trace_shape = block_shape;
	t->pm.s.origin[0] = (short)(x * 8);
	t->pm.s.origin[1] = (short)(y * 8);
	t->pm.cmd.angles[1] = (short)(yaw * 65536 / 360);
}

typedef struct
{
	int		solid;			// the traces that started or stayed inside a solid
	int		crashes;		// the commands after which CRASHED was set
	float	speed;			// the greatest speed, units a second
} ride_t;

// count commands of 25 ms, full throttle while the bike is slower than top (FLAT_OUT: always), adding to what r saw
static void ride_blocks (movecode_t *m, tape_step_t *t, int count, float top, ride_t *r)
{
	int		i;

	for (i = 0; i < count; i++)
	{
		drive (m, t, 1, top == FLAT_OUT || speed_of (t) < top ? 400 : 0, 0, true);
		r->solid += Movecode_Traces (m)->startsolid + Movecode_Traces (m)->allsolid;
		r->crashes += (t->state.words[WORD_CONTACT] & CRASHED) != 0;
		if (speed_of (t) > r->speed)
			r->speed = speed_of (t);
	}
}

// the front wheel's ground over the kerb, from its sweeps: the largest change between two steps, how many steps it
// rose over, the least normal's z it met, and the last
static void front_wheel (float *largest, int *rising, float *least, float *last)
{
	float	prev = 0;
	int		i;

	*largest = *last = 0;
	*least = 1;
	*rising = 0;
	for (i = 0; i + 1 < num_sweeps; i += 2)
	{
		const wheel_sweep_t	*w = &sweeps[i];

		if (!w->hit)
			continue;
		if (i && fabsf (w->height - prev) > *largest)
			*largest = fabsf (w->height - prev);
		*rising += w->height > prev + 0.01f && w->height > 0.1f;
		if (w->nz < *least)
			*least = w->nz;
		prev = w->height;
		*last = w->nz;
	}
}

// the bike from rest at a step of height, crawling or (fast) at full throttle: a step lower than a wheel's radius it
// climbs; a higher one stops it crawling, short of the step and on the floor, and crashes it at speed
static void step_met (movecode_t *m, int height, int fast)
{
	const block_t	step[2] = { GROUND, { { KERB_X, -BLOCKS_FAR, 0 }, { BLOCKS_FAR, BLOCKS_FAR, (float)height } } };
	tape_step_t		t;
	ride_t			r;
	float			z;

	set_blocks (step, 2);
	on_blocks (&t, RUN_UP, 0, 0);
	memset (&r, 0, sizeof(r));
	ride_blocks (m, &t, 240, fast ? FLAT_OUT : CRAWL, &r);
	z = true_at (&t, 2);
	if (height < WHEEL_RADIUS)
		TEST_CHECK_ (r.crashes == 0 && z > height + 24, "a step of %d is climbed", height);
	else if (!fast)
		TEST_CHECK_ (r.crashes == 0 && z < 25 && true_at (&t, 0) < KERB_X, "a step of %d stops a crawl", height);
	else
		TEST_CHECK_ (r.crashes > 0, "a step of %d crashes the bike at speed", height);
	TEST_MSG ("step %d, %s: at x %.1f, z %.2f, speed up to %.1f, %d commands crashed", height,
		fast ? "at speed" : "crawling", true_at (&t, 0), z, r.speed, r.crashes);
}

// the bike over a kerb lower than a wheel's radius, crawling: its front wheel's ground rises smoothly (over several
// steps, none more than half the kerb), its normal tilts at the lip and comes back, no sweep starts in a solid, and it
// ends on the kerb, its body's bottom a quarter unit above it. Across a seam of two floor brushes nothing changes: the
// same ride on a floor of one brush ends in the same state. The fake world answers each block on its own and has no
// seam of its own, so this shows only that the module does not depend on how the floor is split (the engine's sphere
// at a seam: loader.cmodel.cm_strace's chained sweeps). Steps of 4 and 6 it climbs at speed; at steps of 12 and 16
// (above a wheel's radius) it stops crawling, short of the step and on the floor, and crashes at speed
static void test_wheel_kerb (void)
{
	static const block_t	kerb[2] = { GROUND, { { KERB_X, -BLOCKS_FAR, 0 }, { BLOCKS_FAR, BLOCKS_FAR, KERB_HEIGHT } } };
	static const block_t	seam[2] = { { { -BLOCKS_FAR, -BLOCKS_FAR, -64 }, { KERB_X, BLOCKS_FAR, 0 } },
		{ { KERB_X, -BLOCKS_FAR, -64 }, { BLOCKS_FAR, BLOCKS_FAR, 0 } } };
	static const block_t	one_floor[1] = { GROUND };
	static const int		heights[4] = { 4, 6, 12, 16 };
	tape_step_t	t, one;
	ride_t		r;
	movecode_t	*m;
	float		largest, least, last, z;
	int			i, k, rising;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);

	set_blocks (kerb, 2);
	on_blocks (&t, RUN_UP, 0, 0);
	memset (&r, 0, sizeof(r));
	ride_blocks (m, &t, 400, CRAWL, &r);
	front_wheel (&largest, &rising, &least, &last);
	z = true_at (&t, 2);
	TEST_CHECK (largest <= KERB_HEIGHT / 2.0f && rising >= 3 && least < 0.9f && last == 1 && r.solid == 0
		&& r.crashes == 0 && r.speed < CRASH_SPEED && true_at (&t, 0) > KERB_X + 64 && z > KERB_HEIGHT + 24
		&& z < KERB_HEIGHT + 24.5f);
	TEST_MSG ("speed %.1f; the front wheel rose over %d steps, by %.2f at most, normal z %.3f at least, %.3f at the end; "
		"ends at x %.1f, z %.2f; %d traces from a solid", r.speed, rising, largest, least, last, true_at (&t, 0), z,
		r.solid);

	// the seam: the floor as two brushes, then as one, the same ride
	set_blocks (seam, 2);
	on_blocks (&t, RUN_UP, 0, 0);
	memset (&r, 0, sizeof(r));
	ride_blocks (m, &t, 200, FLAT_OUT, &r);
	set_blocks (one_floor, 1);
	on_blocks (&one, RUN_UP, 0, 0);
	ride_blocks (m, &one, 200, FLAT_OUT, &r);
	TEST_CHECK (!memcmp (t.pm.s.origin, one.pm.s.origin, sizeof(t.pm.s.origin))
		&& !memcmp (t.pm.s.velocity, one.pm.s.velocity, sizeof(t.pm.s.velocity))
		&& !memcmp (t.state.words, one.state.words, sizeof(t.state.words)));
	TEST_CHECK (true_at (&t, 0) > KERB_X + 64);
	TEST_MSG ("over the seam: at x %.2f, on one brush at %.2f", true_at (&t, 0), true_at (&one, 0));

	for (i = 0; i < 4; i++)
		for (k = 0; k < 2; k++)
			step_met (m, heights[i], k);
	Movecode_Close (m);
}

// crawling into the overhang of face (its two blocks), the bike's head blocks it without a crash
static void head_crawls (movecode_t *m, const block_t *face)
{
	tape_step_t	t;
	ride_t		r;

	set_blocks (face, 2);
	on_blocks (&t, OVERHANG_X - 200, 0, 0);
	memset (&r, 0, sizeof(r));
	ride_blocks (m, &t, 400, CRAWL, &r);
	TEST_CHECK (r.crashes == 0 && r.speed < CRASH_SPEED && true_at (&t, 0) > OVERHANG_X - HEAD_RADIUS - 0.5f
		&& true_at (&t, 0) < OVERHANG_X - HEAD_RADIUS);
	TEST_MSG ("crawling, up to %.1f units a second: at x %.3f", r.speed, true_at (&t, 0));
}

// the bike at full throttle heading SHALLOW_YAW toward an overhang's side: its head meets the side at speed, at an
// impact speed below the crash's
static void head_brushes (movecode_t *m)
{
	static const block_t	side[2] = { GROUND, { { -BLOCKS_FAR, 64, OVERHANG_Z }, { BLOCKS_FAR, BLOCKS_FAR, BLOCKS_FAR } } };
	tape_step_t	t;
	ride_t		r;

	set_blocks (side, 2);
	on_blocks (&t, RUN_UP, 0, SHALLOW_YAW);
	memset (&r, 0, sizeof(r));
	ride_blocks (m, &t, 120, FLAT_OUT, &r);
	TEST_CHECK (r.crashes == 0 && r.speed > 2 * CRASH_SPEED && fabsf (true_at (&t, 1) - (64 - HEAD_RADIUS)) < 1);
	TEST_MSG ("along the side, up to %.1f units a second: at x %.1f, y %.3f", r.speed, true_at (&t, 0), true_at (&t, 1));
}

// the bike's head under an overhang whose underside is above the body's box and below the head. At speed the head
// meets its face: a crash, the bike stopped where the head met it (its head's radius short of the face) and held there
// with the throttle on, then let go; crawling into it, the head blocks it without a crash; brushing the overhang's
// side at speed at a shallow angle, the impact speed is below the crash's: no crash where the head meets it
static void test_head_crash (void)
{
	static const block_t	face[2] = { GROUND, { { OVERHANG_X, -BLOCKS_FAR, OVERHANG_Z },
		{ BLOCKS_FAR, BLOCKS_FAR, BLOCKS_FAR } } };
	tape_step_t	t;
	ride_t		r;
	movecode_t	*m;
	float		at, held;
	int			i;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);

	set_blocks (face, 2);
	on_blocks (&t, RUN_UP, 0, 0);
	memset (&r, 0, sizeof(r));
	for (i = 0; i < 400 && !r.crashes; i++)
		ride_blocks (m, &t, 1, FLAT_OUT, &r);
	at = true_at (&t, 0);
	TEST_CHECK (r.crashes == 1 && r.speed > CRASH_SPEED && at > OVERHANG_X - HEAD_RADIUS - 0.5f
		&& at < OVERHANG_X - HEAD_RADIUS && t.pm.s.velocity[0] == 0 && word_float (&t.state, WORD_VELREM) == 0);
	TEST_MSG ("crashed at %.1f units a second, at x %.3f", r.speed, at);
	ride_blocks (m, &t, 20, FLAT_OUT, &r);		// half a second, the throttle held
	held = true_at (&t, 0);
	TEST_CHECK (r.crashes == 21 && held == at);
	TEST_MSG ("held at x %.3f, %d commands crashed", held, r.crashes);
	ride_blocks (m, &t, 40, FLAT_OUT, &r);		// the hold over
	TEST_CHECK (!(t.state.words[WORD_CONTACT] & CRASHED) && r.crashes < 61 && true_at (&t, 0) < OVERHANG_X - HEAD_RADIUS);
	TEST_MSG ("after the hold at %.3f, %d commands crashed", true_at (&t, 0), r.crashes);

	head_crawls (m, face);
	head_brushes (m);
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
	{ "presentation", test_presentation },
	{ "layers", test_layers },
	{ "carry_draws", test_carry_draws },
	{ "command_rates", test_command_rates },
	{ "short_commands", test_short_commands },
	{ "local_words", test_local_words },
	{ "landing_shakes", test_landing_shakes },
	{ "presets", test_presets },
	{ "step_traces", test_step_traces },
	{ "wheel_kerb", test_wheel_kerb },
	{ "head_crash", test_head_crash },
	{ NULL, NULL }
};
