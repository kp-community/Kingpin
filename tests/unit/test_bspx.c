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
// unit tests of the BSPX lighting lumps (ref_gl/gl_bspx.c): grid lumps written here byte by byte, damaged ones
// included. Every lump is copied into a buffer of exactly its bytes, so AddressSanitizer sees a read past it. The expected
// values are worked out here by hand.
//
// Partitions (id, function, class, representatives, case):
//
//   G01 LGrid_Check   a sound grid                 the counts                                   check_sound
//                                                  bytes after the last leaf                    check_trailing
//   G02 LGrid_Check   the header cut short         0, 40, 44 bytes                              check_header_short
//   G03 LGrid_Check   the spacing                  0, negative, NaN, infinite on each axis      check_dist
//   G04 LGrid_Check   the origin                   a NaN, an infinity                           check_mins
//   G05 LGrid_Check   the size                     0, negative on each axis                     check_size
//   G06 LGrid_Check   the node count               0x7fffffff, 0xffffffff, one more than
//                                                  the bytes hold                               check_num_nodes
//   G07 LGrid_Check   the leaf count               cut short; 2 for room for 1, 0x7fffffff,
//                                                  0xffffffff                                   check_num_leafs
//   G08 LGrid_Check   a child or the root          a node past num_nodes, a leaf past
//                                                  num_leafs; the root past either; both
//                                                  flag bits: occluded                          check_children
//   G09 LGrid_Check   a leaf's box                 size 0, negative mins, mins + size past
//                                                  the grid; near INT_MAX (no overflow): one
//                                                  past, one inside                             check_leaf_box
//   G10 LGrid_Check   a leaf's points              one fewer than its size, a pair cut short,
//                                                  a size product past the lump (2^16 each)     check_leaf_points
//   G11 LGrid_Check   a point's count byte         4 and 255 pass; 5 and 254 do not             check_point_count
//   G12 LGrid_Check   an occluded root             passes; no sample anywhere                   check_occluded_root
//   T01 LGrid_Build   the root a child             the root its own child                       build_root_child
//   T02 LGrid_Build   two parents                  a reachable node its own child; a node two
//                                                  parents share; one node naming a child
//                                                  twice                                        build_two_parents
//   T03 LGrid_Build   not reached from the root    a node its own child: built; one naming a
//                                                  reachable node: refused                      build_unreachable
//   T04 LGrid_Build   a deep chain                 20000 nodes in a line: built, sampled        build_deep_chain
//   T05 LGrid_Bytes   the block                    nodes, leaves, offsets, the copy, marks      build_bytes
//   S01 LGrid_Sample  at a grid point              the point's colour                           sample_at_point
//   S02 LGrid_Sample  between points               halfway between two; a quarter; the centre
//                                                  of a cube of eight                           sample_between
//   S03 LGrid_Sample  occluded corners             one left out, the rest renormalised; all
//                                                  eight: false                                 sample_occluded
//   S04 LGrid_Sample  outside the grid             one past the last point, one before the
//                                                  first: false; half a cell outside: the
//                                                  inside corners only                          sample_outside
//   S05 LGrid_Sample  a leaf that does not hold it the corners it does not hold left out        sample_wrong_leaf
//   S08 LGrid_Sample  a node's children          each of the eight at its own grid point: child
//                                                  4 x + 2 y + z                                sample_children
//   S06 LGrid_Sample  styles                       two styles merged across corners; style
//                                                  255 skipped                                  sample_styles
//   S07 LGrid_Sample  p not a number or huge       NaN, infinity, 1e30: false                   sample_bad_point
//
//   L01 DLM_Check       the length              0 for 0 faces and 40 for 1: pass; 39, 41: not;
//                                               numfaces near INT_MAX / 40 (no overflow)         dlm_check
//   L02 DLM_Face        a record's fields       sizes 0 and 65535 (unsigned), offset -1, the
//                                               rows in order; the second of two records         dlm_face
//   L03 DLM_RecordFits  the size                width 0, height 0: not; 65535 by 1: fits         dlm_size
//   L04 DLM_RecordFits  the offset              negative but -1 (DLM_NONE is the caller's): not;
//                                               samples ending at the lighting's end: fit; one
//                                               luxel past it, an offset past it: not            dlm_offset
//   L05 DLM_RecordFits  the styles              0 to 4 lightmaps exactly in the lighting: fit;
//                                               a byte short: not; 65535 x 65535 x 3 x 4 bytes,
//                                               past INT_MAX: not (no overflow)                  dlm_nummaps
//   L06 DLM_RecordFits  the rows                each of the eight NaN, infinite, -infinite: not;
//                                               a row with no direction (either row): not; one
//                                               axis left in it: fits                            dlm_rows
//   L07 DLM_PointFits   the point               on each edge of [-1, width] x [-1, height]: fits;
//                                               just outside each: not; NaN, infinite: not       dlm_point
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../qcommon/bsplump.h"
#include "../../ref_gl/gl_bspx.h"

static volatile float	vnan, vinf;		// a NaN and an infinity that the compiler does not fold

static void init_nonfinite (void)
{
	vinf = 3.0e38f;
	vinf = vinf * 10.0f;
	vnan = vinf - vinf;
}

// ---- the lump writer ----

// a lump being written, which grows as it is
typedef struct
{
	byte	*b;
	int		n, room;
} wr_t;

static void w_bytes (wr_t *w, const void *p, int n)
{
	byte	*grown;

	if (!w->b || w->n + n > w->room)
	{
		w->room = (w->n + n) * 2;
		grown = realloc (w->b, w->room);
		if (!grown)
			abort ();
		w->b = grown;
	}
	if (n)
		memcpy (w->b + w->n, p, n);
	w->n += n;
}

static void w_u32 (wr_t *w, unsigned int v)
{
	byte	b[4] = { (byte)v, (byte)(v >> 8), (byte)(v >> 16), (byte)(v >> 24) };

	w_bytes (w, b, 4);
}

static void w_float (wr_t *w, float f)
{
	unsigned int	v;

	memcpy (&v, &f, 4);
	w_u32 (w, v);
}

static void w_u8 (wr_t *w, int v)
{
	byte	b = (byte)v;

	w_bytes (w, &b, 1);
}

static void w_u16 (wr_t *w, int v)
{
	byte	b[2] = { (byte)v, (byte)(v >> 8) };

	w_bytes (w, b, 2);
}

// the header's fields
typedef struct
{
	float		dist[3], mins[3];
	int			size[3];
	unsigned	root;
} lghead_t;

static void w_header (wr_t *w, const lghead_t *h)
{
	int		j;

	for (j = 0; j < 3; j++)
		w_float (w, h->dist[j]);
	for (j = 0; j < 3; j++)
		w_u32 (w, (unsigned int)h->size[j]);
	for (j = 0; j < 3; j++)
		w_float (w, h->mins[j]);
	w_u8 (w, 1);						// num_styles: not read
	w_u32 (w, h->root);
}

// a node whose division is (d, d, d) and whose children are all child
static void w_node (wr_t *w, int d, unsigned child)
{
	int		k;

	for (k = 0; k < 3; k++)
		w_u32 (w, (unsigned int)d);
	for (k = 0; k < 8; k++)
		w_u32 (w, child);
}

static void w_leaf (wr_t *w, const int mins[3], const int size[3])
{
	int		j;

	for (j = 0; j < 3; j++)
		w_u32 (w, (unsigned int)mins[j]);
	for (j = 0; j < 3; j++)
		w_u32 (w, (unsigned int)size[j]);
}

// a point of one pair, style 0 and colour (r, g, b)
static void w_point (wr_t *w, int r, int g, int b)
{
	w_u8 (w, 1);
	w_u8 (w, 0);
	w_u8 (w, r);
	w_u8 (w, g);
	w_u8 (w, b);
}

// the lump written, in a buffer of exactly its bytes (one byte for an empty one); the writer starts again
static byte *w_done (wr_t *w, int *length)
{
	byte	*lump = malloc (w->n ? w->n : 1);

	TEST_ASSERT (lump != NULL);
	if (w->n)
		memcpy (lump, w->b, w->n);
	*length = w->n;
	free (w->b);
	memset (w, 0, sizeof(*w));
	return lump;
}

// ---- grids ----

static const int	zero3[3] = { 0, 0, 0 };
static const int	two3[3] = { 2, 2, 2 };

// 2 x 2 x 2 points 8 units apart from the origin, root and only leaf the whole grid
static lghead_t cube_head (void)
{
	lghead_t	h = { { 8, 8, 8 }, { 0, 0, 0 }, { 2, 2, 2 }, LGRID_LEAF };

	return h;
}

// the cube with its eight points' red 10, 20, ... 80 (x fastest, then y, then z), green 1, blue 0; point occluded,
// when not -1, occluded instead
static byte *cube_lump (int occluded, int *length)
{
	lghead_t	h = cube_head ();
	wr_t		w = { 0 };
	int			i;

	w_header (&w, &h);
	w_u32 (&w, 0);
	w_u32 (&w, 1);
	w_leaf (&w, zero3, two3);
	for (i = 0; i < 8; i++)
	{
		if (i == occluded)
			w_u8 (&w, LGRID_POINT_OCCLUDED);
		else
			w_point (&w, 10 * (i + 1), 1, 0);
	}
	return w_done (&w, length);
}

static qboolean check (const byte *lump, int length, lgridfacts_t *facts)
{
	char	reason[BSPX_REASONLEN];

	reason[0] = 0;
	if (LGrid_Check (lump, length, facts, reason, (int)sizeof(reason)))
		return true;
	TEST_CHECK_ (reason[0] != 0, "a refusal says why");
	return false;
}

static qboolean check_only (const byte *lump, int length)
{
	lgridfacts_t	facts;

	return check (lump, length, &facts);
}

// the lump checked and built into *g, its block in *mem (the caller frees it); false when either refuses
static qboolean build (const byte *lump, int length, lightgrid_t *g, void **mem)
{
	lgridfacts_t	facts;

	*mem = NULL;
	if (!check (lump, length, &facts))
		return false;
	*mem = malloc ((size_t)LGrid_Bytes (&facts, length));
	TEST_ASSERT (*mem != NULL);
	return LGrid_Build (lump, length, &facts, *mem, g);
}

// the red of style 0 at p, -1 for no sample
static float sample_red (const lightgrid_t *g, float x, float y, float z)
{
	vec3_t			p = { x, y, z };
	lgridlight_t	light;

	if (!LGrid_Sample (g, p, &light))
		return -1;
	TEST_CHECK (light.count == 1 && light.style[0] == 0);
	return light.rgb[0][0];
}

static qboolean close_to (float a, float b)
{
	return fabsf (a - b) < 1e-3f;
}

// ---- LGrid_Check ----

static void test_check_sound (void)
{
	lgridfacts_t	facts;
	byte			*lump;
	int				length;

	lump = cube_lump (-1, &length);
	TEST_CHECK (length == 41 + 4 + 4 + 24 + 8 * 5);
	TEST_CHECK (check (lump, length, &facts));
	TEST_CHECK (facts.numnodes == 0 && facts.numleafs == 1 && facts.numpoints == 8);
	free (lump);
}

static void test_check_trailing (void)
{
	wr_t	w = { 0 };
	byte	*cube, *lump;
	int		length, i;

	cube = cube_lump (-1, &length);
	w_bytes (&w, cube, length);
	for (i = 0; i < 7; i++)
		w_u8 (&w, 0xee);
	lump = w_done (&w, &length);
	TEST_CHECK (check_only (lump, length));
	free (lump);
	free (cube);
}

static void test_check_header_short (void)
{
	static const int	lengths[] = { 0, 40, 44 };
	byte				*cube, *lump;
	int					length, i;

	cube = cube_lump (-1, &length);
	for (i = 0; i < 3; i++)
	{
		lump = malloc (lengths[i] ? lengths[i] : 1);
		TEST_ASSERT (lump != NULL);
		memcpy (lump, cube, lengths[i]);
		TEST_CHECK_ (!check_only (lump, lengths[i]), "%d bytes", lengths[i]);
		free (lump);
	}
	free (cube);
}

// the cube with one header float (field 0 dist, 1 mins) of one axis set to v
static qboolean cube_with_float (int field, int axis, float v)
{
	byte		*lump;
	int			length;
	qboolean	ok;
	unsigned	bits;

	lump = cube_lump (-1, &length);
	memcpy (&bits, &v, 4);
	lump[24 * field + 4 * axis] = (byte)bits;
	lump[24 * field + 4 * axis + 1] = (byte)(bits >> 8);
	lump[24 * field + 4 * axis + 2] = (byte)(bits >> 16);
	lump[24 * field + 4 * axis + 3] = (byte)(bits >> 24);
	ok = check_only (lump, length);
	free (lump);
	return ok;
}

static void test_check_dist (void)
{
	int		j;

	init_nonfinite ();
	for (j = 0; j < 3; j++)
	{
		TEST_CHECK_ (!cube_with_float (0, j, 0), "axis %d 0", j);
		TEST_CHECK_ (!cube_with_float (0, j, -8), "axis %d -8", j);
		TEST_CHECK_ (!cube_with_float (0, j, vnan), "axis %d NaN", j);
		TEST_CHECK_ (!cube_with_float (0, j, vinf), "axis %d infinity", j);
		TEST_CHECK_ (cube_with_float (0, j, 0.5f), "axis %d 0.5", j);
	}
}

static void test_check_mins (void)
{
	int		j;

	init_nonfinite ();
	for (j = 0; j < 3; j++)
	{
		TEST_CHECK_ (!cube_with_float (1, j, vnan), "axis %d NaN", j);
		TEST_CHECK_ (!cube_with_float (1, j, -vinf), "axis %d -infinity", j);
		TEST_CHECK_ (cube_with_float (1, j, -1e9f), "axis %d -1e9", j);
	}
}

static void test_check_size (void)
{
	static const int	sizes[] = { 0, -1, INT_MIN };
	lghead_t			h;
	wr_t				w = { 0 };
	byte				*lump;
	int					length, i, j;

	for (j = 0; j < 3; j++)
	{
		for (i = 0; i < 3; i++)
		{
			h = cube_head ();
			h.root = LGRID_OCCLUDED;
			h.size[j] = sizes[i];
			w_header (&w, &h);
			w_u32 (&w, 0);
			w_u32 (&w, 0);
			lump = w_done (&w, &length);
			TEST_CHECK_ (!check_only (lump, length), "axis %d size %d", j, sizes[i]);
			free (lump);
		}
	}
}

// an occluded grid with count nodes in its count field and real nodes written, then no leaves
static byte *nodes_lump (unsigned count, int real, int *length)
{
	lghead_t	h = cube_head ();
	wr_t		w = { 0 };
	int			i;

	h.root = LGRID_OCCLUDED;
	w_header (&w, &h);
	w_u32 (&w, count);
	for (i = 0; i < real; i++)
		w_node (&w, 1, LGRID_OCCLUDED);
	w_u32 (&w, 0);
	return w_done (&w, length);
}

static void test_check_num_nodes (void)
{
	lgridfacts_t	facts;
	byte			*lump;
	int				length;

	lump = nodes_lump (2, 2, &length);
	TEST_CHECK (check (lump, length, &facts) && facts.numnodes == 2 && facts.numleafs == 0);
	free (lump);
	// 2 nodes and the leaf count are 92 bytes: 3 nodes would run 40 bytes past
	lump = nodes_lump (3, 2, &length);
	TEST_CHECK (!check_only (lump, length));
	free (lump);
	lump = nodes_lump (0x7fffffffu, 2, &length);
	TEST_CHECK (!check_only (lump, length));
	free (lump);
	lump = nodes_lump (0xffffffffu, 2, &length);
	TEST_CHECK (!check_only (lump, length));
	free (lump);
}

static void test_check_num_leafs (void)
{
	static const unsigned	counts[] = { 2, 0x7fffffffu, 0xffffffffu };
	byte					*cube, *lump;
	int						length, i;

	cube = cube_lump (-1, &length);
	for (i = 0; i < 3; i++)
	{
		cube[45] = (byte)counts[i];
		cube[46] = (byte)(counts[i] >> 8);
		cube[47] = (byte)(counts[i] >> 16);
		cube[48] = (byte)(counts[i] >> 24);
		TEST_CHECK_ (!check_only (cube, length), "%u leaves", counts[i]);
	}
	free (cube);
	// the leaf count itself cut short
	lump = nodes_lump (0, 0, &length);
	TEST_CHECK (length == 49 && !check_only (lump, 47));
	free (lump);
}

// a grid with root root, one node of division 1 and children child, and one leaf of the whole cube
static byte *tree_lump (unsigned root, unsigned child, int *length)
{
	lghead_t	h = cube_head ();
	wr_t		w = { 0 };
	int			i;

	h.root = root;
	w_header (&w, &h);
	w_u32 (&w, 1);
	w_node (&w, 1, child);
	w_u32 (&w, 1);
	w_leaf (&w, zero3, two3);
	for (i = 0; i < 8; i++)
		w_point (&w, 10 * (i + 1), 1, 0);
	return w_done (&w, length);
}

static qboolean tree_checks (unsigned root, unsigned child)
{
	byte		*lump;
	int			length;
	qboolean	ok;

	lump = tree_lump (root, child, &length);
	ok = check_only (lump, length);
	free (lump);
	return ok;
}

static void test_check_children (void)
{
	TEST_CHECK (tree_checks (0, LGRID_LEAF));
	TEST_CHECK (tree_checks (0, LGRID_OCCLUDED));
	TEST_CHECK (!tree_checks (0, 1));							// a node past num_nodes
	TEST_CHECK (!tree_checks (0, LGRID_LEAF | 1));				// a leaf past num_leafs
	TEST_CHECK (!tree_checks (0, LGRID_LEAF | 0x3fffffffu));		// the highest leaf index without the occluded bit
	TEST_CHECK (!tree_checks (1, LGRID_LEAF));					// the root past the nodes
	TEST_CHECK (!tree_checks (LGRID_LEAF | 1, LGRID_LEAF));	// the root past the leaves
	TEST_CHECK (tree_checks (LGRID_OCCLUDED | LGRID_LEAF | 5, LGRID_OCCLUDED | 99));	// occluded is tested first
}

// a grid gridx points long on x (2 on y and z) with one leaf of mins and size and as many points as its size says
static qboolean leaf_checks (int gridx, const int mins[3], const int size[3])
{
	lghead_t	h = cube_head ();
	wr_t		w = { 0 };
	byte		*lump;
	int			length, i, count = 1;
	qboolean	ok;

	h.size[0] = gridx;
	w_header (&w, &h);
	w_u32 (&w, 0);
	w_u32 (&w, 1);
	w_leaf (&w, mins, size);
	for (i = 0; i < 3; i++)
		count *= size[i] > 0 ? size[i] : 1;
	for (i = 0; i < count && i < 64; i++)
		w_u8 (&w, 0);
	lump = w_done (&w, &length);
	ok = check_only (lump, length);
	free (lump);
	return ok;
}

static void test_check_leaf_box (void)
{
	static const int	one3[3] = { 1, 1, 1 };
	const int			flat[3] = { 2, 0, 2 }, negative[3] = { 2, 2, -1 }, under[3] = { -1, 0, 0 };
	const int			at1[3] = { 1, 0, 0 };
	const int			last[3] = { INT_MAX - 1, 0, 0 }, two_x[3] = { 2, 1, 1 };

	TEST_CHECK (leaf_checks (2, zero3, two3));
	TEST_CHECK (leaf_checks (2, at1, one3));
	TEST_CHECK (!leaf_checks (2, zero3, flat));				// size 0
	TEST_CHECK (!leaf_checks (2, zero3, negative));
	TEST_CHECK (!leaf_checks (2, under, one3));				// negative mins
	TEST_CHECK (!leaf_checks (2, at1, two_x));				// mins + size one past the grid
	// near INT_MAX: the last point fits; one more is past the grid, not a sum that wraps
	TEST_CHECK (leaf_checks (INT_MAX, last, one3));
	TEST_CHECK (!leaf_checks (INT_MAX, last, two_x));
	TEST_CHECK (!leaf_checks (INT_MAX - 1, last, one3));
}

static void test_check_leaf_points (void)
{
	lghead_t	h = cube_head ();
	const int	big[3] = { 65536, 65536, 65536 };
	wr_t		w = { 0 };
	byte		*cube, *lump;
	int			length, i;

	// seven of the eight points
	cube = cube_lump (-1, &length);
	TEST_CHECK (!check_only (cube, length - 5));
	// the last pair cut short by a byte
	TEST_CHECK (!check_only (cube, length - 1));
	free (cube);
	// a size product past the lump (2^48 points), with every axis inside the grid
	h.size[0] = h.size[1] = h.size[2] = 65536;
	w_header (&w, &h);
	w_u32 (&w, 0);
	w_u32 (&w, 1);
	w_leaf (&w, zero3, big);
	for (i = 0; i < 16; i++)
		w_u8 (&w, 0);
	lump = w_done (&w, &length);
	TEST_CHECK (!check_only (lump, length));
	free (lump);
}

// the cube with point 0's count byte set to count (and as many pairs after it as fit a count of 4)
static qboolean count_checks (int count)
{
	lghead_t	h = cube_head ();
	wr_t		w = { 0 };
	byte		*lump;
	int			length, i;
	qboolean	ok;

	w_header (&w, &h);
	w_u32 (&w, 0);
	w_u32 (&w, 1);
	w_leaf (&w, zero3, two3);
	w_u8 (&w, count);
	for (i = 0; i < 4 * (count <= LGRID_PAIRS ? count : 0); i++)
		w_u8 (&w, 7);
	for (i = 1; i < 8; i++)
		w_point (&w, 1, 1, 1);
	for (i = 0; i < 4 * LGRID_PAIRS; i++)
		w_u8 (&w, 0);					// room for the pairs a bad count would claim
	lump = w_done (&w, &length);
	ok = check_only (lump, length);
	free (lump);
	return ok;
}

static void test_check_point_count (void)
{
	TEST_CHECK (count_checks (0));
	TEST_CHECK (count_checks (LGRID_PAIRS));
	TEST_CHECK (count_checks (LGRID_POINT_OCCLUDED));
	TEST_CHECK (!count_checks (LGRID_PAIRS + 1));
	TEST_CHECK (!count_checks (254));
}

static void test_check_occluded_root (void)
{
	lghead_t		h = cube_head ();
	lgridfacts_t	facts;
	lightgrid_t		g;
	wr_t			w = { 0 };
	byte			*lump;
	void			*mem;
	int				length;

	h.root = LGRID_OCCLUDED;
	w_header (&w, &h);
	w_u32 (&w, 0);
	w_u32 (&w, 0);
	lump = w_done (&w, &length);
	TEST_CHECK (check (lump, length, &facts) && facts.numnodes == 0 && facts.numleafs == 0 && facts.numpoints == 0);
	TEST_CHECK (build (lump, length, &g, &mem));
	TEST_CHECK (sample_red (&g, 0, 0, 0) == -1 && sample_red (&g, 4, 4, 4) == -1 && sample_red (&g, 8, 8, 8) == -1);
	free (mem);
	free (lump);
}

// ---- LGrid_Build ----

#define O	LGRID_OCCLUDED
#define L	LGRID_LEAF		// leaf 0

// the cube's points in one leaf under count nodes of division 1 whose children are children[i], the root node 0; a
// grid built is sampled at its centre
static qboolean nodes_build (const unsigned (*children)[8], int count)
{
	lghead_t	h = cube_head ();
	lightgrid_t	g;
	wr_t		w = { 0 };
	byte		*lump;
	void		*mem;
	int			length, i, k;
	qboolean	ok;

	h.root = 0;
	w_header (&w, &h);
	w_u32 (&w, (unsigned int)count);
	for (i = 0; i < count; i++)
	{
		for (k = 0; k < 3; k++)
			w_u32 (&w, 1);
		for (k = 0; k < 8; k++)
			w_u32 (&w, children[i][k]);
	}
	w_u32 (&w, 1);
	w_leaf (&w, zero3, two3);
	for (i = 0; i < 8; i++)
		w_point (&w, 10, 1, 0);
	lump = w_done (&w, &length);
	ok = build (lump, length, &g, &mem);
	if (ok)
		TEST_CHECK (close_to (sample_red (&g, 4, 4, 4), 10));
	free (mem);
	free (lump);
	return ok;
}

static void test_build_root_child (void)
{
	static const unsigned	leafs[1][8] = { { L, L, L, L, L, L, L, L } };
	static const unsigned	self[1][8] = { { 0, O, O, O, O, O, O, L } };

	TEST_CHECK (nodes_build (leafs, 1));
	TEST_CHECK (!nodes_build (self, 1));
}

static void test_build_two_parents (void)
{
	// node 1, which the root names, its own child
	static const unsigned	self[2][8] = { { 1, O, O, O, O, O, O, L }, { 1, O, O, O, O, O, O, L } };
	// nodes 1 and 2, both the root's children, both name node 3
	static const unsigned	shared[4][8] = { { 1, 2, O, O, O, O, O, O }, { 3, O, O, O, O, O, O, O },
		{ 3, O, O, O, O, O, O, O }, { L, L, L, L, L, L, L, L } };
	// the root names node 1 twice
	static const unsigned	twice[2][8] = { { 1, O, O, 1, O, O, O, O }, { L, L, L, L, L, L, L, L } };
	// a chain and a branch: a tree
	static const unsigned	tree[4][8] = { { 1, 2, O, O, O, O, O, L }, { 3, O, O, O, O, O, O, O },
		{ L, O, O, O, O, O, O, O }, { L, L, L, L, L, L, L, L } };

	TEST_CHECK (!nodes_build (self, 2));
	TEST_CHECK (!nodes_build (shared, 4));
	TEST_CHECK (!nodes_build (twice, 2));
	TEST_CHECK (nodes_build (tree, 4));
}

static void test_build_unreachable (void)
{
	// node 1: not reached from the root, its own child
	static const unsigned	loop[2][8] = { { L, L, L, L, L, L, L, L }, { 1, O, O, O, O, O, O, O } };
	// node 2: not reached from the root, names node 1, which the root names
	static const unsigned	steal[3][8] = { { 1, O, O, O, O, O, O, O }, { L, L, L, L, L, L, L, L },
		{ 1, O, O, O, O, O, O, O } };

	TEST_CHECK (nodes_build (loop, 2));
	TEST_CHECK (!nodes_build (steal, 3));
}

#undef O
#undef L

static void test_build_deep_chain (void)
{
	enum { DEPTH = 20000 };
	lghead_t		h = { { 8, 8, 8 }, { 0, 0, 0 }, { 1, 1, 1 }, 0 };
	lgridfacts_t	facts;
	lightgrid_t		g;
	wr_t			w = { 0 };
	byte			*lump;
	void			*mem;
	vec3_t			p = { 0, 0, 0 };
	lgridlight_t	light;
	int				length, i, k;

	// node i leads point (0, 0, 0) (child 0: below every division of 1) to node i + 1, the last to the leaf
	w_header (&w, &h);
	w_u32 (&w, DEPTH);
	for (i = 0; i < DEPTH; i++)
	{
		for (k = 0; k < 3; k++)
			w_u32 (&w, 1);
		w_u32 (&w, i + 1 < DEPTH ? (unsigned int)(i + 1) : LGRID_LEAF);
		for (k = 1; k < 8; k++)
			w_u32 (&w, LGRID_OCCLUDED);
	}
	w_u32 (&w, 1);
	w_leaf (&w, zero3, (const int[3]){ 1, 1, 1 });
	w_point (&w, 33, 44, 55);
	lump = w_done (&w, &length);
	TEST_CHECK (check (lump, length, &facts) && facts.numnodes == DEPTH);
	TEST_CHECK (build (lump, length, &g, &mem));
	TEST_CHECK (LGrid_Sample (&g, p, &light) && light.count == 1);
	TEST_CHECK (close_to (light.rgb[0][0], 33) && close_to (light.rgb[0][1], 44) && close_to (light.rgb[0][2], 55));
	free (mem);
	free (lump);
}

static void test_build_bytes (void)
{
	lgridfacts_t	facts = { 3, 2, 10 };
	long long		nodes = 3 * (long long)sizeof(lgridnode_t), leafs = 2 * (long long)sizeof(lgridleaf_t);

	// nodes, leaves and point offsets (each a multiple of 4 here), the lump's 100 bytes, a mark a node
	TEST_CHECK (LGrid_Bytes (&facts, 100) == nodes + leafs + 10 * 4 + 100 + 3);
	facts.numnodes = facts.numleafs = facts.numpoints = 0;
	TEST_CHECK (LGrid_Bytes (&facts, 45) == 45);
}

// ---- LGrid_Sample ----

static void test_sample_at_point (void)
{
	lightgrid_t	g;
	byte		*lump;
	void		*mem;
	int			length;

	lump = cube_lump (-1, &length);
	TEST_ASSERT (build (lump, length, &g, &mem));
	TEST_CHECK (close_to (sample_red (&g, 0, 0, 0), 10));
	TEST_CHECK (close_to (sample_red (&g, 8, 0, 0), 20));
	TEST_CHECK (close_to (sample_red (&g, 0, 8, 0), 30));
	TEST_CHECK (close_to (sample_red (&g, 0, 0, 8), 50));
	TEST_CHECK (close_to (sample_red (&g, 8, 8, 8), 80));
	free (mem);
	free (lump);
}

static void test_sample_between (void)
{
	lightgrid_t		g;
	lgridlight_t	light;
	vec3_t			centre = { 4, 4, 4 };
	byte			*lump;
	void			*mem;
	int				length;

	lump = cube_lump (-1, &length);
	TEST_ASSERT (build (lump, length, &g, &mem));
	TEST_CHECK (close_to (sample_red (&g, 4, 0, 0), 15));				// (10 + 20) / 2
	TEST_CHECK (close_to (sample_red (&g, 2, 0, 0), 12.5f));			// 10 * 3/4 + 20 * 1/4
	TEST_CHECK (close_to (sample_red (&g, 8, 4, 8), 70));				// (60 + 80) / 2
	TEST_CHECK (LGrid_Sample (&g, centre, &light));				// (10 + ... + 80) / 8 = 45, green 1
	TEST_CHECK (light.count == 1 && close_to (light.rgb[0][0], 45));
	TEST_CHECK (close_to (light.rgb[0][1], 1) && close_to (light.rgb[0][2], 0));
	free (mem);
	free (lump);
}

static void test_sample_occluded (void)
{
	lghead_t	h = cube_head ();
	lightgrid_t	g;
	wr_t		w = { 0 };
	byte		*lump;
	void		*mem;
	int			length, i;

	// point 7 occluded: the centre is the mean of the other seven, (10 + ... + 70) / 7 = 40
	lump = cube_lump (7, &length);
	TEST_ASSERT (build (lump, length, &g, &mem));
	TEST_CHECK (close_to (sample_red (&g, 4, 4, 4), 40));
	TEST_CHECK (sample_red (&g, 8, 8, 8) == -1);
	TEST_CHECK (close_to (sample_red (&g, 8, 8, 4), 40));				// point 3 alone: 7 is left out
	free (mem);
	free (lump);
	// all eight occluded
	w_header (&w, &h);
	w_u32 (&w, 0);
	w_u32 (&w, 1);
	w_leaf (&w, zero3, two3);
	for (i = 0; i < 8; i++)
		w_u8 (&w, LGRID_POINT_OCCLUDED);
	lump = w_done (&w, &length);
	TEST_ASSERT (build (lump, length, &g, &mem));
	TEST_CHECK (sample_red (&g, 4, 4, 4) == -1 && sample_red (&g, 0, 0, 0) == -1);
	free (mem);
	free (lump);
}

static void test_sample_outside (void)
{
	lightgrid_t	g;
	byte		*lump;
	void		*mem;
	int			length;

	lump = cube_lump (-1, &length);
	TEST_ASSERT (build (lump, length, &g, &mem));
	TEST_CHECK (sample_red (&g, 16, 0, 0) == -1);					// one past the last point
	TEST_CHECK (sample_red (&g, 0, -8, 0) == -1);					// one before the first
	TEST_CHECK (sample_red (&g, 0, 0, 1e6f) == -1);
	TEST_CHECK (close_to (sample_red (&g, -4, 0, 0), 10));				// half a cell before: point 0 alone
	TEST_CHECK (close_to (sample_red (&g, 12, 0, 0), 20));				// half a cell past the last: point 1 alone
	TEST_CHECK (close_to (sample_red (&g, -4, -4, 4), 30));			// (10 + 50) / 2
	free (mem);
	free (lump);
}

static void test_sample_wrong_leaf (void)
{
	lghead_t	h = cube_head ();
	const int	half[3] = { 1, 2, 2 };
	lightgrid_t	g;
	wr_t		w = { 0 };
	byte		*lump;
	void		*mem;
	int			length, i;

	// every point leads to the one leaf, which holds only x = 0: the corners at x = 1 are left out
	w_header (&w, &h);
	w_u32 (&w, 0);
	w_u32 (&w, 1);
	w_leaf (&w, zero3, half);
	for (i = 0; i < 4; i++)
		w_point (&w, 10 * (i + 1), 0, 0);
	lump = w_done (&w, &length);
	TEST_ASSERT (build (lump, length, &g, &mem));
	TEST_CHECK (close_to (sample_red (&g, 4, 0, 0), 10));
	TEST_CHECK (close_to (sample_red (&g, 4, 8, 0), 20));
	TEST_CHECK (sample_red (&g, 8, 0, 0) == -1);
	free (mem);
	free (lump);
}

static void test_sample_children (void)
{
	lghead_t	h = cube_head ();
	const int	one3[3] = { 1, 1, 1 };
	int			mins[3];
	lightgrid_t	g;
	wr_t		w = { 0 };
	byte		*lump;
	void		*mem;
	int			length, k;

	// a node at (1, 1, 1) over eight leaves of one point each, child k at x (k & 4), y (k & 2), z (k & 1) with red
	// 10 (k + 1): a child order other than 4 x + 2 y + z reaches a leaf that does not hold the point
	h.root = 0;
	w_header (&w, &h);
	w_u32 (&w, 1);
	for (k = 0; k < 3; k++)
		w_u32 (&w, 1);
	for (k = 0; k < 8; k++)
		w_u32 (&w, LGRID_LEAF | (unsigned)k);
	w_u32 (&w, 8);
	for (k = 0; k < 8; k++)
	{
		mins[0] = (k >> 2) & 1;
		mins[1] = (k >> 1) & 1;
		mins[2] = k & 1;
		w_leaf (&w, mins, one3);
		w_point (&w, 10 * (k + 1), 0, 0);
	}
	lump = w_done (&w, &length);
	TEST_ASSERT (build (lump, length, &g, &mem));
	for (k = 0; k < 8; k++)
		TEST_CHECK_ (close_to (sample_red (&g, 8 * ((k >> 2) & 1), 8 * ((k >> 1) & 1), 8 * (k & 1)), 10 * (k + 1)),
			"child %d", k);
	free (mem);
	free (lump);
}

static void test_sample_styles (void)
{
	lghead_t		h = cube_head ();
	lightgrid_t		g;
	lgridlight_t	light;
	wr_t			w = { 0 };
	vec3_t			p = { 4, 0, 0 };
	byte			*lump;
	void			*mem;
	int				length, i;

	h.size[1] = h.size[2] = 1;
	w_header (&w, &h);
	w_u32 (&w, 0);
	w_u32 (&w, 1);
	w_leaf (&w, zero3, (const int[3]){ 2, 1, 1 });
	// point 0: style 0 red 100, style 2 red 40, style 255 (skipped) red 200; point 1: style 2 red 80, style 0 green 60
	w_u8 (&w, 3);
	w_bytes (&w, (const byte[]){ 0, 100, 0, 0, 2, 40, 0, 0, 255, 200, 200, 200 }, 12);
	w_u8 (&w, 2);
	w_bytes (&w, (const byte[]){ 2, 80, 0, 0, 0, 0, 60, 0 }, 8);
	lump = w_done (&w, &length);
	TEST_ASSERT (build (lump, length, &g, &mem));
	TEST_ASSERT (LGrid_Sample (&g, p, &light));
	TEST_CHECK (light.count == 2);
	for (i = 0; i < light.count; i++)
	{
		if (light.style[i] == 0)		// (100, 0, 0) / 2 + (0, 60, 0) / 2
			TEST_CHECK (close_to (light.rgb[i][0], 50) && close_to (light.rgb[i][1], 30) && light.rgb[i][2] == 0);
		else							// (40 + 80) / 2
			TEST_CHECK (light.style[i] == 2 && close_to (light.rgb[i][0], 60) && close_to (light.rgb[i][1], 0));
	}
	free (mem);
	free (lump);
}

static void test_sample_bad_point (void)
{
	lightgrid_t		g;
	lgridlight_t	light;
	byte			*lump;
	void			*mem;
	int				length;

	init_nonfinite ();
	lump = cube_lump (-1, &length);
	TEST_ASSERT (build (lump, length, &g, &mem));
	TEST_CHECK (!LGrid_Sample (&g, (const float[3]){ vnan, 0, 0 }, &light));
	TEST_CHECK (!LGrid_Sample (&g, (const float[3]){ 0, 0, vnan }, &light));
	TEST_CHECK (!LGrid_Sample (&g, (const float[3]){ vinf, 0, 0 }, &light));
	TEST_CHECK (!LGrid_Sample (&g, (const float[3]){ 0, -vinf, 0 }, &light));
	TEST_CHECK (!LGrid_Sample (&g, (const float[3]){ 1e30f, 0, 0 }, &light));
	TEST_CHECK (!LGrid_Sample (&g, (const float[3]){ 0, -1e30f, 0 }, &light));
	free (mem);
	free (lump);
}

// ---- DECOUPLED_LM ----

// a record of width by height luxels at offset 0 whose rows are the x and z axes, a luxel a unit
static dlmface_t dlm_record (int width, int height)
{
	dlmface_t	rec = { width, height, 0, { { 1, 0, 0, 0 }, { 0, 0, 1, 0 } } };

	return rec;
}

static qboolean dlm_fits (const dlmface_t *rec, int nummaps, int lightsize)
{
	char	reason[BSPX_REASONLEN];

	reason[0] = 0;
	if (DLM_RecordFits (rec, nummaps, lightsize, reason, (int)sizeof(reason)))
		return true;
	TEST_CHECK_ (reason[0] != 0, "a refusal says why");
	return false;
}

static qboolean dlm_point (const dlmface_t *rec, float x, float y, float z)
{
	vec3_t	p = { x, y, z };

	return DLM_PointFits (rec, p);
}

static void test_dlm_check (void)
{
	char	reason[BSPX_REASONLEN];

	TEST_CHECK (DLM_Check (0, 0, reason, (int)sizeof(reason)));
	TEST_CHECK (DLM_Check (DLM_RECORD_SIZE, 1, reason, (int)sizeof(reason)));
	TEST_CHECK (DLM_Check (3 * DLM_RECORD_SIZE, 3, reason, (int)sizeof(reason)));
	reason[0] = 0;
	TEST_CHECK (!DLM_Check (DLM_RECORD_SIZE - 1, 1, reason, (int)sizeof(reason)));
	TEST_CHECK_ (reason[0] != 0, "a refusal says why");
	TEST_CHECK (!DLM_Check (DLM_RECORD_SIZE + 1, 1, reason, (int)sizeof(reason)));
	TEST_CHECK (!DLM_Check (0, 1, reason, (int)sizeof(reason)));
	TEST_CHECK (!DLM_Check (DLM_RECORD_SIZE, 0, reason, (int)sizeof(reason)));
	// the most faces whose records fit an int, one more, and products that wrap in 32 bits
	TEST_CHECK (DLM_Check (INT_MAX / DLM_RECORD_SIZE * DLM_RECORD_SIZE, INT_MAX / DLM_RECORD_SIZE, reason, (int)sizeof(reason)));
	TEST_CHECK (!DLM_Check (INT_MAX, INT_MAX / DLM_RECORD_SIZE + 1, reason, (int)sizeof(reason)));
	TEST_CHECK (!DLM_Check (INT_MAX / DLM_RECORD_SIZE * DLM_RECORD_SIZE, INT_MAX, reason, (int)sizeof(reason)));
	TEST_CHECK (!DLM_Check (24, 107374183, reason, (int)sizeof(reason)));		// 107374183 x 40 is 2^32 + 24
}

static void test_dlm_face (void)
{
	static const float	rows[2][4] = { { 0.125f, -2, 3.5f, -1e6f }, { 0, 1, -0.5f, 7 } };
	wr_t				w = { 0 };
	dlmface_t			rec;
	byte				*lump;
	int					length, i, j, k;

	for (i = 0; i < 2; i++)
	{
		w_u16 (&w, i ? 0 : 0xffff);
		w_u16 (&w, i ? 0xffff : 0);
		w_u32 (&w, i ? 0xffffffffu : 1234);
		for (j = 0; j < 2; j++)
			for (k = 0; k < 4; k++)
				w_float (&w, rows[j][k] * (i + 1));
	}
	lump = w_done (&w, &length);
	TEST_ASSERT (length == 2 * DLM_RECORD_SIZE);
	for (i = 0; i < 2; i++)
	{
		DLM_Face (lump, i, &rec);
		TEST_CHECK_ (rec.width == (i ? 0 : 65535) && rec.height == (i ? 65535 : 0), "record %d: %d by %d", i, rec.width, rec.height);
		TEST_CHECK_ (rec.offset == (i ? DLM_NONE : 1234), "record %d: offset %d", i, rec.offset);
		for (j = 0; j < 2; j++)
			for (k = 0; k < 4; k++)
				TEST_CHECK_ (rec.rows[j][k] == rows[j][k] * (i + 1), "record %d: row %d number %d", i, j, k);
	}
	free (lump);
}

static void test_dlm_size (void)
{
	dlmface_t	rec;

	rec = dlm_record (0, 1);
	TEST_CHECK (!dlm_fits (&rec, 1, 1000));
	rec = dlm_record (1, 0);
	TEST_CHECK (!dlm_fits (&rec, 1, 1000));
	rec = dlm_record (1, 1);
	TEST_CHECK (dlm_fits (&rec, 1, 3));
	rec = dlm_record (65535, 1);
	TEST_CHECK (dlm_fits (&rec, 1, 65535 * 3));
	rec = dlm_record (1, 65535);
	TEST_CHECK (dlm_fits (&rec, 1, 65535 * 3));
}

static void test_dlm_offset (void)
{
	dlmface_t	rec = dlm_record (4, 2);		// 24 bytes a style

	rec.offset = -2;
	TEST_CHECK (!dlm_fits (&rec, 1, 1000));
	rec.offset = INT_MIN;
	TEST_CHECK (!dlm_fits (&rec, 1, 1000));
	rec.offset = 1000 - 24;
	TEST_CHECK (dlm_fits (&rec, 1, 1000));
	rec.offset = 1000 - 24 + 3;
	TEST_CHECK (!dlm_fits (&rec, 1, 1000));
	rec.offset = 1000 - 24 + 1;
	TEST_CHECK (!dlm_fits (&rec, 1, 1000));
	rec.offset = 1000;
	TEST_CHECK (dlm_fits (&rec, 0, 1000));		// no style: nothing read
	rec.offset = 1001;
	TEST_CHECK (!dlm_fits (&rec, 0, 1000));
	rec.offset = INT_MAX;
	TEST_CHECK (!dlm_fits (&rec, 1, 1000));
}

static void test_dlm_nummaps (void)
{
	dlmface_t	rec = dlm_record (4, 2);
	int			n;

	rec.offset = 10;
	for (n = 0; n <= 4; n++)
	{
		TEST_CHECK_ (dlm_fits (&rec, n, 10 + 24 * n), "%d styles", n);
		if (n)
			TEST_CHECK_ (!dlm_fits (&rec, n, 10 + 24 * n - 1), "%d styles, a byte short", n);
	}
	rec = dlm_record (65535, 65535);
	TEST_CHECK (!dlm_fits (&rec, 4, INT_MAX));
	TEST_CHECK (!dlm_fits (&rec, 1, INT_MAX));
	TEST_CHECK (dlm_fits (&rec, 0, 0));
}

static void test_dlm_rows (void)
{
	dlmface_t	rec;
	float		bad[3];
	int			b, j, k;

	init_nonfinite ();
	bad[0] = vnan;
	bad[1] = vinf;
	bad[2] = -vinf;
	for (j = 0; j < 2; j++)
	{
		for (k = 0; k < 4; k++)
		{
			for (b = 0; b < 3; b++)
			{
				rec = dlm_record (4, 2);
				rec.rows[j][k] = bad[b];
				TEST_CHECK_ (!dlm_fits (&rec, 1, 1000), "row %d number %d: %g", j, k, bad[b]);
			}
		}
		rec = dlm_record (4, 2);
		rec.rows[j][0] = rec.rows[j][1] = rec.rows[j][2] = 0;
		rec.rows[j][3] = 5;
		TEST_CHECK_ (!dlm_fits (&rec, 1, 1000), "row %d with no direction", j);
		for (k = 0; k < 3; k++)
		{
			rec.rows[j][0] = rec.rows[j][1] = rec.rows[j][2] = 0;
			rec.rows[j][k] = 0.25f;
			TEST_CHECK_ (dlm_fits (&rec, 1, 1000), "row %d on axis %d alone", j, k);
		}
	}
}

static void test_dlm_point (void)
{
	// s = x / 2 + 2 is on [-1, 4] for x from -6 to 4; t = z / 4 + 1 is on [-1, 3] for z from -8 to 8
	dlmface_t	rec = { 4, 3, 0, { { 0.5f, 0, 0, 2 }, { 0, 0, 0.25f, 1 } } };

	init_nonfinite ();
	TEST_CHECK (dlm_point (&rec, -6, 0, 0));
	TEST_CHECK (dlm_point (&rec, 4, 0, 0));
	TEST_CHECK (dlm_point (&rec, 0, 0, -8));
	TEST_CHECK (dlm_point (&rec, 0, 0, 8));
	TEST_CHECK (dlm_point (&rec, -6, 1e6f, 8));		// y is on neither row
	TEST_CHECK (!dlm_point (&rec, -6.0625f, 0, 0));
	TEST_CHECK (!dlm_point (&rec, 4.0625f, 0, 0));
	TEST_CHECK (!dlm_point (&rec, 0, 0, -8.125f));
	TEST_CHECK (!dlm_point (&rec, 0, 0, 8.125f));
	TEST_CHECK (!dlm_point (&rec, vnan, 0, 0));
	TEST_CHECK (!dlm_point (&rec, 0, vnan, 0));		// 0 x NaN is a NaN
	TEST_CHECK (!dlm_point (&rec, 0, 0, vnan));
	TEST_CHECK (!dlm_point (&rec, vinf, 0, 0));
	TEST_CHECK (!dlm_point (&rec, 0, -vinf, 0));
	rec.rows[1][3] = vnan;
	TEST_CHECK (!dlm_point (&rec, 0, 0, 0));
}

TEST_LIST = {
	{ "check_sound", test_check_sound },
	{ "check_trailing", test_check_trailing },
	{ "check_header_short", test_check_header_short },
	{ "check_dist", test_check_dist },
	{ "check_mins", test_check_mins },
	{ "check_size", test_check_size },
	{ "check_num_nodes", test_check_num_nodes },
	{ "check_num_leafs", test_check_num_leafs },
	{ "check_children", test_check_children },
	{ "check_leaf_box", test_check_leaf_box },
	{ "check_leaf_points", test_check_leaf_points },
	{ "check_point_count", test_check_point_count },
	{ "check_occluded_root", test_check_occluded_root },
	{ "build_root_child", test_build_root_child },
	{ "build_two_parents", test_build_two_parents },
	{ "build_unreachable", test_build_unreachable },
	{ "build_deep_chain", test_build_deep_chain },
	{ "build_bytes", test_build_bytes },
	{ "sample_at_point", test_sample_at_point },
	{ "sample_between", test_sample_between },
	{ "sample_occluded", test_sample_occluded },
	{ "sample_outside", test_sample_outside },
	{ "sample_wrong_leaf", test_sample_wrong_leaf },
	{ "sample_children", test_sample_children },
	{ "sample_styles", test_sample_styles },
	{ "sample_bad_point", test_sample_bad_point },
	{ "dlm_check", test_dlm_check },
	{ "dlm_face", test_dlm_face },
	{ "dlm_size", test_dlm_size },
	{ "dlm_offset", test_dlm_offset },
	{ "dlm_nummaps", test_dlm_nummaps },
	{ "dlm_rows", test_dlm_rows },
	{ "dlm_point", test_dlm_point },
	{ NULL, NULL }
};
