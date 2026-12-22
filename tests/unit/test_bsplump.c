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
// unit tests of the header and lump table of a map file (qcommon/bsplump.c): the facts it reports for headers built here
// byte by byte, damaged ones included. Every buffer is allocated with exactly the bytes the case says, so AddressSanitizer
// sees a read past it. The expected values are written here by hand.
//
// Partitions (id, function, class, representatives, case):
//
//   P01 ReadHeader  length negative                  -1, INT_MIN: BSP_ERR_SHORT, output zero, no read       short_negative
//   P02 ReadHeader  empty file                       length 0, data NULL: BSP_ERR_SHORT                     short_empty
//   P03 ReadHeader  shorter than the header          1, 3, 4, 8, 159: BSP_ERR_SHORT, no read past it        short_cut
//   P04 ReadHeader  the header alone                 160, every lump 0 / 0: 0, inside, whole, count 0       header_only
//   P05 ReadHeader  lump bytes never read            a 160-byte buffer, length INT_MAX: 0                   reads_only_the_header
//   P06 ReadHeader  ident IBSP                       the ident as read                                      ident_ibsp
//   P07 ReadHeader  ident QBSP                       as read, with the facts of the layout asked for        ident_qbsp
//   P08 ReadHeader  any other ident                  IBSQ, zeros, IDP2, 0xffffffff: 0, ident as read        ident_other
//   P09 ReadHeader  version 38                       version 38                                             version_38
//   P10 ReadHeader  any other version                37, 39, 0, -1, INT_MAX, INT_MIN: 0, as read            version_any
//   P11 ReadHeader  byte order and sign              0x04030201, 0x80000000, 0xffffffff                     little_endian
//   P12 ReadHeader  each slot its own                19 lumps with distinct values                          lump_slots
//   P13 ReadHeader  data not 4-aligned               the header at buf + 1                                  unaligned_data
//   P14 ReadHeader  inside, in the middle            ofs 160, len 8, file 200                               lump_inside
//   P15 ReadHeader  ends at the end of the file      ofs + len = length; ofs INT_MAX - 8, len 8             lump_ends_at_end
//   P16 ReadHeader  one byte past the end            ofs + len = length + 1                                 lump_one_past
//   P17 ReadHeader  starts past the end              ofs = length with len 1; ofs = length + 1              lump_starts_past
//   P18 ReadHeader  offset negative                  -1, INT_MIN, len 0 and 4                               lump_offset_negative
//   P19 ReadHeader  length negative                  -1, -20, INT_MIN: outside, not whole, count 0          lump_length_negative
//   P20 ReadHeader  overlaps the header              ofs 0 len 8; ofs 100 len 20: inside                    lump_in_header
//   P21 ReadHeader  overlaps another lump            two lumps on the same bytes: both inside               lump_shared
//   P22 ReadHeader  empty lump                       at 0, 100, length: inside; length + 1, INT_MAX: outside  lump_empty
//   P23 ReadHeader  offset off a 4-byte boundary     1, 2, 3 mod 4: the facts of a multiple of 4            lump_unaligned
//   P24 ReadHeader  32-bit sum wraps                 ofs 0x7fffffff len 8, ofs 8 len 0x7fffffff: outside    lump_wraps
//   P25 ReadHeader  whole records                    1, 2, 1000 records of each record lump                 whole_records
//   P26 ReadHeader  part of a record                 one byte over, one under, size - 1: not whole          part_record
//   P27 ReadHeader  lumps of bytes                   entities, visibility, lighting, pop at 0, 1, 7 bytes   byte_lumps
//   P28 ReadHeader  the two layouts differ           nodes 28 / 44, leafs 28 / 52, faces 20 / 28, ...       layouts_differ
//   P29 ReadHeader  the two layouts agree            the twelve unchanged lumps                             layouts_same
//   P30 RecordSize  IBSP sizes                       all 19 lumps                                           sizes_ibsp
//   P31 RecordSize  QBSP sizes                       44, 52, 28, 8, 8, 4, 4 for the seven; the rest as IBSP  sizes_qbsp
//   P32 qfiles.h    QBSP record fields               the offset of each field                               qbsp_fields
//   P33 CountFits   nothing                          count 0                                                guard_zero
//   P34 CountFits   the largest allowed and one more memsize 2, 3, 28, 44, 52, 1000, INT_MAX                guard_edges
//   R01 BSP_UInt, BSP_Int      four bytes            little-endian, sign                                    read_words
//   R02 BSP_UShort, BSP_Short  two bytes             little-endian, sign                                    read_shorts
//   R03 BSP_Float              four bytes            1.0, -2.5, a NaN; -0, a signalling NaN, -inf: bits kept read_floats
//   R04 the readers            an address off a word boundary                                               read_unaligned
#include <limits.h>
#include <stddef.h>
#include <stdlib.h>

#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/bsplump.h"

#define HEADER_SIZE	((int)sizeof(dheader_t))

// the lumps that keep their record in both layouts
static const int same_lumps[12] = { LUMP_ENTITIES, LUMP_PLANES, LUMP_VERTEXES, LUMP_VISIBILITY, LUMP_TEXINFO, LUMP_LIGHTING,
	LUMP_SURFEDGES, LUMP_MODELS, LUMP_BRUSHES, LUMP_POP, LUMP_AREAS, LUMP_AREAPORTALS };
static const int wide_lumps[7] = { LUMP_NODES, LUMP_FACES, LUMP_LEAFS, LUMP_LEAFFACES, LUMP_LEAFBRUSHES, LUMP_EDGES,
	LUMP_BRUSHSIDES };

static void put_int (byte *b, int at, unsigned int v)
{
	b[at] = (byte)v;
	b[at + 1] = (byte)(v >> 8);
	b[at + 2] = (byte)(v >> 16);
	b[at + 3] = (byte)(v >> 24);
}

// the four bytes of an ident, as they are in the file
static void set_ident (byte *b, const char *four)
{
	int		i;

	for (i = 0; i < 4; i++)
		b[i] = (byte)four[i];
}

// a header in a buffer of exactly bytes bytes (at least the header): IBSP, version 38, every lump 0 / 0
static byte *header (int bytes)
{
	byte	*b = calloc (1, bytes);

	TEST_ASSERT (b != NULL && bytes >= HEADER_SIZE);
	set_ident (b, "IBSP");
	put_int (b, 4, 38);
	return b;
}

static void set_lump (byte *b, int lump, int ofs, int len)
{
	put_int (b, 8 + 8 * lump, (unsigned int)ofs);
	put_int (b, 12 + 8 * lump, (unsigned int)len);
}

// the facts of a header whose file is length bytes long, in a layout
static bspinfo_t facts (byte *b, int length, bsplayout_t layout)
{
	bspinfo_t	info;

	TEST_CHECK (BSP_ReadHeader (b, length, layout, &info) == 0);
	return info;
}

// one lump set to ofs / len in a file of length bytes: its facts
static bsplump_t one (int lump, int ofs, int len, int length)
{
	byte		*b = header (HEADER_SIZE);
	bspinfo_t	info;

	set_lump (b, lump, ofs, len);
	info = facts (b, length, BSP_IBSP);
	free (b);
	return info.lumps[lump];
}

static int zero_info (const bspinfo_t *i)
{
	static const bspinfo_t	zero;

	return memcmp (i, &zero, sizeof(zero)) == 0;
}

static void test_short_negative (void)
{
	bspinfo_t	info;

	Fake_Reset ();
	memset (&info, 0x5a, sizeof(info));
	TEST_CHECK (BSP_ReadHeader (NULL, -1, BSP_IBSP, &info) == BSP_ERR_SHORT && zero_info (&info));
	memset (&info, 0x5a, sizeof(info));
	TEST_CHECK (BSP_ReadHeader (NULL, INT_MIN, BSP_QBSP, &info) == BSP_ERR_SHORT && zero_info (&info));
}

static void test_short_empty (void)
{
	bspinfo_t	info;

	Fake_Reset ();
	memset (&info, 0x5a, sizeof(info));
	TEST_CHECK (BSP_ReadHeader (NULL, 0, BSP_IBSP, &info) == BSP_ERR_SHORT && zero_info (&info));
}

static void test_short_cut (void)
{
	static const int	lengths[] = { 1, 3, 4, 8, 159 };
	int					i;

	Fake_Reset ();
	for (i = 0; i < 5; i++)
	{
		byte		*b = calloc (1, lengths[i]);	// exactly the bytes the file has: a read past them is reported
		bspinfo_t	info;

		memset (&info, 0x5a, sizeof(info));
		TEST_CHECK (BSP_ReadHeader (b, lengths[i], BSP_IBSP, &info) == BSP_ERR_SHORT && zero_info (&info));
		free (b);
	}
}

static void test_header_only (void)
{
	byte		*b = header (HEADER_SIZE);
	bspinfo_t	info;
	int			i;

	Fake_Reset ();
	info = facts (b, HEADER_SIZE, BSP_IBSP);
	for (i = 0; i < HEADER_LUMPS; i++)
		TEST_CHECK (info.lumps[i].fileofs == 0 && info.lumps[i].filelen == 0 && info.lumps[i].inside
				&& info.lumps[i].whole && info.lumps[i].count == 0);
	free (b);
}

static void test_reads_only_the_header (void)
{
	byte		*b = header (HEADER_SIZE);
	bspinfo_t	info;

	Fake_Reset ();
	info = facts (b, INT_MAX, BSP_IBSP);
	TEST_CHECK (info.lumps[LUMP_FACES].inside && info.lumps[LUMP_FACES].count == 0);
	free (b);
}

static void test_ident_ibsp (void)
{
	byte	*b = header (HEADER_SIZE);

	Fake_Reset ();
	TEST_CHECK (facts (b, HEADER_SIZE, BSP_IBSP).ident == IDBSPHEADER);
	free (b);
}

// the ident does not choose the layout: the caller does
static void test_ident_qbsp (void)
{
	byte		*b = header (HEADER_SIZE);
	bspinfo_t	as_ibsp, as_qbsp;

	Fake_Reset ();
	set_ident (b, "QBSP");
	set_lump (b, LUMP_NODES, 160, 44);
	as_ibsp = facts (b, 400, BSP_IBSP);
	as_qbsp = facts (b, 400, BSP_QBSP);
	TEST_CHECK (as_ibsp.ident == 0x50534251 && as_qbsp.ident == 0x50534251);
	TEST_CHECK (as_ibsp.layout == BSP_IBSP && as_qbsp.layout == BSP_QBSP);
	TEST_CHECK (as_ibsp.lumps[LUMP_NODES].size == 28 && as_ibsp.lumps[LUMP_NODES].count == 1 && !as_ibsp.lumps[LUMP_NODES].whole);
	TEST_CHECK (as_qbsp.lumps[LUMP_NODES].size == 44 && as_qbsp.lumps[LUMP_NODES].count == 1 && as_qbsp.lumps[LUMP_NODES].whole);
	free (b);
}

static void test_ident_other (void)
{
	static const char	*idents[] = { "IBSQ", "IDP2" };
	static const int	values[] = { 0x51534249, 0x32504449 };
	byte				*b = header (HEADER_SIZE);
	int					i;

	Fake_Reset ();
	for (i = 0; i < 2; i++)
	{
		set_ident (b, idents[i]);
		TEST_CHECK (facts (b, HEADER_SIZE, BSP_IBSP).ident == values[i]);
	}
	memset (b, 0, 4);
	TEST_CHECK (facts (b, HEADER_SIZE, BSP_IBSP).ident == 0);
	memset (b, 0xff, 4);
	TEST_CHECK (facts (b, HEADER_SIZE, BSP_IBSP).ident == -1);
	free (b);
}

static void test_version_38 (void)
{
	byte	*b = header (HEADER_SIZE);

	Fake_Reset ();
	TEST_CHECK (facts (b, HEADER_SIZE, BSP_IBSP).version == 38);
	free (b);
}

static void test_version_any (void)
{
	static const int	versions[] = { 37, 39, 0, -1, INT_MAX, INT_MIN };
	byte				*b = header (HEADER_SIZE);
	int					i;

	Fake_Reset ();
	for (i = 0; i < 6; i++)
	{
		put_int (b, 4, (unsigned int)versions[i]);
		TEST_CHECK (facts (b, HEADER_SIZE, BSP_IBSP).version == versions[i]);
	}
	free (b);
}

static void test_little_endian (void)
{
	byte		*b = header (HEADER_SIZE);
	bspinfo_t	info;

	Fake_Reset ();
	b[8] = 1; b[9] = 2; b[10] = 3; b[11] = 4;		// the first lump's offset: 0x04030201
	put_int (b, 12, 0x80000000u);					// its length: INT_MIN
	put_int (b, 16, 0xffffffffu);					// the second lump's offset: -1
	info = facts (b, HEADER_SIZE, BSP_IBSP);
	TEST_CHECK (info.lumps[0].fileofs == 0x04030201);
	TEST_CHECK (info.lumps[0].filelen == INT_MIN);
	TEST_CHECK (info.lumps[1].fileofs == -1);
	free (b);
}

static void test_lump_slots (void)
{
	byte		*b = header (HEADER_SIZE);
	bspinfo_t	info;
	int			i;

	Fake_Reset ();
	for (i = 0; i < HEADER_LUMPS; i++)
		set_lump (b, i, 1000 + i, 2000 + 3 * i);
	info = facts (b, HEADER_SIZE, BSP_IBSP);
	for (i = 0; i < HEADER_LUMPS; i++)
		TEST_CHECK (info.lumps[i].fileofs == 1000 + i && info.lumps[i].filelen == 2000 + 3 * i);
	free (b);
}

static void test_unaligned_data (void)
{
	byte		*b = header (HEADER_SIZE + 1);
	byte		*moved = calloc (1, HEADER_SIZE + 1);
	bspinfo_t	aligned, off;

	Fake_Reset ();
	set_lump (b, LUMP_FACES, 200, 40);
	aligned = facts (b, HEADER_SIZE, BSP_IBSP);
	memcpy (moved + 1, b, HEADER_SIZE);
	TEST_CHECK (BSP_ReadHeader (moved + 1, HEADER_SIZE, BSP_IBSP, &off) == 0);
	TEST_CHECK (memcmp (&aligned, &off, sizeof(aligned)) == 0);
	free (b);
	free (moved);
}

static void test_lump_inside (void)
{
	bsplump_t	l = one (LUMP_PLANES, 160, 20, 200);

	Fake_Reset ();
	TEST_CHECK (l.fileofs == 160 && l.filelen == 20 && l.inside && l.whole && l.count == 1 && l.size == 20);
}

static void test_lump_ends_at_end (void)
{
	Fake_Reset ();
	TEST_CHECK (one (LUMP_FACES, 180, 20, 200).inside);
	TEST_CHECK (one (LUMP_FACES, INT_MAX - 8, 8, INT_MAX).inside);
}

static void test_lump_one_past (void)
{
	Fake_Reset ();
	TEST_CHECK (!one (LUMP_FACES, 180, 21, 200).inside);
	TEST_CHECK (!one (LUMP_FACES, INT_MAX - 8, 9, INT_MAX).inside);
}

static void test_lump_starts_past (void)
{
	Fake_Reset ();
	TEST_CHECK (!one (LUMP_ENTITIES, 200, 1, 200).inside);
	TEST_CHECK (!one (LUMP_ENTITIES, 201, 1, 200).inside);
}

static void test_lump_offset_negative (void)
{
	Fake_Reset ();
	TEST_CHECK (!one (LUMP_ENTITIES, -1, 0, 200).inside);
	TEST_CHECK (!one (LUMP_ENTITIES, INT_MIN, 4, 200).inside);
	TEST_CHECK (!one (LUMP_ENTITIES, INT_MIN, 0, 200).inside);
}

static void test_lump_length_negative (void)
{
	bsplump_t	l;

	Fake_Reset ();
	l = one (LUMP_PLANES, 160, -1, 200);
	TEST_CHECK (!l.inside && !l.whole && l.count == 0);
	l = one (LUMP_PLANES, 160, INT_MIN, 200);
	TEST_CHECK (!l.inside && !l.whole && l.count == 0);
	// negative lengths that are a multiple of the record size: whole only by the length's sign
	l = one (LUMP_PLANES, 160, -20, 200);
	TEST_CHECK (!l.inside && !l.whole && l.count == 0);
	l = one (LUMP_ENTITIES, 160, -1, 200);
	TEST_CHECK (!l.inside && !l.whole && l.count == 0);
	l = one (LUMP_SURFEDGES, 160, INT_MIN, 200);
	TEST_CHECK (!l.inside && !l.whole && l.count == 0);
}

static void test_lump_in_header (void)
{
	Fake_Reset ();
	TEST_CHECK (one (LUMP_ENTITIES, 0, 8, 200).inside);
	TEST_CHECK (one (LUMP_ENTITIES, 100, 20, 200).inside);
}

static void test_lump_shared (void)
{
	byte		*b = header (HEADER_SIZE);
	bspinfo_t	info;

	Fake_Reset ();
	set_lump (b, LUMP_PLANES, 160, 40);
	set_lump (b, LUMP_VERTEXES, 160, 36);
	set_lump (b, LUMP_FACES, 170, 20);
	info = facts (b, 220, BSP_IBSP);
	TEST_CHECK (info.lumps[LUMP_PLANES].inside && info.lumps[LUMP_VERTEXES].inside && info.lumps[LUMP_FACES].inside);
	free (b);
}

static void test_lump_empty (void)
{
	Fake_Reset ();
	TEST_CHECK (one (LUMP_ENTITIES, 0, 0, 200).inside);
	TEST_CHECK (one (LUMP_ENTITIES, 100, 0, 200).inside);
	TEST_CHECK (one (LUMP_ENTITIES, 200, 0, 200).inside);
	TEST_CHECK (!one (LUMP_ENTITIES, 201, 0, 200).inside);
	TEST_CHECK (!one (LUMP_ENTITIES, INT_MAX, 0, 200).inside);
	TEST_CHECK (!one (LUMP_ENTITIES, -1, 0, 200).inside);
}

static void test_lump_unaligned (void)
{
	int		ofs;

	Fake_Reset ();
	for (ofs = 160; ofs < 164; ofs++)
	{
		bsplump_t	l = one (LUMP_PLANES, ofs, 20, 200);

		TEST_CHECK (l.inside && l.whole && l.count == 1 && l.fileofs == ofs);
	}
}

// the 32-bit sum of offset and length wraps; the facts must be computed without it
static void test_lump_wraps (void)
{
	Fake_Reset ();
	TEST_CHECK (!one (LUMP_ENTITIES, 0x7fffffff, 8, 1000).inside);
	TEST_CHECK (!one (LUMP_ENTITIES, 8, 0x7fffffff, 1000).inside);
	TEST_CHECK (!one (LUMP_ENTITIES, 0x7ffffff0, 0x20, INT_MAX).inside);
	TEST_CHECK (one (LUMP_ENTITIES, 0x7ffffff0, 0x0f, INT_MAX).inside);
}

static void test_whole_records (void)
{
	static const int	counts[] = { 1, 2, 1000 };
	int					lump, k;

	Fake_Reset ();
	for (lump = 0; lump < HEADER_LUMPS; lump++)
		for (k = 0; k < 3; k++)
		{
			int			size = BSP_RecordSize (BSP_IBSP, lump);
			bsplump_t	l = one (lump, 160, counts[k] * size, INT_MAX);

			TEST_CHECK (l.whole && l.count == counts[k] && l.size == size);
		}
}

static void test_part_record (void)
{
	int		lump;

	Fake_Reset ();
	for (lump = 0; lump < HEADER_LUMPS; lump++)
	{
		int	size = BSP_RecordSize (BSP_IBSP, lump);

		if (size == 1)
			continue;
		TEST_CHECK (!one (lump, 160, 3 * size + 1, INT_MAX).whole && one (lump, 160, 3 * size + 1, INT_MAX).count == 3);
		TEST_CHECK (!one (lump, 160, 3 * size - 1, INT_MAX).whole && one (lump, 160, 3 * size - 1, INT_MAX).count == 2);
		TEST_CHECK (!one (lump, 160, size - 1, INT_MAX).whole && one (lump, 160, size - 1, INT_MAX).count == 0);
	}
}

static void test_byte_lumps (void)
{
	static const int	lumps[] = { LUMP_ENTITIES, LUMP_VISIBILITY, LUMP_LIGHTING, LUMP_POP };
	static const int	lengths[] = { 0, 1, 7 };
	int					i, k;

	Fake_Reset ();
	for (i = 0; i < 4; i++)
		for (k = 0; k < 3; k++)
		{
			bsplump_t	l = one (lumps[i], 160, lengths[k], 400);

			TEST_CHECK (l.size == 1 && l.whole && l.count == lengths[k] && l.inside);
		}
}

static void test_layouts_differ (void)
{
	static const int	ibsp[] = { 28, 20, 28, 2, 2, 4, 4 };
	static const int	qbsp[] = { 44, 28, 52, 4, 4, 8, 8 };
	int					i;

	Fake_Reset ();
	for (i = 0; i < 7; i++)
	{
		byte		*b = header (HEADER_SIZE);
		bspinfo_t	a, q;

		set_lump (b, wide_lumps[i], 160, 308 * 2);
		a = facts (b, 2000, BSP_IBSP);
		q = facts (b, 2000, BSP_QBSP);
		TEST_CHECK (a.lumps[wide_lumps[i]].size == ibsp[i] && q.lumps[wide_lumps[i]].size == qbsp[i]);
		TEST_CHECK (a.lumps[wide_lumps[i]].count == 616 / ibsp[i] && q.lumps[wide_lumps[i]].count == 616 / qbsp[i]);
		TEST_CHECK (a.lumps[wide_lumps[i]].whole == (616 % ibsp[i] == 0) && q.lumps[wide_lumps[i]].whole == (616 % qbsp[i] == 0));
		free (b);
	}
}

static void test_layouts_same (void)
{
	int		i, k;

	Fake_Reset ();
	for (i = 0; i < 12; i++)
		for (k = 1; k <= 3; k += 2)
		{
			int			size = BSP_RecordSize (BSP_IBSP, same_lumps[i]);
			byte		*b = header (HEADER_SIZE);
			bspinfo_t	a, q;

			set_lump (b, same_lumps[i], 160, k * size);
			a = facts (b, 4000, BSP_IBSP);
			q = facts (b, 4000, BSP_QBSP);
			TEST_CHECK (memcmp (&a.lumps[same_lumps[i]], &q.lumps[same_lumps[i]], sizeof(bsplump_t)) == 0);
			free (b);
		}
}

static void test_sizes_ibsp (void)
{
	static const int	want[HEADER_LUMPS] = { 1, 20, 12, 1, 28, 76, 20, 1, 28, 2, 2, 4, 4, 48, 12, 4, 1, 8, 8 };
	int					i;

	Fake_Reset ();
	for (i = 0; i < HEADER_LUMPS; i++)
		TEST_CHECK (BSP_RecordSize (BSP_IBSP, i) == want[i]);
}

static void test_sizes_qbsp (void)
{
	static const int	want[HEADER_LUMPS] = { 1, 20, 12, 1, 44, 76, 28, 1, 52, 4, 4, 8, 4, 48, 12, 8, 1, 8, 8 };
	int					i;

	Fake_Reset ();
	for (i = 0; i < HEADER_LUMPS; i++)
		TEST_CHECK (BSP_RecordSize (BSP_QBSP, i) == want[i]);
}

// the offsets of the QBSP records' fields are those of the test formats' struct formats
static void test_qbsp_fields (void)
{
	static const struct
	{
		size_t	actual, want;
	} field[] = {
		{ offsetof (dqnode_t, planenum), 0 }, { offsetof (dqnode_t, children), 4 }, { offsetof (dqnode_t, mins), 12 },
		{ offsetof (dqnode_t, maxs), 24 }, { offsetof (dqnode_t, firstface), 36 }, { offsetof (dqnode_t, numfaces), 40 },
		{ offsetof (dqface_t, planenum), 0 }, { offsetof (dqface_t, side), 4 }, { offsetof (dqface_t, firstedge), 8 },
		{ offsetof (dqface_t, numedges), 12 }, { offsetof (dqface_t, texinfo), 16 }, { offsetof (dqface_t, styles), 20 },
		{ offsetof (dqface_t, lightofs), 24 },
		{ offsetof (dqleaf_t, contents), 0 }, { offsetof (dqleaf_t, cluster), 4 }, { offsetof (dqleaf_t, area), 8 },
		{ offsetof (dqleaf_t, mins), 12 }, { offsetof (dqleaf_t, maxs), 24 }, { offsetof (dqleaf_t, firstleafface), 36 },
		{ offsetof (dqleaf_t, numleaffaces), 40 }, { offsetof (dqleaf_t, firstleafbrush), 44 },
		{ offsetof (dqleaf_t, numleafbrushes), 48 },
		{ offsetof (dqedge_t, v), 0 },
		{ offsetof (dqbrushside_t, planenum), 0 }, { offsetof (dqbrushside_t, texinfo), 4 }
	};
	int		i;

	Fake_Reset ();
	for (i = 0; i < (int)(sizeof(field) / sizeof(field[0])); i++)
		TEST_CHECK (field[i].actual == field[i].want);
}

static void test_guard_zero (void)
{
	Fake_Reset ();
	TEST_CHECK (BSP_CountFits (0, 1) && BSP_CountFits (0, 52) && BSP_CountFits (0, INT_MAX));
}

static void test_guard_edges (void)
{
	static const int	sizes[] = { 2, 3, 28, 44, 52, 1000, INT_MAX };
	int					i;

	Fake_Reset ();
	TEST_CHECK (BSP_CountFits (INT_MAX, 1));
	for (i = 0; i < 7; i++)
	{
		TEST_CHECK (BSP_CountFits (INT_MAX / sizes[i], sizes[i]));
		TEST_CHECK (!BSP_CountFits (INT_MAX / sizes[i] + 1, sizes[i]));
	}
}

static void test_read_words (void)
{
	static const byte	b[8] = { 0x01, 0x02, 0x03, 0x04, 0xff, 0xff, 0xff, 0xff };
	static const byte	top[4] = { 0, 0, 0, 0x80 };

	Fake_Reset ();
	TEST_CHECK (BSP_UInt (b) == 0x04030201u && BSP_Int (b) == 0x04030201);
	TEST_CHECK (BSP_UInt (b + 4) == 0xffffffffu && BSP_Int (b + 4) == -1);
	TEST_CHECK (BSP_UInt (top) == 0x80000000u && BSP_Int (top) == INT_MIN);
}

static void test_read_shorts (void)
{
	static const byte	b[6] = { 0x01, 0x02, 0xff, 0xff, 0x00, 0x80 };

	Fake_Reset ();
	TEST_CHECK (BSP_UShort (b) == 0x0201 && BSP_Short (b) == 0x0201);
	TEST_CHECK (BSP_UShort (b + 2) == 0xffff && BSP_Short (b + 2) == -1);
	TEST_CHECK (BSP_UShort (b + 4) == 0x8000 && BSP_Short (b + 4) == -32768);
}

static void test_read_floats (void)
{
	static const byte	one_f[4] = { 0x00, 0x00, 0x80, 0x3f };
	static const byte	minus[4] = { 0x00, 0x00, 0x20, 0xc0 };
	static const byte	nan[4] = { 0x00, 0x00, 0xc0, 0x7f };
	static const byte	kept[3][4] = {
		{ 0x00, 0x00, 0x00, 0x80 },		// -0
		{ 0x01, 0x00, 0xa0, 0x7f },		// a signalling NaN with a payload
		{ 0x00, 0x00, 0x80, 0xff }		// minus infinity
	};
	float				f = BSP_Float (nan);
	int					i;

	Fake_Reset ();
	TEST_CHECK (BSP_Float (one_f) == 1.0f);
	TEST_CHECK (BSP_Float (minus) == -2.5f);
	TEST_CHECK (f != f);
	for (i = 0; i < 3; i++)
	{
		float			g = BSP_Float (kept[i]);
		unsigned int	bits;

		memcpy (&bits, &g, sizeof(bits));
		TEST_CHECK_ (bits == BSP_UInt (kept[i]), "the bits of float %d are kept", i);
	}
}

static void test_read_unaligned (void)
{
	byte	b[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
	int		at;

	Fake_Reset ();
	for (at = 0; at < 4; at++)
	{
		TEST_CHECK (BSP_UInt (b + at) == (unsigned int)(at | (at + 1) << 8 | (at + 2) << 16 | (at + 3) << 24));
		TEST_CHECK (BSP_UShort (b + at) == (unsigned int)(at | (at + 1) << 8));
	}
}

TEST_LIST = {
	{ "short_negative", test_short_negative },
	{ "short_empty", test_short_empty },
	{ "short_cut", test_short_cut },
	{ "header_only", test_header_only },
	{ "reads_only_the_header", test_reads_only_the_header },
	{ "ident_ibsp", test_ident_ibsp },
	{ "ident_qbsp", test_ident_qbsp },
	{ "ident_other", test_ident_other },
	{ "version_38", test_version_38 },
	{ "version_any", test_version_any },
	{ "little_endian", test_little_endian },
	{ "lump_slots", test_lump_slots },
	{ "unaligned_data", test_unaligned_data },
	{ "lump_inside", test_lump_inside },
	{ "lump_ends_at_end", test_lump_ends_at_end },
	{ "lump_one_past", test_lump_one_past },
	{ "lump_starts_past", test_lump_starts_past },
	{ "lump_offset_negative", test_lump_offset_negative },
	{ "lump_length_negative", test_lump_length_negative },
	{ "lump_in_header", test_lump_in_header },
	{ "lump_shared", test_lump_shared },
	{ "lump_empty", test_lump_empty },
	{ "lump_unaligned", test_lump_unaligned },
	{ "lump_wraps", test_lump_wraps },
	{ "whole_records", test_whole_records },
	{ "part_record", test_part_record },
	{ "byte_lumps", test_byte_lumps },
	{ "layouts_differ", test_layouts_differ },
	{ "layouts_same", test_layouts_same },
	{ "sizes_ibsp", test_sizes_ibsp },
	{ "sizes_qbsp", test_sizes_qbsp },
	{ "qbsp_fields", test_qbsp_fields },
	{ "guard_zero", test_guard_zero },
	{ "guard_edges", test_guard_edges },
	{ "read_words", test_read_words },
	{ "read_shorts", test_read_shorts },
	{ "read_floats", test_read_floats },
	{ "read_unaligned", test_read_unaligned },
	{ NULL, NULL }
};
