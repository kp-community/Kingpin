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
// returns is built from bits and is finite. Every step's result, its outputs and the record's words are hashed with
// SHA-256; the hash must be the blessed one on every compiler and every platform.
//
// To bless (after a change of the module or of the tape): run test_movecode_vehicle, copy the digest that tape_digest
// reports into BLESSED_DIGEST, run it again, and say in the commit why it changed.
//
// Partitions (what, partition, case):
//
//   Movecode_Open  the vehicle module                   opens; runs 16 and 17, not 0; 4 values, 18 words  module_opens
//   Movecode_View  the presentation: the car's camera as curves over the speed, the local yaw rate
//                  and the record's shake, its aim, its field of view; the bike's view flags and no
//                  camera                                                                            presentation
//                  the wheels' effects: the car's four smoke, the bike's two dust, each at its wheel,
//                  gated by its contact bit, at a rate over the slip word                            presentation
//                  the car's seven layers: six engine recordings by name (on and off load, at
//                  2000, 4000 and 6000 revolutions), each with its pitch and volume over the
//                  record's engine speed and its gain over the load word, no pick; and the skid on
//                  movement value 3's sound, its volume over the slip and its pitch over the speed     presentation
//                  the bike's two layers: the engine on the entity's loop sound, its pitch over
//                  the record's engine speed and its volume over the throttle, and the same skid       presentation
//   Movecode_Local the car's local words: its yaw rate in degrees a second, its slip (0 straight on,
//                  more in a turn, 0 in the air), its throttle, its load and its contact bits        local_words
//                  the throttle: the forward command over full, either way, held from 0 to 1,
//                  in both modes                                                                       local_throttle
//                  the load: the throttle while the command drives the way the gear points
//                  (standing, ahead, in reverse), 0 braking, coasting and the other way; the
//                  rule over a sweep of commands and gears in both modes                              local_load
//                  the bike's vehicle_vec[1]: its heading in degrees, the record's                  bike_heading
//   Movecode_Run   the tape on a new instance           the blessed digest, no step refused               tape_digest
//                  a step's sweeps                      the body's oriented; the wheels' and the head's spheres, one
//                                                       each a body sweep                                  step_traces
//                  the tape again on the same instance  the same digest                          tape_same_instance
//                  a flat floor, three power to weight  speeds ordered as power over weight, all above 0  three_cars
//                  the record zeroed before each step   another end position than with it kept       record_matters
//                  the bike up a ramp's foot and crest  onto the platform, no sweep from a solid      bike_climbs
//                  the body's sweeps                    oriented: no kp_trace                              bike_climbs
//                  the bike turning, then straight on   leans into the turn, then stands up               bike_leans
//                  traces of the largest finite floats  every step taken, every float word finite    nonfinite_world
//                  the bike over a kerb lower than a    the wheel's height rises smoothly, its normal tilts and comes
//                  wheel's radius; a floor of two       back, no sweep from a solid, ends on the kerb; the seam
//                  brushes; steps of 4 and 12, and of   changes nothing; it climbs 4 and 12 at speed; it stops at 14
//                  14 and 18, crawling and at speed     and 18 crawling, and crashes at them at speed      wheel_kerb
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
#include "../../qcommon/kpmovecode.h"
#include "../movecode/vehicle/vehicle_wasm.h"

#define BLESSED_DIGEST	"edc8f1468c8edc66dac7fa53888eb4a25a81462006d60cf8744171ff61c7978b"

#define MODE_CAR		16
#define MODE_BIKE		17
#define NUM_VALUES		4			// the values the module declares (the last is the skid's sound)
#define NUM_WORDS		18			// its record's words: 16 floats, 2 integers
#define NUM_FLOATS		16
#define WORD_VELREM		4			// the record's words: the velocity's remainder (3), the position's (3)
#define WORD_POSREM		7
#define WORD_LEAN		12			// the bike's lean, radians, to the right
#define WORD_YAWRATE	1			// the body's yaw rate, radians a second
#define WORD_SHAKE		15			// the camera's shake, units
#define WORD_GEAR		16			// the gear: -1 reverse, 1 to 5
#define WORD_CONTACT	17			// the wheels' contact bits, KEPT, CRASHED
#define CRASHED			0x200		// word WORD_CONTACT: a crash holds the bike
#define EDGE_COUNT		24			// records of edge values, before the random ones
#define TAPE_RANDOM		20000		// records from the generator
#define REPEAT_RECORDS	2000		// the repeat run uses this many random records
#define TAPE_SEED		0x76656869636C6573ULL
#define NUM_ENTS		8			// the entities the world's traces can name
#define RAMP_X0			256			// the ramp (bike_climbs) rises a quarter of a unit a unit from here to RAMP_X1
#define RAMP_X1			512
#define RAMP_TOP		64			// the platform's height from RAMP_X1 on
#define FLOOR_Z			194			// eighths: a body's bottom a quarter unit above a floor at 0
#define WHEEL_RADIUS	13			// the module's spheres: a wheel's, and the bike rider's head's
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

// the true position (the origin written and the record's remainder), units
static float true_at (const tape_step_t *t, int axis)
{
	return t->pm.s.origin[axis] / 8.0f + word_float (&t->state, WORD_POSREM + axis);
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

// ---- the presentation ----

// checks curve c's input (source, index) and its number of points, and returns the points
static const kpm_point_t *curve_is (const movecode_view_t *view, const kpm_curve_t *c, int source, int index, int count)
{
	TEST_CHECK (c->input.source == source && c->input.index == index);
	TEST_CHECK (c->points.count == count && c->points.size == (int)sizeof(kpm_point_t));
	return (const kpm_point_t *)(view->image + c->points.offset);
}

// the points of curve c are the count pairs (x, y) of pairs, to a thousandth
static void points_are (const movecode_view_t *view, const kpm_curve_t *c, int source, int index, const float *pairs,
	int count)
{
	const kpm_point_t	*points = curve_is (view, c, source, index, count);
	int					i;

	for (i = 0; i < count && points; i++)
	{
		TEST_CHECK (fabsf (points[i].x - pairs[2 * i]) < 1e-3f && fabsf (points[i].y - pairs[2 * i + 1]) < 1e-3f);
		TEST_MSG ("point %d is (%g, %g), not (%g, %g)", i, points[i].x, points[i].y, pairs[2 * i], pairs[2 * i + 1]);
	}
}

// the wheels' points, forward and left of the origin, in the order of the contact bits 0 to 3
static const float	car_wheels[] = { 20, 16, 20, -16, -20, 16, -20, -16 };
static const float	bike_wheels[] = { 22, 0, -22, 0 };

// the entry's count effects are all of kind, one for each wheel at its point 24 below the origin, gated by the
// wheel's contact bit (in order from 0). Each rate is over the slip (local float 1): 0 a second at 0.05, 40 at 1.05
static void effects_are (const movecode_view_t *view, int count, int kind, const float *wheels)
{
	static const float	rate[] = { 0.05f, 0, 1.05f, 40 };
	const kpm_effect_t	*e;
	int					i;

	TEST_ASSERT (view->present->effects.count == count && view->present->effects.size == (int)sizeof(kpm_effect_t));
	e = (const kpm_effect_t *)(view->image + view->present->effects.offset);
	for (i = 0; i < count; i++)
	{
		TEST_CASE_ ("effect %d", i);
		TEST_CHECK (e[i].effect == kind);
		TEST_CHECK (e[i].point[0] == wheels[2 * i] && e[i].point[1] == wheels[2 * i + 1] && e[i].point[2] == -24);
		TEST_CHECK (e[i].gate.source == KPM_SIGNAL_LOCAL_INT && e[i].gate.index == 0 && e[i].gate_bit == i);
		points_are (view, &e[i].rate, KPM_SIGNAL_LOCAL, 1, rate, 2);
	}
}

// the skid layer, the last of both modes' layers: it plays movement value 3's sound, its volume over the slip (local
// float 1) from 0 to 1 and its pitch over the speed from 0.8 at 0 to 1.2 at 1200, and has no names or other curves
static void skid_is (const movecode_view_t *view, const kpm_layer_t *l)
{
	static const float	skid_volume[] = { 0, 0, 1, 1 }, skid_pitch[] = { 0, 0.8f, 1200, 1.2f };

	TEST_CASE ("the skid");
	TEST_CHECK (l->sound == KPM_SOUND_VALUE && l->value == 3);
	points_are (view, &l->volume, KPM_SIGNAL_LOCAL, 1, skid_volume, 2);
	points_are (view, &l->pitch, KPM_SIGNAL_SPEED, 0, skid_pitch, 2);
	TEST_CHECK (l->gain.points.count == 0 && l->lowpass.points.count == 0);
	TEST_CHECK (l->names.count == 0 && l->pick.source == KPM_SIGNAL_NONE && l->pick.index == 0);
}

// the bike's two layers: the engine plays the entity's loop sound, its pitch over the record's word 10 (the engine's
// speed) from 0.25 at 750 to 4 at 12000 and its volume over the throttle (local float 2) from 0.6 to 1; then the skid
static void bike_layers_are (const movecode_view_t *view)
{
	static const float	engine_pitch[] = { 750, 0.25f, 12000, 4 }, engine_volume[] = { 0, 0.6f, 1, 1 };
	const kpm_layer_t	*l;

	TEST_ASSERT (view->present->layers.count == 2 && view->present->layers.size == (int)sizeof(kpm_layer_t));
	l = (const kpm_layer_t *)(view->image + view->present->layers.offset);
	TEST_CASE ("the engine");
	TEST_CHECK (l[0].sound == KPM_SOUND_ENTITY && l[0].value == 0);
	points_are (view, &l[0].volume, KPM_SIGNAL_LOCAL, 2, engine_volume, 2);
	points_are (view, &l[0].pitch, KPM_SIGNAL_RECORD, 10, engine_pitch, 2);
	TEST_CHECK (l[0].gain.points.count == 0 && l[0].lowpass.points.count == 0);
	TEST_CHECK (l[0].names.count == 0 && l[0].pick.source == KPM_SIGNAL_NONE && l[0].pick.index == 0);
	skid_is (view, &l[1]);
}

// the car's seven layers: six engine recordings by name, on load (gen/on0.wav to on2.wav, at 2000, 4000 and 6000
// revolutions a minute) then off load (gen/off0.wav to off2.wav), then the skid. Each recording has no pick (the one name),
// plays at the engine's speed (record float 10) over its revolutions, from 0.25 to 4, is loudest at its own speed and gone
// at its neighbours' (a triangle over the engine's speed), and its gain is the load (local float 3): on load as the load,
// off load as what is left of it
static void car_layers_are (const movecode_view_t *view)
{
	static const char	*const text[6] = { "gen/on0.wav", "gen/on1.wav", "gen/on2.wav", "gen/off0.wav", "gen/off1.wav",
							"gen/off2.wav" };
	static const float	pitch[3][4] = { { 500, 0.25f, 8000, 4 }, { 1000, 0.25f, 16000, 4 }, { 1500, 0.25f, 24000, 4 } };
	static const float	volume0[] = { 2000, 1, 4000, 0 }, volume1[] = { 2000, 0, 4000, 1, 6000, 0 },
						volume2[] = { 4000, 0, 6000, 1 };
	static const float	on_load[] = { 0, 0, 1, 1 }, off_load[] = { 0, 1, 1, 0 };
	const float *const	volume[3] = { volume0, volume1, volume2 };
	const int			points[3] = { 2, 3, 2 };
	const kpm_layer_t	*l;
	const kpm_sound_t	*names;
	int					i;

	TEST_ASSERT (view->present->layers.count == 7 && view->present->layers.size == (int)sizeof(kpm_layer_t));
	l = (const kpm_layer_t *)(view->image + view->present->layers.offset);
	for (i = 0; i < 6; i++)
	{
		TEST_CASE_ ("recording %d, %s", i, text[i]);
		TEST_CHECK (l[i].sound == KPM_SOUND_NAMES && l[i].value == 0);
		TEST_ASSERT (l[i].names.count == 1 && l[i].names.size == (int)sizeof(kpm_sound_t));
		names = (const kpm_sound_t *)(view->image + l[i].names.offset);
		TEST_CHECK_ (!strcmp (names[0].name, text[i]), "the name is %s", names[0].name);
		TEST_CHECK (l[i].pick.source == KPM_SIGNAL_NONE && l[i].pick.index == 0);
		points_are (view, &l[i].pitch, KPM_SIGNAL_RECORD, 10, pitch[i % 3], 2);
		points_are (view, &l[i].volume, KPM_SIGNAL_RECORD, 10, volume[i % 3], points[i % 3]);
		points_are (view, &l[i].gain, KPM_SIGNAL_LOCAL, 3, i < 3 ? on_load : off_load, 2);
		TEST_CHECK (l[i].lowpass.points.count == 0);
	}
	skid_is (view, &l[6]);
}

// the module's presentation through Movecode_View: the car has a camera, whose distance, height and rates and whose
// field of view are curves over the speed between 200 and 1200 units a second, whose course fades in up to 200, whose
// look is over the local yaw rate, whose shake is the record's shake word and which turns to the aim (aim_rate 12,
// recenter_wait 0.6), and four wheels that give off smoke; the bike has view flags, no camera and two wheels that give
// off dust; both have the engine and skid layers, and the module declares 4 movement values
static void test_presentation (void)
{
	static const float	distance[] = { 200, 100, 1200, 150 }, height[] = { 200, 24, 1200, 32 };
	static const float	rotation[] = { 200, 5, 1200, 8 }, position[] = { 200, 7, 1200, 12 };
	static const float	fov[] = { 200, 0, 1200, 10 }, course[] = { 0, 0, 200, 0.6f };
	static const float	look[] = { -11.25f * (180 / (float)M_PI), -45, 11.25f * (180 / (float)M_PI), 45 };
	static const float	shake[] = { 0, 0, 32, 32 };
	const kpm_camera_t	*camera;
	movecode_view_t		view;
	movecode_t			*m;
	int					blocks;

	Fake_Reset ();
	FakeFS_Reset ();
	blocks = fake_zone_blocks;
	m = open_module ();
	TEST_ASSERT (m != NULL);
	TEST_CHECK (Movecode_Presents (m));

	Movecode_View (m, MODE_CAR, &view);
	TEST_ASSERT (view.present != NULL);
	TEST_CHECK (view.state_floats == NUM_FLOATS && view.state_ints == NUM_WORDS - NUM_FLOATS);
	TEST_CHECK (view.local_floats == 4 && view.local_ints == 1);
	TEST_CHECK (view.present->mode == MODE_CAR && view.present->view == 0);
	points_are (&view, &view.present->fov, KPM_SIGNAL_SPEED, 0, fov, 2);
	TEST_ASSERT (view.present->camera.count == 1 && view.present->camera.size == (int)sizeof(kpm_camera_t));
	camera = (const kpm_camera_t *)(view.image + view.present->camera.offset);
	points_are (&view, &camera->distance, KPM_SIGNAL_SPEED, 0, distance, 2);
	points_are (&view, &camera->height, KPM_SIGNAL_SPEED, 0, height, 2);
	points_are (&view, &camera->rotation_rate, KPM_SIGNAL_SPEED, 0, rotation, 2);
	points_are (&view, &camera->position_rate, KPM_SIGNAL_SPEED, 0, position, 2);
	points_are (&view, &camera->course, KPM_SIGNAL_SPEED, 0, course, 2);
	points_are (&view, &camera->look_ahead, KPM_SIGNAL_LOCAL, 0, look, 2);
	points_are (&view, &camera->shake, KPM_SIGNAL_RECORD, WORD_SHAKE, shake, 2);
	TEST_CHECK (camera->roll == 0 && camera->shake_hz == 7);
	TEST_CHECK (camera->aim_rate == 12 && camera->recenter_wait == 0.6f);
	effects_are (&view, 4, KPM_EFFECT_SMOKE, car_wheels);
	car_layers_are (&view);

	Movecode_View (m, MODE_BIKE, &view);
	TEST_ASSERT (view.present != NULL);
	TEST_CHECK (view.present->mode == MODE_BIKE && view.present->view == (KPM_VIEW_ROLL | KPM_VIEW_PITCH | KPM_VIEW_HEADING));
	TEST_CHECK (view.present->camera.count == 0 && view.present->fov.points.count == 0);
	effects_are (&view, 2, KPM_EFFECT_DUST, bike_wheels);
	bike_layers_are (&view);
	TEST_CHECK (view.local_floats == 4 && view.local_ints == 1);
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// the car's local words after a step: its yaw rate in degrees a second, its slip (0 straight on, above 0 in a turn, at
// most 1) and the record's contact bits. In the air the slip is 0 and no bit is set. The bike has two bits
static void test_local_words (void)
{
	const movecode_local_t	*local;
	tape_step_t				t;
	movecode_t				*m;
	float					straight = 0;
	int						i;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	TEST_CHECK (Movecode_Local (m) == NULL);
	on_floor (&t, MODE_CAR);
	for (i = 0; i < 120; i++)
	{
		t.pm.cmd.forwardmove = 400;
		t.pm.cmd.sidemove = (short)(i < 80 ? 0 : 400);			// straight on, then turning
		TEST_CHECK (step (m, &t));
		if (i == 79)
		{
			local = Movecode_Local (m);
			TEST_ASSERT (local != NULL);
			straight = from_bits ((uint32_t)local->words[1]);
		}
	}
	local = Movecode_Local (m);
	TEST_ASSERT (local != NULL && local->floats == 4 && local->ints == 1);
	TEST_CHECK_ (fabsf (from_bits ((uint32_t)local->words[0]) - word_float (&t.state, WORD_YAWRATE) * (180 / (float)M_PI))
		< 1e-3f, "yaw rate %g degrees a second, the record's %g radians", from_bits ((uint32_t)local->words[0]),
		word_float (&t.state, WORD_YAWRATE));
	TEST_CHECK (fabsf (from_bits ((uint32_t)local->words[0])) > 1);		// it is turning
	TEST_CHECK_ (straight >= 0 && straight < 0.01f, "the slip straight on: %g", straight);
	TEST_CHECK_ (from_bits ((uint32_t)local->words[1]) > straight && from_bits ((uint32_t)local->words[1]) <= 1,
		"the slip in the turn: %g", from_bits ((uint32_t)local->words[1]));
	TEST_CHECK (from_bits ((uint32_t)local->words[2]) == 1);			// the command was full forward
	TEST_CHECK (from_bits ((uint32_t)local->words[3]) == 1);			// full forward at the gear's way: all of it is load
	TEST_CHECK_ (local->words[4] != 0 && local->words[4] == (t.state.words[WORD_CONTACT] & 15),
		"contact %d, the record's %d", local->words[4], t.state.words[WORD_CONTACT] & 15);

	// well above the floor: no wheel touches it, the slip is 0
	base_record (&t, MODE_CAR);
	t.pm.trace = floor_trace;
	t.world.trace_shape = floor_shape;
	t.pm.s.origin[2] = 6400;
	TEST_CHECK (step (m, &t));
	local = Movecode_Local (m);
	TEST_ASSERT (local != NULL);
	TEST_CHECK_ (local->words[1] == 0 && local->words[4] == 0, "slip bits %#x, contact %d", local->words[1],
		local->words[4]);
	Movecode_Close (m);

	// the bike has two wheels: bits 0 and 1
	m = open_module ();
	TEST_ASSERT (m != NULL);
	on_floor (&t, MODE_BIKE);
	for (i = 0; i < 40; i++)
	{
		t.pm.cmd.forwardmove = 400;
		TEST_CHECK (step (m, &t));
	}
	local = Movecode_Local (m);
	TEST_ASSERT (local != NULL && local->floats == 4 && local->ints == 1);
	TEST_CHECK_ (local->words[4] != 0 && !(local->words[4] & ~3)
		&& local->words[4] == (t.state.words[WORD_CONTACT] & 15), "contact %d, the record's %d", local->words[4],
		t.state.words[WORD_CONTACT] & 15);
	Movecode_Close (m);
}

// the throttle local word is the forward command over full throttle (400), whichever way, held from 0 to 1, in
// both modes
static void test_local_throttle (void)
{
	static const struct
	{
		int		forward;
		float	expect;
	} cases[] = {
		{ 400, 1 }, { -400, 1 }, { 200, 0.5f }, { -200, 0.5f }, { 100, 0.25f }, { -100, 0.25f }, { 0, 0 },
		{ 1, (float)(1 / 400.0) }, { -1, (float)(1 / 400.0) }, { 399, (float)(399 / 400.0) }, { 800, 1 }, { -800, 1 },
		{ 32767, 1 }, { -32768, 1 },
	};
	static const int	modes[2] = { MODE_CAR, MODE_BIKE };
	const movecode_local_t	*local;
	tape_step_t				t;
	movecode_t				*m;
	int						i, k;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	for (k = 0; k < 2; k++)
	{
		on_floor (&t, modes[k]);
		for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
		{
			t.pm.cmd.forwardmove = (short)cases[i].forward;
			TEST_CASE_ ("mode %d, forward %d", modes[k], cases[i].forward);
			TEST_CHECK (step (m, &t));
			local = Movecode_Local (m);
			TEST_ASSERT (local != NULL);
			TEST_CHECK_ (from_bits ((uint32_t)local->words[2]) == cases[i].expect, "throttle %g, not %g",
				from_bits ((uint32_t)local->words[2]), cases[i].expect);
		}
	}
	Movecode_Close (m);
}

// the load local word is the throttle while the command drives the way the gear points (full forward standing and
// ahead), and 0 braking (a reverse command while moving ahead), with no command and, in reverse, with a forward one; the
// rule holds over commands and gears in both modes
static void test_local_load (void)
{
	static const int		forwards[] = { 400, 200, 1, 0, -1, -200, -400 };
	static const int		modes[2] = { MODE_CAR, MODE_BIKE };
	const movecode_local_t	*local;
	tape_step_t				t;
	movecode_t				*m;
	float					throttle, load;
	int						i, k, n, ahead, gear;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	for (k = 0; k < 2; k++)
	{
		on_floor (&t, modes[k]);
		t.pm.cmd.forwardmove = 400;
		TEST_CASE_ ("mode %d at rest, full forward", modes[k]);
		TEST_CHECK (step (m, &t));
		local = Movecode_Local (m);
		TEST_ASSERT (local != NULL);
		TEST_CHECK (t.state.words[WORD_GEAR] == 1 && from_bits ((uint32_t)local->words[3]) == 1);

		for (n = 0; n < 80; n++)											// ahead, with the throttle held
			TEST_CHECK (step (m, &t));
		TEST_CHECK_ (speed_of (&t) > 4, "speed %g", speed_of (&t));
		local = Movecode_Local (m);
		TEST_CHECK (from_bits ((uint32_t)local->words[3]) == 1);

		t.pm.cmd.forwardmove = -400;										// braking: the throttle, and no load
		TEST_CHECK (step (m, &t));
		local = Movecode_Local (m);
		TEST_CHECK (t.state.words[WORD_GEAR] > 0);
		TEST_CHECK (from_bits ((uint32_t)local->words[2]) == 1 && from_bits ((uint32_t)local->words[3]) == 0);
		t.pm.cmd.forwardmove = -100;
		TEST_CHECK (step (m, &t));
		local = Movecode_Local (m);
		TEST_CHECK (from_bits ((uint32_t)local->words[2]) == 0.25f && from_bits ((uint32_t)local->words[3]) == 0);
		t.pm.cmd.forwardmove = 0;											// coasting
		TEST_CHECK (step (m, &t));
		local = Movecode_Local (m);
		TEST_CHECK (from_bits ((uint32_t)local->words[2]) == 0 && from_bits ((uint32_t)local->words[3]) == 0);
		t.pm.cmd.forwardmove = 100;											// a quarter of the throttle, all of it load
		TEST_CHECK (step (m, &t));
		local = Movecode_Local (m);
		TEST_CHECK (from_bits ((uint32_t)local->words[3]) == 0.25f);

		on_floor (&t, modes[k]);											// from rest in reverse: the reverse gear drives
		t.pm.cmd.forwardmove = -400;
		TEST_CHECK (step (m, &t));
		local = Movecode_Local (m);
		TEST_CHECK_ (t.state.words[WORD_GEAR] == -1 && from_bits ((uint32_t)local->words[3]) == 1, "gear %d, load %g",
			t.state.words[WORD_GEAR], from_bits ((uint32_t)local->words[3]));
		t.pm.cmd.forwardmove = 200;											// forward: load only if the gear has turned
		TEST_CHECK (step (m, &t));
		local = Movecode_Local (m);
		TEST_CHECK_ (from_bits ((uint32_t)local->words[3]) == (t.state.words[WORD_GEAR] > 0 ? 0.5f : 0), "gear %d, load %g",
			t.state.words[WORD_GEAR], from_bits ((uint32_t)local->words[3]));
	}

	for (k = 0; k < 2; k++)													// the rule, over commands from a car at speed and at rest
	{
		for (n = 0; n < 2; n++)
		{
			for (i = 0; i < (int)(sizeof(forwards) / sizeof(forwards[0])); i++)
			{
				on_floor (&t, modes[k]);
				for (ahead = 0; n && ahead < 80; ahead++)
				{
					t.pm.cmd.forwardmove = 400;
					TEST_CHECK (step (m, &t));
				}
				t.pm.cmd.forwardmove = (short)forwards[i];
				TEST_CASE_ ("mode %d, %s, forward %d", modes[k], n ? "moving" : "at rest", forwards[i]);
				TEST_CHECK (step (m, &t));
				local = Movecode_Local (m);
				TEST_ASSERT (local != NULL);
				gear = t.state.words[WORD_GEAR];
				throttle = from_bits ((uint32_t)local->words[2]);
				load = from_bits ((uint32_t)local->words[3]);
				TEST_CHECK_ (load == (forwards[i] * gear > 0 ? throttle : 0), "load %g with throttle %g, gear %d", load,
					throttle, gear);
			}
		}
	}
	Movecode_Close (m);
}

// the bike's vehicle_vec[1] is its heading in degrees: the record's heading word, which a fresh start takes from the
// view's yaw
static void test_bike_heading (void)
{
	tape_step_t	t;
	movecode_t	*m;
	float		degrees;

	Fake_Reset ();
	m = open_module ();
	TEST_ASSERT (m != NULL);
	on_floor (&t, MODE_BIKE);
	t.pm.cmd.angles[YAW] = ANGLE2SHORT (90.0f);
	drive (m, &t, 1, 0, 0, false);
	degrees = word_float (&t.state, 0) * (180 / (float)M_PI);
	TEST_CHECK_ (fabsf (t.step.vehicle_vec[1] - degrees) < 1e-3f, "vehicle_vec[1] %g, the heading word %g degrees",
		t.step.vehicle_vec[1], degrees);
	TEST_CHECK_ (fabsf (t.step.vehicle_vec[1] - 90) < 1, "heading %g degrees", t.step.vehicle_vec[1]);
	drive (m, &t, 40, 400, 0, true);
	degrees = word_float (&t.state, 0) * (180 / (float)M_PI);
	TEST_CHECK (fabsf (t.step.vehicle_vec[1] - degrees) < 1e-3f);
	Movecode_Close (m);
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

static int	ramp_solid;		// ramp_sweep's answers that start inside the solid
static int	ramp_boxes;		// ramp_trace's calls with a box of some size: the body's, which must be oriented
static int	ramp_oriented_calls;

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

	if (mins[0] || mins[1] || mins[2] || maxs[0] || maxs[1] || maxs[2])
		ramp_boxes++;
	upright (&box, &shape, mins, maxs);
	return ramp_sweep (start, end, &shape);
}

static trace_t ramp_shape (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	ramp_oriented_calls += shape->box != NULL;
	return ramp_sweep (start, end, shape);
}

// the bike at full throttle from rest on the flat, over the ramp's foot and its crest and on to the platform: it ends
// at the platform's height, 24.25 above it (the body rides that far above the ground), and no sweep of any step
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
	t.world.trace_shape = ramp_shape;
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

static int	floor_traces;		// floor_trace's and floor_shape's calls, through counted_trace and counted_shape
// counted_shape's calls: boxes, and spheres of a wheel's and of the head's radius
static int	floor_bodies, floor_wheels, floor_heads;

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

// a step's traces as the server's movement watch reads them (Movecode_Traces): every one of the step counted, none of the
// step before, the last one and its end, and on the floor a stopped one on the floor's plane. The bike's sweeps: for
// each of the body's (kp_trace_oriented, one a substep: two in a command of 25 ms), one of its head's and one of each
// wheel's (kp_trace_sphere)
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
		TEST_CHECK (floor_bodies == 2 && floor_heads == floor_bodies && floor_wheels == 2 * floor_bodies);
		TEST_MSG ("%d body sweeps, %d of the head, %d of the wheels", floor_bodies, floor_heads, floor_wheels);
		end = tr->ends[(tr->traces - 1) % MOVECODE_ENDS];
		TEST_CHECK (tr->last.endpos[0] == end[0] && tr->last.endpos[1] == end[1] && tr->last.endpos[2] == end[2]);
		TEST_CHECK (tr->stopped && tr->stop.fraction < 1 && tr->stop.normal[2] == 1);
		TEST_MSG ("step %d: %d traces, %d counted", i, tr->traces, floor_traces);
	}
	Movecode_Close (m);
}

// ---- a world of upright blocks (wheel_kerb, head_crash): a floor below z = 0, and what a case adds ----

#define MAX_SWEEPS		8192		// the wheels' sweeps block_shape keeps
#define BLOCKS_FAR		4096		// the floor and the blocks reach this far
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

// a shape swept from start to end: where its gap first goes below KPM_TRACE_STOP (it stops that far before a block, as
// the engine's sweep stops before a brush), or below the start's when that is less (found by sampling, then halving),
// so that a sweep from a surface along it or away is not stopped; one that starts inside a block stops at once, a start
// in a solid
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
	stop = gap < 0 ? 0 : gap < KPM_TRACE_STOP ? gap : KPM_TRACE_STOP;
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
// at a seam: loader.cmodel.cm_strace's chained sweeps). Steps of 4 and 12 it climbs at speed; at steps of 14 and 18
// (above a wheel's radius) it stops crawling, short of the step and on the floor, and crashes at speed
static void test_wheel_kerb (void)
{
	static const block_t	kerb[2] = { GROUND, { { KERB_X, -BLOCKS_FAR, 0 }, { BLOCKS_FAR, BLOCKS_FAR, KERB_HEIGHT } } };
	static const block_t	seam[2] = { { { -BLOCKS_FAR, -BLOCKS_FAR, -64 }, { KERB_X, BLOCKS_FAR, 0 } },
		{ { KERB_X, -BLOCKS_FAR, -64 }, { BLOCKS_FAR, BLOCKS_FAR, 0 } } };
	static const block_t	one_floor[1] = { GROUND };
	static const int		heights[4] = { 4, 12, 14, 18 };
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
	{ "presentation", test_presentation },
	{ "local_words", test_local_words },
	{ "local_throttle", test_local_throttle },
	{ "local_load", test_local_load },
	{ "bike_heading", test_bike_heading },
	{ "tape_digest", test_tape_digest },
	{ "tape_same_instance", test_tape_same_instance },
	{ "three_cars", test_three_cars },
	{ "record_matters", test_record_matters },
	{ "bike_leans", test_bike_leans },
	{ "bike_climbs", test_bike_climbs },
	{ "nonfinite_world", test_nonfinite_world },
	{ "step_traces", test_step_traces },
	{ "wheel_kerb", test_wheel_kerb },
	{ "head_crash", test_head_crash },
	{ NULL, NULL }
};
