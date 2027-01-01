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
// unit tests of an entity's own shape in collision (qcommon/cmodel.c: CM_EntityShapeTrace, CM_EntityShapeBounds,
// CM_ShapeTrace and CMO_EntityAxes; qcommon/cmsphere.c: CMS_ClipBall, CMS_ClipSegment, CMS_ClipParallelogram)
//
// The sweeps are checked against an oracle of the test's own, in double: the entity's frame from the renderer's rotation
// written out as matrices (not from CMO_EntityAxes), and the gap between the mover and the shape followed along the sweep
// (a point or a sphere against a box by its distance in the box's frame; against a ball by the distance between the
// centres; a box against a box by the separating axes; a box against a ball by the ball's distance from the box; a
// capsule by the closest approach of its segment, found along the segment for a box, which is convex), sampled
// in steps of 1/256 and the first contact found by bisection. The engine stops 1/32 unit before the contact, measured
// along its plane's normal, so its fraction is the contact's less 1/32 over the approach speed along that normal. A sweep
// is checked only when the oracle's answer is clear: a start more than 1/4 unit inside or outside, and a miss by more
// than 1/4 unit.
//
// Partitions (what, class, representatives, case):
//
//   frame        the drawn model's rotation      yaw, pitch and roll alone at -90, -30, 30, 90, and together: each axis
//                                                within 1e-6 of the renderer's matrix's column; pitch 30 turns forward
//                                                down, roll 30 raises the right side                    axes_as_drawn
//   CMS_ClipBall from outside                    the closed form's fraction, the plane through the ball's point along
//                                                the normal (type, sign bits)                           clipball
//                start inside, end inside        startout and getout by distance; approaching from inside: a fraction
//                                                below 0; moving away, passing by, not moving: no hit   clipball
//   mover x kind point, upright box, turned box, sphere against a turned box and a ball, 300 random sweeps each (a
//                fixed seed): start inside, a clear miss, a clear hit (fraction, normal against the motion,
//                contents, end point)                                                     sweeps_box, sweeps_ball
//                a point or a sphere against a ball: the closed form's fraction and normal within 1e-5   sweeps_ball
//   contact      a sphere at a turned box's face, edge and corner: the normal along the face's normal, the edge's
//                and the corner's diagonal; a point at a face                             normal_feature
//   contents     a mask with CONTENTS_MONSTER: contents CONTENTS_MONSTER, the null surface; without it: no hit, no
//                start solid                                                             contents
//   touching     a start touching and moving away (not stopped) or in (start solid); moving away; a grazing pass
//                1/2 unit clear (no hit) and 1/2 unit in (a hit); start and end inside (all solid)    touching
//   ball routes  a sphere against a box, and that box swept the other way against the sphere as a ball: the
//                fractions within 1e-5, the normals opposite within 1e-4                  ball_routes
//   bounds       a turned box: its eight corners turned, within 1e-3 and holding them; a ball: its centre turned,
//                plus and minus the radius                                                bounds
//   reject       10,000 random sweeps near and far, every mover, both kinds: the answers with and without the bound
//                reject bit for bit the same                                              reject_same
//   angles 0     a box at angles 0 against CM_TransformedBoxTrace on the same box hull, upright movers: the count of
//                answers that differ, printed (no promise either way)                    angles_zero_against_box_trace
//   timing       64 turned boxes and balls asked about every sweep (the client's entity loop): sweeps that miss them
//                all, and sweeps that reach one, of each mover: the time a trace, printed timing
//   capsule      the five movers (the point, the upright and the turned box, the sphere and a capsule) against
//                capsule targets, and a capsule against box and ball targets, 300 random sweeps each: as the box
//                and ball sweeps; the plane of every hit reaches as far along its normal as the target does, and
//                the mover ends the stop margin in front of it                            sweeps_capsule_*
//                the same movers (point, sphere, capsule) through a map's brush of fourteen sides: its prism,
//                from outside and from inside; its position tests                         sweeps_prism, positions
//                a sweep starting and ending in one place: inside is start solid, a clear miss is not   positions
//                a capsule whose ends meet is the sphere about the first end, as mover and as target; a capsule
//                of radius 0 is its segment as a box of no thickness                      short_segment, radius_zero
//                a segment along a box's edge, along a face's diagonal, at right angles to a face, and turned on
//                the prism: the fraction as the oracle's, and the sphere's clip answers (no fallback)
//                                                                                         degenerate_planes
//                the plane of a hit on a grown face (worked by hand) and on edges and corners
//                                                                                         grown_face, in sweeps
//                the room: the grown brush's side count and scratch near INT32_MAX / 7 sides, and a map with
//                such a brush refused                                                     shape_scratch
//                the bounds of a box, a sphere and a capsule (worked by hand), and of a capsule entity
//                                                                                         bounds_table, bounds_capsule
//                the bound reject on capsule shapes                                       reject_capsule
//                64 capsules beside 64 balls: the time a trace, and the ratio, printed    timing_capsule
//   state        a turned box, a sphere and capsules of radius 8 and 0 through the prism in turn: each answers
//                bit for bit as it did before the others ran                              state_between_traces
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../qcommon/bsplump.h"
#include "../../qcommon/cmobox.h"
#include "../../qcommon/cmsphere.h"

// cmodel.c's calls of the sphere's clip and of the segment's hull, counted: how many were made and how many refused
// (a refusal is the fallback to the moved sides)
static int	clip_calls, clip_refused, separate_calls, separate_refused;
static qboolean counted_clip (const cmsweep_t *sweep, const float *planes, int numsides, double *scratch,
							  cmsclip_t *out);
static int counted_separate (const cmobody_t *body, const float *planes, int numsides, double *scratch, cmhplane_t *out);
#define CMS_Clip			counted_clip
#define CMO_SeparateSegment	counted_separate

// the unit under test, with its static CM_EntityShapeSweep: CM_EntityShapeTrace without its bound reject
#include "../../qcommon/cmodel.c"	// NOLINT(bugprone-suspicious-include): a unit under test, not one of the fakes

#undef CMS_Clip
#undef CMO_SeparateSegment

static qboolean counted_clip (const cmsweep_t *sweep, const float *planes, int numsides, double *scratch,
							  cmsclip_t *out)
{
	qboolean	answered = CMS_Clip (sweep, planes, numsides, scratch, out);

	clip_calls++;
	clip_refused += !answered;
	return answered;
}

static int counted_separate (const cmobody_t *body, const float *planes, int numsides, double *scratch, cmhplane_t *out)
{
	int		count = CMO_SeparateSegment (body, planes, numsides, scratch, out);

	separate_calls++;
	separate_refused += count < 0;
	return count;
}

// the engine services qcommon/cmodel.c calls that fakes.c and fakes_fs.c do not give
void Com_DPrintfArea (int area, char *fmt, ...)
{
}

int Com_ServerState (void)
{
	return 0;
}

float Cvar_VariableValue (char *var_name)
{
	return 0;
}

void FS_Read (void *buffer, int len, FILE *f)
{
}

#define EPS			(1.0 / 32)	// how far before the surface the engine stops a sweep
#define MARGIN		0.25		// the oracle's answer counts only when a start or a miss is this far from contact
#define STEPS		256			// the oracle's samples along a sweep
#define ALL_MASK	(-1)

// ---- the map: the trace answers nothing hit while no map is loaded ----

// the smallest map: one zero plane, one brush, two leaves (solid, empty) under one node, one model
static void load_map (void)
{
	static qboolean	loaded;
	static const int	lumps[] = { LUMP_TEXINFO, LUMP_PLANES, LUMP_BRUSHES, LUMP_LEAFBRUSHES, LUMP_AREAS, LUMP_LEAFS,
						LUMP_LEAFS, LUMP_NODES, LUMP_MODELS };
	dheader_t	header;
	byte		*file;
	int			i, at = (int)sizeof (header), size, value;
	unsigned	checksum;
	short		cluster = -1;

	if (loaded)
		return;
	Fake_Reset ();
	memset (&header, 0, sizeof (header));
	header.ident = IDBSPHEADER;
	header.version = BSPVERSION;
	for (i = 0; i < (int)(sizeof (lumps) / sizeof (lumps[0])); i++)
		header.lumps[lumps[i]].filelen += BSP_RecordSize (BSP_IBSP, lumps[i]);
	for (i = 0; i < HEADER_LUMPS; i++)
	{
		header.lumps[i].fileofs = at;
		at += header.lumps[i].filelen;
	}
	file = calloc (1, at);
	TEST_ASSERT (file != NULL);
	memcpy (file, &header, sizeof (header));

	size = BSP_RecordSize (BSP_IBSP, LUMP_LEAFS);
	value = CONTENTS_SOLID;
	memcpy (file + header.lumps[LUMP_LEAFS].fileofs + offsetof (dleaf_t, contents), &value, 4);
	memcpy (file + header.lumps[LUMP_LEAFS].fileofs + offsetof (dleaf_t, cluster), &cluster, 2);
	memcpy (file + header.lumps[LUMP_LEAFS].fileofs + size + offsetof (dleaf_t, cluster), &cluster, 2);
	value = -1;
	memcpy (file + header.lumps[LUMP_NODES].fileofs + offsetof (dnode_t, children), &value, 4);
	value = -2;
	memcpy (file + header.lumps[LUMP_NODES].fileofs + offsetof (dnode_t, children) + 4, &value, 4);

	FakeFS_Add ("maps/shape.bsp", file, at, false);
	free (file);
	CM_LoadMap ("maps/shape.bsp", false, &checksum);
	loaded = true;
}

// ---- numbers ----

static unsigned	rng_state;

static void rng_seed (unsigned seed)
{
	rng_state = seed;
}

static float rand_range (float lo, float hi)
{
	rng_state ^= rng_state << 13;
	rng_state ^= rng_state >> 17;
	rng_state ^= rng_state << 5;
	return lo + (hi - lo) * (float)((rng_state >> 8) / 16777216.0);
}

// v rounded to the nearest 1/8 unit, the grid a shape's lengths are stored on
static float eighth (float v)
{
	return floorf (v * 8 + 0.5f) / 8;
}

static double ddot (const double *a, const double *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static double dlen (const double *a)
{
	return sqrt (ddot (a, a));
}

static double seconds (void)
{
	struct timespec	ts;

	timespec_get (&ts, TIME_UTC);
	return ts.tv_sec + ts.tv_nsec * 1e-9;
}

// ---- the frame as the renderer draws a model ----

// m times glRotatef's rotation by deg about the unit axis (x, y, z): OpenGL multiplies each rotation on from the right
static void gl_rotate (double m[3][3], double deg, double x, double y, double z)
{
	double	a = deg * M_PI / 180, c = cos (a), s = sin (a), r[3][3], out[3][3];
	int		i, j;

	r[0][0] = x * x * (1 - c) + c;		r[0][1] = x * y * (1 - c) - z * s;	r[0][2] = x * z * (1 - c) + y * s;
	r[1][0] = y * x * (1 - c) + z * s;	r[1][1] = y * y * (1 - c) + c;		r[1][2] = y * z * (1 - c) - x * s;
	r[2][0] = x * z * (1 - c) - y * s;	r[2][1] = y * z * (1 - c) + x * s;	r[2][2] = z * z * (1 - c) + c;
	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
			out[i][j] = m[i][0] * r[0][j] + m[i][1] * r[1][j] + m[i][2] * r[2][j];
	memcpy (m, out, sizeof (out));
}

// the rotation a model is drawn with: the mesh draw (ref_gl/gl_rmdraw.c) negates the pitch around R_RotateForEntity
// (ref_gl/gl_rmain.c), which turns by yaw about z, minus the pitch about y and minus the roll about x; axis[k] is the
// matrix's column k, the model's own axis k in the world
static void drawn_axes (const vec3_t angles, double axis[3][3])
{
	double	m[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
	double	pitch = -angles[PITCH];
	int		i, k;

	gl_rotate (m, angles[YAW], 0, 0, 1);
	gl_rotate (m, -pitch, 0, 1, 0);
	gl_rotate (m, -angles[ROLL], 1, 0, 0);
	for (k = 0; k < 3; k++)
		for (i = 0; i < 3; i++)
			axis[k][i] = m[i][k];
}

// ---- the oracle's shapes ----

// the oracle's shape, in double (the d of the names): a box in the world (a point or a sphere: half 0 and radius) or a
// ball (radius, is_ball)
typedef struct
{
	double		axis[3][3];
	double		centre[3];
	double		half[3];
	double		radius;
	qboolean	is_ball;
	qboolean	is_capsule;		// the segment end[0]..end[1] (in the world; for a mover, from the moving point) and radius
	double		end[2][3];
	qboolean	is_prism;		// the map's brush of fourteen sides (see prism_distance)
	int			contents;		// 0: CONTENTS_MONSTER, an entity's
} dshape_t;

// an entity's shape as the oracle sees it: its axes as the model is drawn, and its centre turned by them into the world
static void oracle_entity (const cmentshape_t *e, const vec3_t origin, const vec3_t angles, dshape_t *out)
{
	double	mid[3];
	int		i, k;

	memset (out, 0, sizeof (*out));
	drawn_axes (angles, out->axis);
	for (k = 0; k < 3; k++)
	{
		mid[k] = (e->mins[k] + e->maxs[k]) / 2.0;
		out->half[k] = (e->maxs[k] - e->mins[k]) / 2.0;
	}
	for (i = 0; i < 3; i++)
		out->centre[i] = origin[i] + mid[0] * out->axis[0][i] + mid[1] * out->axis[1][i] + mid[2] * out->axis[2][i];
	if (e->kind == CM_ENTSHAPE_BALL)
	{
		out->is_ball = true;
		out->radius = out->half[0];
	}
	if (e->kind == CM_ENTSHAPE_CAPSULE)
	{
		out->is_capsule = true;
		out->radius = (e->a[0] < e->b[0] ? e->a[0] : e->b[0]) - e->mins[0];
		for (i = 0; i < 3; i++)
		{
			out->end[0][i] = origin[i] + e->a[0] * out->axis[0][i] + e->a[1] * out->axis[1][i] + e->a[2] * out->axis[2][i];
			out->end[1][i] = origin[i] + e->b[0] * out->axis[0][i] + e->b[1] * out->axis[1][i] + e->b[2] * out->axis[2][i];
		}
	}
}

// a mover as the engine sweeps it, and as the oracle sees it about its centre at the origin
typedef struct
{
	const char	*name;
	cmobox_t	box;
	cmsegment_t	segment;
	cmshape_t	shape;
	dshape_t	d;
} mover_t;

// the capsule comes after the four movers the box and ball sweeps run: MOVERS of them, and ALL_MOVERS with it
enum { MOVER_POINT, MOVER_UPRIGHT, MOVER_TURNED, MOVER_SPHERE, MOVERS };
enum { MOVER_CAPSULE = MOVERS, ALL_MOVERS };
static const char	*mover_names[ALL_MOVERS] = { "point", "upright box", "turned box", "sphere", "capsule" };

// m is a capsule mover of the ends a and b (offsets from the moving point) and radius
static void capsule_mover (mover_t *m, const vec3_t a, const vec3_t b, float radius)
{
	int		k;

	memset (m, 0, sizeof (*m));
	m->name = mover_names[MOVER_CAPSULE];
	VectorCopy (a, m->segment.a);
	VectorCopy (b, m->segment.b);
	m->shape.radius = m->d.radius = radius;
	m->shape.segment = &m->segment;
	m->d.is_capsule = true;
	for (k = 0; k < 3; k++)
	{
		m->d.axis[k][k] = 1;
		m->d.end[0][k] = a[k];
		m->d.end[1][k] = b[k];
	}
}

static void make_mover (int kind, mover_t *m)
{
	vec3_t	mins, maxs, angles;
	int		i, k;

	memset (m, 0, sizeof (*m));
	m->name = mover_names[kind];
	m->shape.box = NULL;
	if (kind == MOVER_CAPSULE)
	{
		for (k = 0; k < 3; k++)
		{
			mins[k] = eighth (rand_range (-24, 24));		// the ends here
			maxs[k] = eighth (rand_range (-24, 24));
		}
		capsule_mover (m, mins, maxs, eighth (rand_range (2, 16)));
		return;
	}
	if (kind == MOVER_SPHERE)
		m->shape.radius = m->d.radius = eighth (rand_range (2, 24));
	if (kind != MOVER_UPRIGHT && kind != MOVER_TURNED)
	{
		for (k = 0; k < 3; k++)
			m->d.axis[k][k] = 1;
		return;
	}
	for (k = 0; k < 3; k++)
	{
		mins[k] = -eighth (rand_range (2, 24));
		maxs[k] = eighth (rand_range (2, 24));
	}
	CMO_Upright (&m->box, mins, maxs);
	if (kind == MOVER_TURNED)
	{
		VectorSet (angles, rand_range (-180, 180), rand_range (-180, 180), rand_range (-180, 180));
		CMO_EntityAxes (angles, m->box.axis);
	}
	m->shape.box = &m->box;
	for (k = 0; k < 3; k++)
	{
		for (i = 0; i < 3; i++)
			m->d.axis[k][i] = m->box.axis[k][i];
		m->d.half[k] = (maxs[k] - mins[k]) / 2.0;
	}
	// the box's middle from its origin: the oracle's centre is the origin's place plus this
	for (i = 0; i < 3; i++)
		m->d.centre[i] = ((mins[0] + maxs[0]) / 2.0) * m->d.axis[0][i] + ((mins[1] + maxs[1]) / 2.0) * m->d.axis[1][i]
			+ ((mins[2] + maxs[2]) / 2.0) * m->d.axis[2][i];
}

// a random shape: a box of sides 8 to 96 (not centred), a ball of radius 4 to 40 whose centre is off the origin, or a
// capsule of that radius whose ends lie within 24 of the origin on each axis
static void random_entity (int kind, cmentshape_t *e, vec3_t origin, vec3_t angles)
{
	float	r, c;
	int		k;

	e->kind = kind;
	VectorClear (e->a);
	VectorClear (e->b);
	for (k = 0; k < 3; k++)
	{
		origin[k] = rand_range (-32, 32);
		angles[k] = rand_range (-180, 180);
	}
	r = eighth (rand_range (4, 40));
	for (k = 0; k < 3; k++)
	{
		if (kind == CM_ENTSHAPE_CAPSULE)
		{
			e->a[k] = eighth (rand_range (-24, 24));
			e->b[k] = eighth (rand_range (-24, 24));
			e->mins[k] = (e->a[k] < e->b[k] ? e->a[k] : e->b[k]) - r;
			e->maxs[k] = (e->a[k] < e->b[k] ? e->b[k] : e->a[k]) + r;
			continue;
		}
		if (kind == CM_ENTSHAPE_BOX)
		{
			e->mins[k] = -eighth (rand_range (4, 48));
			e->maxs[k] = eighth (rand_range (4, 48));
			continue;
		}
		c = eighth (rand_range (-16, 16));
		e->mins[k] = c - r;
		e->maxs[k] = c + r;
	}
}

// p's signed distance from the box b (in front of its faces: the distance; inside: minus the depth)
static double box_distance (const dshape_t *b, const double *p)
{
	double	d[3], out[3], local, deepest = -1e30;
	int		k;

	for (k = 0; k < 3; k++)
		d[k] = p[k] - b->centre[k];
	for (k = 0; k < 3; k++)
	{
		local = fabs (ddot (d, b->axis[k])) - b->half[k];
		out[k] = local > 0 ? local : 0;
		if (local > deepest)
			deepest = local;
	}
	return deepest > 0 ? dlen (out) : deepest;
}

// the largest separation of two boxes over their fifteen separating axes (below 0: they overlap)
static double box_separation (const dshape_t *a, const dshape_t *b)
{
	double	axes[15][3], d[3], sep, best = -1e30, len;
	int		n = 0, i, j, k;

	for (i = 0; i < 3; i++)
	{
		memcpy (axes[n++], a->axis[i], sizeof (axes[0]));
		memcpy (axes[n++], b->axis[i], sizeof (axes[0]));
	}
	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
		{
			const double	*u = a->axis[i], *v = b->axis[j];

			axes[n][0] = u[1] * v[2] - u[2] * v[1];
			axes[n][1] = u[2] * v[0] - u[0] * v[2];
			axes[n][2] = u[0] * v[1] - u[1] * v[0];
			len = dlen (axes[n]);
			if (len < 1e-6)
				continue;
			for (k = 0; k < 3; k++)
				axes[n][k] /= len;
			n++;
		}
	for (k = 0; k < 3; k++)
		d[k] = b->centre[k] - a->centre[k];
	for (i = 0; i < n; i++)
	{
		sep = fabs (ddot (axes[i], d));
		for (k = 0; k < 3; k++)
			sep -= a->half[k] * fabs (ddot (axes[i], a->axis[k])) + b->half[k] * fabs (ddot (axes[i], b->axis[k]));
		if (sep > best)
			best = sep;
	}
	return best;
}

// ---- the oracle's capsules and the map's prism ----

static double clamp01 (double v)
{
	return v < 0 ? 0 : v > 1 ? 1 : v;
}

// the least distance between the segments p0..p1 and q0..q1 (a point is a segment of no length): the closest points
static double segment_distance (const double *p0, const double *p1, const double *q0, const double *q1)
{
	double	d1[3], d2[3], r[3], c1[3], c2[3], diff[3], a, e, f, c, b, denom, s = 0, t = 0;
	int		k;

	for (k = 0; k < 3; k++)
	{
		d1[k] = p1[k] - p0[k];
		d2[k] = q1[k] - q0[k];
		r[k] = p0[k] - q0[k];
	}
	a = ddot (d1, d1);
	e = ddot (d2, d2);
	f = ddot (d2, r);
	c = ddot (d1, r);
	if (a > 1e-12 && e > 1e-12)
	{
		b = ddot (d1, d2);
		denom = a * e - b * b;
		s = denom > 1e-12 * a * e ? clamp01 ((b * f - c * e) / denom) : 0;
		t = (b * s + f) / e;
		if (t < 0 || t > 1)
		{
			t = clamp01 (t);
			s = clamp01 ((b * t - c) / a);
		}
	}
	else if (a > 1e-12)
		s = clamp01 (-c / a);
	else if (e > 1e-12)
		t = clamp01 (f / e);
	for (k = 0; k < 3; k++)
	{
		c1[k] = p0[k] + s * d1[k];
		c2[k] = q0[k] + t * d2[k];
		diff[k] = c1[k] - c2[k];
	}
	return dlen (diff);
}

// the map's one brush: a prism of twelve sides at 30 degrees, each 40 from the axis, with its top at 40 and its
// bottom at -24
#define PRISM_SIDES		12
#define PRISM_IN		40.0
#define PRISM_TOP		40.0
#define PRISM_BOTTOM	(-24.0)

// the prism as a target, after the entity shapes' kinds in the loops that take every target
enum { TARGET_PRISM = CM_ENTSHAPE_CAPSULE + 1 };

// the signed distance from p to the prism (below 0: inside, the depth to its nearest face). The sides' normals are in
// float as the map has them
static double prism_distance (const dshape_t *prism, const double *p)
{
	double	side, out = -1e30, z, dz, edge, v0[3], v1[3], q[3] = { p[0], p[1], 0 }, near_edge = 1e30;
	double	corner = PRISM_IN / cos (15 * M_PI / 180);
	int		i;

	for (i = 0; i < PRISM_SIDES; i++)
	{
		side = (float)cos (i * 30 * M_PI / 180) * p[0] + (float)sin (i * 30 * M_PI / 180) * p[1] - PRISM_IN;
		out = side > out ? side : out;
	}
	z = p[2];
	dz = PRISM_BOTTOM - z > z - PRISM_TOP ? PRISM_BOTTOM - z : z - PRISM_TOP;
	if (out <= 0 && dz <= 0)
		return out > dz ? out : dz;
	if (out > 0)
		for (i = 0; i < PRISM_SIDES; i++)
		{
			v0[0] = corner * cos ((i * 30 + 15) * M_PI / 180);
			v0[1] = corner * sin ((i * 30 + 15) * M_PI / 180);
			v1[0] = corner * cos ((i * 30 + 45) * M_PI / 180);
			v1[1] = corner * sin ((i * 30 + 45) * M_PI / 180);
			v0[2] = v1[2] = 0;
			edge = segment_distance (v0, v1, q, q);
			near_edge = edge < near_edge ? edge : near_edge;
		}
	else
		near_edge = 0;
	dz = dz > 0 ? dz : 0;
	return sqrt (near_edge * near_edge + dz * dz);
}

// the least over the segment a..b of the distance function (a convex one: a signed distance to a convex shape)
static double least_along (double (*distance) (const dshape_t *shape, const double *p), const dshape_t *shape,
						   const double *a, const double *b)
{
	double	lo = 0, hi = 1, m1, m2, p[3], best, d1, d2;
	int		i, k;

	for (i = 0; i < 100; i++)
	{
		m1 = lo + (hi - lo) / 3;
		m2 = hi - (hi - lo) / 3;
		for (k = 0; k < 3; k++)
			p[k] = a[k] + m1 * (b[k] - a[k]);
		d1 = distance (shape, p);
		for (k = 0; k < 3; k++)
			p[k] = a[k] + m2 * (b[k] - a[k]);
		d2 = distance (shape, p);
		if (d1 < d2)
			hi = m2;
		else
			lo = m1;
	}
	for (k = 0; k < 3; k++)
		p[k] = a[k] + (lo + hi) / 2 * (b[k] - a[k]);
	best = distance (shape, p);
	d1 = distance (shape, a);
	d2 = distance (shape, b);
	best = d1 < best ? d1 : best;
	return d2 < best ? d2 : best;
}

// the gap of a capsule mover with its moving point at p: the least distance from its segment to the target, less the
// radii
static double capsule_gap (const mover_t *m, const dshape_t *target, const double *p)
{
	double	a[3], b[3];
	int		k;

	for (k = 0; k < 3; k++)
	{
		a[k] = p[k] + m->d.end[0][k];
		b[k] = p[k] + m->d.end[1][k];
	}
	if (target->is_capsule)
		return segment_distance (a, b, target->end[0], target->end[1]) - target->radius - m->d.radius;
	if (target->is_ball)
		return segment_distance (a, b, target->centre, target->centre) - target->radius - m->d.radius;
	if (target->is_prism)
		return least_along (prism_distance, target, a, b) - m->d.radius;
	return least_along (box_distance, target, a, b) - m->d.radius;
}

// the gap between the mover with its origin at p and the entity's shape: below 0 they overlap
static double gap (const mover_t *m, const dshape_t *target, const double *p)
{
	dshape_t	at = m->d;
	int			k;

	for (k = 0; k < 3; k++)
		at.centre[k] = p[k] + m->d.centre[k];
	if (m->d.is_capsule)
		return capsule_gap (m, target, p);
	if (!m->shape.box)
	{
		if (target->is_capsule)
			return segment_distance (p, p, target->end[0], target->end[1]) - target->radius - m->d.radius;
		if (target->is_prism)
			return prism_distance (target, p) - m->d.radius;
		if (target->is_ball)
		{
			double	d[3] = { at.centre[0] - target->centre[0], at.centre[1] - target->centre[1],
						at.centre[2] - target->centre[2] };

			return dlen (d) - target->radius - m->d.radius;
		}
		return box_distance (target, at.centre) - m->d.radius;
	}
	if (target->is_capsule)
		return least_along (box_distance, &at, target->end[0], target->end[1]) - target->radius;
	if (target->is_ball)
		return box_distance (&at, target->centre) - target->radius;
	return box_separation (target, &at);
}

// the oracle's answer for a sweep
typedef struct
{
	int		kind;		// INSIDE, MISS, HIT, or UNCLEAR
	double	contact;	// HIT: the fraction where the gap comes down to 0
} verdict_t;

enum { INSIDE, MISS, HIT, UNCLEAR };

static void along (const vec3_t start, const vec3_t end, double t, double *p)
{
	int		k;

	for (k = 0; k < 3; k++)
		p[k] = start[k] + t * ((double)end[k] - start[k]);
}

static verdict_t judge (const mover_t *m, const dshape_t *target, const vec3_t start, const vec3_t end)
{
	verdict_t	v = { UNCLEAR, 1 };
	double		p[3], g, least = 1e30, lo, hi, mid;
	int			i, k, first = 0;

	along (start, end, 0, p);
	g = gap (m, target, p);
	if (g < -MARGIN)
		v.kind = INSIDE;
	if (g < MARGIN)
		return v;
	for (i = 1; i <= STEPS; i++)
	{
		along (start, end, (double)i / STEPS, p);
		g = gap (m, target, p);
		if (g < least)
			least = g;
		if (g <= 0 && !first)
			first = i;
	}
	if (least > MARGIN)
		v.kind = MISS;
	if (least > -MARGIN)
		return v;
	lo = (double)(first - 1) / STEPS;
	hi = (double)first / STEPS;
	for (k = 0; k < 50; k++)
	{
		mid = (lo + hi) / 2;
		along (start, end, mid, p);
		if (gap (m, target, p) <= 0)
			hi = mid;
		else
			lo = mid;
	}
	v.kind = HIT;
	v.contact = hi;
	return v;
}

// counts of the oracle's verdicts over a set of sweeps, and the largest fraction error of the hits
typedef struct
{
	int		counts[4];
	int		grazing;		// hits whose approach along the normal is too slow for the stop's estimate
	double	worst;
} tally_t;

// the engine's answer checked against the oracle's: a start inside is start solid, a miss is fraction 1, a hit is at
// the contact less the stop, its normal against the motion, its contents the shape's, its end point on the sweep
static void check_sweep (const mover_t *m, const dshape_t *target, const vec3_t start, const vec3_t end,
						 const trace_t *tr, tally_t *t)
{
	verdict_t	v = judge (m, target, start, end);
	double		move[3], n[3], speed, want, err, p[3];
	int			k;

	t->counts[v.kind]++;
	if (v.kind == INSIDE)
	{
		TEST_CHECK_ (tr->startsolid, "%s: a start inside is start solid", m->name);
		return;
	}
	if (v.kind == MISS)
	{
		TEST_CHECK_ (tr->fraction == 1 && !tr->startsolid, "%s: a clear miss: fraction %g startsolid %d", m->name,
			tr->fraction, tr->startsolid);
		return;
	}
	if (v.kind != HIT)
		return;
	for (k = 0; k < 3; k++)
	{
		move[k] = (double)end[k] - start[k];
		n[k] = tr->plane.normal[k];
	}
	speed = -ddot (move, n);
	TEST_CHECK_ (!tr->startsolid && tr->fraction < 1, "%s: a clear hit: fraction %g startsolid %d", m->name,
		tr->fraction, tr->startsolid);
	TEST_CHECK_ (fabs (dlen (n) - 1) < 1e-4 && speed > 0, "%s: the normal is a unit against the motion", m->name);
	TEST_CHECK_ (tr->contents == (target->contents ? target->contents : CONTENTS_MONSTER) && tr->surface
		&& !tr->surface->name[0], "%s: the shape's contents", m->name);
	along (start, end, tr->fraction, p);
	for (k = 0; k < 3; k++)
		TEST_CHECK_ (fabs (tr->endpos[k] - p[k]) < 1e-3, "%s: the end point on the sweep", m->name);
	if (speed < 0.2 * dlen (move))
	{
		t->grazing++;
		return;
	}
	want = v.contact - EPS / speed;
	err = fabs (tr->fraction - (want > 0 ? want : 0));
	if (err > t->worst)
		t->worst = err;
	TEST_CHECK_ (err < 1.0 / STEPS, "%s: fraction %.6f, the oracle's %.6f", m->name, tr->fraction, want);
}

// a sweep that passes near the shape: from 60 to 160 units out on a random line to a point near the far side
static void random_sweep (const vec3_t origin, float spread, vec3_t start, vec3_t end)
{
	vec3_t	dir;
	float	from = rand_range (60, 160), to = rand_range (-40, 80);
	int		k;

	VectorSet (dir, rand_range (-1, 1), rand_range (-1, 1), rand_range (-1, 1));
	if (VectorNormalize (dir) == 0)
		VectorSet (dir, 1, 0, 0);
	for (k = 0; k < 3; k++)
	{
		start[k] = origin[k] + from * dir[k] + rand_range (-spread, spread);
		end[k] = origin[k] - to * dir[k] + rand_range (-spread, spread);
	}
}

// how far the target reaches from the entity's origin along the unit normal n: the dist of a plane that touches it
// there
static double target_extent (const dshape_t *t, const vec3_t origin, const double *n)
{
	double	d[3], a, b, reach = 0, best = -1e30, v[3];
	int		i, k;

	if (t->is_prism)
	{
		for (i = 0; i < 2 * PRISM_SIDES; i++)
		{
			v[0] = PRISM_IN / cos (15 * M_PI / 180) * cos (((i % PRISM_SIDES) * 30 + 15) * M_PI / 180);
			v[1] = PRISM_IN / cos (15 * M_PI / 180) * sin (((i % PRISM_SIDES) * 30 + 15) * M_PI / 180);
			v[2] = i < PRISM_SIDES ? PRISM_BOTTOM : PRISM_TOP;
			a = ddot (n, v);
			best = a > best ? a : best;
		}
		return best;
	}
	if (t->is_capsule)
	{
		for (k = 0; k < 3; k++)
		{
			d[k] = t->end[0][k] - origin[k];
			v[k] = t->end[1][k] - origin[k];
		}
		a = ddot (n, d);
		b = ddot (n, v);
		return (a > b ? a : b) + t->radius;
	}
	for (k = 0; k < 3; k++)
		d[k] = t->centre[k] - origin[k];
	if (t->is_ball)
		return ddot (n, d) + t->radius;
	for (k = 0; k < 3; k++)
		reach += t->half[k] * fabs (ddot (n, t->axis[k]));
	return ddot (n, d) + reach;
}

// the least n . x over the mover's points, x measured from its moving point
static double mover_low (const mover_t *m, const double *n)
{
	double	a, b, low = -m->d.radius;
	int		k;

	if (m->d.is_capsule)
	{
		a = ddot (n, m->d.end[0]);
		b = ddot (n, m->d.end[1]);
		return (a < b ? a : b) + low;
	}
	low += ddot (n, m->d.centre);
	for (k = 0; k < 3; k++)
		low -= m->d.half[k] * fabs (ddot (n, m->d.axis[k]));
	return low;
}

// the plane of a hit touches the target: its dist is how far the target reaches along its normal, and at the end point
// the mover's lowest point along the normal lies the stop margin in front of it (nearer when the sweep starts within
// the margin)
static void check_extent (const mover_t *m, const dshape_t *target, const vec3_t origin, const trace_t *tr)
{
	double	n[3], at[3], o[3], gap;
	int		k;

	for (k = 0; k < 3; k++)
	{
		n[k] = tr->plane.normal[k];
		at[k] = tr->endpos[k];
		o[k] = origin[k];
	}
	TEST_CHECK_ (fabs (target_extent (target, origin, n) - tr->plane.dist) < 2e-3, "%s: the plane's dist %.5f, the "
		"target's reach along the normal %.5f", m->name, tr->plane.dist, target_extent (target, origin, n));
	gap = ddot (n, at) + mover_low (m, n) - (ddot (n, o) + tr->plane.dist);
	TEST_CHECK_ (gap < EPS + 2e-3 && (tr->fraction == 0 || gap > EPS - 2e-3),
		"%s: the mover stops %.5f in front of the plane at fraction %.5f", m->name, gap, tr->fraction);
}

static const char *kind_name (int kind)
{
	return kind == CM_ENTSHAPE_BOX ? "box" : kind == CM_ENTSHAPE_BALL ? "ball" : "capsule";
}

// 300 random sweeps (a fixed seed) of each mover from first to last - 1 against shapes of kind. A hit by or at a
// capsule must also have a plane that touches the target
static void sweeps (int kind, unsigned seed, int first, int last)
{
	mover_t			m;
	cmentshape_t	e;
	dshape_t		target;
	vec3_t			origin, angles, start, end;
	trace_t			tr;
	tally_t			t;
	int				mover, i, k;

	load_map ();
	rng_seed (seed);
	for (mover = first; mover < last; mover++)
	{
		memset (&t, 0, sizeof (t));
		for (i = 0; i < 300; i++)
		{
			make_mover (mover, &m);
			random_entity (kind, &e, origin, angles);
			oracle_entity (&e, origin, angles, &target);
			random_sweep (origin, i % 3 == 0 ? 8 : 48, start, end);
			if (i % 10 == 0)
				for (k = 0; k < 3; k++)
					start[k] = (float)target.centre[k] + rand_range (-2, 2);		// inside
			tr = CM_EntityShapeTrace (start, end, &m.shape, &e, origin, angles, ALL_MASK);
			check_sweep (&m, &target, start, end, &tr, &t);
			if ((mover == MOVER_CAPSULE || kind == CM_ENTSHAPE_CAPSULE) && tr.fraction < 1 && !tr.startsolid)
				check_extent (&m, &target, origin, &tr);
		}
		TEST_CHECK_ (t.counts[HIT] >= 40 && t.counts[MISS] >= 20 && t.counts[INSIDE] >= 20,
			"%s: hits %d, misses %d, starts inside %d", m.name, t.counts[HIT], t.counts[MISS], t.counts[INSIDE]);
		printf ("\n  %s against a %s: hits %d (%d grazing, fraction not checked), misses %d, starts inside %d, unclear %d; "
			"the largest fraction error %.2g", m.name, kind_name (kind), t.counts[HIT],
			t.grazing, t.counts[MISS], t.counts[INSIDE], t.counts[UNCLEAR], t.worst);
	}
	printf ("\n");
}

// every mover against turned boxes
static void test_sweeps_box (void)
{
	sweeps (CM_ENTSHAPE_BOX, 0x5eed0001, MOVER_POINT, MOVERS);
}

// every mover against balls; a point or a sphere also against the closed form
static void test_sweeps_ball (void)
{
	mover_t			m;
	cmentshape_t	e;
	dshape_t		target;
	vec3_t			origin, angles, start, end;
	trace_t			tr;
	double			move[3], m0[3], rel[3], a, b, c, reach, t, p[3], n[3], len;
	int				i, k, checked = 0;

	sweeps (CM_ENTSHAPE_BALL, 0x5eed0002, MOVER_POINT, MOVERS);

	rng_seed (0x5eed0003);
	for (i = 0; i < 400; i++)
	{
		make_mover (i % 2 ? MOVER_SPHERE : MOVER_POINT, &m);
		random_entity (CM_ENTSHAPE_BALL, &e, origin, angles);
		oracle_entity (&e, origin, angles, &target);
		random_sweep (origin, 16, start, end);
		tr = CM_EntityShapeTrace (start, end, &m.shape, &e, origin, angles, ALL_MASK);
		for (k = 0; k < 3; k++)
		{
			move[k] = (double)end[k] - start[k];
			m0[k] = start[k] - target.centre[k];
			rel[k] = target.centre[k] - origin[k];
		}
		reach = target.radius + m.d.radius;
		if (ddot (m0, m0) <= reach * reach)
		{
			TEST_CHECK_ (tr.startsolid, "a start within the radii is start solid");
			continue;
		}
		reach += EPS;
		a = ddot (move, move);
		b = ddot (m0, move);
		c = ddot (m0, m0) - reach * reach;
		if (c <= 0)
			continue;		// within the stop of the ball
		t = b < 0 && b * b - a * c >= 0 ? c / (-b + sqrt (b * b - a * c)) : 2;
		if (t > 1)
		{
			TEST_CHECK_ (tr.fraction == 1 && !tr.startsolid, "a sweep that does not reach the ball");
			continue;
		}
		checked++;
		TEST_CHECK_ (fabs (tr.fraction - t) < 1e-5, "a ball's closed form: fraction %.7f, %.7f", tr.fraction, t);
		along (start, end, t, p);
		for (k = 0; k < 3; k++)
			n[k] = p[k] - target.centre[k];
		len = dlen (n);
		for (k = 0; k < 3; k++)
			n[k] /= len;
		for (k = 0; k < 3; k++)
			TEST_CHECK_ (fabs (tr.plane.normal[k] - n[k]) < 1e-5, "a ball's normal from its centre");
		TEST_CHECK_ (fabs (tr.plane.dist - (ddot (n, rel) + target.radius)) < 1e-3, "the plane's dist from the origin");
	}
	TEST_CHECK_ (checked > 100, "%d sweeps reach the ball", checked);
}

// ---- the frame ----

// the frame of angles 0 is the world's
static void test_axes_zero (void)
{
	static const vec3_t	zero = {0, 0, 0};
	vec3_t				axis[3];

	CMO_EntityAxes (zero, axis);
	TEST_CHECK (axis[0][0] == 1 && axis[0][1] == 0 && axis[0][2] == 0);
	TEST_CHECK (axis[1][0] == 0 && axis[1][1] == 1 && axis[1][2] == 0);
	TEST_CHECK (axis[2][0] == 0 && axis[2][1] == 0 && axis[2][2] == 1);
}

// CMO_EntityAxes is the rotation the renderer draws a model with
static void test_axes_as_drawn (void)
{
	static const float	single[] = { -90, -30, 30, 90 };
	static const float	together[][3] = { { 30, 45, 60 }, { -30, 120, -45 }, { 89, -170, 10 }, { -60, 10, 75 },
							{ 15.5f, -33.25f, 170 } };
	vec3_t	angles, axis[3];
	double	want[3][3];
	int		i, j, k, n;

	for (n = 0; n < 3 * 4 + 5; n++)
	{
		VectorClear (angles);
		if (n < 12)
			angles[n / 4] = single[n % 4];
		else
			VectorCopy (together[n - 12], angles);
		CMO_EntityAxes (angles, axis);
		drawn_axes (angles, want);
		for (k = 0; k < 3; k++)
			for (i = 0; i < 3; i++)
				TEST_CHECK_ (fabs (axis[k][i] - want[k][i]) < 1e-6, "angles %g %g %g: axis %d[%d] %.7f, drawn %.7f",
					angles[0], angles[1], angles[2], k, i, axis[k][i], want[k][i]);
		for (j = 0; j < 3; j++)
			TEST_CHECK (fabs (DotProduct (axis[j], axis[j]) - 1) < 1e-6);
	}

	VectorSet (angles, 30, 0, 0);
	CMO_EntityAxes (angles, axis);
	TEST_CHECK_ (axis[0][2] < 0, "positive pitch turns the nose down");
	VectorSet (angles, 0, 0, 30);
	CMO_EntityAxes (angles, axis);
	TEST_CHECK_ (axis[1][2] < 0, "positive roll raises the right side (the left goes down)");
}

// ---- CMS_ClipBall ----

static void clip_ball (float sx, float ex, float y, float radius, cmsclip_t *out)
{
	static const vec3_t	centre = { 0, 0, 0 };
	cmsweep_t			sweep;

	VectorSet (sweep.start, sx, y, 0);
	VectorSet (sweep.end, ex, y, 0);
	sweep.radius = radius;
	sweep.stop = (float)EPS;
	CMS_ClipBall (&sweep, centre, out);
}

static void test_clipball (void)
{
	cmsclip_t	c;

	// from outside along x: the reach is 10 + 1/32 from the centre
	clip_ball (-100, 100, 0, 10, &c);
	TEST_CHECK (c.startout && c.getout && c.hit && c.face == -1);
	TEST_CHECK_ (c.fraction == (float)((100 - 10.03125) / 200), "fraction %.8f", c.fraction);
	TEST_CHECK (c.plane.normal[0] == -1 && c.plane.normal[1] == 0 && c.plane.normal[2] == 0);
	TEST_CHECK_ (c.plane.dist == 10 && c.plane.type == 3 && c.plane.signbits == 1, "dist %g type %d signbits %d",
		c.plane.dist, c.plane.type, c.plane.signbits);
	// from +x: positive axial normal (+1, 0, 0) takes axial type 0 and signbits 0
	clip_ball (100, -100, 0, 10, &c);
	TEST_CHECK (c.hit && c.plane.normal[0] == 1 && c.plane.normal[1] == 0 && c.plane.normal[2] == 0);
	TEST_CHECK_ (c.plane.dist == 10 && c.plane.type == 0 && c.plane.signbits == 0, "dist %g type %d signbits %d",
		c.plane.dist, c.plane.type, c.plane.signbits);

	// off the line: the normal from the centre to the sweep's centre at the contact, not along an axis
	clip_ball (-100, 100, 6, 10, &c);
	TEST_CHECK (c.hit && c.plane.normal[0] < 0 && c.plane.normal[1] > 0 && c.plane.type == 3 && c.plane.signbits == 1);
	TEST_CHECK (fabs (c.plane.dist - 10) < 1e-5);

	// start inside, approaching: the fraction below 0; the end inside: not out
	clip_ball (-5, 5, 0, 10, &c);
	TEST_CHECK (!c.startout && !c.getout && c.hit && c.fraction < 0);
	// start inside, moving away: no hit
	clip_ball (5, 100, 0, 10, &c);
	TEST_CHECK (!c.startout && c.getout && !c.hit && c.fraction == 1);
	// moving away from outside, passing by, not moving: no hit
	clip_ball (20, 100, 0, 10, &c);
	TEST_CHECK (c.startout && c.getout && !c.hit);
	clip_ball (-100, 100, 10.5f, 10, &c);
	TEST_CHECK (!c.hit && c.fraction == 1);
	clip_ball (-50, -50, 0, 10, &c);
	TEST_CHECK (c.startout && !c.hit);
	// stopping short of the ball: no hit
	clip_ball (-100, -20, 0, 10, &c);
	TEST_CHECK (!c.hit && c.fraction == 1);
}

// ---- features, contents, touching ----

static void entity_box (cmentshape_t *e, float x, float y, float z)
{
	e->kind = CM_ENTSHAPE_BOX;
	VectorClear (e->a);
	VectorClear (e->b);
	VectorSet (e->mins, -x, -y, -z);
	VectorSet (e->maxs, x, y, z);
}

static void entity_ball (cmentshape_t *e, float radius)
{
	e->kind = CM_ENTSHAPE_BALL;
	VectorClear (e->a);
	VectorClear (e->b);
	VectorSet (e->mins, -radius, -radius, -radius);
	VectorSet (e->maxs, radius, radius, radius);
}

// a sweep from 100 units out along dir to 10 units past p, a point of the shape given in the world
static trace_t toward (const cmshape_t *mover, const cmentshape_t *e, const vec3_t angles, const double *p,
						const double *dir)
{
	static const vec3_t	origin = { 0, 0, 0 };
	vec3_t				start, end;
	int					k;

	for (k = 0; k < 3; k++)
	{
		start[k] = (float)(p[k] + 100 * dir[k]);
		end[k] = (float)(p[k] - 10 * dir[k]);
	}
	return CM_EntityShapeTrace (start, end, mover, e, origin, angles, ALL_MASK);
}

static void test_normal_feature (void)
{
	static const vec3_t	angles = { 20, 35, 50 };
	static const float	half[3] = { 16, 24, 8 };
	cmentshape_t		e;
	cmshape_t			sphere = { NULL, 4 }, point = { NULL, 0 };
	double				axis[3][3], p[3], dir[3];
	trace_t				tr;
	int					feature, i, k;

	load_map ();
	entity_box (&e, half[0], half[1], half[2]);
	drawn_axes (angles, axis);
	// a face (+x), an edge (+x +y), a corner (+x +y +z): the point on it and the direction out of it
	for (feature = 1; feature <= 3; feature++)
	{
		for (i = 0; i < 3; i++)
		{
			p[i] = 0;
			dir[i] = 0;
			for (k = 0; k < feature; k++)
			{
				p[i] += half[k] * axis[k][i];
				dir[i] += axis[k][i] / sqrt ((double)feature);
			}
		}
		tr = toward (&sphere, &e, angles, p, dir);
		TEST_CHECK_ (tr.fraction < 1 && !tr.startsolid, "feature %d: a hit", feature);
		for (i = 0; i < 3; i++)
			TEST_CHECK_ (fabs (tr.plane.normal[i] - dir[i]) < 1e-4, "feature %d: normal %d %.6f, %.6f", feature, i,
				tr.plane.normal[i], dir[i]);
		TEST_CHECK_ (tr.plane.type >= 3, "feature %d: a turned normal is not axial (type %d)", feature, tr.plane.type);
	}
	// a point at the +x face: the face's normal and its distance from the origin
	for (i = 0; i < 3; i++)
	{
		p[i] = half[0] * axis[0][i];
		dir[i] = axis[0][i];
	}
	tr = toward (&point, &e, angles, p, dir);
	for (i = 0; i < 3; i++)
		TEST_CHECK (fabs (tr.plane.normal[i] - dir[i]) < 1e-5);
	TEST_CHECK (fabs (tr.plane.dist - half[0]) < 1e-4);
}

static void test_contents (void)
{
	static const vec3_t	origin = { 0, 0, 0 }, angles = { 10, 20, 30 };
	static const vec3_t	start = { -100, 1, 2 }, end = { 100, 1, 2 }, inside = { 1, 1, 1 };
	cmentshape_t		box, ball;
	cmshape_t			point = { NULL, 0 };
	const cmentshape_t	*shapes[2] = { &box, &ball };
	trace_t				tr;
	int					i;

	load_map ();
	entity_box (&box, 16, 16, 16);
	entity_ball (&ball, 16);
	for (i = 0; i < 2; i++)
	{
		tr = CM_EntityShapeTrace (start, end, &point, shapes[i], origin, angles, MASK_SHOT);
		TEST_CHECK_ (tr.fraction < 1 && tr.contents == CONTENTS_MONSTER, "kind %d: hit with CONTENTS_MONSTER", i + 1);
		TEST_CHECK (tr.surface && !strcmp (tr.surface->name, ""));
		tr = CM_EntityShapeTrace (start, end, &point, shapes[i], origin, angles, MASK_SOLID);
		TEST_CHECK_ (tr.fraction == 1 && !tr.startsolid && !tr.contents, "kind %d: a mask without it", i + 1);
		tr = CM_EntityShapeTrace (inside, inside, &point, shapes[i], origin, angles, MASK_SOLID);
		TEST_CHECK (!tr.startsolid && !tr.allsolid);
		tr = CM_EntityShapeTrace (inside, inside, &point, shapes[i], origin, angles, MASK_SHOT);
		TEST_CHECK_ (tr.startsolid && tr.allsolid && tr.fraction == 0 && tr.contents == CONTENTS_MONSTER,
			"kind %d: a position test inside", i + 1);
	}
}

static trace_t line (const cmshape_t *mover, const cmentshape_t *e, float sx, float ex, float y)
{
	static const vec3_t	origin = { 0, 0, 0 }, angles = { 0, 0, 0 };
	vec3_t				start, end;

	VectorSet (start, sx, y, 0);
	VectorSet (end, ex, y, 0);
	return CM_EntityShapeTrace (start, end, mover, e, origin, angles, ALL_MASK);
}

// a start touching and moving away or in, moving away, a grazing pass, all solid; a sphere of radius 8 against a ball
// of 16, and a point against a box of half side 16
static void test_touching (void)
{
	cmentshape_t	box, ball;
	cmshape_t		sphere = { NULL, 8 }, point = { NULL, 0 };
	trace_t			tr;

	load_map ();
	entity_ball (&ball, 16);
	entity_box (&box, 16, 16, 16);

	tr = line (&sphere, &ball, 24, 100, 0);
	TEST_CHECK_ (tr.fraction == 1 && !tr.allsolid, "touching, moving away: not stopped");
	tr = line (&sphere, &ball, 24, 0, 0);
	TEST_CHECK_ (tr.startsolid, "touching, moving in: start solid");
	tr = line (&sphere, &ball, 30, 100, 0);
	TEST_CHECK (tr.fraction == 1 && !tr.startsolid);
	tr = line (&sphere, &ball, -100, 100, 24.5f);
	TEST_CHECK_ (tr.fraction == 1 && !tr.startsolid, "a pass 1/2 unit clear");
	tr = line (&sphere, &ball, -100, 100, 23.5f);
	TEST_CHECK_ (tr.fraction < 1 && !tr.startsolid, "a pass 1/2 unit in");
	tr = line (&sphere, &ball, -2, 2, 0);
	TEST_CHECK_ (tr.startsolid && tr.allsolid, "start and end inside: all solid");

	tr = line (&point, &box, 16, 100, 0);
	TEST_CHECK_ (tr.fraction == 1 && !tr.allsolid, "a point on the face, moving away: not stopped");
	tr = line (&point, &box, 16, 0, 0);
	TEST_CHECK (tr.startsolid || tr.fraction == 0);
	tr = line (&point, &box, -100, 100, 16.5f);
	TEST_CHECK_ (tr.fraction == 1 && !tr.startsolid, "a point passing 1/2 unit clear of a face");
	tr = line (&point, &box, -100, 100, 15.5f);
	TEST_CHECK_ (tr.fraction < 1 && !tr.startsolid, "a point passing 1/2 unit inside a face");
	tr = line (&point, &box, -2, 2, 0);
	TEST_CHECK (tr.startsolid && tr.allsolid);
}

// a sphere swept against a box, and the box (as a mover with the entity's axes) swept the other way against the sphere
// held as a ball: the same contact seen from both sides
static void test_ball_routes (void)
{
	static const vec3_t	zero = { 0, 0, 0 };
	cmentshape_t		box, ball;
	cmobox_t			mover;
	cmshape_t			sphere = { NULL, 12 }, moving = { &mover, 0 };
	vec3_t				origin, angles, start, end, back;
	trace_t				a, b;
	int					i, k, hits = 0;

	load_map ();
	rng_seed (0x5eed0004);
	for (i = 0; i < 200; i++)
	{
		random_entity (CM_ENTSHAPE_BOX, &box, origin, angles);
		random_sweep (origin, 24, start, end);
		entity_ball (&ball, 12);
		CMO_EntityAxes (angles, mover.axis);
		VectorCopy (box.mins, mover.mins);
		VectorCopy (box.maxs, mover.maxs);
		for (k = 0; k < 3; k++)
			back[k] = origin[k] - (end[k] - start[k]);
		a = CM_EntityShapeTrace (start, end, &sphere, &box, origin, angles, ALL_MASK);
		b = CM_EntityShapeTrace (origin, back, &moving, &ball, start, zero, ALL_MASK);
		TEST_CHECK_ (a.startsolid == b.startsolid, "sweep %d: start solid on both routes", i);
		if (a.startsolid || a.fraction == 1)
		{
			TEST_CHECK (a.startsolid || b.fraction == 1);
			continue;
		}
		hits++;
		TEST_CHECK_ (fabs (a.fraction - b.fraction) < 1e-5, "sweep %d: fractions %.7f, %.7f", i, a.fraction, b.fraction);
		for (k = 0; k < 3; k++)
			TEST_CHECK_ (fabs (a.plane.normal[k] + b.plane.normal[k]) < 1e-4, "sweep %d: opposite normals", i);
	}
	TEST_CHECK_ (hits > 40, "%d hits", hits);
}

// ---- bounds ----

static void test_bounds (void)
{
	cmentshape_t	e;
	dshape_t		d;
	vec3_t			origin, angles, mins, maxs;
	double			lo, hi, c;
	int				i, j, k, corner, kind;

	rng_seed (0x5eed0005);
	for (i = 0; i < 400; i++)
	{
		kind = i % 2 ? CM_ENTSHAPE_BALL : CM_ENTSHAPE_BOX;
		random_entity (kind, &e, origin, angles);
		oracle_entity (&e, origin, angles, &d);
		CM_EntityShapeBounds (&e, origin, angles, mins, maxs);
		for (k = 0; k < 3; k++)
		{
			lo = 1e30;
			hi = -1e30;
			for (corner = 0; corner < 8; corner++)
			{
				c = d.centre[k];
				if (kind == CM_ENTSHAPE_BALL)
					c += (corner & 1 ? 1 : -1) * d.radius;
				else
					for (j = 0; j < 3; j++)
						c += (corner >> j & 1 ? 1 : -1) * d.half[j] * d.axis[j][k];
				lo = c < lo ? c : lo;
				hi = c > hi ? c : hi;
			}
			TEST_CHECK_ (fabs (mins[k] - lo) < 1e-3 && fabs (maxs[k] - hi) < 1e-3, "kind %d axis %d: %g..%g, %g..%g",
				kind, k, mins[k], maxs[k], lo, hi);
		}
	}
}

// ---- the bound reject ----

static qboolean same_bits (const void *a, const void *b, size_t n)
{
	return !memcmp (a, b, n);
}

// every field of two answers, bit for bit
static qboolean same_trace (const trace_t *a, const trace_t *b)
{
	return a->allsolid == b->allsolid && a->startsolid == b->startsolid
		&& same_bits (&a->fraction, &b->fraction, sizeof (a->fraction))
		&& same_bits (a->endpos, b->endpos, sizeof (a->endpos))
		&& same_bits (a->plane.normal, b->plane.normal, sizeof (a->plane.normal))
		&& same_bits (&a->plane.dist, &b->plane.dist, sizeof (a->plane.dist))
		&& a->plane.type == b->plane.type && a->plane.signbits == b->plane.signbits
		&& a->surface == b->surface && a->contents == b->contents && a->ent == b->ent;
}

// count sweeps, mover i % movers against an entity of kind CM_ENTSHAPE_BOX + i / movers % kinds: each answers the same
// with the bounds reject as without it, and more than 1000 meet the shape
static void reject_sweeps (unsigned seed, int count, int movers, int kinds)
{
	mover_t			m;
	cmentshape_t	e;
	vec3_t			origin, angles, start, end;
	trace_t			with, without;
	int				i, k, differ = 0, hits = 0;

	load_map ();
	rng_seed (seed);
	for (i = 0; i < count; i++)
	{
		make_mover (i % movers, &m);
		random_entity (CM_ENTSHAPE_BOX + i / movers % kinds, &e, origin, angles);
		if (i % 3)
			random_sweep (origin, i % 3 == 1 ? 16 : 96, start, end);
		else
			for (k = 0; k < 3; k++)
			{
				start[k] = rand_range (-600, 600);
				end[k] = i % 6 ? rand_range (-600, 600) : start[k];
			}
		with = CM_EntityShapeTrace (start, end, &m.shape, &e, origin, angles, ALL_MASK);
		without = CM_EntityShapeSweep (start, end, &m.shape, &e, origin, angles, ALL_MASK);
		if (!same_trace (&with, &without))
			differ++;
		if (without.fraction < 1 || without.startsolid)
			hits++;
	}
	TEST_CHECK_ (differ == 0, "%d of %d answers differ with the reject", differ, count);
	TEST_CHECK_ (hits > 1000, "%d sweeps meet the shape", hits);
}

static void test_reject_same (void)
{
	reject_sweeps (0x5eed0006, 10000, MOVERS, 2);
}

// ---- angles 0 against the box trace (reported, not promised) ----

static qboolean same_geometry (const trace_t *a, const trace_t *b)
{
	return a->allsolid == b->allsolid && a->startsolid == b->startsolid && a->fraction == b->fraction
		&& VectorCompare ((float *)a->endpos, (float *)b->endpos) && VectorCompare ((float *)a->plane.normal,
		(float *)b->plane.normal) && a->plane.dist == b->plane.dist && a->contents == b->contents;
}

static void test_angles_zero_against_box_trace (void)
{
	vec3_t			zero = { 0, 0, 0 }, origin, angles, start, end, mins, maxs;
	mover_t			m;
	cmentshape_t	e;
	trace_t			shaped, boxed;
	int				i, head, cases = 0, differ = 0, geometry = 0, hits = 0;

	load_map ();
	rng_seed (0x5eed0007);
	for (i = 0; i < 4000; i++)
	{
		make_mover (i % 2 ? MOVER_UPRIGHT : MOVER_POINT, &m);
		random_entity (CM_ENTSHAPE_BOX, &e, origin, angles);
		random_sweep (origin, 24, start, end);
		shaped = CM_EntityShapeTrace (start, end, &m.shape, &e, origin, zero, ALL_MASK);
		VectorClear (mins);
		VectorClear (maxs);
		if (m.shape.box)
		{
			VectorCopy (m.box.mins, mins);
			VectorCopy (m.box.maxs, maxs);
		}
		head = CM_HeadnodeForBox (e.mins, e.maxs);
		boxed = CM_TransformedBoxTrace (start, end, mins, maxs, head, ALL_MASK, origin, zero);
		cases++;
		hits += boxed.fraction < 1 || boxed.startsolid;
		differ += !same_trace (&shaped, &boxed);
		if (same_geometry (&shaped, &boxed))
			continue;
		if (!geometry++)
			printf ("\n  the first that differs in the geometry: %s from %g %g %g to %g %g %g; as a shape fraction %.9g "
				"startsolid %d allsolid %d normal %g %g %g dist %g; as a box fraction %.9g startsolid %d allsolid %d "
				"normal %g %g %g dist %g", m.name, start[0], start[1], start[2], end[0], end[1], end[2], shaped.fraction,
				shaped.startsolid, shaped.allsolid, shaped.plane.normal[0], shaped.plane.normal[1],
				shaped.plane.normal[2], shaped.plane.dist, boxed.fraction, boxed.startsolid, boxed.allsolid,
				boxed.plane.normal[0], boxed.plane.normal[1], boxed.plane.normal[2], boxed.plane.dist);
	}
	printf ("\n  angles 0 against CM_TransformedBoxTrace: %d sweeps (%d meet the box), %d answers differ in some bit, "
		"%d in the geometry (all but the plane's type and sign bits)\n", cases, hits, differ, geometry);
	TEST_CHECK (cases == 4000);
}

// ---- timing ----

#define TIMED_ENTITIES	64
#define TIMED_SWEEPS	1000

// the cost of the same entities without shapes, as upright boxes (each its box hull, then the box trace through it),
// for a point and a box that miss them all
static void timing_box_hull (vec3_t origin[TIMED_ENTITIES])
{
	vec3_t	start, end, zero = { 0, 0, 0 }, emins = { -16, -16, -24 }, emaxs = { 16, 16, 32 };
	vec3_t	mover[2] = { { -16, -16, -24 }, { 16, 16, 32 } };
	trace_t	tr;
	double	t0, took;
	int		i, j, k, box, met = 0;

	for (box = 0; box < 2; box++)
	{
		t0 = seconds ();
		for (j = 0; j < TIMED_SWEEPS; j++)
		{
			for (k = 0; k < 3; k++)
			{
				start[k] = 256 * (j % 8) - 64;
				end[k] = 256 * (j % 8) + 64;
			}
			start[2] = end[2] = 2000;
			for (i = 0; i < TIMED_ENTITIES; i++)
			{
				tr = CM_TransformedBoxTrace (start, end, box ? mover[0] : zero, box ? mover[1] : zero,
					CM_HeadnodeForBox (emins, emaxs), ALL_MASK, origin[i], zero);
				met += tr.fraction < 1;
			}
		}
		took = seconds () - t0;
		printf ("  %-12s %d upright boxes by their box hulls (no shape): sweeps missing all %.1f ns an entity (%.2f us "
			"a sweep)\n", box ? "upright box" : "point", TIMED_ENTITIES, took * 1e9 / (TIMED_SWEEPS * TIMED_ENTITIES),
			took * 1e6 / TIMED_SWEEPS);
	}
	TEST_CHECK (met == 0);
}

// TIMED_SWEEPS sweeps of m, each against all the entities e: pass 0 high above every entity, pass 1 through entity j's
// origin. *took gets the time; returns how many answers meet a shape
static int timed_pass (const mover_t *m, const cmentshape_t *e, vec3_t origin[TIMED_ENTITIES],
	vec3_t angles[TIMED_ENTITIES], int pass, double *took)
{
	vec3_t	start, end;
	trace_t	tr;
	double	t0 = seconds ();
	int		i, j, k, met = 0;

	for (j = 0; j < TIMED_SWEEPS; j++)
	{
		for (k = 0; k < 3; k++)
		{
			start[k] = pass ? origin[j % TIMED_ENTITIES][k] - 60 : 256 * (j % 8) - 64;
			end[k] = pass ? origin[j % TIMED_ENTITIES][k] + 60 : 256 * (j % 8) + 64;
		}
		if (!pass)
			start[2] = end[2] = 2000;
		for (i = 0; i < TIMED_ENTITIES; i++)
		{
			tr = CM_EntityShapeTrace (start, end, &m->shape, &e[i], origin[i], angles[i], ALL_MASK);
			met += tr.fraction < 1 || tr.startsolid;
		}
	}
	*took = seconds () - t0;
	return met;
}

static void test_timing (void)
{
	cmentshape_t	e[TIMED_ENTITIES];
	vec3_t			origin[TIMED_ENTITIES], angles[TIMED_ENTITIES];
	mover_t			m;
	double			took[2];
	int				i, row, pass, mover, met[2];

	load_map ();
	rng_seed (0x5eed0008);
	for (i = 0; i < TIMED_ENTITIES; i++)
	{
		random_entity (i % 2 ? CM_ENTSHAPE_BALL : CM_ENTSHAPE_BOX, &e[i], origin[i], angles[i]);
		if (i % 2)
			entity_ball (&e[i], (e[i].maxs[0] - e[i].mins[0]) / 2);	// about the origin, which every reaching sweep crosses
		row = i / 8;		// eight rows of eight, 256 units apart
		origin[i][0] += 256 * (i % 8);
		origin[i][1] += 256 * row;
	}
	printf ("\n");
	timing_box_hull (origin);
	for (mover = 0; mover < MOVERS; mover++)
	{
		make_mover (mover, &m);
		for (pass = 0; pass < 2; pass++)
			met[pass] = timed_pass (&m, e, origin, angles, pass, &took[pass]);
		TEST_CHECK (met[0] == 0 && met[1] >= TIMED_SWEEPS);
		printf ("  %-12s %d entities: sweeps missing all %.1f ns an entity (%.2f us a sweep); reaching one %.1f ns an "
			"entity (%.2f us a sweep)\n", m.name, TIMED_ENTITIES,
			took[0] * 1e9 / (TIMED_SWEEPS * TIMED_ENTITIES), took[0] * 1e6 / TIMED_SWEEPS,
			took[1] * 1e9 / (TIMED_SWEEPS * TIMED_ENTITIES), took[1] * 1e6 / TIMED_SWEEPS);
	}
}

// ---- the capsule ----

// side i of the prism's twelve: the unit normal at i * 30 degrees (an exact 0 or 1 where the axis is)
static void prism_normal (int i, float *n)
{
	n[0] = (float)cos (i * 30 * M_PI / 180);
	n[1] = (float)sin (i * 30 * M_PI / 180);
	n[2] = 0;
	if (fabs (n[0]) < 1e-9)
		n[0] = 0;
	if (fabs (n[1]) < 1e-9)
		n[1] = 0;
}

static void put_field (byte *file, const dheader_t *h, int lump, int index, size_t offset, const void *value, size_t size)
{
	memcpy (file + h->lumps[lump].fileofs + (size_t)index * BSP_RecordSize (BSP_IBSP, lump) + offset, value, size);
}

// the map of the capsule's tests: one brush, the prism of fourteen sides (twelve at 30 degrees, a top and a bottom).
// Its three leaves (solid, empty, the one that holds the brush) hang under two nodes
static void load_prism_map (void)
{
	static const struct { int lump, count; }	lumps[] = { { LUMP_TEXINFO, 1 }, { LUMP_PLANES, 14 }, { LUMP_BRUSHSIDES, 14 },
		{ LUMP_BRUSHES, 1 }, { LUMP_LEAFBRUSHES, 1 }, { LUMP_AREAS, 1 }, { LUMP_LEAFS, 3 }, { LUMP_NODES, 2 },
		{ LUMP_MODELS, 1 } };
	dheader_t	header;
	byte		*file;
	float		normal[3], dist;
	int			i, at = (int)sizeof (header), value, type;
	short		cluster = -1;
	unsigned	checksum;
	unsigned short	side;

	Fake_Reset ();
	memset (&header, 0, sizeof (header));
	header.ident = IDBSPHEADER;
	header.version = BSPVERSION;
	for (i = 0; i < (int)(sizeof (lumps) / sizeof (lumps[0])); i++)
		header.lumps[lumps[i].lump].filelen = lumps[i].count * BSP_RecordSize (BSP_IBSP, lumps[i].lump);
	for (i = 0; i < HEADER_LUMPS; i++)
	{
		header.lumps[i].fileofs = at;
		at += header.lumps[i].filelen;
	}
	file = calloc (1, at);
	TEST_ASSERT (file != NULL);
	memcpy (file, &header, sizeof (header));

	for (i = 0; i < 14; i++)
	{
		VectorClear (normal);
		dist = PRISM_IN;
		if (i < PRISM_SIDES)
			prism_normal (i, normal);
		else
		{
			normal[2] = i == 12 ? 1 : -1;
			dist = i == 12 ? (float)PRISM_TOP : (float)-PRISM_BOTTOM;
		}
		type = normal[0] == 1 ? 0 : normal[1] == 1 ? 1 : normal[2] == 1 ? 2 : fabs (normal[2]) == 1 ? 5 : normal[0] == -1 ? 3
			: normal[1] == -1 ? 4 : fabs (normal[0]) > fabs (normal[1]) ? 3 : 4;		// axial only for a plus axis
		put_field (file, &header, LUMP_PLANES, i, offsetof (dplane_t, normal), normal, sizeof (normal));
		put_field (file, &header, LUMP_PLANES, i, offsetof (dplane_t, dist), &dist, sizeof (dist));
		put_field (file, &header, LUMP_PLANES, i, offsetof (dplane_t, type), &type, sizeof (type));
		side = (unsigned short)i;
		put_field (file, &header, LUMP_BRUSHSIDES, i, offsetof (dbrushside_t, planenum), &side, sizeof (side));
	}
	value = 14;
	put_field (file, &header, LUMP_BRUSHES, 0, offsetof (dbrush_t, numsides), &value, sizeof (value));
	value = CONTENTS_SOLID;
	put_field (file, &header, LUMP_BRUSHES, 0, offsetof (dbrush_t, contents), &value, sizeof (value));
	put_field (file, &header, LUMP_LEAFS, 0, offsetof (dleaf_t, contents), &value, sizeof (value));
	put_field (file, &header, LUMP_LEAFS, 2, offsetof (dleaf_t, contents), &value, sizeof (value));
	value = 1;
	put_field (file, &header, LUMP_LEAFS, 2, offsetof (dleaf_t, numleafbrushes), &value, sizeof (value) / 2);
	for (i = 0; i < 3; i++)
		put_field (file, &header, LUMP_LEAFS, i, offsetof (dleaf_t, cluster), &cluster, sizeof (cluster));
	// the first node splits at the +x side (in front: the empty leaf), the second at the bottom (in front: the solid
	// leaf)
	value = -2;
	put_field (file, &header, LUMP_NODES, 0, offsetof (dnode_t, children), &value, 4);
	value = 1;
	put_field (file, &header, LUMP_NODES, 0, offsetof (dnode_t, children) + 4, &value, 4);
	value = 13;
	put_field (file, &header, LUMP_NODES, 1, offsetof (dnode_t, planenum), &value, 4);
	value = -1;
	put_field (file, &header, LUMP_NODES, 1, offsetof (dnode_t, children), &value, 4);
	value = -3;
	put_field (file, &header, LUMP_NODES, 1, offsetof (dnode_t, children) + 4, &value, 4);

	FakeFS_Add ("maps/prism.bsp", file, at, false);
	free (file);
	TEST_ASSERT (CM_LoadMap ("maps/prism.bsp", false, &checksum) != NULL);
}

// the oracle's prism: the map's brush, solid, about nothing in particular (its middle is 8 up)
static void prism_target (dshape_t *out)
{
	int		k;

	memset (out, 0, sizeof (*out));
	for (k = 0; k < 3; k++)
		out->axis[k][k] = 1;
	out->centre[2] = (PRISM_TOP + PRISM_BOTTOM) / 2;
	out->is_prism = true;
	out->contents = CONTENTS_SOLID;
}

static void report_clips (const char *what)
{
	printf ("\n  %s: the sphere's clip answered %d times, refused %d; the segment's hull answered %d, refused %d", what,
		clip_calls - clip_refused, clip_refused, separate_calls - separate_refused, separate_refused);
}

// the five movers against capsules
static void test_sweeps_capsule_target (void)
{
	clip_calls = clip_refused = separate_calls = separate_refused = 0;
	sweeps (CM_ENTSHAPE_CAPSULE, 0x5eed0101, MOVER_POINT, ALL_MOVERS);
	printf ("\n");
}

// a capsule against boxes (the box hull's brush) and balls
static void test_sweeps_capsule_mover (void)
{
	clip_calls = clip_refused = separate_calls = separate_refused = 0;
	sweeps (CM_ENTSHAPE_BOX, 0x5eed0102, MOVER_CAPSULE, ALL_MOVERS);
	report_clips ("a capsule against boxes");
	sweeps (CM_ENTSHAPE_BALL, 0x5eed0103, MOVER_CAPSULE, ALL_MOVERS);
	printf ("\n");
}

// a sweep of mover m through the prism, checked against the oracle, and the plane of a hit
static void prism_sweep (const mover_t *m, const vec3_t start, const vec3_t end, const dshape_t *prism, tally_t *t)
{
	static const vec3_t	origin = { 0, 0, 0 };
	trace_t				tr = CM_ShapeTrace (start, end, &m->shape, 0, MASK_SOLID);

	check_sweep (m, prism, start, end, &tr, t);
	if (tr.fraction < 1 && !tr.startsolid)
		check_extent (m, prism, origin, &tr);
}

// a point, a sphere and a capsule through the map's brush of fourteen sides, from outside and from inside
static void test_sweeps_prism (void)
{
	static const vec3_t	zero = { 0, 0, 0 };
	static const int	movers[3] = { MOVER_POINT, MOVER_SPHERE, MOVER_CAPSULE };
	mover_t				m;
	dshape_t			prism;
	vec3_t				start, end;
	tally_t				t;
	int					which, i, k;

	load_prism_map ();
	prism_target (&prism);
	rng_seed (0x5eed0104);
	clip_calls = clip_refused = separate_calls = separate_refused = 0;
	for (which = 0; which < 3; which++)
	{
		memset (&t, 0, sizeof (t));
		for (i = 0; i < 300; i++)
		{
			make_mover (movers[which], &m);
			random_sweep (zero, i % 3 == 0 ? 8 : 48, start, end);
			if (i % 10 == 0)
				for (k = 0; k < 3; k++)
					start[k] = (float)prism.centre[k] + rand_range (-8, 8);		// inside
			prism_sweep (&m, start, end, &prism, &t);
		}
		TEST_CHECK_ (t.counts[HIT] >= 40 && t.counts[MISS] >= 20 && t.counts[INSIDE] >= 20,
			"%s: hits %d, misses %d, starts inside %d", m.name, t.counts[HIT], t.counts[MISS], t.counts[INSIDE]);
		printf ("\n  %s against the prism: hits %d (%d grazing), misses %d, starts inside %d, unclear %d; the largest "
			"fraction error %.2g", m.name, t.counts[HIT], t.grazing, t.counts[MISS], t.counts[INSIDE], t.counts[UNCLEAR],
			t.worst);
	}
	report_clips ("the prism");
	printf ("\n");
}

// a start that is its end: inside is start solid and all solid, a clear miss is neither
static void test_positions (void)
{
	mover_t				m;
	cmentshape_t		e;
	dshape_t			target;
	vec3_t				origin, angles, p;
	trace_t				tr;
	double				g, at[3];
	int					mover, kind, i, k, inside = 0, outside = 0;

	load_prism_map ();
	rng_seed (0x5eed0105);
	for (mover = MOVER_POINT; mover < ALL_MOVERS; mover++)
		for (kind = CM_ENTSHAPE_BOX; kind <= TARGET_PRISM; kind++)
		{
			if (kind == TARGET_PRISM && (mover == MOVER_UPRIGHT || mover == MOVER_TURNED))
				continue;		// the oracle has no box against the prism
			for (i = 0; i < 150; i++)
			{
				make_mover (mover, &m);
				if (kind == TARGET_PRISM)
				{
					prism_target (&target);
					VectorClear (origin);
				}
				else
				{
					random_entity (kind, &e, origin, angles);
					oracle_entity (&e, origin, angles, &target);
				}
				for (k = 0; k < 3; k++)
					p[k] = (float)target.centre[k] + rand_range (-60, 60);
				for (k = 0; k < 3; k++)
					at[k] = p[k];
				g = gap (&m, &target, at);
				if (fabs (g) < MARGIN)
					continue;
				tr = kind == TARGET_PRISM ? CM_ShapeTrace (p, p, &m.shape, 0, MASK_SOLID)
					: CM_EntityShapeTrace (p, p, &m.shape, &e, origin, angles, ALL_MASK);
				inside += g < 0;
				outside += g > 0;
				TEST_CHECK_ (g < 0 ? tr.startsolid && tr.allsolid && tr.fraction == 0 : !tr.startsolid && !tr.allsolid,
					"%s against kind %d: gap %.3f, startsolid %d allsolid %d", m.name, kind, g, tr.startsolid, tr.allsolid);
			}
		}
	TEST_CHECK_ (inside > 300 && outside > 300, "%d positions inside, %d outside", inside, outside);
}

// two traces that are the same in everything the caller reads, to a tolerance
static void check_close (const trace_t *a, const trace_t *b, const char *what)
{
	int		k;

	TEST_CHECK_ (a->startsolid == b->startsolid && a->allsolid == b->allsolid, "%s: start solid %d, %d", what,
		a->startsolid, b->startsolid);
	TEST_CHECK_ (fabs (a->fraction - b->fraction) < 1e-4, "%s: fraction %.6f, %.6f", what, a->fraction, b->fraction);
	if (a->fraction < 1 && !a->startsolid)
		for (k = 0; k < 3; k++)
			TEST_CHECK_ (fabs (a->plane.normal[k] - b->plane.normal[k]) < 1e-3, "%s: normal %d %.5f, %.5f", what, k,
				a->plane.normal[k], b->plane.normal[k]);
}

// a capsule mover whose ends meet is the sphere about its first end: the map's traces are the sphere's about the moved
// points (bit for bit, the end point the caller's); an entity's are the sphere's to a tolerance
static void test_short_segment (void)
{
	static const vec3_t	zero = { 0, 0, 0 };
	cmsegment_t			seg;
	cmshape_t			capsule = { NULL, 0, &seg }, sphere = { NULL, 0, NULL };
	cmentshape_t		e;
	vec3_t				start, end, from, to, origin, angles;
	trace_t				tr, ref;
	int					i, k, kind, hits = 0, entity_hits = 0;

	load_prism_map ();
	rng_seed (0x5eed0106);
	for (i = 0; i < 400; i++)
	{
		for (k = 0; k < 3; k++)
		{
			seg.a[k] = eighth (rand_range (-20, 20));
			seg.b[k] = seg.a[k];
		}
		if (i % 2)
			seg.b[1] += 0.0005f;			// within CMH_EPSILON
		capsule.radius = sphere.radius = eighth (rand_range (2, 16));
		random_sweep (zero, 24, start, end);
		VectorAdd (start, seg.a, from);
		VectorAdd (end, seg.a, to);
		tr = CM_ShapeTrace (start, end, &capsule, 0, MASK_SOLID);
		ref = CM_ShapeTrace (from, to, &sphere, 0, MASK_SOLID);
		TEST_CHECK_ (tr.fraction == ref.fraction && tr.startsolid == ref.startsolid && tr.allsolid == ref.allsolid
			&& same_bits (tr.plane.normal, ref.plane.normal, sizeof (tr.plane.normal)), "the map: fraction %.8f, %.8f",
			tr.fraction, ref.fraction);
		for (k = 0; k < 3; k++)
			TEST_CHECK_ (tr.endpos[k] == (tr.fraction == 1 ? end[k] : start[k] + tr.fraction * (end[k] - start[k])),
				"the end point is the caller's");
		hits += tr.fraction < 1;

		for (kind = CM_ENTSHAPE_BOX; kind <= CM_ENTSHAPE_CAPSULE; kind++)
		{
			random_entity (kind, &e, origin, angles);
			random_sweep (origin, 24, start, end);
			VectorAdd (start, seg.a, from);
			VectorAdd (end, seg.a, to);
			tr = CM_EntityShapeTrace (start, end, &capsule, &e, origin, angles, ALL_MASK);
			ref = CM_EntityShapeTrace (from, to, &sphere, &e, origin, angles, ALL_MASK);
			check_close (&tr, &ref, kind == CM_ENTSHAPE_BOX ? "a box" : kind == CM_ENTSHAPE_BALL ? "a ball" : "a capsule");
			entity_hits += tr.fraction < 1;
		}
	}
	TEST_CHECK_ (hits > 60 && entity_hits > 200, "%d sweeps meet the prism, %d an entity", hits, entity_hits);
}

// a capsule target whose ends meet is the ball about the first end: every mover's answer is the ball's, bit for bit
static void test_short_target (void)
{
	mover_t			m;
	cmentshape_t	ball, capsule;
	vec3_t			origin, angles, start, end;
	trace_t			a, b;
	int				i, k, mover, differ = 0, hits = 0;

	load_map ();
	rng_seed (0x5eed0107);
	for (i = 0; i < 1500; i++)
	{
		mover = i % ALL_MOVERS;
		make_mover (mover, &m);
		random_entity (CM_ENTSHAPE_BALL, &ball, origin, angles);
		capsule = ball;
		capsule.kind = CM_ENTSHAPE_CAPSULE;
		for (k = 0; k < 3; k++)
		{
			capsule.a[k] = capsule.b[k] = (ball.mins[k] + ball.maxs[k]) / 2;
			if (i % 2 && k == 1)
				capsule.b[k] += 0.0005f;		// within CMH_EPSILON
		}
		random_sweep (origin, 16, start, end);
		a = CM_EntityShapeTrace (start, end, &m.shape, &ball, origin, angles, ALL_MASK);
		b = CM_EntityShapeTrace (start, end, &m.shape, &capsule, origin, angles, ALL_MASK);
		differ += !same_trace (&a, &b);
		hits += a.fraction < 1;
	}
	TEST_CHECK_ (differ == 0 && hits > 100, "%d of 1500 answers differ from the ball's, %d hits", differ, hits);
}

// a capsule of radius 0 against every target: the segment as a box of no thickness, checked by the oracle
static void test_radius_zero (void)
{
	static const vec3_t	zero = { 0, 0, 0 };
	mover_t				m;
	cmentshape_t		e;
	dshape_t			target;
	vec3_t				origin, angles, start, end, a, b;
	trace_t				tr;
	tally_t				t;
	int					kind, i, k;

	load_prism_map ();
	rng_seed (0x5eed0108);
	for (kind = CM_ENTSHAPE_BOX; kind <= TARGET_PRISM; kind++)
	{
		memset (&t, 0, sizeof (t));
		for (i = 0; i < 300; i++)
		{
			for (k = 0; k < 3; k++)
			{
				a[k] = eighth (rand_range (-24, 24));
				b[k] = eighth (rand_range (-24, 24));
			}
			capsule_mover (&m, a, b, 0);
			if (kind == TARGET_PRISM)
			{
				prism_target (&target);
				VectorClear (origin);
			}
			else
			{
				random_entity (kind, &e, origin, angles);
				oracle_entity (&e, origin, angles, &target);
			}
			random_sweep (origin, i % 3 == 0 ? 8 : 48, start, end);
			if (i % 10 == 0)
				for (k = 0; k < 3; k++)
					start[k] = (float)target.centre[k] + rand_range (-2, 2);
			tr = kind == TARGET_PRISM ? CM_ShapeTrace (start, end, &m.shape, 0, MASK_SOLID)
				: CM_EntityShapeTrace (start, end, &m.shape, &e, origin, angles, ALL_MASK);
			check_sweep (&m, &target, start, end, &tr, &t);
			if (tr.fraction < 1 && !tr.startsolid)
				check_extent (&m, &target, kind == TARGET_PRISM ? zero : origin, &tr);
		}
		TEST_CHECK_ (t.counts[HIT] >= 40 && t.counts[MISS] >= 20, "radius 0 against kind %d: hits %d, misses %d", kind,
			t.counts[HIT], t.counts[MISS]);
	}
}

// 40 sweeps of the capsule of radius 3 about a..b at the box of half side 16 about the origin, each checked by the
// oracle; the sphere's clip must answer every one (no fallback to the moved sides)
static void degenerate_sweeps (const char *what, const vec3_t a, const vec3_t b)
{
	mover_t			m;
	cmentshape_t	e;
	dshape_t		target;
	vec3_t			origin = { 0, 0, 0 }, angles = { 0, 0, 0 }, start, end;
	trace_t			tr;
	tally_t			t;
	int				i, k;

	entity_box (&e, 16, 16, 16);
	oracle_entity (&e, origin, angles, &target);
	capsule_mover (&m, a, b, 3);
	memset (&t, 0, sizeof (t));
	clip_calls = clip_refused = separate_calls = separate_refused = 0;
	for (i = 0; i < 40; i++)
	{
		random_sweep (origin, 6, start, end);
		for (k = 0; k < 3; k++)
			end[k] = rand_range (-6, 6);
		tr = CM_EntityShapeTrace (start, end, &m.shape, &e, origin, angles, ALL_MASK);
		check_sweep (&m, &target, start, end, &tr, &t);
		if (tr.fraction < 1 && !tr.startsolid)
			check_extent (&m, &target, origin, &tr);
	}
	TEST_CHECK_ (t.counts[HIT] >= 10, "%s: %d hits", what, t.counts[HIT]);
	TEST_CHECK_ (clip_calls > 0 && clip_refused == 0 && separate_refused == 0,
		"%s: the sphere's clip answered %d times and refused %d, the segment's hull refused %d", what, clip_calls,
		clip_refused, separate_refused);
}

// segments that give the grown brush the same plane twice or a plane of no area: along a box's edge, along a face's
// diagonal, at right angles to a face, along the box's diagonal; and turned segments on the prism
static void test_degenerate_planes (void)
{
	static const struct
	{
		const char	*what;
		vec3_t		a, b;
	} segments[] =
	{
		{ "along an edge", { -10, 0, 0 }, { 10, 0, 0 } },
		{ "along a face's diagonal", { -8, -8, 0 }, { 8, 8, 0 } },
		{ "along the other diagonal", { -8, 0, -8 }, { 8, 0, 8 } },
		{ "at right angles to a face", { 0, 0, -10 }, { 0, 0, 10 } },
		{ "along the box's diagonal", { -6, -6, -6 }, { 6, 6, 6 } }
	};
	static const vec3_t	zero = { 0, 0, 0 };
	mover_t				m;
	dshape_t			prism;
	vec3_t				a, b, start, end;
	tally_t				t;
	int					i, k;

	load_map ();
	rng_seed (0x5eed0109);
	for (i = 0; i < (int)(sizeof(segments) / sizeof(segments[0])); i++)
		degenerate_sweeps (segments[i].what, segments[i].a, segments[i].b);

	load_prism_map ();
	prism_target (&prism);
	memset (&t, 0, sizeof (t));
	clip_calls = clip_refused = separate_calls = separate_refused = 0;
	for (i = 0; i < 80; i++)
	{
		for (k = 0; k < 3; k++)
		{
			a[k] = eighth (rand_range (-24, 24));
			b[k] = eighth (rand_range (-24, 24));
		}
		if (i % 8 == 1)
		{
			VectorSet (a, 0, -12, 0);		// along the first side's face and a top edge
			VectorSet (b, 0, 12, 0);
		}
		if (i % 8 == 2)
		{
			VectorSet (a, 0, 0, -12);		// along the vertical edges
			VectorSet (b, 0, 0, 12);
		}
		if (i % 8 == 3)
		{
			VectorSet (a, -10, -10, 0);		// along a side's diagonal
			VectorSet (b, 10, 10, 0);
		}
		capsule_mover (&m, a, b, eighth (rand_range (2, 8)));
		random_sweep (zero, 6, start, end);
		for (k = 0; k < 3; k++)
			end[k] = rand_range (-6, 6);
		prism_sweep (&m, start, end, &prism, &t);
	}
	TEST_CHECK_ (t.counts[HIT] >= 20, "the prism: %d hits", t.counts[HIT]);
	TEST_CHECK_ (clip_calls > 0 && clip_refused == 0 && separate_refused == 0,
		"the prism: the sphere's clip answered %d times and refused %d, the segment's hull refused %d", clip_calls,
		clip_refused, separate_refused);
}

// the plane of a hit on a face the segment grows and on a corner, worked by hand against the box of half side 16
static void test_grown_face (void)
{
	static const vec3_t	origin = { 0, 0, 0 }, angles = { 0, 0, 0 }, zero = { 0, 0, 0 }, ten = { 10, 10, 10 };
	static const double	root2 = 1.4142135623730951, root3 = 1.7320508075688772;
	cmentshape_t		e;
	mover_t				m;
	trace_t				tr;
	vec3_t				start, end, n;
	double				stop = 1.0 / 32, radius = 2, x, y, d[3];
	int					k;

	load_map ();
	entity_box (&e, 16, 16, 16);

	// the segment from the moving point to 10 along (1, 1, 1), moving along (-1, 1, 0) at the box's edge x 16 y -16:
	// the edge's skew line and the segment lie on a grown face with the normal (1, -1, 0). At the contact the segment's
	// point 5 along it is at x + 5, y + 5 with the sum zero, and the nearest distance is the radius and the stop
	capsule_mover (&m, zero, ten, (float)radius);
	x = (32 + root2 * (radius + stop) - 10) / 2;
	y = x - 32 - root2 * (radius + stop);
	VectorSet (n, (float)(1 / root2), (float)(-1 / root2), 0);
	VectorSet (start, (float)(x + 40 * n[0]), (float)(y + 40 * n[1]), 0);
	VectorSet (end, (float)(x - 10 * n[0]), (float)(y - 10 * n[1]), 0);
	clip_calls = clip_refused = separate_calls = separate_refused = 0;
	tr = CM_EntityShapeTrace (start, end, &m.shape, &e, origin, angles, ALL_MASK);
	TEST_CHECK_ (tr.fraction < 1 && fabs (tr.fraction - 0.8) < 1e-4, "grown face: fraction %.6f, 0.8", tr.fraction);
	for (k = 0; k < 3; k++)
		TEST_CHECK_ (fabs (tr.plane.normal[k] - n[k]) < 1e-4, "grown face: normal %d %.6f, %.6f", k, tr.plane.normal[k], n[k]);
	TEST_CHECK_ (fabs (tr.plane.dist - 32 / root2) < 1e-3, "grown face: dist %.5f, %.5f", tr.plane.dist, 32 / root2);
	TEST_CHECK_ (clip_refused == 0 && separate_refused == 0, "grown face: no fallback");

	// the end b leading to the corner (-16, -16, -16) along (1, 1, 1): the plane touches the corner, whose reach along
	// its normal (-1, -1, -1) over root 3 is 48 over root 3 (the grown brush reaches 30 over root 3 further out)
	for (k = 0; k < 3; k++)
	{
		d[k] = 1 / root3;
		n[k] = (float)(-1 / root3);
		start[k] = (float)(-16 - (radius + stop) * d[k] - 10 - 40 * d[k]);
		end[k] = (float)(-16 - (radius + stop) * d[k] - 10 + 10 * d[k]);
	}
	capsule_mover (&m, zero, ten, (float)radius);
	tr = CM_EntityShapeTrace (start, end, &m.shape, &e, origin, angles, ALL_MASK);
	TEST_CHECK_ (tr.fraction < 1 && fabs (tr.fraction - 0.8) < 1e-4, "corner: fraction %.6f, 0.8", tr.fraction);
	for (k = 0; k < 3; k++)
		TEST_CHECK_ (fabs (tr.plane.normal[k] - n[k]) < 1e-4, "corner: normal %d %.6f, %.6f", k, tr.plane.normal[k], n[k]);
	TEST_CHECK_ (fabs (tr.plane.dist - 48 / root3) < 1e-3, "corner: dist %.5f, %.5f", tr.plane.dist, 48 / root3);
	TEST_CHECK_ (clip_refused == 0 && separate_refused == 0, "corner: no fallback");
}

// CM_ShapeScratch: the grown brush's side count summed in 64 bits and held to an int, and the doubles of scratch for it
static void test_shape_scratch (void)
{
	cmlayout_t	l = { 0, true };
	cbrush_t	huge, few;
	cmbmap_t	map;
	size_t		at[3];
	int			grown, scratch, n;

	scratch = CM_ShapeScratch (6, &grown);
	TEST_CHECK_ (grown == 6 + 2 + 6 * 6 && scratch == CMH_ScratchDoubles (grown), "6 sides: %d, %d doubles", grown, scratch);
	TEST_CHECK (scratch > CMO_ScratchDoubles (6));
	for (n = INT32_MAX / 7 - 2; n <= INT32_MAX / 7 + 2; n++)
	{
		scratch = CM_ShapeScratch (n, &grown);
		TEST_CHECK_ (grown == ((int64_t)n * 7 + 2 > INT_MAX ? INT_MAX : n * 7 + 2) && scratch == CMH_ScratchDoubles (grown),
			"%d sides: %d grown, %d doubles", n, grown, scratch);
	}
	scratch = CM_ShapeScratch (INT32_MAX, &grown);
	TEST_CHECK_ (grown == INT_MAX && scratch == INT32_MAX, "INT32_MAX sides: %d, %d doubles", grown, scratch);

	// a map whose largest brush has so many sides is refused, never a fatal error; one with 14 sides is placed
	memset (&map, 0, sizeof (map));
	memset (&huge, 0, sizeof (huge));
	memset (&few, 0, sizeof (few));
	huge.numsides = INT32_MAX / 7;
	few.numsides = 14;
	map.numbrushes = 1;
	map.brushes = &huge;
	CM_PlaceShapes (&l, &map, at);
	TEST_CHECK_ (!l.fits, "a brush of INT32_MAX / 7 sides is refused");
	l.bytes = 0;
	l.fits = true;
	map.brushes = &few;
	CM_PlaceShapes (&l, &map, at);
	TEST_CHECK (l.fits && at[1] == 0 && at[0] == (size_t)CMH_ScratchDoubles (14 + 2 + 6 * 14) * sizeof (double));
}

// CMO_ShapeBounds, worked by hand
static void test_bounds_table (void)
{
	static const vec3_t	box_mins = { -4, -6, -8 }, box_maxs = { 4, 6, 8 }, yaw90 = { 0, 90, 0 };
	cmobox_t			upright, turned;
	cmsegment_t			slanted = { { 1, 2, 3 }, { -3, 4, -5 } }, meeting = { { 1, 2, 3 }, { 1, 2, 3 } };
	cmshape_t			shapes[6] = { { &upright, 0, NULL }, { &turned, 0, NULL }, { NULL, 5, NULL },
							{ NULL, 2, &slanted }, { NULL, 1, &meeting }, { NULL, 0, &slanted } };
	static const float	want[6][2][3] = {
		{ { -4, -6, -8 }, { 4, 6, 8 } },	// a box
		{ { -6, -4, -8 }, { 6, 4, 8 } },	// the same box turned a quarter about up
		{ { -5, -5, -5 }, { 5, 5, 5 } },	// a sphere
		{ { -5, 0, -7 }, { 3, 6, 5 } },		// a capsule: the ends' lower and higher, less and plus 2
		{ { 0, 1, 2 }, { 2, 3, 4 } },		// a capsule whose ends meet
		{ { -3, 2, -5 }, { 1, 4, 3 } }		// a capsule of radius 0: its segment's box
	};
	vec3_t				mins, maxs;
	int					i, k;

	CMO_Upright (&upright, box_mins, box_maxs);
	CMO_Upright (&turned, box_mins, box_maxs);
	CMO_EntityAxes (yaw90, turned.axis);
	for (i = 0; i < 6; i++)
	{
		CMO_ShapeBounds (&shapes[i], mins, maxs);
		for (k = 0; k < 3; k++)
			TEST_CHECK_ (fabs (mins[k] - want[i][0][k]) < 1e-5 && fabs (maxs[k] - want[i][1][k]) < 1e-5,
				"shape %d axis %d: %g..%g, %g..%g", i, k, mins[k], maxs[k], want[i][0][k], want[i][1][k]);
	}
}

// a capsule entity's bounds: its turned ends, less and plus its radius
static void test_bounds_capsule (void)
{
	cmentshape_t	e;
	dshape_t		d;
	vec3_t			origin, angles, mins, maxs;
	double			lo, hi;
	int				i, k, j;

	rng_seed (0x5eed010a);
	for (i = 0; i < 400; i++)
	{
		random_entity (CM_ENTSHAPE_CAPSULE, &e, origin, angles);
		oracle_entity (&e, origin, angles, &d);
		CM_EntityShapeBounds (&e, origin, angles, mins, maxs);
		for (k = 0; k < 3; k++)
		{
			lo = 1e30;
			hi = -1e30;
			for (j = 0; j < 2; j++)
			{
				lo = d.end[j][k] - d.radius < lo ? d.end[j][k] - d.radius : lo;
				hi = d.end[j][k] + d.radius > hi ? d.end[j][k] + d.radius : hi;
			}
			TEST_CHECK_ (fabs (mins[k] - lo) < 1e-3 && fabs (maxs[k] - hi) < 1e-3, "axis %d: %g..%g, %g..%g", k, mins[k],
				maxs[k], lo, hi);
		}
	}
}

// the bound reject changes no answer for capsules (as movers or as targets), and kinds that are none turn nothing away
static void test_reject_capsule (void)
{
	mover_t			m;
	cmentshape_t	e;
	vec3_t			origin, angles, start, end;

	reject_sweeps (0x5eed010b, 6000, ALL_MOVERS, 3);
	random_entity (CM_ENTSHAPE_BOX, &e, origin, angles);
	make_mover (MOVER_POINT, &m);
	VectorSet (start, -100, 0, 0);
	VectorSet (end, 100, 0, 0);
	VectorClear (origin);
	e.mins[0] = e.mins[1] = e.mins[2] = -50;
	e.maxs[0] = e.maxs[1] = e.maxs[2] = 50;
	e.kind = CM_ENTSHAPE_CAPSULE + 1;
	TEST_CHECK (CM_EntityShapeTrace (start, end, &m.shape, &e, origin, angles, ALL_MASK).fraction == 1);
	e.kind = CM_ENTSHAPE_NONE;
	TEST_CHECK (CM_EntityShapeTrace (start, end, &m.shape, &e, origin, angles, ALL_MASK).fraction == 1);
}

// 64 capsules beside 64 balls, as test_timing times balls and boxes: the time a sweep that reaches one costs per mover,
// and the ratio
static void test_timing_capsule (void)
{
	cmentshape_t	e[2][TIMED_ENTITIES];
	vec3_t			origin[TIMED_ENTITIES], angles[TIMED_ENTITIES];
	mover_t			m;
	double			took[2][2];
	int				i, k, kind, pass, mover, met[2], row;

	load_map ();
	rng_seed (0x5eed010c);
	for (i = 0; i < TIMED_ENTITIES; i++)
	{
		float	r;

		random_entity (CM_ENTSHAPE_CAPSULE, &e[1][i], origin[i], angles[i]);
		r = (e[1][i].a[0] < e[1][i].b[0] ? e[1][i].a[0] : e[1][i].b[0]) - e[1][i].mins[0];
		for (k = 0; k < 3; k++)
		{
			e[1][i].b[k] = -e[1][i].a[k];						// the middle at the origin, which every reaching sweep crosses
			e[1][i].mins[k] = -(fabsf (e[1][i].a[k]) + r);
			e[1][i].maxs[k] = -e[1][i].mins[k];
		}
		entity_ball (&e[0][i], (e[1][i].maxs[0] - e[1][i].mins[0]) / 2);
		row = i / 8;
		origin[i][0] += 256 * (i % 8);
		origin[i][1] += 256 * row;
	}
	printf ("\n");
	for (mover = 0; mover < ALL_MOVERS; mover++)
	{
		make_mover (mover, &m);
		for (kind = 0; kind < 2; kind++)
			for (pass = 0; pass < 2; pass++)
				met[pass] = timed_pass (&m, e[kind], origin, angles, pass, &took[kind][pass]);
		TEST_CHECK_ (met[0] == 0 && met[1] >= TIMED_SWEEPS / 2, "%s: %d, %d sweeps meet a shape", m.name, met[0], met[1]);
		printf ("  %-12s reaching one: a ball %.1f ns, a capsule %.1f ns an entity; capsule over ball %.1f times (missing "
			"all: %.1f)\n", m.name, took[0][1] * 1e9 / (TIMED_SWEEPS * TIMED_ENTITIES),
			took[1][1] * 1e9 / (TIMED_SWEEPS * TIMED_ENTITIES), took[1][1] / took[0][1], took[1][0] / took[0][0]);
	}
}

// the state one shaped trace leaves does not change the next: a turned box, a sphere and capsules of radius 8 and 0
// swept through the prism in turn each answer bit for bit as before
static void test_state_between_traces (void)
{
	static const vec3_t	start = { -120, 3, 8 }, end = { 0, 3, 8 };
	static const vec3_t	a = { -6, -4, -10 }, b = { 5, 6, 12 };
	mover_t				box, sphere, capsule, flat;
	trace_t				first, again;

	load_prism_map ();
	rng_seed (0x5eed010d);
	make_mover (MOVER_TURNED, &box);
	make_mover (MOVER_SPHERE, &sphere);
	capsule_mover (&capsule, a, b, 8);
	capsule_mover (&flat, a, b, 0);

	first = CM_ShapeTrace (start, end, &box.shape, 0, MASK_SOLID);
	TEST_ASSERT (first.fraction < 1);
	CM_ShapeTrace (start, end, &sphere.shape, 0, MASK_SOLID);
	again = CM_ShapeTrace (start, end, &box.shape, 0, MASK_SOLID);
	TEST_CHECK_ (same_trace (&first, &again), "a turned box after a sphere");
	CM_ShapeTrace (start, end, &capsule.shape, 0, MASK_SOLID);
	again = CM_ShapeTrace (start, end, &box.shape, 0, MASK_SOLID);
	TEST_CHECK_ (same_trace (&first, &again), "a turned box after a capsule");

	first = CM_ShapeTrace (start, end, &sphere.shape, 0, MASK_SOLID);
	TEST_ASSERT (first.fraction < 1);
	CM_ShapeTrace (start, end, &capsule.shape, 0, MASK_SOLID);
	again = CM_ShapeTrace (start, end, &sphere.shape, 0, MASK_SOLID);
	TEST_CHECK_ (same_trace (&first, &again), "a sphere after a capsule");

	first = CM_ShapeTrace (start, end, &flat.shape, 0, MASK_SOLID);
	TEST_ASSERT (first.fraction < 1);
	CM_ShapeTrace (start, end, &sphere.shape, 0, MASK_SOLID);
	again = CM_ShapeTrace (start, end, &flat.shape, 0, MASK_SOLID);
	TEST_CHECK_ (same_trace (&first, &again), "a capsule of radius 0 after a sphere");
}

TEST_LIST =
{
	{ "axes_zero", test_axes_zero },
	{ "axes_as_drawn", test_axes_as_drawn },
	{ "clipball", test_clipball },
	{ "sweeps_box", test_sweeps_box },
	{ "sweeps_ball", test_sweeps_ball },
	{ "normal_feature", test_normal_feature },
	{ "contents", test_contents },
	{ "touching", test_touching },
	{ "ball_routes", test_ball_routes },
	{ "bounds", test_bounds },
	{ "reject_same", test_reject_same },
	{ "angles_zero_against_box_trace", test_angles_zero_against_box_trace },
	{ "timing", test_timing },
	{ "sweeps_capsule_target", test_sweeps_capsule_target },
	{ "sweeps_capsule_mover", test_sweeps_capsule_mover },
	{ "sweeps_prism", test_sweeps_prism },
	{ "positions", test_positions },
	{ "short_segment", test_short_segment },
	{ "short_target", test_short_target },
	{ "radius_zero", test_radius_zero },
	{ "degenerate_planes", test_degenerate_planes },
	{ "grown_face", test_grown_face },
	{ "shape_scratch", test_shape_scratch },
	{ "bounds_table", test_bounds_table },
	{ "bounds_capsule", test_bounds_capsule },
	{ "reject_capsule", test_reject_capsule },
	{ "timing_capsule", test_timing_capsule },
	{ "state_between_traces", test_state_between_traces },
	{ NULL, NULL }
};
