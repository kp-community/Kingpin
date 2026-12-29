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
		if (p.normal[i] == 1 || p.normal[i] == -1)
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
	{ NULL, NULL }
};
