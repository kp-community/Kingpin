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
// unit tests of the collision map's decode (qcommon/cmbsp.c): map files built here byte by byte, damaged ones included,
// decoded into arrays that hold exactly the most the decode may write, each filled with a pattern, so a write past a count
// shows and AddressSanitizer sees one past the array; every file is a buffer of exactly its bytes. The expected values are
// written here by hand. "Untouched" is a count the caller set to 777 and the decode did not set.
//
// A decode returns the first fault in the order the lumps are read: texinfo, planes, brush sides, brushes, leaf brushes,
// area portals, areas, visibility, leafs, nodes, models, entities; a fault is a code and the message the engine prints.
//
// Partitions (what, class, representatives, case):
//
//   header      shorter than the header         0, 1, 4, 8, 159 bytes: SHORT, nothing read, untouched       header_short
//               the header alone                every lump empty: TEXINFO_NONE, untouched                  header_only
//               a version other than 38         37, 39, 0, -1, INT_MAX, INT_MIN: VERSION with the value     version
//               an ident of any kind            IBSP, QBSP, IBSQ, zeros, 0xff: decoded alike                ident_ignored
//               the file or a lump off 4 bytes  the file at +1 and +3, each lump at +1, +3, +2: same records unaligned
//               a lump at the end of the file   each lump the decode reads as the file's last bytes: same    lump_at_end
//                                               records
//   lump        outside the file                offset -1, INT_MIN, one byte past, INT_MAX; length -1,      lump_outside
//                                               INT_MIN, INT_MAX; each of the 12 lumps: LUMP at that lump,
//                                               the lumps before it decoded, those after it untouched
//               not a whole number of records   one more byte, one fewer, less than a record                lump_not_whole
//               empty                           at 0, 1, 159, 160 and the end: read; past the end: LUMP     lump_empty
//               not read                        vertexes, faces, lighting, leaf faces, edges, surface edges,
//                                               pop: outside and not whole: read                            lump_unread
//               on the same bytes               pop on the planes; the planes on the header                 lump_overlap
//   order       two lumps at fault              planes outside and a bad node plane; too many areas and a   order_lumps
//                                               bad portal number; entities outside and no models; too many
//                                               surfaces and every later lump wrong: the lump read first
//               one lump at fault               too many nodes and a bad plane; leaf brushes 1 and 2 bad;   order_within
//                                               a bad leaf and leaf 0 not solid; clusters over the
//                                               visibility and leaf 0 not solid; an area out of range and a
//                                               portal with a bad area; a bad child and not a tree: the
//                                               check that comes first, the record with the lower number
//   counts      each lump at 0, 1, the most, one more; the "no" and the "many" refusals, the count set only
//               when the refusal comes after it; the smallest map with the lump replaced                   counts
//               visibility                      0, 1, 2, 3, 4, MAX, MAX + 1 bytes                           counts_visibility
//               leafs                           0, 1 (no empty leaf), MAX, MAX + 1                          counts_leafs
//               nodes                           0, 1, MAX (a wide tree), MAX + 1                            counts_nodes
//               entities                        0, 1, MAX, MAX + 1 bytes; a NUL inside, none at the end     counts_entities, entities_nul
//   fields      each field of each record is read at its offset: brush side plane and texinfo, brush sides,
//               leaf brush, area portal number and area, area portals, visibility count and offsets, leaf
//               cluster, area and brushes, leaf 0, node plane and children, model head node: the value that
//               passes and one either side of it, the extremes of the type                                 fields
//               the number in a refusal         a record other than the first; for the models, model 1      fields, model_number
//               no areas, and area portals      a portal to area 0: AREAPORTAL_AREA                         no_areas
//   bytes       16-bit fields, signed and not    0xffff as plane 65535 and as -1; 0x8001; 0x0102              reads_16bit
//               leaf brush range sum             0xffff and 1 is 65536, not 0                                leaf_brushes_unsigned
//               32-bit fields                    0x01020304, 0x80000000, 0xffffffff, 0x7fffffff              reads_32bit
//               floats                           -0, infinity, quiet and signalling NaN, a denormal          float_bits
//               plane sign bits                  the eight patterns, -0, NaN                                 plane_signbits
//               plane type                       0 to 5, 0x105, 0xffffffff, 0x80000100: the low byte        plane_type
//               texture names                    32 characters, 3, 31: 15 and 31 kept, last bytes untouched texture_names
//               model bounds                     one larger each way, the origin as read                     model_bounds
//               visibility                       the lump's bytes, count and offsets native up to the one refused  visibility_buffer
//   leafs       clusters                         none: 0; the most, with no visibility: 0x8000               leaf_clusters
//               empty leaf                       the first from leaf 1; two; none (emptyleaf -1); leaf 0 not solid  empty_leaf
//   tree        chains                           2, 64, 2049 nodes; 2050 refused; two parents (the child's number);
//                                                a cycle; a node its own child; two trees                     tree
//   state       the scratch is dirty             the same verdicts decode after decode                       scratch_reuse
//               a refused decode                 the next decode into the same arrays is whole               refused_then_good
//               the two maps                     every record of the two-room map and the smallest map       good_map, smallest_map

#include <limits.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/bsplump.h"
#include "../../qcommon/cmbsp.h"

#define HEADER_SIZE		((int)sizeof(dheader_t))
#define SENT			777				// a count the decode has not set
#define FILL			0xA5			// the byte every output array starts with
#define REC(lump)		BSP_RecordSize (BSP_IBSP, lump)

// ---- the file: a header and the bytes of each lump ----

typedef struct
{
	byte	*b;
	int		len;
} blob_t;

typedef struct
{
	blob_t	lump[HEADER_LUMPS];
	int		ofs[HEADER_LUMPS], flen[HEADER_LUMPS];		// what the header says, where set_header says it
	byte	ofs_set[HEADER_LUMPS], len_set[HEADER_LUMPS];
	int		version;
	int		pad;			// bytes before each lump's data: moves it off a 4-byte boundary
	byte	last[HEADER_LUMPS];		// the lumps placed after the others, so that their bytes end the file
	int		start;			// bytes before the file in its buffer: moves the file off one
} spec_t;

static void put32 (byte *b, int at, unsigned int v)
{
	b[at] = (byte)v;
	b[at + 1] = (byte)(v >> 8);
	b[at + 2] = (byte)(v >> 16);
	b[at + 3] = (byte)(v >> 24);
}

static void put16 (byte *b, int at, unsigned int v)
{
	b[at] = (byte)v;
	b[at + 1] = (byte)(v >> 8);
}

static void putf (byte *b, int at, float f)
{
	unsigned int	bits;

	memcpy (&bits, &f, sizeof(bits));
	put32 (b, at, bits);
}

static void blob_set (spec_t *s, int lump, const void *bytes, int len)
{
	free (s->lump[lump].b);
	s->lump[lump].b = malloc (len ? len : 1);
	TEST_ASSERT (s->lump[lump].b != NULL);
	if (len)
		memcpy (s->lump[lump].b, bytes, len);
	s->lump[lump].len = len;
}

// the lump as count zeroed records
static void records (spec_t *s, int lump, int count)
{
	byte	*zero = calloc (1, (size_t)count * REC (lump) + 1);

	TEST_ASSERT (zero != NULL);
	blob_set (s, lump, zero, count * REC (lump));
	free (zero);
}

// a field of a record of a lump, in the bytes it will be read from
static byte *field (spec_t *s, int lump, int rec, int off)
{
	TEST_ASSERT ((rec + 1) * REC (lump) <= s->lump[lump].len || REC (lump) == 1);
	return s->lump[lump].b + rec * REC (lump) + off;
}

static void set32 (spec_t *s, int lump, int rec, int off, unsigned int v)
{
	put32 (field (s, lump, rec, off), 0, v);
}

static void set16 (spec_t *s, int lump, int rec, int off, unsigned int v)
{
	put16 (field (s, lump, rec, off), 0, v);
}

static void setf (spec_t *s, int lump, int rec, int off, float f)
{
	putf (field (s, lump, rec, off), 0, f);
}

static void spec_free (spec_t *s)
{
	int		i;

	for (i = 0; i < HEADER_LUMPS; i++)
		free (s->lump[i].b);
	memset (s, 0, sizeof(*s));
}

// the lump the header gives these values for, whatever the bytes are
static void header_says (spec_t *s, int lump, int ofs, int len)
{
	s->ofs[lump] = ofs;
	s->flen[lump] = len;
	s->ofs_set[lump] = s->len_set[lump] = 1;
}

// the file: header, then each lump at the next offset (and pad bytes more), the lumps marked last after the others.
// *base is the buffer to free, the result is where the file starts in it, and the buffer ends where the file does.
static byte *build (const spec_t *s, int *length, byte **base)
{
	int		i, pass, at = HEADER_SIZE, total = HEADER_SIZE;
	int		where[HEADER_LUMPS];
	byte	*buf, *file;

	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < HEADER_LUMPS; i++)
		{
			if (s->last[i] != pass)
				continue;
			total += s->pad + s->lump[i].len;
			where[i] = at + s->pad;
			at += s->pad + s->lump[i].len;
		}
	buf = calloc (1, (size_t)s->start + total);
	TEST_ASSERT (buf != NULL);
	file = buf + s->start;
	put32 (file, 0, 0x50534249u);		// "IBSP"
	put32 (file, 4, (unsigned int)s->version);
	for (i = 0; i < HEADER_LUMPS; i++)
	{
		memcpy (file + where[i], s->lump[i].b, s->lump[i].len);
		put32 (file, 8 + 8 * i, (unsigned int)(s->ofs_set[i] ? s->ofs[i] : where[i]));
		put32 (file, 12 + 8 * i, (unsigned int)(s->len_set[i] ? s->flen[i] : s->lump[i].len));
	}
	*length = total;
	*base = buf;
	return file;
}

// ---- the arrays the decode writes: each exactly its maximum, filled with a pattern ----

typedef struct
{
	cmbmap_t		m;
	cmberror_t		err;
	cmbcode_t		code;
	mapsurface_t	nullsurface;
} dec_t;

static void *array (size_t bytes)
{
	void	*p = malloc (bytes);

	TEST_ASSERT (p != NULL);
	memset (p, FILL, bytes);
	return p;
}

static void dec_init (dec_t *d)
{
	memset (d, 0, sizeof(*d));
	d->m.surfaces = array (MAX_MAP_TEXINFO * sizeof(mapsurface_t));
	d->m.planes = array (MAX_MAP_PLANES * sizeof(cplane_t));
	d->m.brushsides = array (MAX_MAP_BRUSHSIDES * sizeof(cbrushside_t));
	d->m.brushes = array (MAX_MAP_BRUSHES * sizeof(cbrush_t));
	d->m.leafbrushes = array (MAX_MAP_LEAFBRUSHES * sizeof(unsigned short));
	d->m.areaportals = array (MAX_MAP_AREAPORTALS * sizeof(dareaportal_t));
	d->m.areas = array (MAX_MAP_AREAS * sizeof(carea_t));
	d->m.visibility = array (MAX_MAP_VISIBILITY);
	d->m.leafs = array (MAX_MAP_LEAFS * sizeof(cleaf_t));
	d->m.nodes = array (MAX_MAP_NODES * sizeof(cnode_t));
	d->m.models = array (MAX_MAP_MODELS * sizeof(cmodel_t));
	d->m.entitystring = array (MAX_MAP_ENTSTRING + 1);
	d->m.nodeparents = array (MAX_MAP_NODES * sizeof(int));
	d->m.nullsurface = &d->nullsurface;
	d->m.numtexinfo = d->m.numplanes = d->m.numbrushsides = d->m.numbrushes = d->m.numleafbrushes = SENT;
	d->m.numareaportals = d->m.numareas = d->m.numvisibility = d->m.numleafs = d->m.numclusters = SENT;
	d->m.numnodes = d->m.numcmodels = d->m.numentitychars = d->m.emptyleaf = d->m.solidleaf = SENT;
}

static void dec_free (dec_t *d)
{
	free (d->m.surfaces);
	free (d->m.planes);
	free (d->m.brushsides);
	free (d->m.brushes);
	free (d->m.leafbrushes);
	free (d->m.areaportals);
	free (d->m.areas);
	free (d->m.visibility);
	free (d->m.leafs);
	free (d->m.nodes);
	free (d->m.models);
	free (d->m.entitystring);
	free (d->m.nodeparents);
}

// the decode of a file; the error starts as nonsense, so a code or text left unset shows
static void decode (dec_t *d, const byte *file, int length)
{
	memset (&d->err, 0x55, sizeof(d->err));
	d->code = CMB_Decode (file, length, &d->m, &d->err);
}

// build and decode
static void decode_spec (dec_t *d, const spec_t *s)
{
	byte	*base, *file;
	int		length;

	file = build (s, &length, &base);
	decode (d, file, length);
	free (base);
}

// the code, and the text it says (CMB_OK: the code alone)
static void expect (const dec_t *d, cmbcode_t code, const char *text)
{
	TEST_CHECK (d->code == code);
	TEST_MSG ("code %d, wanted %d: \"%s\"", (int)d->code, (int)code, d->code ? d->err.text : "");
	if (code == CMB_OK)
		return;
	TEST_CHECK (d->err.code == code);
	TEST_CHECK (strcmp (d->err.text, text) == 0);
	TEST_MSG ("text \"%s\", wanted \"%s\"", d->err.text, text);
}

// an array of the decode, with the number of its records the decode wrote
typedef struct
{
	const void	*p;
	size_t		size;
	int			count, max;
} view_t;

#define VIEWS	12

// the count of records written: 0 when the decode did not set the count (or refused it)
static int written (int n, int max)
{
	return n == SENT || n > max ? 0 : n;
}

// the visibility lump's count word is written even for a lump of no bytes
static int visibility_written (int n)
{
	return n == SENT || n > MAX_MAP_VISIBILITY ? 0 : n < 4 ? 4 : n;
}

// the entity string and the NUL the decode puts after it
static int entities_written (int n)
{
	return n == SENT || n > MAX_MAP_ENTSTRING ? 0 : n + 1;
}

static void views (const cmbmap_t *m, view_t v[VIEWS])
{
	const view_t	t[VIEWS] =
	{
		{ m->surfaces, sizeof(mapsurface_t), written (m->numtexinfo, MAX_MAP_TEXINFO), MAX_MAP_TEXINFO },
		{ m->planes, sizeof(cplane_t), written (m->numplanes, MAX_MAP_PLANES), MAX_MAP_PLANES },
		{ m->brushsides, sizeof(cbrushside_t), written (m->numbrushsides, MAX_MAP_BRUSHSIDES), MAX_MAP_BRUSHSIDES },
		{ m->brushes, sizeof(cbrush_t), written (m->numbrushes, MAX_MAP_BRUSHES), MAX_MAP_BRUSHES },
		{ m->leafbrushes, sizeof(unsigned short), written (m->numleafbrushes, MAX_MAP_LEAFBRUSHES), MAX_MAP_LEAFBRUSHES },
		{ m->areaportals, sizeof(dareaportal_t), written (m->numareaportals, MAX_MAP_AREAPORTALS), MAX_MAP_AREAPORTALS },
		{ m->areas, sizeof(carea_t), written (m->numareas, MAX_MAP_AREAS), MAX_MAP_AREAS },
		{ m->visibility, 1, visibility_written (m->numvisibility), MAX_MAP_VISIBILITY },
		{ m->leafs, sizeof(cleaf_t), written (m->numleafs, MAX_MAP_LEAFS), MAX_MAP_LEAFS },
		{ m->nodes, sizeof(cnode_t), written (m->numnodes, MAX_MAP_NODES), MAX_MAP_NODES },
		{ m->models, sizeof(cmodel_t), written (m->numcmodels, MAX_MAP_MODELS), MAX_MAP_MODELS },
		{ m->entitystring, 1, entities_written (m->numentitychars), MAX_MAP_ENTSTRING + 1 }
	};

	memcpy (v, t, sizeof(t));
}

// the bytes of an array past its first count records are as they were
static int rest_untouched (const view_t *v)
{
	const byte	*p = (const byte *)v->p + (size_t)v->count * v->size;
	size_t		i, n = (size_t)(v->max - v->count) * v->size;

	for (i = 0; i < n; i++)
		if (p[i] != FILL)
			return 0;
	return 1;
}

// every array past its counts is as it was, and a count that is not set is SENT
static void expect_rest_untouched (const dec_t *d)
{
	view_t	v[VIEWS];
	int		i;

	views (&d->m, v);
	for (i = 0; i < VIEWS; i++)
	{
		TEST_CHECK (rest_untouched (&v[i]));
		TEST_MSG ("array %d", i);
	}
}

// ---- the maps ----

// the lumps in the order the decode reads them
static const int load_order[12] = { LUMP_TEXINFO, LUMP_PLANES, LUMP_BRUSHSIDES, LUMP_BRUSHES, LUMP_LEAFBRUSHES,
	LUMP_AREAPORTALS, LUMP_AREAS, LUMP_VISIBILITY, LUMP_LEAFS, LUMP_NODES, LUMP_MODELS, LUMP_ENTITIES };

static int stage_of (int lump)
{
	int		i;

	for (i = 0; i < 12; i++)
		if (load_order[i] == lump)
			return i;
	TEST_ASSERT (0);
	return -1;
}

static const char entities_text[] = "{\n\"classname\" \"worldspawn\"\n}\n";

// the surfaces and the planes of the two-room map
static void good_surfaces_planes (spec_t *s)
{
	static const struct { float n[3], dist; unsigned int type; } plane[4] =
	{
		{ { 1, 0, 0 }, 8, 0 }, { { 0, -1, 0 }, 16, 1 }, { { 0, 0, 1 }, -4, 2 }, { { -1, 1, -1 }, 2.5f, 3 }
	};
	int		i, j;

	records (s, LUMP_TEXINFO, 2);
	memcpy (field (s, LUMP_TEXINFO, 0, offsetof (texinfo_t, texture)), "alpha", 5);
	memcpy (field (s, LUMP_TEXINFO, 1, offsetof (texinfo_t, texture)), "beta", 4);
	set32 (s, LUMP_TEXINFO, 0, offsetof (texinfo_t, flags), 0x11);
	set32 (s, LUMP_TEXINFO, 0, offsetof (texinfo_t, value), 0x22);
	set32 (s, LUMP_TEXINFO, 1, offsetof (texinfo_t, flags), 0x33);
	set32 (s, LUMP_TEXINFO, 1, offsetof (texinfo_t, value), 0x44);
	records (s, LUMP_PLANES, 4);
	for (i = 0; i < 4; i++)
	{
		for (j = 0; j < 3; j++)
			setf (s, LUMP_PLANES, i, offsetof (dplane_t, normal) + 4 * j, plane[i].n[j]);
		setf (s, LUMP_PLANES, i, offsetof (dplane_t, dist), plane[i].dist);
		set32 (s, LUMP_PLANES, i, offsetof (dplane_t, type), plane[i].type);
	}
}

// the brush sides, brushes and leaf brushes
static void good_brushes (spec_t *s)
{
	int		i;

	records (s, LUMP_BRUSHSIDES, 3);
	for (i = 0; i < 3; i++)
	{
		set16 (s, LUMP_BRUSHSIDES, i, offsetof (dbrushside_t, planenum), (unsigned int)i);
		set16 (s, LUMP_BRUSHSIDES, i, offsetof (dbrushside_t, texinfo), i == 2 ? 0xffff : (unsigned int)i);
	}
	records (s, LUMP_BRUSHES, 2);
	set32 (s, LUMP_BRUSHES, 0, offsetof (dbrush_t, firstside), 0);
	set32 (s, LUMP_BRUSHES, 0, offsetof (dbrush_t, numsides), 2);
	set32 (s, LUMP_BRUSHES, 0, offsetof (dbrush_t, contents), 0x1001);
	set32 (s, LUMP_BRUSHES, 1, offsetof (dbrush_t, firstside), 2);
	set32 (s, LUMP_BRUSHES, 1, offsetof (dbrush_t, numsides), 1);
	set32 (s, LUMP_BRUSHES, 1, offsetof (dbrush_t, contents), 0x2002);
	records (s, LUMP_LEAFBRUSHES, 3);
	set16 (s, LUMP_LEAFBRUSHES, 0, 0, 0);
	set16 (s, LUMP_LEAFBRUSHES, 1, 0, 1);
	set16 (s, LUMP_LEAFBRUSHES, 2, 0, 1);
}

// the area portals, areas and visibility
static void good_areas (spec_t *s)
{
	static const byte	vis[24] = { 2, 0, 0, 0, 20, 0, 0, 0, 21, 0, 0, 0, 22, 0, 0, 0, 23, 0, 0, 0, 0xaa, 0xbb, 0xcc, 0xdd };

	records (s, LUMP_AREAPORTALS, 2);
	set32 (s, LUMP_AREAPORTALS, 0, offsetof (dareaportal_t, portalnum), 1);
	set32 (s, LUMP_AREAPORTALS, 0, offsetof (dareaportal_t, otherarea), 1);
	set32 (s, LUMP_AREAPORTALS, 1, offsetof (dareaportal_t, portalnum), 2);
	set32 (s, LUMP_AREAPORTALS, 1, offsetof (dareaportal_t, otherarea), 0);
	records (s, LUMP_AREAS, 2);
	set32 (s, LUMP_AREAS, 0, offsetof (darea_t, numareaportals), 1);
	set32 (s, LUMP_AREAS, 0, offsetof (darea_t, firstareaportal), 0);
	set32 (s, LUMP_AREAS, 1, offsetof (darea_t, numareaportals), 1);
	set32 (s, LUMP_AREAS, 1, offsetof (darea_t, firstareaportal), 1);
	blob_set (s, LUMP_VISIBILITY, vis, sizeof(vis));
}

// the leafs, nodes, model and entities, and bytes in the lumps the decode does not read
static void good_tree (spec_t *s)
{
	int		j;

	records (s, LUMP_LEAFS, 3);
	set32 (s, LUMP_LEAFS, 0, offsetof (dleaf_t, contents), CONTENTS_SOLID);
	set16 (s, LUMP_LEAFS, 0, offsetof (dleaf_t, cluster), 0xffff);
	set16 (s, LUMP_LEAFS, 1, offsetof (dleaf_t, area), 1);
	set16 (s, LUMP_LEAFS, 1, offsetof (dleaf_t, numleafbrushes), 2);
	set32 (s, LUMP_LEAFS, 2, offsetof (dleaf_t, contents), 0x40);
	set16 (s, LUMP_LEAFS, 2, offsetof (dleaf_t, cluster), 1);
	set16 (s, LUMP_LEAFS, 2, offsetof (dleaf_t, area), 1);
	set16 (s, LUMP_LEAFS, 2, offsetof (dleaf_t, firstleafbrush), 2);
	set16 (s, LUMP_LEAFS, 2, offsetof (dleaf_t, numleafbrushes), 1);
	records (s, LUMP_NODES, 2);
	set32 (s, LUMP_NODES, 0, offsetof (dnode_t, planenum), 0);
	set32 (s, LUMP_NODES, 0, offsetof (dnode_t, children), 1);
	set32 (s, LUMP_NODES, 0, offsetof (dnode_t, children) + 4, 0xffffffffu);
	set32 (s, LUMP_NODES, 1, offsetof (dnode_t, planenum), 1);
	set32 (s, LUMP_NODES, 1, offsetof (dnode_t, children), 0xfffffffeu);
	set32 (s, LUMP_NODES, 1, offsetof (dnode_t, children) + 4, 0xfffffffdu);
	records (s, LUMP_MODELS, 1);
	for (j = 0; j < 3; j++)
	{
		setf (s, LUMP_MODELS, 0, offsetof (dmodel_t, mins) + 4 * j, -1.0f - j);
		setf (s, LUMP_MODELS, 0, offsetof (dmodel_t, maxs) + 4 * j, 4.0f + j);
		setf (s, LUMP_MODELS, 0, offsetof (dmodel_t, origin) + 4 * j, 7.0f + j);
	}
	blob_set (s, LUMP_ENTITIES, entities_text, (int)sizeof(entities_text) - 1);
	records (s, LUMP_VERTEXES, 1);
	records (s, LUMP_LIGHTING, 4);
	records (s, LUMP_LEAFFACES, 1);
	records (s, LUMP_SURFEDGES, 1);
	records (s, LUMP_POP, 8);
}

// a map with two rooms: 2 surfaces, 4 planes, 3 brush sides, 2 brushes, 3 leaf brushes, 2 area portals, 2 areas, 24 bytes of
// visibility for 2 clusters, 3 leafs, 2 nodes, 1 model; every field of every record has a value of its own
static void good (spec_t *s)
{
	int		i;

	memset (s, 0, sizeof(*s));
	s->version = 38;
	for (i = 0; i < HEADER_LUMPS; i++)
		blob_set (s, i, "", 0);
	good_surfaces_planes (s);
	good_brushes (s);
	good_areas (s);
	good_tree (s);
}

// the smallest map that decodes: one surface, one plane, one brush, one leaf brush, one area, two leafs (solid, empty), one node
// of two leafs, one model, no visibility, no entities. The case of a count is a map of this with the lump changed.
static void smallest (spec_t *s)
{
	int		i;

	memset (s, 0, sizeof(*s));
	s->version = 38;
	for (i = 0; i < HEADER_LUMPS; i++)
		blob_set (s, i, "", 0);
	records (s, LUMP_TEXINFO, 1);
	records (s, LUMP_PLANES, 1);
	records (s, LUMP_BRUSHES, 1);
	records (s, LUMP_LEAFBRUSHES, 1);
	records (s, LUMP_AREAS, 1);
	records (s, LUMP_LEAFS, 2);
	set32 (s, LUMP_LEAFS, 0, offsetof (dleaf_t, contents), CONTENTS_SOLID);
	set16 (s, LUMP_LEAFS, 0, offsetof (dleaf_t, cluster), 0xffff);
	set16 (s, LUMP_LEAFS, 1, offsetof (dleaf_t, cluster), 0xffff);
	records (s, LUMP_NODES, 1);
	set32 (s, LUMP_NODES, 0, offsetof (dnode_t, children), 0xffffffffu);
	set32 (s, LUMP_NODES, 0, offsetof (dnode_t, children) + 4, 0xfffffffeu);
	records (s, LUMP_MODELS, 1);
}

// the counts the good map decodes to, each as the stage of the lump that sets it
typedef struct
{
	const int	*value;
	int			good;
	int			stage;
} count_t;

static int good_count_list (const cmbmap_t *m, count_t out[15])
{
	const count_t	c[15] =
	{
		{ &m->numtexinfo, 2, 0 }, { &m->numplanes, 4, 1 }, { &m->numbrushsides, 3, 2 }, { &m->numbrushes, 2, 3 },
		{ &m->numleafbrushes, 3, 4 }, { &m->numareaportals, 2, 5 }, { &m->numareas, 2, 6 }, { &m->numvisibility, 24, 7 },
		{ &m->numleafs, 3, 8 }, { &m->numclusters, 2, 8 }, { &m->emptyleaf, 1, 8 }, { &m->solidleaf, 0, 8 },
		{ &m->numnodes, 2, 9 }, { &m->numcmodels, 1, 10 }, { &m->numentitychars, (int)sizeof(entities_text) - 1, 11 }
	};

	memcpy (out, c, sizeof(c));
	return 15;
}

// after a refusal in the lump of a stage: the counts of the lumps before it are the good map's, the counts of the lumps after
// it are untouched; own says what the refused lump's counts are: 1 the good map's, 0 untouched, 2 not looked at
static void expect_stage (const dec_t *d, int stage, int own)
{
	count_t		c[15];
	int			i, n = good_count_list (&d->m, c);

	for (i = 0; i < n; i++)
	{
		if (c[i].stage == stage && own == 2)
			continue;
		if (c[i].stage < stage || (c[i].stage == stage && own == 1))
		{
			TEST_CHECK (*c[i].value == c[i].good);
			TEST_MSG ("count %d is %d, wanted %d", i, *c[i].value, c[i].good);
		}
		else
		{
			TEST_CHECK (*c[i].value == SENT);
			TEST_MSG ("count %d is %d, wanted untouched", i, *c[i].value);
		}
	}
	expect_rest_untouched (d);
}

static int float_bits (float f)
{
	int		bits;

	memcpy (&bits, &f, sizeof(bits));
	return bits;
}


// ---- the good map ----

static const char *const NOFAULT = "";

static void check_surfaces (const cmbmap_t *m)
{
	const mapsurface_t	*t = m->surfaces;

	// the names cut at 15 and 31, the flags and values
	TEST_CHECK (strcmp (t[0].c.name, "alpha") == 0 && strcmp (t[0].rname, "alpha") == 0);
	TEST_CHECK (strcmp (t[1].c.name, "beta") == 0 && strcmp (t[1].rname, "beta") == 0);
	TEST_CHECK (t[0].c.flags == 0x11 && t[0].c.value == 0x22);
	TEST_CHECK (t[1].c.flags == 0x33 && t[1].c.value == 0x44);
}

static void check_planes (const cmbmap_t *m)
{
	const cplane_t	*p = m->planes;

	TEST_CHECK (p[0].normal[0] == 1 && p[0].dist == 8 && p[0].type == 0 && p[0].signbits == 0);
	TEST_CHECK (p[1].normal[1] == -1 && p[1].dist == 16 && p[1].type == 1 && p[1].signbits == 2);
	TEST_CHECK (p[2].normal[2] == 1 && p[2].dist == -4 && p[2].type == 2 && p[2].signbits == 0);
	TEST_CHECK (p[3].normal[0] == -1 && p[3].normal[1] == 1 && p[3].normal[2] == -1);
	TEST_CHECK (p[3].dist == 2.5f && p[3].type == 3 && p[3].signbits == 5);
}

static void check_brushes (const cmbmap_t *m)
{
	const cbrush_t	*b = m->brushes;
	int				i;

	for (i = 0; i < 3; i++)
		TEST_CHECK (m->brushsides[i].plane == &m->planes[i]);
	TEST_CHECK (m->brushsides[0].surface == &m->surfaces[0] && m->brushsides[1].surface == &m->surfaces[1]);
	TEST_CHECK (m->brushsides[2].surface == m->nullsurface);
	TEST_CHECK (b[0].firstbrushside == 0 && b[0].numsides == 2 && b[0].contents == 0x1001);
	TEST_CHECK (b[1].firstbrushside == 2 && b[1].numsides == 1 && b[1].contents == 0x2002);
	// the traces' count is not written
	TEST_CHECK (((const byte *)&b[0].checkcount)[0] == FILL && ((const byte *)&b[1].checkcount)[3] == FILL);
	TEST_CHECK (m->leafbrushes[0] == 0 && m->leafbrushes[1] == 1 && m->leafbrushes[2] == 1);
}

static void check_areas (const cmbmap_t *m)
{
	const carea_t	*a = m->areas;

	TEST_CHECK (m->areaportals[0].portalnum == 1 && m->areaportals[0].otherarea == 1);
	TEST_CHECK (m->areaportals[1].portalnum == 2 && m->areaportals[1].otherarea == 0);
	TEST_CHECK (a[0].numareaportals == 1 && a[0].firstareaportal == 0 && a[0].floodnum == 0 && a[0].floodvalid == 0);
	TEST_CHECK (a[1].numareaportals == 1 && a[1].firstareaportal == 1 && a[1].floodnum == 0 && a[1].floodvalid == 0);
}

static void check_leafs_nodes (const cmbmap_t *m)
{
	const cleaf_t	*l = m->leafs;
	const cnode_t	*n = m->nodes;

	TEST_CHECK (l[0].contents == CONTENTS_SOLID && l[0].cluster == -1 && l[0].area == 0);
	TEST_CHECK (l[1].contents == 0 && l[1].cluster == 0 && l[1].area == 1);
	TEST_CHECK (l[1].firstleafbrush == 0 && l[1].numleafbrushes == 2);
	TEST_CHECK (l[2].contents == 0x40 && l[2].cluster == 1 && l[2].area == 1);
	TEST_CHECK (l[2].firstleafbrush == 2 && l[2].numleafbrushes == 1);
	TEST_CHECK (n[0].plane == &m->planes[0] && n[0].children[0] == 1 && n[0].children[1] == -1);
	TEST_CHECK (n[1].plane == &m->planes[1] && n[1].children[0] == -2 && n[1].children[1] == -3);
}

static void check_model (const cmbmap_t *m)
{
	int		i;

	// the box one unit larger each way
	for (i = 0; i < 3; i++)
	{
		TEST_CHECK (m->models[0].mins[i] == -2.0f - i && m->models[0].maxs[i] == 5.0f + i);
		TEST_CHECK (m->models[0].origin[i] == 7.0f + i);
	}
	TEST_CHECK (m->models[0].headnode == 0);
	TEST_CHECK (strcmp (m->entitystring, entities_text) == 0);
}

static void test_good_map (void)
{
	spec_t	s;
	dec_t	d;

	Fake_Reset ();
	good (&s);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	expect_stage (&d, 12, 1);
	TEST_CHECK (d.m.numclusters == 2 && d.m.emptyleaf == 1 && d.m.solidleaf == 0);
	check_surfaces (&d.m);
	check_planes (&d.m);
	check_brushes (&d.m);
	check_areas (&d.m);
	// visibility: the lump with its count and offsets in native order
	TEST_CHECK (memcmp (d.m.visibility, s.lump[LUMP_VISIBILITY].b, 24) == 0);
	check_leafs_nodes (&d.m);
	check_model (&d.m);
	dec_free (&d);
	spec_free (&s);
}

static void test_smallest_map (void)
{
	spec_t	s;
	dec_t	d;

	Fake_Reset ();
	smallest (&s);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (d.m.numtexinfo == 1 && d.m.numplanes == 1 && d.m.numbrushsides == 0 && d.m.numbrushes == 1);
	TEST_CHECK (d.m.numleafbrushes == 1 && d.m.numareaportals == 0 && d.m.numareas == 1 && d.m.numvisibility == 0);
	TEST_CHECK (d.m.numleafs == 2 && d.m.numclusters == 0 && d.m.numnodes == 1 && d.m.numcmodels == 1);
	TEST_CHECK (d.m.numentitychars == 0 && d.m.entitystring[0] == 0 && d.m.emptyleaf == 1 && d.m.solidleaf == 0);
	// no visibility lump: the cluster count word is written as 0
	TEST_CHECK (memcmp (d.m.visibility, "\0\0\0\0", 4) == 0 && ((const byte *)d.m.visibility)[4] == FILL);
	dec_free (&d);
	spec_free (&s);
}

// ---- the header ----

static void test_header_short (void)
{
	static const int	lengths[] = { 0, 1, 4, 8, 159 };
	size_t				i;

	Fake_Reset ();
	for (i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++)
	{
		dec_t	d;
		byte	*buf = lengths[i] ? calloc (1, lengths[i]) : NULL;		// exactly the bytes: a read past them is seen

		dec_init (&d);
		decode (&d, buf, lengths[i]);
		expect (&d, CMB_ERR_SHORT, "");
		expect_stage (&d, 0, 0);
		dec_free (&d);
		free (buf);
	}
}

static void test_header_only (void)
{
	spec_t	s;
	dec_t	d;
	int		i;

	Fake_Reset ();
	good (&s);
	for (i = 0; i < HEADER_LUMPS; i++)
		blob_set (&s, i, "", 0);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_TEXINFO_NONE, "Map with no surfaces");
	expect_stage (&d, 0, 0);
	dec_free (&d);
	spec_free (&s);
}

static void test_version (void)
{
	static const int	versions[] = { 37, 39, 0, -1, INT_MAX, INT_MIN };
	size_t				i;

	Fake_Reset ();
	for (i = 0; i < sizeof(versions) / sizeof(versions[0]); i++)
	{
		spec_t	s;
		dec_t	d;

		good (&s);
		s.version = versions[i];
		dec_init (&d);
		decode_spec (&d, &s);
		expect (&d, CMB_ERR_VERSION, "");
		TEST_CHECK (d.err.value == versions[i]);
		expect_stage (&d, 0, 0);
		dec_free (&d);
		spec_free (&s);
	}
}

// the ident is not looked at: any four bytes decode as a map of the layout asked for
static void test_ident_ignored (void)
{
	static const char *const idents[] = { "IBSP", "QBSP", "IBSQ", "\0\0\0\0", "\xff\xff\xff\xff" };
	size_t					i;

	Fake_Reset ();
	for (i = 0; i < sizeof(idents) / sizeof(idents[0]); i++)
	{
		spec_t	s;
		dec_t	d;
		byte	*base, *file;
		int		length;

		good (&s);
		file = build (&s, &length, &base);
		memcpy (file, idents[i], 4);
		dec_init (&d);
		decode (&d, file, length);
		expect (&d, CMB_OK, NOFAULT);
		expect_stage (&d, 12, 1);
		dec_free (&d);
		free (base);
		spec_free (&s);
	}
}

// the records that were read: the counts, then each array up to its count (but the two of pointers)
static int same_records (const dec_t *a, const dec_t *b)
{
	view_t	x[VIEWS], y[VIEWS];
	int		i;

	views (&a->m, x);
	views (&b->m, y);
	for (i = 0; i < VIEWS; i++)
	{
		if (x[i].count != y[i].count)
			return 0;
		if (x[i].p == a->m.brushsides || x[i].p == a->m.nodes)
			continue;		// their pointers are into the arrays of each decode
		if (memcmp (x[i].p, y[i].p, (size_t)x[i].count * x[i].size) != 0)
			return 0;
	}
	return a->m.numclusters == b->m.numclusters && a->m.emptyleaf == b->m.emptyleaf;
}

// the file at an address that is not a multiple of 4, and each lump at one: the same records as when they are aligned
static void test_unaligned (void)
{
	static const int	starts[] = { 0, 1, 3, 0, 0, 2 };
	static const int	pads[] = { 0, 0, 0, 1, 3, 2 };
	size_t				i;
	spec_t				s;
	dec_t				ref, d;

	Fake_Reset ();
	good (&s);
	dec_init (&ref);
	decode_spec (&ref, &s);
	expect (&ref, CMB_OK, NOFAULT);
	for (i = 1; i < sizeof(starts) / sizeof(starts[0]); i++)
	{
		s.start = starts[i];
		s.pad = pads[i];
		dec_init (&d);
		decode_spec (&d, &s);
		expect (&d, CMB_OK, NOFAULT);
		TEST_CHECK (same_records (&ref, &d));
		TEST_MSG ("start %d, pad %d", starts[i], pads[i]);
		dec_free (&d);
	}
	dec_free (&ref);
	spec_free (&s);
}

// each lump the decode reads as the last bytes of the file, whose buffer ends there: the same records (a read past the
// last field of a record would leave the buffer)
static void test_lump_at_end (void)
{
	spec_t	s;
	dec_t	ref, d;
	int		i;

	Fake_Reset ();
	good (&s);
	dec_init (&ref);
	decode_spec (&ref, &s);
	expect (&ref, CMB_OK, NOFAULT);
	for (i = 0; i < 12; i++)
	{
		memset (s.last, 0, sizeof(s.last));
		s.last[load_order[i]] = 1;
		dec_init (&d);
		decode_spec (&d, &s);
		expect (&d, CMB_OK, NOFAULT);
		TEST_CHECK (same_records (&ref, &d));
		TEST_MSG ("lump %d at the end of the file", load_order[i]);
		dec_free (&d);
	}
	dec_free (&ref);
	spec_free (&s);
}


// ---- the lumps ----

static int file_length (const spec_t *s)
{
	int		i, n = HEADER_SIZE;

	for (i = 0; i < HEADER_LUMPS; i++)
		n += s->lump[i].len;
	return n;
}

static const char *const lump_text = "MOD_LoadBmodel: funny lump size";

// each lump the decode reads, with the header saying: where decode_lump is called, the refusal is LUMP at that lump's stage
static void lump_refused (const spec_t *s, int lump, const char *what)
{
	dec_t	d;

	dec_init (&d);
	decode_spec (&d, s);
	expect (&d, CMB_ERR_LUMP, lump_text);
	TEST_MSG ("%s of lump %d", what, lump);
	expect_stage (&d, stage_of (lump), 0);
	dec_free (&d);
}

static void test_lump_outside (void)
{
	int		i, lump, len, length;
	spec_t	s;

	Fake_Reset ();
	for (i = 0; i < 12; i++)
	{
		lump = load_order[i];
		good (&s);
		len = s.lump[lump].len;
		length = file_length (&s);
		header_says (&s, lump, -1, len);
		lump_refused (&s, lump, "offset -1");
		header_says (&s, lump, INT_MIN, len);
		lump_refused (&s, lump, "offset INT_MIN");
		header_says (&s, lump, length - len + 1, len);
		lump_refused (&s, lump, "one byte past the end");
		header_says (&s, lump, 0x7fffffff, len);
		lump_refused (&s, lump, "offset INT_MAX");
		header_says (&s, lump, HEADER_SIZE, -1);
		lump_refused (&s, lump, "length -1");
		header_says (&s, lump, HEADER_SIZE, INT_MIN);
		lump_refused (&s, lump, "length INT_MIN");
		header_says (&s, lump, 8, 0x7fffffff);
		lump_refused (&s, lump, "length INT_MAX");
		spec_free (&s);
	}
}

// not a whole number of records: one more byte, one fewer, one fewer than a record
static void test_lump_not_whole (void)
{
	int		i, lump, len, size;
	spec_t	s;

	Fake_Reset ();
	for (i = 0; i < 12; i++)
	{
		lump = load_order[i];
		size = REC (lump);
		if (size == 1)
			continue;
		good (&s);
		len = s.lump[lump].len;
		header_says (&s, lump, HEADER_SIZE, len + 1);
		s.ofs_set[lump] = 0;
		lump_refused (&s, lump, "one byte more");
		header_says (&s, lump, HEADER_SIZE, len - 1);
		s.ofs_set[lump] = 0;
		lump_refused (&s, lump, "one byte fewer");
		header_says (&s, lump, HEADER_SIZE, size - 1);
		s.ofs_set[lump] = 0;
		lump_refused (&s, lump, "less than a record");
		spec_free (&s);
	}
}

// an empty lump is read anywhere inside the file, its end included; past the end it is refused
static void test_lump_empty (void)
{
	static const int	where[] = { 0, 1, HEADER_SIZE - 1, HEADER_SIZE };
	spec_t				s;
	dec_t				d;
	int					length;
	size_t				i;

	Fake_Reset ();
	smallest (&s);
	length = file_length (&s);
	for (i = 0; i < sizeof(where) / sizeof(where[0]) + 2; i++)
	{
		int		ofs = i < sizeof(where) / sizeof(where[0]) ? where[i] : i == 4 ? length : length + 1;

		header_says (&s, LUMP_BRUSHSIDES, ofs, 0);
		dec_init (&d);
		decode_spec (&d, &s);
		if (ofs <= length)
		{
			expect (&d, CMB_OK, NOFAULT);
			TEST_CHECK (d.m.numbrushsides == 0);
		}
		else
		{
			expect (&d, CMB_ERR_LUMP, lump_text);
			TEST_CHECK (d.m.numtexinfo == 1 && d.m.numplanes == 1 && d.m.numbrushsides == SENT && d.m.numbrushes == SENT);
		}
		TEST_MSG ("offset %d of %d", ofs, length);
		dec_free (&d);
	}
	header_says (&s, LUMP_BRUSHSIDES, 0x7ffffff0, 0);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_LUMP, lump_text);
	dec_free (&d);
	spec_free (&s);
}

// the lumps the decode does not read can be anywhere or any size
static void test_lump_unread (void)
{
	static const int	unread[] = { LUMP_VERTEXES, LUMP_FACES, LUMP_LIGHTING, LUMP_LEAFFACES, LUMP_EDGES, LUMP_SURFEDGES,
		LUMP_POP };
	spec_t				s;
	dec_t				d;
	size_t				i;

	Fake_Reset ();
	good (&s);
	for (i = 0; i < sizeof(unread) / sizeof(unread[0]); i++)
	{
		header_says (&s, unread[i], 0x7fffffff, 5);			// outside
		s.flen[unread[i]] = REC (unread[i]) + 1;			// and not whole
		dec_init (&d);
		decode_spec (&d, &s);
		expect (&d, CMB_OK, NOFAULT);
		expect_stage (&d, 12, 1);
		dec_free (&d);
	}
	spec_free (&s);
}

// lumps on the same bytes, and a lump on the header: read as the header says
static void test_lump_overlap (void)
{
	spec_t	s;
	dec_t	d;
	int		ofs;

	Fake_Reset ();
	good (&s);
	ofs = HEADER_SIZE + s.lump[LUMP_TEXINFO].len;			// where the planes are
	header_says (&s, LUMP_POP, ofs, 8);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	dec_free (&d);
	header_says (&s, LUMP_PLANES, 0, 80);					// four planes of the header's bytes
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (float_bits (d.m.planes[0].normal[0]) == 0x50534249 && d.m.numplanes == 4);		// "IBSP"
	dec_free (&d);
	spec_free (&s);
}

// ---- the order the faults are found in ----

static void test_order_lumps (void)
{
	spec_t	s;
	dec_t	d;

	Fake_Reset ();
	// planes outside the file, and a bad plane in the nodes: the planes are read first
	good (&s);
	header_says (&s, LUMP_PLANES, -1, 80);
	set32 (&s, LUMP_NODES, 0, offsetof (dnode_t, planenum), 99);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_LUMP, lump_text);
	expect_stage (&d, 1, 0);
	dec_free (&d);
	spec_free (&s);
	// too many areas and a bad area portal number: the area portals are read first
	good (&s);
	records (&s, LUMP_AREAS, MAX_MAP_AREAS + 1);
	set32 (&s, LUMP_AREAPORTALS, 1, offsetof (dareaportal_t, portalnum), 1024);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_AREAPORTAL_NUMBER, "Map area portal 1 has a bad number");
	expect_stage (&d, 5, 2);
	dec_free (&d);
	spec_free (&s);
	// the entities outside the file, and no models: the models are read first
	good (&s);
	header_says (&s, LUMP_ENTITIES, -1, 5);
	records (&s, LUMP_MODELS, 0);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_MODELS_NONE, "Map with no models");
	expect_stage (&d, 10, 0);
	dec_free (&d);
	spec_free (&s);
	// too many surfaces, and everything after them wrong: the surfaces are read first
	good (&s);
	records (&s, LUMP_TEXINFO, MAX_MAP_TEXINFO + 1);
	records (&s, LUMP_PLANES, 0);
	records (&s, LUMP_LEAFS, 0);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_TEXINFO_MANY, "Map has too many surfaces");
	expect_stage (&d, 0, 0);
	dec_free (&d);
	spec_free (&s);
}

// two faults in one lump: the check that comes first in the loader wins, and so does the lower record
static void test_order_within (void)
{
	spec_t	s;
	dec_t	d;

	Fake_Reset ();
	// too many nodes, and a bad plane in the first one
	good (&s);
	records (&s, LUMP_NODES, MAX_MAP_NODES + 1);
	set32 (&s, LUMP_NODES, 0, offsetof (dnode_t, planenum), 99);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_NODES_MANY, "Map has too many nodes");
	dec_free (&d);
	spec_free (&s);
	// bad leaf brushes at 1 and 2: the first
	good (&s);
	set16 (&s, LUMP_LEAFBRUSHES, 2, 0, 9);
	set16 (&s, LUMP_LEAFBRUSHES, 1, 0, 7);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_LEAFBRUSH_BRUSH, "Map leaf brush 1 is not a brush");
	dec_free (&d);
	spec_free (&s);
	// a leaf that is bad, and leaf 0 that is not solid: the leaf
	good (&s);
	set32 (&s, LUMP_LEAFS, 0, offsetof (dleaf_t, contents), 0);
	set16 (&s, LUMP_LEAFS, 2, offsetof (dleaf_t, area), 5);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes");
	dec_free (&d);
	spec_free (&s);
	// leaves that use more clusters than the visibility has, and leaf 0 that is not solid: the clusters
	good (&s);
	set32 (&s, LUMP_LEAFS, 0, offsetof (dleaf_t, contents), 0);
	set32 (&s, LUMP_VISIBILITY, 0, 0, 1);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_LEAF_CLUSTERS, "Map leaves use more clusters than its visibility has");
	dec_free (&d);
	spec_free (&s);
	// an area whose portals are out of range, and a portal with a bad area: the area
	good (&s);
	set32 (&s, LUMP_AREAS, 1, offsetof (darea_t, firstareaportal), 5);
	set32 (&s, LUMP_AREAPORTALS, 0, offsetof (dareaportal_t, otherarea), 7);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_AREA_PORTALS, "Map area 1 has bad area portals");
	dec_free (&d);
	spec_free (&s);
	// a node with a bad child, and nodes that are not a tree: the child
	good (&s);
	set32 (&s, LUMP_NODES, 1, offsetof (dnode_t, children), 1);
	set32 (&s, LUMP_NODES, 0, offsetof (dnode_t, children), 9);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_NODE_CHILD, "Map node 0 has a bad child");
	dec_free (&d);
	spec_free (&s);
}

// ---- the counts ----

// a map of the smallest, with the lump as count zeroed records
static void with_count (spec_t *s, int lump, int count)
{
	smallest (s);
	records (s, lump, count);
}

typedef struct
{
	int			lump, count;
	cmbcode_t	code;
	const char	*text;
	int			own;			// the lump's own count is set (and the counts before it)
} count_row_t;

static const count_row_t count_rows[] =
{
	{ LUMP_TEXINFO, 0, CMB_ERR_TEXINFO_NONE, "Map with no surfaces", 0 },
	{ LUMP_TEXINFO, 1, CMB_OK, NULL, 1 },
	{ LUMP_TEXINFO, MAX_MAP_TEXINFO, CMB_OK, NULL, 1 },
	{ LUMP_TEXINFO, MAX_MAP_TEXINFO + 1, CMB_ERR_TEXINFO_MANY, "Map has too many surfaces", 0 },
	{ LUMP_PLANES, 0, CMB_ERR_PLANES_NONE, "Map with no planes", 0 },
	{ LUMP_PLANES, MAX_MAP_PLANES, CMB_OK, NULL, 1 },
	{ LUMP_PLANES, MAX_MAP_PLANES + 1, CMB_ERR_PLANES_MANY, "Map has too many planes", 0 },
	{ LUMP_BRUSHSIDES, 0, CMB_OK, NULL, 1 },
	{ LUMP_BRUSHSIDES, MAX_MAP_BRUSHSIDES, CMB_OK, NULL, 1 },
	{ LUMP_BRUSHSIDES, MAX_MAP_BRUSHSIDES + 1, CMB_ERR_BRUSHSIDES_MANY, "Map has too many planes", 0 },
	// no brushes: the leaf brush that names brush 0 is not a brush
	{ LUMP_BRUSHES, 0, CMB_ERR_LEAFBRUSH_BRUSH, "Map leaf brush 0 is not a brush", 2 },
	{ LUMP_BRUSHES, MAX_MAP_BRUSHES, CMB_OK, NULL, 1 },
	{ LUMP_BRUSHES, MAX_MAP_BRUSHES + 1, CMB_ERR_BRUSHES_MANY, "Map has too many brushes", 0 },
	{ LUMP_LEAFBRUSHES, 0, CMB_ERR_LEAFBRUSHES_NONE, "Map with no planes", 0 },
	{ LUMP_LEAFBRUSHES, MAX_MAP_LEAFBRUSHES, CMB_OK, NULL, 1 },
	{ LUMP_LEAFBRUSHES, MAX_MAP_LEAFBRUSHES + 1, CMB_ERR_LEAFBRUSHES_MANY, "Map has too many leafbrushes", 0 },
	{ LUMP_AREAPORTALS, 0, CMB_OK, NULL, 1 },
	{ LUMP_AREAPORTALS, MAX_MAP_AREAPORTALS, CMB_OK, NULL, 1 },
	{ LUMP_AREAPORTALS, MAX_MAP_AREAPORTALS + 1, CMB_ERR_AREAPORTALS_MANY, "Map has too many area portals", 0 },
	// no areas: the leaf in area 0 has a bad area
	{ LUMP_AREAS, 0, CMB_ERR_LEAF, "Map leaf 0 has a bad cluster, area or brushes", 2 },
	{ LUMP_AREAS, MAX_MAP_AREAS, CMB_OK, NULL, 1 },
	{ LUMP_AREAS, MAX_MAP_AREAS + 1, CMB_ERR_AREAS_MANY, "Map has too many areas", 0 },
	{ LUMP_MODELS, 0, CMB_ERR_MODELS_NONE, "Map with no models", 0 },
	{ LUMP_MODELS, MAX_MAP_MODELS, CMB_OK, NULL, 1 },
	{ LUMP_MODELS, MAX_MAP_MODELS + 1, CMB_ERR_MODELS_MANY, "Map has too many models", 0 }
};

// the count a lump sets
static int *count_field (cmbmap_t *m, int lump)
{
	switch (lump)
	{
	case LUMP_TEXINFO: return &m->numtexinfo;
	case LUMP_PLANES: return &m->numplanes;
	case LUMP_BRUSHSIDES: return &m->numbrushsides;
	case LUMP_BRUSHES: return &m->numbrushes;
	case LUMP_LEAFBRUSHES: return &m->numleafbrushes;
	case LUMP_AREAPORTALS: return &m->numareaportals;
	case LUMP_AREAS: return &m->numareas;
	default: return &m->numcmodels;
	}
}

static void test_counts (void)
{
	size_t	i;

	Fake_Reset ();
	for (i = 0; i < sizeof(count_rows) / sizeof(count_rows[0]); i++)
	{
		const count_row_t	*r = &count_rows[i];
		spec_t				s;
		dec_t				d;
		int					*own;

		with_count (&s, r->lump, r->count);
		dec_init (&d);
		decode_spec (&d, &s);
		expect (&d, r->code, r->text);
		TEST_MSG ("lump %d with %d records", r->lump, r->count);
		own = count_field (&d.m, r->lump);
		if (r->own == 1)
			TEST_CHECK (*own == r->count);
		else if (r->own == 0)
			TEST_CHECK (*own == SENT);
		expect_rest_untouched (&d);
		dec_free (&d);
		spec_free (&s);
	}
}


// the visibility lump as size zeroed bytes
static void test_counts_visibility (void)
{
	static const int	sizes[] = { 0, 1, 2, 3, 4, MAX_MAP_VISIBILITY, MAX_MAP_VISIBILITY + 1 };
	size_t				i;

	Fake_Reset ();
	for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
	{
		spec_t	s;
		dec_t	d;
		int		size = sizes[i];
		byte	*zero = calloc (1, (size_t)size + 1);

		TEST_ASSERT (zero != NULL);
		smallest (&s);
		blob_set (&s, LUMP_VISIBILITY, zero, size);
		dec_init (&d);
		decode_spec (&d, &s);
		TEST_MSG ("%d bytes", size);
		if (size >= 1 && size <= 3)
		{
			expect (&d, CMB_ERR_VIS_FUNNY, "Map has a funny visibility lump");
			TEST_CHECK (d.m.numvisibility == size);
		}
		else if (size > MAX_MAP_VISIBILITY)
		{
			expect (&d, CMB_ERR_VIS_LARGE, "Map has too large visibility lump");
			TEST_CHECK (d.m.numvisibility == size);
		}
		else
		{
			expect (&d, CMB_OK, NOFAULT);
			TEST_CHECK (d.m.numvisibility == size);
			TEST_CHECK (d.m.visibility[0] == 0 && d.m.visibility[3] == 0);		// the cluster count word, 0
		}
		expect_rest_untouched (&d);
		dec_free (&d);
		spec_free (&s);
		free (zero);
	}
}

// the leafs: none, one (no empty leaf), the most, one more. In a lump of zeroed records leaf 0 is not solid, so it is set.
static void test_counts_leafs (void)
{
	static const int	counts[] = { 0, 1, MAX_MAP_PLANES, MAX_MAP_PLANES + 1 };
	size_t				i;

	Fake_Reset ();
	for (i = 0; i < sizeof(counts) / sizeof(counts[0]); i++)
	{
		spec_t	s;
		dec_t	d;

		with_count (&s, LUMP_LEAFS, counts[i]);
		if (counts[i])
			set32 (&s, LUMP_LEAFS, 0, offsetof (dleaf_t, contents), CONTENTS_SOLID);
		dec_init (&d);
		decode_spec (&d, &s);
		TEST_MSG ("%d leafs", counts[i]);
		if (counts[i] == 0)
			expect (&d, CMB_ERR_LEAFS_NONE, "Map with no leafs");
		else if (counts[i] == 1)
		{
			expect (&d, CMB_ERR_NO_EMPTY_LEAF, "Map does not have an empty leaf");
			TEST_CHECK (d.m.emptyleaf == -1 && d.m.solidleaf == 0 && d.m.numleafs == 1);
		}
		else if (counts[i] == MAX_MAP_PLANES)
		{
			expect (&d, CMB_OK, NOFAULT);
			TEST_CHECK (d.m.numleafs == MAX_MAP_PLANES && d.m.emptyleaf == 1 && d.m.numclusters == 1);		// all in cluster 0
		}
		else
		{
			expect (&d, CMB_ERR_LEAFS_MANY, "Map has too many planes");
			TEST_CHECK (d.m.numleafs == SENT && d.m.numclusters == SENT);
		}
		dec_free (&d);
		spec_free (&s);
	}
}

// nodes laid out as a heap (node i has the children 2i + 1 and 2i + 2, and leaf 0 where there is none): a wide tree
static void heap_nodes (spec_t *s, int count)
{
	int		i;

	records (s, LUMP_NODES, count);
	for (i = 0; i < count; i++)
	{
		set32 (s, LUMP_NODES, i, offsetof (dnode_t, children), 2 * i + 1 < count ? (unsigned int)(2 * i + 1) : 0xffffffffu);
		set32 (s, LUMP_NODES, i, offsetof (dnode_t, children) + 4, 2 * i + 2 < count ? (unsigned int)(2 * i + 2) : 0xffffffffu);
	}
}

static void test_counts_nodes (void)
{
	static const int	counts[] = { 0, 1, MAX_MAP_NODES, MAX_MAP_NODES + 1 };
	size_t				i;

	Fake_Reset ();
	for (i = 0; i < sizeof(counts) / sizeof(counts[0]); i++)
	{
		spec_t	s;
		dec_t	d;

		smallest (&s);
		heap_nodes (&s, counts[i]);
		dec_init (&d);
		decode_spec (&d, &s);
		TEST_MSG ("%d nodes", counts[i]);
		if (counts[i] == 0)
			expect (&d, CMB_ERR_NODES_NONE, "Map has no nodes");
		else if (counts[i] <= MAX_MAP_NODES)
		{
			expect (&d, CMB_OK, NOFAULT);
			TEST_CHECK (d.m.numnodes == counts[i]);
		}
		else
		{
			expect (&d, CMB_ERR_NODES_MANY, "Map has too many nodes");
			TEST_CHECK (d.m.numnodes == SENT);
		}
		dec_free (&d);
		spec_free (&s);
	}
}

static void test_counts_entities (void)
{
	static const int	sizes[] = { 0, 1, MAX_MAP_ENTSTRING, MAX_MAP_ENTSTRING + 1 };
	size_t				i;

	Fake_Reset ();
	for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
	{
		spec_t	s;
		dec_t	d;
		byte	*text = malloc ((size_t)sizes[i] + 1);

		TEST_ASSERT (text != NULL);
		memset (text, 'x', (size_t)sizes[i] + 1);
		smallest (&s);
		blob_set (&s, LUMP_ENTITIES, text, sizes[i]);
		dec_init (&d);
		decode_spec (&d, &s);
		TEST_MSG ("%d bytes", sizes[i]);
		if (sizes[i] > MAX_MAP_ENTSTRING)
			expect (&d, CMB_ERR_ENTS_LARGE, "Map has too large entity lump");
		else
		{
			expect (&d, CMB_OK, NOFAULT);
			TEST_CHECK (d.m.entitystring[sizes[i]] == 0);
			TEST_CHECK (sizes[i] == 0 || (d.m.entitystring[0] == 'x' && d.m.entitystring[sizes[i] - 1] == 'x'));
		}
		TEST_CHECK (d.m.numentitychars == sizes[i]);
		expect_rest_untouched (&d);
		dec_free (&d);
		spec_free (&s);
		free (text);
	}
}

// an embedded NUL is kept; with no terminator in the file, one is added after the last byte
static void test_entities_nul (void)
{
	static const byte	text[6] = { 'a', 0, 'b', 'c', 'd', 'e' };
	spec_t				s;
	dec_t				d;

	Fake_Reset ();
	smallest (&s);
	blob_set (&s, LUMP_ENTITIES, text, 6);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (d.m.numentitychars == 6 && memcmp (d.m.entitystring, text, 6) == 0 && d.m.entitystring[6] == 0);
	dec_free (&d);
	spec_free (&s);
}


// ---- one field of one record changed in the good map ----

typedef struct
{
	int				lump, rec, off;
	int				wide;				// the field is 32 bits (else 16)
	unsigned int	value;
	int				off2;				// a second field of the record, set to value2 (-1: none)
	unsigned int	value2;
	cmbcode_t		code;
	const char		*text;
	int				own;				// expect_stage's own; for CMB_OK: 1 the good map's counts, 0 not looked at
} mut_t;

#define M32(l, r, o, v)			{ l, r, o, 1, (unsigned int)(v), -1, 0
#define M16(l, r, o, v)			{ l, r, o, 0, (unsigned int)(v), -1, 0
#define M32x2(l, r, o, v, o2, v2)	{ l, r, o, 1, (unsigned int)(v), o2, (unsigned int)(v2)
#define M16x2(l, r, o, v, o2, v2)	{ l, r, o, 0, (unsigned int)(v), o2, (unsigned int)(v2)
#define PASS(own)					, CMB_OK, NULL, own }
#define FAIL(code, text, own)		, code, text, own }

#define BS_PLANE	offsetof (dbrushside_t, planenum)
#define BS_TEX		offsetof (dbrushside_t, texinfo)
#define BR_FIRST	offsetof (dbrush_t, firstside)
#define BR_NUM		offsetof (dbrush_t, numsides)
#define AR_NUM		offsetof (darea_t, numareaportals)
#define AR_FIRST	offsetof (darea_t, firstareaportal)
#define AP_NUM		offsetof (dareaportal_t, portalnum)
#define AP_AREA		offsetof (dareaportal_t, otherarea)
#define LF_CONT		offsetof (dleaf_t, contents)
#define LF_CLUS		offsetof (dleaf_t, cluster)
#define LF_AREA		offsetof (dleaf_t, area)
#define LF_FIRST	offsetof (dleaf_t, firstleafbrush)
#define LF_NUM		offsetof (dleaf_t, numleafbrushes)
#define ND_PLANE	offsetof (dnode_t, planenum)
#define ND_CHILD	offsetof (dnode_t, children)
#define MD_HEAD		offsetof (dmodel_t, headnode)

static const mut_t muts[] =
{
	// BS01: the plane of a side, unsigned 16 bits
	M16(LUMP_BRUSHSIDES, 1, BS_PLANE, 3) PASS(1),
	M16(LUMP_BRUSHSIDES, 1, BS_PLANE, 4) FAIL(CMB_ERR_BRUSHSIDE_PLANE, "Map brush side 1 has a bad plane", 1),
	M16(LUMP_BRUSHSIDES, 1, BS_PLANE, 40000) FAIL(CMB_ERR_BRUSHSIDE_PLANE, "Map brush side 1 has a bad plane", 1),
	M16(LUMP_BRUSHSIDES, 1, BS_PLANE, 0xffff) FAIL(CMB_ERR_BRUSHSIDE_PLANE, "Map brush side 1 has a bad plane", 1),
	M16(LUMP_BRUSHSIDES, 0, BS_PLANE, 4) FAIL(CMB_ERR_BRUSHSIDE_PLANE, "Map brush side 0 has a bad plane", 1),
	// BS02: the texinfo of a side, signed 16 bits, a negative one the null surface
	M16(LUMP_BRUSHSIDES, 0, BS_TEX, 0xffff) PASS(1),
	M16(LUMP_BRUSHSIDES, 0, BS_TEX, 0xfffe) PASS(1),
	M16(LUMP_BRUSHSIDES, 0, BS_TEX, 0x8000) PASS(1),
	M16(LUMP_BRUSHSIDES, 0, BS_TEX, 1) PASS(1),
	M16(LUMP_BRUSHSIDES, 0, BS_TEX, 2) FAIL(CMB_ERR_BRUSHSIDE_TEXINFO, "Bad brushside texinfo", 1),
	M16(LUMP_BRUSHSIDES, 0, BS_TEX, 0x7fff) FAIL(CMB_ERR_BRUSHSIDE_TEXINFO, "Bad brushside texinfo", 1),
	// BR01: the sides of a brush, in the three sides the good map has
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, 0, BR_NUM, 3) PASS(1),
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, 1, BR_NUM, 2) PASS(1),
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, 3, BR_NUM, 0) PASS(1),
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, 0, BR_NUM, 0) PASS(1),
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, 1, BR_NUM, 3) FAIL(CMB_ERR_BRUSH_SIDES, "Map brush 0 has bad sides", 1),
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, 4, BR_NUM, 0) FAIL(CMB_ERR_BRUSH_SIDES, "Map brush 0 has bad sides", 1),
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, -1, BR_NUM, 0) FAIL(CMB_ERR_BRUSH_SIDES, "Map brush 0 has bad sides", 1),
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, 0, BR_NUM, -1) FAIL(CMB_ERR_BRUSH_SIDES, "Map brush 0 has bad sides", 1),
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, INT_MAX, BR_NUM, 0) FAIL(CMB_ERR_BRUSH_SIDES, "Map brush 0 has bad sides", 1),
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, 0, BR_NUM, INT_MAX) FAIL(CMB_ERR_BRUSH_SIDES, "Map brush 0 has bad sides", 1),
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, 0, BR_NUM, INT_MIN) FAIL(CMB_ERR_BRUSH_SIDES, "Map brush 0 has bad sides", 1),
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, INT_MIN, BR_NUM, 0) FAIL(CMB_ERR_BRUSH_SIDES, "Map brush 0 has bad sides", 1),
	M32x2(LUMP_BRUSHES, 0, BR_FIRST, INT_MAX, BR_NUM, INT_MAX) FAIL(CMB_ERR_BRUSH_SIDES, "Map brush 0 has bad sides", 1),
	M32x2(LUMP_BRUSHES, 1, BR_FIRST, 4, BR_NUM, 0) FAIL(CMB_ERR_BRUSH_SIDES, "Map brush 1 has bad sides", 1),
	// LB01: the brush of a leaf brush, unsigned 16 bits
	M16(LUMP_LEAFBRUSHES, 1, 0, 0) PASS(1),
	M16(LUMP_LEAFBRUSHES, 1, 0, 2) FAIL(CMB_ERR_LEAFBRUSH_BRUSH, "Map leaf brush 1 is not a brush", 1),
	M16(LUMP_LEAFBRUSHES, 1, 0, 40000) FAIL(CMB_ERR_LEAFBRUSH_BRUSH, "Map leaf brush 1 is not a brush", 1),
	M16(LUMP_LEAFBRUSHES, 1, 0, 0xffff) FAIL(CMB_ERR_LEAFBRUSH_BRUSH, "Map leaf brush 1 is not a brush", 1),
	M16(LUMP_LEAFBRUSHES, 0, 0, 2) FAIL(CMB_ERR_LEAFBRUSH_BRUSH, "Map leaf brush 0 is not a brush", 1),
	// AP01: the number of an area portal
	M32(LUMP_AREAPORTALS, 0, AP_NUM, 0) PASS(1),
	M32(LUMP_AREAPORTALS, 0, AP_NUM, 1023) PASS(1),
	M32(LUMP_AREAPORTALS, 0, AP_NUM, 1024) FAIL(CMB_ERR_AREAPORTAL_NUMBER, "Map area portal 0 has a bad number", 1),
	M32(LUMP_AREAPORTALS, 0, AP_NUM, -1) FAIL(CMB_ERR_AREAPORTAL_NUMBER, "Map area portal 0 has a bad number", 1),
	M32(LUMP_AREAPORTALS, 0, AP_NUM, INT_MAX) FAIL(CMB_ERR_AREAPORTAL_NUMBER, "Map area portal 0 has a bad number", 1),
	M32(LUMP_AREAPORTALS, 0, AP_NUM, INT_MIN) FAIL(CMB_ERR_AREAPORTAL_NUMBER, "Map area portal 0 has a bad number", 1),
	M32(LUMP_AREAPORTALS, 1, AP_NUM, 1024) FAIL(CMB_ERR_AREAPORTAL_NUMBER, "Map area portal 1 has a bad number", 1),
	// AR01: the area portals of an area, in the two the good map has
	M32x2(LUMP_AREAS, 0, AR_NUM, 2, AR_FIRST, 0) PASS(1),
	M32x2(LUMP_AREAS, 0, AR_NUM, 0, AR_FIRST, 2) PASS(1),
	M32x2(LUMP_AREAS, 0, AR_NUM, 1, AR_FIRST, 2) FAIL(CMB_ERR_AREA_PORTALS, "Map area 0 has bad area portals", 1),
	M32x2(LUMP_AREAS, 0, AR_NUM, 0, AR_FIRST, 3) FAIL(CMB_ERR_AREA_PORTALS, "Map area 0 has bad area portals", 1),
	M32x2(LUMP_AREAS, 0, AR_NUM, -1, AR_FIRST, 0) FAIL(CMB_ERR_AREA_PORTALS, "Map area 0 has bad area portals", 1),
	M32x2(LUMP_AREAS, 0, AR_NUM, 0, AR_FIRST, -1) FAIL(CMB_ERR_AREA_PORTALS, "Map area 0 has bad area portals", 1),
	M32x2(LUMP_AREAS, 0, AR_NUM, INT_MAX, AR_FIRST, 0) FAIL(CMB_ERR_AREA_PORTALS, "Map area 0 has bad area portals", 1),
	M32x2(LUMP_AREAS, 0, AR_NUM, 0, AR_FIRST, INT_MAX) FAIL(CMB_ERR_AREA_PORTALS, "Map area 0 has bad area portals", 1),
	M32x2(LUMP_AREAS, 0, AR_NUM, INT_MIN, AR_FIRST, 0) FAIL(CMB_ERR_AREA_PORTALS, "Map area 0 has bad area portals", 1),
	M32x2(LUMP_AREAS, 0, AR_NUM, 0, AR_FIRST, INT_MIN) FAIL(CMB_ERR_AREA_PORTALS, "Map area 0 has bad area portals", 1),
	M32x2(LUMP_AREAS, 1, AR_NUM, 1, AR_FIRST, 2) FAIL(CMB_ERR_AREA_PORTALS, "Map area 1 has bad area portals", 1),
	// AR02: the other area of an area portal
	M32(LUMP_AREAPORTALS, 0, AP_AREA, 0) PASS(1),
	M32(LUMP_AREAPORTALS, 0, AP_AREA, 1) PASS(1),
	M32(LUMP_AREAPORTALS, 0, AP_AREA, 2) FAIL(CMB_ERR_AREAPORTAL_AREA, "Map area portal 0 has a bad area", 1),
	M32(LUMP_AREAPORTALS, 0, AP_AREA, -1) FAIL(CMB_ERR_AREAPORTAL_AREA, "Map area portal 0 has a bad area", 1),
	M32(LUMP_AREAPORTALS, 0, AP_AREA, INT_MAX) FAIL(CMB_ERR_AREAPORTAL_AREA, "Map area portal 0 has a bad area", 1),
	M32(LUMP_AREAPORTALS, 1, AP_AREA, 2) FAIL(CMB_ERR_AREAPORTAL_AREA, "Map area portal 1 has a bad area", 1),
	// VIS01: the cluster count of the visibility (the lump's own bytes: record = byte offset)
	M32(LUMP_VISIBILITY, 0, 0, 2) PASS(1),
	M32(LUMP_VISIBILITY, 0, 0, 3) FAIL(CMB_ERR_VIS_CLUSTERS, "Map has a bad cluster count in its visibility lump", 1),
	M32(LUMP_VISIBILITY, 0, 0, -1) FAIL(CMB_ERR_VIS_CLUSTERS, "Map has a bad cluster count in its visibility lump", 1),
	M32(LUMP_VISIBILITY, 0, 0, INT_MAX) FAIL(CMB_ERR_VIS_CLUSTERS, "Map has a bad cluster count in its visibility lump", 1),
	M32(LUMP_VISIBILITY, 0, 0, 1) FAIL(CMB_ERR_LEAF_CLUSTERS, "Map leaves use more clusters than its visibility has", 2),
	M32(LUMP_VISIBILITY, 0, 0, 0) FAIL(CMB_ERR_LEAF_CLUSTERS, "Map leaves use more clusters than its visibility has", 2),
	// VIS02: the offsets: the pair of cluster 0 and the pair of cluster 1
	M32(LUMP_VISIBILITY, 4, 0, 0) PASS(1),
	M32(LUMP_VISIBILITY, 4, 0, 23) PASS(1),
	M32(LUMP_VISIBILITY, 4, 0, 24) FAIL(CMB_ERR_VIS_OFFSET, "Map has a bad offset in its visibility lump", 1),
	M32(LUMP_VISIBILITY, 4, 0, -1) FAIL(CMB_ERR_VIS_OFFSET, "Map has a bad offset in its visibility lump", 1),
	M32(LUMP_VISIBILITY, 4, 0, INT_MAX) FAIL(CMB_ERR_VIS_OFFSET, "Map has a bad offset in its visibility lump", 1),
	M32(LUMP_VISIBILITY, 8, 0, 24) FAIL(CMB_ERR_VIS_OFFSET, "Map has a bad offset in its visibility lump", 1),
	M32(LUMP_VISIBILITY, 12, 0, 24) FAIL(CMB_ERR_VIS_OFFSET, "Map has a bad offset in its visibility lump", 1),
	M32(LUMP_VISIBILITY, 16, 0, -1) FAIL(CMB_ERR_VIS_OFFSET, "Map has a bad offset in its visibility lump", 1),
	// LF01: the fields of a leaf (leaf 2); the cluster and area signed, the brushes unsigned, 16 bits
	M16(LUMP_LEAFS, 2, LF_CLUS, 0xffff) PASS(0),
	M16(LUMP_LEAFS, 2, LF_CLUS, 0) PASS(0),
	M16(LUMP_LEAFS, 2, LF_CLUS, 0xfffe) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M16(LUMP_LEAFS, 2, LF_CLUS, 0x8000) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M16(LUMP_LEAFS, 2, LF_CLUS, 0x7fff) FAIL(CMB_ERR_LEAF_CLUSTERS, "Map leaves use more clusters than its visibility has", 2),
	M16(LUMP_LEAFS, 2, LF_AREA, 0) PASS(0),
	M16(LUMP_LEAFS, 2, LF_AREA, 2) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M16(LUMP_LEAFS, 2, LF_AREA, 0xffff) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M16x2(LUMP_LEAFS, 2, LF_FIRST, 0, LF_NUM, 3) PASS(0),
	M16x2(LUMP_LEAFS, 2, LF_FIRST, 3, LF_NUM, 0) PASS(0),
	M16x2(LUMP_LEAFS, 2, LF_FIRST, 2, LF_NUM, 2) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M16x2(LUMP_LEAFS, 2, LF_FIRST, 0xffff, LF_NUM, 0xffff) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M16x2(LUMP_LEAFS, 2, LF_FIRST, 0xffff, LF_NUM, 1) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M16x2(LUMP_LEAFS, 1, LF_FIRST, 4, LF_NUM, 0) FAIL(CMB_ERR_LEAF, "Map leaf 1 has a bad cluster, area or brushes", 2),
	// LF03: leaf 0 is solid, and nothing but CONTENTS_SOLID itself will do
	M32(LUMP_LEAFS, 0, LF_CONT, CONTENTS_SOLID) PASS(1),
	M32(LUMP_LEAFS, 0, LF_CONT, 0) FAIL(CMB_ERR_LEAF0, "Map leaf 0 is not CONTENTS_SOLID", 2),
	M32(LUMP_LEAFS, 0, LF_CONT, 3) FAIL(CMB_ERR_LEAF0, "Map leaf 0 is not CONTENTS_SOLID", 2),
	M32(LUMP_LEAFS, 0, LF_CONT, 8) FAIL(CMB_ERR_LEAF0, "Map leaf 0 is not CONTENTS_SOLID", 2),
	M32(LUMP_LEAFS, 0, LF_CONT, 0x80000000u) FAIL(CMB_ERR_LEAF0, "Map leaf 0 is not CONTENTS_SOLID", 2),
	// ND01: the plane of a node
	M32(LUMP_NODES, 1, ND_PLANE, 0) PASS(1),
	M32(LUMP_NODES, 1, ND_PLANE, 3) PASS(1),
	M32(LUMP_NODES, 1, ND_PLANE, 4) FAIL(CMB_ERR_NODE_PLANE, "Map node 1 has a bad plane", 1),
	M32(LUMP_NODES, 1, ND_PLANE, -1) FAIL(CMB_ERR_NODE_PLANE, "Map node 1 has a bad plane", 1),
	M32(LUMP_NODES, 1, ND_PLANE, INT_MAX) FAIL(CMB_ERR_NODE_PLANE, "Map node 1 has a bad plane", 1),
	M32(LUMP_NODES, 1, ND_PLANE, INT_MIN) FAIL(CMB_ERR_NODE_PLANE, "Map node 1 has a bad plane", 1),
	M32(LUMP_NODES, 0, ND_PLANE, 4) FAIL(CMB_ERR_NODE_PLANE, "Map node 0 has a bad plane", 1),
	// ND02: the children of a node: leafs -1 to -numleafs, nodes 0 to numnodes - 1
	M32(LUMP_NODES, 1, ND_CHILD, -1) PASS(1),
	M32(LUMP_NODES, 1, ND_CHILD, -3) PASS(1),
	M32(LUMP_NODES, 1, ND_CHILD + 4, -1) PASS(1),
	M32(LUMP_NODES, 1, ND_CHILD, -4) FAIL(CMB_ERR_NODE_CHILD, "Map node 1 has a bad child", 1),
	M32(LUMP_NODES, 1, ND_CHILD + 4, -4) FAIL(CMB_ERR_NODE_CHILD, "Map node 1 has a bad child", 1),
	M32(LUMP_NODES, 1, ND_CHILD, INT_MIN) FAIL(CMB_ERR_NODE_CHILD, "Map node 1 has a bad child", 1),
	M32(LUMP_NODES, 1, ND_CHILD, 2) FAIL(CMB_ERR_NODE_CHILD, "Map node 1 has a bad child", 1),
	M32(LUMP_NODES, 1, ND_CHILD, 40000) FAIL(CMB_ERR_NODE_CHILD, "Map node 1 has a bad child", 1),
	M32(LUMP_NODES, 1, ND_CHILD, INT_MAX) FAIL(CMB_ERR_NODE_CHILD, "Map node 1 has a bad child", 1),
	M32(LUMP_NODES, 1, ND_CHILD, 0) FAIL(CMB_ERR_NODE_TREE, "Map nodes are not a tree", 1),
	// MD01: the head node of a model: a node, or a leaf
	M32(LUMP_MODELS, 0, MD_HEAD, 0) PASS(1),
	M32(LUMP_MODELS, 0, MD_HEAD, 1) PASS(1),
	M32(LUMP_MODELS, 0, MD_HEAD, -1) PASS(1),
	M32(LUMP_MODELS, 0, MD_HEAD, -3) PASS(1),
	M32(LUMP_MODELS, 0, MD_HEAD, 2) FAIL(CMB_ERR_MODEL_HEADNODE, "Map model 0 has a bad headnode", 1),
	M32(LUMP_MODELS, 0, MD_HEAD, INT_MAX) FAIL(CMB_ERR_MODEL_HEADNODE, "Map model 0 has a bad headnode", 1),
	M32(LUMP_MODELS, 0, MD_HEAD, -4) FAIL(CMB_ERR_MODEL_HEADNODE, "Map model 0 has a bad headnode", 1),
	M32(LUMP_MODELS, 0, MD_HEAD, INT_MIN) FAIL(CMB_ERR_MODEL_HEADNODE, "Map model 0 has a bad headnode", 1)
};

static void test_fields (void)
{
	size_t	i;

	Fake_Reset ();
	for (i = 0; i < sizeof(muts) / sizeof(muts[0]); i++)
	{
		const mut_t	*r = &muts[i];
		spec_t		s;
		dec_t		d;

		good (&s);
		if (r->wide)
			set32 (&s, r->lump, r->rec, r->off, r->value);
		else
			set16 (&s, r->lump, r->rec, r->off, r->value);
		if (r->off2 >= 0)
		{
			if (r->wide)
				set32 (&s, r->lump, r->rec, r->off2, r->value2);
			else
				set16 (&s, r->lump, r->rec, r->off2, r->value2);
		}
		dec_init (&d);
		decode_spec (&d, &s);
		expect (&d, r->code, r->text);
		TEST_MSG ("row %d (lump %d, record %d, offset %d, value 0x%x)", (int)i, r->lump, r->rec, r->off, r->value);
		if (r->code != CMB_OK)
			expect_stage (&d, r->code == CMB_ERR_LEAF_CLUSTERS ? 8 : r->code == CMB_ERR_AREAPORTAL_AREA ? 6 : stage_of (r->lump), r->own);
		else if (r->own == 1)
			expect_stage (&d, 12, 1);
		else
			expect_rest_untouched (&d);
		dec_free (&d);
		spec_free (&s);
	}
}

// a bad head node in the second of two models: the refusal names model 1 (the good map has one model, so the rows above
// name model 0)
static void test_model_number (void)
{
	spec_t	s;
	dec_t	d;

	Fake_Reset ();
	good (&s);
	records (&s, LUMP_MODELS, 2);
	set32 (&s, LUMP_MODELS, 1, MD_HEAD, 2);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_MODEL_HEADNODE, "Map model 1 has a bad headnode");
	expect_stage (&d, stage_of (LUMP_MODELS), 2);
	TEST_CHECK (d.m.numcmodels == 2);
	dec_free (&d);
	spec_free (&s);
}

// no areas, and area portals: a portal to area 0 has a bad area, as a portal to an area past the count does
static void test_no_areas (void)
{
	spec_t	s;
	dec_t	d;

	Fake_Reset ();
	good (&s);
	records (&s, LUMP_AREAS, 0);
	set32 (&s, LUMP_AREAPORTALS, 0, AP_AREA, 0);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_AREAPORTAL_AREA, "Map area portal 0 has a bad area");
	expect_stage (&d, stage_of (LUMP_AREAS), 2);
	TEST_CHECK (d.m.numareas == 0);
	dec_free (&d);
	spec_free (&s);
}


// ---- the bytes of the fields ----

// every 16-bit field takes the bytes little-endian and keeps its sign or lacks one; 0x0102 shows the byte order
static void test_reads_16bit (void)
{
	spec_t	s;
	dec_t	d;

	Fake_Reset ();
	good (&s);
	records (&s, LUMP_PLANES, MAX_MAP_PLANES);					// plane 0xffff exists
	set16 (&s, LUMP_BRUSHSIDES, 0, BS_PLANE, 0xffff);			// unsigned: plane 65535, not -1
	set16 (&s, LUMP_BRUSHSIDES, 1, BS_PLANE, 0x0102);
	set16 (&s, LUMP_BRUSHSIDES, 1, BS_TEX, 0x8001);				// signed: negative, the null surface
	set16 (&s, LUMP_BRUSHSIDES, 2, BS_TEX, 0x0001);
	set16 (&s, LUMP_LEAFS, 1, LF_CLUS, 0x0001);
	set16 (&s, LUMP_LEAFS, 2, LF_CLUS, 0xffff);					// signed: -1
	set16 (&s, LUMP_LEAFS, 2, LF_AREA, 0x0001);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (d.m.brushsides[0].plane == &d.m.planes[0xffff]);
	TEST_CHECK (d.m.brushsides[1].plane == &d.m.planes[0x0102] && d.m.brushsides[1].surface == d.m.nullsurface);
	TEST_CHECK (d.m.brushsides[2].surface == &d.m.surfaces[1]);
	TEST_CHECK (d.m.leafs[1].cluster == 1 && d.m.leafs[2].cluster == -1 && d.m.leafs[2].area == 1);
	dec_free (&d);
	spec_free (&s);
}

// the leaf's brush range is the sum of two unsigned 16-bit values: 0xffff and 1 is 65536, not 0
static void test_leaf_brushes_unsigned (void)
{
	spec_t	s;
	dec_t	d;

	Fake_Reset ();
	good (&s);
	records (&s, LUMP_LEAFBRUSHES, 0xffff);
	set16 (&s, LUMP_LEAFS, 2, LF_FIRST, 0xffff);
	set16 (&s, LUMP_LEAFS, 2, LF_NUM, 1);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes");
	dec_free (&d);
	records (&s, LUMP_LEAFBRUSHES, MAX_MAP_LEAFBRUSHES);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (d.m.leafs[2].firstleafbrush == 0xffff && d.m.leafs[2].numleafbrushes == 1);
	dec_free (&d);
	spec_free (&s);
}

// every 32-bit field takes its four bytes little-endian, signed
static void test_reads_32bit (void)
{
	static const unsigned int	values[] = { 0x01020304u, 0x80000000u, 0xffffffffu, 0x7fffffffu };
	size_t						i;

	Fake_Reset ();
	for (i = 0; i < sizeof(values) / sizeof(values[0]); i++)
	{
		spec_t	s;
		dec_t	d;
		int		v = (int)values[i];

		good (&s);
		set32 (&s, LUMP_TEXINFO, 0, offsetof (texinfo_t, flags), values[i]);
		set32 (&s, LUMP_TEXINFO, 0, offsetof (texinfo_t, value), ~values[i]);
		set32 (&s, LUMP_BRUSHES, 0, offsetof (dbrush_t, contents), values[i]);
		set32 (&s, LUMP_LEAFS, 2, LF_CONT, values[i] ? values[i] : 1);
		dec_init (&d);
		decode_spec (&d, &s);
		expect (&d, CMB_OK, NOFAULT);
		TEST_CHECK (d.m.surfaces[0].c.flags == v && d.m.surfaces[0].c.value == ~v);
		TEST_CHECK (d.m.brushes[0].contents == v && d.m.leafs[2].contents == v);
		TEST_MSG ("value 0x%x", values[i]);
		dec_free (&d);
		spec_free (&s);
	}
}

// the floats keep their bits: negative zero, infinity, a quiet and a signalling NaN; the model's bounds are one larger each way
static void test_float_bits (void)
{
	static const unsigned int	bits[] = { 0x80000000u, 0x7f800000u, 0xff800000u, 0x7fc00001u, 0x7f800001u, 0x00000001u, 0x3f800000u };
	size_t						i;

	Fake_Reset ();
	for (i = 0; i < sizeof(bits) / sizeof(bits[0]); i++)
	{
		spec_t	s;
		dec_t	d;

		good (&s);
		set32 (&s, LUMP_PLANES, 1, offsetof (dplane_t, normal) + 4, bits[i]);
		set32 (&s, LUMP_PLANES, 1, offsetof (dplane_t, dist), bits[i]);
		set32 (&s, LUMP_MODELS, 0, offsetof (dmodel_t, origin), bits[i]);
		dec_init (&d);
		decode_spec (&d, &s);
		expect (&d, CMB_OK, NOFAULT);
		TEST_CHECK ((unsigned int)float_bits (d.m.planes[1].normal[1]) == bits[i]);
		TEST_CHECK ((unsigned int)float_bits (d.m.planes[1].dist) == bits[i]);
		TEST_CHECK ((unsigned int)float_bits (d.m.models[0].origin[0]) == bits[i]);
		TEST_MSG ("bits 0x%08x", bits[i]);
		dec_free (&d);
		spec_free (&s);
	}
}

// the sign bits are the components below zero: all eight patterns, and -0 and NaN (not below zero)
static void test_plane_signbits (void)
{
	spec_t	s;
	dec_t	d;
	int		i, j;

	Fake_Reset ();
	good (&s);
	records (&s, LUMP_PLANES, 10);
	for (i = 0; i < 8; i++)
		for (j = 0; j < 3; j++)
			setf (&s, LUMP_PLANES, i, offsetof (dplane_t, normal) + 4 * j, i & (1 << j) ? -2.5f : 2.5f);
	set32 (&s, LUMP_PLANES, 8, offsetof (dplane_t, normal), 0x80000000u);		// -0
	set32 (&s, LUMP_PLANES, 9, offsetof (dplane_t, normal) + 8, 0x7fc00000u);	// NaN
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	for (i = 0; i < 8; i++)
		TEST_CHECK (d.m.planes[i].signbits == i);
	TEST_CHECK (d.m.planes[8].signbits == 0 && d.m.planes[9].signbits == 0);
	dec_free (&d);
	spec_free (&s);
}

// the type is stored in a byte: the low byte of what the file has
static void test_plane_type (void)
{
	static const unsigned int	types[] = { 0, 1, 2, 3, 4, 5, 0x105, 0xffffffffu, 0x80000100u };
	spec_t						s;
	dec_t						d;
	size_t						i;

	Fake_Reset ();
	good (&s);
	records (&s, LUMP_PLANES, (int)(sizeof(types) / sizeof(types[0])));
	for (i = 0; i < sizeof(types) / sizeof(types[0]); i++)
		set32 (&s, LUMP_PLANES, (int)i, offsetof (dplane_t, type), types[i]);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	for (i = 0; i < sizeof(types) / sizeof(types[0]); i++)
		TEST_CHECK (d.m.planes[i].type == (byte)types[i]);
	dec_free (&d);
	spec_free (&s);
}

// the names: 15 characters of the 16 for the collision name, 31 of 32 for the other, the last byte of each not written
static void test_texture_names (void)
{
	static const char	long_name[33] = "0123456789abcdefghijklmnopqrstuv";
	spec_t				s;
	dec_t				d;

	Fake_Reset ();
	good (&s);
	records (&s, LUMP_TEXINFO, 3);
	memcpy (field (&s, LUMP_TEXINFO, 0, offsetof (texinfo_t, texture)), long_name, 32);		// 32 characters, no NUL
	memcpy (field (&s, LUMP_TEXINFO, 1, offsetof (texinfo_t, texture)), "abc", 3);
	memset (field (&s, LUMP_TEXINFO, 2, offsetof (texinfo_t, texture)), 'z', 31);			// 31 characters and a NUL
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (memcmp (d.m.surfaces[0].c.name, long_name, 15) == 0 && (byte)d.m.surfaces[0].c.name[15] == FILL);
	TEST_CHECK (memcmp (d.m.surfaces[0].rname, long_name, 31) == 0 && (byte)d.m.surfaces[0].rname[31] == FILL);
	TEST_CHECK (memcmp (d.m.surfaces[1].c.name, "abc\0\0\0\0\0\0\0\0\0\0\0\0", 15) == 0 && (byte)d.m.surfaces[1].c.name[15] == FILL);
	TEST_CHECK (memcmp (d.m.surfaces[1].rname, "abc", 4) == 0 && d.m.surfaces[1].rname[30] == 0 && (byte)d.m.surfaces[1].rname[31] == FILL);
	TEST_CHECK (d.m.surfaces[2].c.name[14] == 'z' && d.m.surfaces[2].rname[30] == 'z' && (byte)d.m.surfaces[2].rname[31] == FILL);
	dec_free (&d);
	spec_free (&s);
}

// the model's bounds are one larger each way, whatever the numbers
static void test_model_bounds (void)
{
	spec_t	s;
	dec_t	d;

	Fake_Reset ();
	good (&s);
	setf (&s, LUMP_MODELS, 0, offsetof (dmodel_t, mins), -0.5f);
	setf (&s, LUMP_MODELS, 0, offsetof (dmodel_t, maxs) + 4, 0.25f);
	setf (&s, LUMP_MODELS, 0, offsetof (dmodel_t, maxs) + 8, -1.0f);
	setf (&s, LUMP_MODELS, 0, offsetof (dmodel_t, origin) + 8, -0.0f);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (d.m.models[0].mins[0] == -1.5f && d.m.models[0].maxs[1] == 1.25f && d.m.models[0].maxs[2] == 0);
	TEST_CHECK (float_bits (d.m.models[0].origin[2]) == float_bits (-0.0f));
	dec_free (&d);
	spec_free (&s);
}

// the visibility lump keeps its bytes, and the count and offsets up to the one that is refused are in native order
static void test_visibility_buffer (void)
{
	spec_t	s;
	dec_t	d;
	int		v;

	Fake_Reset ();
	good (&s);
	set32 (&s, LUMP_VISIBILITY, 12, 0, 99);			// the first offset of cluster 1: outside
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_VIS_OFFSET, "Map has a bad offset in its visibility lump");
	memcpy (&v, d.m.visibility, 4);
	TEST_CHECK (v == 2);
	memcpy (&v, d.m.visibility + 4, 4);
	TEST_CHECK (v == 20);
	memcpy (&v, d.m.visibility + 12, 4);
	TEST_CHECK (v == 99);							// the bad one is converted before it is checked
	TEST_CHECK (d.m.visibility[16] == 23 && d.m.visibility[20] == 0xaa && d.m.visibility[24] == FILL);	// the rest is the file's
	dec_free (&d);
	spec_free (&s);
}


// ---- the leafs ----

static void test_leaf_clusters (void)
{
	spec_t	s;
	dec_t	d;

	Fake_Reset ();
	// every leaf outside a cluster: 0 clusters
	good (&s);
	set16 (&s, LUMP_LEAFS, 1, LF_CLUS, 0xffff);
	set16 (&s, LUMP_LEAFS, 2, LF_CLUS, 0xffff);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (d.m.numclusters == 0);
	dec_free (&d);
	spec_free (&s);
	// the largest cluster 0: 1 cluster
	good (&s);
	set16 (&s, LUMP_LEAFS, 1, LF_CLUS, 0);
	set16 (&s, LUMP_LEAFS, 2, LF_CLUS, 0xffff);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (d.m.numclusters == 1);
	dec_free (&d);
	spec_free (&s);
	// with no visibility the clusters are not compared: the largest, 0x7fff
	good (&s);
	blob_set (&s, LUMP_VISIBILITY, "", 0);
	set16 (&s, LUMP_LEAFS, 2, LF_CLUS, 0x7fff);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (d.m.numclusters == 0x8000 && d.m.numvisibility == 0);
	dec_free (&d);
	spec_free (&s);
}

static void test_empty_leaf (void)
{
	spec_t	s;
	dec_t	d;

	Fake_Reset ();
	// the first leaf with no contents from leaf 1 on
	good (&s);
	set32 (&s, LUMP_LEAFS, 1, LF_CONT, 8);
	set32 (&s, LUMP_LEAFS, 2, LF_CONT, 0);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (d.m.emptyleaf == 2 && d.m.solidleaf == 0);
	dec_free (&d);
	spec_free (&s);
	// two empty leafs: the first (leaf 0 never counts)
	good (&s);
	set32 (&s, LUMP_LEAFS, 1, LF_CONT, 0);
	set32 (&s, LUMP_LEAFS, 2, LF_CONT, 0);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (d.m.emptyleaf == 1);
	dec_free (&d);
	spec_free (&s);
	// none: nothing is empty, and the counts the leafs set are kept
	good (&s);
	set32 (&s, LUMP_LEAFS, 1, LF_CONT, 8);
	set32 (&s, LUMP_LEAFS, 2, LF_CONT, 0x10);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_NO_EMPTY_LEAF, "Map does not have an empty leaf");
	TEST_CHECK (d.m.emptyleaf == -1 && d.m.solidleaf == 0 && d.m.numleafs == 3 && d.m.numclusters == 2);
	expect_stage (&d, 8, 2);
	dec_free (&d);
	spec_free (&s);
	// leaf 0 that is not solid: refused before the search, and solidleaf and emptyleaf are as they were
	good (&s);
	set32 (&s, LUMP_LEAFS, 0, LF_CONT, 0);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_LEAF0, "Map leaf 0 is not CONTENTS_SOLID");
	TEST_CHECK (d.m.emptyleaf == SENT && d.m.solidleaf == SENT && d.m.numleafs == 3 && d.m.numclusters == 2);
	dec_free (&d);
	spec_free (&s);
}

// ---- the node tree ----

// a chain of count nodes: node i has the child i + 1 and a leaf
static void chain_nodes (spec_t *s, int count)
{
	int		i;

	records (s, LUMP_NODES, count);
	for (i = 0; i < count; i++)
	{
		set32 (s, LUMP_NODES, i, offsetof (dnode_t, children), i + 1 < count ? (unsigned int)(i + 1) : 0xffffffffu);
		set32 (s, LUMP_NODES, i, offsetof (dnode_t, children) + 4, 0xffffffffu);
	}
}

static void tree_case (const spec_t *s, cmbcode_t code, const char *text)
{
	dec_t	d;

	dec_init (&d);
	decode_spec (&d, s);
	expect (&d, code, text);
	dec_free (&d);
}

static void test_tree (void)
{
	static const int	chains[] = { 2, 64, 2049 };
	spec_t				s;
	size_t				i;

	Fake_Reset ();
	for (i = 0; i < sizeof(chains) / sizeof(chains[0]); i++)
	{
		smallest (&s);
		chain_nodes (&s, chains[i]);
		tree_case (&s, CMB_OK, NULL);
		spec_free (&s);
	}
	// 2050 nodes in a chain: the last has 2049 above it
	smallest (&s);
	chain_nodes (&s, 2050);
	tree_case (&s, CMB_ERR_NODE_TREE, "Map nodes are not a tree");
	spec_free (&s);
	// a node with two parents: the message has the child's number
	smallest (&s);
	records (&s, LUMP_NODES, 3);
	set32 (&s, LUMP_NODES, 0, offsetof (dnode_t, children), 1);
	set32 (&s, LUMP_NODES, 0, offsetof (dnode_t, children) + 4, 2);
	set32 (&s, LUMP_NODES, 1, offsetof (dnode_t, children), 2);
	set32 (&s, LUMP_NODES, 1, offsetof (dnode_t, children) + 4, 0xffffffffu);
	set32 (&s, LUMP_NODES, 2, offsetof (dnode_t, children), 0xffffffffu);
	set32 (&s, LUMP_NODES, 2, offsetof (dnode_t, children) + 4, 0xffffffffu);
	tree_case (&s, CMB_ERR_NODE_PARENTS, "Map node 2 has two parents");
	spec_free (&s);
	// two nodes that are each other's child, no root
	smallest (&s);
	records (&s, LUMP_NODES, 2);
	set32 (&s, LUMP_NODES, 0, offsetof (dnode_t, children), 1);
	set32 (&s, LUMP_NODES, 0, offsetof (dnode_t, children) + 4, 0xffffffffu);
	set32 (&s, LUMP_NODES, 1, offsetof (dnode_t, children), 0);
	set32 (&s, LUMP_NODES, 1, offsetof (dnode_t, children) + 4, 0xffffffffu);
	tree_case (&s, CMB_ERR_NODE_TREE, "Map nodes are not a tree");
	spec_free (&s);
	// a node that is its own child
	smallest (&s);
	set32 (&s, LUMP_NODES, 0, offsetof (dnode_t, children), 0);
	tree_case (&s, CMB_ERR_NODE_TREE, "Map nodes are not a tree");
	spec_free (&s);
	// two separate trees
	smallest (&s);
	records (&s, LUMP_NODES, 2);
	set32 (&s, LUMP_NODES, 0, offsetof (dnode_t, children), 0xffffffffu);
	set32 (&s, LUMP_NODES, 0, offsetof (dnode_t, children) + 4, 0xffffffffu);
	set32 (&s, LUMP_NODES, 1, offsetof (dnode_t, children), 0xffffffffu);
	set32 (&s, LUMP_NODES, 1, offsetof (dnode_t, children) + 4, 0xffffffffu);
	tree_case (&s, CMB_OK, NULL);
	spec_free (&s);
}

// the scratch of the tree check is dirty from the last decode, and the verdicts are the same
static void test_scratch_reuse (void)
{
	spec_t	deep, flat, bad;
	dec_t	d;
	int		i;

	Fake_Reset ();
	smallest (&deep);
	chain_nodes (&deep, 2049);
	good (&flat);
	smallest (&bad);
	chain_nodes (&bad, 2050);
	dec_init (&d);
	for (i = 0; i < 2; i++)
	{
		decode_spec (&d, &deep);
		expect (&d, CMB_OK, NOFAULT);
		decode_spec (&d, &flat);
		expect (&d, CMB_OK, NOFAULT);
		decode_spec (&d, &bad);
		expect (&d, CMB_ERR_NODE_TREE, "Map nodes are not a tree");
		decode_spec (&d, &flat);
		expect (&d, CMB_OK, NOFAULT);
	}
	dec_free (&d);
	spec_free (&deep);
	spec_free (&flat);
	spec_free (&bad);
}

// a decode that is refused leaves what the caller had, and the next decode into the same arrays is whole
static void test_refused_then_good (void)
{
	spec_t	s, bad;
	dec_t	a, b;

	Fake_Reset ();
	good (&s);
	good (&bad);
	set32 (&bad, LUMP_NODES, 1, ND_PLANE, 99);
	dec_init (&a);
	decode_spec (&a, &s);
	dec_init (&b);
	decode_spec (&b, &bad);
	expect (&b, CMB_ERR_NODE_PLANE, "Map node 1 has a bad plane");
	decode_spec (&b, &s);
	expect (&b, CMB_OK, NOFAULT);
	TEST_CHECK (same_records (&a, &b));
	dec_free (&a);
	dec_free (&b);
	spec_free (&s);
	spec_free (&bad);
}

TEST_LIST = {
	{ "good_map", test_good_map },
	{ "smallest_map", test_smallest_map },
	{ "header_short", test_header_short },
	{ "header_only", test_header_only },
	{ "version", test_version },
	{ "ident_ignored", test_ident_ignored },
	{ "unaligned", test_unaligned },
	{ "lump_at_end", test_lump_at_end },
	{ "lump_outside", test_lump_outside },
	{ "lump_not_whole", test_lump_not_whole },
	{ "lump_empty", test_lump_empty },
	{ "lump_unread", test_lump_unread },
	{ "lump_overlap", test_lump_overlap },
	{ "order_lumps", test_order_lumps },
	{ "order_within", test_order_within },
	{ "counts", test_counts },
	{ "counts_visibility", test_counts_visibility },
	{ "counts_leafs", test_counts_leafs },
	{ "counts_nodes", test_counts_nodes },
	{ "counts_entities", test_counts_entities },
	{ "entities_nul", test_entities_nul },
	{ "fields", test_fields },
	{ "model_number", test_model_number },
	{ "no_areas", test_no_areas },
	{ "reads_16bit", test_reads_16bit },
	{ "leaf_brushes_unsigned", test_leaf_brushes_unsigned },
	{ "reads_32bit", test_reads_32bit },
	{ "float_bits", test_float_bits },
	{ "plane_signbits", test_plane_signbits },
	{ "plane_type", test_plane_type },
	{ "texture_names", test_texture_names },
	{ "model_bounds", test_model_bounds },
	{ "visibility_buffer", test_visibility_buffer },
	{ "leaf_clusters", test_leaf_clusters },
	{ "empty_leaf", test_empty_leaf },
	{ "tree", test_tree },
	{ "scratch_reuse", test_scratch_reuse },
	{ "refused_then_good", test_refused_then_good },
	{ NULL, NULL }
};
