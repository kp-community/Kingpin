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
// unit tests of the shared maths (game/q_shared.c and its header): the dot product, the box against a plane, the float to
// integer conversion. The expected values are written here by hand.
//
// Partitions (function, partition, representative input, case):
//
//   DotProduct          exact small integers            (1,2,3).(4,5,6) = 32                    dot_exact
//                       sum order (x0y0 + x1y1) + x2y2  the pair of bits below, 0x42bda3d0       dot_order
//                       signs, zero, negative zero      (-1,0,0).(1,0,0); (0,0,0).(1,2,3)       dot_signs_and_zero
//                       overflow to infinity            (3e38,3e38,0).(10,10,0)                 dot_overflow
//   BOX_ON_PLANE_SIDE   axial: in front, behind, across dist outside and inside the box         box_axial
//                       axial: a face on the plane      dist == emins[t]; dist == emaxs[t]      box_axial_touch
//   BoxOnPlaneSide      axial planes called directly    the same, and the max face on the plane box_axial_direct
//                       general: each signbits 0..7     box in front, behind, across           box_general_signbits
//                       general: a corner on the plane  exact floats                            box_general_touch
//                       general: one rounding step away the answer of float arithmetic          box_general_rounding
//                       signbits 8 and over             outside the contract, not tested
//   BoxOnPlaneSide2     each side, across               as BoxOnPlaneSide                       box_slow_version
//   Q_ftol              halves to even, negatives       0.5 1.5 2.5 -0.5 -1.5 1e9               ftol_rounds_to_even
#include <math.h>

#include "acutest.h"
#include "fakes.h"

int BoxOnPlaneSide2 (vec3_t emins, vec3_t emaxs, struct cplane_s *p);	// the slow version, not in the header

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

static void test_dot_exact (void)
{
	vec3_t	a = { 1, 2, 3 };
	vec3_t	b = { 4, 5, 6 };

	Fake_Reset ();
	TEST_CHECK (DotProduct (a, b) == 32);
	TEST_CHECK (DotProduct (b, a) == 32);
}

static void test_dot_order (void)
{
	vec3_t	a = { bits_to_float (0x3e7bb3e2), bits_to_float (0x3ef79702), bits_to_float (0x3f17239c) };
	vec3_t	b = { bits_to_float (0x42b0fae9), bits_to_float (0x423feb3a), bits_to_float (0x42a8ee14) };

	Fake_Reset ();
#if !KP_MSVC_X86	// the x87 routine at the default precision gives 0x42bda3cf
	TEST_CHECK (float_to_bits (DotProduct (a, b)) == 0x42bda3d0);
#endif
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
	vec3_t	big = { 3e38f, 3e38f, 0 };
	vec3_t	ten = { 10, 10, 0 };

	Fake_Reset ();
	TEST_CHECK (isinf (DotProduct (big, ten)) && DotProduct (big, ten) > 0);
}

static void test_box_axial (void)
{
	vec3_t		mins = { -10, -20, -30 };
	vec3_t		maxs = { 10, 20, 30 };
	int			t;

	Fake_Reset ();
	for (t = 0; t < 3; t++)
	{
		cplane_t	in_front = make_plane (t == 0, t == 1, t == 2, mins[t] - 5);
		cplane_t	behind = make_plane (t == 0, t == 1, t == 2, maxs[t] + 5);
		cplane_t	across = make_plane (t == 0, t == 1, t == 2, 0);

		TEST_CHECK (in_front.type == t);
		TEST_CHECK (BOX_ON_PLANE_SIDE (mins, maxs, &in_front) == 1);
		TEST_CHECK (BOX_ON_PLANE_SIDE (mins, maxs, &behind) == 2);
		TEST_CHECK (BOX_ON_PLANE_SIDE (mins, maxs, &across) == 3);
	}
}

static void test_box_axial_touch (void)
{
	vec3_t		mins = { -10, -20, -30 };
	vec3_t		maxs = { 10, 20, 30 };
	int			t;

	Fake_Reset ();
	for (t = 0; t < 3; t++)
	{
		cplane_t	min_face = make_plane (t == 0, t == 1, t == 2, mins[t]);
		cplane_t	max_face = make_plane (t == 0, t == 1, t == 2, maxs[t]);

		TEST_CHECK (BOX_ON_PLANE_SIDE (mins, maxs, &min_face) == 1);
		TEST_CHECK (BOX_ON_PLANE_SIDE (mins, maxs, &max_face) == 2);
	}
}

static void test_box_axial_direct (void)
{
	vec3_t		mins = { -10, -20, -30 };
	vec3_t		maxs = { 10, 20, 30 };
	int			t;

	Fake_Reset ();
	for (t = 0; t < 3; t++)
	{
		cplane_t	in_front = make_plane (t == 0, t == 1, t == 2, mins[t] - 5);
		cplane_t	behind = make_plane (t == 0, t == 1, t == 2, maxs[t] + 5);
		cplane_t	across = make_plane (t == 0, t == 1, t == 2, 0);
		cplane_t	min_face = make_plane (t == 0, t == 1, t == 2, mins[t]);

		TEST_CHECK (BoxOnPlaneSide (mins, maxs, &in_front) == 1);
		TEST_CHECK (BoxOnPlaneSide (mins, maxs, &behind) == 2);
		TEST_CHECK (BoxOnPlaneSide (mins, maxs, &across) == 3);
		TEST_CHECK (BoxOnPlaneSide (mins, maxs, &min_face) == 1);
#if !KP_MSVC_X86	// the x87 routine has no axial shortcut and answers 3 for a max face on the plane
		{
			cplane_t	max_face = make_plane (t == 0, t == 1, t == 2, maxs[t]);

			TEST_CHECK (BoxOnPlaneSide (mins, maxs, &max_face) == 2);
		}
#endif
	}
}

// the eight sign patterns of a slanted normal; a box of half size 1 at the normal's own direction is in front, at the
// opposite behind, at the origin across
static void test_box_general_signbits (void)
{
	int		bits;

	Fake_Reset ();
	for (bits = 0; bits < 8; bits++)
	{
		float		sx = bits & 1 ? -1 : 1, sy = bits & 2 ? -1 : 1, sz = bits & 4 ? -1 : 1;
		cplane_t	p = make_plane (sx * 1, sy * 2, sz * 3, 0);
		vec3_t		mins, maxs;
		int			i;

		TEST_CHECK (p.type == 3 && p.signbits == bits);
		for (i = 0; i < 3; i++)
		{
			mins[i] = p.normal[i] * 10 - 1;
			maxs[i] = p.normal[i] * 10 + 1;
		}
		TEST_CHECK (BOX_ON_PLANE_SIDE (mins, maxs, &p) == 1);
		TEST_CHECK (BoxOnPlaneSide (mins, maxs, &p) == 1);
		for (i = 0; i < 3; i++)
		{
			mins[i] = -p.normal[i] * 10 - 1;
			maxs[i] = -p.normal[i] * 10 + 1;
		}
		TEST_CHECK (BoxOnPlaneSide (mins, maxs, &p) == 2);
		VectorSet (mins, -1, -1, -1);
		VectorSet (maxs, 1, 1, 1);
		TEST_CHECK (BoxOnPlaneSide (mins, maxs, &p) == 3);
	}
}

// a corner on the plane counts as in front (dist1 >= dist) and not as behind (dist2 < dist); every value is exact
static void test_box_general_touch (void)
{
	cplane_t	p = make_plane (1, 1, 1, 0);
	vec3_t		below_mins = { -2, -2, -2 }, below_maxs = { 0, 0, 0 };
	vec3_t		above_mins = { 0, 0, 0 }, above_maxs = { 1, 1, 1 };

	Fake_Reset ();
	TEST_CHECK (BoxOnPlaneSide (below_mins, below_maxs, &p) == 3);		// its far corner touches: in front as well
	TEST_CHECK (BoxOnPlaneSide (above_mins, above_maxs, &p) == 1);		// its near corner touches: not behind
}

// the corner's distance is 6.111394751 in exact arithmetic and 0x40c39088 when each product and sum is rounded to a float;
// the plane is the next float up, so float arithmetic puts the box behind it and exact arithmetic across it
static void test_box_general_rounding (void)
{
	cplane_t	p = make_plane (bits_to_float (0xbe8bd88b), bits_to_float (0x3ed16079), bits_to_float (0xbee06852),
							bits_to_float (0x40c39089));
	vec3_t		mins = { bits_to_float (0xc0373aa9), 0, bits_to_float (0x4218b4d4) };
	vec3_t		maxs;

	Fake_Reset ();
	TEST_CHECK (p.signbits == 5);
	mins[1] = bits_to_float (0x4257cc48) - 2;
	VectorSet (maxs, mins[0] + 2, bits_to_float (0x4257cc48), mins[2] + 2);
#if !KP_MSVC_X86	// the x87 routine rounds once at the end of the sum and answers 3
	TEST_CHECK (BoxOnPlaneSide (mins, maxs, &p) == 2);
#endif
}

static void test_box_slow_version (void)
{
	int		bits;

	Fake_Reset ();
	for (bits = 0; bits < 8; bits++)
	{
		float		sx = bits & 1 ? -1 : 1, sy = bits & 2 ? -1 : 1, sz = bits & 4 ? -1 : 1;
		cplane_t	p = make_plane (sx * 1, sy * 2, sz * 3, 0);
		vec3_t		mins, maxs;
		int			i;

		for (i = 0; i < 3; i++)
		{
			mins[i] = p.normal[i] * 10 - 1;
			maxs[i] = p.normal[i] * 10 + 1;
		}
		TEST_CHECK (BoxOnPlaneSide2 (mins, maxs, &p) == 1);
		for (i = 0; i < 3; i++)
		{
			mins[i] = -p.normal[i] * 10 - 1;
			maxs[i] = -p.normal[i] * 10 + 1;
		}
		TEST_CHECK (BoxOnPlaneSide2 (mins, maxs, &p) == 2);
		VectorSet (mins, -1, -1, -1);
		VectorSet (maxs, 1, 1, 1);
		TEST_CHECK (BoxOnPlaneSide2 (mins, maxs, &p) == 3);
	}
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

TEST_LIST = {
	{ "dot_exact", test_dot_exact },
	{ "dot_order", test_dot_order },
	{ "dot_signs_and_zero", test_dot_signs_and_zero },
	{ "dot_overflow", test_dot_overflow },
	{ "box_axial", test_box_axial },
	{ "box_axial_touch", test_box_axial_touch },
	{ "box_axial_direct", test_box_axial_direct },
	{ "box_general_signbits", test_box_general_signbits },
	{ "box_general_touch", test_box_general_touch },
	{ "box_general_rounding", test_box_general_rounding },
	{ "box_slow_version", test_box_slow_version },
	{ "ftol_rounds_to_even", test_ftol_rounds_to_even },
	{ NULL, NULL }
};
