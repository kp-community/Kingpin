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
// unit tests of a convex brush's hull (qcommon/cmhull.c: its windings, corners and touching planes) and of a sphere
// swept against one brush (qcommon/cmsphere.c: the touch test and the clip of the brush rounded by the radius), with no
// map. The expected values are written here by hand: exactly where the numbers are dyadic, else to 1e-5. A face's
// fraction is the box clip's first pass, written here with CM_ClipPlane's statements, bit for bit.
//
// The cube is -16 to 16 on each axis, sides +x, -x, +y, -y, +z, -z; the wedge is x >= 0, z >= 0, y within 64,
// 0.6 x + 0.8 z <= 76.8. A sweep stops 1/32 short (the stop); its reach is radius + stop.
//
// Partitions (function, partition (case): representative input, and what it must give):
//
//   CMH_ScratchDoubles
//     a brush's sides (scratch_doubles): 6 sides: two windings of 9 points and 12 corners, 90 doubles; a count past
//       what an int holds: INT32_MAX
//   CMH_Begin, CMH_Side
//     a cube (hull_cube): every side a winding of 4 of the cube's corners; 8 corners
//     bevel sides (hull_bevels): the wedge with x = 128 and z = 96, which touch it along an edge: 6 corners, each
//       one of the wedge's
//     refused (hull_refused): no sides, a normal of length 0.4 or NaN, a distance past 2^24: false
//     no volume (hull_no_volume): x <= 0 and x >= 16: no side has a winding, no corners
//     open (hull_open): the cube without -z: a winding outside the ball every square holds (-1)
//     too many corners (hull_too_many): the cube with a plane of half-length normal 1.5 / 1024 inside each of +x, +y
//       and +z, which the clip keeps beside the cube's own (each within its tolerance of the other): more than 2 x 9
//       corners (-1)
//   CMH_Plane
//     rounds up, type and sign bits (hull_plane): a cube far from the origin, axial and slanted normals of every
//       sign: dist the least float at or above the extent; type and sign bits as a map plane's
//   CMS_Inside
//     its skip (inside_skip): a point 1 in front of one plane: outside, inside with that plane skipped; within
//       CMH_EPSILON in front: inside; twice that: outside
//   CMS_Clip
//     a face (clip_face): straight down onto the cube's top and onto the wedge's slanted face: that side, the first
//       pass's fraction bit for bit; the start out, the end in
//     a face behind the start (clip_face_behind): a start on and behind the top's moved plane: not counted
//     an axial edge met along a diagonal (clip_edge_axial): reach 10 into the top +x edge along (-0.6, 0, -0.8):
//       0.5, the normal (0.6, 0, 0.8), dist rounded up over the corners, type 5
//     a corner met along a diagonal (clip_corner_diagonal): reach 9 into (16, 16, 16) along -(2, 1, 2): 0.5, the
//       normal (2, 1, 2) / 3
//     a skew edge (clip_edge_skew): the wedge's slanted edge at y = 64, met along its outward bisector
//     the head's case (clip_head): radii 8 and 16, swept 64 and 512 units, 0.5 along: into the -x face (the first
//       pass's fraction), head-on into the cube's bottom -x edge and level under it (the fraction and the normal)
//     grazing within the stop (clip_grazing): past the corner 1/64 beyond the radius: a hit, its normal from the
//       corner
//     leaving within the stop (clip_leaving): 1/64 beyond the radius above the top, moving up: no hit
//     a start in an edge's infinite cylinder, its nearest point off the edge (clip_line_off_edge): no hit
//     a start within the reach of a corner that is not its nearest point (clip_corner_not_nearest): sliding
//       along the edge into the corner within the stop: no hit; one whose nearest point it is, moving to it: a hit
//       below 0
//     the overshoot beside a corner moving away (clip_overshoot_away): no hit, out at both ends
//     sliding along an edge past its end (clip_slide_past_edge): a cube of 64, radius 8, the start within the reach
//       of its top +y edge, swept along x past the +x end: no hit, out at both ends; moving to the corner along the
//       diagonal: a hit, its normal from the corner
//     a start inside by distance (clip_inside_by_distance): 5 from an edge, within the moved planes: startout false;
//       a start and an end in the planes' overshoot: out
//     a start equal to the end (clip_start_is_end): no hit; out or in by distance
//     a tie (clip_tie): the top listed twice: the first
//     a degenerate edge (clip_degenerate_edge): a bevel through a corner (a winding shorter than CMH_EPSILON):
//       skipped; met along the diagonal at the corner
//     radius below 1/32 and 4096 (clip_radius_extremes): 1/64 into the top and into the top +x edge; 4096 into the
//       top from 8000
//     no winding (clip_no_winding), no sides, open, too many corners: false
//     the scratch (every clip): nothing written past CMH_ScratchDoubles (numsides) doubles
//   CMS_ClipSegment (segment_*; the segment is 32 long on z, radius 8, reach 8 + 1/32)
//     random sweeps (segment_random): seeded segments, radii, starts and ends, about the origin and again about
//       (4000, -3900, 3800): hit, fraction, normal and plane against a double oracle that bisects the distance to the
//       segment, for starts clear of the reach; startout and getout from the true distance, for every start and end
//     head on, glancing, along the axis, through an end, no hit (segment_cases): the entry from the closed form by
//       hand, its normal and plane
//     a start in the stop margin (segment_margin): beside the cylinder, beside an end, and beside the cylinder of a
//       segment shorter than the radius (the nearest feature, not the nearest root): a hit below 0, the normal
//       from the nearest point to the start, the plane the radius out from that point; moving away: no hit
//     equal ends (segment_short): CMS_ClipBall's answer for ends up to CMH_EPSILON apart, the segment's beyond it
//   CMS_ClipParallelogram (parallelogram_*; the square is 32 by 32 in the z = 0 plane, radius 8)
//     random sweeps (parallelogram_random): as segment_random, over seeded parallelograms
//     the face, an edge and a corner head on (parallelogram_cases): the entry by hand, from both sides
//     a start in the stop margin (parallelogram_margin): above the face, above it beside an edge (the face is
//       nearer), beside an edge, beside an edge within the reach of its corner (the edge is nearer), beside a corner:
//       the nearest feature's normal and plane
//     a start inside the radius over the face (parallelogram_margin): moving to the face from either side, a hit below
//       0 with the face's normal; moving away, no hit
//     the narrow rule (parallelogram_narrow): u and v parallel, one of them zero, and strips just above and just
//       below CMH_EPSILON wide, long and short, sheared: the oracle's answer (below CMH_EPSILON, the segment's along
//       the long side), nothing not a number; a side of 0.0005 with a start in the stop margin between its two
//       corners: a hit
#include <float.h>
#include <math.h>
#include <string.h>

#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../qcommon/cmsphere.h"
#include "brushplanes.h"

#define STOP		0.03125f	// DIST_EPSILON, how far before the surface a sweep stops
#define TOL			1e-5
#define GUARD		8			// doubles after the scratch, which CMS_Clip must not write
#define SENTINEL	-12345.0

static void cube_brush (brush_t *b)
{
	static const vec3_t	mins = { -16, -16, -16 }, maxs = { 16, 16, 16 };

	box_brush (b, mins, maxs, -1);
}

// the box clip's first pass on one plane moved out by the radius, with CM_ClipPlane's statements: the fraction of an
// entry
static float first_pass (const float *plane, float radius, const vec3_t start, const vec3_t end)
{
	float	dist = plane[3] + radius, d1, d2;

	d1 = DotProduct (start, plane) - dist;
	d2 = DotProduct (end, plane) - dist;
	return (float)((d1 - 0.03125) / (d1 - d2));
}

static unsigned int float_to_bits (float f)
{
	unsigned int	b;

	memcpy (&b, &f, sizeof (b));
	return b;
}

// CMS_Clip in scratch of the size CMH_ScratchDoubles gives, with a guard after it
static qboolean clip (const brush_t *b, const vec3_t start, const vec3_t end, float radius, cmsclip_t *out)
{
	static double	scratch[12 * MAX_SIDES + 18 + GUARD];
	cmsweep_t		sweep;
	qboolean		ok;
	int				i, doubles = CMH_ScratchDoubles (b->numsides);

	TEST_ASSERT (doubles + GUARD <= (int)(sizeof (scratch) / sizeof (scratch[0])));
	for (i=0 ; i<doubles + GUARD ; i++)
		scratch[i] = SENTINEL;
	VectorCopy (start, sweep.start);
	VectorCopy (end, sweep.end);
	sweep.radius = radius;
	sweep.stop = STOP;
	memset (out, 0, sizeof (*out));

	ok = CMS_Clip (&sweep, b->planes, b->numsides, scratch, out);

	for (i=doubles ; i<doubles + GUARD ; i++)
		TEST_CHECK (scratch[i] == SENTINEL);
	return ok;
}

static void check_hit (const cmsclip_t *out, double fraction, double tol, int face)
{
	TEST_CHECK (out->hit && out->face == face && fabs (out->fraction - fraction) <= tol);
	TEST_MSG ("hit %d face %d at %.9g; expected face %d at %.9g", out->hit, out->face, out->fraction, face, fraction);
}

static void check_normal (const cmsclip_t *out, double x, double y, double z)
{
	TEST_CHECK (fabs (out->plane.normal[0] - x) <= TOL && fabs (out->plane.normal[1] - y) <= TOL
		&& fabs (out->plane.normal[2] - z) <= TOL);
	TEST_MSG ("normal (%.9g %.9g %.9g), expected (%.9g %.9g %.9g)", out->plane.normal[0], out->plane.normal[1],
		out->plane.normal[2], x, y, z);
}

static void check_ends (const cmsclip_t *out, qboolean startout, qboolean getout)
{
	TEST_CHECK (out->startout == startout && out->getout == getout);
	TEST_MSG ("startout %d getout %d, expected %d %d", out->startout, out->getout, startout, getout);
}

// ---- the hull ----

static void test_scratch_doubles (void)
{
	TEST_CHECK (CMH_ScratchDoubles (6) == 90);
	TEST_MSG ("%d doubles", CMH_ScratchDoubles (6));
	TEST_CHECK (CMH_ScratchDoubles (INT32_MAX) == INT32_MAX);
}

static void test_hull_cube (void)
{
	static double	scratch[12 * 6 + 18];
	cmhull_t		h;
	brush_t			b;
	int				side, k, j, count;

	cube_brush (&b);
	TEST_ASSERT (CMH_Begin (&h, b.planes, b.numsides, scratch));
	for (side=0 ; side<6 ; side++)
	{
		count = CMH_Side (&h, side);
		TEST_CHECK (count == 4);
		TEST_MSG ("side %d: %d points", side, count);
		for (k=0 ; k<count ; k++)
			for (j=0 ; j<3 ; j++)
				TEST_CHECK (fabs (h.a[3 * k + j]) == 16);
		for (k=0 ; k<count ; k++)
			TEST_CHECK (h.a[3 * k + (side >> 1)] == ((side & 1) ? -16 : 16));
	}
	TEST_CHECK (h.numcorners == 8);
	TEST_MSG ("%d corners", h.numcorners);
}

static void test_hull_bevels (void)
{
	static double	scratch[12 * 7 + 18];
	double			x = (double)76.8f / (double)0.6f, z = (double)76.8f / (double)0.8f;
	cmhull_t		h;
	brush_t			b;
	int				side, k, count;
	const double	*c;

	wedge_brush (&b);
	add_plane (&b, 1, 0, 0, 128);
	add_plane (&b, 0, 0, 1, 96);
	TEST_ASSERT (CMH_Begin (&h, b.planes, b.numsides, scratch));
	for (side=0 ; side<b.numsides ; side++)
	{
		count = CMH_Side (&h, side);
		TEST_CHECK (count >= 0);
		TEST_MSG ("side %d: %d", side, count);
	}
	TEST_CHECK (h.numcorners == 6);
	TEST_MSG ("%d corners", h.numcorners);
	for (k=0 ; k<h.numcorners ; k++)
	{
		c = h.corners + 3 * k;
		TEST_CHECK (fabs (fabs (c[1]) - 64) <= CMH_EPSILON
			&& ((fabs (c[0]) <= CMH_EPSILON && fabs (c[2]) <= CMH_EPSILON)
			|| (fabs (c[0] - x) <= CMH_EPSILON && fabs (c[2]) <= CMH_EPSILON)
			|| (fabs (c[0]) <= CMH_EPSILON && fabs (c[2] - z) <= CMH_EPSILON)));
		TEST_MSG ("corner %d: %.9g %.9g %.9g", k, c[0], c[1], c[2]);
	}
}

static void test_hull_refused (void)
{
	static double	scratch[12 * 6 + 18];
	cmhull_t		h;
	brush_t			b;

	cube_brush (&b);
	TEST_CHECK (!CMH_Begin (&h, b.planes, 0, scratch));

	b.planes[0] = 0.4f;			// +x's normal 0.4 long
	TEST_CHECK (!CMH_Begin (&h, b.planes, b.numsides, scratch));

	cube_brush (&b);
	b.planes[4] = NAN;
	TEST_CHECK (!CMH_Begin (&h, b.planes, b.numsides, scratch));

	cube_brush (&b);
	b.planes[3] = 33554432;		// 2^25
	TEST_CHECK (!CMH_Begin (&h, b.planes, b.numsides, scratch));

	cube_brush (&b);
	b.planes[3] = 16777216;		// 2^24, the last distance taken
	TEST_CHECK (CMH_Begin (&h, b.planes, b.numsides, scratch));
}

static void test_hull_no_volume (void)
{
	static double	scratch[12 * 6 + 18];
	cmhull_t		h;
	brush_t			b;
	int				side;

	cube_brush (&b);
	b.planes[3] = 0;			// x <= 0
	b.planes[7] = -16;			// x >= 16
	TEST_ASSERT (CMH_Begin (&h, b.planes, b.numsides, scratch));
	for (side=0 ; side<6 ; side++)
	{
		TEST_CHECK (CMH_Side (&h, side) == 0);
		TEST_MSG ("side %d", side);
	}
	TEST_CHECK (h.numcorners == 0);
}

static void test_hull_open (void)
{
	static const vec3_t	mins = { -16, -16, -16 }, maxs = { 16, 16, 16 };
	static double	scratch[12 * 5 + 18];
	cmhull_t		h;
	brush_t			b;
	int				side, refused = 0;

	box_brush (&b, mins, maxs, 5);
	TEST_ASSERT (CMH_Begin (&h, b.planes, b.numsides, scratch));
	for (side=0 ; side<b.numsides ; side++)
		if (CMH_Side (&h, side) < 0)
			refused++;
	TEST_CHECK (refused > 0);
}

// the cube with a plane of normal 0.5 along +x, +y and +z, 1.5 / 1024 inside its face
static void layered_brush (brush_t *b)
{
	float	dist = (float)(0.5 * (16 - 1.5 / 1024));

	cube_brush (b);
	add_plane (b, 0.5f, 0, 0, dist);
	add_plane (b, 0, 0.5f, 0, dist);
	add_plane (b, 0, 0, 0.5f, dist);
}

static void test_hull_too_many (void)
{
	static double	scratch[12 * 9 + 18];
	cmhull_t		h;
	brush_t			b;
	int				side, count = 0;

	layered_brush (&b);
	TEST_ASSERT (CMH_Begin (&h, b.planes, b.numsides, scratch));
	for (side=0 ; side<b.numsides && count >= 0 ; side++)
		count = CMH_Side (&h, side);
	TEST_CHECK (count == -1 && h.numcorners == 2 * b.numsides);
	TEST_MSG ("side %d: %d, %d corners", side - 1, count, h.numcorners);
}

// the planes along n rounded to float, at the least float at or above the cube's extent along that float normal
static void check_plane (const cmhull_t *h, const double *n, const vec3_t mins, const vec3_t maxs)
{
	cmhplane_t	p;
	double		most = -1e30, d;
	int			c, i, type, bits = 0;

	CMH_Plane (h, n, &p);
	for (c=0 ; c<8 ; c++)
	{
		d = (double)p.normal[0] * ((c & 1) ? maxs[0] : mins[0]) + (double)p.normal[1] * ((c & 2) ? maxs[1] : mins[1])
			+ (double)p.normal[2] * ((c & 4) ? maxs[2] : mins[2]);
		if (d > most)
			most = d;
	}
	TEST_CHECK ((double)p.dist >= most && (double)nextafterf (p.dist, -INFINITY) < most);
	TEST_MSG ("normal (%g %g %g): dist %.9g, extent %.17g", p.normal[0], p.normal[1], p.normal[2], p.dist, most);

	type = fabsf (p.normal[0]) >= fabsf (p.normal[1]) && fabsf (p.normal[0]) >= fabsf (p.normal[2]) ? 3
		: fabsf (p.normal[1]) >= fabsf (p.normal[2]) ? 4 : 5;
	for (i=0 ; i<3 ; i++)
	{
		if (p.normal[i] == 1)
			type = i;
		if (p.normal[i] < 0)
			bits |= 1 << i;
	}
	TEST_CHECK (p.type == type && p.signbits == bits);
	TEST_MSG ("type %d sign bits %d, expected %d %d", p.type, p.signbits, type, bits);
}

static void test_hull_plane (void)
{
	static const vec3_t	mins = { 984, 1984, -516 }, maxs = { 1016, 2016, -484 };
	static double	scratch[12 * 6 + 18];
	double			r = 1 / sqrt (3), normals[8][3] =
	{
		{ 1, 0, 0 }, { 0, -1, 0 }, { 0, 0, -1 }, { 0.6, -0.8, 0 }, { -0.36, 0.48, -0.8 }, { r, r, -r }, { -r, -r, r },
		{ 0.1, 0.3, sqrt (0.9) }
	};
	cmhull_t		h;
	brush_t			b;
	int				side, i;

	box_brush (&b, mins, maxs, -1);
	TEST_ASSERT (CMH_Begin (&h, b.planes, b.numsides, scratch));
	for (side=0 ; side<6 ; side++)
		TEST_CHECK (CMH_Side (&h, side) == 4);
	for (i=0 ; i<(int)(sizeof (normals) / sizeof (normals[0])) ; i++)
		check_plane (&h, normals[i], mins, maxs);
}

static void test_inside_skip (void)
{
	brush_t	b;
	vec3_t	p = { 17, 0, 0 };

	cube_brush (&b);
	TEST_CHECK (!CMS_Inside (b.planes, 6, -1, p));
	TEST_CHECK (CMS_Inside (b.planes, 6, 0, p));
	TEST_CHECK (!CMS_Inside (b.planes, 6, 1, p));
	p[0] = 16 + 1.0f / 2048;
	TEST_CHECK (CMS_Inside (b.planes, 6, -1, p));
	p[0] = 16 + 1.0f / 512;
	TEST_CHECK (!CMS_Inside (b.planes, 6, -1, p));
	p[0] = 16;
	p[2] = 16;
	TEST_CHECK (CMS_Inside (b.planes, 6, -1, p));
}

// ---- the clip ----

static void test_clip_face (void)
{
	static const vec3_t	start = { 0, 0, 64 }, end = { 0, 0, 0 };
	vec3_t		s, e;
	brush_t		b;
	cmsclip_t	out;
	float		want;

	cube_brush (&b);
	TEST_ASSERT (clip (&b, start, end, 8, &out));
	want = first_pass (b.planes + 16, 8, start, end);
	check_hit (&out, want, 0, 4);
	TEST_CHECK (float_to_bits (out.fraction) == float_to_bits (want));
	check_ends (&out, true, false);

	// the wedge's slanted face, from 40 out along its normal over the middle of it
	wedge_brush (&b);
	VectorSet (s, 64 + 0.6f * 40, 0, 48 + 0.8f * 40);
	VectorSet (e, 64, 0, 48);
	TEST_ASSERT (clip (&b, s, e, 8, &out));
	want = first_pass (b.planes + 16, 8, s, e);
	check_hit (&out, want, 0, 4);
	TEST_CHECK (float_to_bits (out.fraction) == float_to_bits (want));
	check_ends (&out, true, false);
}

static void test_clip_face_behind (void)
{
	static const vec3_t	end = { 0, 0, 0 };
	vec3_t		start = { 0, 0, 24 };
	brush_t		b;
	cmsclip_t	out;

	cube_brush (&b);
	TEST_ASSERT (clip (&b, start, end, 8, &out));		// on the moved plane: d1 = 0
	TEST_CHECK (!out.hit);
	check_ends (&out, false, false);

	start[2] = 23;
	TEST_ASSERT (clip (&b, start, end, 8, &out));
	TEST_CHECK (!out.hit);
	check_ends (&out, false, false);
}

static void test_clip_edge_axial (void)
{
	static const vec3_t	start = { 28, 0, 32 }, end = { 16, 0, 16 };
	brush_t		b;
	cmsclip_t	out;

	cube_brush (&b);
	TEST_ASSERT (clip (&b, start, end, 10 - STOP, &out));
	check_hit (&out, 0.5, 0, -1);
	check_normal (&out, 0.6, 0, 0.8);
	TEST_CHECK ((double)out.plane.dist >= 16.0 * 0.6f + 16.0 * 0.8f
		&& (double)nextafterf (out.plane.dist, -INFINITY) < 16.0 * 0.6f + 16.0 * 0.8f);
	TEST_MSG ("dist %.9g", out.plane.dist);
	TEST_CHECK (out.plane.type == 5 && out.plane.signbits == 0);
	check_ends (&out, true, false);
}

static void test_clip_corner_diagonal (void)
{
	static const vec3_t	start = { 28, 22, 28 }, end = { 16, 16, 16 };
	brush_t		b;
	cmsclip_t	out;

	cube_brush (&b);
	TEST_ASSERT (clip (&b, start, end, 9 - STOP, &out));
	check_hit (&out, 0.5, 0, -1);
	check_normal (&out, 2.0 / 3, 1.0 / 3, 2.0 / 3);
	check_ends (&out, true, false);
}

static void test_clip_edge_skew (void)
{
	// the edge (0, 64, 96) to (128, 64, 0), its middle (64, 64, 48), its outward bisector (0.36, 0.8, 0.48)
	static const vec3_t	start = { 64 + 7.2f, 64 + 16, 48 + 9.6f }, end = { 64, 64, 48 };
	brush_t		b;
	cmsclip_t	out;

	wedge_brush (&b);
	TEST_ASSERT (clip (&b, start, end, 10 - STOP, &out));
	check_hit (&out, 0.5, TOL, -1);
	check_normal (&out, 0.36, 0.8, 0.48);
}

// a sweep of length len through the point at, 0.5 along, in the direction dir
static void sweep_through (const vec3_t at, const vec3_t dir, float len, vec3_t start, vec3_t end)
{
	int		i;

	for (i=0 ; i<3 ; i++)
	{
		start[i] = at[i] - 0.5f * len * dir[i];
		end[i] = at[i] + 0.5f * len * dir[i];
	}
}

static void test_clip_head (void)
{
	static const float	radii[2] = { 8, 16 }, lengths[2] = { 64, 512 };
	static const vec3_t	along_x = { 1, 0, 0 }, head_on = { 0.6f, 0, 0.8f };
	vec3_t		at, start, end;
	brush_t		b;
	cmsclip_t	out;
	float		reach;
	int			i, j;

	cube_brush (&b);
	for (i=0 ; i<2 ; i++)
		for (j=0 ; j<2 ; j++)
		{
			reach = radii[i] + STOP;

			// into the -x face, level
			VectorSet (at, -16 - reach, 0, 0);
			sweep_through (at, along_x, lengths[j], start, end);
			TEST_ASSERT (clip (&b, start, end, radii[i], &out));
			check_hit (&out, first_pass (b.planes + 4, radii[i], start, end), 0, 1);
			check_hit (&out, 0.5, TOL, 1);

			// head-on into the bottom -x edge
			VectorSet (at, -16 - 0.6f * reach, 0, -16 - 0.8f * reach);
			sweep_through (at, head_on, lengths[j], start, end);
			TEST_ASSERT (clip (&b, start, end, radii[i], &out));
			check_hit (&out, 0.5, TOL, -1);
			check_normal (&out, -0.6, 0, -0.8);

			// level under that edge, meeting it 0.6 of the reach below it
			VectorSet (at, -16 - 0.8f * reach, 0, -16 - 0.6f * reach);
			sweep_through (at, along_x, lengths[j], start, end);
			TEST_ASSERT (clip (&b, start, end, radii[i], &out));
			check_hit (&out, 0.5, TOL, -1);
			check_normal (&out, -0.8, 0, -0.6);
			check_ends (&out, true, end[0] > 16);	// the short sweeps end under the cube, the long ones past it
		}
}

static void test_clip_grazing (void)
{
	double		reach = 8.0 + STOP, passing = 8.0 + 1.0 / 64, contact;
	float		off = (float)(passing / sqrt (2));
	vec3_t		start = { 16 + off, 40, 16 + off }, end = { 16 + off, 0, 16 + off };
	brush_t		b;
	cmsclip_t	out;

	// past the corner (16, 16, 16), level with the edge below it, 1/64 beyond the radius
	cube_brush (&b);
	contact = 16 + sqrt (reach * reach - 2.0 * off * off);
	TEST_ASSERT (clip (&b, start, end, 8, &out));
	check_hit (&out, (40 - contact) / 40, TOL, -1);
	check_normal (&out, off / reach, (contact - 16) / reach, off / reach);
	check_ends (&out, true, true);
}

static void test_clip_leaving (void)
{
	static const vec3_t	start = { 0, 0, 16 + 8 + 1.0f / 64 }, end = { 0, 0, 40 };
	static const vec3_t	corner_start = { 20.640625f, 20.640625f, 20.640625f }, corner_end = { 30, 30, 30 };
	brush_t		b;
	cmsclip_t	out;

	cube_brush (&b);
	TEST_ASSERT (clip (&b, start, end, 8, &out));
	TEST_CHECK (!out.hit);
	check_ends (&out, true, true);

	// 4.640625 x sqrt 3 = 8.0378 from the corner: between the radius and the reach, moving away
	TEST_ASSERT (clip (&b, corner_start, corner_end, 8.03f, &out));
	TEST_CHECK (!out.hit);
	check_ends (&out, true, true);
}

static void test_clip_line_off_edge (void)
{
	static const vec3_t	start = { 20, 30, 20 }, end = { 12, 30, 12 };
	brush_t		b;
	cmsclip_t	out;

	// 5.7 from the line of the top +x edge, but 14 beyond its end along it
	cube_brush (&b);
	TEST_ASSERT (clip (&b, start, end, 8, &out));
	TEST_CHECK (!out.hit);
	check_ends (&out, true, true);
}

static void test_clip_corner_not_nearest (void)
{
	static const float	a = 5.671875f;			// a x sqrt 2 = 8.0212, between the radius and the reach
	static const float	c = 4.63671875f;		// c x sqrt 3 = 8.0310
	vec3_t		start = { 16 + a, 16 - 1.0f / 16, 16 + a }, end = { 16 + a, 48, 16 + a };
	brush_t		b;
	cmsclip_t	out;

	// sliding along the top +x edge into its corner, within the corner's reach but nearest the edge
	cube_brush (&b);
	TEST_ASSERT (clip (&b, start, end, 8, &out));
	TEST_CHECK (!out.hit);
	check_ends (&out, true, true);

	// within the corner's reach, the corner its nearest point, moving to it
	VectorSet (start, 16 + c, 16 + c, 16 + c);
	VectorSet (end, 16, 16, 16);
	TEST_ASSERT (clip (&b, start, end, 8, &out));
	TEST_CHECK (out.hit && out.face == -1 && out.fraction < 0);
	TEST_MSG ("hit %d face %d at %.9g", out.hit, out.face, out.fraction);
	check_normal (&out, 1 / sqrt (3), 1 / sqrt (3), 1 / sqrt (3));
	check_ends (&out, true, false);
}

static void test_clip_edge_not_nearest (void)
{
	static const vec3_t	slab_mins = { 0, 0, -0.02f }, slab_maxs = { 100, 100, 0 };
	static const vec3_t	slab_start = { -12.55f, 50, -3.50f }, slab_end = { -13.55f, 50, 0.10f };
	static const vec3_t	face_start = { 0, 15.9f, 16 + 8.02f }, face_end = { 0, 25.9f, 16 + 8.07f };
	brush_t		b;
	cmsclip_t	out;

	// thin slab: closest to bottom edge (dist 13.0236 > 13), moving strictly away; top edge is also within reach
	box_brush (&b, slab_mins, slab_maxs, -1);
	TEST_ASSERT (clip (&b, slab_start, slab_end, 13, &out));
	TEST_CHECK (!out.hit && out.fraction == 1);
	TEST_MSG ("hit %d at %.9g, normal (%.9g %.9g %.9g)", out.hit, out.fraction, out.plane.normal[0],
		out.plane.normal[1], out.plane.normal[2]);
	check_ends (&out, true, true);

	// cube: above the top face (dist 8.02 > 8), moving away from the face and toward the +y edge within reach
	cube_brush (&b);
	TEST_ASSERT (clip (&b, face_start, face_end, 8, &out));
	TEST_CHECK (!out.hit && out.fraction == 1);
	TEST_MSG ("hit %d at %.9g, normal (%.9g %.9g %.9g)", out.hit, out.fraction, out.plane.normal[0],
		out.plane.normal[1], out.plane.normal[2]);
	check_ends (&out, true, true);
}

static void test_clip_overshoot_away (void)
{
	static const vec3_t	start = { 21, 21, 21 }, end = { 26, 26, 26 };
	brush_t		b;
	cmsclip_t	out;

	// inside every moved plane, 8.66 from the corner
	cube_brush (&b);
	TEST_ASSERT (clip (&b, start, end, 8, &out));
	TEST_CHECK (!out.hit);
	check_ends (&out, true, true);
}

static void test_clip_slide_past_edge (void)
{
	static const vec3_t	mins = { -32, -32, -32 }, maxs = { 32, 32, 32 };
	static const vec3_t	start = { 0, 37.671875f, 37.671875f }, end = { 64, 37.671875f, 37.671875f };
	static const vec3_t	diagonal = { 48, 48, 48 }, corner = { 32, 32, 32 };
	brush_t		b;
	cmsclip_t	out;

	// 8.021 from the edge's line, within the reach, moving along it and past the corner at x 32
	box_brush (&b, mins, maxs, -1);
	TEST_ASSERT (clip (&b, start, end, 8, &out));
	TEST_CHECK (!out.hit && out.fraction == 1);
	TEST_MSG ("hit %d at %.9g, normal (%.9g %.9g %.9g)", out.hit, out.fraction, out.plane.normal[0],
		out.plane.normal[1], out.plane.normal[2]);
	check_ends (&out, true, true);

	// the corner met along the diagonal: the centre stops 8 + 1/32 from it
	TEST_ASSERT (clip (&b, diagonal, corner, 8, &out));
	check_hit (&out, 1 - (8 + STOP) / (16 * sqrt (3.0)), TOL, -1);
	check_normal (&out, 1 / sqrt (3.0), 1 / sqrt (3.0), 1 / sqrt (3.0));
	check_ends (&out, true, false);
}

static void test_clip_inside_by_distance (void)
{
	static const vec3_t	start = { 19, 0, 20 }, end = { 19, 0, 40 };
	static const vec3_t	over_start = { 22, 0, 22 }, over_end = { 22, 10, 22 };
	brush_t		b;
	cmsclip_t	out;

	cube_brush (&b);
	TEST_ASSERT (clip (&b, start, end, 8, &out));		// 5 from the top +x edge
	check_ends (&out, false, true);

	TEST_ASSERT (clip (&b, over_start, over_end, 8, &out));	// 8.49 from it, inside the moved planes
	check_ends (&out, true, true);
	TEST_CHECK (!out.hit);
}

static void test_clip_start_is_end (void)
{
	static const vec3_t	out_point = { 22, 0, 22 }, in_point = { 19, 0, 20 };
	brush_t		b;
	cmsclip_t	out;

	cube_brush (&b);
	TEST_ASSERT (clip (&b, out_point, out_point, 8, &out));
	TEST_CHECK (!out.hit);
	check_ends (&out, true, true);

	TEST_ASSERT (clip (&b, in_point, in_point, 8, &out));
	TEST_CHECK (!out.hit);
	check_ends (&out, false, false);
}

static void test_clip_tie (void)
{
	static const vec3_t	start = { 0, 0, 64 }, end = { 0, 0, 0 };
	brush_t		b;
	cmsclip_t	out;

	cube_brush (&b);
	add_plane (&b, 0, 0, 1, 16);
	TEST_ASSERT (clip (&b, start, end, 8, &out));
	check_hit (&out, first_pass (b.planes + 16, 8, start, end), 0, 4);
}

static void test_clip_degenerate_edge (void)
{
	static const vec3_t	start = { 36, 36, 36 }, end = { 16, 16, 16 };
	float		r = (float)(1 / sqrt (3));
	double		reach = 8.0 + STOP;
	brush_t		b;
	cmsclip_t	out;

	cube_brush (&b);
	add_plane (&b, r, r, r, 48 * r);
	TEST_ASSERT (clip (&b, start, end, 8, &out));
	TEST_CHECK (out.face == -1 || out.face == 6);
	check_hit (&out, (20 - reach / sqrt (3)) / 20, TOL, out.face);
	if (out.face == -1)
		check_normal (&out, 1 / sqrt (3), 1 / sqrt (3), 1 / sqrt (3));
}

static void test_clip_radius_extremes (void)
{
	static const vec3_t	start = { 0, 0, 20 }, end = { 0, 0, 0 };
	static const vec3_t	edge_start = { 20, 0, 20 }, edge_end = { 12, 0, 12 };
	static const vec3_t	far_start = { 0, 0, 8000 };
	double		reach = 1.0 / 64 + STOP;
	brush_t		b;
	cmsclip_t	out;

	cube_brush (&b);
	TEST_ASSERT (clip (&b, start, end, 1.0f / 64, &out));
	check_hit (&out, first_pass (b.planes + 16, 1.0f / 64, start, end), 0, 4);

	TEST_ASSERT (clip (&b, edge_start, edge_end, 1.0f / 64, &out));
	check_hit (&out, (4 - reach / sqrt (2)) / 8, TOL, -1);
	check_normal (&out, 1 / sqrt (2), 0, 1 / sqrt (2));

	TEST_ASSERT (clip (&b, far_start, end, 4096, &out));
	check_hit (&out, first_pass (b.planes + 16, 4096, far_start, end), 0, 4);
	check_ends (&out, true, false);
}

static void test_clip_no_winding (void)
{
	static const vec3_t	mins = { -16, -16, -16 }, maxs = { 16, 16, 16 };
	static const vec3_t	start = { 0, 0, 64 }, end = { 0, 0, 0 };
	brush_t		b;
	cmsclip_t	out;

	cube_brush (&b);
	b.planes[3] = 0;			// x <= 0
	b.planes[7] = -16;			// x >= 16
	TEST_CHECK (!clip (&b, start, end, 8, &out));

	b.numsides = 0;
	TEST_CHECK (!clip (&b, start, end, 8, &out));

	box_brush (&b, mins, maxs, 5);
	TEST_CHECK (!clip (&b, start, end, 8, &out));

	layered_brush (&b);
	TEST_CHECK (!clip (&b, start, end, 8, &out));
}

// ---- the segment and the parallelogram ----


// a figure of two corners (a segment) or four (a parallelogram), in doubles, as the closed forms take them
typedef struct
{
	int		count;
	double	corners[12];
} figure_t;

static unsigned int	rng_state;

// a number from 0 to 1, from a fixed sequence
static double rng_unit (void)
{
	rng_state ^= rng_state << 13;
	rng_state ^= rng_state >> 17;
	rng_state ^= rng_state << 5;
	return (rng_state & 0xffffff) / (double)0x1000000;
}

static double rng_range (double lo, double hi)
{
	return lo + (hi - lo) * rng_unit ();
}

static void segment_figure (figure_t *f, const vec3_t a, const vec3_t b)
{
	int		i;

	f->count = 2;
	for (i=0 ; i<3 ; i++)
	{
		f->corners[i] = a[i];
		f->corners[3 + i] = b[i];
	}
}

static void parallelogram_figure (figure_t *f, const vec3_t corner, const vec3_t u, const vec3_t v)
{
	int		i;

	f->count = 4;
	for (i=0 ; i<3 ; i++)
	{
		f->corners[i] = corner[i];
		f->corners[3 + i] = f->corners[i] + u[i];
		f->corners[6 + i] = f->corners[3 + i] + v[i];
		f->corners[9 + i] = f->corners[i] + v[i];
	}
}

// the squared distance from p to the segment a..b, and its nearest point
static double oracle_segment (const double *a, const double *b, const double *p, double *near_pt)
{
	double	e[3], len2 = 0, s = 0, d = 0;
	int		i;

	for (i=0 ; i<3 ; i++)
		len2 += (b[i] - a[i]) * (b[i] - a[i]);
	for (i=0 ; i<3 ; i++)
		s += (p[i] - a[i]) * (b[i] - a[i]);
	s = len2 > 0 ? s / len2 : 0;
	s = s < 0 ? 0 : s > 1 ? 1 : s;
	for (i=0 ; i<3 ; i++)
	{
		e[i] = a[i] + s * (b[i] - a[i]);
		near_pt[i] = e[i];
		d += (p[i] - e[i]) * (p[i] - e[i]);
	}
	return d;
}

// the squared distance from p to the figure and its nearest point: the edges, and the face (by its 2 x 2 system) when
// the foot lies in it
static double oracle_nearest (const figure_t *f, const double *p, double *near_pt)
{
	const double	*corners = f->corners;
	double			best, d, q[3], u[3], v[3], w[3], uu = 0, uv = 0, vv = 0, wu = 0, wv = 0, det, s, t;
	int				i;

	best = oracle_segment (corners, corners + 3, p, near_pt);
	if (f->count == 2)
		return best;
	for (i=1 ; i<4 ; i++)
	{
		d = oracle_segment (corners + 3 * i, corners + 3 * ((i + 1) % 4), p, q);
		if (d < best)
		{
			best = d;
			memcpy (near_pt, q, sizeof (q));
		}
	}
	for (i=0 ; i<3 ; i++)
	{
		u[i] = corners[3 + i] - corners[i];
		v[i] = corners[9 + i] - corners[i];
		w[i] = p[i] - corners[i];
		uu += u[i] * u[i];
		uv += u[i] * v[i];
		vv += v[i] * v[i];
		wu += w[i] * u[i];
		wv += w[i] * v[i];
	}
	det = uu * vv - uv * uv;
	if (det <= 0)
		return best;
	s = (wu * vv - wv * uv) / det;
	t = (wv * uu - wu * uv) / det;
	if (s < 0 || s > 1 || t < 0 || t > 1)
		return best;
	d = 0;
	for (i=0 ; i<3 ; i++)
	{
		q[i] = corners[i] + s * u[i] + t * v[i];
		d += (p[i] - q[i]) * (p[i] - q[i]);
	}
	if (d < best)
	{
		best = d;
		memcpy (near_pt, q, sizeof (q));
	}
	return best;
}

static double oracle_distance (const figure_t *f, const vec3_t start, const vec3_t end, double t, double *near_pt)
{
	double	p[3];
	int		i;

	for (i=0 ; i<3 ; i++)
		p[i] = start[i] + t * ((double)end[i] - start[i]);
	return sqrt (oracle_nearest (f, p, near_pt));
}

// the first time the swept centre comes within reach of the figure, by bisection (the distance is convex along the
// sweep). Returns 1 with the time, the unit normal from the nearest point to the centre and that point; 0 when it never
// comes within reach; -1 when it cannot tell: the start is within reach + 0.05, or the sweep passes within 0.05 of
// touching
static int oracle_sweep (const figure_t *f, const vec3_t start, const vec3_t end, double reach, double *t,
	double *normal, double *near_pt)
{
	double	lo = 0, hi = 1, m1, m2, tm, d, len = 0;
	int		i;

	if (oracle_distance (f, start, end, 0, near_pt) < reach + 0.05)
		return -1;
	for (i=0 ; i<200 ; i++)
	{
		m1 = lo + (hi - lo) / 3;
		m2 = hi - (hi - lo) / 3;
		if (oracle_distance (f, start, end, m1, near_pt) < oracle_distance (f, start, end, m2, near_pt))
			hi = m2;
		else
			lo = m1;
	}
	tm = (lo + hi) / 2;
	d = oracle_distance (f, start, end, tm, near_pt);
	if (fabs (d - reach) < 0.05)
		return -1;
	if (d > reach)
		return 0;
	lo = 0;
	hi = tm;
	for (i=0 ; i<200 ; i++)
	{
		m1 = (lo + hi) / 2;
		if (oracle_distance (f, start, end, m1, near_pt) > reach)
			lo = m1;
		else
			hi = m1;
	}
	*t = hi;
	if (hi > 0.999)
		return -1;
	oracle_distance (f, start, end, hi, near_pt);
	for (i=0 ; i<3 ; i++)
	{
		normal[i] = start[i] + hi * ((double)end[i] - start[i]) - near_pt[i];
		len += normal[i] * normal[i];
	}
	for (i=0 ; i<3 ; i++)
		normal[i] /= sqrt (len);
	return 1;
}

static void make_sweep (cmsweep_t *sweep, const vec3_t start, const vec3_t end, float radius)
{
	VectorCopy (start, sweep->start);
	VectorCopy (end, sweep->end);
	sweep->radius = radius;
	sweep->stop = STOP;
}

static void segment_clip (const vec3_t a, const vec3_t b, const vec3_t start, const vec3_t end, float radius,
	cmsclip_t *out)
{
	cmsweep_t	sweep;

	make_sweep (&sweep, start, end, radius);
	memset (out, 0xcd, sizeof (*out));
	CMS_ClipSegment (&sweep, a, b, out);
}

static void parallelogram_clip (const vec3_t corner, const vec3_t u, const vec3_t v, const vec3_t start,
	const vec3_t end, float radius, cmsclip_t *out)
{
	cmsweep_t	sweep;

	make_sweep (&sweep, start, end, radius);
	memset (out, 0xcd, sizeof (*out));
	CMS_ClipParallelogram (&sweep, corner, u, v, out);
}

// out against the oracle for the figure: the ends' places, and where the oracle can tell, the entry
static int check_oracle (const figure_t *f, const vec3_t start, const vec3_t end, float radius, const cmsclip_t *out)
{
	double	t, normal[3], near_pt[3], d, reach = (double)radius + STOP, plane;
	int		i, answer;

	d = oracle_distance (f, start, end, 0, near_pt);
	if (fabs (d - radius) > 1e-6)
		TEST_CHECK (out->startout == (d > radius));
	d = oracle_distance (f, start, end, 1, near_pt);
	if (fabs (d - radius) > 1e-6)
		TEST_CHECK (out->getout == (d > radius));
	answer = oracle_sweep (f, start, end, reach, &t, normal, near_pt);
	if (answer < 0)
		return 0;
	TEST_CHECK (out->hit == answer);
	TEST_MSG ("hit %d, the oracle's %d", out->hit, answer);
	if (!answer)
	{
		TEST_CHECK (out->fraction == 1 && out->face == -1);
		return 1;
	}
	TEST_CHECK (out->hit && out->face == -1 && fabs (out->fraction - t) <= TOL);
	TEST_MSG ("hit %d face %d at %.9g, expected %.9g", out->hit, out->face, out->fraction, t);
	for (i=0 ; i<3 ; i++)
		TEST_CHECK (fabs (out->plane.normal[i] - normal[i]) <= 1e-4);
	TEST_MSG ("normal (%.6g %.6g %.6g), expected (%.6g %.6g %.6g)", out->plane.normal[0], out->plane.normal[1],
		out->plane.normal[2], normal[0], normal[1], normal[2]);
	plane = normal[0] * near_pt[0] + normal[1] * near_pt[1] + normal[2] * near_pt[2] + radius;
	TEST_CHECK (fabs (out->plane.dist - plane) <= 1e-3);
	TEST_MSG ("plane dist %.9g, expected %.9g", out->plane.dist, plane);
	return 1;
}

static void random_vector (vec3_t v, double lo, double hi)
{
	int		i;

	for (i=0 ; i<3 ; i++)
		v[i] = (float)rng_range (lo, hi);
}

// seeded sweeps of random figures, moved by offset, against the oracle; checks that enough of them hit and enough miss
// to mean something
static void random_sweeps (int parallelogram, const vec3_t offset)
{
	vec3_t		a, b, u, v, start, end;
	figure_t	f;
	cmsclip_t	out;
	float		radius;
	int			i, hits = 0, misses = 0, inside = 0, compared;

	rng_state = parallelogram ? 0x2545f491 : 0x9e3779b9;
	for (i=0 ; i<6000 ; i++)
	{
		random_vector (a, -60, 60);
		random_vector (b, -60, 60);
		random_vector (u, -60, 60);
		random_vector (v, -60, 60);
		random_vector (start, -100, 100);
		random_vector (end, -70, 70);
		radius = (float)rng_range (3, 40);
		VectorAdd (a, offset, a);
		VectorAdd (b, offset, b);
		VectorAdd (start, offset, start);
		VectorAdd (end, offset, end);
		if (parallelogram)
		{
			parallelogram_figure (&f, a, u, v);
			parallelogram_clip (a, u, v, start, end, radius, &out);
		}
		else
		{
			segment_figure (&f, a, b);
			segment_clip (a, b, start, end, radius, &out);
		}
		compared = check_oracle (&f, start, end, radius, &out);
		hits += compared && out.hit;
		misses += compared && !out.hit;
		inside += !out.startout;
	}
	TEST_CHECK (hits >= 300 && misses >= 300 && inside >= 50);
	TEST_MSG ("%d hits, %d misses, %d starts inside", hits, misses, inside);
}

// far from the origin. The offset moves the figure (a segment's ends, a parallelogram's corner) and the sweep's start
// and end; a parallelogram's sides u and v are lengths and stay
static const vec3_t	far_offset = { 4000, -3900, 3800 };

static void test_segment_random (void)
{
	random_sweeps (0, vec3_origin);
	random_sweeps (0, far_offset);
}

static void test_parallelogram_random (void)
{
	random_sweeps (1, vec3_origin);
	random_sweeps (1, far_offset);
}

static const vec3_t	seg_a = { 0, 0, 0 }, seg_b = { 0, 0, 32 };

// a hit on an edge or corner at the given fraction, with the plane's normal and dist
static void check_segment_hit (const cmsclip_t *out, double fraction, double nx, double ny, double nz, double dist)
{
	check_hit (out, fraction, TOL, -1);
	check_normal (out, nx, ny, nz);
	TEST_CHECK (fabs (out->plane.dist - dist) <= 1e-4);
	TEST_MSG ("plane dist %.9g, expected %.9g", out->plane.dist, dist);
}

static void test_segment_cases (void)
{
	static const vec3_t	head_on[2] = { { -40, 0, 16 }, { 40, 0, 16 } };
	static const vec3_t	glancing[2] = { { -40, 7, 16 }, { 40, 7, 16 } };
	static const vec3_t	along[2] = { { 0, 0, -40 }, { 0, 0, 60 } };
	static const vec3_t	end_on[2] = { { -40, 0, -4 }, { 40, 0, -4 } };
	static const vec3_t	clear[2] = { { -40, 20, 16 }, { 40, 20, 16 } };
	static const vec3_t	past[2] = { { -40, 0, 50 }, { 40, 0, 50 } };
	cmsclip_t	out;
	double		reach = 8 + STOP, x, c;

	segment_clip (seg_a, seg_b, head_on[0], head_on[1], 8, &out);
	check_segment_hit (&out, (40 - reach) / 80, -1, 0, 0, 8);
	check_ends (&out, true, true);

	// the entry across the cylinder at 7 from its line is where the centre is reach from it
	x = sqrt (reach * reach - 49);
	segment_clip (seg_a, seg_b, glancing[0], glancing[1], 8, &out);
	check_segment_hit (&out, (40 - x) / 80, -x / reach, 7 / reach, 0, 8);
	check_ends (&out, true, true);

	segment_clip (seg_a, seg_b, along[0], along[1], 8, &out);
	check_segment_hit (&out, (40 - reach) / 100, 0, 0, -1, 8);
	check_ends (&out, true, true);

	// through an end: the centre 4 below the end's level meets its ball
	x = sqrt (reach * reach - 16);
	c = -4 / reach;
	segment_clip (seg_a, seg_b, end_on[0], end_on[1], 8, &out);
	check_segment_hit (&out, (40 - x) / 80, -x / reach, 0, c, 8);
	check_ends (&out, true, true);

	segment_clip (seg_a, seg_b, clear[0], clear[1], 8, &out);
	TEST_CHECK (!out.hit && out.fraction == 1 && out.face == -1);
	check_ends (&out, true, true);

	// 18 above the far end: clear of its ball
	segment_clip (seg_a, seg_b, past[0], past[1], 8, &out);
	TEST_CHECK (!out.hit);

	// a start and an end inside the radius: the ends say so
	{
		static const vec3_t	in_a = { 3, 0, 16 }, in_b = { -3, 2, 20 };

		segment_clip (seg_a, seg_b, in_a, in_b, 8, &out);
		check_ends (&out, false, false);
	}
}

static void test_segment_margin (void)
{
	static const vec3_t	short_a = { 0, 0, 0 }, short_b = { 0, 0, 0.8f };
	static const vec3_t	by_cylinder[2] = { { -8.015625f, 0, 16 }, { -4, 0, 16 } };
	static const vec3_t	by_end[2] = { { 4.812f, 0, 38.416f }, { 0, 0, 32 } };
	static const vec3_t	above_end[2] = { { 0, 0, 40.015625f }, { 0, 0, 36 } };
	static const vec3_t	by_short[2] = { { 8.02f, 0, 0.4f }, { 0, 0, 0.4f } };
	static const vec3_t	leaving[2] = { { -8.015625f, 0, 16 }, { -20, 0, 16 } };
	static const vec3_t	along_in[2] = { { 3, 0, 10 }, { 3, 0, 60 } };
	cmsclip_t	out;
	double		d, n[3];

	// beside the cylinder: the normal is the outward one, the fraction below 0, the plane 8 out from the axis
	segment_clip (seg_a, seg_b, by_cylinder[0], by_cylinder[1], 8, &out);
	check_segment_hit (&out, (8.015625 - (8 + STOP)) / 4.015625, -1, 0, 0, 8);
	TEST_CHECK (out.fraction < 0);
	check_ends (&out, true, false);

	// beside an end: the normal from the end's centre, the plane 8 out from it
	d = sqrt (4.812 * 4.812 + 6.416 * 6.416);
	TEST_CHECK (d > 8 && d < 8 + STOP);
	n[0] = 4.812 / d;
	n[2] = 6.416 / d;
	segment_clip (seg_a, seg_b, by_end[0], by_end[1], 8, &out);
	TEST_CHECK (out.hit && out.fraction < 0 && out.face == -1);
	check_normal (&out, n[0], 0, n[2]);
	TEST_CHECK (fabs (out.plane.dist - (32 * n[2] + 8)) <= 1e-4);
	TEST_MSG ("plane dist %.9g, expected %.9g", out.plane.dist, 32 * n[2] + 8);
	check_ends (&out, true, false);

	segment_clip (seg_a, seg_b, above_end[0], above_end[1], 8, &out);
	TEST_CHECK (out.hit && out.fraction < 0);
	check_normal (&out, 0, 0, 1);

	// within the reach of the end's ball and of the cylinder: the cylinder is the nearest, so its normal
	segment_clip (short_a, short_b, by_short[0], by_short[1], 8, &out);
	TEST_CHECK (out.hit && out.fraction < 0 && out.face == -1);
	check_normal (&out, 1, 0, 0);
	check_ends (&out, true, false);

	// the same start moving away does not hit
	segment_clip (seg_a, seg_b, leaving[0], leaving[1], 8, &out);
	TEST_CHECK (!out.hit && out.fraction == 1);
	check_ends (&out, true, true);

	// inside the radius, moving along the axis past the end's ball: the ball's entry is not one
	segment_clip (seg_a, seg_b, along_in[0], along_in[1], 8, &out);
	TEST_CHECK (!out.hit && out.fraction == 1);
	check_ends (&out, false, true);
}

static int same_clip (const cmsclip_t *x, const cmsclip_t *y)
{
	return x->startout == y->startout && x->getout == y->getout && x->hit == y->hit && x->fraction == y->fraction
		&& x->face == y->face && x->plane.normal[0] == y->plane.normal[0] && x->plane.normal[1] == y->plane.normal[1]
		&& x->plane.normal[2] == y->plane.normal[2] && x->plane.dist == y->plane.dist && x->plane.type == y->plane.type
		&& x->plane.signbits == y->plane.signbits;
}

static void test_segment_short (void)
{
	static const vec3_t	start = { -40, 3, 5 }, end = { 40, 1, 7 }, a = { 0, 0, 5 };
	static const vec3_t	same = { 0, 0, 5 }, close = { 0.0005f, 0, 5 }, apart = { 0.002f, 0, 5 };
	cmsweep_t	sweep;
	cmsclip_t	ball, out;

	make_sweep (&sweep, start, end, 8);
	CMS_ClipBall (&sweep, a, &ball);
	TEST_ASSERT (ball.hit);
	segment_clip (a, same, start, end, 8, &out);
	TEST_CHECK (same_clip (&out, &ball));
	segment_clip (a, close, start, end, 8, &out);
	TEST_CHECK (same_clip (&out, &ball));
	segment_clip (close, a, start, end, 8, &out);
	TEST_CHECK (out.hit && fabs (out.fraction - ball.fraction) < 1e-4);

	// ends 0.002 apart: the segment's own answer, within 1e-4 of the ball's
	segment_clip (a, apart, start, end, 8, &out);
	TEST_CHECK (out.hit && fabs (out.fraction - ball.fraction) < 1e-4);
	TEST_MSG ("%.9g and %.9g", out.fraction, ball.fraction);
	TEST_CHECK (fabs (out.plane.normal[0] - ball.plane.normal[0]) < 1e-3);
}

static const vec3_t	par_corner = { 0, 0, 0 }, par_u = { 32, 0, 0 }, par_v = { 0, 32, 0 };

static void test_parallelogram_cases (void)
{
	static const vec3_t	down[2] = { { 16, 16, 40 }, { 16, 16, -40 } };
	static const vec3_t	up[2] = { { 16, 16, -40 }, { 16, 16, 40 } };
	static const vec3_t	edge[2] = { { -40, 16, 0 }, { 60, 16, 0 } };
	static const vec3_t	corner[2] = { { -30, -30, 0 }, { 30, 30, 0 } };
	static const vec3_t	beside[2] = { { -40, 16, 20 }, { 40, 16, 20 } };
	cmsclip_t	out;
	double		reach = 8 + STOP, r2 = sqrt (0.5);

	parallelogram_clip (par_corner, par_u, par_v, down[0], down[1], 8, &out);
	check_segment_hit (&out, (40 - reach) / 80, 0, 0, 1, 8);
	check_ends (&out, true, true);
	parallelogram_clip (par_corner, par_u, par_v, up[0], up[1], 8, &out);
	check_segment_hit (&out, (40 - reach) / 80, 0, 0, -1, 8);
	check_ends (&out, true, true);

	parallelogram_clip (par_corner, par_u, par_v, edge[0], edge[1], 8, &out);
	check_segment_hit (&out, (40 - reach) / 100, -1, 0, 0, 8);
	check_ends (&out, true, true);

	parallelogram_clip (par_corner, par_u, par_v, corner[0], corner[1], 8, &out);
	check_segment_hit (&out, (sqrt (1800) - reach) / (2 * sqrt (1800)), -r2, -r2, 0, 8);

	parallelogram_clip (par_corner, par_u, par_v, beside[0], beside[1], 8, &out);
	TEST_CHECK (!out.hit && out.fraction == 1);
	check_ends (&out, true, true);
}

static void test_parallelogram_margin (void)
{
	static const vec3_t	above[2] = { { 16, 16, 8.015625f }, { 16, 16, 0 } };
	static const vec3_t	near_edge[2] = { { 0.1f, 16, 8.015625f }, { 0.1f, 16, 0 } };
	static const vec3_t	by_edge[2] = { { -8.015625f, 16, 0 }, { -2, 16, 0 } };
	static const vec3_t	by_corner[2] = { { -5.67f, -5.67f, 0 }, { -1, -1, 0 } };
	static const vec3_t	leaving[2] = { { 16, 16, 8.015625f }, { 16, 16, 20 } };
	static const vec3_t	slab[2] = { { 16, 16, 4 }, { 60, 16, 4 } };
	static const vec3_t	by_edge_near_corner[2] = { { -8.02f, 0.2f, 0 }, { -2, 0.2f, 0 } };
	static const vec3_t	inside[2] = { { 16, 16, 4 }, { 16, 16, 0 } };
	static const vec3_t	inside_below[2] = { { 16, 16, -4 }, { 16, 16, 0 } };
	static const vec3_t	inside_leaving[2] = { { 16, 16, 4 }, { 16, 16, 20 } };
	cmsclip_t	out;
	double		d;

	// above the face: the face is the nearest feature
	parallelogram_clip (par_corner, par_u, par_v, above[0], above[1], 8, &out);
	TEST_CHECK (out.hit && out.fraction < 0 && out.face == -1);
	check_normal (&out, 0, 0, 1);
	TEST_CHECK (fabs (out.plane.dist - 8) <= 1e-4);
	check_ends (&out, true, false);

	// inside the radius above the face, moving down: the face's hit, as a ball's would be
	parallelogram_clip (par_corner, par_u, par_v, inside[0], inside[1], 8, &out);
	check_segment_hit (&out, (4 - 8 - STOP) / 4, 0, 0, 1, 8);
	check_ends (&out, false, false);
	parallelogram_clip (par_corner, par_u, par_v, inside_below[0], inside_below[1], 8, &out);
	check_segment_hit (&out, (4 - 8 - STOP) / 4, 0, 0, -1, 8);
	check_ends (&out, false, false);

	// inside the radius, moving away from the face: no hit
	parallelogram_clip (par_corner, par_u, par_v, inside_leaving[0], inside_leaving[1], 8, &out);
	TEST_CHECK (!out.hit && out.fraction == 1);
	check_ends (&out, false, true);

	// above the face and within the reach of its edge: still the face's normal, not the edge's
	parallelogram_clip (par_corner, par_u, par_v, near_edge[0], near_edge[1], 8, &out);
	TEST_CHECK (out.hit && out.fraction < 0);
	check_normal (&out, 0, 0, 1);

	// beside the edge, the face not under it
	parallelogram_clip (par_corner, par_u, par_v, by_edge[0], by_edge[1], 8, &out);
	TEST_CHECK (out.hit && out.fraction < 0);
	check_normal (&out, -1, 0, 0);
	TEST_CHECK (fabs (out.plane.dist - 8) <= 1e-4);
	check_ends (&out, true, false);

	// within the reach of the corner's ball (8.0225) but nearer the edge (8.02): the edge's normal
	parallelogram_clip (par_corner, par_u, par_v, by_edge_near_corner[0], by_edge_near_corner[1], 8, &out);
	TEST_CHECK (out.hit && out.fraction < 0);
	check_normal (&out, -1, 0, 0);

	// beside the corner: the ball's normal, from the corner
	d = sqrt (2 * 5.67 * 5.67);
	parallelogram_clip (par_corner, par_u, par_v, by_corner[0], by_corner[1], 8, &out);
	TEST_CHECK (d > 8 && d < 8.03125);
	TEST_CHECK (out.hit && out.fraction < 0);
	check_normal (&out, -5.67 / d, -5.67 / d, 0);

	parallelogram_clip (par_corner, par_u, par_v, leaving[0], leaving[1], 8, &out);
	TEST_CHECK (!out.hit && out.fraction == 1);

	// inside the radius, moving out past an edge: the edge's entry is not one
	parallelogram_clip (par_corner, par_u, par_v, slab[0], slab[1], 8, &out);
	TEST_CHECK (!out.hit && out.fraction == 1);
	check_ends (&out, false, true);
}

// whether a parallelogram side is no longer than CMH_EPSILON, the length below which the clip leaves it out
static qboolean short_side (const vec3_t side)
{
	return (double)side[0] * side[0] + (double)side[1] * side[1] + (double)side[2] * side[2]
		<= CMH_EPSILON * CMH_EPSILON;
}

// sweeps through one narrow or degenerate parallelogram's first corner from seeded directions: the oracle's answer
// where it can tell, and no NaN; hits counts those that hit. The oracle is given the figure the clip answers for: with
// a short side, the segment along the other side, and with both short, the corner
static void narrow_sweeps (const vec3_t u, const vec3_t v, int *hits)
{
	vec3_t		corner = { 3, -2, 1 };
	vec3_t		start, end, dir, other_end;
	figure_t	f;
	cmsclip_t	out;
	int			i, j;

	if (short_side (u) && short_side (v))
		segment_figure (&f, corner, corner);
	else if (short_side (u) || short_side (v))
	{
		const float	*along = short_side (u) ? v : u;

		VectorAdd (corner, along, other_end);
		segment_figure (&f, corner, other_end);
	}
	else
		parallelogram_figure (&f, corner, u, v);
	for (i=0 ; i<300 ; i++)
	{
		VectorSet (dir, (float)rng_range (-1, 1), (float)rng_range (-1, 1), (float)rng_range (-1, 1));
		VectorNormalize (dir);
		VectorMA (corner, 30, dir, start);
		VectorMA (corner, -30, dir, end);
		start[0] += (float)rng_range (-0.5, 0.5);
		parallelogram_clip (corner, u, v, start, end, 8, &out);
		TEST_CHECK (out.fraction == out.fraction && out.plane.dist == out.plane.dist);
		for (j=0 ; j<3 ; j++)
			TEST_CHECK (out.plane.normal[j] == out.plane.normal[j]);
		check_oracle (&f, start, end, 8, &out);
		*hits += out.hit;
	}
}

static void test_parallelogram_narrow (void)
{
	static const float	eps = 1.0f / 1024;
	static const vec3_t	long_u = { 1000, 0, 0 }, short_u = { 0.01f, 0, 0 }, zero = { 0, 0, 0 };
	vec3_t		v, sheared;
	int			i, hits;
	float		widths[2] = { 0.9f * eps, 1.1f * eps };

	rng_state = 0x1234567;
	for (i=0 ; i<2 ; i++)
	{
		hits = 0;
		VectorSet (v, 0, widths[i], 0);
		narrow_sweeps (long_u, v, &hits);
		VectorSet (sheared, 1000, widths[i], 0);
		narrow_sweeps (long_u, sheared, &hits);
		VectorSet (v, 0, widths[i], 0);
		narrow_sweeps (v, long_u, &hits);
		TEST_CHECK (hits > 50);
		TEST_MSG ("long, width %g: %d hits", widths[i], hits);

		hits = 0;
		VectorSet (v, 0, widths[i], 0);
		narrow_sweeps (short_u, v, &hits);
		VectorSet (v, 0, widths[i] * 0.01f, 0);
		narrow_sweeps (short_u, v, &hits);
		TEST_CHECK (hits > 10);
		TEST_MSG ("short, width %g: %d hits", widths[i], hits);
	}

	// a side of 0.0005: a start in the stop margin below the two near corners, between them, is hit. The clip answers
	// for the segment along the long side, so the normal points from the first corner to the start
	{
		static const vec3_t	tiny_u = { 0.0005f, 0, 0 }, tall_v = { 0, 0, 10 };
		static const vec3_t	below[2] = { { 0.00025f, 0, -8.02f }, { 0.00025f, 0, -4 } };
		cmsclip_t			out;

		parallelogram_clip (par_corner, tiny_u, tall_v, below[0], below[1], 8, &out);
		TEST_CHECK (out.hit && out.fraction < 0);
		check_normal (&out, 0.00025f / 8.02f, 0, -1);
	}

	// u and v along one line, one of them zero, and both zero
	hits = 0;
	VectorSet (v, 16, 0, 0);
	narrow_sweeps (par_u, v, &hits);
	narrow_sweeps (par_u, zero, &hits);
	narrow_sweeps (zero, par_v, &hits);
	narrow_sweeps (zero, zero, &hits);
	TEST_CHECK (hits > 50);
}

TEST_LIST = {
	{ "scratch_doubles", test_scratch_doubles },
	{ "hull_cube", test_hull_cube },
	{ "hull_bevels", test_hull_bevels },
	{ "hull_refused", test_hull_refused },
	{ "hull_no_volume", test_hull_no_volume },
	{ "hull_open", test_hull_open },
	{ "hull_too_many", test_hull_too_many },
	{ "hull_plane", test_hull_plane },
	{ "inside_skip", test_inside_skip },
	{ "clip_face", test_clip_face },
	{ "clip_face_behind", test_clip_face_behind },
	{ "clip_edge_axial", test_clip_edge_axial },
	{ "clip_corner_diagonal", test_clip_corner_diagonal },
	{ "clip_edge_skew", test_clip_edge_skew },
	{ "clip_head", test_clip_head },
	{ "clip_grazing", test_clip_grazing },
	{ "clip_leaving", test_clip_leaving },
	{ "clip_line_off_edge", test_clip_line_off_edge },
	{ "clip_corner_not_nearest", test_clip_corner_not_nearest },
	{ "clip_edge_not_nearest", test_clip_edge_not_nearest },
	{ "clip_overshoot_away", test_clip_overshoot_away },
	{ "clip_slide_past_edge", test_clip_slide_past_edge },
	{ "clip_inside_by_distance", test_clip_inside_by_distance },
	{ "clip_start_is_end", test_clip_start_is_end },
	{ "clip_tie", test_clip_tie },
	{ "clip_degenerate_edge", test_clip_degenerate_edge },
	{ "clip_radius_extremes", test_clip_radius_extremes },
	{ "clip_no_winding", test_clip_no_winding },
	{ "segment_random", test_segment_random },
	{ "segment_cases", test_segment_cases },
	{ "segment_margin", test_segment_margin },
	{ "segment_short", test_segment_short },
	{ "parallelogram_random", test_parallelogram_random },
	{ "parallelogram_cases", test_parallelogram_cases },
	{ "parallelogram_margin", test_parallelogram_margin },
	{ "parallelogram_narrow", test_parallelogram_narrow },
	{ NULL, NULL }
};
