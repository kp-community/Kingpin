/*
SPDX-License-Identifier: MIT

Copyright (C) 2026 The Community Kingpin contributors

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/
/*
 * vehicle.c: an example movement module (qcommon/kpmovecode.h) that declares two movement types of its own: 16, a car,
 * and 17, a bike. Small, readable and stable rather than tuned.
 *
 * Both are a bicycle model with slip: the front and rear axles' sideways forces come from their slip angles and are
 * held to grip times the axle's load; the rear axle drives (power over speed, held by its grip), every wheel brakes,
 * and drag and rolling resistance slow the vehicle, so its top speed comes from its power. Gears change by speed.
 *
 * The wheels (four for the car, two for the bike) are spheres of WHEEL_RADIUS, each swept straight down
 * (kp_trace_sphere) from above its point on the body's bottom: where it comes to rest is the ground's height under it
 * (the sphere's lowest point there), and so the body's pitch and roll, and which wheels touch; with none touching,
 * gravity pulls. A sphere finds the highest ground under the whole wheel, and over a kerb's lip or a crest it rests on
 * the edge, so the height rises and falls smoothly and the normal turns with it, where a ray down would jump. A wheel
 * rolls onto any edge lower than its hub; an edge as high as the hub or higher (the contact point, endpos less
 * WHEEL_RADIUS + KPM_TRACE_STOP along the normal, at or above it) is a step too high, which the vehicle meets as below.
 * So a face up to about 60 degrees from level carries a wheel, and a step of about 8 to 20 units crashes the vehicle at
 * speed, while a full wall does not: a wheel's sweep starts inside the wall and finds nothing, and the body meets it.
 * The bike leans into a turn, toward the lean that turn needs at its speed, and its roll is the lean. The body is
 * swept as a box turned with the vehicle (its heading and the ground's pitch and roll) from the old position to the
 * new; where it hits something, its velocity is turned along the surface and the rest of that step's travel is not
 * made. The box the step reports, which other entities see, is the largest upright one
 * inside it. The box is lifted CLEARANCE above the body's bottom, so that the wheels, which carry the body, meet a
 * slope or a kerb before the box does.
 *
 * The bike's rider has a head above the body's box: each step a sphere of HEAD_RADIUS, HEAD_HEIGHT above the origin, is
 * swept along the step's travel, so a low beam the box passes under stops the bike where the head meets it. A crash is
 * the module's decision, from the trace's fraction and normal: the head, or a wheel at a step too high, meets a
 * surface at the impact speed -(velocity . normal), which weighs the angle too; faster than CRASH_SPEED the vehicle
 * crashes (it stops, and is held for CRASH_TIME with the record's CRASHED bit set); slower, its velocity is turned
 * along the surface, as the body's is at a wall, and the rest of that step's travel is not made.
 *
 * The step is fixed: STEP_MSEC (8 ms). A command adds its msec to the carry, the command time left over from the
 * commands before it (record word 23), and runs every whole step the sum holds (at most 32), so the vehicle handles
 * the same at any command rate. To be drawn smoothly the step writes s.origin between the positions of its last two
 * steps, by the carry over STEP_MSEC (never past the last, which the sweep found clear, and only where the box it
 * reports reaches from the last: else at the last): the drawn origin is one step behind. The exact position is kept
 * in the record, as the difference from the origin written (POS_REMAINDER at most: above about 8000 units a second a
 * step's travel is held there, so such a vehicle is drawn short of where it is).
 *
 * What moves the vehicle depends only on a trace's fraction, end position, normal, allsolid and startsolid: the
 * server and the client name entities differently, so an entity token only fills groundentity.
 *
 * The movement values (9), each an integer; 0 is the default:
 *   0  power, kilowatts: 1 to 2000 (car 150, bike 60)
 *   1  weight, kilograms: 50 to 20000 (car 1200, bike 250)
 *   2  grip, thousandths of the weight on a wheel that it can push sideways: 100 to 3000 (car 1000, bike 1100)
 *   3  the skid sound: a sound index the game sets; the module does not read it, the presentation's second voice plays it
 *   4  the handling preset, 0 to 1: 0 the vehicle's own, 1 a looser one (the grip times 0.7)
 *   5  the grip, thousandths of the one the preset gives: 100 to 3000 (0: the preset's)
 *   6 to 8  the bike's status-bar stat, which the game sets and the step does not read: its packed source (the stat,
 *           the record word and the levels), its packed thresholds (the limit and the hold) and the image index of its
 *           first picture (kpmovecode.h's KPM_STAT_SOURCE, KPM_STAT_THRESHOLDS and KPM_STAT_IMAGE)
 *
 * The state record: 21 float words, then 3 integer words. A record of all zeros is a fresh start (the body's heading
 * from the view's yaw); every step sets KEPT, so a record a step wrote is never all zeros. The car leaves 12 and 13
 * at 0.
 *   0       heading: the body's yaw, radians, -pi to pi
 *   1       yaw rate, radians a second, to the left
 *   2, 3    pitch (nose down) and roll (right side down), degrees, as vehicle_vec
 *   4 to 6  the true velocity minus the stored one, units a second
 *   7 to 9  the true position (after the last step) minus the origin written, units
 *   10      engine speed, revolutions a minute
 *   11      the front wheel's steering angle, radians, to the left
 *   12, 13  the bike's lean, radians, to the right, and its rate, radians a second
 *   14 to 16  the position before the last step minus the origin written, units
 *   17      the camera's shake, units: set by a landing, decaying in about a quarter of a second
 *   18, 19  the front and rear tyres' slip angles at the last step, radians
 *   20      the crash's hold left, seconds, 0 to CRASH_TIME
 *   21      (integer) gear: -1 reverse, 1 to 5
 *   22      (integer) bit i: wheel i (the car's front left, front right, rear left, rear right; the bike's front,
 *           rear) touched the ground at the step's end; KEPT; CRASHED while a crash holds the vehicle
 *   23      (integer) the carry, milliseconds, 0 to STEP_MSEC - 1
 * The stored velocity is the true one rounded to the nearest eighth; the remainder is added back at the next step
 * (unless the game moved the player since), so slow acceleration and coasting survive the rounding.
 *
 * The local words (the engine reads them after each step, for the client's presentation and for the logs; none is sent):
 * 22 floats, then 5 integers; the numbers are LW_* below.
 *   0, 1    speed along the ground, and the whole speed, units a second
 *   2       yaw rate, radians a second, to the left
 *   3, 4    the front and rear tyres' slip angles, radians
 *   5       slip, 0 (grips) to 1 (slides), from the larger slip angle; 0 in the air
 *   6       the camera's shake, units
 *   7       the engine's pitch: its speed over 3000 revolutions a minute (0.25 to 4)
 *   8       the engine's volume, 0.6 to 1 by the throttle
 *   9, 10   the skid's pitch (0.8 to 1.2 by speed) and volume (the slip)
 *   11, 12  the bike's lean, radians, and its rate (0 for the car)
 *   13      the gear (-1 reverse, 1 to 5)
 *   14 to 21  the car's four list voices, a pitch then a volume each (written for the bike too, whose entry reads none
 *           of them): the engine's speed over its layer's, held to KPM_PRESENT_MIN_PITCH to KPM_PRESENT_MAX_PITCH, and
 *           its share of the blend of two layers times the load (on load: the throttle that drives the vehicle the way
 *           its gear points; off load: what is left of it). Voices 0 and 1 are the pair on load, 4 and 5 (words 18 to
 *           21) the pair off load
 *   22      (integer) the wheels' contact bits, as record word 22
 *   23 to 26  (integer) the sound list's entry of each of the four list voices: 0 to 2 on load, 3 to 5 off load
 *
 * The presentation (one entry for each type; its numbers are at the end of the file): the chase camera, the field of
 * view by speed, the look into a turn, the shake, the wheels' smoke, the voices and the camera's turn to the player's
 * aim; the bike's also a status-bar stat from a record word, with its numbers in movement values 6 to 8. The bike's two
 * voices are the engine's, on the rider's entity loop sound, and the skid's, on the sound of movement value 3.
 *
 * The car's engine is recorded in three layers, each at an engine speed (layer_rpm: 2000, 4000 and 6000 revolutions a
 * minute), on load and off load: the sound list holds six names, the three on load (entries 0 to 2) then the three off
 * load (3 to 5). Two cross-fading pairs of list voices play them, voices 0 and 1 on load and 4 and 5 off load, and the
 * skid is voice 2. Between layers k and k + 1, layer k plays on the pair's voice k & 1 with share 1 - t and layer k + 1
 * on the other with share t, t from 0 at layer k's engine speed to 1 at layer k + 1's (below the first layer and above
 * the last, one layer plays alone). A voice keeps its layer while it is heard: when the layer it should play differs from
 * the one it had at the command's start its volume is 0 for the command, and only then does its entry move. A layer
 * past a pair's first goes to the voice of its own parity, so each voice holds a layer from the first step (voice 1 of
 * each pair the second layer, at volume 0). The pair on load plays at the load, the pair off load at what is left of it.
 */
#include "../../../qcommon/kpmovecode.h"
#include "vmath.h"

#define EXPORT(name)	__attribute__((export_name(#name)))
#define IMPORT(name)	__attribute__((import_module(KPM_IMPORT_MODULE), import_name(#name)))

IMPORT(kp_trace) void kp_trace (float sx, float sy, float sz, float nx, float ny, float nz,
	float xx, float xy, float xz, float ex, float ey, float ez, int32_t offset, int32_t length);
IMPORT(kp_trace_oriented) void kp_trace_oriented (int32_t offset, int32_t length);
IMPORT(kp_trace_sphere) void kp_trace_sphere (int32_t offset, int32_t length);

#define MODE_CAR		16
#define MODE_BIKE		17
#define PMF_ON_GROUND	4			// pmove_state_t's flag: on the ground
#define KEPT			0x100		// record word 22: a step wrote the record
#define CRASHED			0x200		// record word 22: a crash holds the vehicle

#define UNITS			32.0		// units a metre
#define STEP_MSEC		8			// the fixed step, milliseconds
#define BOTTOM			-24.0		// the body's box: half-width 24, from 24 below the origin to 48 above
#define TOP				48.0
#define HALF_WIDTH		24.0
#define BODY_MASK		0x2010003	// what stops the body: MASK_PLAYERSOLID's bits (solid, window, clip, monster)
#define VIEW_HEIGHT		40.0
#define STEP_UP			18.0		// the ground is looked for from this far above the body's bottom
#define REACH			6.0			// to this far below it
#define WHEEL_RADIUS	8.0			// the wheels' spheres: no larger than CLEARANCE, nor than the room beside a wheel
#define HEAD_RADIUS		12.0		// the bike rider's head and shoulders, a sphere
#define HEAD_HEIGHT		64.0		// its centre this far above the origin: its lowest point above the box's TOP
#define CRASH_SPEED		250.0		// units a second into what the head or a wheel meets: faster is a crash
#define CRASH_TIME		1.0			// seconds a crash holds the vehicle
#define GAP				0.25		// the body rides this far above the ground
#define CLEARANCE		8.0			// the swept box's bottom is this far above the body's
#define FLOOR_NZ		0.7			// in a slide, a normal steeper than this marks a wall; a wheel's ground is not judged by it
#define FULL_MOVE		400.0		// forwardmove or sidemove for full throttle or steering
#define PEAK_SLIP		0.1			// the slip angle of a tyre's greatest sideways force, radians
#define MAX_STEER		0.5			// the front wheel's angle, radians, at most
#define STEER_RATE		4.0			// radians a second
#define MAX_YAW_RATE	8.0
#define LEAN_TIME		0.2			// seconds: the bike's lean follows the turn's this fast
#define MAX_LEAN		0.9
#define IDLE			1000.0		// engine speeds, revolutions a minute
#define REDLINE			7000.0
#define REVERSE_TOP		8.0			// metres a second in reverse gear
#define ROLLING			0.015		// rolling resistance, a fraction of the load
#define REMAINDER		0.0625		// a velocity's remainder, at most: half an eighth
#define POS_REMAINDER	64.0		// a position's difference from the origin written, at most: a step's travel at 8000 units a second
#define SHAKE_PER_SPEED	0.02		// the shake a landing gives, units for each unit a second of vertical speed lost
#define SHAKE_LANDING	16.0		// a landing's shake, at most, units
#define SHAKE_MAX		32.0		// the shake, at most, units
#define SHAKE_DECAY		12.0		// the shake loses this fraction of itself each second (about a quarter of a second to go)
#define SLIP_FULL		(3 * PEAK_SLIP)	// the slip angle at which the slip is 1
#define ENGINE_PITCH	3000.0		// engine speed, revolutions a minute, of the pitch ratio 1
#define VALUE_SKID_SOUND	3		// the movement values the module and its presentation use past power, weight and grip
#define VALUE_PRESET	4
#define VALUE_GRIP		5
#define VALUE_STAT		6			// the first of the bike's status-bar stat's movement values

typedef struct
{
	float		heading, yawrate, pitch, roll;
	float		velrem[3], posrem[3];
	float		engine, steer, lean, leanrate;
	float		prevrem[3];
	float		shake, slipf, slipr;
	float		hold;
	int32_t		gear, contact, carry;
} record_t;

#define RECORD_WORDS	24
#define RECORD_FLOATS	21

_Static_assert (sizeof (record_t) == RECORD_WORDS * 4, "the record is 24 words");
_Static_assert (offsetof (record_t, gear) == RECORD_FLOATS * 4, "the record's floats come first");

#define NUM_LAYERS		3			// the engine's recorded layers, on load and off load
#define LAYER_VOICES	4			// the car's list voices: voices 0 and 1 on load, 4 and 5 off load

// the local words the step leaves for the engine: floats, then the integers
enum
{
	LW_SPEED, LW_TOTAL, LW_YAW_RATE, LW_FRONT_SLIP, LW_REAR_SLIP, LW_SLIP, LW_SHAKE, LW_ENGINE_PITCH, LW_ENGINE_VOLUME,
	LW_SKID_PITCH, LW_SKID_VOLUME, LW_LEAN, LW_LEAN_RATE, LW_GEAR,
	LW_LAYERS,					// the car's list voices: the pitch, then the volume, of each in turn
	LW_FLOATS = LW_LAYERS + 2 * LAYER_VOICES,
	LW_CONTACT = LW_FLOATS,		// the integer words
	LW_ENTRY,					// the sound list's entry of each list voice
	LW_WORDS = LW_ENTRY + LAYER_VOICES
};

typedef struct
{
	float		f[LW_FLOATS];
	int32_t		contact;
	int32_t		entry[LAYER_VOICES];
} local_t;

_Static_assert (sizeof (local_t) == LW_WORDS * 4, "the local words are 27");
_Static_assert (offsetof (local_t, contact) == LW_FLOATS * 4, "the local floats come first");

typedef struct
{
	int			numwheels;				// the front ones first
	double		wheel[4][2];			// the wheels' points, units forward and to the left of the origin
	double		front, rear;			// metres from the centre of mass to the front and rear axles
	double		drag;					// newtons at a metre a second
	int			power, mass, grip;		// the values' defaults
} vehicle_t;

// the wheels' points, units: half the car's wheelbase and track, half the bike's wheelbase
#define CAR_X		20
#define CAR_Y		16
#define BIKE_X		22

static const vehicle_t	vehicles[2] =
{
	{ 4, { { CAR_X, CAR_Y }, { CAR_X, -CAR_Y }, { -CAR_X, CAR_Y }, { -CAR_X, -CAR_Y } }, 1.2, 1.4, 0.45, 150, 1200, 1000 },	// the car
	{ 2, { { BIKE_X, 0 }, { -BIKE_X, 0 } }, 0.7, 0.7, 0.3, 60, 250, 1100 }												// the bike
};

typedef struct
{
	double		pos[3], vel[3];			// the true position and velocity, units
	double		prev[3];				// the position before the last step
	double		shake, slipf, slipr;	// the camera's shake, units; the front and rear slip angles, radians
	int			carry;					// the command time left over, milliseconds
	double		lo, hi;					// their range: the step's width, units
	double		heading, yawrate, pitch, roll, engine, steer, lean, leanrate;
	double		engine0;				// the engine speed the command began with
	double		grad[2];				// the ground's rise a unit along x and along y
	double		gravity;				// units a second squared
	double		power, mass, grip;		// watts, kilograms, a fraction of the load
	double		hold;					// the crash's hold left, seconds
	int			gear, contact, groundentity, wall;
} sim_t;

static kpm_io_t		io;
static record_t		rec;
static kpm_otrace_t	otrace;
static kpm_strace_t	wheels[4], head;	// the wheels' sweeps and the bike rider's head's
// the box that is swept, and from which the step's upright box is made: the body's, lifted by CLEARANCE
static const float	body_mins[3] = { -HALF_WIDTH, -HALF_WIDTH, BOTTOM + CLEARANCE };
static const float	body_maxs[3] = { HALF_WIDTH, HALF_WIDTH, TOP };
static local_t	local;		// the local words, which the step fills for the engine

// the engine's recorded layers: the engine speed each was recorded at, revolutions a minute
static const double	layer_rpm[NUM_LAYERS] = { 2000, 4000, 6000 };

// the sound list: the layers on load (entries 0 to 2), then those off load (3 to 5), as the game registers them
static const kpm_sound_t	sounds[2 * NUM_LAYERS] =
{
	{ "gen/on0.wav" }, { "gen/on1.wav" }, { "gen/on2.wav" }, { "gen/off0.wav" }, { "gen/off1.wav" }, { "gen/off2.wav" }
};

#define LAYER_VOICE(v)	{ KPM_VOICE_LIST, LW_LAYERS + 2 * (v), LW_LAYERS + 2 * (v) + 1, LW_ENTRY + (v) }
#define PRESENT_WHEEL(x, y)	{ x, y, BOTTOM }		// a wheel's point: forward, left and up from the origin

// the presentation, one entry for each type: the chase camera (behind and above the eye, by speed; the direction it
// follows the vehicle and the course by their own rates; the roll the lean gives), the field of view by speed, the look
// into a turn, the shake, the wheels' smoke, two voices, and the turn to the player's aim (the camera follows the view's
// yaw at 12 a second and stays 0.6 s after the player stops aiming; both are starting values a ride settles); the bike's
// also a status-bar stat, from the numbers the game sets in movement values VALUE_STAT on
static const kpm_present_t	present[2] =
{
	{	// the car
		.mode = MODE_CAR,
		.flags = KPM_PRESENT_CAMERA | KPM_PRESENT_FOV | KPM_PRESENT_SHAKE | KPM_PRESENT_LOOK | KPM_PRESENT_SMOKE
			| KPM_PRESENT_VOICE0 | (KPM_PRESENT_VOICE0 << 1) | (KPM_PRESENT_VOICE0 << 2) | (KPM_PRESENT_VOICE0 << 4)
			| (KPM_PRESENT_VOICE0 << 5) | KPM_PRESENT_AIM,
		.speed = { 200, 1200 },
		.distance = { 100, 150 }, .height = { 24, 32 },
		.follow = { 5, 8 }, .spring = { 7, 12 },
		.course = 0.6f, .roll = 0,
		.fov = { 0, 10 },
		.look = 4,
		.aim_hold = 0.6f, .aim_follow = 12,
		.shake_hz = 7,
		.smoke_slip = 0.05f,
		.yaw_rate_word = LW_YAW_RATE, .shake_word = LW_SHAKE, .slip_word = LW_SLIP,
		.contact_word = LW_CONTACT,
		.num_wheels = 4,
		.wheel = { PRESENT_WHEEL (CAR_X, CAR_Y), PRESENT_WHEEL (CAR_X, -CAR_Y), PRESENT_WHEEL (-CAR_X, CAR_Y),
			PRESENT_WHEEL (-CAR_X, -CAR_Y) },
		.voice = { [0] = LAYER_VOICE (0), [1] = LAYER_VOICE (1), [2] = { VALUE_SKID_SOUND + 1, LW_SKID_PITCH,
			LW_SKID_VOLUME }, [4] = LAYER_VOICE (2), [5] = LAYER_VOICE (3) }
	},
	{	// the bike
		.mode = MODE_BIKE,
		.flags = KPM_PRESENT_CAMERA | KPM_PRESENT_FOV | KPM_PRESENT_SHAKE | KPM_PRESENT_LOOK | KPM_PRESENT_SMOKE
			| KPM_PRESENT_VOICE0 | (KPM_PRESENT_VOICE0 << 1) | KPM_PRESENT_AIM | KPM_PRESENT_STAT,
		.speed = { 200, 1200 },
		.distance = { 80, 120 }, .height = { 20, 28 },
		.follow = { 6, 10 }, .spring = { 8, 14 },
		.course = 0.6f, .roll = 0.4f,
		.fov = { 0, 12 },
		.look = 6,
		.aim_hold = 0.6f, .aim_follow = 12,
		.shake_hz = 8,
		.smoke_slip = 0.05f,
		.yaw_rate_word = LW_YAW_RATE, .shake_word = LW_SHAKE, .slip_word = LW_SLIP,
		.contact_word = LW_CONTACT,
		.num_wheels = 2,
		.wheel = { PRESENT_WHEEL (BIKE_X, 0), PRESENT_WHEEL (-BIKE_X, 0) },
		.voice = { { KPM_VOICE_ENTITY, LW_ENGINE_PITCH, LW_ENGINE_VOLUME }, { VALUE_SKID_SOUND + 1, LW_SKID_PITCH,
			LW_SKID_VOLUME } },
		.stat_value = VALUE_STAT
	}
};

// the bike's view rolls with its lean and pitches with the ground, and its chase camera follows its heading (word 0)
static const kpm_decl_t	decl =
{
	.size = sizeof (kpm_decl_t), .num_modes = 2, .modes = { MODE_CAR, MODE_BIKE },
	.num_values = VALUE_STAT + KPM_STAT_VALUES,
	.state_floats = RECORD_FLOATS, .state_ints = RECORD_WORDS - RECORD_FLOATS, .state_offset = (int32_t)(uintptr_t)&rec,
	.view = { 0, KPM_VIEW_ROLL | KPM_VIEW_PITCH | KPM_VIEW_CHASE_HEADING },
	.local_offset = (int32_t)(uintptr_t)&local, .local_floats = LW_FLOATS, .local_ints = LW_WORDS - LW_FLOATS,
	.present_offset = (int32_t)(uintptr_t)present, .present_count = 2, .present_size = sizeof (kpm_present_t),
	.sound_offset = (int32_t)(uintptr_t)sounds, .sound_count = 2 * NUM_LAYERS
};
static const double	gear_top[6] = { 0, 14, 26, 40, 58, 84 };	// metres a second at the redline in each gear

EXPORT(kp_io_offset) int32_t kp_io_offset (void)
{
	return (int32_t)(uintptr_t)&io;
}

EXPORT(kp_decl_offset) int32_t kp_decl_offset (void)
{
	return (int32_t)(uintptr_t)&decl;
}

static double value (int32_t v, double fallback, double lo, double hi)
{
	return v ? v_hold (v, lo, hi) : fallback;
}

static const double	preset_grip[2] = { 1, 0.7 };	// the handling presets' share of the grip

// the values, 0 for a vehicle's default
static void setup (const vehicle_t *v, sim_t *s)
{
	double	grip = value (io.in.values[2], v->grip, 100, 3000) * preset_grip[(int)v_hold (io.in.values[VALUE_PRESET], 0, 1)];

	s->power = 1000 * value (io.in.values[0], v->power, 1, 2000);
	s->mass = value (io.in.values[1], v->mass, 50, 20000);
	s->grip = grip * value (io.in.values[VALUE_GRIP], 1000, 100, 3000) / 1000000;
}

// a trace through the world; every coordinate held to what a host call takes
static void trace (const double *start, const float *mins, const float *maxs, const double *end, kpm_trace_t *t)
{
	float	a[3], b[3];
	int		i;

	for (i = 0 ; i < 3 ; i++)
	{
		a[i] = (float)v_hold (start[i], -KPM_MAX_COORD, KPM_MAX_COORD);
		b[i] = (float)v_hold (end[i], -KPM_MAX_COORD, KPM_MAX_COORD);
	}
	kp_trace (a[0], a[1], a[2], mins[0], mins[1], mins[2], maxs[0], maxs[1], maxs[2], b[0], b[1], b[2],
		(int32_t)(uintptr_t)t, (int32_t)sizeof (*t));
}

// the trace's plane normal, of length 1; 0 when it has none
static int unit_normal (const kpm_trace_t *t, double *n)
{
	double	len = v_sqrt ((double)t->normal[0] * t->normal[0] + (double)t->normal[1] * t->normal[1]
		+ (double)t->normal[2] * t->normal[2]);
	int		i;

	if (!(len > 1e-6))
		return 0;
	for (i = 0 ; i < 3 ; i++)
		n[i] = t->normal[i] / len;
	return 1;
}

// a sine and cosine of the angle (radians) made of unit length, so that the products of them are too
static void unit_pair (double angle, double *sn, double *cs)
{
	double	len;

	*sn = v_sin (angle);
	*cs = v_cos (angle);
	len = v_sqrt (*sn * *sn + *cs * *cs);
	*sn /= len;
	*cs /= len;
}

// the body's axes in the world: forward, left (the engine's left vector) and up (forward cross left), from the
// heading and the ground's pitch (nose down) and roll (right side down), as the engine turns angles. The bike's ground
// has no roll (two wheels): its record's roll is the rider's lean, which does not turn the box.
static void body_axes (const vehicle_t *v, const sim_t *s, double axis[3][3])
{
	double	sy, cy, sp, cp, sr, cr;

	unit_pair (s->heading, &sy, &cy);
	unit_pair (s->pitch * (V_PI / 180), &sp, &cp);
	unit_pair (v->numwheels == 2 ? 0 : s->roll * (V_PI / 180), &sr, &cr);
	axis[0][0] = cp * cy;
	axis[0][1] = cp * sy;
	axis[0][2] = -sp;
	axis[1][0] = sr * sp * cy - cr * sy;
	axis[1][1] = sr * sp * sy + cr * cy;
	axis[1][2] = sr * cp;
	axis[2][0] = axis[0][1] * axis[1][2] - axis[0][2] * axis[1][1];
	axis[2][1] = axis[0][2] * axis[1][0] - axis[0][0] * axis[1][2];
	axis[2][2] = axis[0][0] * axis[1][1] - axis[0][1] * axis[1][0];
}

// the largest scale, at most the given one, at which a * scale + c stays within lo .. hi (c is within them)
static double fit (double a, double c, double lo, double hi, double scale)
{
	if (a > 0 && a + c > hi)
		return v_hold ((hi - c) / a, 0, scale);
	if (a < 0 && a + c < lo)
		return v_hold ((lo - c) / a, 0, scale);
	return scale;
}

// the largest upright box that lies inside the body turned to axis: the swept box scaled toward the origin, x and y by
// one factor and z by another (the largest uniform scaling of each), z only as far as the pitch and roll need, x and y
// as far as those and the yaw need
static void upright_box (const double axis[3][3], float *mins, float *maxs)
{
	double	sz = 1, sxy = 1;
	int		corner, i, k;

	for (k = 0 ; k < 2 ; k++)
		for (i = 0 ; i < 3 ; i++)
			sz = fit ((k ? body_maxs[2] : body_mins[2]) * axis[i][2], 0, body_mins[i], body_maxs[i], sz);
	for (corner = 0 ; corner < 8 ; corner++)
		for (i = 0 ; i < 3 ; i++)
		{
			double	xy = (corner & 1 ? body_maxs[0] : body_mins[0]) * axis[i][0]
				+ (corner >> 1 & 1 ? body_maxs[1] : body_mins[1]) * axis[i][1];
			double	z = sz * (corner >> 2 & 1 ? body_maxs[2] : body_mins[2]) * axis[i][2];

			sxy = fit (xy, z, body_mins[i], body_maxs[i], sxy);
		}
	for (i = 0 ; i < 3 ; i++)
	{
		mins[i] = (float)(body_mins[i] * (i < 2 ? sxy : sz));
		maxs[i] = (float)(body_maxs[i] * (i < 2 ? sxy : sz));
	}
}

// the body swept through the world from start to end, its box turned to axis; the answer is otrace.out
static void trace_body (const double *start, const double *end, const double axis[3][3])
{
	int		i, j;

	for (i = 0 ; i < 3 ; i++)
	{
		otrace.start[i] = (float)v_hold (start[i], -KPM_MAX_COORD, KPM_MAX_COORD);
		otrace.end[i] = (float)v_hold (end[i], -KPM_MAX_COORD, KPM_MAX_COORD);
		otrace.mins[i] = body_mins[i];
		otrace.maxs[i] = body_maxs[i];
		for (j = 0 ; j < 3 ; j++)
			otrace.axis[i][j] = (float)axis[i][j];
	}
	otrace.mask = BODY_MASK;
	kp_trace_oriented ((int32_t)(uintptr_t)&otrace, (int32_t)sizeof (otrace));
}

// the state the step starts from: the stored position and velocity with the record's remainders, or a fresh start
static void read_state (sim_t *s)
{
	static const uint32_t	zero[RECORD_WORDS];
	const uint32_t			*w = (const uint32_t *)&rec;
	int		i, fresh = 1, keep = !io.in.snapinitial;

	for (i = 0 ; i < RECORD_WORDS ; i++)
		fresh &= w[i] == zero[i];
	s->lo = io.in.wide ? -268435456.0 : -4096.0;
	s->hi = io.in.wide ? 268435455.875 : 4095.875;
	for (i = 0 ; i < 3 ; i++)
	{
		s->pos[i] = io.in.s.origin[i] / 8.0 + keep * v_hold (rec.posrem[i], -POS_REMAINDER, POS_REMAINDER);
		s->prev[i] = keep ? io.in.s.origin[i] / 8.0 + v_hold (rec.prevrem[i], -POS_REMAINDER, POS_REMAINDER) : s->pos[i];
		s->vel[i] = io.in.s.velocity[i] / 8.0 + keep * v_hold (rec.velrem[i], -REMAINDER, REMAINDER);
	}
	s->heading = fresh ? (int16_t)(io.in.cmd.angles[1] + io.in.s.delta_angles[1]) * (V_PI / 32768) : rec.heading;
	s->heading = v_hold (s->heading, -V_PI, V_PI);
	s->yawrate = v_hold (rec.yawrate, -MAX_YAW_RATE, MAX_YAW_RATE);
	s->pitch = v_hold (rec.pitch, -90, 90);
	s->roll = v_hold (rec.roll, -90, 90);
	s->engine = s->engine0 = v_hold (rec.engine, 0, REDLINE);
	s->steer = v_hold (rec.steer, -MAX_STEER, MAX_STEER);
	s->lean = v_hold (rec.lean, -MAX_LEAN, MAX_LEAN);
	s->leanrate = v_hold (rec.leanrate, -100, 100);
	s->gear = fresh || rec.gear < -1 || rec.gear > 5 || !rec.gear ? 1 : rec.gear;
	s->contact = rec.contact & 15;
	s->shake = v_hold (rec.shake, 0, SHAKE_MAX);
	s->slipf = v_hold (rec.slipf, -V_PI, V_PI);
	s->slipr = v_hold (rec.slipr, -V_PI, V_PI);
	s->hold = v_hold (rec.hold, 0, CRASH_TIME);
	s->carry = keep && rec.carry > 0 && rec.carry < STEP_MSEC ? rec.carry : 0;
	s->gravity = io.in.s.gravity;
	s->groundentity = s->wall = 0;
}

// an axle's slip angle (radians) from its wheels' sideways and rolling speeds; a rolling speed under half a metre a
// second counts as half
static double slip_angle (double side, double roll)
{
	return v_atan2 (side, roll < -0.5 || roll > 0.5 ? (roll < 0 ? -roll : roll) : 0.5);
}

// an axle's sideways force (newtons) from its slip angle and its wheels' sideways speed: by the slip angle, at most
// limit, and never more than half of what stops the sideways speed in dt (mass: the axle's share)
static double tyre (double slip, double side, double limit, double mass, double dt)
{
	double	stop = 0.5 * mass * (side < 0 ? -side : side) / dt;

	return v_hold (-v_hold (slip / PEAK_SLIP, -1, 1) * limit, -stop, stop);
}

// the force along the body (newtons): the engine's through the rear axle, or the brakes, and rolling resistance;
// u is the forward speed in metres a second, load the weight on the touching wheels and rear that on the rear ones
static double drive (sim_t *s, double u, double load, double rear, double dt)
{
	double	t = v_hold (io.in.cmd.forwardmove / FULL_MOVE, -1, 1);
	double	speed = u < 0 ? -u : u, stop = s->mass * speed / dt, x, f = 0;

	if (t < 0 && u < 0.5)
		s->gear = -1;
	else if (t > 0 && u > -0.5 && s->gear < 1)
		s->gear = 1;
	if (s->gear > 0 && s->gear < 5 && speed > 0.92 * gear_top[s->gear])
		s->gear++;
	else if (s->gear > 1 && speed < 0.5 * gear_top[s->gear - 1])
		s->gear--;
	s->engine = v_hold (IDLE + (REDLINE - IDLE) * speed / (s->gear < 0 ? REVERSE_TOP : gear_top[s->gear]), 0, REDLINE);
	x = v_hold (s->engine / REDLINE, 0.15, 1);
	if (t * s->gear > 0 && s->engine < REDLINE)
	{	// the engine: its power over the speed, as much as the rear tyres hold
		f = (t < 0 ? -t : t) * s->power * x * (2 - x) * (s->gear < 0 ? 0.4 : 1) / (speed > 3 ? speed : 3);
		return (s->gear < 0 ? -1 : 1) * v_hold (f, 0, s->grip * rear);
	}
	f = (t < 0 ? -t : t) * s->grip * load * (t * u < 0) + ROLLING * load;	// brakes against the motion, and rolling
	return (u < 0 ? 1 : -1) * v_hold (f, 0, stop);
}

// the tyres and the engine on the ground for dt; the bike's lean
static void tyres (const vehicle_t *v, sim_t *s, double dt)
{
	double	c = v_cos (s->heading), sn = v_sin (s->heading);
	double	u = (s->vel[0] * c + s->vel[1] * sn) / UNITS, w = (s->vel[1] * c - s->vel[0] * sn) / UNITS;
	double	g = s->gravity > 0 ? s->gravity / UNITS : 0, base = v->front + v->rear;
	double	front = 0, rear = 0, fx, fy, ff, fr, sc, ss, target, accel[2], slope, sidef, rollf, sider;
	int		i, half = v->numwheels / 2;

	for (i = 0 ; i < half ; i++)
	{	// the front wheels come first
		front += (s->contact >> i & 1) / (double)half;
		rear += (s->contact >> (i + half) & 1) / (double)half;
	}
	front *= s->mass * g * v->rear / base;
	rear *= s->mass * g * v->front / base;
	// the steering, at speed no more than turns the vehicle as hard as its grip allows
	target = u * u * MAX_STEER > s->grip * g * base ? s->grip * g * base / (u * u) : MAX_STEER;
	target *= -v_hold (io.in.cmd.sidemove / FULL_MOVE, -1, 1);
	s->steer += v_hold (target - s->steer, -STEER_RATE * dt, STEER_RATE * dt);
	sc = v_cos (s->steer);
	ss = v_sin (s->steer);
	sidef = sc * (w + v->front * s->yawrate) - ss * u;
	rollf = sc * u + ss * (w + v->front * s->yawrate);
	sider = w - v->rear * s->yawrate;
	s->slipf = slip_angle (sidef, rollf);
	s->slipr = slip_angle (sider, u);
	ff = tyre (s->slipf, sidef, s->grip * front, s->mass * v->rear / base, dt);
	fr = tyre (s->slipr, sider, s->grip * rear, s->mass * v->front / base, dt);
	fx = drive (s, u, front + rear, rear, dt) - ff * ss;
	fy = ff * sc + fr;
	s->yawrate = v_hold (s->yawrate + (v->front * ff * sc - v->rear * fr) / (s->mass * v->front * v->rear) * dt,
		-MAX_YAW_RATE, MAX_YAW_RATE);
	// the push of the tyres, and gravity along the ground's slope
	accel[0] = (fx * c - fy * sn) / s->mass * UNITS;
	accel[1] = (fx * sn + fy * c) / s->mass * UNITS;
	slope = s->gravity / (1 + s->grad[0] * s->grad[0] + s->grad[1] * s->grad[1]);
	for (i = 0 ; i < 2 ; i++)
		s->vel[i] += (accel[i] - slope * s->grad[i]) * dt;
	if (v->numwheels == 2)
	{	// the bike leans toward the lean its turn needs: tan lean = speed times yaw rate over g
		target = v_hold (v_atan2 (-u * s->yawrate, g), -MAX_LEAN, MAX_LEAN);
		s->leanrate = (target - s->lean) * (dt < LEAN_TIME ? 1 / LEAN_TIME : 1 / dt);
		s->lean += s->leanrate * dt;
	}
}

// the vehicle along a surface of unit normal n: what of its velocity goes into the surface is taken away; a surface
// steeper than ground is a wall, which also halves the yaw rate
static void slide (sim_t *s, const double *n)
{
	double	into = s->vel[0] * n[0] + s->vel[1] * n[1] + s->vel[2] * n[2];
	int		i;

	if (into < 0)
		for (i = 0 ; i < 3 ; i++)
			s->vel[i] -= into * n[i];
	if (n[2] < FLOOR_NZ)
	{
		s->wall = 1;
		s->yawrate *= 0.5;
	}
}

// the vehicle meets a surface of unit normal n (the head's, or a step's at a wheel): faster into it than CRASH_SPEED
// it crashes (it stops, and the hold begins); slower, its velocity is turned along the surface
static void impact (sim_t *s, const double *n)
{
	if (-(s->vel[0] * n[0] + s->vel[1] * n[1] + s->vel[2] * n[2]) > CRASH_SPEED)
	{
		s->vel[0] = s->vel[1] = s->vel[2] = 0;
		s->hold = CRASH_TIME;
		s->wall = 1;
		return;
	}
	slide (s, n);
}

// the body swept from its position along its velocity for dt; where it hits something, its velocity is turned along
// the surface and the rest of the travel is not made
static void sweep (const vehicle_t *v, sim_t *s, double dt)
{
	const kpm_trace_t	*t = &otrace.out;
	double		axis[3][3], end[3], n[3];
	int			i;

	for (i = 0 ; i < 3 ; i++)
		end[i] = v_hold (s->pos[i] + s->vel[i] * dt, s->lo, s->hi);
	body_axes (v, s, axis);
	trace_body (s->pos, end, axis);
	if (t->allsolid)
	{
		for (i = 0 ; i < 3 ; i++)
			s->vel[i] = 0;
		return;
	}
	if (!(t->fraction < 1) || !unit_normal (t, n))
	{
		for (i = 0 ; i < 3 ; i++)
			s->pos[i] = end[i];
		return;
	}
	for (i = 0 ; i < 3 ; i++)
		s->pos[i] = v_hold (t->endpos[i], s->lo, s->hi);
	slide (s, n);
}

// a sphere swept through the world from start to end, stopped by what stops the body; the answer is st->out
static void trace_sphere (kpm_strace_t *st, const double *start, const double *end, double radius)
{
	int		i;

	for (i = 0 ; i < 3 ; i++)
	{
		st->start[i] = (float)v_hold (start[i], -KPM_MAX_COORD, KPM_MAX_COORD);
		st->end[i] = (float)v_hold (end[i], -KPM_MAX_COORD, KPM_MAX_COORD);
	}
	st->radius = (float)radius;
	st->mask = BODY_MASK;
	kp_trace_sphere ((int32_t)(uintptr_t)st, (int32_t)sizeof (*st));
}

// the bike rider's head swept from where the step began (s->prev) to where the body's sweep left the bike, HEAD_HEIGHT
// above the origin: where it meets something, the bike stops where the head did, and meets that surface (impact)
static void head_sweep (sim_t *s)
{
	const kpm_trace_t	*t = &head.out;
	double	from[3], to[3], n[3];
	int		i;

	for (i = 0 ; i < 3 ; i++)
	{
		from[i] = s->prev[i];
		to[i] = s->pos[i];
	}
	from[2] += HEAD_HEIGHT;
	to[2] += HEAD_HEIGHT;
	trace_sphere (&head, from, to, HEAD_RADIUS);
	if (t->allsolid || t->startsolid || !(t->fraction < 1) || !unit_normal (t, n))
		return;
	for (i = 0 ; i < 3 ; i++)
		s->pos[i] = v_hold (t->endpos[i] - (i == 2 ? HEAD_HEIGHT : 0), s->lo, s->hi);
	impact (s, n);
}

// wheel i's sphere swept straight down from STEP_UP above its point on the body's bottom to REACH below it: 1 when it
// rests on ground, whose height (the sphere's lowest point there) goes into height; 0 when it finds none, starts in a
// solid, or meets a step too high to roll onto (the contact point as high as the hub, or higher), which the vehicle
// meets (impact)
static int wheel_sweep (sim_t *s, int i, const double *bottom, double *height)
{
	const kpm_trace_t	*t = &wheels[i].out;
	double	start[3], end[3], n[3];
	int		k;

	for (k = 0 ; k < 3 ; k++)
		start[k] = end[k] = bottom[k];
	start[2] += STEP_UP + WHEEL_RADIUS;
	end[2] += WHEEL_RADIUS - REACH;
	trace_sphere (&wheels[i], start, end, WHEEL_RADIUS);
	if (t->allsolid || t->startsolid || !(t->fraction < 1) || !unit_normal (t, n))
		return 0;
	if (t->endpos[2] - (WHEEL_RADIUS + KPM_TRACE_STOP) * n[2] >= bottom[2] + WHEEL_RADIUS)
	{
		impact (s, n);
		return 0;
	}
	*height = v_hold (t->endpos[2] - WHEEL_RADIUS, bottom[2] - REACH, bottom[2] + STEP_UP);
	return 1;
}

// the wheels' sweeps down: which touch, the ground's height, slope, pitch and roll; on the ground the body rides on it
// and moves along it
static void ground (const vehicle_t *v, sim_t *s)
{
	double	c = v_cos (s->heading), sn = v_sin (s->heading), bottom[3], h[4], sum = 0, along, side;
	double	axis[3][3];
	int		i, count = 0;

	s->contact = 0;
	body_axes (v, s, axis);
	for (i = 0 ; i < v->numwheels ; i++)
	{	// the wheel's point on the body's bottom, as the body is pitched and rolled now
		bottom[0] = s->pos[0] + v->wheel[i][0] * c - v->wheel[i][1] * sn;
		bottom[1] = s->pos[1] + v->wheel[i][0] * sn + v->wheel[i][1] * c;
		bottom[2] = s->pos[2] + v->wheel[i][0] * axis[0][2] + v->wheel[i][1] * axis[1][2] + BOTTOM * axis[2][2];
		if (!wheel_sweep (s, i, bottom, &h[i]))
			continue;
		sum += h[i];
		count++;
		s->contact |= 1 << i;
		if (!s->groundentity)
			s->groundentity = wheels[i].out.ent;
	}
	if (!count)
		return;
	for (i = 0 ; i < v->numwheels ; i++)
		if (!(s->contact & (1 << i)))
			h[i] = sum / count;
	along = v->numwheels == 2 ? (h[0] - h[1]) / (v->wheel[0][0] - v->wheel[1][0])
		: (h[0] + h[1] - h[2] - h[3]) / (2 * (v->wheel[0][0] - v->wheel[2][0]));
	side = v->numwheels == 2 ? 0 : (h[0] + h[2] - h[1] - h[3]) / (2 * (v->wheel[0][1] - v->wheel[1][1]));
	along = v_hold (along, -2, 2);
	side = v_hold (side, -2, 2);
	s->pitch = -v_atan2 (along, 1) * (180 / V_PI);
	s->roll = v->numwheels == 2 ? s->lean * (180 / V_PI) : v_atan2 (side, 1) * (180 / V_PI);
	s->grad[0] = along * c - side * sn;
	s->grad[1] = along * sn + side * c;
	body_axes (v, s, axis);
	s->pos[2] = v_hold (sum / count + (GAP - BOTTOM) / axis[2][2], s->lo, s->hi);
	s->vel[2] = s->grad[0] * s->vel[0] + s->grad[1] * s->vel[1];
}

// a step of dt seconds; a landing (the wheels touch after the air) shakes the camera by the vertical speed it loses
static void substep (const vehicle_t *v, sim_t *s, double dt)
{
	double	k, fall;
	int		i, airborne = !s->contact;

	s->shake *= 1 - SHAKE_DECAY * dt;
	if (s->hold > 0)
	{	// a crash holds the vehicle where it stopped
		s->hold -= dt;
		s->vel[0] = s->vel[1] = s->yawrate = 0;
	}
	else if (s->contact)
		tyres (v, s, dt);
	if (!s->contact)
	{
		s->vel[2] -= s->gravity * dt;
		s->slipf = s->slipr = 0;
	}
	k = v_hold (v->drag * v_sqrt (s->vel[0] * s->vel[0] + s->vel[1] * s->vel[1] + s->vel[2] * s->vel[2])
		/ (UNITS * s->mass) * dt, 0, 1);
	for (i = 0 ; i < 3 ; i++)
		s->vel[i] = v_hold (s->vel[i] * (1 - k), s->lo, s->hi);
	s->heading += s->yawrate * dt;
	s->heading -= 2 * V_PI * v_floor ((s->heading + V_PI) / (2 * V_PI));
	fall = s->vel[2];
	sweep (v, s, dt);
	if (v->numwheels == 2)
		head_sweep (s);
	ground (v, s);
	if (airborne && s->contact)
	{
		double	jolt = v_hold ((s->vel[2] - fall) * SHAKE_PER_SPEED, 0, SHAKE_LANDING);

		if (jolt > s->shake)
			s->shake = jolt;
	}
}

// a true value as the stored eighths, held to the step's width
static int32_t eighths (double x, double lo, double hi)
{
	return (int32_t)v_hold (v_floor (v_hold (x, lo, hi) * 8 + 0.5), lo * 8, hi * 8);
}

// what a true value has over its stored eighths, held to bound
static float leftover (double x, int32_t stored, double bound)
{
	return (float)v_hold (x - stored / 8.0, -bound, bound);
}

// the layer the list voice of parity (0 or 1) plays at the engine speed rpm, and its share of the blend (unless share
// is NULL): between layers k and k + 1, layer k plays on the voice of k's parity with 1 - t and layer k + 1 on the other
// with t
static int layer_of (double rpm, int parity, double *share)
{
	int		k = 0;
	double	t;

	while (k < NUM_LAYERS - 2 && rpm >= layer_rpm[k + 1])
		k++;
	t = v_hold ((rpm - layer_rpm[k]) / (layer_rpm[k + 1] - layer_rpm[k]), 0, 1);
	if (share)
		*share = (k & 1) == parity ? 1 - t : t;
	return (k & 1) == parity ? k : k + 1;
}

// the car's four list voices: the pair on load plays by load, the pair off load by what is left of it, each layer at the
// engine's speed over its own. A voice whose layer is not the one it had at the command's start is silent for the
// command, so that its entry moves only while its volume is 0
static void write_layers (const sim_t *s, double load)
{
	double	share, pitch;
	int		v, layer;

	for (v = 0 ; v < LAYER_VOICES ; v++)
	{
		layer = layer_of (s->engine, v & 1, &share);
		pitch = v_hold (s->engine / layer_rpm[layer], KPM_PRESENT_MIN_PITCH, KPM_PRESENT_MAX_PITCH);
		share *= v < 2 ? load : 1 - load;
		if (layer_of (s->engine0, v & 1, NULL) != layer)
			share = 0;
		local.f[LW_LAYERS + 2 * v] = (float)pitch;
		local.f[LW_LAYERS + 2 * v + 1] = (float)share;
		local.entry[v] = (v >> 1) * NUM_LAYERS + layer;
	}
}

// the load on the engine, 0 to 1: the throttle t when it pushes the way the gear drives, else 0 (a brake, or the throttle
// of the other direction)
static double engine_load (const sim_t *s, double t)
{
	return t * s->gear > 0 ? (t < 0 ? -t : t) : 0;
}

// the local words from the step's end state and the command's throttle
static void write_local (const sim_t *s, double throttle, double load)
{
	double	front = s->slipf < 0 ? -s->slipf : s->slipf, rear = s->slipr < 0 ? -s->slipr : s->slipr;
	double	slip = s->contact ? v_hold ((front > rear ? front : rear) / SLIP_FULL, 0, 1) : 0;
	double	ground = v_sqrt (s->vel[0] * s->vel[0] + s->vel[1] * s->vel[1]);

	local.f[LW_SPEED] = (float)ground;
	local.f[LW_TOTAL] = (float)v_sqrt (ground * ground + s->vel[2] * s->vel[2]);
	local.f[LW_YAW_RATE] = (float)s->yawrate;
	local.f[LW_FRONT_SLIP] = (float)s->slipf;
	local.f[LW_REAR_SLIP] = (float)s->slipr;
	local.f[LW_SLIP] = (float)slip;
	local.f[LW_SHAKE] = (float)v_hold (s->shake, 0, SHAKE_MAX);
	local.f[LW_ENGINE_PITCH] = (float)v_hold (s->engine / ENGINE_PITCH, KPM_PRESENT_MIN_PITCH, KPM_PRESENT_MAX_PITCH);
	local.f[LW_ENGINE_VOLUME] = (float)(0.6 + 0.4 * throttle);
	local.f[LW_SKID_PITCH] = (float)(0.8 + 0.4 * v_hold (ground / 1200, 0, 1));
	local.f[LW_SKID_VOLUME] = (float)slip;
	local.f[LW_LEAN] = (float)s->lean;
	local.f[LW_LEAN_RATE] = (float)s->leanrate;
	local.f[LW_GEAR] = (float)s->gear;
	local.contact = s->contact;
	write_layers (s, load);
}

// the origin drawn: between the last two steps' positions by the carry, where the box mins..maxs reaches it from the
// last position (the sweep found both clear, not every point between them: the box can meet an edge there); else the
// last position
static void drawn_at (const sim_t *s, const float *mins, const float *maxs, double *drawn)
{
	kpm_trace_t	t;
	int			i;

	for (i = 0 ; i < 3 ; i++)
		drawn[i] = s->prev[i] + (s->pos[i] - s->prev[i]) * s->carry / STEP_MSEC;
	trace (s->pos, mins, maxs, drawn, &t);
	if (t.allsolid || t.startsolid || t.fraction < 1)
		for (i = 0 ; i < 3 ; i++)
			drawn[i] = s->pos[i];
}

static void write_output (const vehicle_t *v, sim_t *s)
{
	kpm_out_t	*out = &io.out;
	double		axis[3][3], drawn[3], throttle = v_hold (io.in.cmd.forwardmove / FULL_MOVE, -1, 1);
	int32_t		origin;
	int			i;

	body_axes (v, s, axis);
	upright_box (axis, out->mins, out->maxs);
	drawn_at (s, out->mins, out->maxs, drawn);

	out->s.pm_type = io.in.s.pm_type;
	out->s.pm_flags = (io.in.s.pm_flags & ~PMF_ON_GROUND) | (s->contact ? PMF_ON_GROUND : 0);
	out->s.pm_time = io.in.s.pm_time;
	out->s.gravity = io.in.s.gravity;
	out->s.runscale = io.in.s.runscale;
	for (i = 0 ; i < 3 ; i++)
	{
		origin = eighths (drawn[i], s->lo, s->hi);
		out->s.origin[i] = origin;
		rec.posrem[i] = leftover (s->pos[i], origin, POS_REMAINDER);
		rec.prevrem[i] = leftover (s->prev[i], origin, POS_REMAINDER);
		out->s.velocity[i] = eighths (s->vel[i], s->lo, s->hi);
		rec.velrem[i] = leftover (s->vel[i], out->s.velocity[i], REMAINDER);
		out->s.delta_angles[i] = io.in.s.delta_angles[i];
		out->viewangles[i] = (int16_t)(io.in.cmd.angles[i] + io.in.s.delta_angles[i]) * (360.0f / 65536);
	}
	out->viewangles[0] = (float)v_hold (out->viewangles[0], -89, 89);
	out->viewheight = VIEW_HEIGHT;
	out->groundentity = s->contact ? s->groundentity : 0;
	out->wall_collision = s->wall;
	out->vehicle_vec[0] = (float)s->pitch;
	out->vehicle_vec[2] = (float)s->roll;
	rec.heading = (float)v_hold (s->heading, -V_PI, V_PI);
	rec.yawrate = (float)s->yawrate;
	rec.pitch = (float)s->pitch;
	rec.roll = (float)s->roll;
	rec.engine = (float)s->engine;
	rec.steer = (float)v_hold (s->steer, -MAX_STEER, MAX_STEER);
	rec.lean = (float)v_hold (s->lean, -MAX_LEAN, MAX_LEAN);
	rec.leanrate = (float)v_hold (s->leanrate, -100, 100);
	rec.shake = (float)v_hold (s->shake, 0, SHAKE_MAX);
	rec.slipf = (float)s->slipf;
	rec.slipr = (float)s->slipr;
	rec.hold = (float)v_hold (s->hold, 0, CRASH_TIME);
	rec.gear = s->gear;
	rec.contact = s->contact | KEPT | (s->hold > 0 ? CRASHED : 0);
	rec.carry = s->carry;
	write_local (s, throttle < 0 ? -throttle : throttle, engine_load (s, throttle));
}

EXPORT(kp_move) void kp_move (void)
{
	const vehicle_t	*v = &vehicles[io.in.s.pm_type == MODE_BIKE];
	sim_t		s;
	int			msec = (int)v_hold (io.in.cmd.msec, 0, 255);
	int			i, j, steps;

	read_state (&s);
	setup (v, &s);
	s.grad[0] = s.grad[1] = 0;
	steps = (s.carry + msec) / STEP_MSEC;
	s.carry = (s.carry + msec) % STEP_MSEC;
	if (!steps || !(rec.contact & KEPT))
		ground (v, &s);		// the wheels on the ground: for the box's ground entity when no whole step runs, and for
							// a fresh start's first step, which then drives as any other
	for (i = 0 ; i < steps ; i++)
	{
		for (j = 0 ; j < 3 ; j++)
			s.prev[j] = s.pos[j];
		substep (v, &s, STEP_MSEC / 1000.0);
	}
	write_output (v, &s);
}
