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
// the golden movement test of the engine's Pmove (qcommon/pmove.c): scripted command runs over a fake world of convex
// brushes, one line per command with the whole movement state and every output, compared with data/pmove_golden.txt.
//   test_pmove              runs every case and compares with the golden file
//   test_pmove --bless      writes the golden file
//   test_pmove --time N     runs every case N times narrow and N times wide and prints how long each took (compared
//                           as without --time)
// Every float is printed as its bits, so a line that differs between two builds differs in the arithmetic. The case
// table (cases[] below) names each case and groups them by what they cover: walking and the runs across the 16-bit
// range, jumps and landing, ducking, teleport time, snapinitial, steps, walls and slopes, the ladder, water and the
// slick floor, entities, and every other movement type. The state carries from each command to the next, as the
// server keeps it between moves.
// Every case runs twice: narrow through Pmove, then wide through PM_MoveState with 32-bit positions and velocities.
// The wide lines must be the narrow ones up to the first result that does not fit 16 bits, and the wide move must not
// touch pm->s's own position and velocity; both are checked here. The golden file's wide section (lines after
// "wide ") holds the wide runs of the cases that leave 16 bits, then the wide-only cases (wide_cases[]) at the ends
// of the 32-bit range.
// velocity_saturates checks two narrow moves outside the golden file: a rise past the 16-bit range keeps the velocity
// at 32767, and a fall with no good snapped position keeps it at -32768 while the origin is put back.
#include <limits.h>
#include <time.h>

#include "fakes.h"

#ifndef KP_PMOVE_GOLDEN
#define KP_PMOVE_GOLDEN		"data/pmove_golden.txt"
#endif

// ---- the world: convex brushes, traced as the collision code traces a box against a brush ----

#define DIST_EPSILON	0.03125f
#define MAX_PLANES		8
#define MAX_BRUSHES		40
#define NUM_EDICTS		4			// 0 the world, then the entities a brush can belong to

typedef struct
{
	vec3_t		normal;
	float		dist;
} wplane_t;

typedef struct
{
	wplane_t	planes[MAX_PLANES];
	int			numplanes;
	int			contents;
	csurface_t	surface;			// each brush its own, as each face of a map has its own
	int			ent;				// the edict the brush belongs to
	qboolean	moves;				// moved by mover_z for every command
} brush_t;

static brush_t		brushes[MAX_BRUSHES];
static int			numbrushes;
static csurface_t	null_surface;
static struct fake_edict_s { int num; } edicts[NUM_EDICTS];
static float		mover_z;			// how far the moving brushes are raised for the command being run
static unsigned		trace_bad;			// not 0: the bits of a float every trace gives as its end and normal, as a
										// module's world callback could (a wide-only case's)
static qboolean		trace_solid;		// every position is solid: a trace that does not move is all in solid
static qboolean		trace_bad_normal;	// trace_bad gives the normal only: the end is half way, a number

static struct edict_s *edict (int num)
{
	return (struct edict_s *)&edicts[num];
}

static int edict_num (const struct edict_s *ent)
{
	return ent ? ((const struct fake_edict_s *)ent)->num : -1;
}

static float plane_dist (const brush_t *b, const wplane_t *p)
{
	return p->dist + (b->moves ? p->normal[2] * mover_z : 0);
}

static void clip_box_to_brush (const brush_t *b, const vec3_t mins, const vec3_t maxs, const vec3_t start,
	const vec3_t end, trace_t *tr)
{
	float			enterfrac = -1, leavefrac = 1, d1, d2, dist, f;
	const wplane_t	*clip = NULL;
	qboolean		getout = false, startout = false;
	vec3_t			ofs;
	int				i, j;

	for (i = 0; i < b->numplanes; i++)
	{
		const wplane_t	*p = &b->planes[i];

		for (j = 0; j < 3; j++)
			ofs[j] = p->normal[j] < 0 ? maxs[j] : mins[j];
		dist = plane_dist (b, p) - DotProduct (ofs, p->normal);
		d1 = DotProduct (start, p->normal) - dist;
		d2 = DotProduct (end, p->normal) - dist;
		if (d2 > 0)
			getout = true;
		if (d1 > 0)
			startout = true;
		if (d1 > 0 && d2 >= d1)
			return;
		if (d1 <= 0 && d2 <= 0)
			continue;
		if (d1 > d2)
		{
			f = (d1 - DIST_EPSILON) / (d1 - d2);
			// every plane entered counts, as CM_ClipBoxToBrush does for a box (pmove traces no points)
			if (!clip || f > enterfrac)
			{
				enterfrac = f;
				clip = p;
			}
		}
		else
		{
			f = (d1 + DIST_EPSILON) / (d1 - d2);
			if (f < leavefrac)
				leavefrac = f;
		}
	}
	if (!startout)
	{
		tr->startsolid = true;
		if (!getout)
		{
			tr->allsolid = true;
			tr->fraction = 0;
			tr->contents = b->contents;
			tr->ent = edict (b->ent);
		}
		return;
	}
	if (clip && enterfrac < leavefrac && enterfrac < tr->fraction)
	{
		if (enterfrac < 0)
			enterfrac = 0;
		tr->fraction = enterfrac;
		VectorCopy (clip->normal, tr->plane.normal);
		tr->plane.dist = plane_dist (b, clip);
		tr->surface = (csurface_t *)&b->surface;
		tr->contents = b->contents;
		tr->ent = edict (b->ent);
	}
}

// the solid brushes only, as the game's trace with MASK_PLAYERSOLID; the world is the entity when nothing is hit
static trace_t world_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	trace_t		tr;
	int			i;

	memset (&tr, 0, sizeof(tr));
	tr.fraction = 1;
	tr.surface = &null_surface;
	tr.ent = edict (0);
	tr.allsolid = trace_solid && VectorCompare (start, end);
	for (i = 0; i < numbrushes && !tr.allsolid; i++)
		if (brushes[i].contents & MASK_PLAYERSOLID)
			clip_box_to_brush (&brushes[i], mins, maxs, start, end, &tr);
	for (i = 0; i < 3; i++)
		tr.endpos[i] = start[i] + tr.fraction * (end[i] - start[i]);
	if (trace_bad && !tr.allsolid)
	{
		tr.fraction = 0.5f;
		for (i = 0; i < 3; i++)
		{
			if (trace_bad_normal)
				tr.endpos[i] = start[i] + 0.5f * (end[i] - start[i]);
			else
				memcpy (&tr.endpos[i], &trace_bad, sizeof(float));
			memcpy (&tr.plane.normal[i], &trace_bad, sizeof(float));
		}
	}
	return tr;
}

static int world_contents (vec3_t point)
{
	int		i, j, contents = 0;

	for (i = 0; i < numbrushes; i++)
	{
		for (j = 0; j < brushes[i].numplanes; j++)
			if (DotProduct (point, brushes[i].planes[j].normal) - plane_dist (&brushes[i], &brushes[i].planes[j]) > 0)
				break;
		if (j == brushes[i].numplanes)
			contents |= brushes[i].contents;
	}
	return contents;
}

// strips of floor along x, each in a band of y of its own, every band within the 16-bit range
#define BAND(n)		((n) * 1024.0f - 3072.0f)

// a brush of the fake world: a box, with one more plane through (cut_x, cut_z) whose normal is (cut_nx, 0, cut_nz) when
// cut_nz is not 0
typedef struct
{
	float		mins[3], maxs[3];
	int			contents, flags;
	int			ent;				// the edict it belongs to (0 the world)
	qboolean	moves;
	float		cut_nx, cut_nz, cut_x, cut_z;
} brushdef_t;

#define BOX(x0, y0, z0, x1, y1, z1)		{x0, y0, z0}, {x1, y1, z1}

static const brushdef_t world_brushes[] =
{
	// 0: a floor from -8192 to 8192, for the runs across the 16-bit range
	{BOX (-8192, BAND(0) - 256, -64, 8192, BAND(0) + 256, 0), CONTENTS_SOLID, SURF_CONCRETE},
	// 1: a step of 16 units, a wall on it, and a ceiling a ducked player fits under
	{BOX (-1024, BAND(1) - 256, -64, 1024, BAND(1) + 256, 0), CONTENTS_SOLID, 0},
	{BOX (128, BAND(1) - 256, 0, 1024, BAND(1) + 256, 16), CONTENTS_SOLID, SURF_WOOD},
	{BOX (512, BAND(1) - 256, 16, 576, BAND(1) + 256, 512), CONTENTS_SOLID, SURF_METAL_L},
	{BOX (-512, BAND(1) - 256, 56, -256, BAND(1) + 256, 96), CONTENTS_SOLID, 0},
	// 2: a walkable slope of 30 degrees rising along +x, and a steep one of 60 rising along -x
	{BOX (-1024, BAND(2) - 256, -64, 1024, BAND(2) + 256, 0), CONTENTS_SOLID, 0},
	{BOX (0, BAND(2) - 256, -64, 1024, BAND(2) + 256, 1024), CONTENTS_SOLID, SURF_METAL, 0, false,
		-0.5f, 0.8660254f, 0, 0},
	{BOX (-1024, BAND(2) - 256, -64, -256, BAND(2) + 256, 1024), CONTENTS_SOLID, SURF_SNOW, 0, false,
		0.8660254f, 0.5f, -256, 0},
	// 3: a ladder against a wall
	{BOX (-1024, BAND(3) - 256, -64, 1024, BAND(3) + 256, 0), CONTENTS_SOLID, SURF_GRAVEL},
	{BOX (256, BAND(3) - 128, 0, 288, BAND(3) + 128, 512), CONTENTS_SOLID | CONTENTS_LADDER, SURF_METAL},
	// 4: a pool, its deep end with a current along +y, and a ledge low enough to jump out on to
	{BOX (-1024, BAND(4) - 256, -320, 1024, BAND(4) + 256, -256), CONTENTS_SOLID, SURF_TILE},
	{BOX (256, BAND(4) - 256, -256, 1024, BAND(4) + 256, -30), CONTENTS_SOLID, SURF_TILE},
	{BOX (-1024, BAND(4) - 256, -256, -512, BAND(4) + 256, -24), CONTENTS_WATER | CONTENTS_CURRENT_90, SURF_WATER},
	{BOX (-512, BAND(4) - 256, -256, 256, BAND(4) + 256, -24), CONTENTS_WATER, SURF_WATER},
	// 5: a slick floor with a wall on it
	{BOX (-1024, BAND(5) - 256, -64, 1024, BAND(5) + 256, 0), CONTENTS_SOLID, SURF_SLICK},
	{BOX (300, BAND(5) - 256, 0, 364, BAND(5) + 256, 256), CONTENTS_SOLID, SURF_FABRIC},
	// 6: a platform of entity 1 that sinks, a conveyor along +y, and a box of entity 2 on the floor
	{BOX (-1024, BAND(6) - 256, -64, 1024, BAND(6) + 256, 0), CONTENTS_SOLID, SURF_WOOD},
	{BOX (-64, BAND(6) - 64, 0, 64, BAND(6) + 64, 32), CONTENTS_SOLID, SURF_METAL, 1, true},
	{BOX (256, BAND(6) - 256, 0, 512, BAND(6) + 256, 8), CONTENTS_SOLID | CONTENTS_CURRENT_90, 0},
	{BOX (-512, BAND(6) - 32, 0, -448, BAND(6) + 32, 64), CONTENTS_SOLID | CONTENTS_MONSTER, 0, 2},
};

_Static_assert (sizeof(world_brushes) / sizeof(world_brushes[0]) <= MAX_BRUSHES, "the world's brushes fit");

static void brush_make (brush_t *b, const brushdef_t *d, int number)
{
	wplane_t	*p;
	float		len;
	int			i;

	memset (b, 0, sizeof(*b));
	for (i = 0; i < 3; i++)
	{
		b->planes[i * 2].normal[i] = 1;
		b->planes[i * 2].dist = d->maxs[i];
		b->planes[i * 2 + 1].normal[i] = -1;
		b->planes[i * 2 + 1].dist = -d->mins[i];
	}
	b->numplanes = 6;
	if (d->cut_nz)
	{
		p = &b->planes[b->numplanes++];
		len = (float)sqrt (d->cut_nx * d->cut_nx + d->cut_nz * d->cut_nz);
		p->normal[0] = d->cut_nx / len;
		p->normal[2] = d->cut_nz / len;
		p->dist = p->normal[0] * d->cut_x + p->normal[2] * d->cut_z;
	}
	b->contents = d->contents;
	b->surface.flags = d->flags;
	Com_sprintf (b->surface.name, sizeof(b->surface.name), "b%i", number);
	b->ent = d->ent;
	b->moves = d->moves;
}

static void world_build (void)
{
	int		i;

	for (i = 0; i < NUM_EDICTS; i++)
		edicts[i].num = i;
	numbrushes = (int)(sizeof(world_brushes) / sizeof(world_brushes[0]));
	for (i = 0; i < numbrushes; i++)
		brush_make (&brushes[i], &world_brushes[i], i);
}

// ---- the cases ----

typedef struct
{
	int			count;				// commands
	int			msec;
	float		pitch, yaw;			// the command's view angles
	int			forward, side, up;
} phase_t;

#define MAX_PHASES	4

typedef struct
{
	const char	*name;
	pmtype_t	pm_type;
	float		origin[3];			// units, stored as eighths cut toward zero
	float		velocity[3];
	int			pm_flags, pm_time, gravity;
	float		delta_yaw;
	qboolean	snapinitial;		// on the first command
	qboolean	snap_nearest;
	float		mover_step;			// the moving brushes rise by this (sink below 0) for every command
	phase_t		phases[MAX_PHASES];
	unsigned	trace_bad;			// wide-only cases: the bits of the float every trace gives (trace_bad above)
	qboolean	solid;				// wide-only cases: every position is solid (trace_solid above)
	qboolean	bad_normal;			// wide-only cases: trace_bad gives the normal only (trace_bad_normal above)
} pmcase_t;

#define STAND		24				// the origin's height above a floor for a standing player

static const pmcase_t cases[] =
{
	// walking, and the runs across the 16-bit range
	{"walk", PM_NORMAL, {0, BAND(0), STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, 0, 0, 400, 0, 0}, {10, 50, 0, 90, 0, -400, 0}, {10, 50, 0, 0, 0, 0, 0}}},
	{"walk_odd", PM_NORMAL, {10.3f, BAND(0) + 7.7f, STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{25, 16, 0, 33.5f, 400, 120, 0}, {10, 33, 0, 211, 250, 0, 0}}},
	{"walk_nearest", PM_NORMAL, {10.3f, BAND(0) + 7.7f, STAND}, {0}, 0, 0, 800, 0, false, true, 0,
		{{25, 16, 0, 33.5f, 400, 120, 0}, {10, 33, 0, 211, 250, 0, 0}}},
	{"cross_pos_x", PM_NORMAL, {4000, BAND(0), STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{30, 50, 0, 0, 400, 0, 0}}},
	{"cross_neg_x", PM_NORMAL, {-4000, BAND(0) + 100, STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{30, 50, 0, 180, 400, 0, 0}}},
	{"cross_nearest", PM_NORMAL, {4050.1f, BAND(0) - 3.3f, STAND}, {0}, 0, 0, 800, 0, false, true, 0,
		{{20, 50, 0, 3, 400, 0, 0}}},
	{"cross_fast_air", PM_NORMAL, {3000, BAND(0), 2000}, {3900, 0, 0}, 0, 0, 800, 0, false, false, 0,
		{{30, 50, 0, 0, 0, 0, 0}}},
	{"cross_spectator_up", PM_SPECTATOR, {0, BAND(0), 3900}, {0}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, -89, 0, 400, 0, 400}}},
	{"cross_fall", PM_NORMAL, {0, BAND(0) + 512, -3900}, {0, 0, -3000}, 0, 0, 800, 0, false, false, 0,
		{{30, 50, 0, 0, 0, 0, 0}}},
	{"delta_angles", PM_NORMAL, {0, BAND(0), STAND}, {0}, 0, 0, 800, 45, false, false, 0,
		{{15, 40, 10, 10, 400, 0, 0}}},
	// jump, land, duck, teleport time, snapinitial
	{"jump", PM_NORMAL, {0, BAND(0), STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{3, 50, 0, 0, 0, 0, 0}, {20, 50, 0, 0, 300, 0, 200}, {6, 50, 0, 0, 300, 0, 0}, {20, 50, 0, 0, 300, 0, 200}}},
	{"land", PM_NORMAL, {0, BAND(0), 600}, {0}, 0, 0, 800, 0, false, false, 0,
		{{30, 50, 0, 0, 0, 0, 0}, {10, 50, 0, 0, 0, 0, 200}}},
	{"duck", PM_NORMAL, {-100, BAND(1), STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{6, 50, 0, 180, 0, 0, -200}, {20, 50, 0, 180, 300, 0, -200}, {10, 50, 0, 180, 300, 0, 0}, {6, 50, 0, 0, 300, 0, 0}}},
	{"teleport_time", PM_NORMAL, {0, BAND(0), STAND}, {0}, PMF_TIME_TELEPORT, 50, 800, 0, false, false, 0,
		{{15, 50, 30, 90, 400, 0, 0}}},
	{"snapinitial", PM_NORMAL, {200.06f, BAND(0) + 0.1f, STAND - 0.06f}, {0}, 0, 0, 800, 0, true, false, 0,
		{{4, 50, 0, 0, 100, 0, 0}}},
	{"snapinitial_stuck", PM_NORMAL, {0, BAND(0), 8}, {0}, 0, 0, 800, 0, true, false, 0,
		{{4, 50, 0, 0, 100, 0, 0}}},
	// steps, walls, slopes
	{"step_wall", PM_NORMAL, {0, BAND(1), STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{40, 50, 0, 0, 400, 0, 0}, {10, 50, 0, 30, 400, 0, 0}}},
	{"slope_up", PM_NORMAL, {-100, BAND(2), STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{40, 50, 0, 0, 400, 0, 0}, {20, 50, 0, 180, 400, 0, 0}}},
	{"slope_steep", PM_NORMAL, {-200, BAND(2), STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{30, 50, 0, 180, 400, 0, 0}, {10, 50, 0, 180, 400, 0, 200}}},
	// ladder, water, the slick floor
	{"ladder", PM_NORMAL, {226, BAND(3), STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{30, 50, -30, 0, 400, 0, 0}, {10, 50, 30, 0, 400, 0, 0}, {10, 50, 0, 0, 0, 0, 200}, {10, 50, 0, 180, 400, 0, 0}}},
	{"swim", PM_NORMAL, {-800, BAND(4), -150}, {0}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, 0, 0, 400, 0, 0}, {10, 50, -40, 0, 400, 0, 0}, {10, 50, 0, 0, 0, 0, 200}, {10, 50, 0, 0, 0, 0, 0}}},
	{"waterjump", PM_NORMAL, {228, BAND(4), -40}, {0}, 0, 0, 800, 0, false, false, 0,
		{{30, 50, 0, 0, 400, 0, 0}}},
	{"wade", PM_NORMAL, {-100, BAND(4), -256 + STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, 0, 0, 400, 0, 0}}},
	{"slick", PM_NORMAL, {0, BAND(5), STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{8, 50, 0, 0, 400, 0, 0}, {20, 50, 0, 0, 0, 0, 0}}},
	// the player drifts an eighth from the wall each command, so the ladder trace hits it in commands 0 to 7 only
	{"slick_wall", PM_NORMAL, {283.875f, BAND(5), STAND}, {60, -200, 0}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, 0, 0, 0, 0, 0}, {10, 50, 0, 0, 0, 0, 0}}},
	// entities: a sinking platform, a conveyor, a box to touch
	{"platform", PM_NORMAL, {0, BAND(6), 32 + STAND}, {0}, 0, 0, 800, 0, false, false, -1,
		{{20, 50, 0, 0, 0, 0, 0}, {10, 50, 0, 0, 200, 0, 0}}},
	{"conveyor", PM_NORMAL, {384, BAND(6), 8 + STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, 0, 0, 0, 0, 0}}},
	{"touch_box", PM_NORMAL, {-300, BAND(6), STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, 0, 180, 400, 0, 0}}},
	// the other movement types
	{"jetpack", PM_NORMAL_WITH_JETPACK, {0, BAND(0), STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{10, 50, 0, 0, 0, 0, 400}, {10, 50, 0, 0, 300, 0, 0}, {10, 50, 0, 0, 0, 0, -400}, {10, 50, 0, 0, 0, 0, 0}}},
	{"hovercar", PM_HOVERCAR, {0, BAND(0), 200}, {0}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, -20, 0, 400, 100, 200}, {20, 50, 10, 45, 400, 0, 0}}},
	{"hovercar_ground", PM_HOVERCAR_GROUND, {0, BAND(2), 3}, {0}, 0, 0, 800, 0, false, false, 0,
		{{30, 50, 0, 0, 400, 0, 0}, {10, 50, 0, 0, 400, 0, 200}, {10, 50, 0, 90, -400, 0, 0}}},
	{"bike", PM_BIKE, {0, BAND(1), 3}, {0}, 0, 0, 800, 0, false, false, 0,
		{{60, 50, 0, 0, 400, 200, 0}, {10, 50, 0, 20, 400, 0, 0}, {10, 50, 0, 180, -400, 0, 0}}},
	{"bike_slope", PM_BIKE, {-100, BAND(2), 3}, {0}, 0, 0, 800, 0, false, false, 0,
		{{30, 50, 0, 0, 400, 0, 0}}},
	{"car", PM_CAR, {0, BAND(1), STAND}, {3000, 0, 0}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, 0, 0, 400, 0, 0}}},
	{"spectator", PM_SPECTATOR, {0, BAND(1), STAND}, {0}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, 20, 10, 400, 100, 0}, {10, 50, 0, 0, 0, 0, 0}}},
	{"dead", PM_DEAD, {0, BAND(0), STAND}, {800, 0, 300}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, 0, 0, 400, 0, 200}}},
	{"gib", PM_GIB, {0, BAND(0), 100}, {300, 200, 0}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, 0, 0, 0, 0, 0}}},
	{"freeze", PM_FREEZE, {0, BAND(0), STAND}, {100, 0, 0}, 0, 0, 800, 0, false, false, 0,
		{{5, 50, 0, 0, 400, 0, 0}}},
};

#define NUM_CASES	((int)(sizeof(cases) / sizeof(cases[0])))

// cases run wide only: positions and velocities at the ends of the 32-bit range of eighths, where they saturate
static const pmcase_t wide_cases[] =
{
	{"edge_fly_x", PM_SPECTATOR, {268435000.0f, BAND(0), 3900}, {0}, 0, 0, 800, 0, false, false, 0,
		{{20, 50, 0, 0, 400, 0, 0}}},
	{"edge_snap_x", PM_NORMAL, {268435456.0f, BAND(0) + 512, 0}, {0}, 0, 0, 800, 0, true, false, 0,
		{{5, 50, 0, 0, 0, 0, 0}}},
	{"edge_fall", PM_NORMAL, {0, BAND(0) + 512, 0}, {0, 0, -268435400.0f}, 0, 0, 800, 0, false, false, 0,
		{{25, 50, 0, 0, 0, 0, 0}}},
	// stuck at both ends of the range: every try of the initial snap and every jitter fails, so the start is restored
	{"edge_stuck", PM_NORMAL, {268435456.0f, BAND(0), -268435456.0f}, {0}, 0, 0, 800, 0, true, false, 0,
		{{2, 50, 0, 0, 0, 0, 0}}, 0, true},
	// every trace gives a NaN end and normal (the stored value is kept), then an infinite one (not a number once the
	// move has used it, so kept too)
	{"bad_nan", PM_NORMAL, {0, BAND(0), STAND}, {100, 0, 0}, 0, 0, 800, 0, false, false, 0,
		{{3, 50, 0, 0, 400, 0, 0}}, 0x7fc00000},
	{"bad_inf", PM_NORMAL, {0, BAND(0), STAND}, {100, 0, 0}, 0, 0, 800, 0, false, false, 0,
		{{3, 50, 0, 0, 400, 0, 0}}, 0x7f800000},
	// a NaN normal with an end that is a number, in the air: the move takes it for ground and lands, every value finite
	{"bad_nan_air", PM_NORMAL, {0, BAND(0), 600}, {100, 0, -300}, 0, 0, 800, 0, false, false, 0,
		{{3, 50, 0, 0, 0, 0, 0}}, 0x7fc00000, false, true},
};

#define NUM_WIDE_CASES	((int)(sizeof(wide_cases) / sizeof(wide_cases[0])))

// ---- running and printing ----

typedef struct
{
	char		*text;
	size_t		len, size;
} text_t;

static text_t	out;				// the narrow lines, then the wide section: the golden file's text
static text_t	wide_case;			// the lines of the wide run of one case
static text_t	wide_section;		// the wide lines that differ from the narrow ones, each after "wide "
static size_t	case_start[NUM_CASES + 1];	// where each case's narrow lines start in out
static int		failures;			// wide runs that broke a rule (printed as they happen)

static void out_add (text_t *t, const char *fmt, ...)
{
	va_list		argptr;
	char		*more;
	int			len;

	for (;;)
	{
		va_start (argptr, fmt);
		len = vsnprintf (t->text + t->len, t->size - t->len, fmt, argptr);
		va_end (argptr);
		if (len >= 0 && t->len + len < t->size)
			break;
		more = realloc (t->text, t->size * 2 + 65536);
		if (!more)
		{
			printf ("out of memory\n");
			exit (2);
		}
		t->text = more;
		t->size = t->size * 2 + 65536;
	}
	t->len += len;
}

static void out_clear (text_t *t)
{
	t->len = 0;
	if (t->text)
		t->text[0] = 0;
}

static unsigned bits (float f)
{
	unsigned	u;

	memcpy (&u, &f, sizeof(u));
	return u;
}

static void out_floats (text_t *t, const char *tag, const float *v, int n)
{
	int		i;

	out_add (t, " %s=", tag);
	for (i = 0; i < n; i++)
		out_add (t, i ? ",%08x" : "%08x", bits (v[i]));
}

// one line: the movement state with the position and velocity from *w, and every output
static void out_line (text_t *t, const char *name, int cmd, const pmove_t *pm, const pmwide_t *w)
{
	const pmove_state_t	*s = &pm->s;
	int					i;

	out_add (t, "%s %i t=%i o=%i,%i,%i v=%i,%i,%i f=%i tm=%i g=%i da=%i,%i,%i", name, cmd, (int)s->pm_type,
		w->origin[0], w->origin[1], w->origin[2], w->velocity[0], w->velocity[1], w->velocity[2], s->pm_flags, s->pm_time,
		s->gravity, s->delta_angles[0], s->delta_angles[1], s->delta_angles[2]);
	out_floats (t, "va", pm->viewangles, 3);
	out_floats (t, "vh", &pm->viewheight, 1);
	out_floats (t, "mn", pm->mins, 3);
	out_floats (t, "mx", pm->maxs, 3);
	out_add (t, " ge=%i wt=%i wl=%i nt=%i te=", edict_num (pm->groundentity), pm->watertype, pm->waterlevel, pm->numtouch);
	for (i = 0; i < pm->numtouch; i++)
		out_add (t, i ? ",%i" : "%i", edict_num (pm->touchents[i]));
	out_add (t, " fs=%i wc=%i", pm->footsteptype, pm->wall_collision);
	out_floats (t, "vv", pm_vehicle_vec, 3);
	out_add (t, "\n");
}

// units as eighths cut toward zero, saturating at the ends of the 32-bit range
static int eighths (float units)
{
	float	v = units * 8;

	if (v >= 2147483648.0f)
		return INT_MAX;
	return v >= -2147483648.0f ? (int)v : INT_MIN;
}

static qboolean fits_16 (const pmwide_t *w)
{
	int		i;

	for (i = 0; i < 3; i++)
		if (w->origin[i] != (short)w->origin[i] || w->velocity[i] != (short)w->velocity[i])
			return false;
	return true;
}

// one move: narrow through Pmove, with *w widened from pm->s; wide through PM_MoveState, which must leave pm->s's
// position and velocity as they were
static void move (const char *name, int cmd, pmove_t *pm, pmwide_t *w, qboolean narrow)
{
	static const short	mark[3] = {0x1234, -0x1235, 0x2345};

	if (narrow)
	{
		Pmove (pm);
		PM_WidenState (&pm->s, w);
		return;
	}
	VectorCopy (mark, pm->s.origin);
	VectorCopy (mark, pm->s.velocity);
	PM_MoveState (pm, w, false);
	if (memcmp (pm->s.origin, mark, sizeof(mark)) || memcmp (pm->s.velocity, mark, sizeof(mark)))
	{
		printf ("wide %s %i: pm->s's position or velocity changed\n", name, cmd);
		failures++;
	}
}

static int case_commands (const pmcase_t *c)
{
	int		i, n = 0;

	for (i = 0; i < MAX_PHASES; i++)
		n += c->phases[i].count;
	return n;
}

// runs a case narrow or wide; returns the first command whose wide result does not fit 16 bits, -1 when none does
static int run_case (const pmcase_t *c, text_t *t, qboolean narrow)
{
	pmove_t		pm;
	pmwide_t	w;
	int			i, n, cmd = 0, first_wide = -1;

	memset (&pm, 0, sizeof(pm));
	pm.s.pm_type = c->pm_type;
	for (i = 0; i < 3; i++)
	{
		w.origin[i] = eighths (c->origin[i]);
		w.velocity[i] = eighths (c->velocity[i]);
		pm.s.origin[i] = (short)w.origin[i];
		pm.s.velocity[i] = (short)w.velocity[i];
	}
	pm.s.pm_flags = (byte)c->pm_flags;
	pm.s.pm_time = (byte)c->pm_time;
	pm.s.gravity = (short)c->gravity;
	pm.s.delta_angles[YAW] = (short)ANGLE2SHORT (c->delta_yaw);
	pm_snap_nearest = c->snap_nearest;
	VectorClear (pm_vehicle_vec);
	mover_z = 0;
	trace_bad = c->trace_bad;
	trace_solid = c->solid;
	trace_bad_normal = c->bad_normal;

	for (i = 0; i < MAX_PHASES; i++)
	{
		const phase_t	*ph = &c->phases[i];

		for (n = 0; n < ph->count; n++, cmd++)
		{
			memset (&pm.cmd, 0, sizeof(pm.cmd));
			pm.cmd.msec = (byte)ph->msec;
			pm.cmd.angles[PITCH] = (short)ANGLE2SHORT (ph->pitch);
			pm.cmd.angles[YAW] = (short)ANGLE2SHORT (ph->yaw);
			pm.cmd.forwardmove = (short)ph->forward;
			pm.cmd.sidemove = (short)ph->side;
			pm.cmd.upmove = (short)ph->up;
			pm.snapinitial = c->snapinitial && !cmd;
			pm.trace = world_trace;
			pm.pointcontents = world_contents;
			mover_z = c->mover_step * cmd;
			move (c->name, cmd, &pm, &w, narrow);
			if (first_wide < 0 && !fits_16 (&w))
				first_wide = cmd;
			out_line (t, c->name, cmd, &pm, &w);
		}
	}
	pm_snap_nearest = false;
	trace_bad = 0;
	trace_solid = false;
	trace_bad_normal = false;
	return first_wide;
}

// the next line of *p without its end (a CR before the LF too), *p moved past it; NULL at the end
static const char *next_line (const char **p, int *len)
{
	const char	*start = *p, *end;

	if (!*start)
		return NULL;
	end = strchr (start, '\n');
	if (!end)
		end = start + strlen (start);
	*p = *end ? end + 1 : end;
	*len = (int)(end - start);
	if (*len && start[*len - 1] == '\r')
		(*len)--;
	return start;
}

// the first count lines of a and b are the same; prints the first that is not
static qboolean same_lines (const char *a, const char *b, int count, const char *name)
{
	const char	*la, *lb;
	int			alen, blen, i;

	for (i = 0; i < count; i++)
	{
		la = next_line (&a, &alen);
		lb = next_line (&b, &blen);
		if (!la || !lb || alen != blen || memcmp (la, lb, alen))
		{
			printf ("wide %s %i differs from narrow within 16 bits\n  narrow: %.*s\n  wide:   %.*s\n", name, i,
				la ? alen : 0, la ? la : "", lb ? blen : 0, lb ? lb : "");
			return false;
		}
	}
	return true;
}

// adds the wide run's lines to the wide section, each after "wide "
static void add_wide_lines (void)
{
	const char	*p = wide_case.text, *line;
	int			len;

	while ((line = next_line (&p, &len)) != NULL)
		out_add (&wide_section, "wide %.*s\n", len, line);
}

static void run_narrow (void)
{
	int		i;

	out_clear (&out);
	for (i = 0; i < NUM_CASES; i++)
	{
		case_start[i] = out.len;
		run_case (&cases[i], &out, true);
	}
	case_start[NUM_CASES] = out.len;
}

// every case wide: the same lines as narrow up to the first result that does not fit 16 bits (asserted); a case
// with such a result, and each wide-only case, is added to the wide section
static void run_wide (void)
{
	int		i, first_wide, count;

	out_clear (&wide_section);
	for (i = 0; i < NUM_CASES + NUM_WIDE_CASES; i++)
	{
		const pmcase_t	*c = i < NUM_CASES ? &cases[i] : &wide_cases[i - NUM_CASES];

		out_clear (&wide_case);
		first_wide = run_case (c, &wide_case, false);
		if (i >= NUM_CASES)
		{
			add_wide_lines ();
			continue;
		}
		count = first_wide < 0 ? case_commands (c) : first_wide;
		if (!same_lines (out.text + case_start[i], wide_case.text, count, c->name))
			failures++;
		if (first_wide >= 0)
			add_wide_lines ();
	}
}

static void run_all (void)
{
	failures = 0;
	run_narrow ();
	run_wide ();
	out_add (&out, "%s", wide_section.text ? wide_section.text : "");
}

// a narrow move in open air with velocity vz (units/s) and the given gravity, commands times: the vertical velocity
// must end at expect, the end of the 16-bit range it passed. With solid, no snapped position is good, so the origin
// must be put back every time while the velocity grows. Returns 1 when it does not.
static int velocity_saturates (const char *name, float vz, int gravity, qboolean solid, int commands, int expect)
{
	pmove_t		pm;
	short		origin[3];
	int			i, bad = 0;

	memset (&pm, 0, sizeof(pm));
	pm.s.pm_type = PM_NORMAL;
	pm.s.origin[1] = (short)eighths (BAND(0) + 512);
	pm.s.velocity[2] = (short)eighths (vz);
	pm.s.gravity = (short)gravity;
	VectorCopy (pm.s.origin, origin);
	trace_solid = solid;
	for (i = 0; i < commands; i++)
	{
		memset (&pm.cmd, 0, sizeof(pm.cmd));
		pm.cmd.msec = 50;
		pm.trace = world_trace;
		pm.pointcontents = world_contents;
		Pmove (&pm);
		if (solid && memcmp (pm.s.origin, origin, sizeof(origin)))
			bad = 1;
	}
	trace_solid = false;
	if (pm.s.velocity[2] != expect)
		bad = 1;
	if (bad)
		printf ("velocity_saturates %s: o=%i,%i,%i v=%i,%i,%i, expected v[2]=%i%s\n", name, pm.s.origin[0],
			pm.s.origin[1], pm.s.origin[2], pm.s.velocity[0], pm.s.velocity[1], pm.s.velocity[2], expect,
			solid ? " and the origin put back" : "");
	return bad;
}

// runs fn repeat times and prints how long it took
static void time_runs (void (*fn) (void), int repeat, int numcases, const char *how)
{
	clock_t		start = clock ();
	int			i;

	for (i = 0; i < repeat; i++)
		fn ();
	printf ("%i runs of %i cases %s: %.1f ms\n", repeat, numcases, how, (clock () - start) * 1000.0 / CLOCKS_PER_SEC);
}

// ---- the golden file ----

static char *read_file (const char *path)
{
	FILE	*f = fopen (path, "rb");
	char	*text;
	long	len;

	if (!f)
		return NULL;
	fseek (f, 0, SEEK_END);
	len = ftell (f);
	fseek (f, 0, SEEK_SET);
	text = len >= 0 ? malloc (len + 1) : NULL;
	if (!text || fread (text, 1, len, f) != (size_t)len)
	{
		free (text);
		fclose (f);
		return NULL;
	}
	text[len] = 0;
	fclose (f);
	return text;
}

static int compare (const char *golden, const char *got)
{
	const char	*g, *o;
	int			glen, olen, line = 0, differ = 0;

	for (;;)
	{
		g = next_line (&golden, &glen);
		o = next_line (&got, &olen);
		if (!g && !o)
			break;
		line++;
		if (g && o && glen == olen && !memcmp (g, o, glen))
			continue;
		if (differ++ < 10)
			printf ("line %i\n  golden: %.*s\n  now:    %.*s\n", line, g ? glen : 6, g ? g : "(none)", o ? olen : 6,
				o ? o : "(none)");
	}
	printf ("%i lines, %i differ\n", line, differ);
	return differ;
}

int main (int argc, char **argv)
{
	const char	*golden = KP_PMOVE_GOLDEN;
	char		*expect;
	int			i, repeat = 0;
	qboolean	bless = false;
	FILE		*f;

	for (i = 1; i < argc; i++)
	{
		if (!strcmp (argv[i], "--bless"))
			bless = true;
		else if (!strcmp (argv[i], "--time") && i + 1 < argc)
			repeat = atoi (argv[++i]);
		else
		{
			printf ("usage: %s [--bless] [--time N]\n", argv[0]);
			return 2;
		}
	}
	Fake_Reset ();
	world_build ();
	run_all ();
	if (repeat > 0)
	{
		time_runs (run_narrow, repeat, NUM_CASES, "narrow");
		time_runs (run_wide, repeat, NUM_CASES + NUM_WIDE_CASES, "wide");
		run_all ();
	}
	if (failures)
	{
		printf ("%i wide runs broke a rule\n", failures);
		return 1;
	}
	// cross_fall passes the range downwards
	if (velocity_saturates ("rise", 4000, -32000, false, 2, 32767) + velocity_saturates ("stuck_fall", 0, 32000, true,
		4, -32768))
		return 1;
	if (bless)
	{
		f = fopen (golden, "wb");
		if (!f || fwrite (out.text, 1, out.len, f) != out.len)
		{
			printf ("cannot write %s\n", golden);
			return 1;
		}
		fclose (f);
		printf ("wrote %s\n", golden);
		return 0;
	}
	expect = read_file (golden);
	if (!expect)
	{
		printf ("cannot read %s (--bless writes it)\n", golden);
		return 1;
	}
	i = compare (expect, out.text);
	free (expect);
	return i ? 1 : 0;
}
