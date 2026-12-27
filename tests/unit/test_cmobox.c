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
// unit tests of the oriented box's geometry (qcommon/cmobox.c): a box with axes of its own against the planes of one
// convex brush, with no map. The box clip's corner pick (box_clip_low) is CM_ClipBoxToBrush's, copied here as it is
// written there. The expected values are written here by hand.
//
// Partitions (function, partition, representative input, case):
//
//   CMO_Low             identity axes, axial normals     an off-centre box; +x, -x, +y, -y, +z, -z: the     low_identity_axial
//                                                        box clip's value, bit for bit
//                       identity axes, slanted normals   an off-centre box with fractions; normals with     low_identity_slanted
//                                                        every sign pattern, one with a zero component:
//                                                        bit for bit
//                       a quarter turn about z           axis[0] along y, axis[1] along -x: the least       low_quarter_turn
//                                                        corner along each axis, exactly
//   CMO_Body            the box is copied                axes, mins and maxs as given                       body_copies_box
//                       a 45 degree yaw                  a centred and an off-centre box: the bounds of     body_yaw_45
//                                                        its eight corners, each bound CMO_Low's along
//                                                        that axis, bit for bit
#include <math.h>
#include <string.h>

#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../qcommon/cmobox.h"

#define TOL		1e-4f
#define R45		0.70710678f		// the cosine and sine of 45 degrees

static const vec3_t	identity[3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
static const vec3_t	quarter[3] = { { 0, 1, 0 }, { -1, 0, 0 }, { 0, 0, 1 } };	// a quarter turn about z
static const vec3_t	yaw45[3] = { { R45, R45, 0 }, { -R45, R45, 0 }, { 0, 0, 1 } };

// an off-centre box
static const vec3_t	box_mins = { -16, -8, -24 }, box_maxs = { 32, 12, 40 };

static unsigned int float_to_bits (float f)
{
	unsigned int	b;

	memcpy (&b, &f, sizeof (b));
	return b;
}

static void make_body (cmobody_t *body, const vec3_t axis[3], const vec3_t mins, const vec3_t maxs)
{
	cmobox_t	box;

	memcpy (box.axis, axis, sizeof (box.axis));
	VectorCopy (mins, box.mins);
	VectorCopy (maxs, box.maxs);
	CMO_Body (&box, body);
}

// CM_ClipBoxToBrush's offset of a plane for a box: the corner by the normal's signs, dotted with the normal
static float box_clip_low (const vec3_t mins, const vec3_t maxs, const vec3_t normal)
{
	int		j;
	vec3_t	ofs;

	for (j=0 ; j<3 ; j++)
	{
		if (normal[j] < 0)
			ofs[j] = maxs[j];
		else
			ofs[j] = mins[j];
	}
	return DotProduct (ofs, normal);
}

static void check_box_clip (const cmobody_t *body, const vec3_t normal)
{
	float	want, got;

	want = box_clip_low (body->box.mins, body->box.maxs, normal);
	got = CMO_Low (body, normal);
	TEST_CHECK (float_to_bits (got) == float_to_bits (want));
	TEST_MSG ("normal (%g %g %g): CMO_Low %.9g, the box clip %.9g", normal[0], normal[1], normal[2], got, want);
}

static void test_low_identity_axial (void)
{
	cmobody_t	body;
	int			i;
	vec3_t		n;

	make_body (&body, identity, box_mins, box_maxs);
	for (i=0 ; i<3 ; i++)
	{
		VectorClear (n);
		n[i] = 1;
		check_box_clip (&body, n);

		n[i] = -1;
		check_box_clip (&body, n);
	}
}

static void test_low_identity_slanted (void)
{
	static const vec3_t	raw[] =
	{
		{ 1, 2, 3 }, { -1, 2, 3 }, { 1, -2, 3 }, { 1, 2, -3 }, { -1, -2, 3 }, { -1, 2, -3 }, { 1, -2, -3 }, { -1, -2, -3 },
		{ 0.6f, 0, 0.8f }, { 3, -4, 0 }, { 0.1f, 0.7f, -0.3f }
	};
	static const vec3_t	mins = { -16.25f, -8.5f, -24 }, maxs = { 32, 12.75f, 40.125f };
	cmobody_t	body;
	vec3_t		n;
	int			i;

	make_body (&body, identity, mins, maxs);
	for (i=0 ; i<(int)(sizeof(raw) / sizeof(raw[0])) ; i++)
	{
		VectorCopy (raw[i], n);
		VectorNormalize (n);
		check_box_clip (&body, n);
	}
}

static void test_low_quarter_turn (void)
{
	static const vec3_t	dirs[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
	// a corner is a * axis[0] + b * axis[1] + c * axis[2], so x = -b, y = a, z = c
	static const float	want[6] = { -12, -8, -16, -32, -24, -40 };
	cmobody_t	body;
	float		low;
	int			i;

	make_body (&body, quarter, box_mins, box_maxs);
	for (i=0 ; i<6 ; i++)
	{
		low = CMO_Low (&body, dirs[i]);
		TEST_CHECK (low == want[i]);
		TEST_MSG ("along (%g %g %g): %g, expected %g", dirs[i][0], dirs[i][1], dirs[i][2], low, want[i]);
	}
}

static int same3 (const vec3_t a, const vec3_t b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

static void test_body_copies_box (void)
{
	cmobody_t	body;

	make_body (&body, quarter, box_mins, box_maxs);
	TEST_CHECK (same3 (body.box.axis[0], quarter[0]) && same3 (body.box.axis[1], quarter[1])
		&& same3 (body.box.axis[2], quarter[2]));
	TEST_CHECK (same3 (body.box.mins, box_mins) && same3 (body.box.maxs, box_maxs));
}

// the bounds of the box's eight corners, worked out corner by corner
static void corner_bounds (const cmobox_t *box, vec3_t lo, vec3_t hi)
{
	int		c, i;
	float	a, b, d, p;

	for (c=0 ; c<8 ; c++)
	{
		a = (c & 1) ? box->maxs[0] : box->mins[0];
		b = (c & 2) ? box->maxs[1] : box->mins[1];
		d = (c & 4) ? box->maxs[2] : box->mins[2];
		for (i=0 ; i<3 ; i++)
		{
			p = a * box->axis[0][i] + b * box->axis[1][i] + d * box->axis[2][i];
			if (c == 0 || p < lo[i])
				lo[i] = p;
			if (c == 0 || p > hi[i])
				hi[i] = p;
		}
	}
}

static void check_yaw_45 (const vec3_t mins, const vec3_t maxs, const vec3_t lo, const vec3_t hi)
{
	vec3_t		corner_lo, corner_hi, dir;
	cmobody_t	body;
	int			j;

	make_body (&body, yaw45, mins, maxs);
	corner_bounds (&body.box, corner_lo, corner_hi);
	for (j=0 ; j<3 ; j++)
	{
		TEST_CHECK (fabsf (body.bounds[0][j] - lo[j]) <= TOL && fabsf (body.bounds[1][j] - hi[j]) <= TOL);
		TEST_MSG ("axis %d: %g to %g, expected %g to %g", j, body.bounds[0][j], body.bounds[1][j], lo[j], hi[j]);
		TEST_CHECK (fabsf (body.bounds[0][j] - corner_lo[j]) <= TOL && fabsf (body.bounds[1][j] - corner_hi[j]) <= TOL);

		VectorClear (dir);
		dir[j] = 1;
		TEST_CHECK (float_to_bits (body.bounds[0][j]) == float_to_bits (CMO_Low (&body, dir)));

		dir[j] = -1;
		TEST_CHECK (float_to_bits (body.bounds[1][j]) == float_to_bits (-CMO_Low (&body, dir)));
	}
}

static void test_body_yaw_45 (void)
{
	static const vec3_t	centred_mins = { -16, -16, -24 }, centred_maxs = { 16, 16, 32 };
	static const vec3_t	centred_lo = { -32 * R45, -32 * R45, -24 }, centred_hi = { 32 * R45, 32 * R45, 32 };
	// x = (a - b) * R45 and y = (a + b) * R45 for a corner a along axis[0] and b along axis[1]
	static const vec3_t	offset_lo = { -28 * R45, -24 * R45, -24 }, offset_hi = { 40 * R45, 44 * R45, 40 };

	check_yaw_45 (centred_mins, centred_maxs, centred_lo, centred_hi);
	check_yaw_45 (box_mins, box_maxs, offset_lo, offset_hi);
}

TEST_LIST = {
	{ "low_identity_axial", test_low_identity_axial },
	{ "low_identity_slanted", test_low_identity_slanted },
	{ "low_quarter_turn", test_low_quarter_turn },
	{ "body_copies_box", test_body_copies_box },
	{ "body_yaw_45", test_body_yaw_45 },
	{ NULL, NULL }
};
