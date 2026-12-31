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
// unit tests of an entity's own shape in collision (qcommon/cmodel.c: CM_EntityShapeTrace, CM_EntityShapeBounds and
// CMO_EntityAxes; qcommon/cmsphere.c: CMS_ClipBall)
//
// The sweeps are checked against an oracle of the test's own, in double: the entity's frame from the renderer's rotation
// written out as matrices (not from CMO_EntityAxes), and the gap between the mover and the shape followed along the sweep
// (a point or a sphere against a box by its distance in the box's frame; against a ball by the distance between the
// centres; a box against a box by the separating axes; a box against a ball by the ball's distance from the box), sampled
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

// the unit under test, with its static CM_EntityShapeSweep: CM_EntityShapeTrace without its bound reject
#include "../../qcommon/cmodel.c"	// NOLINT(bugprone-suspicious-include): a unit under test, not one of the fakes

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
}

// a mover as the engine sweeps it, and as the oracle sees it about its centre at the origin
typedef struct
{
	const char	*name;
	cmobox_t	box;
	cmshape_t	shape;
	dshape_t	d;
} mover_t;

enum { MOVER_POINT, MOVER_UPRIGHT, MOVER_TURNED, MOVER_SPHERE, MOVERS };
static const char	*mover_names[MOVERS] = { "point", "upright box", "turned box", "sphere" };

static void make_mover (int kind, mover_t *m)
{
	vec3_t	mins, maxs, angles;
	int		i, k;

	memset (m, 0, sizeof (*m));
	m->name = mover_names[kind];
	m->shape.box = NULL;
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

// a random shape: a box of sides 8 to 96 (not centred), or a ball of radius 4 to 40 whose centre is off the origin
static void random_entity (int kind, cmentshape_t *e, vec3_t origin, vec3_t angles)
{
	float	r, c;
	int		k;

	e->kind = kind;
	for (k = 0; k < 3; k++)
	{
		origin[k] = rand_range (-32, 32);
		angles[k] = rand_range (-180, 180);
	}
	r = eighth (rand_range (4, 40));
	for (k = 0; k < 3; k++)
	{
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

// the gap between the mover with its origin at p and the entity's shape: below 0 they overlap
static double gap (const mover_t *m, const dshape_t *target, const double *p)
{
	dshape_t	at = m->d;
	int			k;

	for (k = 0; k < 3; k++)
		at.centre[k] = p[k] + m->d.centre[k];
	if (!m->shape.box)
	{
		if (target->is_ball)
		{
			double	d[3] = { at.centre[0] - target->centre[0], at.centre[1] - target->centre[1],
						at.centre[2] - target->centre[2] };

			return dlen (d) - target->radius - m->d.radius;
		}
		return box_distance (target, at.centre) - m->d.radius;
	}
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
	TEST_CHECK_ (tr->contents == CONTENTS_MONSTER && tr->surface && !tr->surface->name[0], "%s: the shape's contents",
		m->name);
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

static void sweeps (int kind, unsigned seed)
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
	for (mover = 0; mover < MOVERS; mover++)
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
		}
		TEST_CHECK_ (t.counts[HIT] >= 40 && t.counts[MISS] >= 20 && t.counts[INSIDE] >= 20,
			"%s: hits %d, misses %d, starts inside %d", m.name, t.counts[HIT], t.counts[MISS], t.counts[INSIDE]);
		printf ("\n  %s against a %s: hits %d (%d grazing, fraction not checked), misses %d, starts inside %d, unclear %d; "
			"the largest fraction error %.2g", m.name, kind == CM_ENTSHAPE_BOX ? "box" : "ball", t.counts[HIT],
			t.grazing, t.counts[MISS], t.counts[INSIDE], t.counts[UNCLEAR], t.worst);
	}
	printf ("\n");
}

// every mover against turned boxes
static void test_sweeps_box (void)
{
	sweeps (CM_ENTSHAPE_BOX, 0x5eed0001);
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

	sweeps (CM_ENTSHAPE_BALL, 0x5eed0002);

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
	VectorSet (e->mins, -x, -y, -z);
	VectorSet (e->maxs, x, y, z);
}

static void entity_ball (cmentshape_t *e, float radius)
{
	e->kind = CM_ENTSHAPE_BALL;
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

static void test_reject_same (void)
{
	mover_t			m;
	cmentshape_t	e;
	vec3_t			origin, angles, start, end;
	trace_t			with, without;
	int				i, k, differ = 0, hits = 0;

	load_map ();
	rng_seed (0x5eed0006);
	for (i = 0; i < 10000; i++)
	{
		make_mover (i % MOVERS, &m);
		random_entity (i / MOVERS % 2 ? CM_ENTSHAPE_BALL : CM_ENTSHAPE_BOX, &e, origin, angles);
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
	TEST_CHECK_ (differ == 0, "%d of 10000 answers differ with the reject", differ);
	TEST_CHECK_ (hits > 1000, "%d sweeps meet the shape", hits);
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

static void test_timing (void)
{
	cmentshape_t	e[TIMED_ENTITIES];
	vec3_t			origin[TIMED_ENTITIES], angles[TIMED_ENTITIES], start, end;
	mover_t			m;
	trace_t			tr;
	double			t0, took[2];
	int				i, j, k, row, pass, mover, met[2];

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
		{
			met[pass] = 0;
			t0 = seconds ();
			for (j = 0; j < TIMED_SWEEPS; j++)
			{
				// pass 0: high above every entity; pass 1: through entity j's origin
				for (k = 0; k < 3; k++)
				{
					start[k] = pass ? origin[j % TIMED_ENTITIES][k] - 60 : 256 * (j % 8) - 64;
					end[k] = pass ? origin[j % TIMED_ENTITIES][k] + 60 : 256 * (j % 8) + 64;
				}
				if (!pass)
					start[2] = end[2] = 2000;
				for (i = 0; i < TIMED_ENTITIES; i++)
				{
					tr = CM_EntityShapeTrace (start, end, &m.shape, &e[i], origin[i], angles[i], ALL_MASK);
					met[pass] += tr.fraction < 1 || tr.startsolid;
				}
			}
			took[pass] = seconds () - t0;
		}
		TEST_CHECK (met[0] == 0 && met[1] >= TIMED_SWEEPS);
		printf ("  %-12s %d entities: sweeps missing all %.1f ns an entity (%.2f us a sweep); reaching one %.1f ns an "
			"entity (%.2f us a sweep)\n", m.name, TIMED_ENTITIES,
			took[0] * 1e9 / (TIMED_SWEEPS * TIMED_ENTITIES), took[0] * 1e6 / TIMED_SWEEPS,
			took[1] * 1e9 / (TIMED_SWEEPS * TIMED_ENTITIES), took[1] * 1e6 / TIMED_SWEEPS);
	}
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
	{ NULL, NULL }
};
