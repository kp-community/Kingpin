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
// unit tests of an entity's direction as the scene draws it (client/cl_dircore.c). The header is included alone: it
// compiles with nothing but game/q_shared.h, which it includes itself.
//
// The parts' angles are checked against the frame the renderer would draw them in, built here from rotation matrices:
// a model is turned by its yaw about z, then by its pitch about y (a positive pitch puts the nose down), then by minus
// its roll about x. Its columns are the model's forward, left and up axes in the world. The frame the scene draws a
// model in is also the one an entity's own collision shape turns by (qcommon/cmobox.c, CMO_EntityAxes): the two are
// pinned together.
#include <math.h>
#include "acutest.h"
#include "../../client/cl_dircore.h"
// the unit under test, with its static CL_DirModelAxes
#include "../../client/cl_dircore.c"	// NOLINT(bugprone-suspicious-include): a unit under test, not one of the fakes
#include "../../qcommon/cmobox.h"

typedef double	mat3_t[3][3];		// [row][column]

static qboolean Near (float a, float b, float eps)
{
	return fabs ((double)a - b) <= eps;
}

// how far a is from b, the short way round
static double AngleOff (double a, double b)
{
	double	d = fmod (a - b, 360.0);

	if (d >= 180)
		d -= 360;
	else if (d < -180)
		d += 360;
	return d;
}

// a turn by deg about axis (0 x, 1 y, 2 z), right-handed
static void Rotation (int axis, double deg, mat3_t m)
{
	double	c = cos (deg * M_PI / 180), s = sin (deg * M_PI / 180);
	int		a = (axis + 1) % 3, b = (axis + 2) % 3;
	int		i, j;

	for (i=0 ; i<3 ; i++)
		for (j=0 ; j<3 ; j++)
			m[i][j] = i == j;
	m[a][a] = m[b][b] = c;
	m[a][b] = -s;
	m[b][a] = s;
}

static void Multiply (mat3_t a, mat3_t b, mat3_t out)
{
	int		i, j;

	for (i=0 ; i<3 ; i++)
		for (j=0 ; j<3 ; j++)
			out[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
}

// the frame a model is drawn in, by its angles (pitch, yaw, roll)
static void ModelFrame (double pitch, double yaw, double roll, mat3_t m)
{
	mat3_t	rz, ry, rx, t;

	Rotation (2, yaw, rz);
	Rotation (1, pitch, ry);
	Rotation (0, -roll, rx);
	Multiply (rz, ry, t);
	Multiply (t, rx, m);
}

// the parts' frame by the design: the entity's frame turned about its up axis by the direction's yaw less its own,
// then about the turned right axis by the share of the direction's pitch (a positive pitch puts the nose down)
static void PartsFrame (const vec3_t angles, const float dir[2], mat3_t m)
{
	mat3_t	entity, turn;

	ModelFrame (angles[PITCH], angles[YAW], angles[ROLL], entity);
	ModelFrame (CL_DIR_PITCH_SHARE * dir[PITCH], dir[YAW] - angles[YAW], 0, turn);
	Multiply (entity, turn, m);
}

static qboolean Finite (const vec3_t v)
{
	return isfinite (v[0]) && isfinite (v[1]) && isfinite (v[2]);
}

// the parts' angles for angles and dir are finite and draw them in the design's frame, within eps
static void CheckParts (const vec3_t angles, const float dir[2], double eps)
{
	vec3_t	out;
	mat3_t	want, got;
	double	worst = 0;
	int		i, j;

	CL_DirPartAngles (angles, dir, out);
	TEST_CHECK_ (Finite (out), "(%g %g %g) by (%g %g): finite", angles[0], angles[1], angles[2], dir[0], dir[1]);
	PartsFrame (angles, dir, want);
	ModelFrame (out[PITCH], out[YAW], out[ROLL], got);
	for (i=0 ; i<3 ; i++)
		for (j=0 ; j<3 ; j++)
			if (fabs (want[i][j] - got[i][j]) > worst)
				worst = fabs (want[i][j] - got[i][j]);
	TEST_CHECK_ (worst <= eps, "(%g %g %g) by (%g %g): frame within %g", angles[0], angles[1], angles[2], dir[0], dir[1],
		eps);
	TEST_MSG ("out (%g %g %g), worst difference %g", out[PITCH], out[YAW], out[ROLL], worst);
}

// the header gives the direction's type and the share of the pitch
static void test_header (void)
{
	entdir_t	dir = {true, {10, -20}};

	TEST_CHECK (dir.set && dir.angles[PITCH] == 10 && dir.angles[YAW] == -20);
	TEST_CHECK (CL_DIR_PITCH_SHARE > 0 && CL_DIR_PITCH_SHARE < 1);
}

// no direction in the last frame: none, and out untouched; none in the frame before: the last frame's
static void test_lerp_none (void)
{
	entdir_t	none = {false, {5, 6}}, last = {true, {-30, 100}};
	float		out[2] = {7, 8};

	TEST_CHECK (!CL_DirLerp (&last, &none, 0.5f, out));
	TEST_CHECK (!CL_DirLerp (&none, &none, 0.5f, out));
	TEST_CHECK (out[PITCH] == 7 && out[YAW] == 8);
	TEST_CHECK (CL_DirLerp (&none, &last, 0.5f, out));
	TEST_CHECK (out[PITCH] == -30 && out[YAW] == 100);
}

// frac 0 is the frame before, 1 the last; the pitch is lerped as the yaw is
static void test_lerp_ends (void)
{
	entdir_t	prev = {true, {-30, 10}}, last = {true, {30, 50}};
	float		out[2];

	TEST_CHECK (CL_DirLerp (&prev, &last, 0, out));
	TEST_CHECK (Near (out[PITCH], -30, 1e-4f) && Near (out[YAW], 10, 1e-4f));
	TEST_CHECK (CL_DirLerp (&prev, &last, 1, out));
	TEST_CHECK (Near (out[PITCH], 30, 1e-4f) && Near (out[YAW], 50, 1e-4f));
	TEST_CHECK (CL_DirLerp (&prev, &last, 0.25f, out));
	TEST_CHECK (Near (out[PITCH], -15, 1e-4f) && Near (out[YAW], 20, 1e-4f));
}

// 170 to -170 goes through 180, not through 0, and stays within -180 to 180
static void test_lerp_through_180 (void)
{
	entdir_t	prev = {true, {0, 170}}, last = {true, {0, -170}};
	float		out[2];

	TEST_CHECK (CL_DirLerp (&prev, &last, 0.25f, out) && Near (out[YAW], 175, 1e-4f));
	TEST_CHECK (CL_DirLerp (&prev, &last, 0.5f, out) && Near (out[YAW], -180, 1e-4f));
	TEST_CHECK (CL_DirLerp (&prev, &last, 0.75f, out) && Near (out[YAW], -175, 1e-4f));
	TEST_CHECK (CL_DirLerp (&last, &prev, 0.75f, out) && Near (out[YAW], 175, 1e-4f));
	TEST_MSG ("yaw %g", out[YAW]);
}

// an entity with pitch and roll 0: exactly the share of the pitch and the direction's yaw, whatever the entity's yaw
static void test_flat_exact (void)
{
	static const float	yaws[] = {0, 123, -170, 179, 1000};
	float				dir[2] = {30, 77};
	vec3_t				out;
	int					i;

	for (i=0 ; i<(int)(sizeof(yaws) / sizeof(yaws[0])) ; i++)
	{
		vec3_t	angles = {0, yaws[i], 0};

		CL_DirPartAngles (angles, dir, out);
		TEST_CHECK_ (out[PITCH] == CL_DIR_PITCH_SHARE * 30 && out[YAW] == 77 && out[ROLL] == 0, "entity yaw %g", yaws[i]);
		TEST_CHECK (Near (out[PITCH], 10, 1e-5f));
	}
}

// an entity at yaw 179 looking at -179: the parts at -179, flat or nearly
static void test_yaw_through_180 (void)
{
	vec3_t	flat = {0, 179, 0}, tilted = {1e-3f, 179, 1e-3f}, out;
	float	dir[2] = {0, -179};

	CL_DirPartAngles (flat, dir, out);
	TEST_CHECK (out[YAW] == -179 && out[PITCH] == 0 && out[ROLL] == 0);
	CL_DirPartAngles (tilted, dir, out);
	TEST_CHECK (fabs (AngleOff (out[YAW], -179)) < 1e-3);
	TEST_MSG ("yaw %g", out[YAW]);
	CheckParts (tilted, dir, 1e-4);
}

// an entity pitched 20 with the direction on its yaw: the parts pitched 20 and a third of the direction's
static void test_pitched (void)
{
	vec3_t	angles = {20, 40, 0}, out;
	float	dir[2] = {30, 40};

	CL_DirPartAngles (angles, dir, out);
	TEST_CHECK (Near (out[PITCH], 20 + CL_DIR_PITCH_SHARE * 30, 1e-4f));
	TEST_CHECK (fabs (AngleOff (out[YAW], 40)) < 1e-4 && Near (out[ROLL], 0, 1e-4f));
	TEST_MSG ("out (%g %g %g)", out[PITCH], out[YAW], out[ROLL]);
	CheckParts (angles, dir, 1e-5);
}

// an entity rolled 30 or 56 with the direction behind it: the parts keep its lean in the world (the same up axis),
// face the other way, and so take the opposite roll
static void test_rolled_back (void)
{
	static const float	rolls[] = {30, 56, -30};
	int					i;

	for (i=0 ; i<(int)(sizeof(rolls) / sizeof(rolls[0])) ; i++)
	{
		vec3_t	angles = {0, 40, rolls[i]}, out;
		float	dir[2] = {0, -140};
		mat3_t	entity, parts;
		int		k;

		CL_DirPartAngles (angles, dir, out);
		ModelFrame (angles[PITCH], angles[YAW], angles[ROLL], entity);
		ModelFrame (out[PITCH], out[YAW], out[ROLL], parts);
		for (k=0 ; k<3 ; k++)
		{
			TEST_CHECK_ (fabs (parts[k][2] - entity[k][2]) < 1e-4, "roll %g: up axis [%d]", rolls[i], k);
			TEST_CHECK_ (fabs (parts[k][0] + entity[k][0]) < 1e-4, "roll %g: forward axis [%d]", rolls[i], k);
		}
		TEST_CHECK_ (Near (out[ROLL], -rolls[i], 1e-4f) && Near (out[PITCH], 0, 1e-4f), "roll %g", rolls[i]);
		TEST_MSG ("out (%g %g %g)", out[PITCH], out[YAW], out[ROLL]);
		CheckParts (angles, dir, 1e-5);
	}
}

// pitched and rolled entities with a pitched direction, near the vertical and past it: the design's frame
static void test_general (void)
{
	static const struct
	{
		vec3_t	angles;
		float	dir[2];
		double	eps;
	} cases[] =
	{
		{{20, 40, 30}, {45, -60}, 1e-5},
		{{-20, -100, 0}, {-45, 10}, 1e-5},
		{{-35, -150, -56}, {-80, 170}, 1e-5},
		{{89, 10, 0}, {30, 100}, 1e-4},
		{{-89, 10, 0}, {-30, -100}, 1e-4},
		{{89, 10, 20}, {-60, 50}, 1e-4},
		{{-89, -170, -20}, {60, 10}, 1e-4},
		{{80, 10, 0}, {30, 10}, 1e-4},		// the parts straight down
		{{-80, 10, 0}, {-30, 10}, 1e-4},	// straight up
		{{80, 10, 25}, {30, 10}, 1e-4},		// straight down, rolled
		{{90, 0, 0}, {0, 45}, 1e-4},
		{{0, 0, 180}, {0, 90}, 1e-5},
	};
	int		i;

	for (i=0 ; i<(int)(sizeof(cases) / sizeof(cases[0])) ; i++)
		CheckParts (cases[i].angles, cases[i].dir, cases[i].eps);
}

// finite angles in give finite angles out, the cases about the vertical included
static void test_finite (void)
{
	static const float	tilts[] = {-90, -89.9999f, -89, -45, -1e-5f, 0, 1e-5f, 45, 89, 89.9999f, 90, 180, -180};
	static const float	dirs[] = {-180, -90, -1, 0, 1, 90, 179.9f};
	int					p, r, d;

	for (p=0 ; p<(int)(sizeof(tilts) / sizeof(tilts[0])) ; p++)
		for (r=0 ; r<(int)(sizeof(tilts) / sizeof(tilts[0])) ; r++)
			for (d=0 ; d<(int)(sizeof(dirs) / sizeof(dirs[0])) ; d++)
			{
				vec3_t	angles = {tilts[p], 30, tilts[r]}, out;
				float	dir[2] = {dirs[d], dirs[(d + 3) % 7]};

				CL_DirPartAngles (angles, dir, out);
				if (!Finite (out))
				{
					TEST_CHECK_ (false, "(%g 30 %g) by (%g %g): finite", tilts[p], tilts[r], dir[PITCH], dir[YAW]);
					return;
				}
			}
}

// an entity pitched and rolled by 1e-3, 1e-5 and 0: the general path meets the flat answer as the tilt goes to 0. A
// tilt moves the parts' frame by no more than twice itself (pitch and roll), and float rounding by less than 1e-4
static void test_continuity (void)
{
	static const float	tilts[] = {1e-3f, -1e-3f, 1e-5f, -1e-5f, 0};
	float				dir[2] = {-42, 133};
	int					i;

	for (i=0 ; i<(int)(sizeof(tilts) / sizeof(tilts[0])) ; i++)
	{
		vec3_t	angles = {tilts[i], -60, tilts[i]}, out;
		double	eps = 2 * fabs (tilts[i]) + 1e-4;
		double	off[3];

		CL_DirPartAngles (angles, dir, out);
		off[PITCH] = AngleOff (out[PITCH], CL_DIR_PITCH_SHARE * dir[PITCH]);
		off[YAW] = AngleOff (out[YAW], dir[YAW]);
		off[ROLL] = AngleOff (out[ROLL], 0);
		TEST_CHECK_ (fabs (off[PITCH]) < eps && fabs (off[YAW]) < eps && fabs (off[ROLL]) < eps, "tilt %g", tilts[i]);
		TEST_MSG ("off the flat answer by (%g %g %g)", off[PITCH], off[YAW], off[ROLL]);
		CheckParts (angles, dir, 1e-5);
	}
}

// the axes a model is drawn along are, bit for bit, those its collision shape turns by (CMO_EntityAxes)
static void test_collision_frame (void)
{
	static const float	steps[] = { -180, -90, -45, -30.1f, 0, 10, 30, 45, 89.5f, 90, 135, 179.9f };
	const int			count = (int)(sizeof (steps) / sizeof (steps[0]));
	vec3_t				angles, drawn[3], shape[3];
	int					n, i;

	for (n = 0 ; n < count * count * count ; n++)
	{
		VectorSet (angles, steps[n % count], steps[n / count % count], steps[n / count / count]);
		CL_DirModelAxes (angles, drawn);
		CMO_EntityAxes (angles, shape);
		for (i = 0 ; i < 3 ; i++)
			if (!TEST_CHECK (drawn[i][0] == shape[i][0] && drawn[i][1] == shape[i][1] && drawn[i][2] == shape[i][2]))
				TEST_MSG ("angles %g %g %g, axis %d", angles[0], angles[1], angles[2], i);
	}
}

TEST_LIST =
{
	{ "header", test_header },
	{ "lerp_none", test_lerp_none },
	{ "lerp_ends", test_lerp_ends },
	{ "lerp_through_180", test_lerp_through_180 },
	{ "flat_exact", test_flat_exact },
	{ "yaw_through_180", test_yaw_through_180 },
	{ "pitched", test_pitched },
	{ "rolled_back", test_rolled_back },
	{ "general", test_general },
	{ "finite", test_finite },
	{ "continuity", test_continuity },
	{ "collision_frame", test_collision_frame },
	{ NULL, NULL }
};
