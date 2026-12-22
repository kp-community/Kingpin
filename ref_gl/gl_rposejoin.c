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

/*
 * gl_rposejoin.c: where the pieces of a body join (gl_rposecore.h): the sampled frames, the seam pairs and the joins'
 * centres, over plain arrays and the caller's memory; no GL, no host calls, no allocation.
 */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "q_shared.h"
#include "qfiles.h"
#include "gl_rposecore.h"

#define JOIN_END		-1		// the end of a bucket's chain (an empty bucket)
#define JOIN_NO_PART	-2		// a point's link: it takes no part in the search

// a coordinate the search may use: finite and within the coordinate range (NaN and infinity fail the comparison)
static int Join_UsableNumber (float v)
{
	return v >= -RPOSE_MAX_COORD && v <= RPOSE_MAX_COORD;
}

static int Join_UsablePoint (const float *p)
{
	return Join_UsableNumber (p[0]) && Join_UsableNumber (p[1]) && Join_UsableNumber (p[2]);
}

// the hash table's size for a body: a power of two of at least twice its points (at least 2)
static size_t Join_TableSize (int num_points)
{
	size_t	size = 2;

	while (size < (size_t)num_points * 2)
		size <<= 1;
	return size;
}

// a grid cell's number on one axis, from a coordinate that passed Join_UsableNumber (|v| / 0.6 < 2^17)
static int Join_Cell (float v)
{
	return (int)floorf (v / RP_JOIN_REACH);
}

static size_t Join_Bucket (int cx, int cy, int cz, size_t mask)
{
	unsigned	h = (unsigned)cx * 73856093u ^ (unsigned)cy * 19349663u ^ (unsigned)cz * 83492791u;

	return (size_t)(h ^ (h >> 15)) & mask;
}

int RP_JoinFrames (int num_frames, int frames[RP_JOIN_FRAMES])
{
	int		i, count;

	if (num_frames <= 0)
		return 0;
	count = num_frames < RP_JOIN_FRAMES ? num_frames : RP_JOIN_FRAMES;
	for (i = 0; i < count; i++)
		frames[i] = num_frames <= RP_JOIN_FRAMES ? i : (int)((long long)i * (num_frames - 1) / (RP_JOIN_FRAMES - 1));
	return count;
}

const char *RP_JoinStopText (int result)
{
	switch (result)
	{
	case RP_JOIN_BAD_INPUT:			return "an argument or a welded pair is outside the body";
	case RP_JOIN_CANDIDATES_SPENT:	return "the budget of candidate pairs ran out";
	case RP_JOIN_SCANS_SPENT:		return "the budget of points visited ran out";
	case RP_JOIN_LIST_FULL:			return "there are more seam pairs than the list holds";
	default:						return "";
	}
}

// the table (one int per bucket) and each point's link to the next of its bucket
size_t RP_JoinWorkSize (int num_points)
{
	if (num_points <= 0 || num_points > RM_MAX_POSEVERTS)
		return 0;
	return (Join_TableSize (num_points) + (size_t)num_points) * sizeof (int);
}

// does the pair lie within the reach in every sampled frame
static int Join_NearInEveryFrame (const rp_join_in_t *in, int a, int b)
{
	int		f;

	for (f = 0; f < in->num_frames; f++)
	{
		const float	*pa = in->points[f][a], *pb = in->points[f][b];
		float		dx = pa[0] - pb[0], dy = pa[1] - pb[1], dz = pa[2] - pb[2];

		if (dx * dx + dy * dy + dz * dz > RP_JOIN_REACH * RP_JOIN_REACH)
			return 0;
	}
	return 1;
}

static int Join_TakesPart (const rp_join_in_t *in, int p)
{
	int		f;

	if (in->piece[p] < 0)
		return 0;
	for (f = 0; f < in->num_frames; f++)
		if (!Join_UsablePoint (in->points[f][p]))
			return 0;
	return 1;
}

// the table over the first sampled frame, with the points that take part
static void Join_Build (const rp_join_in_t *in, int *table, size_t table_size, int *next)
{
	size_t	mask = table_size - 1;
	int		p;

	memset (table, 0xff, table_size * sizeof (int));	// JOIN_END
	for (p = 0; p < in->num_points; p++)
	{
		const float	*v = in->points[0][p];
		size_t		b;

		next[p] = JOIN_NO_PART;
		if (!Join_TakesPart (in, p))
			continue;
		b = Join_Bucket (Join_Cell (v[0]), Join_Cell (v[1]), Join_Cell (v[2]), mask);
		next[p] = table[b];
		table[b] = p;
	}
}

typedef struct
{
	const rp_join_in_t	*in;
	const int			*table, *next;
	size_t				mask;
	long long			candidates, scans;	// what is left of the two budgets
	rp_seam_t			*seams;
	int					num_seams, max_seams;
} join_search_t;

static int Join_Store (join_search_t *s, int a, int b)
{
	rp_seam_t	*seam;

	if (s->num_seams >= s->max_seams)
		return 0;
	seam = &s->seams[s->num_seams++];
	seam->a = a;
	seam->b = b;
	seam->pa = s->in->piece[a];
	seam->pb = s->in->piece[b];
	if (seam->pa > seam->pb)
	{
		seam->a = b;
		seam->b = a;
		seam->pa = s->in->piece[b];
		seam->pb = s->in->piece[a];
	}
	return 1;
}

// the points of one bucket that pair with point i: 0 to go on, else the RP_JOIN_ result that stops the search
static int Join_ScanBucket (join_search_t *s, int i, const int cell[3], size_t bucket)
{
	const rp_join_in_t	*in = s->in;
	int					j;

	for (j = s->table[bucket]; j >= 0; j = s->next[j])
	{
		const float	*v;

		if (j <= i)
			break;			// a bucket's chain is in falling index order
		if (--s->scans < 0)
			return RP_JOIN_SCANS_SPENT;
		if (in->piece[j] == in->piece[i])
			continue;
		v = in->points[0][j];
		if (abs (Join_Cell (v[0]) - cell[0]) > 1 || abs (Join_Cell (v[1]) - cell[1]) > 1 || abs (Join_Cell (v[2]) - cell[2]) > 1)
			continue;		// another cell that hashes to this bucket
		if (--s->candidates < 0)
			return RP_JOIN_CANDIDATES_SPENT;
		if (Join_NearInEveryFrame (in, i, j) && !Join_Store (s, i, j))
			return RP_JOIN_LIST_FULL;
	}
	return 0;
}

// the pairs of point i with the higher points of its own and the neighbouring cells: 0, or the result that stops
static int Join_Point (join_search_t *s, int i)
{
	const float	*v = s->in->points[0][i];
	int			cell[3], dx, dy, dz, n = 0, k, stop;
	size_t		seen[27];

	cell[0] = Join_Cell (v[0]);
	cell[1] = Join_Cell (v[1]);
	cell[2] = Join_Cell (v[2]);
	for (dx = -1; dx <= 1; dx++)
		for (dy = -1; dy <= 1; dy++)
			for (dz = -1; dz <= 1; dz++)
			{
				size_t	bucket = Join_Bucket (cell[0] + dx, cell[1] + dy, cell[2] + dz, s->mask);

				for (k = 0; k < n && seen[k] != bucket; k++)
					;
				if (k < n)
					continue;		// two cells of the neighbourhood in one bucket
				seen[n++] = bucket;
				stop = Join_ScanBucket (s, i, cell, bucket);
				if (stop)
					return stop;
			}
	return 0;
}

static int Join_CopyWelded (const rp_join_in_t *in, rp_seam_t *seams, int max_seams)
{
	int		i, n = 0;

	if (in->num_welded < 0 || (in->num_welded > 0 && !in->welded))
		return RP_JOIN_BAD_INPUT;
	for (i = 0; i < in->num_welded; i++)
	{
		rp_seam_t	w = in->welded[i];

		if (w.a < 0 || w.a >= in->num_points || w.b < 0 || w.b >= in->num_points || w.pa < 0 || w.pb < 0 || w.pa == w.pb)
			return RP_JOIN_BAD_INPUT;
		if (n >= max_seams)
			return RP_JOIN_LIST_FULL;
		if (w.pa > w.pb)
		{
			short	p = w.pa;
			int		a = w.a;

			w.pa = w.pb;
			w.pb = p;
			w.a = w.b;
			w.b = a;
		}
		seams[n++] = w;
	}
	return n;
}

// the search's arguments: counts within their limits, no NULL array a count needs, work memory enough and aligned
static int Join_InputUsable (const rp_join_in_t *in, const void *work, size_t work_size, const rp_seam_t *seams, int max_seams)
{
	int		f;

	if (!in || !seams || max_seams < 0 || in->num_points < 0 || in->num_points > RM_MAX_POSEVERTS
		|| in->num_frames < 1 || in->num_frames > RP_JOIN_FRAMES)
		return 0;
	if (in->num_points == 0)
		return 1;
	if (!in->piece || !in->points || !work || work_size < RP_JoinWorkSize (in->num_points)
		|| (uintptr_t)work % _Alignof (int))
		return 0;
	for (f = 0; f < in->num_frames; f++)
		if (!in->points[f])
			return 0;
	return 1;
}

static int Join_CompareSeams (const void *x, const void *y)
{
	const rp_seam_t	*a = (const rp_seam_t *)x, *b = (const rp_seam_t *)y;

	if (a->pa != b->pa)
		return a->pa < b->pa ? -1 : 1;
	if (a->pb != b->pb)
		return a->pb < b->pb ? -1 : 1;
	if (a->a != b->a)
		return a->a < b->a ? -1 : 1;
	if (a->b != b->b)
		return a->b < b->b ? -1 : 1;
	return 0;
}

int RP_JoinSeams (const rp_join_in_t *in, void *work, size_t work_size, rp_seam_t *seams, int max_seams)
{
	join_search_t	s;
	size_t			table_size;
	int				*table, i, stop;

	if (!Join_InputUsable (in, work, work_size, seams, max_seams))
		return RP_JOIN_BAD_INPUT;
	s.num_seams = Join_CopyWelded (in, seams, max_seams);
	if (s.num_seams < 0 || in->num_points == 0)
		return s.num_seams;
	table_size = Join_TableSize (in->num_points);
	table = (int *)work;
	Join_Build (in, table, table_size, table + table_size);
	s.in = in;
	s.table = table;
	s.next = table + table_size;
	s.mask = table_size - 1;
	s.candidates = (long long)RP_JOIN_CANDIDATES * in->num_points;
	s.scans = (long long)RP_JOIN_SCANS * in->num_points;
	s.seams = seams;
	s.max_seams = max_seams;
	for (i = 0; i < in->num_points; i++)
		if (s.next[i] != JOIN_NO_PART && (stop = Join_Point (&s, i)) != 0)
			return stop;
	qsort (seams, (size_t)s.num_seams, sizeof (*seams), Join_CompareSeams);
	return s.num_seams;
}

typedef struct
{
	int		count;
	float	lo[3], hi[3], sum[3];
} join_acc_t;

static void Join_Add (join_acc_t *acc, const float *p, const float *q)
{
	int		k;

	for (k = 0; k < 3; k++)
	{
		float	m = (p[k] + q[k]) * 0.5f;

		if (!acc->count || m < acc->lo[k])
			acc->lo[k] = m;
		if (!acc->count || m > acc->hi[k])
			acc->hi[k] = m;
		acc->sum[k] += m;
	}
	acc->count++;
}

// the join of a run of seam pairs of one piece pair at the points at[num_points]; 0 when fewer than RP_JOIN_LEAST
// pairs are inside at or the centre is not finite
static int Join_Make (const rp_seam_t *seams, int count, const float (*at)[3], int num_points, rpose_join_t *join)
{
	join_acc_t	acc;
	int			i, k;

	memset (&acc, 0, sizeof (acc));
	for (i = 0; i < count; i++)
		if (seams[i].a >= 0 && seams[i].a < num_points && seams[i].b >= 0 && seams[i].b < num_points)
			Join_Add (&acc, at[seams[i].a], at[seams[i].b]);
	if (acc.count < RP_JOIN_LEAST)
		return 0;
	for (k = 0; k < 3; k++)
	{
		join->centre[k] = ((acc.lo[k] + acc.hi[k]) * 0.5f + acc.sum[k] / acc.count) * 0.5f;
		if (!isfinite (join->centre[k]))
			return 0;
	}
	join->a = seams[0].pa;
	join->b = seams[0].pb;
	join->pairs = acc.count;
	return 1;
}

int RP_JoinCentres (const rp_seam_t *seams, int num_seams, const float (*at)[3], int num_points, rpose_join_t *joins, int max_joins)
{
	int		i = 0, n = 0;

	if (!seams || !at || !joins)
		return 0;
	while (i < num_seams && n < max_joins)
	{
		int		end = i + 1;

		while (end < num_seams && seams[end].pa == seams[i].pa && seams[end].pb == seams[i].pb)
			end++;
		if (Join_Make (seams + i, end - i, at, num_points, &joins[n]))
			n++;
		i = end;
	}
	return n;
}
