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
// unit tests of the entity pose data's checks and posing (ref_gl/gl_rposecore.c). Every input comes from a table or a
// small builder; the expected values are written here by hand.
//
// Partitions (function, partition, case):
//   RP_SetCheck        NULL, size below refs, negative counts, counts above the limits, a NULL array with a count
//                      above 0, a valid set                                                  set_*
//   RP_SetCheckPose    run outside the pieces, near INT_MAX, flags, backlerp, lighting origin     pose_*
//   RP_SetCheckPiece   NaN, infinity, translation past the limit, a long row, mirrored, flat     piece_*
//   RP_CheckRef        reference, pose, first, model kind, frames, run, points, budget           ref_*
//   RP_CheckBinding    handle, point count, NULL arrays, size, piece 64, weights                 binding_*
//   RP_Pose            identity, a turn, a bound point, a singular blend, a tiny piece,
//                      bounds with a hidden piece, non-finite points, no memory                  pose_maths_*
#include <limits.h>
#include <math.h>
#include <string.h>
#include "acutest.h"
#include "../../ref_gl/gl_rposecore.h"
#include "../../ref_gl/q_shared.h"
#include "../../ref_gl/qfiles.h"

static volatile float	vnan, vinf;		// a NaN and an infinity that the compiler does not fold

static void init_nonfinite (void)
{
	vinf = 3.0e38f;
	vinf = vinf * 10.0f;
	vnan = vinf - vinf;
}

static const rpose_piece_t	ident = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};

// a set of one pose of 3 pieces and one reference, all valid
typedef struct
{
	rpose_piece_t	pieces[3];
	rpose_t			pose;
	rpose_ref_t		ref;
	rposes_t		set;
	unsigned char	ok[1];
} fixture_t;

static void fixture (fixture_t *f)
{
	int		i;

	memset (f, 0, sizeof (*f));
	for (i = 0; i < 3; i++)
		f->pieces[i] = ident;
	f->pose.first_piece = 0;
	f->pose.num_pieces = 3;
	f->pose.frame = 1;
	f->pose.oldframe = 0;
	f->pose.backlerp = 0.25f;
	f->ref.pose = 0;
	f->ref.first = 0;
	f->set.size = (int)sizeof (f->set);
	f->set.num_pieces = 3;	f->set.pieces = f->pieces;
	f->set.num_poses = 1;	f->set.poses = &f->pose;
	f->set.num_refs = 1;	f->set.refs = &f->ref;
	f->ok[0] = 1;
}

// ---- RP_SetCheck ----

static void test_set_null (void)
{
	TEST_CHECK (RP_SetCheck (NULL) == RP_SET_NULL);
}

static void test_set_size (void)
{
	fixture_t	f;

	fixture (&f);
	TEST_CHECK (RP_SetCheck (&f.set) == RP_OK);
	f.set.size = (int)sizeof (rposes_t) - 1;
	TEST_CHECK (RP_SetCheck (&f.set) == RP_SET_SIZE);
	f.set.size = 0;
	TEST_CHECK (RP_SetCheck (&f.set) == RP_SET_SIZE);
	f.set.size = -1;
	TEST_CHECK (RP_SetCheck (&f.set) == RP_SET_SIZE);
}

static void test_set_counts (void)
{
	static const struct { int pieces, poses, refs; } bad[] =
	{
		{ -1, 1, 1 }, { 3, -1, 1 }, { 3, 1, -1 }, { INT_MIN, 1, 1 }, { 3, INT_MIN, 1 }, { 3, 1, INT_MIN },
		{ RPOSE_MAX_SCENE_PIECES + 1, 1, 1 }, { 3, RPOSE_MAX_POSES + 1, 1 }, { 3, 1, RPOSE_MAX_REFS + 1 },
		{ INT_MAX, 1, 1 }, { 3, INT_MAX, 1 }, { 3, 1, INT_MAX }
	};
	fixture_t	f;
	int			i;

	for (i = 0; i < (int)(sizeof (bad) / sizeof (bad[0])); i++)
	{
		fixture (&f);
		f.set.num_pieces = bad[i].pieces;
		f.set.num_poses = bad[i].poses;
		f.set.num_refs = bad[i].refs;
		TEST_CHECK (RP_SetCheck (&f.set) == RP_SET_COUNT);
		TEST_MSG ("row %d", i);
	}
	fixture (&f);
	f.set.num_pieces = RPOSE_MAX_SCENE_PIECES;
	f.set.num_poses = RPOSE_MAX_POSES;
	f.set.num_refs = RPOSE_MAX_REFS;
	TEST_CHECK (RP_SetCheck (&f.set) == RP_OK);
	f.set.num_pieces = f.set.num_poses = f.set.num_refs = 0;
	f.set.pieces = NULL; f.set.poses = NULL; f.set.refs = NULL;
	TEST_CHECK (RP_SetCheck (&f.set) == RP_OK);
}

static void test_set_null_arrays (void)
{
	fixture_t	f;

	fixture (&f);
	f.set.pieces = NULL;
	TEST_CHECK (RP_SetCheck (&f.set) == RP_SET_NULL);
	fixture (&f);
	f.set.poses = NULL;
	TEST_CHECK (RP_SetCheck (&f.set) == RP_SET_NULL);
	fixture (&f);
	f.set.refs = NULL;
	TEST_CHECK (RP_SetCheck (&f.set) == RP_SET_NULL);
}

// ---- RP_SetCheckPose ----

static void test_pose_runs (void)
{
	static const struct { int first, num, total; rp_reason_t want; } rows[] =
	{
		{ 0, 3, 3, RP_OK }, { 0, 1, 3, RP_OK }, { 2, 1, 3, RP_OK }, { 1, 2, 3, RP_OK },
		{ 1, 3, 3, RP_POSE_RUN }, { 3, 1, 3, RP_POSE_RUN }, { -1, 1, 3, RP_POSE_RUN }, { 0, 0, 3, RP_POSE_RUN },
		{ 0, -1, 3, RP_POSE_RUN }, { 0, 65, 3, RP_POSE_RUN }, { INT_MAX, 1, 3, RP_POSE_RUN }, { INT_MAX, INT_MAX, 3, RP_POSE_RUN },
		{ INT_MIN, 1, 3, RP_POSE_RUN }, { 0, INT_MAX, 3, RP_POSE_RUN }, { INT_MAX - 1, 2, 3, RP_POSE_RUN }, { 2, 2, 3, RP_POSE_RUN },
		{ 0, 1, 0, RP_POSE_RUN }, { 0, 1, INT_MIN, RP_POSE_RUN }
	};
	fixture_t	f;
	int			i;

	for (i = 0; i < (int)(sizeof (rows) / sizeof (rows[0])); i++)
	{
		fixture (&f);
		f.pose.first_piece = rows[i].first;
		f.pose.num_pieces = rows[i].num;
		TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, rows[i].total) == rows[i].want);
		TEST_MSG ("row %d", i);
	}
}

static void test_pose_fields (void)
{
	fixture_t	f;

	init_nonfinite ();
	fixture (&f);
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_OK);
	TEST_CHECK (RP_SetCheckPose (NULL, f.pieces, 3) == RP_SET_NULL);
	TEST_CHECK (RP_SetCheckPose (&f.pose, NULL, 3) == RP_SET_NULL);
	f.pose.flags = 2;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_POSE_FLAGS);
	f.pose.flags = (int)0x80000000;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_POSE_FLAGS);

	fixture (&f);
	f.pose.backlerp = vnan;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_POSE_BACKLERP);
	f.pose.backlerp = vinf;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_POSE_BACKLERP);
	f.pose.backlerp = -0.01f;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_POSE_BACKLERP);
	f.pose.backlerp = 1.01f;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_POSE_BACKLERP);
	f.pose.backlerp = 1.0f;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_OK);
	f.pose.backlerp = 0.0f;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_OK);

	// the lighting origin is read only when its flag is set
	fixture (&f);
	f.pose.lightorigin[1] = vnan;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_OK);
	f.pose.flags = RPOSE_LIGHTORIGIN;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_POSE_LIGHTORIGIN);
	f.pose.lightorigin[1] = vinf;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_POSE_LIGHTORIGIN);
	f.pose.lightorigin[1] = RPOSE_MAX_COORD * 2;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_POSE_LIGHTORIGIN);
	f.pose.lightorigin[1] = -RPOSE_MAX_COORD;
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_OK);
}

static void test_pose_checks_its_pieces (void)
{
	fixture_t	f;

	fixture (&f);
	f.pieces[2].m[1][1] = -1;			// mirrored: refuses the whole pose
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_PIECE_MIRROR);
	f.pose.num_pieces = 2;				// the run no longer reaches it
	TEST_CHECK (RP_SetCheckPose (&f.pose, f.pieces, 3) == RP_OK);
}

// ---- RP_SetCheckPiece ----

static void test_piece_values (void)
{
	rpose_piece_t	p;
	int				i, j;

	init_nonfinite ();
	TEST_CHECK (RP_SetCheckPiece (NULL) == RP_PIECE_NUMBER);
	TEST_CHECK (RP_SetCheckPiece (&ident) == RP_OK);
	for (i = 0; i < 3; i++)
		for (j = 0; j < 4; j++)
		{
			p = ident;
			p.m[i][j] = vnan;
			TEST_CHECK (RP_SetCheckPiece (&p) == RP_PIECE_NUMBER);
			p = ident;
			p.m[i][j] = -vinf;
			TEST_CHECK (RP_SetCheckPiece (&p) == RP_PIECE_NUMBER);
		}
	p = ident;
	p.m[2][3] = RPOSE_MAX_COORD;
	TEST_CHECK (RP_SetCheckPiece (&p) == RP_OK);
	p.m[2][3] = RPOSE_MAX_COORD * 1.001f;
	TEST_CHECK (RP_SetCheckPiece (&p) == RP_PIECE_COORD);
	p.m[2][3] = -3.0e38f;
	TEST_CHECK (RP_SetCheckPiece (&p) == RP_PIECE_COORD);
	p = ident;
	p.m[0][0] = RPOSE_MAX_SCALE;
	TEST_CHECK (RP_SetCheckPiece (&p) == RP_OK);
	p.m[0][0] = RPOSE_MAX_SCALE * 1.01f;
	TEST_CHECK (RP_SetCheckPiece (&p) == RP_PIECE_SCALE);
	p = ident;
	p.m[1][0] = p.m[1][1] = p.m[1][2] = 10.0f;		// a row of length 17.3 from three small numbers
	TEST_CHECK (RP_SetCheckPiece (&p) == RP_PIECE_SCALE);
	p = ident;
	p.m[2][2] = 3.0e38f;							// its square overflows a float
	TEST_CHECK (RP_SetCheckPiece (&p) == RP_PIECE_SCALE);
}

static void test_piece_mirror_and_flat (void)
{
	rpose_piece_t	p = ident;

	p.m[0][0] = -1;
	TEST_CHECK (RP_SetCheckPiece (&p) == RP_PIECE_MIRROR);
	p = ident;
	p.m[2][2] = 0;
	TEST_CHECK (RP_SetCheckPiece (&p) == RP_PIECE_MIRROR);
	p = ident;
	p.m[0][0] = p.m[1][1] = p.m[2][2] = 0.0001f;		// tiny but a turn-preserving scale
	TEST_CHECK (RP_SetCheckPiece (&p) == RP_OK);
	p = ident;
	p.m[0][0] = 0; p.m[0][1] = 1; p.m[1][0] = -1; p.m[1][1] = 0;		// a quarter turn
	TEST_CHECK (RP_SetCheckPiece (&p) == RP_OK);
}

// ---- RP_CheckRef ----

static signed char	g_pieces[8] = { 0, 0, 1, 1, 2, 2, -1, 2 };

static void model (rp_model_t *m)
{
	memset (m, 0, sizeof (*m));
	m->vertex = 1;
	m->num_frames = 4;
	m->num_points = 8;
	m->piece = g_pieces;
	m->num_pieces = 3;
	m->handle = 7;
	m->bind_top = -1;
}

static void test_ref_set_and_model (void)
{
	fixture_t	f;
	rp_model_t	m;

	fixture (&f);
	model (&m);
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_OK);
	TEST_CHECK (RP_CheckRef (NULL, f.ok, 0, &m, 0) == RP_SET_NULL);
	TEST_CHECK (RP_CheckRef (&f.set, NULL, 0, &m, 0) == RP_SET_NULL);
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, -1, &m, 0) == RP_REF_INDEX);
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 1, &m, 0) == RP_REF_INDEX);
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, INT_MAX, &m, 0) == RP_REF_INDEX);
	f.ref.pose = 1;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_REF_POSE);
	f.ref.pose = -1;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_REF_POSE);
	f.ref.pose = 0;
	f.ok[0] = 0;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_REF_POSE);
	f.ok[0] = 1;
	f.ref.first = 3;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_REF_FIRST);
	f.ref.first = -1;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_REF_FIRST);
	f.ref.first = INT_MAX;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_REF_FIRST);
	f.ref.first = 0;

	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, NULL, 0) == RP_MODEL_KIND);
	m.vertex = 0;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_KIND);
	model (&m);
	m.piece = NULL;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_KIND);
}

static void test_ref_frames (void)
{
	fixture_t	f;
	rp_model_t	m;

	fixture (&f);
	model (&m);
	f.pose.frame = 3;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_OK);
	f.pose.frame = 4;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_FRAME);
	f.pose.frame = -1;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_FRAME);
	f.pose.frame = 0;
	f.pose.oldframe = 4;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_FRAME);
	f.pose.oldframe = INT_MIN;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_FRAME);
}

static void test_ref_run_from_first (void)
{
	fixture_t	f;
	rp_model_t	m;
	rpose_binding_t	b;

	fixture (&f);
	model (&m);
	// the model's 3 pieces fit a run of 3 from 0, not from 1
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_OK);
	f.ref.first = 1;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_PIECES);
	// a binding: only its highest piece counts, from first
	memset (&b, 0, sizeof (b));
	m.binding = &b;
	m.bind_top = 1;							// the run from first 1 has 2 pieces
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_OK);
	m.bind_top = 2;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_PIECES);
	m.bind_top = INT_MAX;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_PIECES);
	// a model with more pieces than a pose can have
	model (&m);
	f.ref.first = 0;
	m.num_pieces = RPOSE_MAX_PIECES;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_PIECES);
	m.num_pieces = INT_MAX;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_PIECES);
}

static void test_ref_points_and_budget (void)
{
	fixture_t	f;
	rp_model_t	m;

	fixture (&f);
	model (&m);
	m.num_points = RM_MAX_POSEVERTS;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_OK);
	m.num_points = RM_MAX_POSEVERTS + 1;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_POINTS);
	m.num_points = 0;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_POINTS);
	m.num_points = -5;
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, 0) == RP_MODEL_POINTS);
	model (&m);
	// the frame's budget: 8 points fit exactly up to RP_FRAME_POINTS
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, RP_FRAME_POINTS - 8) == RP_OK);
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, RP_FRAME_POINTS - 7) == RP_FRAME_BUDGET);
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, RP_FRAME_POINTS) == RP_FRAME_BUDGET);
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, INT_MAX) == RP_FRAME_BUDGET);
	TEST_CHECK (RP_CheckRef (&f.set, f.ok, 0, &m, -1) == RP_FRAME_BUDGET);
}

// ---- RP_CheckBinding ----

typedef struct
{
	unsigned char	pieces[8][4], weights[8][4];
	rpose_binding_t	b;
} bindfix_t;

static void bindfix (bindfix_t *f)
{
	int		i;

	memset (f, 0, sizeof (*f));
	for (i = 0; i < 8; i++)
	{
		f->pieces[i][0] = (unsigned char)(i % 3);
		f->weights[i][0] = 200;
	}
	f->b.size = (int)sizeof (f->b);
	f->b.handle = 7;
	f->b.num_points = 8;
	f->b.pieces = f->pieces;
	f->b.weights = f->weights;
}

static void test_binding_checks (void)
{
	bindfix_t		f;
	rp_model_t		m;
	unsigned char	w[8][4];
	int				top = 99;

	model (&m);
	bindfix (&f);
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_OK);
	TEST_CHECK (RP_CheckBinding (NULL, &m, w, &top) == RP_BIND_NULL);
	TEST_CHECK (RP_CheckBinding (&f.b, NULL, w, &top) == RP_MODEL_KIND);
	TEST_CHECK (RP_CheckBinding (&f.b, &m, NULL, &top) == RP_NO_MEMORY);
	f.b.size = (int)sizeof (rpose_binding_t) - 1;
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_BIND_SIZE);
	bindfix (&f);
	f.b.handle = 6;							// a stale handle
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_BIND_HANDLE);
	bindfix (&f);
	f.b.num_points = 7;
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_BIND_POINTS);
	f.b.num_points = -8;
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_BIND_POINTS);
	f.b.num_points = INT_MAX;
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_BIND_POINTS);
	bindfix (&f);
	f.b.pieces = NULL;
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_BIND_NULL);
	bindfix (&f);
	f.b.weights = NULL;
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_BIND_NULL);
	bindfix (&f);
	f.pieces[3][2] = RPOSE_MAX_PIECES;		// piece 64, though its weight is 0
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_BIND_PIECE);
	f.pieces[3][2] = RPOSE_MAX_PIECES - 1;
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_OK);
}

static void test_binding_weights (void)
{
	bindfix_t		f;
	rp_model_t		m;
	unsigned char	w[8][4];
	int				top = 99, i, k, sum;

	model (&m);
	bindfix (&f);
	f.weights[1][0] = 0;					// a drawn point whose weights are all 0
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_BIND_WEIGHT);
	bindfix (&f);
	f.weights[6][0] = 0;					// point 6 is not drawn (piece -1): weights of 0 are no refusal
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_OK);
	TEST_CHECK (w[6][0] == 0 && w[6][1] == 0 && w[6][2] == 0 && w[6][3] == 0);

	// every point sums to 255 after, with the odd sums rounded
	bindfix (&f);
	f.weights[0][0] = 1; f.weights[0][1] = 1; f.weights[0][2] = 1;				// 85 each
	f.weights[1][0] = 100; f.weights[1][1] = 100; f.weights[1][2] = 100; f.weights[1][3] = 100;
	f.weights[2][0] = 255; f.weights[2][1] = 255; f.weights[2][2] = 255; f.weights[2][3] = 255;
	f.weights[3][0] = 1;
	f.weights[4][0] = 3; f.weights[4][1] = 7;
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_OK);
	for (i = 0; i < 8; i++)
	{
		for (sum = 0, k = 0; k < 4; k++)
			sum += w[i][k];
		TEST_CHECK (sum == 255);
		TEST_MSG ("point %d sums to %d", i, sum);
	}
	TEST_CHECK (w[3][0] == 255);

	// the highest piece a weight above 0 uses: a piece of weight 0 does not count
	bindfix (&f);
	f.pieces[0][1] = 5;						// weight 0
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_OK);
	TEST_CHECK (top == 2);
	f.weights[0][1] = 1;
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_OK);
	TEST_CHECK (top == 5);
	// a point that is not drawn is posed by its weights when it has any, so its pieces count
	f.pieces[6][0] = 9;
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_OK);
	TEST_CHECK (top == 9);
	f.weights[6][0] = 0;
	TEST_CHECK (RP_CheckBinding (&f.b, &m, w, &top) == RP_OK);
	TEST_CHECK (top == 5);
}

// ---- RP_Pose ----

#define NP	4			// points of the posing fixtures

typedef struct
{
	float				pos[NP][3], nrm[NP][3], tan[NP][4];
	signed char			piece[NP];
	rpose_piece_t		run[3];
	unsigned char		bpieces[NP][4], bweights[NP][4];
	rpose_binding_t		bind;
	float				opos[NP][3], onrm[NP][3], otan[NP][4];
	rp_job_t			job;
	rp_out_t			out;
} posefix_t;

static void posefix (posefix_t *f)
{
	int		i;

	memset (f, 0, sizeof (*f));
	for (i = 0; i < NP; i++)
	{
		f->pos[i][0] = (float)(i + 1);
		f->pos[i][1] = (float)(2 * i);
		f->pos[i][2] = -1.0f;
		f->nrm[i][0] = 1.0f;
		f->tan[i][1] = 1.0f;
		f->tan[i][3] = -1.0f;
		f->piece[i] = (signed char)(i < 2 ? 0 : 1);
	}
	for (i = 0; i < 3; i++)
		f->run[i] = ident;
	f->bind.size = (int)sizeof (f->bind);
	f->bind.num_points = NP;
	f->bind.pieces = f->bpieces;
	f->bind.weights = f->bweights;
	f->job.num_points = NP;
	f->job.pos = f->pos;
	f->job.nrm = f->nrm;
	f->job.tan = f->tan;
	f->job.piece = f->piece;
	f->job.run = f->run;
	f->job.num_run = 3;
	f->out.pos = f->opos;
	f->out.nrm = f->onrm;
	f->out.tan = f->otan;
}

static int near3 (const float *a, float x, float y, float z)
{
	return fabsf (a[0] - x) < 1e-5f && fabsf (a[1] - y) < 1e-5f && fabsf (a[2] - z) < 1e-5f;
}

static int all_finite (const posefix_t *f)
{
	int		i, k;

	for (i = 0; i < NP; i++)
		for (k = 0; k < 4; k++)
			if (!isfinite (f->opos[i][k % 3]) || !isfinite (f->onrm[i][k % 3]) || !isfinite (f->otan[i][k]))
				return 0;
	return 1;
}

static void test_pose_maths_identity (void)
{
	posefix_t	f;
	int			i;

	posefix (&f);
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	for (i = 0; i < NP; i++)
	{
		TEST_CHECK (near3 (f.opos[i], f.pos[i][0], f.pos[i][1], f.pos[i][2]));
		TEST_CHECK (near3 (f.onrm[i], 1, 0, 0));
		TEST_CHECK (near3 (f.otan[i], 0, 1, 0) && f.otan[i][3] == -1.0f);
	}
	TEST_CHECK (near3 (f.out.mins, 1, 0, -1));
	TEST_CHECK (near3 (f.out.maxs, 4, 6, -1));
}

static void test_pose_maths_turn (void)
{
	posefix_t	f;

	posefix (&f);
	// piece 1 turns a quarter about z (x -> y) and moves by (10, 0, 0)
	f.run[1].m[0][0] = 0; f.run[1].m[0][1] = -1; f.run[1].m[0][3] = 10;
	f.run[1].m[1][0] = 1; f.run[1].m[1][1] = 0;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	TEST_CHECK (near3 (f.opos[0], 1, 0, -1));						// piece 0 stays
	TEST_CHECK (near3 (f.opos[2], 10 - 4, 3, -1));					// (3,4,-1) -> (-4,3,-1) + (10,0,0)
	TEST_CHECK (near3 (f.onrm[2], 0, 1, 0));
	TEST_CHECK (near3 (f.otan[2], -1, 0, 0) && f.otan[2][3] == -1.0f);
	TEST_CHECK (near3 (f.onrm[0], 1, 0, 0));
}

static void test_pose_maths_bound (void)
{
	posefix_t	f;
	int			i;

	posefix (&f);
	f.run[0].m[0][3] = 10;							// piece 0 moves by +10 in x, piece 1 by -10
	f.run[1].m[0][3] = -10;
	for (i = 0; i < NP; i++)
	{
		f.bpieces[i][0] = 0;
		f.bpieces[i][1] = 1;
		f.bweights[i][0] = 255;
	}
	f.bweights[1][0] = 128; f.bweights[1][1] = 127;					// halfway
	f.bweights[2][0] = 0;   f.bweights[2][1] = 255;
	f.job.binding = &f.bind;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	TEST_CHECK (near3 (f.opos[0], 11, 0, -1));
	TEST_CHECK (fabsf (f.opos[1][0] - (2 + 10 * (128 - 127) / 255.0f)) < 1e-4f);
	TEST_CHECK (near3 (f.opos[2], -7, 4, -1));
	TEST_CHECK (near3 (f.onrm[1], 1, 0, 0));					// a turn-free blend leaves the normal
	// a point no triangle uses follows its weights, or the run's piece 0 when all four are 0
	f.piece[3] = -1;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	TEST_CHECK (near3 (f.opos[3], 14, 6, -1));
	f.bweights[3][0] = 0;
	f.bpieces[3][0] = 1;
	f.bweights[3][1] = 255;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	TEST_CHECK (near3 (f.opos[3], -6, 6, -1));
	f.bweights[3][1] = 0;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	TEST_CHECK (near3 (f.opos[3], 14, 6, -1));
}

static void test_pose_maths_singular_and_tiny (void)
{
	posefix_t	f;
	int			i;

	// two pieces half a turn apart with equal weights (given as the posing reads them, so not summing to 255): the
	// blended 3x3 is exactly zero, and the normal and tangent stay zero
	posefix (&f);
	f.run[1].m[0][0] = -1; f.run[1].m[1][1] = -1; f.run[1].m[2][2] = -1;
	for (i = 0; i < NP; i++)
	{
		f.bpieces[i][0] = 0;
		f.bpieces[i][1] = 1;
		f.bweights[i][0] = 100;
		f.bweights[i][1] = 100;
	}
	f.job.binding = &f.bind;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	TEST_CHECK (all_finite (&f));
	TEST_CHECK (near3 (f.onrm[0], 0, 0, 0) && near3 (f.otan[0], 0, 0, 0));
	// weights 128:127 leave a 255th of one piece: still a direction, of unit length
	for (i = 0; i < NP; i++)
	{
		f.bweights[i][0] = 128;
		f.bweights[i][1] = 127;
	}
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	TEST_CHECK (fabsf (fabsf (f.onrm[0][0]) - 1.0f) < 1e-5f);

	// a flat piece (the checks refuse it; the posing must survive it): the position goes to the translation, the
	// normal and the tangent stay zero, the tangent's handedness stays
	posefix (&f);
	for (i = 0; i < 3; i++)
		memset (f.run[0].m[i], 0, sizeof (f.run[0].m[i]));
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	TEST_CHECK (all_finite (&f));
	TEST_CHECK (near3 (f.onrm[0], 0, 0, 0) && near3 (f.otan[0], 0, 0, 0) && f.otan[0][3] == -1.0f);
	TEST_CHECK (near3 (f.opos[0], 0, 0, 0));

	// a tiny scale keeps finite normals
	posefix (&f);
	for (i = 0; i < 3; i++)
		f.run[0].m[i][i] = 1e-12f;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	TEST_CHECK (all_finite (&f));
	TEST_CHECK (fabsf (f.onrm[0][0]) <= 1.0f);
}

static void test_pose_maths_bounds_hidden (void)
{
	posefix_t	f;

	posefix (&f);
	f.pos[3][0] = 100;								// point 3 is piece 1
	f.job.hidden = 2;								// piece 1 is hidden
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	TEST_CHECK (near3 (f.out.maxs, 2, 2, -1));
	f.job.hidden = 0;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	TEST_CHECK (near3 (f.out.maxs, 100, 6, -1));
	// every piece hidden, or no point drawn: no bounds
	f.job.hidden = 3;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_BOUNDS);
	f.job.hidden = 0;
	memset (f.piece, -1, sizeof (f.piece));
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_BOUNDS);
}

static void test_pose_maths_bad_model_points (void)
{
	posefix_t	f;

	init_nonfinite ();
	posefix (&f);
	f.pos[1][2] = vnan;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_BOUNDS);
	posefix (&f);
	f.pos[2][0] = vinf;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_BOUNDS);
	posefix (&f);
	f.pos[2][0] = 3.0e38f;							// finite, but a piece's scale makes it infinite
	f.run[1].m[0][0] = 10;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_BOUNDS);
	// a non-finite point of a hidden piece does not matter for the bounds, and a bad normal comes out zero
	posefix (&f);
	f.pos[3][1] = vnan;
	f.job.hidden = 2;
	f.nrm[3][0] = vnan;
	f.tan[3][2] = vinf;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	TEST_CHECK (near3 (f.onrm[3], 0, 0, 0) && near3 (f.otan[3], 0, 0, 0));
}

static void test_pose_maths_refusals (void)
{
	posefix_t	f;

	posefix (&f);
	f.out.pos = NULL;							// the caller's allocation failed
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_NO_MEMORY);
	posefix (&f);
	f.out.tan = NULL;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_NO_MEMORY);
	f.job.tan = NULL;						// no tangents: none written
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_OK);
	posefix (&f);
	f.job.num_run = 1;						// piece 1 is not in the run
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_MODEL_PIECES);
	posefix (&f);
	f.job.num_run = 0;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_POSE_RUN);
	posefix (&f);
	f.job.num_points = 0;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_MODEL_POINTS);
	f.job.num_points = RM_MAX_POSEVERTS + 1;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_MODEL_POINTS);
	TEST_CHECK (RP_Pose (NULL, &f.out) == RP_MODEL_KIND);
	posefix (&f);
	f.job.binding = &f.bind;
	f.bind.num_points = NP + 1;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_BIND_POINTS);
	f.bind.num_points = NP;
	f.bpieces[0][0] = 2;						// a bound piece past the run of 2
	f.bweights[0][0] = 255;
	f.job.num_run = 2;
	TEST_CHECK (RP_Pose (&f.job, &f.out) == RP_MODEL_PIECES);
}

static void test_reason_text (void)
{
	int		i;

	TEST_CHECK (RP_ReasonText (RP_OK)[0] == '\0');
	TEST_CHECK (RP_ReasonText (RP_NUM_REASONS)[0] == '\0');
	for (i = 1; i < RP_NUM_REASONS; i++)
		TEST_CHECK (RP_ReasonText ((rp_reason_t)i)[0] != '\0');
}

TEST_LIST = {
	{ "set_null", test_set_null },
	{ "set_size", test_set_size },
	{ "set_counts", test_set_counts },
	{ "set_null_arrays", test_set_null_arrays },
	{ "pose_runs", test_pose_runs },
	{ "pose_fields", test_pose_fields },
	{ "pose_checks_its_pieces", test_pose_checks_its_pieces },
	{ "piece_values", test_piece_values },
	{ "piece_mirror_and_flat", test_piece_mirror_and_flat },
	{ "ref_set_and_model", test_ref_set_and_model },
	{ "ref_frames", test_ref_frames },
	{ "ref_run_from_first", test_ref_run_from_first },
	{ "ref_points_and_budget", test_ref_points_and_budget },
	{ "binding_checks", test_binding_checks },
	{ "binding_weights", test_binding_weights },
	{ "pose_maths_identity", test_pose_maths_identity },
	{ "pose_maths_turn", test_pose_maths_turn },
	{ "pose_maths_bound", test_pose_maths_bound },
	{ "pose_maths_singular_and_tiny", test_pose_maths_singular_and_tiny },
	{ "pose_maths_bounds_hidden", test_pose_maths_bounds_hidden },
	{ "pose_maths_bad_model_points", test_pose_maths_bad_model_points },
	{ "pose_maths_refusals", test_pose_maths_refusals },
	{ "reason_text", test_reason_text },
	{ NULL, NULL }
};
