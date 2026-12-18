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
// unit tests of the shared maths (q_shared.c and its header): the dot product, the box against a plane, the float to
// integer conversion. The program is built once with each copy (tests/unit/CMakeLists.txt): the engine's (game/) and
// the renderer's (ref_gl/), each with its own q_shared.h, which holds the macro and the dot product. Every input
// reaches the code through a volatile object, so no case is worked out at build time. The expected values are written
// here by hand, except the sweep's digest.
//
// Partitions (function, partition, representative input, case):
//
//   environment         float arithmetic in float      FLT_EVAL_METHOD 0; rounding to nearest     float_environment
//   DotProduct          exact small integers           (1,2,3).(4,5,6) = 32; (3,4,12) with itself dot_exact
//                       grouped (x0y0 + x1y1) + x2y2   (4096,1,4096).(4096,1,-4096) = 0;          dot_order
//                                                      (1e30,1,-1e30).(1,1,1) = 0
//                       each step rounded to a float   the pair of bits below, 0x42bda3d0         dot_float_rounding
//                       no fused multiply-add          (e,-(1+2^-11),0).(e,1,0) = 0, e = 1+2^-12, dot_contraction
//                                                      and the products swapped
//                       map range                      45 degrees against (4095.875, -4095.75, 0) dot_map_range
//                       signs, zero, negative zero     (-1,0,0).(1,0,0); (0,0,0).(1,2,3) = +0;    dot_signs_and_zero
//                                                      (0,0,0).(-1,-2,-3) = -0
//                       overflow to infinity           (3e38,3e38,0).(10,10,0); in the middle     dot_overflow
//                                                      step only; to -inf
//                       NaN                            a NaN in; inf * 0; inf - inf               dot_nan
//                       underflow                      (1e-20)^2 is a denormal; (1e-30)^2 is +0   dot_underflow
//
//   The box against a plane, in three forms: BOX_ON_PLANE_SIDE, BoxOnPlaneSide and BoxOnPlaneSide2. The first two take
//   a shortcut for a plane of type 0, 1 or 2 (axial), which reads only the type; BoxOnPlaneSide2 has none and puts a
//   face on an axial plane on both sides, so it is left out of the axial cases.
//
//   axial               in front, behind, across       dist outside and inside the box            box_axial
//                       a face on the plane            dist == emins[t]; dist == emaxs[t]         box_axial_touch
//                       an off-centre box              (1,2,3) to (5,7,11) and its mirror: dist   box_axial_off_centre
//                                                      below, on, between, on and above the faces
//                       a normal other than +axis      type 0 with (-1,0,0) or (0.6,0.8,0): the   box_axial_type_only
//                                                      shortcut's answer
//   general             each signbits 0..7, type 3..5, box in front, behind, across, and across   box_general_signbits
//                       dist -7, 0 and 7               by only the corner each distance takes
//                       an axial normal                (1,0,0), (-1,0,0), type 3: a face on the   box_axial_normal
//                                                      plane is on both sides, in every form
//                       a corner on the plane          exact floats                               box_general_touch
//                       an edge or a face on the plane (1,1,0) at 0; (0,0,1), type 5, at 4        box_general_edge_face
//                       one rounding step away         the answer of float arithmetic             box_general_rounding
//                       map range                      45 degrees, a corner at 4095.875: dist on  box_map_range
//                                                      it, one float above, one float below
//                       a zero-size box                a point on an axial and a slanted plane,   box_point
//                                                      and one unit either side
//                       odd normals                    zero; 1e-40 on each axis; (-0,0,1)         box_odd_normals
//                       a plane at infinity            dist +inf: behind; -inf: in front          box_infinite_dist
//   neither side (0)    an inverted box, NaN           ClearBounds' empty box; (1,1,1) to         box_neither_side
//                                                      (-1,-1,-1); a NaN normal or dist (the
//                                                      shortcut gives 1 and 3 for these)
//   any plane bytes     type and signbits 0..255       a result in 0..3, nothing read outside the box_every_byte
//                                                      box (the sanitizer builds report it)
//   sweep               fixed-seed planes and boxes of the forms agree; never 0 for a box with    sweep_box
//                       the map's range, and any bits  mins <= maxs; the answer of arithmetic in
//                                                      double where the corner is clear of the
//                                                      plane by more than float arithmetic can be
//                                                      off; a bigger box or a further plane loses
//                                                      no side; one digest on every compiler
//
//   Q_ftol              halves to even, negatives      0.5 1.5 2.5 -0.5 -1.5 -2.5 1e9             ftol_rounds_to_even
//                       next to a half, zero           0.49999997 0.50000006 -0.4 -0.6; -0; the   ftol_near_halves
//                                                      smallest float
//                       no fraction bits left          8388607.5 8388608.5 16777216               ftol_no_fraction
//                       a double argument              narrowed to a float first: 0.5000000001,   ftol_double_argument
//                                                      1.4999999999
//                       masked to a table index        -1.4 & 255; -256.5 & 255 (gl_warp.c)       ftol_masked
//                       the current rounding mode      toward zero, upward, downward              ftol_rounding_modes
//                       the ends of the int range      2147483520 (the last float below 2^31),    ftol_range_ends
//                                                      -2147483520, -2147483648
//                       every exponent below 2^31      a strided walk against an integer          sweep_ftol
//                                                      reference, and Q_ftol (-x) == -Q_ftol (x)
//   The result is a long, 8 bytes on Linux: the int range is the boundary of the contract, not of the type.
//
// Outside the contract, not tested for a value (box_every_byte and the sweep check only that the result is 0 to 3):
// - signbits 8 and over, and signbits that do not match the normal's signs (the box hull's planes, which never reach
//   the box test);
// - what a plane of type 0, 1 or 2 with a normal other than that +axis means: the shortcut reads only the type, and
//   BoxOnPlaneSide2, which reads the normal, can give another answer;
// - infinite box coordinates, and products that overflow: the forms can disagree;
// - Q_ftol beyond the int range, of infinity or of NaN: the result differs between platforms, so a caller keeps its
//   argument in range;
// - a rounding mode other than to nearest, or denormals flushed to zero, for the dot product and the box: the engine
//   never sets them (Q_ftol follows the mode: ftol_rounding_modes).
#include <fenv.h>
#include <float.h>
#include <limits.h>
#include <math.h>

#include "acutest.h"
#include "q_shared.h"		// the copy the program is built with: game/ or ref_gl/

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

// sets of forms, a bit per entry of box_forms
#define SHORTCUT_FORMS		3		// the macro and BoxOnPlaneSide
#define SLOW_FORM			4		// BoxOnPlaneSide2
#define ALL_FORMS			7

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

// the next float above f (finite)
static float float_up (float f)
{
	if (f == 0)
		return bits_to_float (1);
	return bits_to_float (float_to_bits (f) + (f > 0 ? 1 : -1));
}

static float float_down (float f)
{
	return -float_up (-f);
}

// f through a volatile object: the compiler cannot work the case out at build time, so the code under test runs
static float opaque (float f)
{
	volatile float	v = f;

	return v;
}

static void vec_in (vec3_t v, float x, float y, float z)
{
	VectorSet (v, opaque (x), opaque (y), opaque (z));
}

// a plane at `dist` from the origin along this normal, with the sign bits the map loaders compute from the normal and
// type 0, 1 or 2 for a normal along +x, +y or +z, else 3 (the loaders copy the type from the map file as it is)
static cplane_t make_plane (float nx, float ny, float nz, float dist)
{
	cplane_t	p;

	memset (&p, 0, sizeof(p));
	vec_in (p.normal, nx, ny, nz);
	p.dist = opaque (dist);
	p.type = nx == 1 && !ny && !nz ? 0 : !nx && ny == 1 && !nz ? 1 : !nx && !ny && nz == 1 ? 2 : 3;
	p.signbits = (nx < 0) | (ny < 0) << 1 | (nz < 0) << 2;
	return p;
}

// the side of a box of half size 1 centred at (x, y, z)
static int side_of_box_at (boxside_t side, cplane_t *p, float x, float y, float z)
{
	vec3_t	mins, maxs;

	vec_in (mins, x - 1, y - 1, z - 1);
	vec_in (maxs, x + 1, y + 1, z + 1);
	return side (mins, maxs, p);
}

// each form in the set `forms` puts the box on side `want` of the plane
static void check_forms (int forms, vec3_t mins, vec3_t maxs, cplane_t *p, int want)
{
	int		f, got;

	for (f = 0; f < NUM_BOX_FORMS; f++)
	{
		if (!(forms & 1 << f))
			continue;
		got = box_forms[f].side (mins, maxs, p);
		TEST_CHECK_ (got == want, "%s gives %d, want %d", box_forms[f].name, got, want);
	}
}

static void test_float_environment (void)
{
	TEST_CHECK (FLT_EVAL_METHOD == 0);
	TEST_CHECK (fegetround () == FE_TONEAREST);
}

static void test_dot_exact (void)
{
	vec3_t	a, b, c;

	vec_in (a, 1, 2, 3);
	vec_in (b, 4, 5, 6);
	vec_in (c, 3, 4, 12);
	TEST_CHECK (DotProduct (a, b) == 32);
	TEST_CHECK (DotProduct (b, a) == 32);
	TEST_CHECK (DotProduct (c, c) == 169);
}

// the products are 2^24, 1 and -2^24, all exact: 2^24 + 1 rounds to 2^24, so the first two summed first give 0; any
// other grouping, or exact arithmetic, gives 1. At 1e30 the same: 1e30 + 1 is 1e30, and the first and the last summed
// first would give 1
static void test_dot_order (void)
{
	vec3_t	a, b, big, ones;

	vec_in (a, 4096, 1, 4096);
	vec_in (b, 4096, 1, -4096);
	vec_in (big, 1e30f, 1, -1e30f);
	vec_in (ones, 1, 1, 1);
	TEST_CHECK (DotProduct (a, b) == 0);
	TEST_CHECK (DotProduct (big, ones) == 0);
}

// 0x42bda3d0 when each product and sum is rounded to a float; 0x42bda3cf when they are kept wider and rounded once
static void test_dot_float_rounding (void)
{
	vec3_t	a, b;

	vec_in (a, bits_to_float (0x3e7bb3e2), bits_to_float (0x3ef79702), bits_to_float (0x3f17239c));
	vec_in (b, bits_to_float (0x42b0fae9), bits_to_float (0x423feb3a), bits_to_float (0x42a8ee14));
	TEST_CHECK (float_to_bits (DotProduct (a, b)) == 0x42bda3d0);
}

// e = 1 + 2^-12: e * e = 1 + 2^-11 + 2^-24 is a tie, which rounds to the even 1 + 2^-11, so the rounded product cancels
// the other one exactly; a multiply fused with the add that follows it, or wider arithmetic, keeps the 2^-24. Both
// orders, so either product fused is seen
static void test_dot_contraction (void)
{
	float	e = 1 + 1.0f / 4096, f = 1 + 1.0f / 2048;
	vec3_t	a, b;

	vec_in (a, e, -f, 0);
	vec_in (b, e, 1, 0);
	TEST_CHECK (DotProduct (a, b) == 0);
	vec_in (a, -f, e, 0);
	vec_in (b, 1, e, 0);
	TEST_CHECK (DotProduct (a, b) == 0);
}

// a 45 degree normal against map coordinates: the same product twice cancels to 0. One eighth apart, each product is
// rounded to a float (in steps of 2^-12 there) before the difference, which is 0x3db50000; exact or wider arithmetic
// gives n * 0.125, 0x3db504f3
static void test_dot_map_range (void)
{
	vec3_t	n, same, apart;

	vec_in (n, 0.70710678f, 0.70710678f, 0);
	vec_in (same, 4095.875f, -4095.875f, 0);
	vec_in (apart, 4095.875f, -4095.75f, 0);
	TEST_CHECK (DotProduct (n, same) == 0);
	TEST_CHECK (float_to_bits (DotProduct (n, apart)) == 0x3db50000);
}

static void test_dot_signs_and_zero (void)
{
	vec3_t	minus_x, plus_x, zero, counting, minus_counting;
	float	d;

	vec_in (minus_x, -1, 0, 0);
	vec_in (plus_x, 1, 0, 0);
	vec_in (zero, 0, 0, 0);
	vec_in (counting, 1, 2, 3);
	vec_in (minus_counting, -1, -2, -3);
	TEST_CHECK (DotProduct (minus_x, plus_x) == -1);
	d = DotProduct (zero, counting);
	TEST_CHECK (d == 0 && !signbit (d));
	d = DotProduct (zero, minus_counting);		// -0 + -0 + -0
	TEST_CHECK (d == 0 && signbit (d));
}

// 3e38 * 10 overflows; (2e38 + 2e38) - 2e38 overflows in the first sum only, where exact arithmetic gives 2e38
static void test_dot_overflow (void)
{
	vec3_t	big, ten, middle, ones, minus_big;
	float	d;

	vec_in (big, 3e38f, 3e38f, 0);
	vec_in (ten, 10, 10, 0);
	vec_in (middle, 2e38f, 2e38f, -2e38f);
	vec_in (ones, 1, 1, 1);
	vec_in (minus_big, -3e38f, -3e38f, 0);
	d = DotProduct (big, ten);
	TEST_CHECK (isinf (d) && d > 0);
	d = DotProduct (middle, ones);
	TEST_CHECK (isinf (d) && d > 0);
	d = DotProduct (minus_big, ten);
	TEST_CHECK (isinf (d) && d < 0);
}

static void test_dot_nan (void)
{
	vec3_t	nan_x, inf_x, plus_x, plus_y, mixed, ten;

	vec_in (nan_x, NAN, 0, 0);
	vec_in (inf_x, INFINITY, 0, 0);
	vec_in (plus_x, 1, 0, 0);
	vec_in (plus_y, 0, 1, 0);
	vec_in (mixed, 3e38f, -3e38f, 0);
	vec_in (ten, 10, 10, 0);
	TEST_CHECK (isnan (DotProduct (nan_x, plus_x)));
	TEST_CHECK (isnan (DotProduct (inf_x, plus_y)));		// inf * 0
	TEST_CHECK (isnan (DotProduct (mixed, ten)));			// inf - inf
}

// 1e-40 is below the smallest normal float (1.2e-38): it is kept as a denormal, 0x000116c2; 1e-60 rounds to +0
static void test_dot_underflow (void)
{
	vec3_t	a, b;
	float	d;

	vec_in (a, 1e-20f, 0, 0);
	vec_in (b, 1e-30f, 0, 0);
	TEST_CHECK (float_to_bits (DotProduct (a, a)) == 0x000116c2);
	d = DotProduct (b, b);
	TEST_CHECK (d == 0 && !signbit (d));
}

// the side of the box (-10, -20, -30) to (10, 20, 30), whose half size on axis t is 10 (t + 1), against the plane of
// that axis at `dist`
static int axial_side (boxside_t side, int t, float dist)
{
	vec3_t		mins, maxs;
	cplane_t	p = make_plane (t == 0, t == 1, t == 2, dist);

	vec_in (mins, -10, -20, -30);
	vec_in (maxs, 10, 20, 30);
	TEST_CHECK (p.type == t);
	return side (mins, maxs, &p);
}

static void test_box_axial (void)
{
	int		f, t;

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

// the box (1, 2, 3) to (5, 7, 11) and its mirror through the origin; on each axis the plane below the min face, on it,
// between the faces, on the max face and above it
static void test_box_axial_off_centre (void)
{
	static const int	want[5] = { 1, 1, 3, 2, 2 };
	vec3_t				mins, maxs;
	int					mirror, t, k;

	for (mirror = 0; mirror < 2; mirror++)
	{
		if (mirror)
		{
			vec_in (mins, -5, -7, -11);
			vec_in (maxs, -1, -2, -3);
		}
		else
		{
			vec_in (mins, 1, 2, 3);
			vec_in (maxs, 5, 7, 11);
		}
		for (t = 0; t < 3; t++)
		{
			float	dist[5] = { mins[t] - 1, mins[t], (mins[t] + maxs[t]) / 2, maxs[t], maxs[t] + 1 };

			for (k = 0; k < 5; k++)
			{
				cplane_t	p = make_plane (t == 0, t == 1, t == 2, dist[k]);

				TEST_CASE_ ("%s, axis %d, dist %g", mirror ? "mirror" : "box", t, dist[k]);
				check_forms (SHORTCUT_FORMS, mins, maxs, &p, want[k]);
			}
		}
	}
}

// the shortcut reads only the type: type 0 is the plane x = dist facing +x, whatever the normal says
static void test_box_axial_type_only (void)
{
	vec3_t		mins, maxs;
	cplane_t	p;

	vec_in (mins, -10, -10, -10);
	vec_in (maxs, 10, 10, 10);
	p = make_plane (-1, 0, 0, 5);
	p.type = 0;
	TEST_CASE ("(-1, 0, 0) at 5, type 0");
	check_forms (SHORTCUT_FORMS, mins, maxs, &p, 3);

	vec_in (mins, 1, -20, 0);
	vec_in (maxs, 2, -10, 1);
	p = make_plane (0.6f, 0.8f, 0, 0);
	p.type = 0;
	TEST_CASE ("(0.6, 0.8, 0) at 0, type 0");
	check_forms (SHORTCUT_FORMS, mins, maxs, &p, 1);
}

// one sign pattern of the slanted normal n = (+-1, +-2, +-3), at `dist` (|n|^2 = 14, so the boxes are moved by
// dist n / 14), with boxes of half size 1: at 10 n in front, at -10 n behind, at the plane across. At x = -5 or 5
// (signed as n's x) the box's centre is -5 or 5 from the plane, and only its corner furthest along n (or against it)
// reaches past the plane, by 1: any other corner is at least 1 short, so a wrong corner for that distance gives one
// side instead of both
static void check_general_sides (const char *name, boxside_t side, int bits, int type, float dist)
{
	float		sx = bits & 1 ? -1 : 1, sy = bits & 2 ? -1 : 1, sz = bits & 4 ? -1 : 1, k = dist / 14;
	cplane_t	p = make_plane (sx, sy * 2, sz * 3, dist);

	p.type = type;
	TEST_CASE_ ("%s, signbits %d, type %d, dist %g", name, bits, type, dist);
	TEST_CHECK (p.signbits == bits);
	TEST_CHECK_ (side_of_box_at (side, &p, sx * (10 + k), sy * (20 + 2 * k), sz * (30 + 3 * k)) == 1, "in front");
	TEST_CHECK_ (side_of_box_at (side, &p, sx * (-10 + k), sy * (-20 + 2 * k), sz * (-30 + 3 * k)) == 2, "behind");
	TEST_CHECK_ (side_of_box_at (side, &p, sx * k, sy * 2 * k, sz * 3 * k) == 3, "across");
	TEST_CHECK_ (side_of_box_at (side, &p, sx * (-5 + k), sy * 2 * k, sz * 3 * k) == 3, "across by its front corner");
	TEST_CHECK_ (side_of_box_at (side, &p, sx * (5 + k), sy * 2 * k, sz * 3 * k) == 3, "across by its back corner");
}

// every sign pattern, with each general type (3, 4, 5) and the plane at -7, 0 and 7
static void test_box_general_signbits (void)
{
	static const float	dist[3] = { -7, 0, 7 };
	int					f, bits, k;

	for (f = 0; f < NUM_BOX_FORMS; f++)
	{
		for (bits = 0; bits < 8; bits++)
		{
			for (k = 0; k < 9; k++)
				check_general_sides (box_forms[f].name, box_forms[f].side, bits, 3 + k % 3, dist[k / 3]);
		}
	}
}

// an axial normal on a plane of a general type takes the general case, where a face on the plane is on both sides, as
// in the slow version; type 0 puts the max face behind
static void test_box_axial_normal (void)
{
	vec3_t		mins, maxs;
	cplane_t	p;

	vec_in (mins, -10, -10, -10);
	vec_in (maxs, 10, 10, 10);
	p = make_plane (1, 0, 0, 10);
	TEST_CASE ("(1, 0, 0) type 0: the max face on the plane");
	check_forms (SHORTCUT_FORMS, mins, maxs, &p, 2);
	p.type = 3;
	TEST_CASE ("(1, 0, 0) type 3: the max face on the plane");
	check_forms (ALL_FORMS, mins, maxs, &p, 3);
	p = make_plane (1, 0, 0, -10);
	p.type = 3;
	TEST_CASE ("(1, 0, 0) type 3: the min face on the plane");
	check_forms (ALL_FORMS, mins, maxs, &p, 1);
	p = make_plane (-1, 0, 0, 10);
	TEST_CASE ("(-1, 0, 0): the min face on the plane");
	check_forms (ALL_FORMS, mins, maxs, &p, 3);
	p = make_plane (-1, 0, 0, -10);
	TEST_CASE ("(-1, 0, 0): the max face on the plane");
	check_forms (ALL_FORMS, mins, maxs, &p, 1);
}

// a corner on the plane counts as in front (dist1 >= dist) and not as behind (dist2 < dist); every value is exact
static void test_box_general_touch (void)
{
	cplane_t	p = make_plane (1, 1, 1, 0);
	vec3_t		below_mins, below_maxs, above_mins, above_maxs;

	vec_in (below_mins, -2, -2, -2);
	vec_in (below_maxs, 0, 0, 0);
	vec_in (above_mins, 0, 0, 0);
	vec_in (above_maxs, 1, 1, 1);
	TEST_CASE ("its far corner touches: in front as well");
	check_forms (ALL_FORMS, below_mins, below_maxs, &p, 3);
	TEST_CASE ("its near corner touches: not behind");
	check_forms (ALL_FORMS, above_mins, above_maxs, &p, 1);
}

// an edge or a face on the plane counts as in front, as a corner does
static void test_box_general_edge_face (void)
{
	vec3_t		mins, maxs;
	cplane_t	p = make_plane (1, 1, 0, 0);

	vec_in (mins, 0, 0, -5);
	vec_in (maxs, 3, 3, 5);
	TEST_CASE ("its near edge on the plane");
	check_forms (ALL_FORMS, mins, maxs, &p, 1);
	vec_in (mins, -3, -3, -5);
	vec_in (maxs, 0, 0, 5);
	TEST_CASE ("its far edge on the plane");
	check_forms (ALL_FORMS, mins, maxs, &p, 3);

	p = make_plane (0, 0, 1, 4);
	p.type = 5;
	vec_in (mins, -1, -1, 4);
	vec_in (maxs, 1, 1, 6);
	TEST_CASE ("its near face on the plane");
	check_forms (ALL_FORMS, mins, maxs, &p, 1);
	vec_in (mins, -1, -1, 2);
	vec_in (maxs, 1, 1, 4);
	TEST_CASE ("its far face on the plane");
	check_forms (ALL_FORMS, mins, maxs, &p, 3);
}

// the corner's distance is 6.111394751 in exact arithmetic and 0x40c39088 when each product and sum is rounded to a
// float; the plane is the next float up, so float arithmetic puts the box behind it and exact arithmetic across it
static void test_box_general_rounding (void)
{
	cplane_t	p = make_plane (bits_to_float (0xbe8bd88b), bits_to_float (0x3ed16079), bits_to_float (0xbee06852),
							bits_to_float (0x40c39089));
	float		y = bits_to_float (0x4257cc48);
	vec3_t		mins, maxs;

	TEST_CHECK (p.signbits == 5);
	vec_in (mins, bits_to_float (0xc0373aa9), y - 2, bits_to_float (0x4218b4d4));
	vec_in (maxs, mins[0] + 2, y, mins[2] + 2);
	check_forms (ALL_FORMS, mins, maxs, &p, 2);
}

// a 45 degree plane through a box corner at (4095.875, 4095.875, 0), at the corner's distance as float arithmetic gives
// it (0x45b50389), one float above and one float below: a box with that corner furthest along the normal (behind the
// plane) and one with it nearest (in front)
static void test_box_map_range (void)
{
	static const int	behind_want[3] = { 3, 2, 3 }, front_want[3] = { 1, 3, 1 };
	float				on = bits_to_float (0x45b50389);
	float				dist[3] = { on, float_up (on), float_down (on) };
	vec3_t				corner, behind_mins, front_maxs;
	int					k;

	vec_in (corner, 4095.875f, 4095.875f, 0);
	vec_in (behind_mins, 4000, 4000, 0);
	vec_in (front_maxs, 4096, 4096, 0);
	for (k = 0; k < 3; k++)
	{
		cplane_t	p = make_plane (0.70710678f, 0.70710678f, 0, dist[k]);

		TEST_CASE_ ("dist 0x%08x", float_to_bits (dist[k]));
		TEST_CHECK (float_to_bits (DotProduct (p.normal, corner)) == 0x45b50389);
		check_forms (ALL_FORMS, behind_mins, corner, &p, behind_want[k]);
		check_forms (ALL_FORMS, corner, front_maxs, &p, front_want[k]);
	}
}

// the point (5, 5, 5) on the plane x = 5 and on (1, 1, 1) at 15 counts as in front; one unit either side, in front
// and behind
static void test_box_point (void)
{
	static const struct
	{
		float	nx, ny, nz, dist;
		int		want;
	} cases[] = {
		{ 1, 0, 0, 5, 1 }, { 1, 0, 0, 4, 1 }, { 1, 0, 0, 6, 2 },
		{ 1, 1, 1, 15, 1 }, { 1, 1, 1, 14, 1 }, { 1, 1, 1, 16, 2 },
	};
	vec3_t	point;
	int		k;

	vec_in (point, 5, 5, 5);
	for (k = 0; k < (int)(sizeof(cases) / sizeof(cases[0])); k++)
	{
		cplane_t	p = make_plane (cases[k].nx, cases[k].ny, cases[k].nz, cases[k].dist);

		TEST_CASE_ ("(%g, %g, %g) at %g", cases[k].nx, cases[k].ny, cases[k].nz, cases[k].dist);
		check_forms (ALL_FORMS, point, point, &p, cases[k].want);
	}
}

// a zero normal puts every box at distance 0: in front of a plane at 0, behind one at 1. A normal of denormals (1e-40)
// still has signs, so the box -1 to 1 is across. A normal of -0 on x has signbits 0 and, on the general path, changes
// nothing
static void test_box_odd_normals (void)
{
	vec3_t		mins, maxs;
	cplane_t	p;

	vec_in (mins, -1, -1, -1);
	vec_in (maxs, 1, 1, 1);
	p = make_plane (0, 0, 0, 0);
	TEST_CASE ("zero normal at 0");
	check_forms (ALL_FORMS, mins, maxs, &p, 1);
	p = make_plane (0, 0, 0, 1);
	TEST_CASE ("zero normal at 1");
	check_forms (ALL_FORMS, mins, maxs, &p, 2);
	p = make_plane (1e-40f, 1e-40f, 1e-40f, 0);
	TEST_CASE ("denormal normal at 0");
	check_forms (ALL_FORMS, mins, maxs, &p, 3);
	p = make_plane (-0.0f, 0, 1, 0.5f);
	p.type = 5;
	TEST_CASE ("(-0, 0, 1) at 0.5, type 5");
	TEST_CHECK (p.signbits == 0);
	check_forms (ALL_FORMS, mins, maxs, &p, 3);
}

static void test_box_infinite_dist (void)
{
	vec3_t		mins, maxs;
	cplane_t	p;

	vec_in (mins, -1, -1, -1);
	vec_in (maxs, 1, 1, 1);
	p = make_plane (0.5f, 0.5f, 0.7f, INFINITY);
	TEST_CASE ("at +inf");
	check_forms (ALL_FORMS, mins, maxs, &p, 2);
	p = make_plane (0.5f, 0.5f, 0.7f, -INFINITY);
	TEST_CASE ("at -inf");
	check_forms (ALL_FORMS, mins, maxs, &p, 1);
}

// 0, neither side: the empty box ClearBounds makes, an inverted box, a NaN in the plane. The shortcut gives the first
// side it tests that holds: in front for the empty box, both for a NaN dist
static void test_box_neither_side (void)
{
	vec3_t		mins, maxs;
	cplane_t	p;

	ClearBounds (mins, maxs);
	p = make_plane (1, 1, 1, 0);
	TEST_CASE ("ClearBounds' box, (1, 1, 1) at 0");
	check_forms (ALL_FORMS, mins, maxs, &p, 0);
	p = make_plane (1, 0, 0, 0);
	TEST_CASE ("ClearBounds' box, x = 0");
	check_forms (SHORTCUT_FORMS, mins, maxs, &p, 1);
	check_forms (SLOW_FORM, mins, maxs, &p, 0);

	vec_in (mins, 1, 1, 1);
	vec_in (maxs, -1, -1, -1);
	p = make_plane (1, 1, 1, 0);
	TEST_CASE ("inverted box, (1, 1, 1) at 0");
	check_forms (ALL_FORMS, mins, maxs, &p, 0);

	vec_in (mins, -1, -1, -1);
	vec_in (maxs, 1, 1, 1);
	p = make_plane (NAN, 0.5f, 0.5f, 0);
	TEST_CASE ("a NaN in the normal");
	check_forms (ALL_FORMS, mins, maxs, &p, 0);
	p = make_plane (0.5f, 0.5f, 0.7f, NAN);
	TEST_CASE ("a NaN dist, slanted");
	check_forms (ALL_FORMS, mins, maxs, &p, 0);
	p = make_plane (1, 0, 0, NAN);
	TEST_CASE ("a NaN dist, x");
	check_forms (SHORTCUT_FORMS, mins, maxs, &p, 3);
	check_forms (SLOW_FORM, mins, maxs, &p, 0);
}

// every value of the type and signbits bytes on one plane and box: whatever they hold, each form returns 0 to 3 and
// reads nothing outside the box
static void test_box_every_byte (void)
{
	cplane_t	p = make_plane (0.6f, -0.8f, 0.1f, 1);
	vec3_t		mins, maxs;
	int			type, bits, f, got, bad = 0;

	vec_in (mins, -1, -1, -1);
	vec_in (maxs, 1, 1, 1);
	for (type = 0; type < 256; type++)
	{
		for (bits = 0; bits < 256; bits++)
		{
			p.type = type;
			p.signbits = bits;
			for (f = 0; f < NUM_BOX_FORMS; f++)
			{
				got = box_forms[f].side (mins, maxs, &p);
				bad += got < 0 || got > 3;
			}
		}
	}
	TEST_CHECK_ (bad == 0, "%d results outside 0 to 3", bad);
}

static long ftol_of (float f)
{
	return Q_ftol (opaque (f));
}

static void test_ftol_rounds_to_even (void)
{
	TEST_CHECK (ftol_of (0.5f) == 0);
	TEST_CHECK (ftol_of (1.5f) == 2);
	TEST_CHECK (ftol_of (2.5f) == 2);
	TEST_CHECK (ftol_of (-0.5f) == 0);
	TEST_CHECK (ftol_of (-1.5f) == -2);
	TEST_CHECK (ftol_of (-2.5f) == -2);
	TEST_CHECK (ftol_of (1e9f) == 1000000000);
}

static void test_ftol_near_halves (void)
{
	TEST_CHECK (ftol_of (0.49999997f) == 0);		// the float below 0.5
	TEST_CHECK (ftol_of (0.50000006f) == 1);		// the float above 0.5
	TEST_CHECK (ftol_of (-0.4f) == 0);
	TEST_CHECK (ftol_of (-0.6f) == -1);
	TEST_CHECK (ftol_of (-0.0f) == 0);
	TEST_CHECK (ftol_of (bits_to_float (1)) == 0);	// the smallest float above 0
}

// from 2^23 on a float has no fraction bits: 8388608.5 is already 8388608 as a float
static void test_ftol_no_fraction (void)
{
	TEST_CHECK (ftol_of (8388607.5f) == 8388608);
	TEST_CHECK (ftol_of (8388608.5f) == 8388608);
	TEST_CHECK (ftol_of (16777216.0f) == 16777216);
}

// a double argument is narrowed to a float first (gl_warp.c passes one): 0.5000000001 becomes 0.5 and 1.4999999999
// becomes 1.5, ties that round to even
static void test_ftol_double_argument (void)
{
	volatile double	d = 0.5000000001;

	TEST_CHECK (Q_ftol (d) == 0);
	d = 1.4999999999;
	TEST_CHECK (Q_ftol (d) == 2);
}

// the warp's table index (gl_warp.c): a negative value masked to 0..255
static void test_ftol_masked (void)
{
	TEST_CHECK ((ftol_of (-1.4f) & 255) == 255);
	TEST_CHECK ((ftol_of (-256.5f) & 255) == 0);
}

// Q_ftol of f in the rounding mode given; the input and the result go through volatile objects, so the conversion is
// made between the two changes of mode
static long ftol_in_mode (int mode, float f)
{
	volatile float	in = f;
	volatile long	out;

	fesetround (mode);
	out = Q_ftol (in);
	fesetround (FE_TONEAREST);
	return out;
}

// Q_ftol follows the rounding mode, which the engine leaves at its default (to nearest)
static void test_ftol_rounding_modes (void)
{
	static const struct
	{
		int			mode;
		const char	*name;
		long		want[5];
	} modes[] = {
		{ FE_TOWARDZERO, "toward zero", { 2, -2, 0, 0, 0 } },
		{ FE_UPWARD, "upward", { 3, -2, 1, 0, 1 } },
		{ FE_DOWNWARD, "downward", { 2, -3, 0, -1, 0 } },
	};
	float	in[5] = { 2.5f, -2.5f, 0.5f, -0.5f, bits_to_float (1) };
	int		m, k;

	for (m = 0; m < 3; m++)
	{
		for (k = 0; k < 5; k++)
		{
			long	got = ftol_in_mode (modes[m].mode, in[k]);

			TEST_CHECK_ (got == modes[m].want[k], "%s: %g gives %ld", modes[m].name, in[k], got);
		}
	}
	TEST_CHECK (fegetround () == FE_TONEAREST);
}

static void test_ftol_range_ends (void)
{
	TEST_CHECK (ftol_of (2147483520.0f) == 2147483520);
	TEST_CHECK (ftol_of (-2147483520.0f) == -2147483520);
	TEST_CHECK (ftol_of (-2147483648.0f) == INT_MIN);
}

// ---- the sweeps: fixed-seed cases checked against each other and against exact arithmetic ----

#define SWEEP_CASES		(1 << 20)
#define SWEEP_DIGEST	0x405ef321u

// what a sweep case can get wrong
enum { SWEEP_FORMS, SWEEP_ZERO, SWEEP_EXACT, SWEEP_MONOTONIC, SWEEP_RANGE, NUM_SWEEP_CHECKS };

typedef struct
{
	unsigned int	digest;							// FNV-1a of every result
	int				failed[NUM_SWEEP_CHECKS];		// the cases that failed each check
} sweep_t;

static unsigned int	sweep_seed;

// the next number of a 32-bit xorshift generator
static unsigned int sweep_next (void)
{
	sweep_seed ^= sweep_seed << 13;
	sweep_seed ^= sweep_seed >> 17;
	sweep_seed ^= sweep_seed << 5;
	return sweep_seed;
}

// a float from lo up to hi, made of 24 random bits, so it is the same float on every platform
static float sweep_float (float lo, float hi)
{
	return lo + (hi - lo) * ((float)(sweep_next () >> 8) / 16777216.0f);
}

static unsigned int digest_add (unsigned int digest, unsigned int value)
{
	int		i;

	for (i = 0; i < 4; i++, value >>= 8)
		digest = (digest ^ (value & 255)) * 16777619u;
	return digest;
}

// a unit normal and its type: in any direction, with one component 0, at 45 degrees between two axes (each type 3, 4
// or 5), or along +x, +y or +z (that axis's type)
static void sweep_normal (cplane_t *p)
{
	int		j, axis = sweep_next () % 3, kind = sweep_next () & 3;
	float	len;

	if (kind == 3)
	{
		VectorClear (p->normal);
		p->normal[axis] = 1;
		p->type = axis;
		return;
	}
	do
	{
		for (j = 0; j < 3; j++)
			p->normal[j] = sweep_float (-1, 1);
		if (kind > 0)
			p->normal[axis] = 0;
		if (kind == 2)
		{
			p->normal[(axis + 1) % 3] = p->normal[(axis + 1) % 3] < 0 ? -1 : 1;
			p->normal[(axis + 2) % 3] = p->normal[(axis + 2) % 3] < 0 ? -1 : 1;
		}
		len = DotProduct (p->normal, p->normal);
	} while (len < 0.01f);
	len = sqrtf (len);
	for (j = 0; j < 3; j++)
		p->normal[j] /= len;
	p->type = 3 + sweep_next () % 3;
}

// a plane and a box as a map has them: the box in the map's range, its faces on eighths of a unit; the plane through
// one of its corners as float arithmetic puts it, one float either side of that, or within a unit of it
static void sweep_map_plane (cplane_t *p, vec3_t mins, vec3_t maxs)
{
	vec3_t	corner;
	float	d;
	int		j;

	memset (p, 0, sizeof(*p));
	sweep_normal (p);
	p->signbits = (p->normal[0] < 0) | (p->normal[1] < 0) << 1 | (p->normal[2] < 0) << 2;
	for (j = 0; j < 3; j++)
	{
		float	centre = floorf (sweep_float (-4096, 4096) * 8) / 8;
		float	half = floorf (sweep_float (0, 128) * 8) / 8;

		mins[j] = centre - half;
		maxs[j] = centre + half;
		corner[j] = sweep_next () & 1 ? mins[j] : maxs[j];
	}
	d = DotProduct (p->normal, corner);
	switch (sweep_next () & 3)
	{
	case 1:
		d = float_up (d);
		break;
	case 2:
		d = float_down (d);
		break;
	case 3:
		d += sweep_float (-1, 1);
		break;
	}
	p->dist = d;
}

static double absolute (double x)
{
	return x < 0 ? -x : x;
}

// the sides exact arithmetic is sure of (*sure, a bit per side) and their values. Each side's corner (the furthest
// along the normal for the front, the nearest for the back) has its distance worked out in double, where every product
// is exact; it is trusted where it is further from dist than float arithmetic can be off: 4 FLT_EPSILON times the sum
// of the terms' sizes and dist's. The shortcut's answer for an axial type
static int sweep_exact_sides (const cplane_t *p, const vec3_t mins, const vec3_t maxs, int *sure)
{
	double	d[2] = { 0, 0 }, size[2] = { absolute (p->dist), absolute (p->dist) };
	int		i, k;

	*sure = 3;
	if (p->type < 3)
		return p->dist <= mins[p->type] ? 1 : p->dist >= maxs[p->type] ? 2 : 3;
	for (i = 0; i < 3; i++)
	{
		double	n = p->normal[i];
		double	corner[2] = { n < 0 ? mins[i] : maxs[i], n < 0 ? maxs[i] : mins[i] };

		for (k = 0; k < 2; k++)
		{
			d[k] += n * corner[k];
			size[k] += absolute (n * corner[k]);
		}
	}
	for (k = 0; k < 2; k++)
	{
		if (absolute (d[k] - p->dist) <= 4 * FLT_EPSILON * size[k])
			*sure &= ~(1 << k);
	}
	return (d[0] >= p->dist) | (d[1] < p->dist) << 1;
}

// a plane and a box as a map has them: the forms agree (the slow version has no shortcut, so it is left out for an
// axial type), none gives 0, BoxOnPlaneSide gives the sides exact arithmetic is sure of, and in each form a bigger box
// keeps every side, a plane further along its normal gains no front and keeps its back
static void sweep_map_case (sweep_t *s)
{
	cplane_t	p, further;
	vec3_t		mins, maxs, big_mins, big_maxs;
	int			sides[NUM_BOX_FORMS], f, j, sure, exact, zero = 0, lost = 0;
	float		grow;

	sweep_map_plane (&p, mins, maxs);
	grow = floorf (sweep_float (0, 16) * 8) / 8;
	for (j = 0; j < 3; j++)
	{
		big_mins[j] = mins[j] - grow;
		big_maxs[j] = maxs[j] + grow;
	}
	further = p;
	further.dist = sweep_next () & 1 ? float_up (p.dist) : p.dist + sweep_float (0, 4);
	for (f = 0; f < NUM_BOX_FORMS; f++)
	{
		int		bigger, moved;

		sides[f] = box_forms[f].side (mins, maxs, &p);
		bigger = box_forms[f].side (big_mins, big_maxs, &p);
		moved = box_forms[f].side (mins, maxs, &further);
		zero |= !sides[f];
		lost |= (bigger & sides[f]) != sides[f] || (moved & ~sides[f] & 1) || (sides[f] & ~moved & 2);
		s->digest = digest_add (s->digest, sides[f] | bigger << 2 | moved << 4);
	}
	s->failed[SWEEP_ZERO] += zero;
	s->failed[SWEEP_MONOTONIC] += lost;
	s->failed[SWEEP_FORMS] += sides[0] != sides[1] || (p.type >= 3 && sides[1] != sides[2]);
	exact = sweep_exact_sides (&p, mins, maxs, &sure);
	s->failed[SWEEP_EXACT] += ((sides[1] ^ exact) & sure) != 0;
	s->digest = digest_add (s->digest, float_to_bits (p.dist));
}

// any bits in the plane and the box: the macro and BoxOnPlaneSide agree, and every form gives 0 to 3
static void sweep_any_case (sweep_t *s)
{
	cplane_t	p;
	vec3_t		mins, maxs;
	int			sides[NUM_BOX_FORMS], f, j, outside = 0;

	memset (&p, 0, sizeof(p));
	for (j = 0; j < 3; j++)
	{
		p.normal[j] = bits_to_float (sweep_next ());
		mins[j] = bits_to_float (sweep_next ());
		maxs[j] = bits_to_float (sweep_next ());
	}
	p.dist = bits_to_float (sweep_next ());
	p.type = sweep_next () & 255;
	p.signbits = sweep_next () & 255;
	for (f = 0; f < NUM_BOX_FORMS; f++)
	{
		sides[f] = box_forms[f].side (mins, maxs, &p);
		outside |= sides[f] < 0 || sides[f] > 3;
		s->digest = digest_add (s->digest, sides[f]);
	}
	s->failed[SWEEP_RANGE] += outside;
	s->failed[SWEEP_FORMS] += sides[0] != sides[1];
}

// one case in eight with any bits, the others as a map has them; the digest is the same on every compiler and platform
static void test_sweep_box (void)
{
	static const char	*what[NUM_SWEEP_CHECKS] = {
		"the forms disagree", "neither side", "not what exact arithmetic is sure of", "a side lost", "outside 0 to 3"
	};
	sweep_t				s;
	int					i, k;

	memset (&s, 0, sizeof(s));
	s.digest = 2166136261u;
	sweep_seed = 0x2545f491;
	for (i = 0; i < SWEEP_CASES; i++)
	{
		if (i % 8 == 7)
			sweep_any_case (&s);
		else
			sweep_map_case (&s);
	}
	for (k = 0; k < NUM_SWEEP_CHECKS; k++)
		TEST_CHECK_ (!s.failed[k], "%s: %d of %d cases", what[k], s.failed[k], SWEEP_CASES);
	TEST_CHECK_ (s.digest == SWEEP_DIGEST, "digest 0x%08x", s.digest);
}

// x (0 to 2^31) rounded to the nearest integer, halves to even, worked out from its bits: m 2^e
static long round_half_even (float x)
{
	unsigned int	b = float_to_bits (x), m = b & 0x7fffff, q, rest, half;
	int				e = (int)(b >> 23) - 150;

	if (b >> 23)
		m |= 0x800000;
	else
		e = -149;		// a denormal
	if (e >= 0)
		return (long)m << e;
	if (e < -24)		// below 0.5
		return 0;
	q = m >> -e;
	rest = m & ((1u << -e) - 1);
	half = 1u << (-e - 1);
	if (rest > half || (rest == half && (q & 1)))
		q++;
	return (long)q;
}

// every exponent below 2^31, denormals included, a mantissa in every 251 from its power of two
static void test_sweep_ftol (void)
{
	unsigned int	e, m;
	int				bad = 0, bad_sign = 0;

	for (e = 0; e < 127 + 31; e++)
	{
		for (m = 0; m < 0x800000; m += 251)
		{
			float	x = opaque (bits_to_float (e << 23 | m));
			long	r = Q_ftol (x);

			bad += r != round_half_even (x);
			bad_sign += Q_ftol (-x) != -r;
		}
	}
	TEST_CHECK_ (bad == 0, "%d not rounded to the nearest, halves to even", bad);
	TEST_CHECK_ (bad_sign == 0, "%d where Q_ftol (-x) is not -Q_ftol (x)", bad_sign);
}

TEST_LIST = {
	{ "float_environment", test_float_environment },
	{ "dot_exact", test_dot_exact },
	{ "dot_order", test_dot_order },
	{ "dot_float_rounding", test_dot_float_rounding },
	{ "dot_contraction", test_dot_contraction },
	{ "dot_map_range", test_dot_map_range },
	{ "dot_signs_and_zero", test_dot_signs_and_zero },
	{ "dot_overflow", test_dot_overflow },
	{ "dot_nan", test_dot_nan },
	{ "dot_underflow", test_dot_underflow },
	{ "box_axial", test_box_axial },
	{ "box_axial_touch", test_box_axial_touch },
	{ "box_axial_off_centre", test_box_axial_off_centre },
	{ "box_axial_type_only", test_box_axial_type_only },
	{ "box_general_signbits", test_box_general_signbits },
	{ "box_axial_normal", test_box_axial_normal },
	{ "box_general_touch", test_box_general_touch },
	{ "box_general_edge_face", test_box_general_edge_face },
	{ "box_general_rounding", test_box_general_rounding },
	{ "box_map_range", test_box_map_range },
	{ "box_point", test_box_point },
	{ "box_odd_normals", test_box_odd_normals },
	{ "box_infinite_dist", test_box_infinite_dist },
	{ "box_neither_side", test_box_neither_side },
	{ "box_every_byte", test_box_every_byte },
	{ "sweep_box", test_sweep_box },
	{ "ftol_rounds_to_even", test_ftol_rounds_to_even },
	{ "ftol_near_halves", test_ftol_near_halves },
	{ "ftol_no_fraction", test_ftol_no_fraction },
	{ "ftol_double_argument", test_ftol_double_argument },
	{ "ftol_masked", test_ftol_masked },
	{ "ftol_rounding_modes", test_ftol_rounding_modes },
	{ "ftol_range_ends", test_ftol_range_ends },
	{ "sweep_ftol", test_sweep_ftol },
	{ NULL, NULL }
};
