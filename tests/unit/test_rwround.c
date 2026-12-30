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
// unit tests of the rounds of the world's deferred draws (ref_gl/gl_rwround.c): the cells a round marks, the uploads
// that meet them, and the footprint of a draw's lightmap coordinates
#include <math.h>
#include "acutest.h"
#include "../../ref_gl/gl_rwround.h"

#define PAGE	128		// the lightmap pages' least size
#define WIDE	256		// the width of a page twice as wide as it is tall

static unsigned	cells[(WIDE / RWR_CELL) * (PAGE / RWR_CELL) / 32];

static rwrrect_t rect (int x0, int y0, int x1, int y1)
{
	rwrrect_t	r = { x0, y0, x1, y1 };

	return r;
}

static int same_rect (rwrrect_t a, rwrrect_t b)
{
	return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1;
}

// the coordinates of texel centres x0 .. x1 and y0 .. y1 of a PAGE x PAGE page
static rwrcoords_t centres (int x0, int y0, int x1, int y1)
{
	rwrcoords_t	c = { (x0 + 0.5f) / PAGE, (y0 + 0.5f) / PAGE, (x1 + 0.5f) / PAGE, (y1 + 0.5f) / PAGE };

	return c;
}

static void test_cell_words (void)
{
	TEST_CHECK (RWR_CellWords (128, 128) == 2);			// 8 x 8 cells
	TEST_CHECK (RWR_CellWords (100, 60) == 1);			// 7 x 4 cells
	TEST_CHECK (RWR_CellWords (2048, 2048) == 512);
	TEST_CHECK (RWR_CellWords (0, 128) == 0);
	TEST_CHECK (RWR_CellWords (128, -1) == 0);
	TEST_CHECK (RWR_CellWords (1 << 20, 128) == 0);		// wider than any page
}

static void test_an_empty_round_meets_nothing (void)
{
	rwrround_t	r;

	RWR_Start (&r, cells, PAGE, PAGE);
	TEST_CHECK (!RWR_Meets (&r, rect (0, 0, PAGE, PAGE)));
}

static void test_an_upload_meets_a_marked_cell (void)
{
	rwrround_t	r;

	RWR_Start (&r, cells, PAGE, PAGE);
	RWR_Mark (&r, rect (20, 20, 30, 30));					// cell (1, 1)
	TEST_CHECK (RWR_Meets (&r, rect (31, 31, 32, 32)));		// the same cell: coarser than the texels, never wrong
	TEST_CHECK (RWR_Meets (&r, rect (0, 0, 17, 17)));		// reaches into it
	TEST_CHECK (!RWR_Meets (&r, rect (0, 0, 16, 16)));		// cell (0, 0) only
	TEST_CHECK (!RWR_Meets (&r, rect (32, 16, 48, 32)));	// the cell beside it
}

static void test_a_cleared_round_meets_nothing (void)
{
	rwrround_t	r;

	RWR_Start (&r, cells, PAGE, PAGE);
	RWR_Mark (&r, rect (0, 0, PAGE, PAGE));
	TEST_CHECK (RWR_Meets (&r, rect (100, 100, 101, 101)));
	RWR_Clear (&r);
	TEST_CHECK (!RWR_Meets (&r, rect (0, 0, PAGE, PAGE)));
}

static void test_rectangles_are_clamped_to_the_page (void)
{
	rwrround_t	r;

	RWR_Start (&r, cells, PAGE, PAGE);
	RWR_Mark (&r, rect (-1000, -1000, 0, 0));				// outside: marks nothing
	RWR_Mark (&r, rect (PAGE, 0, PAGE + 50, PAGE));
	RWR_Mark (&r, rect (40, 40, 30, 50));					// empty
	TEST_CHECK (!RWR_Meets (&r, rect (0, 0, PAGE, PAGE)));
	RWR_Mark (&r, rect (120, 120, 1 << 30, 1 << 30));		// the last cell
	TEST_CHECK (RWR_Meets (&r, rect (-5, -5, 1 << 30, 1 << 30)));
	TEST_CHECK (RWR_Meets (&r, rect (127, 127, 128, 128)));
	TEST_CHECK (!RWR_Meets (&r, rect (0, 0, 112, 128)));
	TEST_CHECK (!RWR_Meets (&r, rect (PAGE, PAGE, PAGE + 10, PAGE + 10)));
}

static void test_a_page_that_is_not_a_whole_number_of_cells (void)
{
	rwrround_t	r;

	RWR_Start (&r, cells, 100, 60);
	RWR_Mark (&r, rect (99, 59, 100, 60));					// the last texel, in the last partial cell
	TEST_CHECK (RWR_Meets (&r, rect (96, 48, 100, 60)));
	TEST_CHECK (!RWR_Meets (&r, rect (0, 0, 96, 60)));
	TEST_CHECK (!RWR_Meets (&r, rect (0, 0, 100, 48)));
}

static void test_a_round_without_cells_meets_every_upload (void)
{
	rwrround_t	r;

	RWR_Start (&r, cells, 1 << 20, PAGE);					// no cells for so wide a page
	RWR_Mark (&r, rect (0, 0, 1, 1));
	TEST_CHECK (RWR_Meets (&r, rect (500, 0, 501, 1)));
}

static void test_a_wide_page_keeps_columns_and_rows_apart (void)
{
	rwrround_t	r;
	rwrcoords_t	c = { 200.5f / WIDE, 100.5f / PAGE, 210.5f / WIDE, 110.5f / PAGE };	// centres 200 .. 210 and 100 .. 110

	RWR_Start (&r, cells, WIDE, PAGE);										// 16 x 8 cells
	RWR_Mark (&r, rect (32, 80, 48, 96));									// column 2, row 5
	TEST_CHECK (RWR_Meets (&r, rect (40, 90, 41, 91)));
	TEST_CHECK (!RWR_Meets (&r, rect (80, 32, 96, 48)));					// column 5, row 2
	TEST_CHECK (same_rect (RWR_Footprint (c, WIDE, PAGE), rect (199, 99, 213, 113)));
}

static void test_a_footprint_is_the_bilinear_reach_and_one_texel (void)
{
	// texel centres 10 .. 20 and 30 .. 33: a lookup at a centre reads that texel and the next one (at weight 0), so
	// texels 10 .. 21 and 30 .. 34, and one more each side
	TEST_CHECK (same_rect (RWR_Footprint (centres (10, 30, 20, 33), PAGE, PAGE), rect (9, 29, 23, 36)));
	// between centres: the texel before and the one after
	{
		rwrcoords_t	c = { 10.75f / PAGE, 40.25f / PAGE, 11.0f / PAGE, 41.75f / PAGE };

		TEST_CHECK (same_rect (RWR_Footprint (c, PAGE, PAGE), rect (9, 38, 13, 44)));
	}
}

static void test_a_footprint_at_the_edge_is_the_whole_page (void)
{
	rwrrect_t	whole = rect (0, 0, PAGE, PAGE);

	TEST_CHECK (same_rect (RWR_Footprint (centres (1, 50, 20, 60), PAGE, PAGE), rect (0, 49, 23, 63)));
	TEST_CHECK (same_rect (RWR_Footprint (centres (0, 50, 20, 60), PAGE, PAGE), whole));
	TEST_CHECK (same_rect (RWR_Footprint (centres (10, 50, 125, 60), PAGE, PAGE), rect (9, 49, PAGE, 63)));
	TEST_CHECK (same_rect (RWR_Footprint (centres (10, 50, 126, 60), PAGE, PAGE), whole));
	TEST_CHECK (same_rect (RWR_Footprint (centres (10, 0, 20, 60), PAGE, PAGE), whole));
	TEST_CHECK (same_rect (RWR_Footprint (centres (10, 50, 20, 127), PAGE, PAGE), whole));
}

static void test_a_coordinate_outside_the_page_or_not_finite_gives_the_whole_page (void)
{
	rwrrect_t	whole = rect (0, 0, PAGE, PAGE);
	rwrcoords_t	c = centres (10, 10, 20, 20);
	rwrcoords_t	empty = { 0.5f, 0.5f, 0.25f, 0.25f };

	c.s0 = -0.01f;
	TEST_CHECK (same_rect (RWR_Footprint (c, PAGE, PAGE), whole));
	c = centres (10, 10, 20, 20);
	c.t1 = 1.5f;
	TEST_CHECK (same_rect (RWR_Footprint (c, PAGE, PAGE), whole));
	c = centres (10, 10, 20, 20);
	c.s1 = NAN;
	TEST_CHECK (same_rect (RWR_Footprint (c, PAGE, PAGE), whole));
	c = centres (10, 10, 20, 20);
	c.t0 = -INFINITY;
	TEST_CHECK (same_rect (RWR_Footprint (c, PAGE, PAGE), whole));
	c = centres (10, 10, 20, 20);
	c.s1 = 1e30f;
	TEST_CHECK (same_rect (RWR_Footprint (c, PAGE, PAGE), whole));
	TEST_CHECK (same_rect (RWR_Footprint (empty, PAGE, PAGE), whole));		// no coordinates at all
}

TEST_LIST = {
	{ "cell_words", test_cell_words },
	{ "an_empty_round_meets_nothing", test_an_empty_round_meets_nothing },
	{ "an_upload_meets_a_marked_cell", test_an_upload_meets_a_marked_cell },
	{ "a_cleared_round_meets_nothing", test_a_cleared_round_meets_nothing },
	{ "rectangles_are_clamped_to_the_page", test_rectangles_are_clamped_to_the_page },
	{ "a_page_that_is_not_a_whole_number_of_cells", test_a_page_that_is_not_a_whole_number_of_cells },
	{ "a_round_without_cells_meets_every_upload", test_a_round_without_cells_meets_every_upload },
	{ "a_wide_page_keeps_columns_and_rows_apart", test_a_wide_page_keeps_columns_and_rows_apart },
	{ "a_footprint_is_the_bilinear_reach_and_one_texel", test_a_footprint_is_the_bilinear_reach_and_one_texel },
	{ "a_footprint_at_the_edge_is_the_whole_page", test_a_footprint_at_the_edge_is_the_whole_page },
	{ "a_coordinate_outside_the_page_or_not_finite_gives_the_whole_page",
		test_a_coordinate_outside_the_page_or_not_finite_gives_the_whole_page },
	{ NULL, NULL }
};
