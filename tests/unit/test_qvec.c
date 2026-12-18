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
// unit tests of the shared vector, angle and rotation maths (q_shared.c and its header). The dot product, the box tests
// and the float to integer conversion are in test_qmath.c. The expected values are written here by hand.
//
// Partitions (function, partition, representative input, case):
//
//   VectorNormalize     the zero vector                 returns 0, stays zero                   normalize_zero
//                       unit, non-unit, negative        (1,0,0); (3,4,0); (-3,-4,0)             normalize_lengths
//                       huge                            1e19 along x; 1e30 (the square is inf)  normalize_huge
//   VectorNormalize2    the zero vector                 returns 0, the output is not written    normalize2_zero
//                       non-unit, in place              (0,3,4) to another vector; in == out    normalize2_lengths
//   VectorLength        zero, negative components       (1,2,2); (-3,-4,0); zero                length_values
//   CrossProduct        parallel gives zero             (1,2,3) x (2,4,6)                       cross_parallel
//                       the axes give the third axis    x y, y z, z x, and y x                  cross_axes
//   VectorMA            a + scale * b, in place         (1,2,3) + 2 * (4,5,6); scale 0          vma_values
//   VectorCompare       equal, each component differs   exact; -0 and 0; NaN is never equal      compare_values
//   VectorInverse       negates each component          (1,-2,0)                                inverse_values
//   _DotProduct         exact small integers            (1,2,3).(4,5,6) = 32                    underscore_helpers
//   _VectorAdd          sum, in place                   (1,2,3) + (4,5,6)                       underscore_helpers
//   _VectorSubtract     difference, in place            (4,5,6) - (1,2,3)                       underscore_helpers
//   _VectorCopy         copy, in place                  (1,2,3)                                 underscore_helpers
//   ClearBounds         the empty box                   99999 and -99999                        bounds_grow
//   AddPointToBounds    cleared bounds take a point     the first point is both corners         bounds_grow
//                       grow on each side               points beyond each face                 bounds_grow
//                       a point beyond the clear value  100000 on cleared bounds                bounds_beyond_clear
//   AngleVectors        pitch, yaw, roll each           0, 90, 180, -180, 270                   vectors_pitch, vectors_yaw,
//                                                                                               vectors_roll
//                       an output that is NULL          each of the three alone; none           vectors_null_outputs
//   anglemod            whole turns, below zero         0, 360, -0.001, -0.01, 720.5            anglemod_steps
//   LerpAngle           across the seam both ways       170 to -170; -170 to 170, frac 0 1 0.5  lerp_seam
//                       no wrap at exactly 180          0 to 180; 180 to 0                      lerp_plain
//   AngleToInt          truncates toward zero           3.7; -3.7                               angle_to_int_range
//                       the edges of int's range        2147483647.5; 2147483648; -2147483649  angle_to_int_range
//                       beyond the range, NaN, inf      whole turns of 65536 removed; 0         angle_to_int_wild
//   RotatePointAroundVector 90 degrees about each axis  x to y about z; y to z about x; z to x   rotate_axes
//                       180 degrees, a point on the axis                                        rotate_half_turn
//   PerpendicularVector of each axis                    x gives y, y and z give x               perpendicular_axes
//                       of a diagonal                   (1,1,1) / sqrt 3: unit and orthogonal   perpendicular_diagonal
//   ProjectPointOnPlane a point off the plane           along z, a unit diagonal                project_off_plane
//                       a normal that is not a unit     (0,0,2); (1,1,1): outside the contract  project_non_unit
//                       a point on the plane            unchanged                               project_on_plane
//   R_ConcatRotations   identity on each side           M * I = I * M = M                       concat_rotations_identity
//                       a product, the order            M * M; A * B and B * A                  concat_rotations_order
//   R_ConcatTransforms  identity on each side           M * I = I * M = M                       concat_transforms_identity
//                       a translation carried through   (1,2,3) then (10,20,30); a rotation     concat_transforms_translation
//   AngleDiff           zero, small steps, exact 180    (10,10); (10,20); (0,180) and (180,0)   diff_plain
//                       just over 180 and under -180    (0,181) wraps; (181,0) wraps            diff_plain
//                       both angles near the seam       (359.9,0.1); (-179.9,179.9)             diff_seam
//                       angles from the network short   multiples of 360/65536, exact           diff_network_shorts
//                       one operand outside 0..360      (-720,0); (0,540): one wrap only        diff_outside_range
//                       NaN in                          either operand, NaN out                 diff_nan
//                       one rounding, not two           the pair of bits below, 0x428f7bf8      diff_engine_rounding
//   vectoangles         the four horizontal axes        yaw 0, 180, 90, 270, pitch 0            angles_axes
//                       straight up, down, the zero     pitch -90, -270, -270, yaw 0            angles_vertical
//                       negative yaw wraps              (1,-1,0), (-1,-1,0)                     angles_yaw_wraps
//                       the eight diagonal octants      yaw 45..315, pitch -35.26 or -324.74    angles_octants
//                       nearly vertical                 tiny x, y; x and y that square to zero  angles_nearly_vertical
//                       length does not matter          (10,10,10); (1000,0,1000)               angles_length_ignored
//                       computed in double, then stored (1,8,9): yaw 0x42a5bffe, pitch          angles_double
//                       as a float                      0xc2409550; in float each is a step off
//   VectorScale         by 0, 1, -1, 0.5                (1,-2,3)                                scale_factors
//                       in place                        in == out                               scale_in_place
//                       infinity and NaN pass through   scale inf, scale NaN, input inf         scale_not_finite
//   VectorDistance      the same point, each axis       0; 5 along x, y, z                      distance_axes
//                       3-4-5, symmetric                (3,4,0); the arguments swapped          distance_345
//                       large coordinates               (4096,4096,4096) to (-4096,...)         distance_large
#include <limits.h>
#include <math.h>
#include <string.h>

#include "acutest.h"
#include "fakes.h"

#define TOL		1e-5f

static int close_to (float value, float expected, float tolerance)
{
	return fabsf (value - expected) <= tolerance;
}

static int same3 (const vec_t *a, float x, float y, float z)
{
	return a[0] == x && a[1] == y && a[2] == z;
}

// within TOL of the expected vector (the values come from sin and cos)
static int near3 (const vec_t *a, float x, float y, float z)
{
	return close_to (a[0], x, TOL) && close_to (a[1], y, TOL) && close_to (a[2], z, TOL);
}

static int same_floats (const float *a, const float *b, int count)
{
	int		i;

	for (i = 0; i < count; i++)
		if (a[i] != b[i])
			return 0;
	return 1;
}

static void test_normalize_zero (void)
{
	vec3_t	v = { 0, 0, 0 };

	Fake_Reset ();
	TEST_CHECK (VectorNormalize (v) == 0);
	TEST_CHECK (same3 (v, 0, 0, 0));
}

static void test_normalize_lengths (void)
{
	vec3_t	unit = { 1, 0, 0 };
	vec3_t	three_four = { 3, 4, 0 };
	vec3_t	negative = { -3, -4, 0 };
	vec3_t	diagonal = { -2, 2, -1 };

	Fake_Reset ();
	TEST_CHECK (VectorNormalize (unit) == 1 && same3 (unit, 1, 0, 0));
	TEST_CHECK (VectorNormalize (three_four) == 5 && near3 (three_four, 0.6f, 0.8f, 0));
	TEST_CHECK (VectorNormalize (negative) == 5 && near3 (negative, -0.6f, -0.8f, 0));
	TEST_CHECK (VectorNormalize (diagonal) == 3 && near3 (diagonal, -2.0f / 3, 2.0f / 3, -1.0f / 3));
}

// the squares are summed in float: 1e19 squared fits, 1e30 squared is infinity, so the length is infinity and the
// vector is scaled by 0: a zero direction rather than NaN (the original game's formula; no map coordinate comes near)
static void test_normalize_huge (void)
{
	vec3_t	big = { 1e19f, 0, 0 };
	volatile float	huge = 1e30f;	// not a constant, so the compiler does not report the overflow
	vec3_t	too_big = { huge, 0, 0 };

	Fake_Reset ();
	TEST_CHECK (close_to (VectorNormalize (big), 1e19f, 1e19f * TOL) && near3 (big, 1, 0, 0));
	TEST_CHECK (isinf (VectorNormalize (too_big)) && same3 (too_big, 0, 0, 0));
}

// the zero vector leaves the output as it was, as in the original game: the callers check the length returned, or
// keep the direction they had (pmove's steering)
static void test_normalize2_zero (void)
{
	vec3_t	v = { 0, 0, 0 };
	vec3_t	out = { 7, 7, 7 };

	Fake_Reset ();
	TEST_CHECK (VectorNormalize2 (v, out) == 0);
	TEST_CHECK (same3 (out, 7, 7, 7));
}

static void test_normalize2_lengths (void)
{
	vec3_t	v = { 0, 3, 4 };
	vec3_t	out;

	Fake_Reset ();
	TEST_CHECK (VectorNormalize2 (v, out) == 5);
	TEST_CHECK (near3 (out, 0, 0.6f, 0.8f) && same3 (v, 0, 3, 4));
	TEST_CHECK (VectorNormalize2 (v, v) == 5);
	TEST_CHECK (near3 (v, 0, 0.6f, 0.8f));
}

static void test_length_values (void)
{
	vec3_t	two = { 1, 2, 2 };
	vec3_t	negative = { -3, -4, 0 };
	vec3_t	zero = { 0, 0, 0 };

	Fake_Reset ();
	TEST_CHECK (VectorLength (two) == 3);
	TEST_CHECK (VectorLength (negative) == 5);
	TEST_CHECK (VectorLength (zero) == 0);
}

static void test_cross_parallel (void)
{
	vec3_t	a = { 1, 2, 3 };
	vec3_t	b = { 2, 4, 6 };
	vec3_t	c;

	Fake_Reset ();
	CrossProduct (a, b, c);
	TEST_CHECK (same3 (c, 0, 0, 0));
	CrossProduct (a, a, c);
	TEST_CHECK (same3 (c, 0, 0, 0));
}

static void test_cross_axes (void)
{
	vec3_t	x = { 1, 0, 0 }, y = { 0, 1, 0 }, z = { 0, 0, 1 };
	vec3_t	c;

	Fake_Reset ();
	CrossProduct (x, y, c);
	TEST_CHECK (same3 (c, 0, 0, 1));
	CrossProduct (y, z, c);
	TEST_CHECK (same3 (c, 1, 0, 0));
	CrossProduct (z, x, c);
	TEST_CHECK (same3 (c, 0, 1, 0));
	CrossProduct (y, x, c);
	TEST_CHECK (same3 (c, 0, 0, -1));
}

static void test_vma_values (void)
{
	vec3_t	a = { 1, 2, 3 };
	vec3_t	b = { 4, 5, 6 };
	vec3_t	c;

	Fake_Reset ();
	VectorMA (a, 2, b, c);
	TEST_CHECK (same3 (c, 9, 12, 15));
	VectorMA (a, 0, b, c);
	TEST_CHECK (same3 (c, 1, 2, 3));
	VectorMA (a, -1, b, a);
	TEST_CHECK (same3 (a, -3, -3, -3));
}

static void test_compare_values (void)
{
	vec3_t	a = { 1, 2, 3 };
	vec3_t	same = { 1, 2, 3 };
	vec3_t	zero = { 0, 0, 0 }, negative_zero = { -0.0f, -0.0f, -0.0f };
	vec3_t	not_a_number = { NAN, 0, 0 };
	int		i;

	Fake_Reset ();
	TEST_CHECK (VectorCompare (a, same) == 1);
	for (i = 0; i < 3; i++)
	{
		vec3_t	other = { 1, 2, 3 };

		other[i] += 1;
		TEST_CHECK (VectorCompare (a, other) == 0);
	}
	TEST_CHECK (VectorCompare (zero, negative_zero) == 1);
	TEST_CHECK (VectorCompare (not_a_number, not_a_number) == 0);
}

static void test_inverse_values (void)
{
	vec3_t	v = { 1, -2, 0 };

	Fake_Reset ();
	VectorInverse (v);
	TEST_CHECK (same3 (v, -1, 2, 0));
	VectorInverse (v);
	TEST_CHECK (same3 (v, 1, -2, 0));
}

static void test_underscore_helpers (void)
{
	vec3_t	a = { 1, 2, 3 };
	vec3_t	b = { 4, 5, 6 };
	vec3_t	out;

	Fake_Reset ();
	TEST_CHECK (_DotProduct (a, b) == 32);
	_VectorAdd (a, b, out);
	TEST_CHECK (same3 (out, 5, 7, 9));
	_VectorSubtract (b, a, out);
	TEST_CHECK (same3 (out, 3, 3, 3));
	_VectorCopy (a, out);
	TEST_CHECK (same3 (out, 1, 2, 3));
	_VectorAdd (a, b, a);
	TEST_CHECK (same3 (a, 5, 7, 9));
	_VectorSubtract (a, b, a);
	TEST_CHECK (same3 (a, 1, 2, 3));
	_VectorCopy (b, b);
	TEST_CHECK (same3 (b, 4, 5, 6));
}

static void test_bounds_grow (void)
{
	vec3_t	mins, maxs;
	vec3_t	first = { 1, 2, 3 }, second = { -1, 5, 3 }, third = { 4, -6, 9 };

	Fake_Reset ();
	ClearBounds (mins, maxs);
	TEST_CHECK (same3 (mins, 99999, 99999, 99999) && same3 (maxs, -99999, -99999, -99999));
	AddPointToBounds (first, mins, maxs);
	TEST_CHECK (same3 (mins, 1, 2, 3) && same3 (maxs, 1, 2, 3));
	AddPointToBounds (second, mins, maxs);
	TEST_CHECK (same3 (mins, -1, 2, 3) && same3 (maxs, 1, 5, 3));
	AddPointToBounds (third, mins, maxs);
	TEST_CHECK (same3 (mins, -1, -6, 3) && same3 (maxs, 4, 5, 9));
	AddPointToBounds (first, mins, maxs);
	TEST_CHECK (same3 (mins, -1, -6, 3) && same3 (maxs, 4, 5, 9));
}

// a point beyond the clear value of 99999 does not move the near corner
static void test_bounds_beyond_clear (void)
{
	vec3_t	mins, maxs;
	vec3_t	far_point = { 100000, -100000, 0 };

	Fake_Reset ();
	ClearBounds (mins, maxs);
	AddPointToBounds (far_point, mins, maxs);
	TEST_CHECK (same3 (mins, 99999, -100000, 0) && same3 (maxs, 100000, -99999, 0));
}

// forward, right and up of each angle; sin and cos of whole quarter turns are exact only to a double's rounding
typedef struct
{
	vec3_t	angles;
	vec3_t	forward, right, up;
} basis_t;

static void check_basis (const basis_t *table, int count)
{
	int		i;

	for (i = 0; i < count; i++)
	{
		vec3_t	angles, f, r, u;

		VectorCopy (table[i].angles, angles);
		AngleVectors (angles, f, r, u);
		TEST_CHECK (near3 (f, table[i].forward[0], table[i].forward[1], table[i].forward[2]));
		TEST_CHECK (near3 (r, table[i].right[0], table[i].right[1], table[i].right[2]));
		TEST_CHECK (near3 (u, table[i].up[0], table[i].up[1], table[i].up[2]));
	}
}

static void test_vectors_pitch (void)
{
	static const basis_t	table[] = {
		{ { 0, 0, 0 },    { 1, 0, 0 },  { 0, -1, 0 }, { 0, 0, 1 } },
		{ { 90, 0, 0 },   { 0, 0, -1 }, { 0, -1, 0 }, { 1, 0, 0 } },
		{ { 180, 0, 0 },  { -1, 0, 0 }, { 0, -1, 0 }, { 0, 0, -1 } },
		{ { -180, 0, 0 }, { -1, 0, 0 }, { 0, -1, 0 }, { 0, 0, -1 } },
		{ { 270, 0, 0 },  { 0, 0, 1 },  { 0, -1, 0 }, { -1, 0, 0 } },
	};

	Fake_Reset ();
	check_basis (table, sizeof(table) / sizeof(table[0]));
}

static void test_vectors_yaw (void)
{
	static const basis_t	table[] = {
		{ { 0, 90, 0 },   { 0, 1, 0 },  { 1, 0, 0 },  { 0, 0, 1 } },
		{ { 0, 180, 0 },  { -1, 0, 0 }, { 0, 1, 0 },  { 0, 0, 1 } },
		{ { 0, -180, 0 }, { -1, 0, 0 }, { 0, 1, 0 },  { 0, 0, 1 } },
		{ { 0, 270, 0 },  { 0, -1, 0 }, { -1, 0, 0 }, { 0, 0, 1 } },
	};

	Fake_Reset ();
	check_basis (table, sizeof(table) / sizeof(table[0]));
}

static void test_vectors_roll (void)
{
	static const basis_t	table[] = {
		{ { 0, 0, 90 },   { 1, 0, 0 }, { 0, 0, -1 }, { 0, -1, 0 } },
		{ { 0, 0, 180 },  { 1, 0, 0 }, { 0, 1, 0 },  { 0, 0, -1 } },
		{ { 0, 0, -180 }, { 1, 0, 0 }, { 0, 1, 0 },  { 0, 0, -1 } },
		{ { 0, 0, 270 },  { 1, 0, 0 }, { 0, 0, 1 },  { 0, 1, 0 } },
	};

	Fake_Reset ();
	check_basis (table, sizeof(table) / sizeof(table[0]));
}

// pitch 90 and yaw 90 give forward (0,0,-1), right (1,0,0), up (0,1,0); each output alone, and none, must work
static void test_vectors_null_outputs (void)
{
	vec3_t	angles = { 90, 90, 0 };
	vec3_t	out;

	Fake_Reset ();
	AngleVectors (angles, NULL, NULL, NULL);
	AngleVectors (angles, out, NULL, NULL);
	TEST_CHECK (near3 (out, 0, 0, -1));
	AngleVectors (angles, NULL, out, NULL);
	TEST_CHECK (near3 (out, 1, 0, 0));
	AngleVectors (angles, NULL, NULL, out);
	TEST_CHECK (near3 (out, 0, 1, 0));
}

// the step is 360 / 65536 = 45 / 8192, so the results are exact
static void test_anglemod_steps (void)
{
	Fake_Reset ();
	TEST_CHECK (anglemod (0) == 0);
	TEST_CHECK (anglemod (360) == 0);
	TEST_CHECK (anglemod (-0.001f) == 0);						// truncated toward zero: 0, the same angle as 360
	TEST_CHECK (anglemod (-0.01f) == 65535 * (45.0f / 8192));	// -1 step is 359.99451
	TEST_CHECK (anglemod (720.5f) == 91 * (45.0f / 8192));
	TEST_CHECK (anglemod (0.5f) == 91 * (45.0f / 8192));
}

static void test_lerp_seam (void)
{
	Fake_Reset ();
	TEST_CHECK (LerpAngle (170, -170, 0) == 170);
	TEST_CHECK (LerpAngle (170, -170, 0.5f) == 180);
	TEST_CHECK (LerpAngle (170, -170, 1) == 190);		// not wrapped: 190 is the same direction as -170
	TEST_CHECK (LerpAngle (-170, 170, 0) == -170);
	TEST_CHECK (LerpAngle (-170, 170, 0.5f) == -180);
	TEST_CHECK (LerpAngle (-170, 170, 1) == -190);
}

static void test_lerp_plain (void)
{
	Fake_Reset ();
	TEST_CHECK (LerpAngle (10, 30, 0.5f) == 20);
	TEST_CHECK (LerpAngle (0, 180, 0.5f) == 90);		// 180 apart does not wrap
	TEST_CHECK (LerpAngle (180, 0, 0.5f) == 90);
}

static void test_angle_to_int_range (void)
{
	Fake_Reset ();
	TEST_CHECK (AngleToInt (3.7) == 3);
	TEST_CHECK (AngleToInt (-3.7) == -3);
	TEST_CHECK (AngleToInt (2147483647.5) == 2147483647);
	TEST_CHECK (AngleToInt (-2147483648.0) == INT_MIN);
}

// beyond int's range only whole turns of 65536 are removed
static void test_angle_to_int_wild (void)
{
	Fake_Reset ();
	TEST_CHECK (AngleToInt (2147483648.0) == 0);
	TEST_CHECK (AngleToInt (2147483649.0) == 1);
	TEST_CHECK (AngleToInt (4294967301.0) == 5);
	TEST_CHECK (AngleToInt (-2147483649.0) == -1);
	TEST_CHECK (AngleToInt ((double)NAN) == 0);
	TEST_CHECK (AngleToInt (INFINITY) == 0);
	TEST_CHECK (AngleToInt (-INFINITY) == 0);
}

static void test_rotate_axes (void)
{
	vec3_t	x = { 1, 0, 0 }, y = { 0, 1, 0 }, z = { 0, 0, 1 };
	vec3_t	out;

	Fake_Reset ();
	RotatePointAroundVector (out, z, x, 90);
	TEST_CHECK (near3 (out, 0, 1, 0));
	RotatePointAroundVector (out, x, y, 90);
	TEST_CHECK (near3 (out, 0, 0, 1));
	RotatePointAroundVector (out, y, z, 90);
	TEST_CHECK (near3 (out, 1, 0, 0));
	RotatePointAroundVector (out, z, x, -90);
	TEST_CHECK (near3 (out, 0, -1, 0));
}

static void test_rotate_half_turn (void)
{
	vec3_t	x = { 1, 0, 0 }, z = { 0, 0, 1 }, point = { 2, 3, 4 };
	vec3_t	out;

	Fake_Reset ();
	RotatePointAroundVector (out, z, x, 180);
	TEST_CHECK (near3 (out, -1, 0, 0));
	RotatePointAroundVector (out, z, point, 180);
	TEST_CHECK (near3 (out, -2, -3, 4));
	RotatePointAroundVector (out, z, point, 0);
	TEST_CHECK (near3 (out, 2, 3, 4));
	RotatePointAroundVector (out, z, z, 90);		// a point on the axis stays
	TEST_CHECK (near3 (out, 0, 0, 1));
}

static void test_perpendicular_axes (void)
{
	vec3_t	x = { 1, 0, 0 }, y = { 0, 1, 0 }, z = { 0, 0, 1 };
	vec3_t	out;

	Fake_Reset ();
	PerpendicularVector (out, x);
	TEST_CHECK (same3 (out, 0, 1, 0));
	PerpendicularVector (out, y);
	TEST_CHECK (same3 (out, 1, 0, 0));
	PerpendicularVector (out, z);
	TEST_CHECK (same3 (out, 1, 0, 0));
}

static void test_perpendicular_diagonal (void)
{
	vec3_t	diagonal = { 0.57735027f, 0.57735027f, 0.57735027f };
	vec3_t	out;

	Fake_Reset ();
	PerpendicularVector (out, diagonal);
	TEST_CHECK (near3 (out, 0.8164966f, -0.4082483f, -0.4082483f));
	TEST_CHECK (close_to (VectorLength (out), 1, TOL));
	TEST_CHECK (close_to (DotProduct (out, diagonal), 0, TOL));
}

static void test_project_off_plane (void)
{
	vec3_t	z = { 0, 0, 1 }, diagonal = { 0.57735027f, 0.57735027f, 0.57735027f };
	vec3_t	p = { 1, 2, 3 }, q = { 3, 0, 0 };
	vec3_t	out;

	Fake_Reset ();
	ProjectPointOnPlane (out, p, z);
	TEST_CHECK (same3 (out, 1, 2, 0));
	ProjectPointOnPlane (out, q, diagonal);
	TEST_CHECK (near3 (out, 2, -1, -1));
}

// the function takes a unit normal: its one caller, PerpendicularVector, passes one (a normalised direction). A longer
// normal is divided by its squared length twice, so the point does not land on the plane: (1,2,3) on the plane of
// (0,0,2) is (1,2,2.25). The original game's formula, kept; the case shows any change to it
static void test_project_non_unit (void)
{
	vec3_t	long_z = { 0, 0, 2 }, diagonal = { 1, 1, 1 };
	vec3_t	p = { 1, 2, 3 }, q = { 3, 0, 0 };
	vec3_t	out;

	Fake_Reset ();
	ProjectPointOnPlane (out, p, long_z);
	TEST_CHECK (same3 (out, 1, 2, 2.25f));
	ProjectPointOnPlane (out, q, diagonal);
	TEST_CHECK (near3 (out, 3 - 1.0f / 3, -1.0f / 3, -1.0f / 3));
}

static void test_project_on_plane (void)
{
	vec3_t	diagonal = { 1, 1, 1 };
	vec3_t	p = { 1, -1, 0 };
	vec3_t	out;

	Fake_Reset ();
	ProjectPointOnPlane (out, p, diagonal);
	TEST_CHECK (same3 (out, 1, -1, 0));
}

static float	identity3[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
static float	turn_z[3][3] = { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } };		// 90 degrees about z

static void test_concat_rotations_identity (void)
{
	float	out[3][3];

	Fake_Reset ();
	R_ConcatRotations (identity3, turn_z, out);
	TEST_CHECK (same_floats (&out[0][0], &turn_z[0][0], 9));
	R_ConcatRotations (turn_z, identity3, out);
	TEST_CHECK (same_floats (&out[0][0], &turn_z[0][0], 9));
}

static void test_concat_rotations_order (void)
{
	float	a[3][3] = { { 1, 2, 3 }, { 4, 5, 6 }, { 7, 8, 9 } };
	float	swap_yz[3][3] = { { 1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } };
	float	half_turn[3][3] = { { -1, 0, 0 }, { 0, -1, 0 }, { 0, 0, 1 } };
	float	a_then_swap[3][3] = { { 1, 3, 2 }, { 4, 6, 5 }, { 7, 9, 8 } };
	float	swap_then_a[3][3] = { { 1, 2, 3 }, { 7, 8, 9 }, { 4, 5, 6 } };
	float	out[3][3];

	Fake_Reset ();
	R_ConcatRotations (turn_z, turn_z, out);
	TEST_CHECK (same_floats (&out[0][0], &half_turn[0][0], 9));
	R_ConcatRotations (a, swap_yz, out);
	TEST_CHECK (same_floats (&out[0][0], &a_then_swap[0][0], 9));
	R_ConcatRotations (swap_yz, a, out);
	TEST_CHECK (same_floats (&out[0][0], &swap_then_a[0][0], 9));
}

static float	identity34[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };

static void test_concat_transforms_identity (void)
{
	float	m[3][4] = { { 0, -1, 0, 5 }, { 1, 0, 0, 6 }, { 0, 0, 1, 7 } };
	float	out[3][4];

	Fake_Reset ();
	R_ConcatTransforms (identity34, m, out);
	TEST_CHECK (same_floats (&out[0][0], &m[0][0], 12));
	R_ConcatTransforms (m, identity34, out);
	TEST_CHECK (same_floats (&out[0][0], &m[0][0], 12));
}

static void test_concat_transforms_translation (void)
{
	float	move_a[3][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 2 }, { 0, 0, 1, 3 } };
	float	move_b[3][4] = { { 1, 0, 0, 10 }, { 0, 1, 0, 20 }, { 0, 0, 1, 30 } };
	float	turn_and_move[3][4] = { { 0, -1, 0, 1 }, { 1, 0, 0, 0 }, { 0, 0, 1, 0 } };
	float	step_x[3][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
	float	turned[3][4] = { { 0, -1, 0, 1 }, { 1, 0, 0, 1 }, { 0, 0, 1, 0 } };
	float	sum[3][4] = { { 1, 0, 0, 11 }, { 0, 1, 0, 22 }, { 0, 0, 1, 33 } };
	float	out[3][4];

	Fake_Reset ();
	R_ConcatTransforms (move_a, move_b, out);
	TEST_CHECK (same_floats (&out[0][0], &sum[0][0], 12));
	R_ConcatTransforms (turn_and_move, step_x, out);		// the step along x is turned to y, then moved by 1 along x
	TEST_CHECK (same_floats (&out[0][0], &turned[0][0], 12));
}

static float bits_to_float (unsigned int b)
{
	float	f;

	memcpy (&f, &b, sizeof (f));
	return f;
}

static unsigned int float_to_bits (float f)
{
	unsigned int	b;

	memcpy (&b, &f, sizeof (b));
	return b;
}

static void test_diff_plain (void)
{
	Fake_Reset ();
	TEST_CHECK (AngleDiff (10, 10) == 0);
	TEST_CHECK (AngleDiff (10, 20) == 10);
	TEST_CHECK (AngleDiff (20, 10) == -10);
	TEST_CHECK (AngleDiff (0, 180) == 180);		// 180 itself does not wrap
	TEST_CHECK (AngleDiff (180, 0) == -180);
	TEST_CHECK (AngleDiff (0, 181) == -179);
	TEST_CHECK (AngleDiff (181, 0) == 179);
}

static void test_diff_seam (void)
{
	Fake_Reset ();
	TEST_CHECK (close_to (AngleDiff (359.9f, 0.1f), 0.2f, 1e-3f));
	TEST_CHECK (close_to (AngleDiff (0.1f, 359.9f), -0.2f, 1e-3f));
	TEST_CHECK (close_to (AngleDiff (-179.9f, 179.9f), -0.2f, 1e-3f));
	TEST_CHECK (close_to (AngleDiff (179.9f, -179.9f), 0.2f, 1e-3f));
}

// 360 / 65536 is 45 / 8192, so every angle of the network short, their sums and 360 are exact floats
static void test_diff_network_shorts (void)
{
	const float		step = 45.0f / 8192;

	Fake_Reset ();
	TEST_CHECK (AngleDiff (1000 * step, 3000 * step) == 2000 * step);
	TEST_CHECK (AngleDiff (65000 * step, 100 * step) == 636 * step);
	TEST_CHECK (AngleDiff (100 * step, 65000 * step) == -636 * step);
}

static void test_diff_outside_range (void)
{
	Fake_Reset ();
	TEST_CHECK (AngleDiff (-720, 0) == 360);		// one wrap only: 720 - 360 is still over 180
	TEST_CHECK (AngleDiff (0, -720) == -360);
	TEST_CHECK (AngleDiff (0, 540) == 180);
	TEST_CHECK (AngleDiff (540, 0) == -180);
}

static void test_diff_nan (void)
{
	Fake_Reset ();
	TEST_CHECK (isnan (AngleDiff (NAN, 0)));
	TEST_CHECK (isnan (AngleDiff (0, NAN)));
}

// a1 - a2 is taken first and the difference wrapped: one rounding. Wrapping a1 before subtracting rounds twice and
// gives 0x428f7bfc for this pair
static void test_diff_engine_rounding (void)
{
	Fake_Reset ();
	TEST_CHECK (float_to_bits (AngleDiff (bits_to_float (0x43ad2465), bits_to_float (0x42681b1c))) == 0x428f7bf8);
}

static void check_angles (float x, float y, float z, float pitch, float yaw)
{
	vec3_t	dir = { x, y, z };
	vec3_t	angles;

	vectoangles (dir, angles);
	TEST_CHECK (close_to (angles[PITCH], pitch, 1e-3f));
	TEST_CHECK (close_to (angles[YAW], yaw, 1e-3f));
	TEST_CHECK (angles[ROLL] == 0);
}

static void test_angles_axes (void)
{
	Fake_Reset ();
	check_angles (1, 0, 0, 0, 0);
	check_angles (-1, 0, 0, 0, 180);
	check_angles (0, 1, 0, 0, 90);
	check_angles (0, -1, 0, 0, 270);
}

// straight up and down (and the zero vector, which counts as down) store the pitch as the code writes it
static void test_angles_vertical (void)
{
	vec3_t	up = { 0, 0, 1 }, down = { 0, 0, -1 }, zero = { 0, 0, 0 };
	vec3_t	angles;

	Fake_Reset ();
	vectoangles (up, angles);
	TEST_CHECK (angles[PITCH] == -90 && angles[YAW] == 0 && angles[ROLL] == 0);
	vectoangles (down, angles);
	TEST_CHECK (angles[PITCH] == -270 && angles[YAW] == 0 && angles[ROLL] == 0);
	vectoangles (zero, angles);
	TEST_CHECK (angles[PITCH] == -270 && angles[YAW] == 0 && angles[ROLL] == 0);
}

static void test_angles_yaw_wraps (void)
{
	Fake_Reset ();
	check_angles (1, -1, 0, 0, 315);
	check_angles (-1, -1, 0, 0, 225);
	check_angles (0.5f, -2, 0, 0, 360 - 75.9637565f);
}

// the pitch is the angle above the horizon, -35.2644 for (1,1,1); below it the code adds 360 before it negates
static void test_angles_octants (void)
{
	const float		yaw[4] = { 45, 135, 225, 315 };
	const float		sx[4] = { 1, -1, -1, 1 }, sy[4] = { 1, 1, -1, -1 };
	int				i;

	Fake_Reset ();
	for (i = 0; i < 4; i++)
	{
		check_angles (sx[i], sy[i], 1, -35.2643897f, yaw[i]);
		check_angles (sx[i], sy[i], -1, -324.7356103f, yaw[i]);
	}
}

static void test_angles_nearly_vertical (void)
{
	Fake_Reset ();
	check_angles (1e-3f, 0, 1, -89.9427042f, 0);
	check_angles (0, -1e-3f, 1, -89.9427042f, 270);
	check_angles (1e-30f, 1e-30f, 1, -90, 45);		// the squares underflow: the flat length is 0
}

static void test_angles_length_ignored (void)
{
	Fake_Reset ();
	check_angles (10, 10, 10, -35.2643897f, 45);
	check_angles (1000, 0, 1000, -45, 0);
	check_angles (0.001f, 0, 0.001f, -45, 0);
}

// the angles are worked out in double and stored as floats: for (1,8,9) the yaw is 82.8749837 (0x42a5bffe) and the
// pitch -48.145813 (0xc2409550), each well inside its float's rounding interval, so any C library gives them; worked
// out in float each would be a neighbouring float
static void test_angles_double (void)
{
	vec3_t	dir = { 1, 8, 9 };
	vec3_t	angles;

	Fake_Reset ();
	vectoangles (dir, angles);
	TEST_CHECK (float_to_bits (angles[YAW]) == 0x42a5bffe);
	TEST_CHECK (float_to_bits (angles[PITCH]) == 0xc2409550);
	TEST_CHECK (angles[ROLL] == 0);
}

static void test_scale_factors (void)
{
	vec3_t	in = { 1, -2, 3 };
	vec3_t	out;

	Fake_Reset ();
	VectorScale (in, 0, out);
	TEST_CHECK (same3 (out, 0, 0, 0));
	VectorScale (in, 1, out);
	TEST_CHECK (same3 (out, 1, -2, 3));
	VectorScale (in, -1, out);
	TEST_CHECK (same3 (out, -1, 2, -3));
	VectorScale (in, 0.5f, out);
	TEST_CHECK (same3 (out, 0.5f, -1, 1.5f));
	TEST_CHECK (same3 (in, 1, -2, 3));
}

static void test_scale_in_place (void)
{
	vec3_t	v = { 1, -2, 3 };

	Fake_Reset ();
	VectorScale (v, 4, v);
	TEST_CHECK (same3 (v, 4, -8, 12));
}

static void test_scale_not_finite (void)
{
	vec3_t	in = { 1, -2, 3 };
	vec3_t	infinite = { INFINITY, -INFINITY, 1 };
	vec3_t	out;

	Fake_Reset ();
	VectorScale (in, INFINITY, out);
	TEST_CHECK (isinf (out[0]) && out[0] > 0 && isinf (out[1]) && out[1] < 0 && isinf (out[2]) && out[2] > 0);
	VectorScale (in, NAN, out);
	TEST_CHECK (isnan (out[0]) && isnan (out[1]) && isnan (out[2]));
	VectorScale (infinite, 2, out);
	TEST_CHECK (isinf (out[0]) && out[0] > 0 && isinf (out[1]) && out[1] < 0 && out[2] == 2);
}

static void test_distance_axes (void)
{
	vec3_t	origin = { 0, 0, 0 };
	vec3_t	along_x = { 5, 0, 0 }, along_y = { 0, -5, 0 }, along_z = { 0, 0, 5 };
	vec3_t	point = { 7, -8, 9 };

	Fake_Reset ();
	TEST_CHECK (VectorDistance (point, point) == 0);
	TEST_CHECK (VectorDistance (origin, along_x) == 5);
	TEST_CHECK (VectorDistance (origin, along_y) == 5);
	TEST_CHECK (VectorDistance (along_z, origin) == 5);
}

static void test_distance_345 (void)
{
	vec3_t	origin = { 0, 0, 0 };
	vec3_t	a = { 3, 4, 0 };
	vec3_t	b = { 1, 2, 3 }, c = { -3, -2, -1 };		// delta (4,4,4) and (-4,-4,-4)

	Fake_Reset ();
	TEST_CHECK (VectorDistance (origin, a) == 5);
	TEST_CHECK (VectorDistance (a, origin) == 5);
	TEST_CHECK (close_to (VectorDistance (b, c), 6.9282032f, 1e-5f * 6.9282032f));
	TEST_CHECK (VectorDistance (b, c) == VectorDistance (c, b));
}

static void test_distance_large (void)
{
	vec3_t	a = { 4096, 4096, 4096 };
	vec3_t	b = { -4096, -4096, -4096 };

	Fake_Reset ();
	TEST_CHECK (close_to (VectorDistance (a, b), 14188.9602f, 1e-5f * 14188.9602f));
}

TEST_LIST = {
	{ "normalize_zero", test_normalize_zero },
	{ "normalize_lengths", test_normalize_lengths },
	{ "normalize_huge", test_normalize_huge },
	{ "normalize2_zero", test_normalize2_zero },
	{ "normalize2_lengths", test_normalize2_lengths },
	{ "length_values", test_length_values },
	{ "cross_parallel", test_cross_parallel },
	{ "cross_axes", test_cross_axes },
	{ "vma_values", test_vma_values },
	{ "compare_values", test_compare_values },
	{ "inverse_values", test_inverse_values },
	{ "underscore_helpers", test_underscore_helpers },
	{ "bounds_grow", test_bounds_grow },
	{ "bounds_beyond_clear", test_bounds_beyond_clear },
	{ "vectors_pitch", test_vectors_pitch },
	{ "vectors_yaw", test_vectors_yaw },
	{ "vectors_roll", test_vectors_roll },
	{ "vectors_null_outputs", test_vectors_null_outputs },
	{ "anglemod_steps", test_anglemod_steps },
	{ "lerp_seam", test_lerp_seam },
	{ "lerp_plain", test_lerp_plain },
	{ "angle_to_int_range", test_angle_to_int_range },
	{ "angle_to_int_wild", test_angle_to_int_wild },
	{ "rotate_axes", test_rotate_axes },
	{ "rotate_half_turn", test_rotate_half_turn },
	{ "perpendicular_axes", test_perpendicular_axes },
	{ "perpendicular_diagonal", test_perpendicular_diagonal },
	{ "project_off_plane", test_project_off_plane },
	{ "project_non_unit", test_project_non_unit },
	{ "project_on_plane", test_project_on_plane },
	{ "concat_rotations_identity", test_concat_rotations_identity },
	{ "concat_rotations_order", test_concat_rotations_order },
	{ "concat_transforms_identity", test_concat_transforms_identity },
	{ "concat_transforms_translation", test_concat_transforms_translation },
	{ "diff_plain", test_diff_plain },
	{ "diff_seam", test_diff_seam },
	{ "diff_network_shorts", test_diff_network_shorts },
	{ "diff_outside_range", test_diff_outside_range },
	{ "diff_nan", test_diff_nan },
	{ "diff_engine_rounding", test_diff_engine_rounding },
	{ "angles_axes", test_angles_axes },
	{ "angles_vertical", test_angles_vertical },
	{ "angles_yaw_wraps", test_angles_yaw_wraps },
	{ "angles_octants", test_angles_octants },
	{ "angles_nearly_vertical", test_angles_nearly_vertical },
	{ "angles_length_ignored", test_angles_length_ignored },
	{ "angles_double", test_angles_double },
	{ "scale_factors", test_scale_factors },
	{ "scale_in_place", test_scale_in_place },
	{ "scale_not_finite", test_scale_not_finite },
	{ "distance_axes", test_distance_axes },
	{ "distance_345", test_distance_345 },
	{ "distance_large", test_distance_large },
	{ NULL, NULL }
};
