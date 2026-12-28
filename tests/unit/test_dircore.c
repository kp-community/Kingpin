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
// compiles with nothing but game/q_shared.h and qcommon/partlayout.h, which it includes itself.
//
// A group's pose is checked against game/kp_part_layout.h's words, worked out here in doubles from rotation matrices in
// the frame the renderer draws a model in:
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

static qboolean Finite (const vec3_t v)
{
	return isfinite (v[0]) && isfinite (v[1]) && isfinite (v[2]);
}

// a group of the given turn with open clamps, no pivot, no offset, its frame the entity's
static partgroup_t Group (unsigned turn, float yaw_factor, float pitch_factor)
{
	partgroup_t	g;

	memset (&g, 0, sizeof(g));
	g.parts = PL_PART_ALL;
	g.turn = turn;
	g.yaw_factor = yaw_factor;
	g.pitch_factor = pitch_factor;
	g.yaw_min = -180;
	g.yaw_max = 180;
	g.pitch_min = -90;
	g.pitch_max = 90;
	return g;
}

// the client's own turn of a player's own models: to the direction by CL_DIR_PITCH_SHARE of its pitch
static partgroup_t OwnTurn (void)
{
	return Group (PL_TURN_DIRECTION, 1, CL_DIR_PITCH_SHARE);
}

static void Column (mat3_t m, int j, double v[3])
{
	v[0] = m[0][j];
	v[1] = m[1][j];
	v[2] = m[2][j];
}

// m v
static void Apply (mat3_t m, const double v[3], double out[3])
{
	int		i;

	for (i=0 ; i<3 ; i++)
		out[i] = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2];
}

static double Wrap (double a)
{
	a = fmod (a, 360.0);
	if (a >= 180)
		a -= 360;
	else if (a < -180)
		a += 360;
	return a;
}

static double Clamp (double v, double min, double max)
{
	return v < min ? min : v > max ? max : v;
}

// the pose by game/kp_part_layout.h's words, in doubles: the group's frame and its shift
static void ReferencePose (const vec3_t angles, float scale, const float dir[2], const partgroup_t *g, mat3_t frame,
	double shift[3])
{
	mat3_t	entity, local;
	double	d[3], e[3], about[3], moved[3], a[3], b[3];
	double	k = 1.0 + scale, y = 0, p = 0;
	int		i;

	ModelFrame (angles[PITCH], angles[YAW], angles[ROLL], entity);
	if (g->turn == PL_TURN_DIRECTION && dir)
	{
		ModelFrame (dir[PITCH], dir[YAW], 0, local);
		Column (local, 0, d);
		for (i=0 ; i<3 ; i++)
			e[i] = entity[0][i] * d[0] + entity[1][i] * d[1] + entity[2][i] * d[2];	// d along E's axes
		p = -atan2 (e[2], sqrt (e[0] * e[0] + e[1] * e[1])) * 180 / M_PI;
		if (e[0] * e[0] + e[1] * e[1] < 1e-6)
			y = Wrap ((double)dir[YAW] - angles[YAW]);
		else
			y = atan2 (e[1], e[0]) * 180 / M_PI;
		y = Clamp (g->yaw_factor * y, g->yaw_min, g->yaw_max);
		p = Clamp (g->pitch_factor * p, g->pitch_min, g->pitch_max);
	}
	ModelFrame (p, y, 0, local);
	Multiply (entity, local, frame);
	for (i=0 ; i<3 ; i++)
	{
		about[i] = g->pivot[i] + (i == 2 ? 24.0 * scale : 0);
		moved[i] = about[i] + g->offset[i];
	}
	Apply (entity, moved, a);
	Apply (frame, about, b);
	for (i=0 ; i<3 ; i++)
		shift[i] = k * (a[i] - b[i]);
}

// the pose's angles draw the reference frame and its shift is the reference's, each within eps
static void CheckPose (const vec3_t angles, float scale, const float *dir, const partgroup_t *g, double eps)
{
	grouppose_t	pose;
	mat3_t		want, got;
	double		shift[3], worst = 0, worst_shift = 0;
	int			i, j;

	CL_DirGroupPose (angles, scale, dir, g, &pose);
	ReferencePose (angles, scale, dir, g, want, shift);
	ModelFrame (pose.angles[PITCH], pose.angles[YAW], pose.angles[ROLL], got);
	for (i=0 ; i<3 ; i++)
	{
		for (j=0 ; j<3 ; j++)
			if (fabs (want[i][j] - got[i][j]) > worst)
				worst = fabs (want[i][j] - got[i][j]);
		if (fabs (shift[i] - pose.shift[i]) > worst_shift)
			worst_shift = fabs (shift[i] - pose.shift[i]);
	}
	TEST_CHECK_ (Finite (pose.angles) && Finite (pose.shift), "(%g %g %g): finite", angles[0], angles[1], angles[2]);
	TEST_CHECK_ (worst <= eps && worst_shift <= eps, "(%g %g %g) scale %g by (%g %g): within %g", angles[0], angles[1],
		angles[2], scale, dir ? dir[0] : 0, dir ? dir[1] : 0, eps);
	TEST_MSG ("angles (%g %g %g), shift (%g %g %g), worst %g and %g", pose.angles[0], pose.angles[1], pose.angles[2],
		pose.shift[0], pose.shift[1], pose.shift[2], worst, worst_shift);
}

static qboolean SameBits (const float *a, const float *b, int n)
{
	return memcmp (a, b, n * sizeof(float)) == 0;
}

static const vec3_t	zero3 = {0, 0, 0};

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

// A player's own models as the client turned them about the entity's own up axis (by the direction's yaw less the
// entity's), then about the turned right axis (by CL_DIR_PITCH_SHARE of the direction's pitch): the angles' bits for
// each entity and direction. For a level entity (pitch and roll 0) and a direction pitched from -90 to 90 the client's
// own turn gives these bits exactly; the other rows record what the turn in the entity's frame draws otherwise
static const struct
{
	vec3_t		angles;
	float		dir[2];
	uint32_t	out[3];
} own_turn_rows[] =
{
	{{0, 0, 0}, {30, 77}, {0x41200000, 0x429a0000, 0x00000000}},
	{{0, 123, 0}, {30, 77}, {0x41200000, 0x429a0000, 0x00000000}},
	{{0, -170, 0}, {30, 77}, {0x41200000, 0x429a0000, 0x00000000}},
	{{0, 179, 0}, {30, 77}, {0x41200000, 0x429a0000, 0x00000000}},
	{{0, 1000, 0}, {30, 77}, {0x41200000, 0x429a0000, 0x00000000}},
	{{0, 179, 0}, {0, -179}, {0x00000000, 0xc3330000, 0x00000000}},
	{{0, 30, 0}, {90, -100}, {0x41f00000, 0xc2c80000, 0x00000000}},
	{{0, -30, 0}, {-90, 100}, {0xc1f00000, 0x42c80000, 0x00000000}},
	{{0, 0, 0}, {0, 0}, {0x00000000, 0x00000000, 0x00000000}},
	{{0, 90, 0}, {60, 90}, {0x41a00000, 0x42b40000, 0x00000000}},
	{{0, -60, 0}, {-42, 133}, {0xc1600000, 0x43050000, 0x00000000}},
	{{0, 45, 0}, {-89.5f, -135}, {0xc1eeaaab, 0xc3070000, 0x00000000}},
	{{0, 10, 0}, {45, -170}, {0x41700000, 0xc32a0000, 0x00000000}},
	{{0, -150, 0}, {1e-5f, 179.9f}, {0x365fb23b, 0x4333e666, 0x00000000}},
	// level, pitched beyond 90: now the same line the other way round
	{{0, 20, 0}, {120, 50}, {0x42200000, 0x42480000, 0x00000000}},
	{{0, 20, 0}, {-150, -60}, {0xc2480000, 0xc2700000, 0x00000000}},
	{{0, 0, 0}, {180, 10}, {0x42700000, 0x41200000, 0x00000000}},
	// tilted
	{{1e-3f, 179, 1e-3f}, {0, -179}, {0x3a879106, 0xc332ffff, 0x3a7cd5e9}},
	{{20, 40, 0}, {30, 40}, {0x41effffe, 0x421fffff, 0x80000000}},
	{{0, 40, 30}, {0, -140}, {0x3628129a, 0xc30bffff, 0xc1f00000}},
	{{0, 40, 56}, {0, -140}, {0x368b56ac, 0xc30bffff, 0xc25fffff}},
	{{0, 40, -30}, {0, -140}, {0xb628129a, 0xc30bffff, 0x41f00000}},
	{{20, 40, 30}, {45, -60}, {0xc188a0ef, 0xc2592efd, 0x4177c881}},
	{{-20, -100, 0}, {-45, 10}, {0xc0ef6e57, 0x415ba492, 0x41975087}},
	{{-35, -150, -56}, {-80, 170}, {0xc1403614, 0x4324dcc1, 0xc282af5e}},
	{{89, 10, 0}, {30, 100}, {0x3e31cde2, 0x42dbff3c, 0xc2b207c7}},
	{{-89, 10, 0}, {-30, -100}, {0x419bf7f4, 0xc2b5f44f, 0xc2aaae8e}},
	{{89, 10, 20}, {-60, 50}, {0x42377875, 0x42b2ec65, 0xc284d0b0}},
	{{-89, -170, -20}, {60, 10}, {0x428ddf9d, 0xc3150357, 0x4332f3ed}},
	{{80, 10, 0}, {30, 10}, {0x42b3ffff, 0x41200000, 0x00000000}},
	{{-80, 10, 0}, {-30, 10}, {0xc2b3ffff, 0x41200000, 0x00000000}},
	{{80, 10, 25}, {30, 10}, {0x42ab625f, 0xc2875e3a, 0x42cca1bd}},
	{{90, 0, 0}, {0, 45}, {0x42340000, 0x42b40000, 0xc2b40000}},
	{{0, 0, 180}, {0, 90}, {0xb6a8129a, 0xc2b40000, 0x43340000}},
	{{1e-3f, -60, 1e-3f}, {-42, 133}, {0xc16004e8, 0x4304fff3, 0xba4a7891}},
	{{-1e-3f, -60, -1e-3f}, {-42, 133}, {0xc15ffb15, 0x4305000b, 0x3a4a7806}},
	{{1e-5f, -60, 1e-5f}, {-42, 133}, {0xc160000c, 0x4304ffff, 0xb70194ac}},
	{{-1e-5f, -60, -1e-5f}, {-42, 133}, {0xc15ffff2, 0x4304ffff, 0x370194ab}},
};

// the client's own turn: the level rows with a direction pitched from -90 to 90 bit for bit, no shift; every other row
// the turn in the entity's frame
static void test_own_turn (void)
{
	partgroup_t	own = OwnTurn ();
	int			i, exact = 0;

	for (i=0 ; i<(int)(sizeof(own_turn_rows) / sizeof(own_turn_rows[0])) ; i++)
	{
		const float	*angles = own_turn_rows[i].angles, *dir = own_turn_rows[i].dir;
		grouppose_t	pose;
		float		want[3];

		if (angles[PITCH] != 0 || angles[ROLL] != 0 || fabsf (dir[PITCH]) > 90)
		{
			CheckPose (angles, 0, dir, &own, 1e-4);
			continue;
		}
		memcpy (want, own_turn_rows[i].out, sizeof(want));
		CL_DirGroupPose (angles, 0, dir, &own, &pose);
		TEST_CHECK_ (SameBits (pose.angles, want, 3), "row %d: (%g %g) the same bits", i, dir[PITCH], dir[YAW]);
		TEST_MSG ("(%.9g %.9g %.9g), want (%.9g %.9g %.9g)", pose.angles[0], pose.angles[1], pose.angles[2], want[0],
			want[1], want[2]);
		TEST_CHECK_ (SameBits (pose.shift, zero3, 3) && pose.turned, "row %d: no shift, turned", i);
		exact++;
	}
	TEST_CHECK (exact == 14);
}

// no turn (the entity's angles, or the direction's with no direction): the angles bit for bit, a shift of k E offset,
// exactly zero with no offset; turned is false
static void test_no_turn (void)
{
	static const vec3_t	tilts[] = {{0, 0, 0}, {-0.0f, 370, 0}, {20, 40, 30}, {-89.5f, -170, 179}};
	static const float	scales[] = {0, 0.5f, 2};
	float				dir[2] = {30, 60};
	int					t, s;

	for (t=0 ; t<4 ; t++)
		for (s=0 ; s<3 ; s++)
		{
			partgroup_t	entity = Group (PL_TURN_ENTITY, 1, 1), direction = Group (PL_TURN_DIRECTION, 1, 1);
			grouppose_t	pose;

			CL_DirGroupPose (tilts[t], scales[s], dir, &entity, &pose);
			TEST_CHECK (SameBits (pose.angles, tilts[t], 3) && SameBits (pose.shift, zero3, 3) && !pose.turned);
			CL_DirGroupPose (tilts[t], scales[s], NULL, &direction, &pose);
			TEST_CHECK (SameBits (pose.angles, tilts[t], 3) && SameBits (pose.shift, zero3, 3) && !pose.turned);
			VectorSet (entity.offset, 8, -3, 20);
			VectorSet (entity.pivot, 5, 6, 7);
			CL_DirGroupPose (tilts[t], scales[s], dir, &entity, &pose);
			TEST_CHECK (SameBits (pose.angles, tilts[t], 3) && !pose.turned);
			CheckPose (tilts[t], scales[s], dir, &entity, 1e-4);
		}
}

// a level entity's answer (no trigonometry) is the turn in the entity's frame: factors other than 1, a direction
// pitched beyond 90 either way, and the tilted answer meeting the level one as the tilt goes to 0
static void test_level (void)
{
	static const float	dirs[][2] = {{30, 77}, {120, 50}, {-150, -50}, {180, 10}, {-180, -10}, {91, 0}, {-90, 33}};
	static const float	tilts[] = {0, 1e-3f, -1e-3f, 1e-5f};
	partgroup_t			g = Group (PL_TURN_DIRECTION, 0.5f, 0.75f);
	int					d, t;

	for (d=0 ; d<(int)(sizeof(dirs) / sizeof(dirs[0])) ; d++)
		for (t=0 ; t<4 ; t++)
		{
			vec3_t	angles = {tilts[t], -60, tilts[t]};
			double	eps = 2 * fabs (tilts[t]) + 1e-4;

			g.yaw_factor = 0.5f;
			CheckPose (angles, 0, dirs[d], &g, eps);
			g.yaw_factor = 1;
			CheckPose (angles, 0, dirs[d], &g, eps);
		}
}

// a direction along the entity's up axis (its level length in the entity's frame below 1e-3) turns the group by the
// direction's yaw less the entity's
static void test_vertical (void)
{
	static const vec3_t	tilts[] = {{30, 20, 0}, {0, 20, 30}, {-40, -100, 60}, {0, 50, 0}};
	partgroup_t			g = Group (PL_TURN_DIRECTION, 1, 1);
	int					t;

	for (t=0 ; t<4 ; t++)
	{
		vec3_t		axes[3];
		float		dir[2] = {-90, 137};	// for the level entity: straight up, any yaw
		grouppose_t	pose;
		mat3_t		got, want, entity, local;
		int			i, j;

		CL_DirModelAxes (tilts[t], axes);
		if (tilts[t][PITCH] != 0 || tilts[t][ROLL] != 0)
		{
			dir[PITCH] = -atan2f (axes[2][2], sqrtf (axes[2][0] * axes[2][0] + axes[2][1] * axes[2][1])) * DIR_RAD2DEG;
			dir[YAW] = atan2f (axes[2][1], axes[2][0]) * DIR_RAD2DEG;
		}
		CL_DirGroupPose (tilts[t], 0, dir, &g, &pose);
		ModelFrame (tilts[t][PITCH], tilts[t][YAW], tilts[t][ROLL], entity);
		ModelFrame (-90, Wrap ((double)dir[YAW] - tilts[t][YAW]), 0, local);
		Multiply (entity, local, want);
		ModelFrame (pose.angles[PITCH], pose.angles[YAW], pose.angles[ROLL], got);
		for (i=0 ; i<3 ; i++)
			for (j=0 ; j<3 ; j++)
				TEST_CHECK_ (fabs (got[i][j] - want[i][j]) < 1e-3, "tilt %d: [%d][%d]", t, i, j);
		TEST_MSG ("direction (%g %g), angles (%g %g %g)", dir[0], dir[1], pose.angles[0], pose.angles[1], pose.angles[2]);
	}
}

// a factor of 1 with open clamps points the group's forward axis along the direction, whatever the entity's tilt
static void test_forward_on_direction (void)
{
	static const float	tilts[][2] = {{30, 0}, {89.5f, 0}, {0, 30}, {0, 89.5f}, {30, 30}, {89.5f, 89.5f}, {-30, -89.5f}};
	static const float	dirs[][2] = {{0, 0}, {45, 100}, {-60, -170}, {80, 33}, {-10, 179}};
	partgroup_t			g = Group (PL_TURN_DIRECTION, 1, 1);
	int					t, d;

	for (t=0 ; t<(int)(sizeof(tilts) / sizeof(tilts[0])) ; t++)
		for (d=0 ; d<(int)(sizeof(dirs) / sizeof(dirs[0])) ; d++)
		{
			vec3_t		angles = {tilts[t][0], 25, tilts[t][1]};
			grouppose_t	pose;
			mat3_t		got, line;
			double		f[3], w[3];
			int			i;

			CL_DirGroupPose (angles, 0, dirs[d], &g, &pose);
			ModelFrame (pose.angles[PITCH], pose.angles[YAW], pose.angles[ROLL], got);
			ModelFrame (dirs[d][PITCH], dirs[d][YAW], 0, line);
			Column (got, 0, f);
			Column (line, 0, w);
			for (i=0 ; i<3 ; i++)
				TEST_CHECK_ (fabs (f[i] - w[i]) < 1e-4, "tilt (%g %g) by (%g %g): forward [%d]", tilts[t][0], tilts[t][1],
					dirs[d][0], dirs[d][1], i);
			CheckPose (angles, 0, dirs[d], &g, 1e-4);
		}
}

// the factors scale the local turn and the clamps hold the products: a yaw clamp of 60 binds, a product past 180 or 90
// is held at the clamp, not wrapped
static void test_factors_and_clamps (void)
{
	vec3_t		angles = {0, 10, 0};
	float		dir[2] = {0, 110};
	partgroup_t	g = Group (PL_TURN_DIRECTION, 1, 1);
	grouppose_t	pose;

	g.yaw_max = 60;
	CL_DirGroupPose (angles, 0, dir, &g, &pose);
	TEST_CHECK (pose.angles[YAW] == 70 && pose.angles[PITCH] == 0 && pose.turned);
	g.yaw_max = 180;
	g.yaw_factor = 2;
	dir[YAW] = 130;		// 2 * 120 is held at 180, not wrapped to -120
	CL_DirGroupPose (angles, 0, dir, &g, &pose);
	TEST_CHECK (pose.angles[YAW] == 190);
	TEST_MSG ("yaw %g", pose.angles[YAW]);
	g.yaw_factor = -0.5f;
	CL_DirGroupPose (angles, 0, dir, &g, &pose);
	TEST_CHECK (pose.angles[YAW] == -50);
	dir[YAW] = 10;
	dir[PITCH] = 60;
	g.pitch_factor = 2;		// 120 is held at 90
	CL_DirGroupPose (angles, 0, dir, &g, &pose);
	TEST_CHECK (pose.angles[PITCH] == 90 && pose.angles[YAW] == 10);
	g.pitch_max = 45;
	CL_DirGroupPose (angles, 0, dir, &g, &pose);
	TEST_CHECK (pose.angles[PITCH] == 45);
	g.yaw_factor = 0;
	g.pitch_factor = 0;		// no turn: the entity's angles, though the group turns by the direction
	CL_DirGroupPose (angles, 0, dir, &g, &pose);
	TEST_CHECK (SameBits (pose.angles, angles, 3) && pose.turned);
}

// the pivot's drawn point, O + k E (pivot + offset + L), does not move as the group turns: at scale 0 (k 1) and 0.5
// (k 1.5, lift 12), on level and tilted entities
static void test_pivot (void)
{
	static const vec3_t	tilts[] = {{0, 30, 0}, {20, -40, 30}, {-60, 100, -10}};
	static const float	scales[] = {0, 0.5f};
	static const float	dirs[][2] = {{0, 30}, {40, 120}, {-70, -100}};
	partgroup_t			g = Group (PL_TURN_DIRECTION, 1, 0.5f);
	int					t, s, d, i;

	VectorSet (g.pivot, 4, -2, 30);
	VectorSet (g.offset, 8, 0, -4);
	for (t=0 ; t<3 ; t++)
		for (s=0 ; s<2 ; s++)
			for (d=0 ; d<3 ; d++)
			{
				grouppose_t	pose;
				mat3_t		group, entity;
				double		k = 1.0 + scales[s], about[3], moved[3], a[3], b[3];

				CL_DirGroupPose (tilts[t], scales[s], dirs[d], &g, &pose);
				ModelFrame (pose.angles[PITCH], pose.angles[YAW], pose.angles[ROLL], group);
				ModelFrame (tilts[t][PITCH], tilts[t][YAW], tilts[t][ROLL], entity);
				for (i=0 ; i<3 ; i++)
				{
					about[i] = g.pivot[i] + (i == 2 ? 24.0 * scales[s] : 0);
					moved[i] = about[i] + g.offset[i];
				}
				Apply (group, about, a);	// the renderer draws the pivot at O + shift + k G (pivot + L)
				Apply (entity, moved, b);
				for (i=0 ; i<3 ; i++)
					TEST_CHECK_ (fabs (pose.shift[i] + k * a[i] - k * b[i]) < 1e-3, "tilt %d scale %g dir %d: [%d]", t,
						scales[s], d, i);
				CheckPose (tilts[t], scales[s], dirs[d], &g, 1e-3);
			}
}

// turned only for a group turned by a direction the entity has
static void test_turned (void)
{
	vec3_t		angles = {10, 20, 30};
	float		dir[2] = {5, 60};
	partgroup_t	entity = Group (PL_TURN_ENTITY, 1, 1), direction = Group (PL_TURN_DIRECTION, 1, 1);
	grouppose_t	pose;

	CL_DirGroupPose (angles, 0, dir, &entity, &pose);
	TEST_CHECK (!pose.turned);
	CL_DirGroupPose (angles, 0, NULL, &direction, &pose);
	TEST_CHECK (!pose.turned);
	CL_DirGroupPose (angles, 0, dir, &direction, &pose);
	TEST_CHECK (pose.turned);
}

// angles, a scale or a direction that are not finite, or a result that is not, give the entity's pose
static void test_not_finite (void)
{
	static const float	bad[] = {NAN, INFINITY, -INFINITY};
	partgroup_t			g = Group (PL_TURN_DIRECTION, 1, 1);
	float				dir[2] = {10, 50};
	grouppose_t			pose;
	int					b, i;

	VectorSet (g.offset, 8, 0, -4);
	for (b=0 ; b<3 ; b++)
		for (i=0 ; i<3 ; i++)
		{
			vec3_t	angles = {10, 20, 30};

			angles[i] = bad[b];
			CL_DirGroupPose (angles, 0, dir, &g, &pose);
			TEST_CHECK_ (SameBits (pose.angles, angles, 3) && SameBits (pose.shift, zero3, 3) && !pose.turned,
				"angle %d %g", i, bad[b]);
		}
	for (b=0 ; b<3 ; b++)
	{
		vec3_t	angles = {10, 20, 30};
		float	bad_dir[2] = {bad[b], 50};

		CL_DirGroupPose (angles, bad[b], dir, &g, &pose);
		TEST_CHECK_ (SameBits (pose.angles, angles, 3) && SameBits (pose.shift, zero3, 3) && !pose.turned, "scale %g",
			bad[b]);
		CL_DirGroupPose (angles, 0, bad_dir, &g, &pose);
		TEST_CHECK_ (SameBits (pose.angles, angles, 3) && SameBits (pose.shift, zero3, 3) && !pose.turned, "dir %g",
			bad[b]);
	}
	{	// a scale so large the shift overflows
		vec3_t	angles = {10, 20, 30};

		CL_DirGroupPose (angles, 3e38f, dir, &g, &pose);
		TEST_CHECK (SameBits (pose.angles, angles, 3) && SameBits (pose.shift, zero3, 3) && !pose.turned);
	}
}

// finite angles in give finite angles out, the cases about the vertical included
static void test_finite (void)
{
	static const float	tilts[] = {-90, -89.9999f, -89, -45, -1e-5f, 0, 1e-5f, 45, 89, 89.9999f, 90, 180, -180};
	static const float	dirs[] = {-180, -90, -1, 0, 1, 90, 179.9f};
	partgroup_t			g = OwnTurn ();
	int					p, r, d;

	for (p=0 ; p<(int)(sizeof(tilts) / sizeof(tilts[0])) ; p++)
		for (r=0 ; r<(int)(sizeof(tilts) / sizeof(tilts[0])) ; r++)
			for (d=0 ; d<(int)(sizeof(dirs) / sizeof(dirs[0])) ; d++)
			{
				vec3_t		angles = {tilts[p], 30, tilts[r]};
				float		dir[2] = {dirs[d], dirs[(d + 3) % 7]};
				grouppose_t	pose;

				CL_DirGroupPose (angles, 0.5f, dir, &g, &pose);
				if (!Finite (pose.angles) || !Finite (pose.shift) || !pose.turned)
				{
					TEST_CHECK_ (false, "(%g 30 %g) by (%g %g): finite", tilts[p], tilts[r], dir[PITCH], dir[YAW]);
					return;
				}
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
	{ "own_turn", test_own_turn },
	{ "no_turn", test_no_turn },
	{ "level", test_level },
	{ "vertical", test_vertical },
	{ "forward_on_direction", test_forward_on_direction },
	{ "factors_and_clamps", test_factors_and_clamps },
	{ "pivot", test_pivot },
	{ "turned", test_turned },
	{ "not_finite", test_not_finite },
	{ "finite", test_finite },
	{ "collision_frame", test_collision_frame },
	{ NULL, NULL }
};
