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
// unit tests of the shared maths (game/q_shared.c and its header): the dot product, the box against a plane, the float
// to integer conversion. The expected values are written here by hand.
//
// Partitions (function, partition, representative input, case):
//
//   DotProduct          exact small integers            (1,2,3).(4,5,6) = 32                    dot_exact
//                       grouped (x0y0 + x1y1) + x2y2    (4096,1,4096).(4096,1,-4096) = 0        dot_order
//                       each step rounded to a float    the pair of bits below, 0x42bda3d0      dot_float_rounding
//                       signs, zero, negative zero      (-1,0,0).(1,0,0); (0,0,0).(1,2,3)       dot_signs_and_zero
//                       overflow to infinity            (3e38,3e38,0).(10,10,0)                 dot_overflow
//   BOX_ON_PLANE_SIDE   axial: in front, behind, across dist outside and inside the box         box_axial
//   and BoxOnPlaneSide  axial: a face on the plane      dist == emins[t]; dist == emaxs[t]      box_axial_touch
//   the general case of general: each signbits 0..7     box in front, behind, across, and across box_general_signbits
//   BOX_ON_PLANE_SIDE,                                  by only the corner each distance takes
//   BoxOnPlaneSide and  general: a corner on the plane  exact floats                            box_general_touch
//   BoxOnPlaneSide2     general: one rounding step away the answer of float arithmetic          box_general_rounding
//                       signbits 8 and over             outside the contract, not tested
//   Q_ftol              halves to even, negatives       0.5 1.5 2.5 -0.5 -1.5 1e9               ftol_rounds_to_even
//                       the ends of the int range       2147483520 (the last float below 2^31), ftol_range_ends
//                                                       -2147483648
//                       beyond the int range, inf, NaN  outside the contract (C leaves the result unspecified and
//                                                       the compilers differ), not tested
#include <limits.h>
#include <math.h>

#include "acutest.h"
#include "fakes.h"

int BoxOnPlaneSide2 (vec3_t emins, vec3_t emaxs, struct cplane_s *p);	// the slow version, not in the header

typedef int (*boxside_t) (vec3_t emins, vec3_t emaxs, struct cplane_s *p);

static int box_side_macro (vec3_t emins, vec3_t emaxs, struct cplane_s *p)
{
	return BOX_ON_PLANE_SIDE (emins, emaxs, p);
}

// the forms of the test: the macro (which passes a slanted plane on to BoxOnPlaneSide) and the two functions; the first
// two take an axial plane's shortcut, the slow version has none
static const struct
{
	const char	*name;
	boxside_t	side;
} box_forms[] = {
	{ "BOX_ON_PLANE_SIDE", box_side_macro },
	{ "BoxOnPlaneSide", BoxOnPlaneSide },
	{ "BoxOnPlaneSide2", BoxOnPlaneSide2 },
};

#define NUM_BOX_FORMS		((int)(sizeof(box_forms) / sizeof(box_forms[0])))
#define NUM_AXIAL_FORMS		2

static float bits_to_float (unsigned int b)
{
	float	f;

	memcpy (&f, &b, sizeof(f));
	return f;
}

static unsigned int float_to_bits (float f)
{
	unsigned int	b;

	memcpy (&b, &f, sizeof(b));
	return b;
}

// a plane at `dist` from the origin along this normal: its type and sign bits as the map loaders set them
static cplane_t make_plane (float nx, float ny, float nz, float dist)
{
	cplane_t	p;

	memset (&p, 0, sizeof(p));
	VectorSet (p.normal, nx, ny, nz);
	p.dist = dist;
	p.type = nx == 1 && !ny && !nz ? 0 : !nx && ny == 1 && !nz ? 1 : !nx && !ny && nz == 1 ? 2 : 3;
	p.signbits = (nx < 0) | (ny < 0) << 1 | (nz < 0) << 2;
	return p;
}

// the side of a box of half size 1 centred at (x, y, z)
static int side_of_box_at (boxside_t side, cplane_t *p, float x, float y, float z)
{
	vec3_t	mins = { x - 1, y - 1, z - 1 };
	vec3_t	maxs = { x + 1, y + 1, z + 1 };

	return side (mins, maxs, p);
}

static void test_dot_exact (void)
{
	vec3_t	a = { 1, 2, 3 };
	vec3_t	b = { 4, 5, 6 };

	Fake_Reset ();
	TEST_CHECK (DotProduct (a, b) == 32);
	TEST_CHECK (DotProduct (b, a) == 32);
}

// the products are 2^24, 1 and -2^24, all exact: 2^24 + 1 rounds to 2^24, so the first two summed first give 0; any
// other grouping, or exact arithmetic, gives 1
static void test_dot_order (void)
{
	vec3_t	a = { 4096, 1, 4096 };
	vec3_t	b = { 4096, 1, -4096 };

	Fake_Reset ();
	TEST_CHECK (DotProduct (a, b) == 0);
}

// 0x42bda3d0 when each product and sum is rounded to a float; 0x42bda3cf when they are kept wider and rounded once
static void test_dot_float_rounding (void)
{
	vec3_t	a = { bits_to_float (0x3e7bb3e2), bits_to_float (0x3ef79702), bits_to_float (0x3f17239c) };
	vec3_t	b = { bits_to_float (0x42b0fae9), bits_to_float (0x423feb3a), bits_to_float (0x42a8ee14) };

	Fake_Reset ();
	TEST_CHECK (float_to_bits (DotProduct (a, b)) == 0x42bda3d0);
}

static void test_dot_signs_and_zero (void)
{
	vec3_t	minus_x = { -1, 0, 0 };
	vec3_t	plus_x = { 1, 0, 0 };
	vec3_t	zero = { 0, 0, 0 };
	vec3_t	counting = { 1, 2, 3 };
	float	d;

	Fake_Reset ();
	TEST_CHECK (DotProduct (minus_x, plus_x) == -1);
	d = DotProduct (zero, counting);
	TEST_CHECK (d == 0 && !signbit (d));
}

static void test_dot_overflow (void)
{
	volatile float	scale = 10;		// not a constant, so the compiler does not report the overflow
	vec3_t			big = { 3e38f, 3e38f, 0 };
	vec3_t			ten = { scale, scale, 0 };
	float			d;

	Fake_Reset ();
	d = DotProduct (big, ten);
	TEST_CHECK (isinf (d) && d > 0);
}

// the side of the box (-10, -20, -30) to (10, 20, 30), whose half size on axis t is 10 (t + 1), against the plane of
// that axis at `dist`
static int axial_side (boxside_t side, int t, float dist)
{
	vec3_t		mins = { -10, -20, -30 };
	vec3_t		maxs = { 10, 20, 30 };
	cplane_t	p = make_plane (t == 0, t == 1, t == 2, dist);

	TEST_CHECK (p.type == t);
	return side (mins, maxs, &p);
}

static void test_box_axial (void)
{
	int		f, t;

	Fake_Reset ();
	for (f = 0; f < NUM_AXIAL_FORMS; f++)
	{
		for (t = 0; t < 3; t++)
		{
			float	half = 10.0f * (t + 1);

			TEST_CHECK_ (axial_side (box_forms[f].side, t, -half - 5) == 1, "%s %d: in front", box_forms[f].name, t);
			TEST_CHECK_ (axial_side (box_forms[f].side, t, half + 5) == 2, "%s %d: behind", box_forms[f].name, t);
			TEST_CHECK_ (axial_side (box_forms[f].side, t, 0) == 3, "%s %d: across", box_forms[f].name, t);
		}
	}
}

// a face on the plane: the min face counts as in front (dist <= emins), the max face as behind (dist >= emaxs)
static void test_box_axial_touch (void)
{
	int		f, t;

	Fake_Reset ();
	for (f = 0; f < NUM_AXIAL_FORMS; f++)
	{
		for (t = 0; t < 3; t++)
		{
			float	half = 10.0f * (t + 1);

			TEST_CHECK_ (axial_side (box_forms[f].side, t, -half) == 1, "%s %d: min face", box_forms[f].name, t);
			TEST_CHECK_ (axial_side (box_forms[f].side, t, half) == 2, "%s %d: max face", box_forms[f].name, t);
		}
	}
}

// one sign pattern of the slanted normal n = (+-1, +-2, +-3) through the origin, with boxes of half size 1: at 10 n in
// front, at -10 n behind, at the origin across. At x = -5 or 5 (signed as n's x) n.c is -5 or 5, and only the box's
// corner furthest along n (or against it) reaches past the plane, by 1: any other corner is at least 1 short, so a
// wrong corner for that distance gives one side instead of both
static void check_general_sides (const char *name, boxside_t side, int bits)
{
	float		sx = bits & 1 ? -1 : 1, sy = bits & 2 ? -1 : 1, sz = bits & 4 ? -1 : 1;
	cplane_t	p = make_plane (sx, sy * 2, sz * 3, 0);

	TEST_CHECK (p.type == 3 && p.signbits == bits);
	TEST_CHECK_ (side_of_box_at (side, &p, sx * 10, sy * 20, sz * 30) == 1, "%s %d: in front", name, bits);
	TEST_CHECK_ (side_of_box_at (side, &p, sx * -10, sy * -20, sz * -30) == 2, "%s %d: behind", name, bits);
	TEST_CHECK_ (side_of_box_at (side, &p, 0, 0, 0) == 3, "%s %d: across", name, bits);
	TEST_CHECK_ (side_of_box_at (side, &p, sx * -5, 0, 0) == 3, "%s %d: across by its front corner", name, bits);
	TEST_CHECK_ (side_of_box_at (side, &p, sx * 5, 0, 0) == 3, "%s %d: across by its back corner", name, bits);
}

static void test_box_general_signbits (void)
{
	int		f, bits;

	Fake_Reset ();
	for (f = 0; f < NUM_BOX_FORMS; f++)
	{
		for (bits = 0; bits < 8; bits++)
			check_general_sides (box_forms[f].name, box_forms[f].side, bits);
	}
}

// a corner on the plane counts as in front (dist1 >= dist) and not as behind (dist2 < dist); every value is exact
static void test_box_general_touch (void)
{
	cplane_t	p = make_plane (1, 1, 1, 0);
	vec3_t		below_mins = { -2, -2, -2 }, below_maxs = { 0, 0, 0 };
	vec3_t		above_mins = { 0, 0, 0 }, above_maxs = { 1, 1, 1 };
	int			f;

	Fake_Reset ();
	for (f = 0; f < NUM_BOX_FORMS; f++)
	{
		// its far corner touches: in front as well
		TEST_CHECK_ (box_forms[f].side (below_mins, below_maxs, &p) == 3, "%s, far corner", box_forms[f].name);
		// its near corner touches: not behind
		TEST_CHECK_ (box_forms[f].side (above_mins, above_maxs, &p) == 1, "%s, near corner", box_forms[f].name);
	}
}

// the corner's distance is 6.111394751 in exact arithmetic and 0x40c39088 when each product and sum is rounded to a
// float; the plane is the next float up, so float arithmetic puts the box behind it and exact arithmetic across it
static void test_box_general_rounding (void)
{
	cplane_t	p = make_plane (bits_to_float (0xbe8bd88b), bits_to_float (0x3ed16079), bits_to_float (0xbee06852),
							bits_to_float (0x40c39089));
	vec3_t		mins = { bits_to_float (0xc0373aa9), 0, bits_to_float (0x4218b4d4) };
	vec3_t		maxs;
	int			f;

	Fake_Reset ();
	TEST_CHECK (p.signbits == 5);
	mins[1] = bits_to_float (0x4257cc48) - 2;
	VectorSet (maxs, mins[0] + 2, bits_to_float (0x4257cc48), mins[2] + 2);
	for (f = 0; f < NUM_BOX_FORMS; f++)
		TEST_CHECK_ (box_forms[f].side (mins, maxs, &p) == 2, "%s", box_forms[f].name);
}

static void test_ftol_rounds_to_even (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_ftol (0.5f) == 0);
	TEST_CHECK (Q_ftol (1.5f) == 2);
	TEST_CHECK (Q_ftol (2.5f) == 2);
	TEST_CHECK (Q_ftol (-0.5f) == 0);
	TEST_CHECK (Q_ftol (-1.5f) == -2);
	TEST_CHECK (Q_ftol (1e9f) == 1000000000);
}

static void test_ftol_range_ends (void)
{
	Fake_Reset ();
	TEST_CHECK (Q_ftol (2147483520.0f) == 2147483520);
	TEST_CHECK (Q_ftol (-2147483648.0f) == INT_MIN);
}

TEST_LIST = {
	{ "dot_exact", test_dot_exact },
	{ "dot_order", test_dot_order },
	{ "dot_float_rounding", test_dot_float_rounding },
	{ "dot_signs_and_zero", test_dot_signs_and_zero },
	{ "dot_overflow", test_dot_overflow },
	{ "box_axial", test_box_axial },
	{ "box_axial_touch", test_box_axial_touch },
	{ "box_general_signbits", test_box_general_signbits },
	{ "box_general_touch", test_box_general_touch },
	{ "box_general_rounding", test_box_general_rounding },
	{ "ftol_rounds_to_even", test_ftol_rounds_to_even },
	{ "ftol_range_ends", test_ftol_range_ends },
	{ NULL, NULL }
};
