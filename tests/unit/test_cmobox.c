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
// Partitions (function, partition (case): representative input, and what it must give):
//
//   CMO_Low
//     identity axes, axial normals (low_identity_axial): an off-centre box; +x, -x, +y, -y, +z, -z: the box clip's
//       value, bit for bit
//     identity axes, slanted normals (low_identity_slanted): an off-centre box with fractions; normals with every sign
//       pattern, one with a zero component: bit for bit
//     a quarter turn about z (low_quarter_turn): axis[0] along y, axis[1] along -x: the least corner along each axis,
//       exactly
//   CMO_Body
//     the box is copied (body_copies_box): axes, mins and maxs as given
//     a 45 degree yaw (body_yaw_45): a centred and an off-centre box: the bounds of its eight corners, each bound
//       CMO_Low's along that axis, bit for bit
//   CMO_SegmentMaxPlanes, CMO_SeparateSegment
//     the first axis only (separate_segment): a segment of no thickness under identity, 45 degree and quarter-turn
//       axes, against the cube, the wedge, the bevelled wedge and the spindle: the planes along its axis, then
//       its cross products with the edge directions, which are CMO_Separate's for the same body's first axis, in
//       its order, bit for bit; never more planes than CMO_SegmentMaxPlanes, nothing written past the planes or the
//       scratch; -1 for a brush with no volume and for an open brush; the size formula and its saturation
//   CMO_Separate
//     a cube (separate_cube): a box brush of 32: the 6 planes of the box's axes in order at 16, then 12 more, each a
//       unit axis square to its box axis (grouped by box axis), at 16
//     a wedge with a slanted face (separate_wedge): cmw_wedge's five planes: 24 planes, every one through a corner
//       with the wedge behind it; the slanted face's own plane among them
//     bevel sides (separate_bevels): the wedge with the planes x = 128 and z = 96, which touch it along an edge
//       (zero-area windings, the slanted face cut by a sliver): the same 24 planes, each within 1/256 of the
//       wedge's extent
//     faces far out on a diagonal (separate_spindle): a spindle along (1, 1, 0), tips 590 and 710 out, eight uneven
//       sides from each tip, whose faces lie far from the points of their planes nearest the origin: every corner
//       found (each plane's dist within 1/256 of the extent of the corners where three planes meet), none lost
//     no volume (separate_no_volume): a box whose +x and -x planes face away from each other: -1
//     open (separate_open): a cube without its -z side (a corner outside the range searched): -1
//     the limits (separate_limits): a prism of 16 slanted sides and two caps, and the wedges, under turned boxes:
//       never more planes than CMO_MaxPlanes, nothing written past the scratch or the planes, the prism's dists
//       within 1/256 of the extent of its corners; the sizes' formulas. More corners than the limit is cmhull's
//       refusal (unit.cmsphere, hull_too_many: planes with normals of half length reach it); more edge directions
//       than the limit is not a partition a test here reaches
//     rounding up (separate_rounding): a cube far from the origin under a box turned by 30 degrees: each dist is the
//       least float at or above the cube's extent along the plane's stored float normal (22 planes)
#include <float.h>
#include <math.h>
#include <string.h>

#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../qcommon/cmobox.h"
#include "brushplanes.h"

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

// ---- CMO_Separate ----

#define GUARD		8		// doubles and planes after each region, which CMO_Separate must not write
#define SENTINEL	-12345.0

// the wedge's six corners, from its float planes in double precision
static int wedge_corners (double corners[][3])
{
	double	x = (double)76.8f / (double)0.6f, z = (double)76.8f / (double)0.8f;
	int		i;

	for (i=0 ; i<2 ; i++)
	{
		double	y = i ? 64 : -64;

		corners[3 * i][0] = 0, corners[3 * i][1] = y, corners[3 * i][2] = 0;
		corners[3 * i + 1][0] = x, corners[3 * i + 1][1] = y, corners[3 * i + 1][2] = 0;
		corners[3 * i + 2][0] = 0, corners[3 * i + 2][1] = y, corners[3 * i + 2][2] = z;
	}
	return 6;
}

static void make_box_body (cmobody_t *body, const vec3_t axis[3])
{
	static const vec3_t	mins = { -8, -4, -2 }, maxs = { 8, 4, 6 };

	make_body (body, axis, mins, maxs);
}

typedef struct
{
	double		scratch[21 * MAX_SIDES + 18 + GUARD];
	cmhplane_t	out[6 + 18 * MAX_SIDES + GUARD];
	int			count;
} separated_t;

// CMO_Separate into regions of the sizes CMO_ScratchDoubles and CMO_MaxPlanes give, with guards after them
static void separate (const cmobody_t *body, const brush_t *b, separated_t *r)
{
	int		i, doubles = CMO_ScratchDoubles (b->numsides), planes = CMO_MaxPlanes (b->numsides);

	TEST_ASSERT (doubles + GUARD <= (int)(sizeof (r->scratch) / sizeof (r->scratch[0])));
	TEST_ASSERT (planes + GUARD <= (int)(sizeof (r->out) / sizeof (r->out[0])));
	for (i=0 ; i<doubles + GUARD ; i++)
		r->scratch[i] = SENTINEL;
	for (i=0 ; i<planes + GUARD ; i++)
		r->out[i].dist = (float)SENTINEL;

	r->count = CMO_Separate (body, b->planes, b->numsides, r->scratch, r->out);

	TEST_CHECK (r->count <= planes);
	TEST_MSG ("%d planes, at most %d", r->count, planes);
	for (i=doubles ; i<doubles + GUARD ; i++)
		TEST_CHECK (r->scratch[i] == SENTINEL);
	for (i=planes ; i<planes + GUARD ; i++)
		TEST_CHECK (r->out[i].dist == (float)SENTINEL);
}

// a plane's type and sign bits are a map plane's
static void check_type (const cmhplane_t *p)
{
	int		i, type, bits = 0;
	float	ax = fabsf (p->normal[0]), ay = fabsf (p->normal[1]), az = fabsf (p->normal[2]);

	type = ax >= ay && ax >= az ? 3 : ay >= az ? 4 : 5;
	for (i=0 ; i<3 ; i++)
	{
		if (p->normal[i] == 1)
			type = i;
		if (p->normal[i] < 0)
			bits |= 1 << i;
	}
	TEST_CHECK (p->type == type && p->signbits == bits);
	TEST_MSG ("normal (%g %g %g): type %d, sign bits %d", p->normal[0], p->normal[1], p->normal[2], p->type,
		p->signbits);
}

// each plane's dist is the least float at or above the greatest normal . corner, the normal taken as it is stored;
// with slack, against corners worked out another way, within slack of that extent (CMO_Separate merges points within
// 1/1024 into one corner, and four or more planes that meet near one point leave several such points)
static void check_supports (const separated_t *r, double corners[][3], int numcorners, double slack)
{
	int		i, c;
	double	most, d;

	for (i=0 ; i<r->count ; i++)
	{
		const cmhplane_t	*p = &r->out[i];

		most = -1e30;
		for (c=0 ; c<numcorners ; c++)
		{
			d = (double)p->normal[0] * corners[c][0] + (double)p->normal[1] * corners[c][1]
				+ (double)p->normal[2] * corners[c][2];
			if (d > most)
				most = d;
		}
		if (slack > 0)
			TEST_CHECK (fabs ((double)p->dist - most) <= slack);
		else
			TEST_CHECK ((double)p->dist >= most && (double)nextafterf (p->dist, -INFINITY) < most);
		TEST_MSG ("plane %d (%.9g %.9g %.9g): dist %.9g, the brush's extent %.17g", i, p->normal[0], p->normal[1],
			p->normal[2], p->dist, most);
		check_type (p);
	}
}

static void cross_d (const float *a, const float *b, double *c)
{
	c[0] = (double)a[1] * b[2] - (double)a[2] * b[1];
	c[1] = (double)a[2] * b[0] - (double)a[0] * b[2];
	c[2] = (double)a[0] * b[1] - (double)a[1] * b[0];
}

// the point where the planes a, b and c meet, by Cramer's rule; false when they do not meet in one point
static int meet (const float *a, const float *b, const float *c, double *p)
{
	double	bc[3], ca[3], ab[3], det;
	int		m;

	cross_d (b, c, bc);
	cross_d (c, a, ca);
	cross_d (a, b, ab);
	det = a[0] * bc[0] + a[1] * bc[1] + a[2] * bc[2];
	if (fabs (det) < 1e-9)
		return 0;
	for (m=0 ; m<3 ; m++)
		p[m] = (a[3] * bc[m] + b[3] * ca[m] + c[3] * ab[m]) / det;
	return 1;
}

// whether p is behind or within 1/1024 of every plane of the brush, and not within 1/1024 of a corner already found
static int new_corner (const brush_t *b, const double *p, double corners[][3], int n)
{
	int		m;

	for (m=0 ; m<b->numsides ; m++)
	{
		const float	*q = b->planes + 4 * m;

		if (q[0] * p[0] + q[1] * p[1] + q[2] * p[2] - q[3] > 1.0 / 1024)
			return 0;
	}
	for (m=0 ; m<n ; m++)
		if (fabs (corners[m][0] - p[0]) + fabs (corners[m][1] - p[1]) + fabs (corners[m][2] - p[2]) < 1.0 / 1024)
			return 0;
	return 1;
}

// the brush's corners worked out another way: each point where three of its planes meet that is a corner, once
static int triple_corners (const brush_t *b, double corners[][3], int room)
{
	int		i, j, k, n = 0;
	double	p[3];

	for (i=0 ; i<b->numsides ; i++)
		for (j=i+1 ; j<b->numsides ; j++)
			for (k=j+1 ; k<b->numsides && n < room ; k++)
				if (meet (b->planes + 4 * i, b->planes + 4 * j, b->planes + 4 * k, p) && new_corner (b, p, corners, n))
				{
					corners[n][0] = p[0];
					corners[n][1] = p[1];
					corners[n][2] = p[2];
					n++;
				}
	return n;
}

// a spindle along u = (1, 1, 0) / sqrt 2, its tips 590 and 710 along u, eight sides from each tip to the waist at 650,
// each side's normal 6 / sqrt 37 out from the axis, at its angle about it from (-1, 1, 0) / sqrt 2 towards z, and
// 1 / sqrt 37 along it. The angles are uneven, and the faces by the waist lie some 640 units from the points of their
// planes nearest the origin, more than five times the largest plane distance: a square of twice that distance and a
// margin about that point would miss them, and four corners there (near 466.7 452.5 +-1.8 and 452.5 466.7 +-1.8) with
// them
static void spindle_brush (brush_t *b)
{
	static const double	angles[8] =
	{
		0.22585667299661127, 2.4495130690330575, 2.849432709981091, 2.906824846682546, 3.1822262726450523,
		3.6016822933236026, 5.424807245900988, 6.052595867828792
	};
	double	r = sqrt (0.5), u[3] = { r, r, 0 }, v[3] = { -r, r, 0 };
	double	out = 6 / sqrt (37), along = 1 / sqrt (37), a, n[3];
	int		end, k, i;

	b->numsides = 0;
	for (end=0 ; end<2 ; end++)
		for (k=0 ; k<8 ; k++)
		{
			a = angles[k];
			for (i=0 ; i<3 ; i++)
				n[i] = out * (cos (a) * v[i] + (i == 2 ? sin (a) : 0)) + (end ? along : -along) * u[i];
			add_plane (b, (float)n[0], (float)n[1], (float)n[2], (float)(end ? 710 * along : -590 * along));
		}
}

static void test_separate_spindle (void)
{
	static const vec3_t	*bodies[] = { identity, yaw45 };
	cmobody_t		body;
	brush_t			b;
	separated_t		r;
	double			corners[64][3];
	int				i, n;

	spindle_brush (&b);
	n = triple_corners (&b, corners, 64);
	TEST_CHECK (n >= 10);
	TEST_MSG ("%d corners", n);
	for (i=0 ; i<2 ; i++)
	{
		make_box_body (&body, bodies[i]);
		separate (&body, &b, &r);
		TEST_CHECK (r.count > 6);
		TEST_MSG ("body %d: %d planes", i, r.count);
		check_supports (&r, corners, n, 1.0 / 256);
	}
}

static void test_separate_cube (void)
{
	static const vec3_t	mins = { -16, -16, -16 }, maxs = { 16, 16, 16 };
	cmobody_t		body;
	brush_t			b;
	separated_t		r;
	int				i, j, axis, unit;

	make_box_body (&body, identity);
	box_brush (&b, mins, maxs, -1);
	separate (&body, &b, &r);
	TEST_ASSERT (r.count == 18);
	for (i=0 ; i<6 ; i++)
	{
		for (j=0 ; j<3 ; j++)
			TEST_CHECK (r.out[i].normal[j] == (j == i >> 1 ? ((i & 1) ? -1 : 1) : 0));
		TEST_CHECK (r.out[i].dist == 16);
		TEST_MSG ("plane %d: (%g %g %g) at %g", i, r.out[i].normal[0], r.out[i].normal[1], r.out[i].normal[2],
			r.out[i].dist);
	}
	// then for each box axis two edge directions square to it, each both ways: a unit axis square to the box axis
	for (i=6 ; i<18 ; i++)
	{
		axis = (i - 6) / 4;
		unit = 0;
		for (j=0 ; j<3 ; j++)
			unit += fabsf (r.out[i].normal[j]) == 1;
		TEST_CHECK (unit == 1 && r.out[i].normal[axis] == 0 && r.out[i].dist == 16);
		TEST_MSG ("plane %d: (%g %g %g) at %g", i, r.out[i].normal[0], r.out[i].normal[1], r.out[i].normal[2],
			r.out[i].dist);
		if (i & 1)
			for (j=0 ; j<3 ; j++)
				TEST_CHECK (r.out[i].normal[j] == -r.out[i - 1].normal[j]);
	}
}

static void test_separate_wedge (void)
{
	cmobody_t		body;
	brush_t			b;
	separated_t		r;
	double			corners[6][3];
	int				i, slanted = 0;

	make_box_body (&body, identity);
	wedge_brush (&b);
	separate (&body, &b, &r);
	TEST_CHECK (r.count == 24);
	TEST_MSG ("%d planes", r.count);
	check_supports (&r, corners, wedge_corners (corners), 0);
	for (i=0 ; i<r.count ; i++)
		if (fabsf (r.out[i].normal[0] - 0.6f) < 1e-6f && r.out[i].normal[1] == 0
			&& fabsf (r.out[i].normal[2] - 0.8f) < 1e-6f && fabsf (r.out[i].dist - 76.8f) < 1e-4f)
			slanted++;
	TEST_CHECK (slanted == 1);
}

static void test_separate_bevels (void)
{
	cmobody_t		body;
	brush_t			b;
	separated_t		r;
	double			corners[6][3];

	make_box_body (&body, identity);
	wedge_brush (&b);
	add_plane (&b, 1, 0, 0, 128);
	add_plane (&b, 0, 0, 1, 96);
	separate (&body, &b, &r);
	TEST_CHECK (r.count == 24);
	TEST_MSG ("%d planes", r.count);
	check_supports (&r, corners, wedge_corners (corners), 1.0 / 256);
}

static void test_separate_no_volume (void)
{
	static const vec3_t	mins = { -16, -16, -16 }, maxs = { 16, 16, 16 };
	cmobody_t		body;
	brush_t			b;
	separated_t		r;

	make_box_body (&body, identity);
	box_brush (&b, mins, maxs, -1);
	b.planes[3] = 0;			// x <= 0
	b.planes[7] = -16;			// x >= 16
	separate (&body, &b, &r);
	TEST_CHECK (r.count == -1);
}

static void test_separate_open (void)
{
	static const vec3_t	mins = { -16, -16, -16 }, maxs = { 16, 16, 16 };
	cmobody_t		body;
	brush_t			b;
	separated_t		r;

	make_box_body (&body, identity);
	box_brush (&b, mins, maxs, 5);
	separate (&body, &b, &r);
	TEST_CHECK (r.count == -1);
}

// CMO_SeparateSegment into regions of the sizes CMO_ScratchDoubles and CMO_SegmentMaxPlanes give, with guards after
// them; returns the count
static int separate_segment (const cmobody_t *body, const brush_t *b, cmhplane_t *out)
{
	static double	scratch[21 * MAX_SIDES + 18 + GUARD];
	int		i, count, doubles = CMO_ScratchDoubles (b->numsides), planes = CMO_SegmentMaxPlanes (b->numsides);

	TEST_ASSERT (doubles + GUARD <= (int)(sizeof (scratch) / sizeof (scratch[0])));
	for (i=0 ; i<doubles + GUARD ; i++)
		scratch[i] = SENTINEL;
	for (i=0 ; i<planes + GUARD ; i++)
		out[i].dist = (float)SENTINEL;

	count = CMO_SeparateSegment (body, b->planes, b->numsides, scratch, out);

	TEST_CHECK (count <= planes);
	TEST_MSG ("%d planes, at most %d", count, planes);
	for (i=doubles ; i<doubles + GUARD ; i++)
		TEST_CHECK (scratch[i] == SENTINEL);
	for (i=planes ; i<planes + GUARD ; i++)
		TEST_CHECK (out[i].dist == (float)SENTINEL);
	return count;
}

static int same_plane (const cmhplane_t *x, const cmhplane_t *y)
{
	return float_to_bits (x->normal[0]) == float_to_bits (y->normal[0])
		&& float_to_bits (x->normal[1]) == float_to_bits (y->normal[1])
		&& float_to_bits (x->normal[2]) == float_to_bits (y->normal[2])
		&& float_to_bits (x->dist) == float_to_bits (y->dist) && x->type == y->type && x->signbits == y->signbits;
}

// CMO_SeparateSegment's planes are CMO_Separate's for the same body: its first pair, then, after the other two axes'
// pairs, the first axis's cross products, in order and bit for bit
static void check_segment_planes (const brush_t *b, const vec3_t axis[3], int which)
{
	static const vec3_t	seg_mins = { -8, 0, 0 }, seg_maxs = { 24, 0, 0 };
	static cmhplane_t	seg[6 + 18 * MAX_SIDES + GUARD];
	static separated_t	full;
	cmobody_t			body;
	int					i, count;

	make_body (&body, axis, seg_mins, seg_maxs);
	separate (&body, b, &full);
	count = separate_segment (&body, b, seg);
	TEST_CHECK (count >= 2 && count <= full.count - 4);
	TEST_MSG ("brush %d: %d planes of %d", which, count, full.count);
	for (i=0 ; i<count && i<full.count - 4 ; i++)
	{
		TEST_CHECK (same_plane (seg + i, full.out + (i < 2 ? i : i + 4)));
		TEST_MSG ("brush %d plane %d", which, i);
	}
}

static void test_separate_segment (void)
{
	static const vec3_t	mins = { -16, -16, -16 }, maxs = { 16, 16, 16 };
	static const vec3_t	*bodies[] = { identity, yaw45, quarter };
	static cmhplane_t	out[6 + 18 * MAX_SIDES + GUARD];
	cmobody_t		body;
	brush_t			b[5];
	int				i, j;

	box_brush (b, mins, maxs, -1);
	wedge_brush (b + 1);
	wedge_brush (b + 2);
	add_plane (b + 2, 1, 0, 0, 128);
	add_plane (b + 2, 0, 0, 1, 96);
	spindle_brush (b + 3);
	for (i=0 ; i<4 ; i++)
		for (j=0 ; j<3 ; j++)
			check_segment_planes (b + i, bodies[j], i);

	// the cube's: the axis pair, then the two unit directions square to the axis, each both ways
	make_body (&body, identity, mins, maxs);
	TEST_CHECK (separate_segment (&body, b, out) == 6);

	box_brush (b + 4, mins, maxs, -1);
	b[4].planes[3] = 0;
	b[4].planes[7] = -16;
	TEST_CHECK (separate_segment (&body, b + 4, out) == -1);
	box_brush (b + 4, mins, maxs, 5);
	TEST_CHECK (separate_segment (&body, b + 4, out) == -1);

	TEST_CHECK (CMO_SegmentMaxPlanes (0) == 2 && CMO_SegmentMaxPlanes (6) == 38);
	TEST_CHECK (CMO_SegmentMaxPlanes (INT32_MAX / 6) == INT32_MAX && CMO_SegmentMaxPlanes (INT32_MAX) == INT32_MAX);
	TEST_CHECK (CMO_SegmentMaxPlanes (7) <= CMO_MaxPlanes (7));
}

static void test_separate_limits (void)
{
	static const vec3_t	*bodies[] = { identity, quarter, yaw45 };
	static const vec3_t	rolled[3] = { { 0.6f, 0, -0.8f }, { 0, 1, 0 }, { 0.8f, 0, 0.6f } };
	cmobody_t		body;
	brush_t			b;
	separated_t		r;
	int				i, k, numcorners;
	double			a, corners[64][3];

	// a prism: 16 slanted sides around z and two caps
	b.numsides = 0;
	for (k=0 ; k<16 ; k++)
	{
		a = k * (2 * M_PI / 16);
		add_plane (&b, (float)(cos (a) * 0.96), (float)(sin (a) * 0.96), 0.28f, 64);
	}
	add_plane (&b, 0, 0, 1, 32);
	add_plane (&b, 0, 0, -1, 32);
	numcorners = triple_corners (&b, corners, 64);
	TEST_CHECK (numcorners == 32);
	for (i=0 ; i<4 ; i++)
	{
		make_box_body (&body, i < 3 ? bodies[i] : rolled);
		separate (&body, &b, &r);
		TEST_CHECK (r.count > 6);
		TEST_MSG ("body %d: %d planes", i, r.count);
		check_supports (&r, corners, numcorners, 1.0 / 256);
	}

	TEST_CHECK (CMO_MaxPlanes (1) == 24 && CMO_MaxPlanes (18) == 6 + 18 * 18);
	TEST_CHECK (CMO_ScratchDoubles (1) > 0 && CMO_ScratchDoubles (18) > CMO_ScratchDoubles (17));
	TEST_CHECK (CMO_ScratchDoubles (INT32_MAX) == INT32_MAX && CMO_MaxPlanes (INT32_MAX) == INT32_MAX);
	for (i=1 ; i<=256 ; i++)	// the shaped traces' one scratch serves the sphere's clip too
		if (!TEST_CHECK (CMO_ScratchDoubles (i) >= CMH_ScratchDoubles (i)))
			TEST_MSG ("%d sides: %d doubles, the hull's %d", i, CMO_ScratchDoubles (i), CMH_ScratchDoubles (i));
}

static void test_separate_rounding (void)
{
	static const vec3_t	mins = { 984, 1984, -516 }, maxs = { 1016, 2016, -484 };
	static const vec3_t	yaw30[3] = { { 0.8660254f, 0.5f, 0 }, { -0.5f, 0.8660254f, 0 }, { 0, 0, 1 } };
	cmobody_t		body;
	brush_t			b;
	separated_t		r;
	double			corners[8][3];
	int				c;

	for (c=0 ; c<8 ; c++)
	{
		corners[c][0] = (c & 1) ? maxs[0] : mins[0];
		corners[c][1] = (c & 2) ? maxs[1] : mins[1];
		corners[c][2] = (c & 4) ? maxs[2] : mins[2];
	}
	make_box_body (&body, yaw30);
	box_brush (&b, mins, maxs, -1);
	separate (&body, &b, &r);
	// the turned axes each square to all three edge directions, the upright one to two
	TEST_CHECK (r.count == 6 + 2 * (3 + 3 + 2));
	TEST_MSG ("%d planes", r.count);
	check_supports (&r, corners, 8, 0);
}

TEST_LIST = {
	{ "low_identity_axial", test_low_identity_axial },
	{ "low_identity_slanted", test_low_identity_slanted },
	{ "low_quarter_turn", test_low_quarter_turn },
	{ "body_copies_box", test_body_copies_box },
	{ "body_yaw_45", test_body_yaw_45 },
	{ "separate_cube", test_separate_cube },
	{ "separate_wedge", test_separate_wedge },
	{ "separate_bevels", test_separate_bevels },
	{ "separate_spindle", test_separate_spindle },
	{ "separate_no_volume", test_separate_no_volume },
	{ "separate_open", test_separate_open },
	{ "separate_segment", test_separate_segment },
	{ "separate_limits", test_separate_limits },
	{ "separate_rounding", test_separate_rounding },
	{ NULL, NULL }
};
