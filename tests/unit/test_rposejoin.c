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
// unit tests of where the pieces of a body join (ref_gl/gl_rposejoin.c)
#include "acutest.h"
#include "../../ref_gl/gl_rposecore.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "../../ref_gl/q_shared.h"
#include "../../ref_gl/qfiles.h"

#define MAXP		4096
#define MAXSEAMS	RP_MAX_SEAM_PAIRS

// a body as the test builds it: points per sampled frame, the piece of each
typedef struct
{
	int		n, nf;
	float	pts[RP_JOIN_FRAMES][MAXP][3];
	short	piece[MAXP];
} body_t;

static body_t		body;
static rp_seam_t	seams[MAXSEAMS];
static rpose_join_t	joins[RPOSE_MAX_JOINS];
static int			work[(2 * MAXP * 2 + MAXP)];

static void Body_Clear (int num_frames)
{
	memset (&body, 0, sizeof (body));
	body.nf = num_frames;
}

// the same point in every frame
static int Body_Add (int piece, float x, float y, float z)
{
	int		f, n = body.n++;

	for (f = 0; f < body.nf; f++)
	{
		body.pts[f][n][0] = x;
		body.pts[f][n][1] = y;
		body.pts[f][n][2] = z;
	}
	body.piece[n] = (short)piece;
	return n;
}

static int Body_Seams (const rp_seam_t *welded, int num_welded, int max_seams)
{
	const float	(*frames[RP_JOIN_FRAMES])[3];
	rp_join_in_t	in;
	int				f;

	for (f = 0; f < body.nf; f++)
		frames[f] = body.pts[f];
	in.num_points = body.n;
	in.piece = body.piece;
	in.num_frames = body.nf;
	in.points = frames;
	in.num_welded = num_welded;
	in.welded = welded;
	return RP_JoinSeams (&in, work, sizeof (work), seams, max_seams);
}

// a seam: n pairs of points of two pieces, each pair 0.2 apart along x, spaced along y
static void Body_Seam (int pa, int pb, int n, float x, float y0)
{
	int		i;

	for (i = 0; i < n; i++)
	{
		Body_Add (pa, x, y0 + i * 2.0f, 0);
		Body_Add (pb, x + 0.2f, y0 + i * 2.0f, 0);
	}
}

static int Find (int num_seams)
{
	return RP_JoinCentres (seams, num_seams, body.pts[0], body.n, joins, RPOSE_MAX_JOINS);
}

static void test_split_seam (void)
{
	int		n;

	Body_Clear (1);
	Body_Seam (0, 1, 6, 10, 0);
	n = Body_Seams (NULL, 0, MAXSEAMS);
	TEST_CHECK (n == 6);
	TEST_CHECK (Find (n) == 1);
	TEST_CHECK (joins[0].a == 0 && joins[0].b == 1 && joins[0].pairs == 6);
	TEST_CHECK (fabsf (joins[0].centre[0] - 10.1f) < 0.01f);
	TEST_CHECK (fabsf (joins[0].centre[1] - 5.0f) < 0.01f);
	TEST_CHECK (fabsf (joins[0].centre[2]) < 0.01f);
}

// legs, body and head numbered over the body: the waist between 0 and 1, the neck between 1 and 2
static void test_three_models (void)
{
	Body_Clear (3);
	Body_Seam (1, 2, 5, 30, 0);		// neck, added before the waist: the order is by pieces, not by points
	Body_Seam (0, 1, 5, 10, 0);
	Body_Seam (0, 2, 2, 60, 0);		// two pairs only: not a join
	TEST_CHECK (Find (Body_Seams (NULL, 0, MAXSEAMS)) == 2);
	TEST_CHECK (joins[0].a == 0 && joins[0].b == 1);
	TEST_CHECK (joins[1].a == 1 && joins[1].b == 2);
	TEST_CHECK (fabsf (joins[1].centre[0] - 30.1f) < 0.01f);
}

static void test_welded (void)
{
	rp_seam_t	w[6];
	int			i, n;

	Body_Clear (1);
	for (i = 0; i < 6; i++)
	{
		int		p = Body_Add (i & 1 ? 3 : 0, (float)i * 5, 0, 0);

		w[i].a = w[i].b = p;
		w[i].pa = i & 1 ? 3 : 0;
		w[i].pb = i & 1 ? 0 : 3;		// given in either order
	}
	n = Body_Seams (w, 6, MAXSEAMS);
	TEST_CHECK (n == 6);
	TEST_CHECK (seams[0].pa == 0 && seams[0].pb == 3 && seams[1].pa == 0 && seams[1].pb == 3);
	TEST_CHECK (Find (n) == 1 && joins[0].a == 0 && joins[0].b == 3 && joins[0].pairs == 6);
	TEST_CHECK (Body_Seams (w, 6, 4) == RP_JOIN_LIST_FULL);
	// a welded pair that is not of this body is the caller's fault: no joins
	w[0].a = 99;
	TEST_CHECK (Body_Seams (w, 6, MAXSEAMS) == RP_JOIN_BAD_INPUT);
}

static void test_one_frame_only (void)
{
	int		i;

	Body_Clear (3);
	Body_Seam (0, 1, 6, 10, 0);
	for (i = 0; i < body.n; i += 2)
		body.pts[1][i + 1][0] += 5;		// the second piece's points leave in the middle frame
	TEST_CHECK (Body_Seams (NULL, 0, MAXSEAMS) == 0);
	TEST_CHECK (Find (0) == 0);
}

static void test_too_few_pairs (void)
{
	Body_Clear (1);
	Body_Seam (0, 1, RP_JOIN_LEAST - 1, 10, 0);
	TEST_CHECK (Find (Body_Seams (NULL, 0, MAXSEAMS)) == 0);
	Body_Seam (0, 1, 1, 10, 100);
	TEST_CHECK (Find (Body_Seams (NULL, 0, MAXSEAMS)) == 1);
}

static void test_unusable_points (void)
{
	int		n;

	Body_Clear (2);
	Body_Seam (0, 1, 6, 10, 0);
	body.pts[0][0][1] = NAN;				// pair 0 gone in the first frame
	body.pts[1][2][2] = 1e30f;				// pair 1 gone in the second
	body.pts[0][4][0] = INFINITY;			// pair 2 gone
	n = Body_Seams (NULL, 0, MAXSEAMS);
	TEST_CHECK (n == 3);
	TEST_CHECK (Find (n) == 0);				// below the least
	// two of them beyond the range together stay apart, never joined
	Body_Clear (1);
	Body_Add (0, 1e30f, 1e30f, 1e30f);
	Body_Add (1, 1e30f, 1e30f, 1e30f);
	Body_Add (0, RPOSE_MAX_COORD * 2, 0, 0);
	Body_Add (1, RPOSE_MAX_COORD * 2, 0, 0);
	TEST_CHECK (Body_Seams (NULL, 0, MAXSEAMS) == 0);
}

static void test_whole_range (void)
{
	int		i, n;

	Body_Clear (1);
	for (i = 0; i < 6; i++)
	{
		float	x = i & 1 ? RPOSE_MAX_COORD : -RPOSE_MAX_COORD;

		Body_Add (0, x, -x, x);
		Body_Add (1, x, -x, x > 0 ? x - 0.3f : x + 0.3f);
		Body_Add (0, i * 10000.0f, 0, 0);		// spread out, no neighbours
	}
	n = Body_Seams (NULL, 0, MAXSEAMS);
	TEST_CHECK (n == 18);		// three points of each piece at each of two corners
	TEST_CHECK (Find (n) == 1 && joins[0].pairs == 18);
}

static void test_all_at_one_spot (void)
{
	int		i;

	Body_Clear (1);
	for (i = 0; i < 100; i++)
		Body_Add (i & 1, 5, 5, 5);
	TEST_CHECK (Body_Seams (NULL, 0, 100) == RP_JOIN_LIST_FULL);
	TEST_CHECK (Body_Seams (NULL, 0, MAXSEAMS) == RP_JOIN_CANDIDATES_SPENT);	// 2500 pairs would be found: the budget is 16 * 100
}

static void test_apart_in_second_frame (void)
{
	int		i;

	Body_Clear (2);
	for (i = 0; i < 200; i++)
	{
		int		p = Body_Add (i & 1, 5, 5, 5);

		body.pts[1][p][0] += (i & 1) * 10.0f;
	}
	TEST_CHECK (Body_Seams (NULL, 0, MAXSEAMS) == RP_JOIN_CANDIDATES_SPENT);
}

// n points of one piece in one cell are n * n / 2 chain entries, past the scan budget of RP_JOIN_SCANS * n
static void test_one_piece (void)
{
	const int	n = RP_JOIN_SCANS * 8;
	int			i;

	Body_Clear (1);
	for (i = 0; i < n; i++)
		Body_Add (0, 1, 1, 1);
	TEST_CHECK (Body_Seams (NULL, 0, MAXSEAMS) == RP_JOIN_SCANS_SPENT);
	Body_Clear (1);
	for (i = 0; i < n; i++)
		Body_Add (-1, 1, 1, 1);							// no piece: no part
	TEST_CHECK (Body_Seams (NULL, 0, MAXSEAMS) == 0);
}

static void test_work_memory (void)
{
	const float		(*frames[1])[3];
	rp_join_in_t	in;

	Body_Clear (1);
	Body_Seam (0, 1, 6, 10, 0);
	frames[0] = body.pts[0];
	in.num_points = body.n;
	in.piece = body.piece;
	in.num_frames = 1;
	in.points = frames;
	in.num_welded = 0;
	in.welded = NULL;
	TEST_CHECK (RP_JoinSeams (&in, NULL, 0, seams, MAXSEAMS) == RP_JOIN_BAD_INPUT);
	TEST_CHECK (RP_JoinSeams (&in, work, RP_JoinWorkSize (body.n) - 1, seams, MAXSEAMS) == RP_JOIN_BAD_INPUT);
	TEST_CHECK (RP_JoinSeams (&in, (char *)work + 1, sizeof (work) - 1, seams, MAXSEAMS) == RP_JOIN_BAD_INPUT);
	TEST_CHECK (RP_JoinSeams (&in, work, RP_JoinWorkSize (body.n), seams, MAXSEAMS) == 6);
	TEST_CHECK (RP_JoinWorkSize (RM_MAX_POSEVERTS + 1) == 0 && RP_JoinWorkSize (0) == 0);
	TEST_CHECK (RP_JoinWorkSize (RM_MAX_POSEVERTS) > 0);
	in.num_points = RM_MAX_POSEVERTS + 1;
	TEST_CHECK (RP_JoinSeams (&in, work, sizeof (work), seams, MAXSEAMS) == RP_JOIN_BAD_INPUT);
	in.num_points = 0;
	TEST_CHECK (RP_JoinSeams (&in, NULL, 0, seams, MAXSEAMS) == 0);		// no points need no work memory
	in.num_points = body.n;
	in.num_frames = 0;
	TEST_CHECK (RP_JoinSeams (&in, work, sizeof (work), seams, MAXSEAMS) == RP_JOIN_BAD_INPUT);
	in.num_frames = RP_JOIN_FRAMES + 1;
	TEST_CHECK (RP_JoinSeams (&in, work, sizeof (work), seams, MAXSEAMS) == RP_JOIN_BAD_INPUT);
	TEST_CHECK (*RP_JoinStopText (RP_JOIN_BAD_INPUT) && !*RP_JoinStopText (0));
}

static unsigned	rng = 12345;

static float Rand (float scale)
{
	rng = rng * 1664525u + 1013904223u;
	return (float)(rng >> 8) / (float)(1 << 24) * scale;
}

// random points in a box: the grid finds the pairs an all-pairs search finds
static void test_random_against_all_pairs (void)
{
	static unsigned char	found[2048][2048];
	int		i, j, f, n, expect = 0, ok = 1;

	memset (found, 0, sizeof (found));
	Body_Clear (3);
	for (i = 0; i < 2048; i++)
		Body_Add ((int)Rand (12), Rand (20) - 10, Rand (20) - 10, Rand (20) - 10);
	for (f = 1; f < 3; f++)
		for (i = 0; i < 2048; i++)
			for (j = 0; j < 3; j++)
				body.pts[f][i][j] = body.pts[0][i][j] + Rand (0.3f) - 0.15f;
	n = Body_Seams (NULL, 0, MAXSEAMS);
	TEST_CHECK (n > 20);
	for (i = 0; i < n; i++)
		found[seams[i].a < seams[i].b ? seams[i].a : seams[i].b][seams[i].a < seams[i].b ? seams[i].b : seams[i].a]++;
	for (i = 0; i < 2048; i++)
		for (j = i + 1; j < 2048; j++)
		{
			int		close = body.piece[i] != body.piece[j];

			for (f = 0; f < 3 && close; f++)
			{
				float	d[3] = { body.pts[f][i][0] - body.pts[f][j][0], body.pts[f][i][1] - body.pts[f][j][1], body.pts[f][i][2] - body.pts[f][j][2] };

				close = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= RP_JOIN_REACH * RP_JOIN_REACH;
			}
			expect += close;
			ok &= found[i][j] == close;
		}
	TEST_CHECK (ok);
	TEST_CHECK (expect == n);
}

static void test_join_frames (void)
{
	int		f[RP_JOIN_FRAMES], i;

	TEST_CHECK (RP_JoinFrames (0, f) == 0 && RP_JoinFrames (-3, f) == 0);
	TEST_CHECK (RP_JoinFrames (1, f) == 1 && f[0] == 0);
	TEST_CHECK (RP_JoinFrames (8, f) == 8);
	for (i = 0; i < 8; i++)
		TEST_CHECK (f[i] == i);
	TEST_CHECK (RP_JoinFrames (9, f) == 8);
	TEST_CHECK (f[0] == 0 && f[1] == 1 && f[2] == 2 && f[7] == 8);
	TEST_CHECK (RP_JoinFrames (200, f) == 8);
	TEST_CHECK (f[0] == 0 && f[1] == 28 && f[3] == 85 && f[7] == 199);
	TEST_CHECK (RP_JoinFrames (0x7fffffff, f) == 8 && f[7] == 0x7ffffffe);
}

static void test_centres_limits (void)
{
	rp_seam_t	list[40];
	int			i;

	// 12 piece pairs of 4 seam pairs each, cut off at max_joins; and a centre that is not finite drops its join
	for (i = 0; i < 40; i++)
	{
		list[i].a = i;
		list[i].b = i + 1;
		list[i].pa = (short)(i / 4);
		list[i].pb = (short)(i / 4 + 1);
	}
	memset (body.pts[0], 0, sizeof (body.pts[0]));
	TEST_CHECK (RP_JoinCentres (list, 40, body.pts[0], MAXP, joins, 3) == 3);
	TEST_CHECK (joins[2].a == 2 && joins[2].b == 3);
	TEST_CHECK (RP_JoinCentres (list, 40, body.pts[0], MAXP, joins, 64) == 10);
	// seam points outside at are left out: the fifth piece pair keeps three of its four
	TEST_CHECK (RP_JoinCentres (list, 40, body.pts[0], 20, joins, 64) == 4);
	body.pts[0][17][0] = INFINITY;
	TEST_CHECK (RP_JoinCentres (list, 40, body.pts[0], MAXP, joins, 64) == 9);
	TEST_CHECK (RP_JoinCentres (NULL, 0, body.pts[0], MAXP, joins, 64) == 0);
}

// a full list of seam pairs, each of its own piece pair: no joins, in one pass over the list
static void test_centres_distinct_pairs (void)
{
	int		i;

	for (i = 0; i < MAXSEAMS; i++)
	{
		seams[i].a = seams[i].b = 0;
		seams[i].pa = (short)(i / 64);
		seams[i].pb = (short)(64 + i % 64);
	}
	memset (body.pts[0], 0, sizeof (body.pts[0]));
	TEST_CHECK (RP_JoinCentres (seams, MAXSEAMS, body.pts[0], 1, joins, RPOSE_MAX_JOINS) == 0);
}

TEST_LIST = {
	{ "split_seam", test_split_seam },
	{ "three_models", test_three_models },
	{ "welded", test_welded },
	{ "one_frame_only", test_one_frame_only },
	{ "too_few_pairs", test_too_few_pairs },
	{ "unusable_points", test_unusable_points },
	{ "whole_range", test_whole_range },
	{ "all_at_one_spot", test_all_at_one_spot },
	{ "apart_in_second_frame", test_apart_in_second_frame },
	{ "one_piece", test_one_piece },
	{ "work_memory", test_work_memory },
	{ "random_against_all_pairs", test_random_against_all_pairs },
	{ "join_frames", test_join_frames },
	{ "centres_limits", test_centres_limits },
	{ "centres_distinct_pairs", test_centres_distinct_pairs },
	{ NULL, NULL }
};
