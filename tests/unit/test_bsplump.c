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
//   P35 RecordSize  an unknown layout                the IBSP sizes; ReadHeader keeps BSP_UNKNOWN           sizes_unknown
//   A01 BSP_Node    IBSP edges                       children -1, INT_MIN; bounds -32768, 32767; faces 0, 65535  node_ibsp
//   A02 BSP_Node    QBSP edges                       float bounds; faces INT_MAX, 2^31 and 2^32 - 1 read -1 node_qbsp
//   A03 BSP_Leaf    IBSP edges                       contents -1; cluster -1, -32768; area -1; ranges 65535 leaf_ibsp
//   A04 BSP_Leaf    QBSP edges                       cluster INT_MIN; ranges INT_MAX, 2^31 read -1           leaf_qbsp
//   A05 BSP_Face    IBSP edges                       plane 65535; side -1; numedges, texinfo -1, 32767; lightofs -1  face_ibsp
//   A06 BSP_Face    QBSP edges                       plane 2^31 reads -1, INT_MAX; numedges INT_MAX; texinfo -1   face_qbsp
//   A07 BSP_Edge    both layouts                     0, 65535; QBSP INT_MAX, 2^31 and 2^32 - 1 read -1      edges
//   A08 BSP_BrushSide both layouts                   plane 65535, 2^31 reads -1; texinfo -1, -32768, INT_MIN brushsides
//   A09 BSP_LeafFace, BSP_LeafBrush both layouts     0, 65535; QBSP INT_MAX, 2^31 reads -1                   leaf_lists
//   A10 the accessors the last record of a lump      ending at the end of the file, at an odd offset         last_record
//   A11 the accessors an unknown layout              read as IBSP records                                    unknown_reads_ibsp
//   L01 BSP_Layout  each identifier                  IBSP, QBSP; IBSQ, QBSp, zeros: BSP_UNKNOWN             layout_idents
//   L02 BSP_Layout  a short file                     0 (NULL), 1, 3, -1, INT_MIN: BSP_UNKNOWN; 4 bytes read layout_short
//   X01 ReadBspx    no directory                     the file ends with the lumps; 3 bytes after; not BSPX  bspx_none
//   X02 ReadBspx    one entry                        name, offset, length, inside; a 24-byte name ends      bspx_one
//   X03 ReadBspx    several entries                  three; max 1 fills one and returns 3; max 0, out NULL  bspx_several
//   X04 ReadBspx    an entry outside the file        past the end, negative: not inside, still listed       bspx_entry_outside
//   X05 ReadBspx    a count past the file            one entry too many, INT_MAX, -1: BSP_ERR_BSPX          bspx_count_past
//   X06 ReadBspx    a directory cut short            BSPX with no count, with 3 of its bytes: BSP_ERR_BSPX  bspx_cut_short
//   X07 ReadBspx    where it starts                  after the lump that ends last, rounded up to 4; a lump
//                                                    outside the file does not count; the header's end      bspx_start
//   X08 FindBspx    a lump by name                   no directory: 0; found, first of several; a prefix of an
//                                                    entry's name, and a name longer than it: 0; a name of all
//                                                    24 bytes; two of one name: the first; a damaged
//                                                    directory: BSP_ERR_BSPX; an entry outside the file:
//                                                    found, not inside                                      bspx_find_*
//   F01 FitsOriginal each lump at its limit          true; one past: false (models 255, faces 32768, planes
//                                                    and leaf faces 32767, lighting 4 * MAX_MAP_LIGHTING);
//                                                    pop: any size                                          fits_limits
//   F02 FitsOriginal other layouts                   an empty QBSP or unknown file: false; empty IBSP: true fits_layouts
//   F03 FitsOriginal a lump not in the file          one byte past the end, shifted, negative offset: false;
//                                                    pop outside: true                                      fits_lumps_in_file
//   F04 FitsOriginal a lump of part records          one byte over, one short: false; whole: true           fits_part_record
//   F05 LightmapsFit a lightmap the original takes   127 by 6, 6 by 128, 51 by 17 (867 luxels): true        lightmaps_fit
//   F06 LightmapsFit a lightmap it does not          128 by 1, 1 by 129, 31 by 28 (868), 52 by 17: false    lightmaps_too_large
//   F07 LightmapsFit a face without a lightmap       sky, warp, both: 300 by 300 and no edges: true         lightmaps_sky_warp
//   F08 LightmapsFit no lighting offset              31 by 28: false (the face is built all the same)       lightmaps_no_offset
//   F09 LightmapsFit no extents                      no edges, a NaN coordinate, one out of range: false    lightmaps_no_extents
//   F10 LightmapsFit an index one past its count     texinfo, surface edges (first, count, negative), edge
//                                                    number (and its negative, INT_MIN), vertex: false      lightmaps_indexes
//   F11 LightmapsFit no faces, or a bad face among good  true; the second of two bad: false                lightmaps_faces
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

static void test_sizes_unknown (void)
{
	byte		*b = header (HEADER_SIZE);
	bspinfo_t	info;
	int			i;

	Fake_Reset ();
	for (i = 0; i < HEADER_LUMPS; i++)
		TEST_CHECK (BSP_RecordSize (BSP_UNKNOWN, i) == BSP_RecordSize (BSP_IBSP, i));
	set_ident (b, "IBSQ");
	set_lump (b, LUMP_LEAFS, 160, 56);
	info = facts (b, 300, BSP_UNKNOWN);
	TEST_CHECK (info.layout == BSP_UNKNOWN && info.lumps[LUMP_LEAFS].size == 28 && info.lumps[LUMP_LEAFS].count == 2);
	free (b);
}

// ---- the records ----

static void put_short (byte *b, int at, unsigned int v)
{
	b[at] = (byte)v;
	b[at + 1] = (byte)(v >> 8);
}

static void put_float (byte *b, int at, float f)
{
	unsigned int	bits;

	memcpy (&bits, &f, sizeof(bits));
	put_int (b, at, bits);
}

// a file of a header and one lump of count records of size bytes at offset 160, the records zero: the caller fills them
// from rec (b + 160); the file has exactly those bytes
typedef struct
{
	byte		*b;
	byte		*rec;
	bspinfo_t	info;
} recfile_t;

static recfile_t records (bsplayout_t layout, int lump, int count)
{
	recfile_t	f;
	int			size = BSP_RecordSize (layout, lump);

	f.b = header (HEADER_SIZE + count * size);
	set_ident (f.b, layout == BSP_QBSP ? "QBSP" : "IBSP");
	set_lump (f.b, lump, HEADER_SIZE, count * size);
	f.rec = f.b + HEADER_SIZE;
	return f;
}

// the facts of a records() file, once its records are written
static void done (recfile_t *f, bsplayout_t layout, int lump, int count)
{
	f->info = facts (f->b, HEADER_SIZE + count * BSP_RecordSize (layout, lump), layout);
}

static void test_node_ibsp (void)
{
	recfile_t	f = records (BSP_IBSP, LUMP_NODES, 2);
	bspnode_t	n;

	Fake_Reset ();
	put_int (f.rec, 0, 7);
	put_int (f.rec, 4, 0xffffffffu);			// children: leaf 0
	put_int (f.rec, 8, 0x80000000u);
	put_short (f.rec, 12, 0x8000);				// mins -32768, 0, 1
	put_short (f.rec, 16, 1);
	put_short (f.rec, 18, 0x7fff);				// maxs 32767, -1, 0
	put_short (f.rec, 20, 0xffff);
	put_short (f.rec, 24, 0);					// firstface 0, numfaces 65535
	put_short (f.rec, 26, 0xffff);
	put_short (f.rec, 28 + 24, 0xffff);			// the second: firstface 65535, numfaces 0
	done (&f, BSP_IBSP, LUMP_NODES, 2);
	BSP_Node (&f.info, f.b, 0, &n);
	TEST_CHECK (n.planenum == 7 && n.children[0] == -1 && n.children[1] == INT_MIN);
	TEST_CHECK (n.mins[0] == -32768.0f && n.mins[1] == 0.0f && n.mins[2] == 1.0f);
	TEST_CHECK (n.maxs[0] == 32767.0f && n.maxs[1] == -1.0f && n.maxs[2] == 0.0f);
	TEST_CHECK (n.firstface == 0 && n.numfaces == 65535);
	BSP_Node (&f.info, f.b, 1, &n);
	TEST_CHECK (n.planenum == 0 && n.firstface == 65535 && n.numfaces == 0);
	free (f.b);
}

static void test_node_qbsp (void)
{
	recfile_t	f = records (BSP_QBSP, LUMP_NODES, 2);
	bspnode_t	n;

	Fake_Reset ();
	put_int (f.rec, 0, 0x7fffffffu);
	put_int (f.rec, 4, 0xfffffffeu);
	put_int (f.rec, 8, 70000);
	put_float (f.rec, 12, -100000.5f);
	put_float (f.rec, 32, 99999.25f);			// maxs[2]
	put_int (f.rec, 36, 0x7fffffffu);			// firstface INT_MAX, numfaces 2^31: -1
	put_int (f.rec, 40, 0x80000000u);
	put_int (f.rec, 44 + 36, 65536);
	put_int (f.rec, 44 + 40, 0xffffffffu);
	done (&f, BSP_QBSP, LUMP_NODES, 2);
	BSP_Node (&f.info, f.b, 0, &n);
	TEST_CHECK (n.planenum == INT_MAX && n.children[0] == -2 && n.children[1] == 70000);
	TEST_CHECK (n.mins[0] == -100000.5f && n.maxs[2] == 99999.25f && n.mins[1] == 0.0f);
	TEST_CHECK (n.firstface == INT_MAX && n.numfaces == -1);
	BSP_Node (&f.info, f.b, 1, &n);
	TEST_CHECK (n.firstface == 65536 && n.numfaces == -1);
	free (f.b);
}

static void test_leaf_ibsp (void)
{
	recfile_t	f = records (BSP_IBSP, LUMP_LEAFS, 2);
	bspleaf_t	l;

	Fake_Reset ();
	put_int (f.rec, 0, 0xffffffffu);			// contents -1
	put_short (f.rec, 4, 0xffff);				// cluster -1
	put_short (f.rec, 6, 0xffff);				// area -1
	put_short (f.rec, 8, 0x8000);
	put_short (f.rec, 18, 0x7fff);				// maxs[2]
	put_short (f.rec, 20, 0xffff);
	put_short (f.rec, 22, 0x8000);
	put_short (f.rec, 24, 1);
	put_short (f.rec, 26, 0xffff);
	put_short (f.rec, 28 + 4, 0x8000);			// the second: cluster -32768, area 32767
	put_short (f.rec, 28 + 6, 0x7fff);
	done (&f, BSP_IBSP, LUMP_LEAFS, 2);
	BSP_Leaf (&f.info, f.b, 0, &l);
	TEST_CHECK (l.contents == -1 && l.cluster == -1 && l.area == -1);
	TEST_CHECK (l.mins[0] == -32768.0f && l.maxs[2] == 32767.0f);
	TEST_CHECK (l.firstleafface == 65535 && l.numleaffaces == 32768 && l.firstleafbrush == 1 && l.numleafbrushes == 65535);
	BSP_Leaf (&f.info, f.b, 1, &l);
	TEST_CHECK (l.contents == 0 && l.cluster == -32768 && l.area == 32767 && l.firstleafface == 0);
	free (f.b);
}

static void test_leaf_qbsp (void)
{
	recfile_t	f = records (BSP_QBSP, LUMP_LEAFS, 1);
	bspleaf_t	l;

	Fake_Reset ();
	put_int (f.rec, 0, 1);
	put_int (f.rec, 4, 0x80000000u);			// cluster INT_MIN
	put_int (f.rec, 8, 70000);					// area
	put_float (f.rec, 12, 0.5f);
	put_float (f.rec, 32, -8192.0f);			// maxs[2]
	put_int (f.rec, 36, 0x7fffffffu);
	put_int (f.rec, 40, 0x80000000u);
	put_int (f.rec, 44, 65536);
	put_int (f.rec, 48, 0xffffffffu);
	done (&f, BSP_QBSP, LUMP_LEAFS, 1);
	BSP_Leaf (&f.info, f.b, 0, &l);
	TEST_CHECK (l.contents == 1 && l.cluster == INT_MIN && l.area == 70000);
	TEST_CHECK (l.mins[0] == 0.5f && l.maxs[2] == -8192.0f);
	TEST_CHECK (l.firstleafface == INT_MAX && l.numleaffaces == -1 && l.firstleafbrush == 65536 && l.numleafbrushes == -1);
	free (f.b);
}

static void test_face_ibsp (void)
{
	recfile_t	f = records (BSP_IBSP, LUMP_FACES, 2);
	bspface_t	face;

	Fake_Reset ();
	put_short (f.rec, 0, 0xffff);				// planenum 65535
	put_short (f.rec, 2, 0xffff);				// side -1
	put_int (f.rec, 4, 0x80000000u);			// firstedge INT_MIN
	put_short (f.rec, 8, 0xffff);				// numedges -1
	put_short (f.rec, 10, 0xffff);				// texinfo -1
	f.rec[12] = 0; f.rec[13] = 1; f.rec[14] = 254; f.rec[15] = 255;
	put_int (f.rec, 16, 0xffffffffu);			// lightofs -1
	put_short (f.rec, 20 + 2, 1);
	put_int (f.rec, 20 + 4, 0x7fffffffu);
	put_short (f.rec, 20 + 8, 0x7fff);
	put_short (f.rec, 20 + 10, 0x7fff);
	put_int (f.rec, 20 + 16, 0x7fffffffu);
	done (&f, BSP_IBSP, LUMP_FACES, 2);
	BSP_Face (&f.info, f.b, 0, &face);
	TEST_CHECK (face.planenum == 65535 && face.side == -1 && face.firstedge == INT_MIN);
	TEST_CHECK (face.numedges == -1 && face.texinfo == -1 && face.lightofs == -1);
	TEST_CHECK (face.styles[0] == 0 && face.styles[1] == 1 && face.styles[2] == 254 && face.styles[3] == 255);
	BSP_Face (&f.info, f.b, 1, &face);
	TEST_CHECK (face.planenum == 0 && face.side == 1 && face.firstedge == INT_MAX);
	TEST_CHECK (face.numedges == 32767 && face.texinfo == 32767 && face.lightofs == INT_MAX);
	free (f.b);
}

static void test_face_qbsp (void)
{
	recfile_t	f = records (BSP_QBSP, LUMP_FACES, 2);
	bspface_t	face;

	Fake_Reset ();
	put_int (f.rec, 0, 0x80000000u);			// planenum 2^31: -1
	put_int (f.rec, 4, 0xffffffffu);
	put_int (f.rec, 8, 65536);
	put_int (f.rec, 12, 0x7fffffffu);
	put_int (f.rec, 16, 0xffffffffu);
	f.rec[20] = 255; f.rec[21] = 2; f.rec[22] = 3; f.rec[23] = 4;
	put_int (f.rec, 24, 0xffffffffu);
	put_int (f.rec, 28, 0x7fffffffu);			// the second: planenum INT_MAX, texinfo 70000
	put_int (f.rec, 28 + 16, 70000);
	done (&f, BSP_QBSP, LUMP_FACES, 2);
	BSP_Face (&f.info, f.b, 0, &face);
	TEST_CHECK (face.planenum == -1 && face.side == -1 && face.firstedge == 65536);
	TEST_CHECK (face.numedges == INT_MAX && face.texinfo == -1 && face.lightofs == -1);
	TEST_CHECK (face.styles[0] == 255 && face.styles[1] == 2 && face.styles[2] == 3 && face.styles[3] == 4);
	BSP_Face (&f.info, f.b, 1, &face);
	TEST_CHECK (face.planenum == INT_MAX && face.texinfo == 70000 && face.side == 0);
	free (f.b);
}

static void test_edges (void)
{
	recfile_t	f = records (BSP_IBSP, LUMP_EDGES, 1);
	recfile_t	q = records (BSP_QBSP, LUMP_EDGES, 3);
	bspedge_t	e;

	Fake_Reset ();
	put_short (f.rec, 0, 0);
	put_short (f.rec, 2, 0xffff);
	done (&f, BSP_IBSP, LUMP_EDGES, 1);
	BSP_Edge (&f.info, f.b, 0, &e);
	TEST_CHECK (e.v[0] == 0 && e.v[1] == 65535);
	put_int (q.rec, 0, 0x7fffffffu);
	put_int (q.rec, 4, 0x80000000u);
	put_int (q.rec, 8, 0xffffffffu);
	put_int (q.rec, 12, 65536);
	put_int (q.rec, 16, 1);
	done (&q, BSP_QBSP, LUMP_EDGES, 3);
	BSP_Edge (&q.info, q.b, 0, &e);
	TEST_CHECK (e.v[0] == INT_MAX && e.v[1] == -1);
	BSP_Edge (&q.info, q.b, 1, &e);
	TEST_CHECK (e.v[0] == -1 && e.v[1] == 65536);
	BSP_Edge (&q.info, q.b, 2, &e);
	TEST_CHECK (e.v[0] == 1 && e.v[1] == 0);
	free (f.b);
	free (q.b);
}

static void test_brushsides (void)
{
	recfile_t		f = records (BSP_IBSP, LUMP_BRUSHSIDES, 2);
	recfile_t		q = records (BSP_QBSP, LUMP_BRUSHSIDES, 2);
	bspbrushside_t	s;

	Fake_Reset ();
	put_short (f.rec, 0, 0xffff);
	put_short (f.rec, 2, 0xffff);
	put_short (f.rec, 6, 0x8000);
	done (&f, BSP_IBSP, LUMP_BRUSHSIDES, 2);
	BSP_BrushSide (&f.info, f.b, 0, &s);
	TEST_CHECK (s.planenum == 65535 && s.texinfo == -1);
	BSP_BrushSide (&f.info, f.b, 1, &s);
	TEST_CHECK (s.planenum == 0 && s.texinfo == -32768);
	put_int (q.rec, 0, 0x80000000u);
	put_int (q.rec, 4, 0xffffffffu);
	put_int (q.rec, 8, 0x7fffffffu);
	put_int (q.rec, 12, 0x80000000u);
	done (&q, BSP_QBSP, LUMP_BRUSHSIDES, 2);
	BSP_BrushSide (&q.info, q.b, 0, &s);
	TEST_CHECK (s.planenum == -1 && s.texinfo == -1);
	BSP_BrushSide (&q.info, q.b, 1, &s);
	TEST_CHECK (s.planenum == INT_MAX && s.texinfo == INT_MIN);
	free (f.b);
	free (q.b);
}

static void test_leaf_lists (void)
{
	static const int	lumps[2] = { LUMP_LEAFFACES, LUMP_LEAFBRUSHES };
	int					k;

	Fake_Reset ();
	for (k = 0; k < 2; k++)
	{
		int			(*reader) (const bspinfo_t *, const void *, int) = k ? BSP_LeafBrush : BSP_LeafFace;
		recfile_t	f = records (BSP_IBSP, lumps[k], 2);
		recfile_t	q = records (BSP_QBSP, lumps[k], 3);

		put_short (f.rec, 2, 0xffff);
		done (&f, BSP_IBSP, lumps[k], 2);
		TEST_CHECK (reader (&f.info, f.b, 0) == 0 && reader (&f.info, f.b, 1) == 65535);
		put_int (q.rec, 0, 65536);
		put_int (q.rec, 4, 0x7fffffffu);
		put_int (q.rec, 8, 0x80000000u);
		done (&q, BSP_QBSP, lumps[k], 3);
		TEST_CHECK (reader (&q.info, q.b, 0) == 65536 && reader (&q.info, q.b, 1) == INT_MAX && reader (&q.info, q.b, 2) == -1);
		free (f.b);
		free (q.b);
	}
}

// the last record ends at the end of the file (a read past it is reported), from an offset off a word boundary
static void test_last_record (void)
{
	int			size = BSP_RecordSize (BSP_QBSP, LUMP_EDGES);
	byte		*b = header (HEADER_SIZE + 1 + 3 * size);
	bspinfo_t	info;
	bspedge_t	e;

	Fake_Reset ();
	set_ident (b, "QBSP");
	set_lump (b, LUMP_EDGES, HEADER_SIZE + 1, 3 * size);
	put_int (b, HEADER_SIZE + 1 + 2 * size, 12345);
	put_int (b, HEADER_SIZE + 1 + 2 * size + 4, 0xfffffffeu);
	info = facts (b, HEADER_SIZE + 1 + 3 * size, BSP_QBSP);
	BSP_Edge (&info, b, 2, &e);
	TEST_CHECK (e.v[0] == 12345 && e.v[1] == -1);
	free (b);
}

static void test_unknown_reads_ibsp (void)
{
	recfile_t		f = records (BSP_IBSP, LUMP_BRUSHSIDES, 1);
	bspbrushside_t	s;

	Fake_Reset ();
	set_ident (f.b, "XBSP");
	put_short (f.rec, 0, 0xfffe);
	put_short (f.rec, 2, 0xfffe);
	done (&f, BSP_UNKNOWN, LUMP_BRUSHSIDES, 1);
	BSP_BrushSide (&f.info, f.b, 0, &s);
	TEST_CHECK (s.planenum == 65534 && s.texinfo == -2);
	free (f.b);
}

// ---- the layout ----

static void test_layout_idents (void)
{
	static const struct
	{
		const char	*ident;
		bsplayout_t	layout;
	} want[] = { { "IBSP", BSP_IBSP }, { "QBSP", BSP_QBSP }, { "IBSQ", BSP_UNKNOWN }, { "QBSp", BSP_UNKNOWN },
		{ "PSBI", BSP_UNKNOWN } };
	byte	*b = header (HEADER_SIZE);
	int		i;

	Fake_Reset ();
	for (i = 0; i < (int)(sizeof(want) / sizeof(want[0])); i++)
	{
		set_ident (b, want[i].ident);
		TEST_CHECK_ (BSP_Layout (b, HEADER_SIZE) == want[i].layout, "%s", want[i].ident);
	}
	memset (b, 0, 4);
	TEST_CHECK (BSP_Layout (b, HEADER_SIZE) == BSP_UNKNOWN);
	free (b);
}

static void test_layout_short (void)
{
	byte	*b = calloc (1, 4);

	Fake_Reset ();
	TEST_CHECK (BSP_Layout (NULL, 0) == BSP_UNKNOWN);
	set_ident (b, "QBSP");
	TEST_CHECK (BSP_Layout (b, 1) == BSP_UNKNOWN && BSP_Layout (b, 3) == BSP_UNKNOWN);
	TEST_CHECK (BSP_Layout (b, 4) == BSP_QBSP);
	TEST_CHECK (BSP_Layout (b, -1) == BSP_UNKNOWN && BSP_Layout (b, INT_MIN) == BSP_UNKNOWN);
	free (b);
}

// ---- the BSPX directory ----

// a file of a header, an entity lump of lumplen bytes at 160 and then the bytes of tail; the file has exactly those bytes
static byte *bspx_file (int lumplen, const byte *tail, int taillen, bspinfo_t *info)
{
	byte	*b = header (HEADER_SIZE + lumplen + taillen);

	set_lump (b, LUMP_ENTITIES, HEADER_SIZE, lumplen);
	if (taillen)
		memcpy (b + HEADER_SIZE + lumplen, tail, taillen);
	*info = facts (b, HEADER_SIZE + lumplen + taillen, BSP_IBSP);
	return b;
}

// a directory that says it has count entries and holds the first `entries` of them, written into d: the names are "L0",
// "L1"..., each lump at offset 160 with length 4; its size in bytes
static int bspx_dir (byte *d, int count, int entries)
{
	int		i;

	set_ident (d, "BSPX");
	put_int (d, 4, (unsigned int)count);
	for (i = 0; i < entries; i++)
	{
		memset (d + 8 + 32 * i, 0, 24);
		d[8 + 32 * i] = 'L';
		d[9 + 32 * i] = (byte)('0' + i);
		put_int (d, 8 + 32 * i + 24, 160);
		put_int (d, 8 + 32 * i + 28, 4);
	}
	return 8 + 32 * entries;
}

static void test_bspx_none (void)
{
	static const byte	three[3] = { 'B', 'S', 'P' };
	static const byte	other[8] = { 'B', 'S', 'P', 'Y', 1, 0, 0, 0 };
	bspinfo_t			info;
	bspxlump_t			out[1];
	byte				*b;

	Fake_Reset ();
	b = bspx_file (8, NULL, 0, &info);
	TEST_CHECK (BSP_ReadBspx (b, HEADER_SIZE + 8, &info, out, 1) == 0);
	free (b);
	b = bspx_file (8, three, 3, &info);
	TEST_CHECK (BSP_ReadBspx (b, HEADER_SIZE + 11, &info, out, 1) == 0);
	free (b);
	b = bspx_file (8, other, 8, &info);
	TEST_CHECK (BSP_ReadBspx (b, HEADER_SIZE + 16, &info, out, 1) == 0);
	free (b);
}

static void test_bspx_one (void)
{
	byte		d[40];
	bspinfo_t	info;
	bspxlump_t	out[2];
	byte		*b;
	int			n = bspx_dir (d, 1, 1);

	Fake_Reset ();
	memset (d + 8, 'N', 24);					// a name of all 24 bytes, no zero among them
	b = bspx_file (4, d, n, &info);
	memset (out, 0x5a, sizeof(out));
	TEST_CHECK (BSP_ReadBspx (b, HEADER_SIZE + 4 + n, &info, out, 2) == 1);
	TEST_CHECK (strlen (out[0].name) == BSPX_NAMELEN && out[0].name[0] == 'N' && out[0].name[BSPX_NAMELEN] == 0);
	TEST_CHECK (out[0].fileofs == 160 && out[0].filelen == 4 && out[0].inside);
	TEST_CHECK (out[1].fileofs == 0x5a5a5a5a);	// not written
	free (b);
}

static void test_bspx_several (void)
{
	byte		d[8 + 3 * 32];
	bspinfo_t	info;
	bspxlump_t	out[3];
	byte		*b;
	int			n = bspx_dir (d, 3, 3), i;

	Fake_Reset ();
	b = bspx_file (4, d, n, &info);
	TEST_CHECK (BSP_ReadBspx (b, HEADER_SIZE + 4 + n, &info, out, 3) == 3);
	for (i = 0; i < 3; i++)
		TEST_CHECK (out[i].name[0] == 'L' && out[i].name[1] == '0' + i && out[i].name[2] == 0 && out[i].inside);
	memset (out, 0x5a, sizeof(out));
	TEST_CHECK (BSP_ReadBspx (b, HEADER_SIZE + 4 + n, &info, out, 1) == 3);
	TEST_CHECK (out[0].name[1] == '0' && out[1].fileofs == 0x5a5a5a5a);
	TEST_CHECK (BSP_ReadBspx (b, HEADER_SIZE + 4 + n, &info, NULL, 0) == 3);
	put_int (d, 4, 0);
	free (b);
	b = bspx_file (4, d, 8, &info);
	TEST_CHECK (BSP_ReadBspx (b, HEADER_SIZE + 12, &info, out, 3) == 0);
	free (b);
}

static void test_bspx_entry_outside (void)
{
	byte		d[8 + 2 * 32];
	bspinfo_t	info;
	bspxlump_t	out[2];
	byte		*b;
	int			n = bspx_dir (d, 2, 2), length = HEADER_SIZE + 4 + 8 + 2 * 32;

	Fake_Reset ();
	put_int (d, 8 + 24, (unsigned int)length);	// one byte past the end
	put_int (d, 8 + 28, 1);
	put_int (d, 40 + 24, 0xffffffffu);			// a negative offset
	b = bspx_file (4, d, n, &info);
	TEST_CHECK (BSP_ReadBspx (b, length, &info, out, 2) == 2);
	TEST_CHECK (!out[0].inside && out[0].fileofs == length && out[0].filelen == 1);
	TEST_CHECK (!out[1].inside && out[1].fileofs == -1);
	free (b);
}

static void test_bspx_count_past (void)
{
	static const unsigned int	counts[] = { 2, 0x7fffffffu, 0xffffffffu };
	byte						d[8 + 32];
	bspinfo_t					info;
	bspxlump_t					out[2];
	int							i;

	Fake_Reset ();
	for (i = 0; i < 3; i++)
	{
		byte	*b;

		bspx_dir (d, 1, 1);
		put_int (d, 4, counts[i]);
		b = bspx_file (4, d, (int)sizeof(d), &info);
		TEST_CHECK_ (BSP_ReadBspx (b, HEADER_SIZE + 4 + (int)sizeof(d), &info, out, 2) == BSP_ERR_BSPX, "count %u", counts[i]);
		free (b);
	}
}

static void test_bspx_cut_short (void)
{
	byte		d[7] = { 'B', 'S', 'P', 'X', 1, 0, 0 };
	bspinfo_t	info;
	bspxlump_t	out[1];
	byte		*b;

	Fake_Reset ();
	b = bspx_file (4, d, 4, &info);
	TEST_CHECK (BSP_ReadBspx (b, HEADER_SIZE + 8, &info, out, 1) == BSP_ERR_BSPX);
	free (b);
	b = bspx_file (4, d, 7, &info);
	TEST_CHECK (BSP_ReadBspx (b, HEADER_SIZE + 11, &info, out, 1) == BSP_ERR_BSPX);
	free (b);
}

static void test_bspx_start (void)
{
	byte		d[8 + 32];
	bspinfo_t	info;
	bspxlump_t	out[1];
	byte		*b;
	int			n = bspx_dir (d, 1, 1);

	Fake_Reset ();
	// the lump that ends last ends at 161: the directory starts at 164, after three bytes of padding
	b = header (164 + n);
	set_lump (b, LUMP_ENTITIES, HEADER_SIZE, 1);
	memcpy (b + 164, d, n);
	info = facts (b, 164 + n, BSP_IBSP);
	TEST_CHECK (BSP_ReadBspx (b, 164 + n, &info, out, 1) == 1);
	memcpy (b + 161, d, 4);						// a directory right after the lump, not rounded up: not one
	memset (b + 164, 0, 4);
	TEST_CHECK (BSP_ReadBspx (b, 164 + n, &info, out, 1) == 0);
	free (b);
	// a lump that is not inside the file does not move the start; with no lump inside it is the header's end
	b = header (HEADER_SIZE + n);
	set_lump (b, LUMP_LIGHTING, HEADER_SIZE + n, 4);
	memcpy (b + HEADER_SIZE, d, n);
	info = facts (b, HEADER_SIZE + n, BSP_IBSP);
	TEST_CHECK (!info.lumps[LUMP_LIGHTING].inside);
	TEST_CHECK (BSP_ReadBspx (b, HEADER_SIZE + n, &info, out, 1) == 1 && out[0].name[0] == 'L');
	free (b);
}

// a name shorter than an entry's written into the directory entry i of d (bspx_dir's layout), zero bytes after it
static void bspx_name (byte *d, int i, const char *name)
{
	memset (d + 8 + 32 * i, 0, 24);
	memcpy (d + 8 + 32 * i, name, strlen (name) + 1);
}

static void test_bspx_find_none (void)
{
	byte		d[8 + 32];
	bspinfo_t	info;
	bspxlump_t	out;
	byte		*b;
	int			n = bspx_dir (d, 1, 1);

	Fake_Reset ();
	b = bspx_file (8, NULL, 0, &info);
	TEST_CHECK (BSP_FindBspx (b, HEADER_SIZE + 8, &info, "L0", &out) == 0);
	free (b);
	b = bspx_file (4, d, n, &info);
	TEST_CHECK (BSP_FindBspx (b, HEADER_SIZE + 4 + n, &info, "L1", &out) == 0);
	free (b);
}

static void test_bspx_find_first_of_several (void)
{
	byte		d[8 + 3 * 32];
	bspinfo_t	info;
	bspxlump_t	out;
	byte		*b;
	int			n = bspx_dir (d, 3, 3);

	Fake_Reset ();
	put_int (d, 8 + 32 + 28, 8);				// L1 is 8 bytes long
	b = bspx_file (8, d, n, &info);
	memset (&out, 0x5a, sizeof(out));
	TEST_CHECK (BSP_FindBspx (b, HEADER_SIZE + 8 + n, &info, "L1", &out) == 1);
	TEST_CHECK (!strcmp (out.name, "L1") && out.fileofs == 160 && out.filelen == 8 && out.inside);
	TEST_CHECK (BSP_FindBspx (b, HEADER_SIZE + 8 + n, &info, "L2", &out) == 1 && out.filelen == 4);
	free (b);
}

static void test_bspx_find_names (void)
{
	static const char	whole[] = "NNNNNNNNNNNNNNNNNNNNNNNN";	// all 24 bytes of the entry
	byte				d[8 + 3 * 32];
	bspinfo_t			info;
	bspxlump_t			out;
	byte				*b;
	int					n = bspx_dir (d, 3, 3);

	Fake_Reset ();
	TEST_CHECK (strlen (whole) == BSPX_NAMELEN);
	bspx_name (d, 0, "LIGHTGRID_OCTREE");
	bspx_name (d, 1, "LIGHT");
	memset (d + 8 + 64, 'N', BSPX_NAMELEN);
	b = bspx_file (4, d, n, &info);
	// a prefix of an entry's name is not that entry; an entry's name is not a longer one
	TEST_CHECK (BSP_FindBspx (b, HEADER_SIZE + 4 + n, &info, "LIGHTGRID", &out) == 0);
	TEST_CHECK (BSP_FindBspx (b, HEADER_SIZE + 4 + n, &info, "LIGHTS", &out) == 0);
	TEST_CHECK (BSP_FindBspx (b, HEADER_SIZE + 4 + n, &info, "LIGHT", &out) == 1 && !strcmp (out.name, "LIGHT"));
	TEST_CHECK (BSP_FindBspx (b, HEADER_SIZE + 4 + n, &info, "LIGHTGRID_OCTREE", &out) == 1);
	TEST_CHECK (BSP_FindBspx (b, HEADER_SIZE + 4 + n, &info, whole, &out) == 1 && !strcmp (out.name, whole));
	free (b);
}

static void test_bspx_find_same_name (void)
{
	byte		d[8 + 2 * 32];
	bspinfo_t	info;
	bspxlump_t	out;
	byte		*b;
	int			n = bspx_dir (d, 2, 2);

	Fake_Reset ();
	bspx_name (d, 1, "L0");
	put_int (d, 8 + 32 + 28, 8);				// the second L0 is 8 bytes long
	b = bspx_file (8, d, n, &info);
	TEST_CHECK (BSP_FindBspx (b, HEADER_SIZE + 8 + n, &info, "L0", &out) == 1 && out.filelen == 4);
	free (b);
}

static void test_bspx_find_damaged (void)
{
	byte		d[8 + 32];
	bspinfo_t	info;
	bspxlump_t	out;
	byte		*b;

	Fake_Reset ();
	bspx_dir (d, 1, 1);
	put_int (d, 4, 2);							// two entries, room for one
	b = bspx_file (4, d, (int)sizeof(d), &info);
	TEST_CHECK (BSP_FindBspx (b, HEADER_SIZE + 4 + (int)sizeof(d), &info, "L0", &out) == BSP_ERR_BSPX);
	free (b);
	b = bspx_file (4, d, 7, &info);				// BSPX and three bytes of the count
	TEST_CHECK (BSP_FindBspx (b, HEADER_SIZE + 11, &info, "L0", &out) == BSP_ERR_BSPX);
	free (b);
}

static void test_bspx_find_outside (void)
{
	byte		d[8 + 32];
	bspinfo_t	info;
	bspxlump_t	out;
	byte		*b;
	int			n = bspx_dir (d, 1, 1), length = HEADER_SIZE + 4 + 8 + 32;

	Fake_Reset ();
	put_int (d, 8 + 24, (unsigned int)length - 2);	// three bytes from two before the end
	put_int (d, 8 + 28, 3);
	b = bspx_file (4, d, n, &info);
	TEST_CHECK (BSP_FindBspx (b, length, &info, "L0", &out) == 1);
	TEST_CHECK (!out.inside && out.fileofs == length - 2 && out.filelen == 3);
	free (b);
}

// ---- whether a map fits the original game ----

static void test_fits_limits (void)
{
	// the nodes, leafs, leaf brushes, brushes and brush sides less the box hull's room; the models one less than a byte
	// numbers (the world is model 1), the faces a signed 16-bit leaf face number, the planes and leaf faces the most a
	// signed 16-bit number holds, the lighting four times MAX_MAP_LIGHTING, the area portals no more than the areas
	static const int	limit[HEADER_LUMPS] = { 0x40000, 32767, 65536, 0x100000, 65536 - 6, 8192, 32768, 4 * 0x200000,
		65536 - 1, 32767, 65536 - 1, 128000, 255999, 255, 8192 - 1, 65536 - 6, -1, 256, 256 };
	int					lump;

	Fake_Reset ();
	for (lump = 0; lump < HEADER_LUMPS; lump++)
	{
		int			size = BSP_RecordSize (BSP_IBSP, lump);
		byte		*b = header (HEADER_SIZE);
		bspinfo_t	info;

		if (limit[lump] < 0)
		{
			set_lump (b, lump, HEADER_SIZE, INT_MAX - HEADER_SIZE);	// a lump with no limit: any size
			info = facts (b, INT_MAX, BSP_IBSP);
			TEST_CHECK_ (BSP_FitsOriginal (&info), "lump %d", lump);
			free (b);
			continue;
		}
		set_lump (b, lump, HEADER_SIZE, limit[lump] * size);
		info = facts (b, INT_MAX, BSP_IBSP);
		TEST_CHECK_ (BSP_FitsOriginal (&info), "lump %d at its limit", lump);
		set_lump (b, lump, HEADER_SIZE, (limit[lump] + 1) * size);
		info = facts (b, INT_MAX, BSP_IBSP);
		TEST_CHECK_ (!BSP_FitsOriginal (&info), "lump %d one past", lump);
		free (b);
	}
}

static void test_fits_layouts (void)
{
	byte		*b = header (HEADER_SIZE);
	bspinfo_t	info;

	Fake_Reset ();
	set_ident (b, "IBSP");
	info = facts (b, HEADER_SIZE, BSP_IBSP);
	TEST_CHECK (BSP_FitsOriginal (&info));
	set_ident (b, "QBSP");
	info = facts (b, HEADER_SIZE, BSP_QBSP);
	TEST_CHECK (!BSP_FitsOriginal (&info));
	set_ident (b, "XBSP");
	info = facts (b, HEADER_SIZE, BSP_UNKNOWN);
	TEST_CHECK (!BSP_FitsOriginal (&info));
	free (b);
}

// a map within every count that has one lump outside the file, or one that is not whole records, is not playable
static void test_fits_lumps_in_file (void)
{
	static const int	lumps[] = { LUMP_VERTEXES, LUMP_PLANES, LUMP_ENTITIES, LUMP_LIGHTING, LUMP_AREAPORTALS };
	int					i;

	Fake_Reset ();
	for (i = 0; i < (int)(sizeof(lumps) / sizeof(lumps[0])); i++)
	{
		int			lump = lumps[i];
		int			size = BSP_RecordSize (BSP_IBSP, lump);
		byte		*b = header (HEADER_SIZE + 4 * size);
		bspinfo_t	info;

		set_lump (b, lump, HEADER_SIZE, 4 * size);
		info = facts (b, HEADER_SIZE + 4 * size, BSP_IBSP);
		TEST_CHECK_ (BSP_FitsOriginal (&info), "lump %d inside", lump);
		info = facts (b, HEADER_SIZE + 4 * size - 1, BSP_IBSP);		// one byte of the lump is not in the file
		TEST_CHECK_ (!BSP_FitsOriginal (&info), "lump %d outside", lump);
		set_lump (b, lump, HEADER_SIZE + 1, 4 * size);
		info = facts (b, HEADER_SIZE + 4 * size, BSP_IBSP);			// starts a byte later: ends past the file
		TEST_CHECK_ (!BSP_FitsOriginal (&info), "lump %d shifted out", lump);
		set_lump (b, lump, -HEADER_SIZE, 4 * size);
		info = facts (b, HEADER_SIZE + 4 * size, BSP_IBSP);			// a negative offset
		TEST_CHECK_ (!BSP_FitsOriginal (&info), "lump %d at a negative offset", lump);
		free (b);
	}
	// the pop lump no loader reads may lie anywhere
	{
		byte		*b = header (HEADER_SIZE);
		bspinfo_t	info;

		set_lump (b, LUMP_POP, HEADER_SIZE + 100, 8);
		info = facts (b, HEADER_SIZE, BSP_IBSP);
		TEST_CHECK (BSP_FitsOriginal (&info));
		free (b);
	}
}

static void test_fits_part_record (void)
{
	static const int	lumps[] = { LUMP_VERTEXES, LUMP_PLANES, LUMP_FACES, LUMP_MODELS };
	int					i;

	Fake_Reset ();
	for (i = 0; i < (int)(sizeof(lumps) / sizeof(lumps[0])); i++)
	{
		int			lump = lumps[i];
		int			size = BSP_RecordSize (BSP_IBSP, lump);
		byte		*b = header (HEADER_SIZE + 2 * size);
		bspinfo_t	info;

		set_lump (b, lump, HEADER_SIZE, size + 1);					// a record and one byte over
		info = facts (b, HEADER_SIZE + 2 * size, BSP_IBSP);
		TEST_CHECK_ (!BSP_FitsOriginal (&info), "lump %d one byte over", lump);
		set_lump (b, lump, HEADER_SIZE, size - 1);					// less than a record
		info = facts (b, HEADER_SIZE + 2 * size, BSP_IBSP);
		TEST_CHECK_ (!BSP_FitsOriginal (&info), "lump %d one byte short", lump);
		set_lump (b, lump, HEADER_SIZE, 2 * size);
		info = facts (b, HEADER_SIZE + 2 * size, BSP_IBSP);
		TEST_CHECK_ (BSP_FitsOriginal (&info), "lump %d whole", lump);
		free (b);
	}
}

// ---- BSP_LightmapsFitOriginal: an image of one face on a rectangle of s by t luxels (16 texels a luxel) ----

typedef struct
{
	byte	*b;
	int		length;
} lmimage_t;

enum { LM_VERTS = 4, LM_EDGES = 5, LM_SURFEDGES = 4 };		// the vertexes of the rectangle, its edges (0 is not used)

// the offsets of the lumps in the image
#define LM_VERT_OFS		HEADER_SIZE
#define LM_EDGE_OFS		(LM_VERT_OFS + LM_VERTS * (int)sizeof(dvertex_t))
#define LM_SURFEDGE_OFS	(LM_EDGE_OFS + LM_EDGES * (int)sizeof(dedge_t))
#define LM_TEXINFO_OFS	(LM_SURFEDGE_OFS + LM_SURFEDGES * (int)sizeof(int))
#define LM_FACE_OFS		(LM_TEXINFO_OFS + (int)sizeof(texinfo_t))
#define LM_LENGTH		(LM_FACE_OFS + (int)sizeof(dface_t))

// the face's record fields (dface_t)
static void lm_face (lmimage_t *m, int firstedge, int numedges, int texinfo, int lightofs)
{
	put_int (m->b, LM_FACE_OFS + 4, (unsigned int)firstedge);
	put_short (m->b, LM_FACE_OFS + 8, (unsigned int)numedges);
	put_short (m->b, LM_FACE_OFS + 10, (unsigned int)texinfo);
	put_int (m->b, LM_FACE_OFS + 16, (unsigned int)lightofs);
}

// one face, its four edges and vertexes of an s by t luxel rectangle in the texture axes (1 0 0) and (0 1 0), and its
// texinfo with the flags given
static lmimage_t lm_image (int s, int t, int flags)
{
	lmimage_t	m = { header (LM_LENGTH), LM_LENGTH };
	const float	x = 16.0f * (float)(s - 1), y = 16.0f * (float)(t - 1);
	const float	points[LM_VERTS][2] = { { 0, 0 }, { 0, y }, { x, y }, { x, 0 } };
	int			i;

	for (i = 0; i < LM_VERTS; i++)
	{
		put_float (m.b, LM_VERT_OFS + i * (int)sizeof(dvertex_t), points[i][0]);
		put_float (m.b, LM_VERT_OFS + i * (int)sizeof(dvertex_t) + 4, points[i][1]);
	}
	for (i = 1; i < LM_EDGES; i++)
	{
		put_short (m.b, LM_EDGE_OFS + i * (int)sizeof(dedge_t), (unsigned int)(i - 1));
		put_short (m.b, LM_EDGE_OFS + i * (int)sizeof(dedge_t) + 2, (unsigned int)(i % LM_VERTS));
		put_int (m.b, LM_SURFEDGE_OFS + (i - 1) * (int)sizeof(int), (unsigned int)i);
	}
	put_float (m.b, LM_TEXINFO_OFS, 1.0f);							// vecs[0] = (1 0 0 0)
	put_float (m.b, LM_TEXINFO_OFS + 4 * (int)sizeof(float) + 4, 1.0f);	// vecs[1] = (0 1 0 0)
	put_int (m.b, LM_TEXINFO_OFS + (int)offsetof(texinfo_t, flags), (unsigned int)flags);
	lm_face (&m, 0, LM_SURFEDGES, 0, 0);
	set_lump (m.b, LUMP_VERTEXES, LM_VERT_OFS, LM_VERTS * (int)sizeof(dvertex_t));
	set_lump (m.b, LUMP_EDGES, LM_EDGE_OFS, LM_EDGES * (int)sizeof(dedge_t));
	set_lump (m.b, LUMP_SURFEDGES, LM_SURFEDGE_OFS, LM_SURFEDGES * (int)sizeof(int));
	set_lump (m.b, LUMP_TEXINFO, LM_TEXINFO_OFS, (int)sizeof(texinfo_t));
	set_lump (m.b, LUMP_FACES, LM_FACE_OFS, (int)sizeof(dface_t));
	return m;
}

// whether the image's lightmaps are ones the original game takes
static qboolean lm_fit (const lmimage_t *m)
{
	bspinfo_t	info = facts (m->b, m->length, BSP_IBSP);

	TEST_CHECK (BSP_FitsOriginal (&info));
	return BSP_LightmapsFitOriginal (&info, m->b);
}

// the image of a rectangle of s by t luxels is (not) one the original game takes
static void lm_expect (int s, int t, int flags, qboolean fits)
{
	lmimage_t	m = lm_image (s, t, flags);

	TEST_CHECK_ (lm_fit (&m) == fits, "%d by %d luxels, flags %d", s, t, flags);
	free (m.b);
}

static void test_lightmaps_fit (void)
{
	Fake_Reset ();
	lm_expect (1, 1, 0, true);
	lm_expect (127, 6, 0, true);
	lm_expect (6, 128, 0, true);
	lm_expect (51, 17, 0, true);		// 867 luxels
	lm_expect (17, 51, 0, true);
	lm_expect (127, 1, 0, true);
	lm_expect (1, 128, 0, true);
}

static void test_lightmaps_too_large (void)
{
	Fake_Reset ();
	lm_expect (128, 1, 0, false);
	lm_expect (1, 129, 0, false);
	lm_expect (31, 28, 0, false);		// 868 luxels
	lm_expect (52, 17, 0, false);
	lm_expect (300, 300, 0, false);
}

static void test_lightmaps_sky_warp (void)
{
	int		flags;

	Fake_Reset ();
	for (flags = SURF_SKY; flags <= (SURF_SKY | SURF_WARP); flags += SURF_SKY)
	{
		lmimage_t	m;

		lm_expect (300, 300, flags, true);
		m = lm_image (3, 3, flags);
		lm_face (&m, 0, 0, 0, 0);		// no edges at all
		TEST_CHECK_ (lm_fit (&m), "flags %d, no edges", flags);
		lm_face (&m, -1, 20000, 0, 0);	// a range of surface edges that is not there
		TEST_CHECK_ (lm_fit (&m), "flags %d, no surface edges", flags);
		free (m.b);
	}
	lm_expect (300, 300, SURF_WARP | 0x1000, true);		// with other flags
}

static void test_lightmaps_no_offset (void)
{
	lmimage_t	m;

	Fake_Reset ();
	m = lm_image (31, 28, 0);
	lm_face (&m, 0, LM_SURFEDGES, 0, -1);
	TEST_CHECK (!lm_fit (&m));
	free (m.b);
	m = lm_image (31, 27, 0);
	lm_face (&m, 0, LM_SURFEDGES, 0, -1);
	TEST_CHECK (lm_fit (&m));
	free (m.b);
}

static void test_lightmaps_no_extents (void)
{
	lmimage_t	m;
	float		out_of_range[2] = { 1.0e9f, -1.0e9f };
	int			i;

	Fake_Reset ();
	m = lm_image (3, 3, 0);
	lm_face (&m, 0, 0, 0, 0);
	TEST_CHECK (!lm_fit (&m));
	free (m.b);
	m = lm_image (3, 3, 0);
	put_int (m.b, LM_VERT_OFS + 2 * (int)sizeof(dvertex_t), 0x7fc00000u);		// a NaN among the others
	TEST_CHECK (!lm_fit (&m));
	free (m.b);
	for (i = 0; i < 2; i++)
	{
		m = lm_image (3, 3, 0);
		put_float (m.b, LM_VERT_OFS + (int)sizeof(dvertex_t) + 4, out_of_range[i]);
		TEST_CHECK_ (!lm_fit (&m), "a coordinate of %g", out_of_range[i]);
		free (m.b);
	}
}

// one index of the face's way to a vertex set to a value outside its lump
static void test_lightmaps_indexes (void)
{
	lmimage_t	m;

	Fake_Reset ();
	m = lm_image (3, 3, 0);
	TEST_CHECK (lm_fit (&m));
	lm_face (&m, 0, LM_SURFEDGES, 1, 0);		// the texinfo past the last
	TEST_CHECK (!lm_fit (&m));
	lm_face (&m, 0, LM_SURFEDGES, -1, 0);
	TEST_CHECK (!lm_fit (&m));
	lm_face (&m, 1, LM_SURFEDGES, 0, 0);		// the last surface edge one past
	TEST_CHECK (!lm_fit (&m));
	lm_face (&m, 0, LM_SURFEDGES + 1, 0, 0);
	TEST_CHECK (!lm_fit (&m));
	lm_face (&m, LM_SURFEDGES, 1, 0, 0);
	TEST_CHECK (!lm_fit (&m));
	lm_face (&m, -1, LM_SURFEDGES, 0, 0);
	TEST_CHECK (!lm_fit (&m));
	lm_face (&m, 0, -1, 0, 0);
	TEST_CHECK (!lm_fit (&m));
	lm_face (&m, INT_MAX, 2, 0, 0);
	TEST_CHECK (!lm_fit (&m));
	free (m.b);

	m = lm_image (3, 3, 0);
	put_int (m.b, LM_SURFEDGE_OFS, LM_EDGES);		// edge number past the last
	TEST_CHECK (!lm_fit (&m));
	put_int (m.b, LM_SURFEDGE_OFS, (unsigned int)-LM_EDGES);
	TEST_CHECK (!lm_fit (&m));
	put_int (m.b, LM_SURFEDGE_OFS, 0x80000000u);		// INT_MIN has no negative
	TEST_CHECK (!lm_fit (&m));
	put_int (m.b, LM_SURFEDGE_OFS, 0x7fffffffu);
	TEST_CHECK (!lm_fit (&m));
	free (m.b);

	m = lm_image (3, 3, 0);
	put_short (m.b, LM_EDGE_OFS + (int)sizeof(dedge_t), LM_VERTS);		// a vertex past the last
	TEST_CHECK (!lm_fit (&m));
	put_short (m.b, LM_EDGE_OFS + (int)sizeof(dedge_t), 65535);
	TEST_CHECK (!lm_fit (&m));
	free (m.b);
}

static void test_lightmaps_faces (void)
{
	bspinfo_t	info;
	byte		*b;
	int			length = HEADER_SIZE + 2 * (int)sizeof(dface_t) + (int)sizeof(texinfo_t);
	int			texinfo = HEADER_SIZE, faces = HEADER_SIZE + (int)sizeof(texinfo_t);

	Fake_Reset ();
	b = header (length);
	set_lump (b, LUMP_TEXINFO, texinfo, (int)sizeof(texinfo_t));
	set_lump (b, LUMP_FACES, faces, 0);
	info = facts (b, length, BSP_IBSP);
	TEST_CHECK (BSP_LightmapsFitOriginal (&info, b));		// no faces
	// two faces on the texinfo, which has neither sky nor warp, with no edges and so no extents
	set_lump (b, LUMP_FACES, faces, 2 * (int)sizeof(dface_t));
	info = facts (b, length, BSP_IBSP);
	TEST_CHECK (!BSP_LightmapsFitOriginal (&info, b));
	// a texinfo that is sky: both fit
	put_int (b, texinfo + (int)offsetof(texinfo_t, flags), SURF_SKY);
	TEST_CHECK (BSP_LightmapsFitOriginal (&info, b));
	// the second one on a texinfo that is not there
	put_short (b, faces + (int)sizeof(dface_t) + 10, 1);
	TEST_CHECK (!BSP_LightmapsFitOriginal (&info, b));
	free (b);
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
	{ "sizes_unknown", test_sizes_unknown },
	{ "node_ibsp", test_node_ibsp },
	{ "node_qbsp", test_node_qbsp },
	{ "leaf_ibsp", test_leaf_ibsp },
	{ "leaf_qbsp", test_leaf_qbsp },
	{ "face_ibsp", test_face_ibsp },
	{ "face_qbsp", test_face_qbsp },
	{ "edges", test_edges },
	{ "brushsides", test_brushsides },
	{ "leaf_lists", test_leaf_lists },
	{ "last_record", test_last_record },
	{ "unknown_reads_ibsp", test_unknown_reads_ibsp },
	{ "layout_idents", test_layout_idents },
	{ "layout_short", test_layout_short },
	{ "bspx_none", test_bspx_none },
	{ "bspx_one", test_bspx_one },
	{ "bspx_several", test_bspx_several },
	{ "bspx_entry_outside", test_bspx_entry_outside },
	{ "bspx_count_past", test_bspx_count_past },
	{ "bspx_cut_short", test_bspx_cut_short },
	{ "bspx_start", test_bspx_start },
	{ "bspx_find_none", test_bspx_find_none },
	{ "bspx_find_first_of_several", test_bspx_find_first_of_several },
	{ "bspx_find_names", test_bspx_find_names },
	{ "bspx_find_same_name", test_bspx_find_same_name },
	{ "bspx_find_damaged", test_bspx_find_damaged },
	{ "bspx_find_outside", test_bspx_find_outside },
	{ "fits_limits", test_fits_limits },
	{ "fits_layouts", test_fits_layouts },
	{ "fits_lumps_in_file", test_fits_lumps_in_file },
	{ "fits_part_record", test_fits_part_record },
	{ "lightmaps_fit", test_lightmaps_fit },
	{ "lightmaps_too_large", test_lightmaps_too_large },
	{ "lightmaps_sky_warp", test_lightmaps_sky_warp },
	{ "lightmaps_no_offset", test_lightmaps_no_offset },
	{ "lightmaps_no_extents", test_lightmaps_no_extents },
	{ "lightmaps_indexes", test_lightmaps_indexes },
	{ "lightmaps_faces", test_lightmaps_faces },
	{ NULL, NULL }
};
