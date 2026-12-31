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
 * and drag and rolling resistance slow the vehicle, so its top speed comes from its power. Gears change by speed. A
 * command is cut into equal substeps of at most 16 ms (at most 16 of them).
 *
 * The wheels (four for the car, two for the bike) are spheres of WHEEL_RADIUS, each swept straight down
 * (kp_trace_sphere) from above its point on the body's bottom: where it comes to rest is the ground's height under it
 * (the sphere's lowest point there), and so the body's pitch and roll, and which wheels touch; with none touching,
 * gravity pulls. A sphere finds the highest ground under the whole wheel, and over a kerb's lip or a crest it rests on
 * the edge, so the height rises and falls smoothly and the normal turns with it, where a ray down would jump. A wheel
 * rolls onto any edge lower than its hub; an edge as high as the hub or higher (the contact point, endpos less
 * WHEEL_RADIUS + KPM_TRACE_STOP along the normal, at or above it) is a step too high, which the vehicle meets as below.
 * So a face up to about 60 degrees from level carries a wheel, and a step of about 13 to 20 units crashes the vehicle
 * at speed, while a full wall does not: a wheel's sweep starts inside the wall and finds nothing, and the body meets
 * it. The bike leans into a turn, toward the lean that turn needs at its speed, and its roll is the lean. The body is
 * swept as a box turned with the vehicle (its heading and the ground's pitch and roll) from the old position to the
 * new; where it hits something, its velocity is turned along the surface and the rest of that substep's travel is not
 * made. The box the step reports, which other entities see, is an upright one inside it. The box is lifted
 * CLEARANCE above the body's bottom, so that the wheels, which carry the body, meet a slope or a kerb before the box
 * does.
 *
 * The bike's rider has a head above the body's box: each substep a sphere of HEAD_RADIUS, HEAD_HEIGHT above the
 * origin, is swept along the substep's travel, so a low beam the box passes under stops the bike where the head meets
 * it. A crash is the module's decision, from the trace's fraction and normal: the head, or a wheel at a step too high,
 * meets a surface at the impact speed -(velocity . normal), which weighs the angle too; faster than CRASH_SPEED the
 * vehicle crashes (it stops, and is held for CRASH_TIME with the record's CRASHED bit set); slower, its velocity is
 * turned along the surface, as the body's is at a wall, and the rest of that substep's travel is not made.
 *
 * What moves the vehicle depends only on a trace's fraction, end position, normal, allsolid and startsolid: the
 * server and the client name entities differently, so an entity token only fills groundentity.
 *
 * The movement values (4), each an integer; 0 is the default:
 *   0  power, kilowatts: 1 to 2000 (car 150, bike 60)
 *   1  weight, kilograms: 50 to 20000 (car 1200, bike 250)
 *   2  grip, thousandths of the weight on a wheel that it can push sideways: 100 to 3000 (car 1000, bike 1100)
 *   3  the skid sound: a sound index the game sets; the step does not read it, the presentation's skid layer plays it
 *
 * The state record: 16 float words, then 2 integer words. A record of all zeros is a fresh start (the body's heading
 * from the view's yaw); every step sets KEPT, so a record a step wrote is never all zeros. The car leaves 12 and 13
 * at 0.
 *   0       heading: the body's yaw, radians, -pi to pi
 *   1       yaw rate, radians a second, to the left
 *   2, 3    pitch (nose down) and roll (right side down), degrees, as vehicle_vec
 *   4 to 6  the true velocity minus the stored one, units a second
 *   7 to 9  the true position minus the stored one, units
 *   10      engine speed, revolutions a minute
 *   11      the front wheel's steering angle, radians, to the left
 *   12, 13  the bike's lean, radians, to the right, and its rate, radians a second
 *   14      the crash's hold left, seconds, 0 to CRASH_TIME
 *   15      the camera's shake, units: set by a landing, gone in about a quarter of a second
 *   16      (integer) gear: -1 reverse, 1 to 5
 *   17      (integer) bit i: wheel i (the car's front left, front right, rear left, rear right; the bike's front,
 *           rear) touched the ground at the step's end; KEPT; CRASHED while a crash holds the vehicle
 * The stored position and velocity are the true ones rounded to the nearest eighth; the remainders are added back at
 * the next step (unless the game moved the player since), so slow acceleration and coasting survive the rounding.
 *
 * The local words, which the engine reads after each step for the client's presentation and never sends: 4 floats,
 * then 1 integer.
 *   0       yaw rate, degrees a second, to the left
 *   1       slip, 0 (grips) to 1 (slides), from the larger of the axles' slip angles; 0 in the air
 *   2       throttle, 0 to 1, either way
 *   3       load, 0 to 1: the throttle while it drives the way the gear points, else 0
 *   4       (integer) the wheels that touch the ground, as record word 17's low bits
 *
 * The presentation (its tables are at the end of the declarations): the car's chase camera, which turns a little toward
 * its direction of travel, looks into a turn, shakes on a landing and turns to the player's aim, with its distance,
 * height, rates and field of view growing with speed; the bike's view rolls with its lean and pitches with the ground,
 * and the engine's chase camera follows its heading (vehicle_vec[1], in degrees). The curves over speed blend between
 * 200 and 1200 units a second. Each wheel that touches the ground and slips gives off smoke (the car's) or dust (the
 * bike's), more the more it slips. The bike plays two layers: the engine, on the rider's entity loop sound, its pitch
 * the engine's speed (record word 10) over 3000 revolutions a minute and its volume rising with the throttle; and the
 * skid, on the sound of movement value 3, as loud as the slip and pitched up with the speed. The car plays the same
 * skid, and its engine is six recordings, three on load and three off load, each a layer with one name. A recording
 * plays at the engine's speed over its own, and a triangle over the engine's speed cross-fades it with its neighbours.
 * The ones on load are as loud as the load, the ones off load as what is left of it.
 */
#include "../../../qcommon/kpmovecode.h"
#include "vmath.h"

#define EXPORT(name)	__attribute__((export_name(#name)))
#define IMPORT(name)	__attribute__((import_module(KPM_IMPORT_MODULE), import_name(#name)))

IMPORT(kp_trace_oriented) void kp_trace_oriented (int32_t offset, int32_t length);
IMPORT(kp_trace_sphere) void kp_trace_sphere (int32_t offset, int32_t length);

#define MODE_CAR		16
#define MODE_BIKE		17
#define PMF_ON_GROUND	4			// pmove_state_t's flag: on the ground
#define KEPT			0x100		// record word 16: a step wrote the record
#define CRASHED			0x200		// record word 16: a crash holds the vehicle

#define UNITS			32.0		// units a metre
#define STEP_MSEC		16			// a substep, at most
#define BOTTOM			-24.0		// the body's box: half-width 24, from 24 below the origin to 48 above
#define TOP				48.0
#define HALF_WIDTH		24.0
#define BODY_MASK		0x2010003	// what stops the body: MASK_PLAYERSOLID's bits (solid, window, clip, monster)
#define VIEW_HEIGHT		40.0
#define STEP_UP			18.0		// the ground is looked for from this far above the body's bottom
#define REACH			6.0			// to this far below it
#define WHEEL_RADIUS	13.0		// the wheels' spheres, a road wheel's size: no larger than CLEARANCE
#define HEAD_RADIUS		12.0		// the bike rider's head and shoulders, a sphere
#define HEAD_HEIGHT		64.0		// its centre this far above the origin: its lowest point above the box's TOP
#define CRASH_SPEED		250.0		// units a second into what the head or a wheel meets: faster is a crash
#define CRASH_TIME		1.0			// seconds a crash holds the vehicle
#define GAP				0.25		// the body rides this far above the ground
#define CLEARANCE		13.0		// the swept box's bottom is this far above the body's
#define FLOOR_NZ		0.7			// in a slide, a normal steeper than this marks a wall (not a wheel's ground)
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
#define REMAINDER		0.0625		// a remainder, at most: half an eighth
#define SHAKE_PER_SPEED	0.02		// the shake a landing gives, units for each unit a second of vertical speed lost
#define SHAKE_LANDING	16.0		// a landing's shake, at most, units
#define SHAKE_MAX		32.0		// the shake, at most, units
#define SHAKE_DECAY		12.0		// the shake's decay, per second: gone in about a quarter of a second
#define SLIP_FULL		(3 * PEAK_SLIP)	// the slip angle at which the slip is 1

typedef struct
{
	float		heading, yawrate, pitch, roll;
	float		velrem[3], posrem[3];
	float		engine, steer, lean, leanrate;
	float		hold, shake;
	int32_t		gear, contact;
} record_t;

#define RECORD_WORDS	18
#define RECORD_FLOATS	16
#define RECORD_SHAKE	15			// the record's shake word, which the car's camera shake reads

_Static_assert (sizeof (record_t) == RECORD_WORDS * 4, "the record is 18 words");
_Static_assert (offsetof (record_t, gear) == RECORD_FLOATS * 4, "the record's floats come first");
_Static_assert (offsetof (record_t, shake) == RECORD_SHAKE * 4, "the shake is record word 15");

typedef struct
{
	int			numwheels;				// the front ones first
	double		wheel[4][2];			// the wheels' points, units forward and to the left of the origin
	double		front, rear;			// metres from the centre of mass to the front and rear axles
	double		drag;					// newtons at a metre a second
	int			power, mass, grip;		// the values' defaults
} vehicle_t;

static const vehicle_t	vehicles[2] =
{
	{ 4, { { 20, 16 }, { 20, -16 }, { -20, 16 }, { -20, -16 } }, 1.2, 1.4, 0.45, 150, 1200, 1000 },	// the car
	{ 2, { { 22, 0 }, { -22, 0 } }, 0.7, 0.7, 0.3, 60, 250, 1100 }									// the bike
};

typedef struct
{
	double		pos[3], vel[3];			// the true position and velocity, units
	double		lo, hi;					// their range: the step's width, units
	double		heading, yawrate, pitch, roll, engine, steer, lean, leanrate;
	double		grad[2];				// the ground's rise a unit along x and along y
	double		gravity;				// units a second squared
	double		power, mass, grip;		// watts, kilograms, a fraction of the load
	double		hold;					// the crash's hold left, seconds
	double		shake;					// the camera's shake, units
	double		slipf, slipr;			// the front and rear axles' slip angles at the last substep, radians
	int			gear, contact, groundentity, wall;
} sim_t;

static kpm_io_t				io;
static record_t				rec;
static kpm_trace_oriented_t	otrace;
static kpm_trace_sphere_t	wheels[4], head;	// the wheels' sweeps and the bike rider's head's
// the box that is swept, and from which the step's upright box is made: the body's, lifted by CLEARANCE
static const float	body_mins[3] = { -HALF_WIDTH, -HALF_WIDTH, BOTTOM + CLEARANCE };
static const float	body_maxs[3] = { HALF_WIDTH, HALF_WIDTH, TOP };

// the local words the step leaves for the engine: the floats, then one integer, the contact bits
enum
{
	LW_YAW_RATE, LW_SLIP, LW_THROTTLE, LW_LOAD,
	LW_FLOATS
};

static struct
{
	float		f[LW_FLOATS];
	int32_t		contact;
} local;

// a table in the first image (kpmovecode.h's kpm_span_t), and a curve of the points table over a signal
#define SPAN(table)			{ (int32_t)(uintptr_t)(table), sizeof (table) / sizeof ((table)[0]), sizeof ((table)[0]) }
#define CURVE(source, index, points)	{ { source, index }, SPAN (points) }
#define OVER_SPEED(points)	CURVE (KPM_SIGNAL_SPEED, 0, points)

// the car's camera: each pair is its value at 200 and at 1200 units a second, and between them on a straight line
static const kpm_point_t	car_distance[] = { { 200, 100 }, { 1200, 150 } };
static const kpm_point_t	car_height[] = { { 200, 24 }, { 1200, 32 } };
static const kpm_point_t	car_rotation[] = { { 200, 5 }, { 1200, 8 } };
static const kpm_point_t	car_position[] = { { 200, 7 }, { 1200, 12 } };
static const kpm_point_t	car_fov[] = { { 200, 0 }, { 1200, 10 } };
// the course comes in with the speed up to 200 units a second, where the direction of travel is clear
static const kpm_point_t	car_course[] = { { 0, 0 }, { 200, 0.6f } };
// 4 degrees of look for each radian a second of yaw rate (x is in degrees a second), at most 45
static const kpm_point_t	car_look[] = { { -11.25 * (180 / V_PI), -45 }, { 11.25 * (180 / V_PI), 45 } };
// the shake is the record's shake word itself
static const kpm_point_t	car_shake[] = { { 0, 0 }, { SHAKE_MAX, SHAKE_MAX } };

static const kpm_camera_t	car_camera[] =
{
	{
		.distance = OVER_SPEED (car_distance), .height = OVER_SPEED (car_height),
		.rotation_rate = OVER_SPEED (car_rotation), .position_rate = OVER_SPEED (car_position),
		.course = OVER_SPEED (car_course),
		.look_ahead = CURVE (KPM_SIGNAL_LOCAL, LW_YAW_RATE, car_look),
		.shake = CURVE (KPM_SIGNAL_RECORD, RECORD_SHAKE, car_shake), .shake_hz = 7,
		.aim_rate = 12, .recenter_wait = 0.6f
	}
};

// a wheel's emissions a second over the slip: none up to 0.05, then 40 for each 1 of slip
static const kpm_point_t	slip_rate[] = { { 0.05f, 0 }, { 1.05f, 40 } };

// an effect of kind at a wheel's point on the body's bottom, emitted while the wheel's contact bit is set
#define WHEEL_EFFECT(kind, x, y, bit) \
	{ kind, { x, y, BOTTOM }, { KPM_SIGNAL_LOCAL_INT, 0 }, bit, CURVE (KPM_SIGNAL_LOCAL, LW_SLIP, slip_rate) }

static const kpm_effect_t	car_smoke[] =
{
	WHEEL_EFFECT (KPM_EFFECT_SMOKE, 20, 16, 0), WHEEL_EFFECT (KPM_EFFECT_SMOKE, 20, -16, 1),
	WHEEL_EFFECT (KPM_EFFECT_SMOKE, -20, 16, 2), WHEEL_EFFECT (KPM_EFFECT_SMOKE, -20, -16, 3)
};
static const kpm_effect_t	bike_dust[] =
{
	WHEEL_EFFECT (KPM_EFFECT_DUST, 22, 0, 0), WHEEL_EFFECT (KPM_EFFECT_DUST, -22, 0, 1)
};

#define VALUE_SKID_SOUND	3			// the movement value of the skid's sound
#define RECORD_ENGINE		10			// the record's word of the engine's speed

// the bike's engine: its pitch the engine's speed over 3000 revolutions a minute, 0.25 to 4, and its volume 0.6 to 1
// by the throttle; the skid: as loud as the slip, pitched 0.8 to 1.2 by the speed
static const kpm_point_t	engine_pitch[] = { { 750, 0.25f }, { 12000, 4 } };
static const kpm_point_t	engine_volume[] = { { 0, 0.6f }, { 1, 1 } };
static const kpm_point_t	skid_volume[] = { { 0, 0 }, { 1, 1 } };
static const kpm_point_t	skid_pitch[] = { { 0, 0.8f }, { 1200, 1.2f } };

#define SKID_LAYER	{ .sound = KPM_SOUND_VALUE, .value = VALUE_SKID_SOUND, \
	.volume = CURVE (KPM_SIGNAL_LOCAL, LW_SLIP, skid_volume), .pitch = OVER_SPEED (skid_pitch) }

// the bike's engine, on the rider's entity loop sound, and the skid
static const kpm_layer_t	bike_layers[] =
{
	{ .sound = KPM_SOUND_ENTITY, .volume = CURVE (KPM_SIGNAL_LOCAL, LW_THROTTLE, engine_volume),
		.pitch = CURVE (KPM_SIGNAL_RECORD, RECORD_ENGINE, engine_pitch) },
	SKID_LAYER
};

// the car's engine recordings, as the game registers them: on load at 2000, 4000 and 6000 revolutions a minute, then
// off load at the same speeds
static const kpm_sound_t	on0[] = { { "gen/on0.wav" } }, on1[] = { { "gen/on1.wav" } }, on2[] = { { "gen/on2.wav" } };
static const kpm_sound_t	off0[] = { { "gen/off0.wav" } }, off1[] = { { "gen/off1.wav" } },
							off2[] = { { "gen/off2.wav" } };

// a recording plays at the engine's speed over the speed it was made at, 0.25 to 4
static const kpm_point_t	pitch2000[] = { { 500, 0.25f }, { 8000, 4 } };
static const kpm_point_t	pitch4000[] = { { 1000, 0.25f }, { 16000, 4 } };
static const kpm_point_t	pitch6000[] = { { 1500, 0.25f }, { 24000, 4 } };
// each recording is loudest at its own speed and gone at its neighbours'
static const kpm_point_t	volume2000[] = { { 2000, 1 }, { 4000, 0 } };
static const kpm_point_t	volume4000[] = { { 2000, 0 }, { 4000, 1 }, { 6000, 0 } };
static const kpm_point_t	volume6000[] = { { 4000, 0 }, { 6000, 1 } };
// the recordings on load as loud as the load, those off load as what is left of it
static const kpm_point_t	on_load[] = { { 0, 0 }, { 1, 1 } };
static const kpm_point_t	off_load[] = { { 0, 1 }, { 1, 0 } };

// a recording's layer: its name, its pitch and volume over the engine's speed, its gain over the load
#define ENGINE_LAYER(name, by_speed, loudness, by_load)	{ .sound = KPM_SOUND_NAMES, .names = SPAN (name), \
	.pitch = CURVE (KPM_SIGNAL_RECORD, RECORD_ENGINE, by_speed), \
	.volume = CURVE (KPM_SIGNAL_RECORD, RECORD_ENGINE, loudness), .gain = CURVE (KPM_SIGNAL_LOCAL, LW_LOAD, by_load) }

static const kpm_layer_t	car_layers[] =
{
	ENGINE_LAYER (on0, pitch2000, volume2000, on_load), ENGINE_LAYER (on1, pitch4000, volume4000, on_load),
	ENGINE_LAYER (on2, pitch6000, volume6000, on_load), ENGINE_LAYER (off0, pitch2000, volume2000, off_load),
	ENGINE_LAYER (off1, pitch4000, volume4000, off_load), ENGINE_LAYER (off2, pitch6000, volume6000, off_load),
	SKID_LAYER
};

// the presentation, one entry for each type
static const kpm_present_t	present[] =
{
	{ .mode = MODE_CAR, .fov = OVER_SPEED (car_fov), .camera = SPAN (car_camera), .effects = SPAN (car_smoke),
		.layers = SPAN (car_layers) },
	{ .mode = MODE_BIKE, .view = KPM_VIEW_ROLL | KPM_VIEW_PITCH | KPM_VIEW_HEADING, .effects = SPAN (bike_dust),
		.layers = SPAN (bike_layers) }
};

static const kpm_decl_t	decl =
{
	.size = sizeof (kpm_decl_t), .num_modes = 2, .modes = { MODE_CAR, MODE_BIKE }, .num_values = VALUE_SKID_SOUND + 1,
	.state_floats = RECORD_FLOATS, .state_ints = RECORD_WORDS - RECORD_FLOATS, .state_offset = (int32_t)(uintptr_t)&rec,
	.local_offset = (int32_t)(uintptr_t)&local, .local_floats = LW_FLOATS, .local_ints = 1, .present = SPAN (present)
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

// the values, 0 for a vehicle's default
static void setup (const vehicle_t *v, sim_t *s)
{
	s->power = 1000 * value (io.in.values[0], v->power, 1, 2000);
	s->mass = value (io.in.values[1], v->mass, 50, 20000);
	s->grip = value (io.in.values[2], v->grip, 100, 3000) / 1000;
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

// the sine and cosine of the angle (radians), scaled so that the pair is of unit length: the axes built from such
// pairs then stay of unit length too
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

// an upright box that lies inside the body turned to axis: the swept box shrunk toward the origin, first in z as far as
// the pitch and roll need, then in x and y (by one factor) as far as those and the yaw need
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
		s->pos[i] = io.in.s.origin[i] / 8.0 + keep * v_hold (rec.posrem[i], -REMAINDER, REMAINDER);
		s->vel[i] = io.in.s.velocity[i] / 8.0 + keep * v_hold (rec.velrem[i], -REMAINDER, REMAINDER);
	}
	s->heading = fresh ? (int16_t)(io.in.cmd.angles[1] + io.in.s.delta_angles[1]) * (V_PI / 32768) : rec.heading;
	s->heading = v_hold (s->heading, -V_PI, V_PI);
	s->yawrate = v_hold (rec.yawrate, -MAX_YAW_RATE, MAX_YAW_RATE);
	s->pitch = v_hold (rec.pitch, -90, 90);
	s->roll = v_hold (rec.roll, -90, 90);
	s->engine = v_hold (rec.engine, 0, REDLINE);
	s->steer = v_hold (rec.steer, -MAX_STEER, MAX_STEER);
	s->lean = v_hold (rec.lean, -MAX_LEAN, MAX_LEAN);
	s->leanrate = 0;
	s->gear = fresh || rec.gear < -1 || rec.gear > 5 || !rec.gear ? 1 : rec.gear;
	s->contact = rec.contact & 15;
	s->hold = v_hold (rec.hold, 0, CRASH_TIME);
	s->shake = v_hold (rec.shake, 0, SHAKE_MAX);
	s->slipf = s->slipr = 0;
	s->gravity = io.in.s.gravity;
	s->groundentity = s->wall = 0;
}

// an axle's slip angle (radians) from its wheels' sideways and rolling speeds; a rolling speed under 0.5 counts as 0.5
static double slip_angle (double side, double roll)
{
	return v_atan2 (side, roll < -0.5 || roll > 0.5 ? (roll < 0 ? -roll : roll) : 0.5);
}

// an axle's sideways force (newtons) from its slip angle and its wheels' sideways speed: at most limit, and never more
// than half of what stops the sideways speed in dt (mass: the axle's share)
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

// slides the vehicle along a surface of unit normal n: the part of its velocity that points into the surface is taken
// away. A surface too steep to be ground is a wall, which also halves the yaw rate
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

// the vehicle meets a surface of unit normal n (the head's, or a step's at a wheel). Faster into it than CRASH_SPEED,
// it crashes: it stops and the hold begins. Slower, it slides along the surface
static void impact (sim_t *s, const double *n)
{
	if (-(s->vel[0] * n[0] + s->vel[1] * n[1] + s->vel[2] * n[2]) > CRASH_SPEED)
	{
		s->vel[0] = s->vel[1] = s->vel[2] = 0;
		s->yawrate = 0;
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
static void trace_sphere (kpm_trace_sphere_t *st, const double *start, const double *end, double radius)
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

// sweeps the bike rider's head, HEAD_HEIGHT above the origin, from where the substep began (start) to where the body's
// sweep left the bike. Where the head meets something, the bike stops there and meets that surface (impact)
static void head_sweep (sim_t *s, const double *start)
{
	const kpm_trace_t	*t = &head.out;
	double	from[3], to[3], n[3];
	int		i;

	for (i = 0 ; i < 3 ; i++)
	{
		from[i] = start[i];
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

// sweeps wheel i's sphere straight down from STEP_UP above its point on the body's bottom to REACH below it. 1 when it
// rests on ground, whose height (the sphere's lowest point) goes into height. 0 when it finds none, starts in a solid,
// or touches a step as high as its hub or higher, too high to roll onto, which the vehicle then meets (impact)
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
	double	k, start[3], vz_before;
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
	for (i = 0 ; i < 3 ; i++)
		start[i] = s->pos[i];
	vz_before = s->vel[2];
	sweep (v, s, dt);
	if (v->numwheels == 2)
		head_sweep (s, start);
	ground (v, s);
	if (airborne && s->contact)
	{
		double	jolt = v_hold ((s->vel[2] - vz_before) * SHAKE_PER_SPEED, 0, SHAKE_LANDING);

		if (jolt > s->shake)
			s->shake = jolt;
	}
}

// a true value as the stored eighths (held to the step's width), and what is left over
static int32_t stored (double x, double lo, double hi, float *rem)
{
	double	eighths = v_floor (v_hold (x, lo, hi) * 8 + 0.5);

	eighths = v_hold (eighths, lo * 8, hi * 8);
	*rem = (float)v_hold (x - eighths / 8, -REMAINDER, REMAINDER);
	return (int32_t)eighths;
}

// the slip, 0 to 1, from the larger of the axles' slip angles; 0 in the air
static double slip (const sim_t *s)
{
	double	front = s->slipf < 0 ? -s->slipf : s->slipf, rear = s->slipr < 0 ? -s->slipr : s->slipr;

	return s->contact ? v_hold ((front > rear ? front : rear) / SLIP_FULL, 0, 1) : 0;
}

static void write_output (const vehicle_t *v, sim_t *s)
{
	kpm_out_t	*out = &io.out;
	double		axis[3][3];
	int			i;

	body_axes (v, s, axis);
	upright_box (axis, out->mins, out->maxs);

	out->s.pm_type = io.in.s.pm_type;
	out->s.pm_flags = (io.in.s.pm_flags & ~PMF_ON_GROUND) | (s->contact ? PMF_ON_GROUND : 0);
	out->s.pm_time = io.in.s.pm_time;
	out->s.gravity = io.in.s.gravity;
	out->s.runscale = io.in.s.runscale;
	for (i = 0 ; i < 3 ; i++)
	{
		out->s.origin[i] = stored (s->pos[i], s->lo, s->hi, &rec.posrem[i]);
		out->s.velocity[i] = stored (s->vel[i], s->lo, s->hi, &rec.velrem[i]);
		out->s.delta_angles[i] = io.in.s.delta_angles[i];
		out->viewangles[i] = (int16_t)(io.in.cmd.angles[i] + io.in.s.delta_angles[i]) * (360.0f / 65536);
	}
	out->viewangles[0] = (float)v_hold (out->viewangles[0], -89, 89);
	out->viewheight = VIEW_HEIGHT;
	out->groundentity = s->contact ? s->groundentity : 0;
	out->wall_collision = s->wall;
	out->vehicle_vec[0] = (float)s->pitch;
	out->vehicle_vec[1] = (float)(v_hold (s->heading, -V_PI, V_PI) * (180 / V_PI));
	out->vehicle_vec[2] = (float)s->roll;
	rec.heading = (float)v_hold (s->heading, -V_PI, V_PI);
	rec.yawrate = (float)s->yawrate;
	rec.pitch = (float)s->pitch;
	rec.roll = (float)s->roll;
	rec.engine = (float)s->engine;
	rec.steer = (float)v_hold (s->steer, -MAX_STEER, MAX_STEER);
	rec.lean = (float)v_hold (s->lean, -MAX_LEAN, MAX_LEAN);
	rec.leanrate = (float)v_hold (s->leanrate, -100, 100);
	rec.hold = (float)v_hold (s->hold, 0, CRASH_TIME);
	rec.shake = (float)v_hold (s->shake, 0, SHAKE_MAX);
	rec.gear = s->gear;
	rec.contact = s->contact | KEPT | (s->hold > 0 ? CRASHED : 0);
	local.f[LW_YAW_RATE] = (float)(s->yawrate * (180 / V_PI));
	local.f[LW_SLIP] = (float)slip (s);
	local.f[LW_THROTTLE] = (float)v_hold (io.in.cmd.forwardmove < 0 ? -io.in.cmd.forwardmove / FULL_MOVE
		: io.in.cmd.forwardmove / FULL_MOVE, 0, 1);
	local.f[LW_LOAD] = io.in.cmd.forwardmove * s->gear > 0 ? local.f[LW_THROTTLE] : 0;
	local.contact = s->contact;
}

EXPORT(kp_move) void kp_move (void)
{
	const vehicle_t	*v = &vehicles[io.in.s.pm_type == MODE_BIKE];
	sim_t		s;
	int			msec = (int)v_hold (io.in.cmd.msec, 0, 255);
	int			i, n = (msec + STEP_MSEC - 1) / STEP_MSEC;

	read_state (&s);
	setup (v, &s);
	s.grad[0] = s.grad[1] = 0;
	for (i = 0 ; i < n ; i++)
		substep (v, &s, msec / 1000.0 / n);
	write_output (v, &s);
}
