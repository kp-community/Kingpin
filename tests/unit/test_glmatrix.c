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
// unit tests of the renderer's matrix maths and matrix stacks (ref_gl/gl_matcore.c), against fixed expected values
#include <math.h>
#include <string.h>
#include "acutest.h"
#include "fakes.h"
#include "../../ref_gl/gl_matcore.h"

static const double case_mul_b[16] = { 1.5, 0.25, -2, 0.125,  3, -1, 0.5, 0,  0, 4, 1, -0.75,  10, -20, 30, 1 };

// the view set-up: the rotations and translation R_SetupGL makes
static void case_view (float *m)
{
	GLM_RotateM (m, -90, 1, 0, 0);
	GLM_RotateM (m, 90, 0, 0, 1);
	GLM_RotateM (m, -17.5, 1, 0, 0);
	GLM_RotateM (m, 33, 0, 1, 0);
	GLM_RotateM (m, 200, 0, 0, 1);
	GLM_TranslateM (m, -100.5, 64, -32.25);
}

static void case_axis (float *m)
{
	GLM_RotateM (m, 30, 1, 2, 3);
	GLM_RotateM (m, -271.5, 0, 0.5, -1);
	GLM_RotateM (m, 45, 0, 0, 0);
}

static void case_scale_mul (float *m)
{
	GLM_TranslateM (m, 1, 2, 3);
	GLM_ScaleM (m, 2, -3, 0.5);
	GLM_Mul (m, case_mul_b);
}

// quarter turns are exact (no sin or cos)
static void case_quarter (float *m)
{
	GLM_RotateM (m, -90, 1, 0, 0);
	GLM_RotateM (m, 90, 0, 0, 1);
	GLM_TranslateM (m, 1, 2, 3);
}

// expected results
static const float expect_view[16] = { 0.172291189f, 0.59095335f, 0.788092554f, 0.0f, 0.952215493f, 0.104914986f, -0.286842227f, 0.0f, -0.252193093f, 0.799854338f, -0.544639051f, 0.0f, 51.7597542f, -78.4715576f, -79.9965973f, 1.0f };
static const float expect_axis[16] = { 0.231936857f, -0.763489842f, -0.602734208f, 0.0f, 0.583253622f, 0.605043948f, -0.541975141f, 0.0f, 0.778473198f, -0.225842878f, 0.585640252f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };
static const float expect_quarter[16] = { 0.0f, 0.0f, -1.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, -2.0f, 3.0f, -1.0f, 1.0f };
static const float expect_scale_mul[16] = { 3.125f, -0.5f, -0.625f, 0.125f, 6.0f, 3.0f, 0.25f, 0.0f, -0.75f, -13.5f, -1.75f, -0.75f, 21.0f, 62.0f, 18.0f, 1.0f };
static const double expect_frustum[16] = { 3.3333333333333335, 0.0, 0.0, 0.0, 0.0, 4.4444444444444446, 0.0, 0.0, 0.0, 0.0, -1.0019550342130987, -1.0, 0.0, 0.0, -8.0078201368523949, 0.0 };
static const double expect_ortho[16] = { 0.0031250000000000002, 0.0, 0.0, 0.0, 0.0, -0.0041666666666666666, 0.0, 0.0, 0.0, 0.0, -1.000010000100001e-05, 0.0, -1.0, 1.0, -0.0, 1.0 };

static void identity (float *m)
{
	int		i;

	for (i = 0; i < 16; i++)
		m[i] = (i % 5) == 0;
}

static int same (const float *a, const float *b)
{
	int		i;

	for (i = 0; i < 16; i++)
		if (a[i] != b[i])
			return 0;
	return 1;
}

static int same_double (const double *a, const double *b)
{
	int		i;

	for (i = 0; i < 16; i++)
		if (a[i] != b[i])
			return 0;
	return 1;
}

// equal, allowing for sin and cos differing in the last bit between C libraries
static int close_to (const float *a, const float *b)
{
	int		i;

	for (i = 0; i < 16; i++)
		if (fabsf (a[i] - b[i]) > 1e-6f * (1 + fabsf (b[i])))
			return 0;
	return 1;
}

static void test_view_chain (void)
{
	float	m[16];

	identity (m);
	case_view (m);
	TEST_CHECK (close_to (m, expect_view));
}

static void test_quarter_turns_are_exact (void)
{
	float	m[16];

	identity (m);
	case_quarter (m);
	TEST_CHECK (same (m, expect_quarter));
}

static void test_arbitrary_axis (void)
{
	float	m[16];

	identity (m);
	case_axis (m);
	TEST_CHECK (close_to (m, expect_axis));
}

static void test_translate_scale_multiply (void)
{
	float	m[16];

	identity (m);
	case_scale_mul (m);
	TEST_CHECK (same (m, expect_scale_mul));
}

static void test_projection_matrices (void)
{
	double	b[16];

	GLM_FrustumMatrix (b, -1.2, 1.2, -0.9, 0.9, 4, 4096);
	TEST_CHECK (same_double (b, expect_frustum));
	GLM_OrthoMatrix (b, 0, 640, 480, 0, -99999, 99999);
	TEST_CHECK (same_double (b, expect_ortho));
}

static glmstate_t	st;

static void test_reset (void)
{
	float	id[16];
	int		i;

	identity (id);
	GLMC_Reset (&st);
	for (i = 0; i < 3; i++)
	{
		TEST_CHECK (same (GLMC_Top (&st, i), id));
		TEST_CHECK (GLMC_Serial (&st, i) != 0);
	}
	TEST_CHECK (same (GLMC_ModelView (&st), id));
}

static void test_modelview_is_view_times_model (void)
{
	float	view[16], model[16], expect[16];
	double	b[16];
	int		i;

	GLMC_Reset (&st);
	identity (view);
	case_view (view);
	GLMC_Load (&st, GLMC_VIEW, view);
	identity (model);
	case_scale_mul (model);
	GLMC_Translate (&st, GLMC_MODEL, 1, 2, 3);
	GLMC_Scale (&st, GLMC_MODEL, 2, -3, 0.5);
	GLMC_Mul (&st, GLMC_MODEL, case_mul_b);
	TEST_CHECK (same (GLMC_Top (&st, GLMC_MODEL), model));
	memcpy (expect, view, sizeof (expect));
	for (i = 0; i < 16; i++)
		b[i] = model[i];
	GLM_Mul (expect, b);
	TEST_CHECK (same (GLMC_ModelView (&st), expect));
}

static void test_a_model_change_leaves_the_view_serial (void)
{
	unsigned	view, model, projection;

	GLMC_Reset (&st);
	view = GLMC_Serial (&st, GLMC_VIEW);
	model = GLMC_Serial (&st, GLMC_MODEL);
	projection = GLMC_Serial (&st, GLMC_PROJECTION);
	GLMC_Translate (&st, GLMC_MODEL, 1, 0, 0);
	TEST_CHECK (GLMC_Serial (&st, GLMC_VIEW) == view);
	TEST_CHECK (GLMC_Serial (&st, GLMC_MODEL) != model);
	TEST_CHECK (GLMC_Serial (&st, GLMC_PROJECTION) == projection);
	model = GLMC_Serial (&st, GLMC_MODEL);
	GLMC_Translate (&st, GLMC_VIEW, 0, 1, 0);
	TEST_CHECK (GLMC_Serial (&st, GLMC_VIEW) != view);
	TEST_CHECK (GLMC_Serial (&st, GLMC_MODEL) == model);
}

static void test_loading_the_view_clears_the_model (void)
{
	float		id[16], view[16];
	unsigned	model;

	identity (id);
	identity (view);
	case_view (view);
	GLMC_Reset (&st);
	GLMC_Translate (&st, GLMC_MODEL, 5, 6, 7);
	model = GLMC_Serial (&st, GLMC_MODEL);
	GLMC_Load (&st, GLMC_VIEW, view);
	TEST_CHECK (same (GLMC_Top (&st, GLMC_MODEL), id));
	TEST_CHECK (GLMC_Serial (&st, GLMC_MODEL) != model);
	TEST_CHECK (same (GLMC_ModelView (&st), view));
	GLMC_Translate (&st, GLMC_MODEL, 5, 6, 7);
	GLMC_Identity (&st, GLMC_VIEW);
	TEST_CHECK (same (GLMC_Top (&st, GLMC_MODEL), id));
	TEST_CHECK (same (GLMC_Top (&st, GLMC_VIEW), id));
}

static void test_push_and_pop_keep_the_view_and_model_together (void)
{
	float	view[16], model[16];

	identity (view);
	case_view (view);
	GLMC_Reset (&st);
	GLMC_Load (&st, GLMC_VIEW, view);
	GLMC_Translate (&st, GLMC_MODEL, 1, 2, 3);
	memcpy (model, GLMC_Top (&st, GLMC_MODEL), sizeof (model));
	TEST_CHECK (GLMC_Push (&st, GLMC_MODEL));
	GLMC_Identity (&st, GLMC_VIEW);
	GLMC_Rotate (&st, GLMC_MODEL, 20, 0, 0, 1);
	TEST_CHECK (GLMC_Pop (&st, GLMC_VIEW));
	TEST_CHECK (same (GLMC_Top (&st, GLMC_VIEW), view));
	TEST_CHECK (same (GLMC_Top (&st, GLMC_MODEL), model));
}

static void test_a_pop_restores_the_modelview (void)
{
	float	view[16], before[16];

	identity (view);
	case_view (view);
	GLMC_Reset (&st);
	GLMC_Load (&st, GLMC_VIEW, view);
	GLMC_Translate (&st, GLMC_MODEL, 1, 2, 3);
	memcpy (before, GLMC_ModelView (&st), sizeof (before));
	GLMC_Push (&st, GLMC_MODEL);
	GLMC_Rotate (&st, GLMC_MODEL, 20, 0, 0, 1);
	GLMC_Identity (&st, GLMC_VIEW);
	TEST_CHECK (!same (GLMC_ModelView (&st), before));
	GLMC_Pop (&st, GLMC_MODEL);
	TEST_CHECK (same (GLMC_ModelView (&st), before));
}

static void test_the_projection_stack_is_separate (void)
{
	float	proj[16], id[16];

	identity (id);
	identity (proj);
	proj[0] = 3;
	GLMC_Reset (&st);
	GLMC_Load (&st, GLMC_PROJECTION, proj);
	TEST_CHECK (GLMC_Push (&st, GLMC_PROJECTION));
	TEST_CHECK (GLMC_Pop (&st, GLMC_MODEL) == 0);		// nothing pushed on the modelview
	GLMC_Identity (&st, GLMC_PROJECTION);
	TEST_CHECK (GLMC_Pop (&st, GLMC_PROJECTION));
	TEST_CHECK (same (GLMC_Top (&st, GLMC_PROJECTION), proj));
	TEST_CHECK (same (GLMC_Top (&st, GLMC_VIEW), id));
}

static void test_a_full_stack_refuses_a_push (void)
{
	int		i, accepted = 0;

	GLMC_Reset (&st);
	for (i = 0; i < GLMC_DEPTH + 4; i++)
		accepted += GLMC_Push (&st, GLMC_MODEL);
	TEST_CHECK (accepted == GLMC_DEPTH - 1);
	for (i = 0; i < GLMC_DEPTH + 4; i++)
		accepted -= GLMC_Pop (&st, GLMC_VIEW);
	TEST_CHECK (accepted == 0);
}

// the pops of refused pushes come first and pop nothing, so each later pop restores the top its own push saved
static void test_the_pop_of_a_refused_push_pops_nothing (void)
{
	float	saved[16];
	int		i, popped = 0;

	GLMC_Reset (&st);
	GLMC_Translate (&st, GLMC_MODEL, 1, 2, 3);
	memcpy (saved, GLMC_Top (&st, GLMC_MODEL), sizeof (saved));
	for (i = 0; i < GLMC_DEPTH + 4; i++)
	{
		GLMC_Push (&st, GLMC_MODEL);
		GLMC_Translate (&st, GLMC_MODEL, 1, 0, 0);
	}
	for (i = 0; i < 5; i++)
		TEST_CHECK (GLMC_Pop (&st, GLMC_MODEL) == 0);
	for (i = 0; i < GLMC_DEPTH - 1; i++)
		popped += GLMC_Pop (&st, GLMC_MODEL);
	TEST_CHECK (popped == GLMC_DEPTH - 1);
	TEST_CHECK (same (GLMC_Top (&st, GLMC_MODEL), saved));
	TEST_CHECK (GLMC_Pop (&st, GLMC_MODEL) == 0);
}

static void test_a_pop_changes_the_serials (void)
{
	unsigned	view, model;

	GLMC_Reset (&st);
	GLMC_Push (&st, GLMC_MODEL);
	view = GLMC_Serial (&st, GLMC_VIEW);
	model = GLMC_Serial (&st, GLMC_MODEL);
	GLMC_Pop (&st, GLMC_MODEL);
	TEST_CHECK (GLMC_Serial (&st, GLMC_VIEW) != view);
	TEST_CHECK (GLMC_Serial (&st, GLMC_MODEL) != model);
}

static void test_a_serial_is_never_zero (void)
{
	unsigned	last;
	int			i;

	GLMC_Reset (&st);
	st.count[GLMC_MODEL] = 0xFFFFFFFDu;
	for (i = 0; i < 5; i++)
	{
		last = GLMC_Serial (&st, GLMC_MODEL);
		GLMC_Translate (&st, GLMC_MODEL, 1, 0, 0);
		TEST_CHECK (GLMC_Serial (&st, GLMC_MODEL) != 0);
		TEST_CHECK (GLMC_Serial (&st, GLMC_MODEL) != last);
	}
}

TEST_LIST = {
	{ "view_chain", test_view_chain },
	{ "quarter_turns_are_exact", test_quarter_turns_are_exact },
	{ "arbitrary_axis", test_arbitrary_axis },
	{ "translate_scale_multiply", test_translate_scale_multiply },
	{ "projection_matrices", test_projection_matrices },
	{ "reset", test_reset },
	{ "modelview_is_view_times_model", test_modelview_is_view_times_model },
	{ "a_model_change_leaves_the_view_serial", test_a_model_change_leaves_the_view_serial },
	{ "loading_the_view_clears_the_model", test_loading_the_view_clears_the_model },
	{ "push_and_pop_keep_the_view_and_model_together", test_push_and_pop_keep_the_view_and_model_together },
	{ "the_projection_stack_is_separate", test_the_projection_stack_is_separate },
	{ "a_pop_restores_the_modelview", test_a_pop_restores_the_modelview },
	{ "a_full_stack_refuses_a_push", test_a_full_stack_refuses_a_push },
	{ "the_pop_of_a_refused_push_pops_nothing", test_the_pop_of_a_refused_push_pops_nothing },
	{ "a_pop_changes_the_serials", test_a_pop_changes_the_serials },
	{ "a_serial_is_never_zero", test_a_serial_is_never_zero },
	{ NULL, NULL }
};
