/*
Copyright (C) 1997-2001 Id Software, Inc.
Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// gl_warp.c -- sky and water polygons

#include "gl_local.h"
#include "gl_core.h"
#include "gl_prof.h"
#include <limits.h>

char	skyname[MAX_QPATH];
float	skyrotate;
vec3_t	skyaxis;
image_t	*sky_images[6];

msurface_t	*warpface;

#define	SUBDIVIDE_SIZE	64
#define	WARP_RANGE		16384.0		// the least range of a warped face's vertexes (the original game's maps' are within 4100)
//#define	SUBDIVIDE_SIZE	1024

/*
The cuts of a warped face. A cut on an axis is at the 64-unit line nearest the middle of the polygon, so each half spans
at most half the polygon's extent on that axis and 32 units more; and a half, which has a line at one end, is cut again
on that axis only where it spans 72 units (a line inside it with 8 units on either side). Every vertex of a face lies
within warp_range of the origin on each axis (GL_WarpRange: the world's bounds and SUBDIVIDE_SIZE more, at least
WARP_RANGE), so a face spans at most 2 * warp_range units and Warp_AxisCuts counts the most cuts on an axis: warp_levels
is three times that and the level that makes the pieces (40 for WARP_RANGE: 13 cuts on each axis). The argument uses
only the polygons' bounds, so it holds whatever their shape.

Each level has buffers of its own: the distances of the polygon it cuts and the two halves it makes, each grown to what
the cut is counted to need just before it is written (a half has its side's vertexes and a point for each edge that
crosses the line, and room for the copy of its first vertex that the next level writes). A level is grown only at its
own cut, when nothing points into it: the halves a sibling's cut made there were used up when that cut returned, and
the polygon being cut is in the level above (or the face's points). The buffers grow only, are kept across the faces of
one load, and are freed when the faces are built and before the next count of them (GL_WarpFree).
*/
typedef struct
{
	vec3_t	*half[2];
	float	*dist;
	int		room[2], distroom;
} warplevel_t;

static float		warp_range;			// GL_WarpRange, for the map being loaded
static int			warp_levels;
static warplevel_t	*warp_level;		// warp_levelroom entries, the first warp_levels in use
static int			warp_levelroom;
static vec3_t		*warp_points;		// the face's vertexes (GL_WarpPoints)
static int			warp_pointsroom;
static long long	*warp_count;		// GL_WarpBytes: the hunk bytes of the pieces, added up instead of made
static int			warp_largest;		// GL_WarpBytes: the most vertexes of a piece's polygon

// p grown to room for need entries of size bytes; the old block stays p's until the new one is had, and no memory
// refuses the map
static void *Warp_Grow (void *p, int *room, int need, size_t size)
{
	void	*grown;

	if (need <= *room)
		return p;
	if ((size_t)need > (size_t)-1 / size)
		Mod_NoMemory ();
	grown = realloc (p, (size_t)need * size);
	if (!grown)
		Mod_NoMemory ();
	*room = need;
	return grown;
}

void GL_WarpFree (void)
{
	int		level;

	for (level = 0; level < warp_levelroom; level++)
	{
		free (warp_level[level].half[0]);
		free (warp_level[level].half[1]);
		free (warp_level[level].dist);
	}
	free (warp_level);
	warp_level = NULL;
	warp_levelroom = 0;
	free (warp_points);
	warp_points = NULL;
	warp_pointsroom = 0;
}

// the most cuts on one axis of a polygon that spans span units on it (see the cuts above): one cut, then one more for
// each span of 72 units or more, the polygon's and then each half's: one more than the cuts can be, as the 40 levels of
// a 16,384 range always were
static int Warp_AxisCuts (double span)
{
	int		cuts = 1;

	for (; span >= 72; cuts++)
		span = span / 2 + SUBDIVIDE_SIZE * 0.5;
	return cuts;
}

void GL_WarpRange (const vec3_t mins, const vec3_t maxs)
{
	int		axis;
	double	reach;

	warp_range = WARP_RANGE;
	for (axis = 0; axis < 3; axis++)
	{
		reach = (fabs (mins[axis]) > fabs (maxs[axis]) ? fabs (mins[axis]) : fabs (maxs[axis])) + SUBDIVIDE_SIZE;
		if (reach > warp_range && isfinite (reach))
			warp_range = (float)reach;
	}
	warp_levels = 3 * Warp_AxisCuts (2.0 * warp_range) + 1;
}

vec3_t *GL_WarpPoints (int numedges)
{
	if (warp_levelroom < warp_levels)
	{
		int		room = warp_levelroom;

		warp_level = Warp_Grow (warp_level, &warp_levelroom, warp_levels, sizeof (*warp_level));
		memset (warp_level + room, 0, (size_t)(warp_levelroom - room) * sizeof (*warp_level));
	}
	warp_count = NULL;		// what a refused count left
	warp_points = Warp_Grow (warp_points, &warp_pointsroom, numedges + 1, sizeof (vec3_t));
	return warp_points;
}

void BoundPoly (int numverts, float *verts, vec3_t mins, vec3_t maxs)
{
	int		i, j;
	float	*v;

	VectorClear (mins);
	VectorClear (maxs);
	if (numverts > 0)
	{
		VectorCopy (verts, mins);
		VectorCopy (verts, maxs);
	}
	v = verts;
	for (i=0 ; i<numverts ; i++)
		for (j=0 ; j<3 ; j++, v++)
		{
			if (*v < mins[j])
				mins[j] = *v;
			if (*v > maxs[j])
				maxs[j] = *v;
		}
}

// the edge from vertex vertnum to the next crosses the line: neither is on it and they are on its two sides
static qboolean Warp_Crosses (const float *dist, int vertnum)
{
	return dist[vertnum] != 0 && dist[vertnum + 1] != 0 && (dist[vertnum] > 0) != (dist[vertnum + 1] > 0);
}

// the vertexes of the two halves a cut at these distances makes (dist[numverts] repeats dist[0])
static void Warp_Halves (int numverts, const float *dist, int count[2])
{
	int		vertnum;

	count[0] = count[1] = 0;
	for (vertnum = 0; vertnum < numverts; vertnum++)
	{
		count[0] += dist[vertnum] >= 0;
		count[1] += dist[vertnum] <= 0;
		if (Warp_Crosses (dist, vertnum))
		{
			count[0]++;
			count[1]++;
		}
	}
}

// a piece small enough: a fan around an added centre vertex, closed by repeating the first rim vertex
static void Warp_Piece (int numverts, float *verts)
{
	long long	size = (long long)sizeof (glpoly_t) + (numverts - 2LL) * VERTEXSIZE * (long long)sizeof (float);
	int			vertnum;
	vec3_t		centre;
	float		s, t, sum_s, sum_t;
	glpoly_t	*poly;

	if (warp_count)
	{
		*warp_count += HUNK_BYTES (size);
		if (numverts + 2 > warp_largest)
			warp_largest = numverts + 2;
		return;
	}
	if (size > INT_MAX)
		Mod_NoMemory ();
	poly = Mod_Alloc ((int)size);
	poly->next = warpface->polys;
	warpface->polys = poly;
	poly->numverts = numverts + 2;

	VectorClear (centre);
	sum_s = sum_t = 0;
	for (vertnum = 0; vertnum < numverts; vertnum++, verts += 3)
	{
		VectorCopy (verts, poly->verts[vertnum + 1]);
		s = DotProduct (verts, warpface->texinfo->vecs[0]);
		t = DotProduct (verts, warpface->texinfo->vecs[1]);
		sum_s += s;
		sum_t += t;
		VectorAdd (centre, verts, centre);
		poly->verts[vertnum + 1][3] = s;
		poly->verts[vertnum + 1][4] = t;
	}

	// a face without edges has a piece of two vertexes, both at the origin
	if (numverts < 1)
	{
		memset (poly->verts, 0, 2 * sizeof (poly->verts[0]));
		return;
	}

	VectorScale (centre, (1.0 / numverts), poly->verts[0]);
	poly->verts[0][3] = sum_s / numverts;
	poly->verts[0][4] = sum_t / numverts;

	memcpy (poly->verts[numverts + 1], poly->verts[1], sizeof (poly->verts[0]));
}

// the polygon (numverts of verts, with room for the closing copy) cut at level, into pieces
static void SubdividePolygon (int numverts, float *verts, int level)
{
	warplevel_t	*lv = &warp_level[level];
	int			axis, vertnum, c, nfront, nback, count[2];
	vec3_t		mins, maxs, *front, *back;
	float		*dist, split, frac;
	float		*vert;

	// a count past INT_MAX is a map that is refused: its exact size is not needed
	if (warp_count && *warp_count > INT_MAX)
		return;

	BoundPoly (numverts, verts, mins, maxs);

	for (axis = 0; axis < 3; axis++)
	{
		// the grid line nearest the middle of the polygon on this axis
		split = (mins[axis] + maxs[axis]) * 0.5;
		split = SUBDIVIDE_SIZE * floor (split / SUBDIVIDE_SIZE + 0.5);
		if (maxs[axis] - split < 8 || split - mins[axis] < 8)
			continue;

		if (level + 1 == warp_levels)
			ri.Sys_Error (ERR_DROP, "GL_SubdivideSurface: a warped face is cut more than %i times in %s", warp_levels - 1,
				loadmodel->name);
		if (numverts > INT_MAX / 2)
			Mod_NoMemory ();		// a half has at most 1.5 times its polygon's vertexes, which stay an int

		dist = lv->dist = Warp_Grow (lv->dist, &lv->distroom, numverts + 1, sizeof (*lv->dist));
		for (vertnum = 0, vert = verts + axis; vertnum < numverts; vertnum++, vert += 3)
			dist[vertnum] = *vert - split;

		// close the loop: the first vertex again after the last
		dist[vertnum] = dist[0];
		VectorCopy (verts, (verts + numverts * 3));

		Warp_Halves (numverts, dist, count);
		front = lv->half[0] = Warp_Grow (lv->half[0], &lv->room[0], count[0] + 1, sizeof (vec3_t));
		back = lv->half[1] = Warp_Grow (lv->half[1], &lv->room[1], count[1] + 1, sizeof (vec3_t));
		nfront = nback = 0;
		for (vertnum = 0, vert = verts; vertnum < numverts; vertnum++, vert += 3)
		{
			if (dist[vertnum] >= 0)
			{
				VectorCopy (vert, front[nfront]);
				nfront++;
			}
			if (dist[vertnum] <= 0)
			{
				VectorCopy (vert, back[nback]);
				nback++;
			}
			if (Warp_Crosses (dist, vertnum))
			{
				// the edge crosses the line: both halves get the crossing point
				frac = dist[vertnum] / (dist[vertnum] - dist[vertnum + 1]);
				for (c = 0; c < 3; c++)
					front[nfront][c] = back[nback][c] = vert[c] + frac * (vert[3 + c] - vert[c]);
				nfront++;
				nback++;
			}
		}

		SubdividePolygon (nfront, front[0], level + 1);
		SubdividePolygon (nback, back[0], level + 1);
		return;
	}

	Warp_Piece (numverts, verts);
}

// the face's vertexes (in GL_WarpPoints' room) are inside the range a warped face's are, as numbers
static qboolean Warp_InRange (int numverts)
{
	int		i;

	for (i = 0; i < numverts; i++)
		if (!(fabs (warp_points[i][0]) <= warp_range && fabs (warp_points[i][1]) <= warp_range
			&& fabs (warp_points[i][2]) <= warp_range))
			return false;
	return true;
}

long long GL_WarpBytes (int numverts, int *largest)
{
	long long	bytes = 0;

	// a face cut into pieces of 64 units with a vertex outside the map would make millions of them: refused when built
	warp_largest = 0;
	if (numverts >= 0 && Warp_InRange (numverts))
	{
		warp_count = &bytes;
		SubdividePolygon (numverts, warp_points[0], 0);
		warp_count = NULL;
	}
	*largest = warp_largest;
	return bytes;
}

/*
================
GL_SubdivideSurface

Breaks a polygon up along axial 64 unit
boundaries so that turbulent and sky warps
can be done reasonably.
================
*/
void GL_SubdivideSurface (msurface_t *fa)
{
	vec3_t		*verts;
	int			i;
	int			lindex;
	float		*vec;

	warpface = fa;
	verts = GL_WarpPoints (fa->numedges);

	//
	// convert edges back to a normal polygon
	//
	for (i=0 ; i<fa->numedges ; i++)
	{
		lindex = loadmodel->surfedges[fa->firstedge + i];

		if (lindex > 0)
			vec = loadmodel->vertexes[loadmodel->edges[lindex].v[0]].position;
		else
			vec = loadmodel->vertexes[loadmodel->edges[-lindex].v[1]].position;
		VectorCopy (vec, verts[i]);
	}
	// a face is cut into pieces of 64 units, so a vertex outside the map (or not a number) would make millions of them
	if (!Warp_InRange (fa->numedges))
		ri.Sys_Error (ERR_DROP, "GL_SubdivideSurface: a vertex of a warped face is out of range in %s", loadmodel->name);

	SubdividePolygon (fa->numedges, verts[0], 0);
}

//=========================================================



// speed up sin calculations - Ed
float	r_turbsin[] =
{
	#include "warpsin.h"
};
#define TURBSCALE (256.0 / (2 * M_PI))

// a warped face's pieces with the water's waves and scroll on their texture coordinates, drawn from the frame stream
// with face's colour and alpha test
static void EmitWaterPolys_ (msurface_t *fa, const rwface_t *face);
void EmitWaterPolys (msurface_t *fa, const rwface_t *face)
{
	int		flow = (fa->texinfo->flags & SURF_FLOWING) != 0;

	PROF_COUNT (flow ? PROFC_FLOW_POLYS : PROFC_WATER_POLYS, 1);
	PROF_BEGIN (flow ? PROF_FLOWING : PROF_WATER);
	EmitWaterPolys_ (fa, face);
	PROF_END (flow ? PROF_FLOWING : PROF_WATER);
}

// how far a warped face's texture has scrolled along s: at its .props flow speed, else 32 units a second for a
// SURF_FLOWING face, else not at all. The map overlay's water has its own flow (OVL_DrawAlpha)
static float R_WaterScroll (const msurface_t *fa)
{
	if (fa->texinfo->wmat->differs & RMW_D_FLOW)
	{
		float	cyc = r_newrefdef.time * fa->texinfo->wmat->flow / 64.0f;

		return -64 * (cyc - (int)cyc);
	}
	if (fa->texinfo->wmat->flow != 0)
		return -64 * ( (r_newrefdef.time*0.5) - (int)(r_newrefdef.time*0.5) );
	return 0;
}

static void EmitWaterPolys_ (msurface_t *fa, const rwface_t *face)
{
	glpoly_t		*p;
	float			*v;
	int				i, offset;
	float			s, t, os, ot;
	float			scroll;
	float			rdt = r_newrefdef.time;
	rwframevertex_t	*out;

	out = RW_FrameVertices (RW_WarpedVertices (fa), &offset);
	if (!out)
		return;
	scroll = R_WaterScroll (fa);
	for (p = fa->polys; p; p = p->next)
	{
		for (i=0,v=p->verts[0] ; i<p->numverts ; i++, v+=VERTEXSIZE, out++)
		{
			os = v[3];
			ot = v[4];

			// the wave table index is rounded to nearest on every build, as in the original game (not truncated)
			s = os + r_turbsin[Q_ftol( ((ot*0.125+rdt) * TURBSCALE) ) & 255];
			s += scroll;
			s *= (1.0/64);

			t = ot + r_turbsin[Q_ftol( ((os*0.125+rdt) * TURBSCALE) ) & 255];
			t *= (1.0/64);

			out->st[0] = s;
			out->st[1] = t;
			VectorCopy (v, out->xyz);
		}
	}
	RW_DrawWarped (fa, offset, face);
}


//===================================================================


vec3_t	skyclip[6] = {
	{1,1,0},
	{1,-1,0},
	{0,-1,1},
	{0,1,1},
	{1,0,1},
	{-1,0,1} 
};
int	c_sky;

// 1 = s, 2 = t, 3 = 2048
int	st_to_vec[6][3] =
{
	{3,-1,2},
	{-3,1,2},

	{1,3,2},
	{-1,-3,2},

	{-2,-1,3},		// 0 degrees yaw, look straight up
	{2,-1,-3}		// look straight down

//	{-1,2,3},
//	{1,2,-3}
};

// s = [0]/[2], t = [1]/[2]
int	vec_to_st[6][3] =
{
	{-2,3,1},
	{2,3,-1},

	{1,3,2},
	{-1,3,-2},

	{-2,-1,3},
	{-2,1,-3}

//	{-1,2,3},
//	{1,2,-3}
};

float	skymins[2][6], skymaxs[2][6];
float	sky_min, sky_max;

// the component of vec named by a vec_to_st code (1-based axis, negative = negated)
static float SkyComponent (const float *vec, int code)
{
	return code < 0 ? -vec[-code - 1] : vec[code - 1];
}

void DrawSkyPolygon (int nump, vec3_t vecs)
{
	int		vertnum, face;
	vec3_t	dir, absdir;
	float	s, t, depth;
	float	*vert;

	c_sky++;

	// the cube face is the one the polygon's summed direction points at most
	VectorClear (dir);
	for (vertnum = 0, vert = vecs; vertnum < nump; vertnum++, vert += 3)
		VectorAdd (vert, dir, dir);
	absdir[0] = fabs (dir[0]);
	absdir[1] = fabs (dir[1]);
	absdir[2] = fabs (dir[2]);
	if (absdir[0] > absdir[1] && absdir[0] > absdir[2])
		face = dir[0] < 0 ? 1 : 0;
	else if (absdir[1] > absdir[2] && absdir[1] > absdir[0])
		face = dir[1] < 0 ? 3 : 2;
	else
		face = dir[2] < 0 ? 5 : 4;

	// project onto the face and widen its bounds
	for (vertnum = 0, vert = vecs; vertnum < nump; vertnum++, vert += 3)
	{
		depth = SkyComponent (vert, vec_to_st[face][2]);
		if (depth < 0.001)
			continue;
		s = SkyComponent (vert, vec_to_st[face][0]) / depth;
		t = SkyComponent (vert, vec_to_st[face][1]) / depth;

		if (s < skymins[0][face])
			skymins[0][face] = s;
		if (t < skymins[1][face])
			skymins[1][face] = t;
		if (s > skymaxs[0][face])
			skymaxs[0][face] = s;
		if (t > skymaxs[1][face])
			skymaxs[1][face] = t;
	}
}

/*
The sky's clip scratch (mskyclip_t, gl_model.h). A cut by a plane gives each half its vertexes on that side or on the
plane and a point for each edge that crosses it; the crossings are at most twice the vertexes on the side that has
fewer, so a half of a polygon of n vertexes has at most 1.5 n, whatever the polygon's shape: each stage holds half its
input's room more, and one for the closing copy. About 0.9 KB for each vertex of the largest sky polygon.
*/
static void SkyClipCaps (int maxverts, long long cap[SKY_STAGES + 1])
{
	int		s;

	cap[0] = maxverts + 1LL;
	for (s = 0; s < SKY_STAGES; s++)
		cap[s + 1] = cap[s] + cap[s] / 2 + 1;
}

long long GL_SkyClipBytes (int maxverts)
{
	long long	cap[SKY_STAGES + 1], bytes;
	int			s;

	SkyClipCaps (maxverts, cap);
	bytes = cap[0] * sizeof (vec3_t);
	for (s = 0; s < SKY_STAGES; s++)
		bytes += cap[s] * (sizeof (float) + sizeof (int)) + 2 * cap[s + 1] * sizeof (vec3_t);
	return bytes;
}

void GL_SkyClipSet (mskyclip_t *clip, int maxverts, byte *mem)
{
	long long	cap[SKY_STAGES + 1];
	int			s;

	SkyClipCaps (maxverts, cap);
	clip->input = (vec3_t *)mem;
	mem += cap[0] * sizeof (vec3_t);
	for (s = 0; s < SKY_STAGES; s++)
	{
		clip->stage[s].dists = (float *)mem;
		mem += cap[s] * sizeof (float);
		clip->stage[s].sides = (int *)mem;
		mem += cap[s] * sizeof (int);
		clip->stage[s].halves[0] = (vec3_t *)mem;
		clip->stage[s].halves[1] = clip->stage[s].halves[0] + cap[s + 1];
		mem += 2 * cap[s + 1] * sizeof (vec3_t);
	}
}

#define	ON_EPSILON		0.1			// point on plane side epsilon
void ClipSkyPolygon (int nump, vec3_t vecs, int stage)
{
	const mskystage_t	*st = &r_worldmodel->skyscratch->stage[stage];
	float		*plane, *vert;
	qboolean	any_front, any_back;
	float		dist, frac, coord;
	int			half_count[2];
	int			vertnum, c;

	if (stage == SKY_STAGES)
	{
		// inside one cube face
		DrawSkyPolygon (nump, vecs);
		return;
	}

	any_front = any_back = false;
	plane = skyclip[stage];
	for (vertnum = 0, vert = vecs; vertnum < nump; vertnum++, vert += 3)
	{
		dist = DotProduct (vert, plane);
		if (dist > ON_EPSILON)
		{
			any_front = true;
			st->sides[vertnum] = SIDE_FRONT;
		}
		else if (dist < -ON_EPSILON)
		{
			any_back = true;
			st->sides[vertnum] = SIDE_BACK;
		}
		else
			st->sides[vertnum] = SIDE_ON;
		st->dists[vertnum] = dist;
	}

	if (!any_front || !any_back)
	{
		// entirely on one side of this plane
		ClipSkyPolygon (nump, vecs, stage + 1);
		return;
	}

	// split it; the first vertex is repeated after the last to close the loop
	st->sides[vertnum] = st->sides[0];
	st->dists[vertnum] = st->dists[0];
	VectorCopy (vecs, (vecs + (vertnum * 3)));
	half_count[0] = half_count[1] = 0;

	for (vertnum = 0, vert = vecs; vertnum < nump; vertnum++, vert += 3)
	{
		if (st->sides[vertnum] != SIDE_BACK)
		{
			VectorCopy (vert, st->halves[0][half_count[0]]);
			half_count[0]++;
		}
		if (st->sides[vertnum] != SIDE_FRONT)
		{
			VectorCopy (vert, st->halves[1][half_count[1]]);
			half_count[1]++;
		}

		if (st->sides[vertnum] == SIDE_ON || st->sides[vertnum + 1] == SIDE_ON
			|| st->sides[vertnum + 1] == st->sides[vertnum])
			continue;

		// the edge crosses the plane: both halves get the crossing point
		frac = st->dists[vertnum] / (st->dists[vertnum] - st->dists[vertnum + 1]);
		for (c = 0; c < 3; c++)
		{
			coord = vert[c] + frac * (vert[c + 3] - vert[c]);
			st->halves[0][half_count[0]][c] = coord;
			st->halves[1][half_count[1]][c] = coord;
		}
		half_count[0]++;
		half_count[1]++;
	}

	ClipSkyPolygon (half_count[0], st->halves[0][0], stage + 1);
	ClipSkyPolygon (half_count[1], st->halves[1][0], stage + 1);
}

/*
=================
R_AddSkySurface
=================
*/
void R_AddSkySurface (msurface_t *fa)
{
	int			i;
	vec3_t		*verts = r_worldmodel->skyscratch->input;
	glpoly_t	*p;

	// calculate vertex values for sky box
	for (p=fa->polys ; p ; p=p->next)
	{
		for (i=0 ; i<p->numverts ; i++)
		{
			VectorSubtract (p->verts[i], r_origin, verts[i]);
		}
		ClipSkyPolygon (p->numverts, verts[0], 0);
	}
}


/*
==============
R_ClearSkyBox
==============
*/
void R_ClearSkyBox (void)
{
	int		i;

	for (i=0 ; i<6 ; i++)
	{
		skymins[0][i] = skymins[1][i] = 9999;
		skymaxs[0][i] = skymaxs[1][i] = -9999;
	}
}


static float	sky_size;		// the sky box's half width for the map drawn (R_SkySize)

// writes to out the sky box's vertex at (s, t) of face axis, its texture coordinates kept off the picture's edge texels
static void MakeSkyVec (float s, float t, int axis, rwframevertex_t *out)
{
	vec3_t		b;
	int			j, k;

	b[0] = s*sky_size;
	b[1] = t*sky_size;
	b[2] = sky_size;

	for (j=0 ; j<3 ; j++)
	{
		k = st_to_vec[axis][j];
		if (k < 0)
			out->xyz[j] = -b[-k - 1];
		else
			out->xyz[j] = b[k - 1];
	}

	// avoid bilerp seam
	s = (s+1)*0.5;
	t = (t+1)*0.5;

	if (s < sky_min)
		s = sky_min;
	else if (s > sky_max)
		s = sky_max;
	if (t < sky_min)
		t = sky_min;
	else if (t > sky_max)
		t = sky_max;

	t = 1.0 - t;
	out->st[0] = s;
	out->st[1] = t;
}

int	skytexorder[6] = {0,2,1,3,4,5};

// the sky box, centred on the eye: of each face the rectangle this frame's sky polygons reached, four frame stream
// vertices a face
void R_DrawSkyBox (void)
{
	int				face, offset;
	rwframevertex_t	*quad;

	sky_size = R_SkySize ();
	GLM_Push (GLM_MODEL);
	GLM_Translate (GLM_MODEL, r_origin[0], r_origin[1], r_origin[2]);

	for (face = 0; face < 6; face++)
	{
		// no sky polygon touched this face
		if (skymins[0][face] >= skymaxs[0][face] || skymins[1][face] >= skymaxs[1][face])
			continue;

		quad = RW_FrameVertices (4, &offset);
		if (!quad)
			break;
		MakeSkyVec (skymins[0][face], skymins[1][face], face, &quad[0]);
		MakeSkyVec (skymins[0][face], skymaxs[1][face], face, &quad[1]);
		MakeSkyVec (skymaxs[0][face], skymaxs[1][face], face, &quad[2]);
		MakeSkyVec (skymaxs[0][face], skymins[1][face], face, &quad[3]);
		GL_MBind (GL_TEXTURE0_SGIS, sky_images[skytexorder[face]]->texnum);
		RW_DrawSkyFace (offset);
	}

	GLM_Pop (GLM_MODEL);
}


/*
============
R_SetSky
============
*/
// 3dstudio environment map names
char	*suf[6] = {"rt", "bk", "lf", "ft", "up", "dn"};

void R_SetSky (char *name, float rotate, vec3_t axis)
{
	int		face;
	char	path[MAX_QPATH];

	strncpy (skyname, name, sizeof (skyname) - 1);

	for (face = 0; face < 6; face++)
	{
		Com_sprintf (path, sizeof (path), "env/%s%s.tga", skyname, suf[face]);
		sky_images[face] = GL_FindImage (path, it_sky);
		if (!sky_images[face])
			sky_images[face] = r_notexture;
	}

	sky_min = 1.0 / 512;
	sky_max = 511.0 / 512;

	// the window reflections of this sky
	Com_sprintf (path, sizeof (path), "env/%swinrefl.tga", skyname);
	refl_window_image = GL_FindImage (path, it_sky);
	if (!refl_window_image)
		refl_window_image = r_notexture;
}
