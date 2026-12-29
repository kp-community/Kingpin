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
//
// The image names of an MD3 file (CL_Md3SkinNames):
//
//   file          two surfaces, three shaders, a repeat  the first shader of each, once            md3_good
//   type          a name with no type in its last part   with .tga (a folder's dot is not a type); md3_good
//                                                        "x" and "x.tga" are one file
//                 cut inside a surface or its shaders    refused                                   md3_cut
//   offsets       surfaces or shaders outside the file   refused                                   md3_bad_offsets
//                 or inside the surface's header
//   names         more images than max                   refused; exactly max: kept                md3_too_many
//                 a name with no end in its 64 bytes,    refused, also when the name is not the     md3_no_terminator
//                 in the first shader or a later one     first shader's
//                 63 characters                          kept whole                                md3_long_name
//                 60 without a type: 64 with .tga        refused                                   md3_long_name
//                 an empty first shader, no shaders      no name                                   md3_no_image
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

/*
An MD3 image built here: the header (108 bytes) and its surfaces, each a header of 108 bytes followed by its shaders (68
bytes: a 64-byte name and an index). Only the fields the reader looks at are set.
*/
#define MD3_MAX_IMAGE	4096
#define MD3_HDR			108
#define MD3_SHADER		68
#define MD3_IDENT		(('3' << 24) + ('P' << 16) + ('D' << 8) + 'I')

static byte	md3[MD3_MAX_IMAGE];
static int	md3_len;

static void put_int (int at, int v)
{
	byte	b[4] = { (byte)v, (byte)(v >> 8), (byte)(v >> 16), (byte)(v >> 24) };

	memcpy (md3 + at, b, 4);
}

static void md3_begin (int nsurf)
{
	Fake_Reset ();
	memset (md3, 0, sizeof(md3));
	put_int (0, MD3_IDENT);
	put_int (4, 15);
	put_int (84, nsurf);
	put_int (100, MD3_HDR);
	md3_len = MD3_HDR;
	put_int (104, md3_len);
}

// a surface with these shader names (NULL ends the list); a name is copied whole into its 64 bytes, so a 64-character
// one has no end
static void md3_surface (const char *const *names)
{
	int		at = md3_len, n = 0;

	while (names[n])
		n++;
	put_int (at, MD3_IDENT);
	put_int (at + 76, n);
	put_int (at + 92, MD3_HDR);
	put_int (at + 104, MD3_HDR + n * MD3_SHADER);
	for (n = 0; names[n]; n++)
		memcpy (md3 + at + MD3_HDR + n * MD3_SHADER, names[n], strlen (names[n]) < 64 ? strlen (names[n]) : 64);
	md3_len += MD3_HDR + n * MD3_SHADER;
	put_int (104, md3_len);
}

static char	md3_names[8][MAX_QPATH];

static void test_md3_good (void)
{
	static const char *const	a[] = { "models/x/skin", "models/x/unused.tga", NULL };
	static const char *const	b[] = { "models/x/skin.tga", NULL };
	static const char *const	c[] = { "models/x/eyes.png", NULL };
	static const char *const	d[] = { "models/x.y/face", NULL };

	md3_begin (4);
	md3_surface (a);
	md3_surface (b);
	md3_surface (c);
	md3_surface (d);
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 3);
	TEST_CHECK (!strcmp (md3_names[0], "models/x/skin.tga"));
	TEST_CHECK (!strcmp (md3_names[1], "models/x/eyes.png"));
	TEST_CHECK (!strcmp (md3_names[2], "models/x.y/face.tga"));
}

static void test_md3_cut (void)
{
	static const char *const	a[] = { "a", "b", NULL };

	md3_begin (1);
	md3_surface (a);
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 1);
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len - 1, md3_names, 8) == 0);		// the header's end is past the file
	put_int (104, md3_len - 1);
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 0);		// the surface's end is past the header's
	TEST_CHECK (CL_Md3SkinNames (md3, MD3_HDR - 1, md3_names, 8) == 0);
}

static void test_md3_bad_offsets (void)
{
	static const char *const	a[] = { "a", NULL };

	md3_begin (1);
	md3_surface (a);
	put_int (100, md3_len);						// the surface list starts at the file's end
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 0);
	put_int (100, -4);
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 0);
	put_int (100, MD3_HDR);
	put_int (MD3_HDR + 92, MD3_HDR - 4);		// the shaders inside the surface's header
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 0);
	put_int (MD3_HDR + 92, MD3_HDR + 1);		// the shaders past the surface's end
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 0);
	put_int (MD3_HDR + 92, MD3_HDR);
	put_int (MD3_HDR + 76, 257);				// more shaders than the renderer reads
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 0);
	put_int (MD3_HDR + 76, 1);
	put_int (84, 0);							// no surface
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 0);
	put_int (84, 2);							// a surface the file does not have
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 0);
}

static void test_md3_too_many (void)
{
	static const char *const	a[] = { "a", NULL };
	static const char *const	b[] = { "b", NULL };
	static const char *const	c[] = { "c", NULL };

	md3_begin (3);
	md3_surface (a);
	md3_surface (b);
	md3_surface (c);
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 3) == 3);
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 2) == 0);
}

static void test_md3_no_terminator (void)
{
	static const char	full[] = "models/x/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.tga";	// 64 characters
	static const char *const	first[] = { full, NULL };
	static const char *const	later[] = { "a", full, NULL };

	TEST_CHECK (strlen (full) == 64);
	md3_begin (1);
	md3_surface (first);
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 0);
	md3_begin (1);
	md3_surface (later);
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 0);
}

static void test_md3_long_name (void)
{
	static const char	name[] = "models/x/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.tga";	// 63 characters
	static const char *const	a[] = { name, NULL };

	TEST_CHECK (strlen (name) == 63);
	md3_begin (1);
	md3_surface (a);
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 1);
	TEST_CHECK (!strcmp (md3_names[0], name));

	{
		static const char	bare[] = "models/x/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";	// 60 characters
		static const char *const	b[] = { bare, NULL };

		TEST_CHECK (strlen (bare) == 60);
		md3_begin (1);
		md3_surface (b);
		TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 0);		// 64 with its .tga: no room for its end
	}
}

static void test_md3_no_image (void)
{
	static const char *const	none[] = { NULL };
	static const char *const	empty[] = { "", "b", NULL };

	md3_begin (2);
	md3_surface (none);
	md3_surface (empty);
	TEST_CHECK (CL_Md3SkinNames (md3, md3_len, md3_names, 8) == 0);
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
	{ "md3_good", test_md3_good },
	{ "md3_cut", test_md3_cut },
	{ "md3_bad_offsets", test_md3_bad_offsets },
	{ "md3_too_many", test_md3_too_many },
	{ "md3_no_terminator", test_md3_no_terminator },
	{ "md3_long_name", test_md3_long_name },
	{ "md3_no_image", test_md3_no_image },
	{ NULL, NULL }
};
