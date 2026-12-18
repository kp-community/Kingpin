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
// unit tests of the skin table of an alias model file (client/cl_skins.c): the part of the client's download check that looks
// at the file. Files are built here byte by byte; the expected values are written by hand.
//
// Partitions (what, partition, representative input, case):
//
//   header        an MD2 and an MDX header               the count and the offset they hold        table_md2, table_mdx
//                 shorter than its header                1 byte; sizeof(dmdl_t) - 1; for MDX too   file_too_short
//                 another ident                          "RIFF", a zero ident                      wrong_ident
//   skin count    -1, 0, 1                               refused; none; one                        count_small
//                 32, 33, 64, 65, near the int limit     the limit of MAX_MD2SKINS decides         count_limit
//   table offset  negative; at the header's end; 0       refused; kept; kept (not checked)         offset_values
//                 the table ends at the file's end       kept                                      table_fits
//                 the table ends one byte past it        refused                                   table_one_past
#include "acutest.h"
#include "fakes.h"
#include "../../client/cl_skins.h"

#define IMAGE_MAX	(sizeof(dmdx_t) + 80 * MAX_SKINNAME)

// an MD2 (mdx 0) or MDX image with this header; the bytes after the header are zero
static byte *image (int mdx, int num, int ofs)
{
	static byte	buf[IMAGE_MAX];

	memset (buf, 0, sizeof(buf));
	if (mdx)
	{
		dmdx_t	h = { 0 };

		h.ident = IDMDXHEADER;
		h.num_skins = num;
		h.ofs_skins = ofs;
		memcpy (buf, &h, sizeof(h));
	}
	else
	{
		dmdl_t	h = { 0 };

		h.ident = IDALIASHEADER;
		h.num_skins = num;
		h.ofs_skins = ofs;
		memcpy (buf, &h, sizeof(h));
	}
	return buf;
}

// the answer for a header of either kind: how many skins, and the offset left in *ofs
static int table (int mdx, int len, int num, int ofs, int *got_ofs)
{
	return CL_ModelSkinTable (image (mdx, num, ofs), len, got_ofs);
}

static void test_table_md2 (void)
{
	int		ofs;
	int		len = (int)sizeof(dmdl_t) + 3 * MAX_SKINNAME;

	Fake_Reset ();
	TEST_CHECK (table (0, len, 3, (int)sizeof(dmdl_t), &ofs) == 3);
	TEST_CHECK (ofs == (int)sizeof(dmdl_t));
}

static void test_table_mdx (void)
{
	int		ofs;
	int		len = (int)sizeof(dmdx_t) + 5 * MAX_SKINNAME;

	Fake_Reset ();
	TEST_CHECK (table (1, len, 5, (int)sizeof(dmdx_t), &ofs) == 5);
	TEST_CHECK (ofs == (int)sizeof(dmdx_t));
}

static void test_file_too_short (void)
{
	int		ofs;

	Fake_Reset ();
	TEST_CHECK (CL_ModelSkinTable (image (0, 1, 0), 1, &ofs) == 0);
	TEST_CHECK (CL_ModelSkinTable (image (0, 1, 0), (int)sizeof(dmdl_t) - 1, &ofs) == 0);
	TEST_CHECK (CL_ModelSkinTable (image (1, 1, 0), (int)sizeof(dmdx_t) - 1, &ofs) == 0);
}

static void test_wrong_ident (void)
{
	byte	*buf;
	int		ofs, len = (int)sizeof(dmdx_t) + MAX_SKINNAME;

	Fake_Reset ();
	buf = image (0, 1, (int)sizeof(dmdl_t));
	memcpy (buf, "RIFF", 4);
	TEST_CHECK (CL_ModelSkinTable (buf, len, &ofs) == 0);
	memset (buf, 0, 4);
	TEST_CHECK (CL_ModelSkinTable (buf, len, &ofs) == 0);
}

static void test_count_small (void)
{
	int		ofs;
	int		len = (int)sizeof(dmdl_t) + MAX_SKINNAME;

	Fake_Reset ();
	TEST_CHECK (table (0, len, -1, (int)sizeof(dmdl_t), &ofs) == 0);
	TEST_CHECK (table (0, len, 0, (int)sizeof(dmdl_t), &ofs) == 0);
	TEST_CHECK (table (0, len, 1, (int)sizeof(dmdl_t), &ofs) == 1);
}

// the counts either side of the limit, in files of both kinds that are long enough for them
static void test_count_limit (void)
{
	static const struct { int num, want; } cases[] = { { 32, 32 }, { 33, 33 }, { 64, 64 }, { 65, 0 }, { 2147483647, 0 } };
	int		ofs, mdx, i, len;

	Fake_Reset ();
	for (mdx = 0; mdx < 2; mdx++)
	{
		len = (mdx ? (int)sizeof(dmdx_t) : (int)sizeof(dmdl_t)) + 80 * MAX_SKINNAME;
		for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
		{
			TEST_CHECK (table (mdx, len, cases[i].num, len - 80 * MAX_SKINNAME, &ofs) == cases[i].want);
			TEST_MSG ("%s, %d skins", mdx ? "MDX" : "MD2", cases[i].num);
		}
	}
}

static void test_offset_values (void)
{
	int		ofs;
	int		len = (int)sizeof(dmdl_t) + MAX_SKINNAME;

	Fake_Reset ();
	TEST_CHECK (table (0, len, 1, -1, &ofs) == 0);
	TEST_CHECK (table (0, len, 1, (int)sizeof(dmdl_t), &ofs) == 1);
	TEST_CHECK (table (0, len, 1, 0, &ofs) == 1);
}

static void test_table_fits (void)
{
	int		ofs;
	int		len = (int)sizeof(dmdl_t) + 4 * MAX_SKINNAME;

	Fake_Reset ();
	TEST_CHECK (table (0, len, 4, (int)sizeof(dmdl_t), &ofs) == 4);
}

static void test_table_one_past (void)
{
	int		ofs;
	int		len = (int)sizeof(dmdl_t) + 4 * MAX_SKINNAME;

	Fake_Reset ();
	TEST_CHECK (table (0, len, 4, (int)sizeof(dmdl_t) + 1, &ofs) == 0);
	TEST_CHECK (table (0, len - 1, 4, (int)sizeof(dmdl_t), &ofs) == 0);
}

TEST_LIST = {
	{ "table_md2", test_table_md2 },
	{ "table_mdx", test_table_mdx },
	{ "file_too_short", test_file_too_short },
	{ "wrong_ident", test_wrong_ident },
	{ "count_small", test_count_small },
	{ "count_limit", test_count_limit },
	{ "offset_values", test_offset_values },
	{ "table_fits", test_table_fits },
	{ "table_one_past", test_table_one_past },
	{ NULL, NULL }
};
