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
 * and drag and rolling resistance slow the vehicle, so its top speed comes from its power. Gears change by speed. Rays
 * down from the wheels (four for the car, two for the bike) find the ground under them: its height, the body's pitch
 * and roll, and which wheels touch; with none touching, gravity pulls. The bike leans into a turn, toward the lean
 * that turn needs at its speed, and its roll is the lean. The body is swept as a box turned with the vehicle (its
 * heading and the ground's pitch and roll) from the old position to the new; what it hits it slides along. The box
 * the step reports, which other entities see, is the largest upright one inside it. The box is lifted CLEARANCE above
 * the body's bottom, so that the wheels, whose rays carry the body, meet a slope before the box does. A command is cut
 * into equal substeps of at most 16 ms (at most 16 of them).
 *
 * What moves the vehicle depends only on a trace's fraction, end position, normal, allsolid and startsolid: the
 * server and the client name entities differently, so an entity token only fills groundentity.
 *
 * The movement values (3), each an integer; 0 is the default:
 *   0  power, kilowatts: 1 to 2000 (car 150, bike 60)
 *   1  weight, kilograms: 50 to 20000 (car 1200, bike 250)
 *   2  grip, thousandths of the weight on a wheel that it can push sideways: 100 to 3000 (car 1000, bike 1100)
 *
 * The state record: 14 float words, then 2 integer words. A record of all zeros is a fresh start (the body's heading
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
 *   14      (integer) gear: -1 reverse, 1 to 5
 *   15      (integer) bit i: wheel i (the car's front left, front right, rear left, rear right; the bike's front,
 *           rear) touched the ground at the step's end; KEPT
 * The stored position and velocity are the true ones rounded to the nearest eighth; the remainders are added back at
 * the next step (unless the game moved the player since), so slow acceleration and coasting survive the rounding.
 */
#include "../../../qcommon/kpmovecode.h"
#include "vmath.h"

#define EXPORT(name)	__attribute__((export_name(#name)))
#define IMPORT(name)	__attribute__((import_module(KPM_IMPORT_MODULE), import_name(#name)))

IMPORT(kp_trace) void kp_trace (float sx, float sy, float sz, float nx, float ny, float nz,
	float xx, float xy, float xz, float ex, float ey, float ez, int32_t offset, int32_t length);
IMPORT(kp_trace_oriented) void kp_trace_oriented (int32_t offset, int32_t length);

#define MODE_CAR		16
#define MODE_BIKE		17
#define PMF_ON_GROUND	4			// pmove_state_t's flag: on the ground
#define KEPT			0x100		// record word 15: a step wrote the record

#define UNITS			32.0		// units a metre
#define STEP_MSEC		16			// a substep, at most
#define BOTTOM			-24.0		// the body's box: half-width 24, from 24 below the origin to 48 above
#define TOP				48.0
#define HALF_WIDTH		24.0
#define BODY_MASK		0x2010003	// what stops the body: MASK_PLAYERSOLID's bits (solid, window, clip, monster)
#define VIEW_HEIGHT		40.0
#define STEP_UP			18.0		// the ground is looked for from this far above the body's bottom
#define REACH			6.0			// to this far below it
#define GAP				0.25		// the body rides this far above the ground
#define CLEARANCE		8.0			// the swept box's bottom is this far above the body's
#define FLOOR_NZ		0.7			// a surface whose normal is steeper than this is a wall, not ground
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

typedef struct
{
	float		heading, yawrate, pitch, roll;
	float		velrem[3], posrem[3];
	float		engine, steer, lean, leanrate;
	int32_t		gear, contact;
} record_t;

_Static_assert (sizeof (record_t) == 16 * 4, "the record is 16 words");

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
	int			gear, contact, groundentity, wall;
} sim_t;

static kpm_io_t		io;
static record_t		rec;
static kpm_otrace_t	otrace;
// the box that is swept, and from which the step's upright box is made: the body's, lifted by CLEARANCE
static const float	body_mins[3] = { -HALF_WIDTH, -HALF_WIDTH, BOTTOM + CLEARANCE };
static const float	body_maxs[3] = { HALF_WIDTH, HALF_WIDTH, TOP };
// the bike's view rolls with its lean and pitches with the ground, and its chase camera follows its heading (word 0)
static const kpm_decl_t	decl =
{
	sizeof (kpm_decl_t), 2, { MODE_CAR, MODE_BIKE }, 3, 14, 2, (int32_t)(uintptr_t)&rec,
	{ 0, KPM_VIEW_ROLL | KPM_VIEW_PITCH | KPM_VIEW_CHASE_HEADING }, { 0, 0 }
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
	static const uint32_t	zero[16];
	const uint32_t			*w = (const uint32_t *)&rec;
	int		i, fresh = 1, keep = !io.in.snapinitial;

	for (i = 0 ; i < 16 ; i++)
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
	s->gravity = io.in.s.gravity;
	s->groundentity = s->wall = 0;
}

// an axle's sideways force (newtons) from its wheels' sideways and rolling speeds: by the slip angle, at most limit,
// and never more than half of what stops the sideways speed in dt (mass: the axle's share)
static double tyre (double side, double roll, double limit, double mass, double dt)
{
	double	slip = v_atan2 (side, roll < -0.5 || roll > 0.5 ? (roll < 0 ? -roll : roll) : 0.5);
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
	double	front = 0, rear = 0, fx, fy, ff, fr, sc, ss, target, accel[2], slope;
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
	ff = tyre (sc * (w + v->front * s->yawrate) - ss * u, sc * u + ss * (w + v->front * s->yawrate),
		s->grip * front, s->mass * v->rear / base, dt);
	fr = tyre (w - v->rear * s->yawrate, u, s->grip * rear, s->mass * v->front / base, dt);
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

// the body swept from its position along its velocity for dt; it slides along what it hits
static void sweep (const vehicle_t *v, sim_t *s, double dt)
{
	const kpm_trace_t	*t = &otrace.out;
	double		axis[3][3], end[3], n[3], into;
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
	into = s->vel[0] * n[0] + s->vel[1] * n[1] + s->vel[2] * n[2];
	for (i = 0 ; i < 3 ; i++)
	{
		s->pos[i] = v_hold (t->endpos[i], s->lo, s->hi);
		if (into < 0)
			s->vel[i] -= into * n[i];
	}
	if (n[2] < FLOOR_NZ)
	{
		s->wall = 1;
		s->yawrate *= 0.5;
	}
}

// the rays down from the wheels: which touch, the ground's height, slope, pitch and roll; on the ground the body
// rides on it and moves along it
static void ground (const vehicle_t *v, sim_t *s)
{
	static const float	point[3];
	double	c = v_cos (s->heading), sn = v_sin (s->heading), start[3], end[3], n[3], h[4], sum = 0, along, side;
	double	axis[3][3];
	int		i, count = 0;
	kpm_trace_t	t;

	s->contact = 0;
	for (i = 0 ; i < v->numwheels ; i++)
	{
		start[0] = end[0] = s->pos[0] + v->wheel[i][0] * c - v->wheel[i][1] * sn;
		start[1] = end[1] = s->pos[1] + v->wheel[i][0] * sn + v->wheel[i][1] * c;
		start[2] = s->pos[2] + BOTTOM + STEP_UP;
		end[2] = s->pos[2] + BOTTOM - REACH;
		trace (start, point, point, end, &t);
		if (t.allsolid || t.startsolid || !(t.fraction < 1) || !unit_normal (&t, n) || n[2] < FLOOR_NZ)
			continue;
		h[i] = v_hold (t.endpos[2], end[2], start[2]);
		sum += h[i];
		count++;
		s->contact |= 1 << i;
		if (!s->groundentity)
			s->groundentity = t.ent;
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

static void substep (const vehicle_t *v, sim_t *s, double dt)
{
	double	k;
	int		i;

	if (s->contact)
		tyres (v, s, dt);
	else
		s->vel[2] -= s->gravity * dt;
	k = v_hold (v->drag * v_sqrt (s->vel[0] * s->vel[0] + s->vel[1] * s->vel[1] + s->vel[2] * s->vel[2])
		/ (UNITS * s->mass) * dt, 0, 1);
	for (i = 0 ; i < 3 ; i++)
		s->vel[i] = v_hold (s->vel[i] * (1 - k), s->lo, s->hi);
	s->heading += s->yawrate * dt;
	s->heading -= 2 * V_PI * v_floor ((s->heading + V_PI) / (2 * V_PI));
	sweep (v, s, dt);
	ground (v, s);
}

// a true value as the stored eighths (held to the step's width), and what is left over
static int32_t stored (double x, double lo, double hi, float *rem)
{
	double	eighths = v_floor (v_hold (x, lo, hi) * 8 + 0.5);

	eighths = v_hold (eighths, lo * 8, hi * 8);
	*rem = (float)v_hold (x - eighths / 8, -REMAINDER, REMAINDER);
	return (int32_t)eighths;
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
	out->vehicle_vec[2] = (float)s->roll;
	rec.heading = (float)v_hold (s->heading, -V_PI, V_PI);
	rec.yawrate = (float)s->yawrate;
	rec.pitch = (float)s->pitch;
	rec.roll = (float)s->roll;
	rec.engine = (float)s->engine;
	rec.steer = (float)v_hold (s->steer, -MAX_STEER, MAX_STEER);
	rec.lean = (float)v_hold (s->lean, -MAX_LEAN, MAX_LEAN);
	rec.leanrate = (float)v_hold (s->leanrate, -100, 100);
	rec.gear = s->gear;
	rec.contact = s->contact | KEPT;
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
