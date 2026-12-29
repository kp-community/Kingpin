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
// unit tests of the collision map's decode (qcommon/cmbsp.c): map files built here byte by byte, IBSP and QBSP, damaged
// ones included, decoded into arrays that hold exactly what cmbsp.h says the file's facts make room for, each filled with a
// pattern, so a write past a count shows and AddressSanitizer sees one past the array; every file is a buffer of exactly its
// bytes. The expected values are written here by hand. "Untouched" is a count the caller set to 777 and the decode did not
// set.
//
// A decode returns the first fault in the order the lumps are read: texinfo, planes, brush sides, brushes, leaf brushes,
// area portals, areas, visibility, leafs, nodes, models, entities; a fault is a code and the message the engine prints.
//
// Partitions (what, class, representatives, case):
//
//   header      shorter than the header         0, 1, 4, 8, 159 bytes: SHORT, nothing read, untouched       header_short
//               the header alone                every lump empty: TEXINFO_NONE, untouched                  header_only
//               a version other than 38         37, 39, 0, -1, INT_MAX, INT_MIN: VERSION with the value     version
//               the identifier                  IBSP decodes; QBSP reads QBSP records (the IBSP ones are    ident
//                                               not whole); IBSQ, zeros, 0xff: IDENT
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
//   order       two lumps at fault              planes outside and a bad node plane; a bad area and a bad   order_lumps
//                                               portal number; entities outside and no models; no surfaces
//                                               and every later lump wrong: the lump read first
//               one lump at fault               a bad child in node 0, a bad plane in node 1; leaf brushes  order_within
//                                               1 and 2 bad;
//                                               a bad leaf and leaf 0 not solid; clusters over the
//                                               visibility and leaf 0 not solid; an area out of range and a
//                                               portal with a bad area; a bad child and not a tree: the
//                                               check that comes first, the record with the lower number
//   counts      each lump at 0, 1, and one past what Kingpin 1.21 takes (it loads: no lump has a limit of its
//               own); the models at their limit and one past it; the "no" and the "many" refusals, the count
//               set only when the refusal comes after it; the smallest map with the lump replaced           counts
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
//   leafs       clusters                         none: 0; the most, with no visibility: 2                      leaf_clusters
//               empty leaf                       the first from leaf 1; two; none (emptyleaf -1); leaf 0 not solid  empty_leaf
//   tree        chains                           2, 64, 2049, 2050 nodes, each as deep as it is long; a wide tree;
//                                                two parents (the child's number); a cycle; a node its own child;
//                                                a cycle no parent chain starts on, under a node; two trees   tree
//   QBSP        the records                      the good map's in QBSP records: the same records             qbsp_good
//               fields past 16 bits              plane, child, cluster, area, leaf brushes, brush side and
//                                                leaf brush numbers above 65,535 that pass; above INT_MAX (-1),
//                                                past the count and a cluster count past INT_MAX - 31 refused qbsp_fields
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
#define SREC(s, lump)	BSP_RecordSize ((s)->qbsp ? BSP_QBSP : BSP_IBSP, lump)		// in the spec's layout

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
	int		qbsp;			// the file is QBSP: its identifier, and the size of its widened records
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
	byte	*zero = calloc (1, (size_t)count * SREC (s, lump) + 1);

	TEST_ASSERT (zero != NULL);
	blob_set (s, lump, zero, count * SREC (s, lump));
	free (zero);
}

// a field of a record of a lump, in the bytes it will be read from
static byte *field (spec_t *s, int lump, int rec, int off)
{
	TEST_ASSERT ((rec + 1) * SREC (s, lump) <= s->lump[lump].len || SREC (s, lump) == 1);
	return s->lump[lump].b + rec * SREC (s, lump) + off;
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
	put32 (file, 0, s->qbsp ? 0x50534251u : 0x50534249u);		// "QBSP", "IBSP"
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

// ---- the arrays the decode writes: each exactly what the file's facts make room for, filled with a pattern ----

#define VIEWS	12
#define ARRAYS	(VIEWS + 1)		// and the node parents

typedef struct
{
	cmbmap_t		m;
	cmberror_t		err;
	cmbcode_t		code;
	mapsurface_t	nullsurface;
	int				cap[ARRAYS];	// the records each array holds, in the order of views ()
} dec_t;

static void *array (size_t bytes)
{
	void	*p = malloc (bytes ? bytes : 1);

	TEST_ASSERT (p != NULL);
	memset (p, FILL, bytes);
	return p;
}

static void dec_init (dec_t *d)
{
	memset (d, 0, sizeof(*d));
	d->m.nullsurface = &d->nullsurface;
	d->m.numtexinfo = d->m.numplanes = d->m.numbrushsides = d->m.numbrushes = d->m.numleafbrushes = SENT;
	d->m.numareaportals = d->m.numareas = d->m.numvisibility = d->m.numleafs = d->m.numclusters = SENT;
	d->m.numnodes = d->m.numcmodels = d->m.numentitychars = d->m.emptyleaf = d->m.solidleaf = d->m.depth = SENT;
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

// the records of a lump the decode may write: none for one that is not inside the file or not whole
static int lump_records (const bspinfo_t *info, int lump)
{
	const bsplump_t	*l = &info->lumps[lump];

	return l->inside && l->whole ? l->count : 0;
}

// an array that holds need records of size: the one there, or a new one (filled) when that holds fewer
static void *fit (void *p, int *cap, int need, size_t size)
{
	if (p && need <= *cap)
		return p;
	free (p);
	*cap = need;
	return array ((size_t)need * size);
}

// the arrays as cmbmap_t says, for a file of these facts (the arrays of an earlier decode when they hold enough)
static void dec_fit (dec_t *d, const bspinfo_t *info)
{
	int		vis = lump_records (info, LUMP_VISIBILITY), *c = d->cap;

	d->m.surfaces = fit (d->m.surfaces, &c[0], lump_records (info, LUMP_TEXINFO), sizeof(mapsurface_t));
	d->m.planes = fit (d->m.planes, &c[1], lump_records (info, LUMP_PLANES), sizeof(cplane_t));
	d->m.brushsides = fit (d->m.brushsides, &c[2], lump_records (info, LUMP_BRUSHSIDES), sizeof(cbrushside_t));
	d->m.brushes = fit (d->m.brushes, &c[3], lump_records (info, LUMP_BRUSHES), sizeof(cbrush_t));
	d->m.leafbrushes = fit (d->m.leafbrushes, &c[4], lump_records (info, LUMP_LEAFBRUSHES), sizeof(int));
	d->m.areaportals = fit (d->m.areaportals, &c[5], lump_records (info, LUMP_AREAPORTALS), sizeof(dareaportal_t));
	d->m.areas = fit (d->m.areas, &c[6], lump_records (info, LUMP_AREAS), sizeof(carea_t));
	d->m.visibility = fit (d->m.visibility, &c[7], vis < 4 ? 4 : vis, 1);
	d->m.leafs = fit (d->m.leafs, &c[8], lump_records (info, LUMP_LEAFS), sizeof(cleaf_t));
	d->m.nodes = fit (d->m.nodes, &c[9], lump_records (info, LUMP_NODES), sizeof(cnode_t));
	d->m.models = fit (d->m.models, &c[10], lump_records (info, LUMP_MODELS), sizeof(cmodel_t));
	d->m.entitystring = fit (d->m.entitystring, &c[11], lump_records (info, LUMP_ENTITIES) + 1, 1);
	d->m.nodeparents = fit (d->m.nodeparents, &c[12], lump_records (info, LUMP_NODES), sizeof(int));
}

// the decode of a file, with the facts the engine reads; the error starts as nonsense, so a code or text left unset shows
static void decode (dec_t *d, const byte *file, int length)
{
	bspinfo_t	info;

	BSP_ReadHeader (file, length, BSP_Layout (file, length), &info);
	dec_fit (d, &info);
	memset (&d->err, 0x55, sizeof(d->err));
	d->code = CMB_Decode (file, length, &info, &d->m, &d->err);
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

// the count of records written: 0 when the decode did not set the count
static int written (int n)
{
	return n == SENT ? 0 : n;
}

// the visibility lump's count word is written even for a lump of no bytes
static int visibility_written (int n)
{
	return n == SENT ? 0 : n < 4 ? 4 : n;
}

// the entity string and the NUL the decode puts after it
static int entities_written (int n)
{
	return n == SENT ? 0 : n + 1;
}

static void views (const dec_t *d, view_t v[VIEWS])
{
	const cmbmap_t	*m = &d->m;
	const int		*c = d->cap;
	const view_t	t[VIEWS] =
	{
		{ m->surfaces, sizeof(mapsurface_t), written (m->numtexinfo), c[0] },
		{ m->planes, sizeof(cplane_t), written (m->numplanes), c[1] },
		{ m->brushsides, sizeof(cbrushside_t), written (m->numbrushsides), c[2] },
		{ m->brushes, sizeof(cbrush_t), written (m->numbrushes), c[3] },
		{ m->leafbrushes, sizeof(int), written (m->numleafbrushes), c[4] },
		{ m->areaportals, sizeof(dareaportal_t), written (m->numareaportals), c[5] },
		{ m->areas, sizeof(carea_t), written (m->numareas), c[6] },
		{ m->visibility, 1, visibility_written (m->numvisibility), c[7] },
		{ m->leafs, sizeof(cleaf_t), written (m->numleafs), c[8] },
		{ m->nodes, sizeof(cnode_t), written (m->numnodes), c[9] },
		{ m->models, sizeof(cmodel_t), written (m->numcmodels), c[10] },
		{ m->entitystring, 1, entities_written (m->numentitychars), c[11] }
	};

	memcpy (v, t, sizeof(t));
}

// the bytes of an array past its first count records are as they were
static int rest_untouched (const view_t *v)
{
	const byte	*p = (const byte *)v->p + (size_t)v->count * v->size;
	size_t		i, n = v->count < v->max ? (size_t)(v->max - v->count) * v->size : 0;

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

	views (d, v);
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
	TEST_CHECK (memcmp (d.m.visibility, "\0\0\0\0", 4) == 0 && d.cap[7] == 4);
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

// the identifier chooses the layout: IBSP decodes; QBSP reads the IBSP records of the good map as QBSP records, and the
// brush sides (the first widened lump) are not whole; any other is refused after the version, before any lump
static void test_ident (void)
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
		if (i == 0)
		{
			expect (&d, CMB_OK, NOFAULT);
			expect_stage (&d, 12, 1);
		}
		else if (i == 1)
		{
			expect (&d, CMB_ERR_LUMP, "MOD_LoadBmodel: funny lump size");
			expect_stage (&d, stage_of (LUMP_BRUSHSIDES), 0);
		}
		else
		{
			expect (&d, CMB_ERR_IDENT, "Map is neither IBSP nor QBSP");
			expect_stage (&d, 0, 0);
		}
		TEST_MSG ("identifier %d", (int)i);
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

	views (a, x);
	views (b, y);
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
	// an area with bad area portals and a bad area portal number: the area portals are read first
	good (&s);
	set32 (&s, LUMP_AREAS, 1, offsetof (darea_t, firstareaportal), 5);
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
	// no surfaces, and everything after them wrong: the surfaces are read first
	good (&s);
	records (&s, LUMP_TEXINFO, 0);
	records (&s, LUMP_PLANES, 0);
	records (&s, LUMP_LEAFS, 0);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_TEXINFO_NONE, "Map with no surfaces");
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
	// a bad child in node 0, and a bad plane in node 1: node 0's child
	good (&s);
	set32 (&s, LUMP_NODES, 0, offsetof (dnode_t, children) + 4, 9);
	set32 (&s, LUMP_NODES, 1, offsetof (dnode_t, planenum), 99);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_NODE_CHILD, "Map node 0 has a bad child");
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
	{ LUMP_TEXINFO, MAX_MAP_TEXINFO + 1, CMB_OK, NULL, 1 },
	{ LUMP_PLANES, 0, CMB_ERR_PLANES_NONE, "Map with no planes", 0 },
	{ LUMP_PLANES, MAX_MAP_PLANES + 1, CMB_OK, NULL, 1 },
	{ LUMP_BRUSHSIDES, 0, CMB_OK, NULL, 1 },
	{ LUMP_BRUSHSIDES, MAX_MAP_BRUSHSIDES + 1, CMB_OK, NULL, 1 },
	// no brushes: the leaf brush that names brush 0 is not a brush
	{ LUMP_BRUSHES, 0, CMB_ERR_LEAFBRUSH_BRUSH, "Map leaf brush 0 is not a brush", 2 },
	{ LUMP_BRUSHES, MAX_MAP_BRUSHES + 1, CMB_OK, NULL, 1 },
	{ LUMP_LEAFBRUSHES, 0, CMB_ERR_LEAFBRUSHES_NONE, "Map with no planes", 0 },
	{ LUMP_LEAFBRUSHES, MAX_MAP_LEAFBRUSHES + 1, CMB_OK, NULL, 1 },
	{ LUMP_AREAPORTALS, 0, CMB_OK, NULL, 1 },
	{ LUMP_AREAPORTALS, MAX_MAP_AREAPORTALS + 1, CMB_OK, NULL, 1 },
	// no areas: the leaf in area 0 has a bad area
	{ LUMP_AREAS, 0, CMB_ERR_LEAF, "Map leaf 0 has a bad cluster, area or brushes", 2 },
	{ LUMP_AREAS, MAX_MAP_AREAS + 1, CMB_OK, NULL, 1 },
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

// the leafs: none, one (no empty leaf), as many as Kingpin 1.21 takes and one more. In a lump of zeroed records leaf 0 is
// not solid, so it is set.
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
		else
		{
			expect (&d, CMB_OK, NOFAULT);
			TEST_CHECK (d.m.numleafs == counts[i] && d.m.emptyleaf == 1 && d.m.numclusters == 1);		// all in cluster 0
		}
		dec_free (&d);
		spec_free (&s);
	}
}

// the depth of a heap of count nodes: the nodes of the path to the last one
static int heap_depth (int count)
{
	int		depth = 0;

	for ( ; count; count >>= 1)
		depth++;
	return depth;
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
		else
		{
			expect (&d, CMB_OK, NOFAULT);
			TEST_CHECK (d.m.numnodes == counts[i]);
			TEST_CHECK (d.m.depth == heap_depth (counts[i]));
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
		expect (&d, CMB_OK, NOFAULT);
		TEST_CHECK (d.m.entitystring[sizes[i]] == 0);
		TEST_CHECK (sizes[i] == 0 || (d.m.entitystring[0] == 'x' && d.m.entitystring[sizes[i] - 1] == 'x'));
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

// the names: 15 characters of the 16 for the collision name, 31 of 32 for the other, the last byte of each a NUL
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
	TEST_CHECK (memcmp (d.m.surfaces[0].c.name, long_name, 15) == 0 && (byte)d.m.surfaces[0].c.name[15] == 0);
	TEST_CHECK (memcmp (d.m.surfaces[0].rname, long_name, 31) == 0 && (byte)d.m.surfaces[0].rname[31] == 0);
	TEST_CHECK (memcmp (d.m.surfaces[1].c.name, "abc\0\0\0\0\0\0\0\0\0\0\0\0", 15) == 0 && (byte)d.m.surfaces[1].c.name[15] == 0);
	TEST_CHECK (memcmp (d.m.surfaces[1].rname, "abc", 4) == 0 && d.m.surfaces[1].rname[30] == 0 && (byte)d.m.surfaces[1].rname[31] == 0);
	TEST_CHECK (d.m.surfaces[2].c.name[14] == 'z' && d.m.surfaces[2].rname[30] == 'z' && (byte)d.m.surfaces[2].rname[31] == 0);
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
	TEST_CHECK (d.m.visibility[16] == 23 && d.m.visibility[20] == 0xaa);		// the rest is the file's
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
	// with no visibility a cluster is below the leaf count (3): the largest, 2
	good (&s);
	blob_set (&s, LUMP_VISIBILITY, "", 0);
	set16 (&s, LUMP_LEAFS, 2, LF_CLUS, 2);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_OK, NOFAULT);
	TEST_CHECK (d.m.numclusters == 3 && d.m.numvisibility == 0);
	dec_free (&d);
	spec_free (&s);
	// a cluster equal to the leaf count is refused (with visibility the bounds are the rows above)
	good (&s);
	blob_set (&s, LUMP_VISIBILITY, "", 0);
	set16 (&s, LUMP_LEAFS, 2, LF_CLUS, 3);
	dec_init (&d);
	decode_spec (&d, &s);
	expect (&d, CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes");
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

// the decode of the map, its verdict and (CMB_OK) the depth of its trees
static void tree_case (const spec_t *s, cmbcode_t code, const char *text, int depth)
{
	dec_t	d;

	dec_init (&d);
	decode_spec (&d, s);
	expect (&d, code, text);
	if (code == CMB_OK)
	{
		TEST_CHECK (d.m.depth == depth);
		TEST_MSG ("depth %d, wanted %d", d.m.depth, depth);
	}
	dec_free (&d);
}

// node i's children
static void node_children (spec_t *s, int i, unsigned int front, unsigned int back)
{
	set32 (s, LUMP_NODES, i, offsetof (dnode_t, children), front);
	set32 (s, LUMP_NODES, i, offsetof (dnode_t, children) + 4, back);
}

static void test_tree (void)
{
	static const int	chains[] = { 2, 64, 2049, 2050 };
	spec_t				s;
	size_t				i;

	Fake_Reset ();
	for (i = 0; i < sizeof(chains) / sizeof(chains[0]); i++)
	{
		smallest (&s);
		chain_nodes (&s, chains[i]);
		tree_case (&s, CMB_OK, NULL, chains[i]);
		spec_free (&s);
	}
	// a node with two parents: the message has the child's number
	smallest (&s);
	records (&s, LUMP_NODES, 3);
	node_children (&s, 0, 1, 2);
	node_children (&s, 1, 2, 0xffffffffu);
	node_children (&s, 2, 0xffffffffu, 0xffffffffu);
	tree_case (&s, CMB_ERR_NODE_PARENTS, "Map node 2 has two parents", 0);
	spec_free (&s);
	// two nodes that are each other's child, no root
	smallest (&s);
	records (&s, LUMP_NODES, 2);
	node_children (&s, 0, 1, 0xffffffffu);
	node_children (&s, 1, 0, 0xffffffffu);
	tree_case (&s, CMB_ERR_NODE_TREE, "Map nodes are not a tree", 0);
	spec_free (&s);
	// a node that is its own child
	smallest (&s);
	set32 (&s, LUMP_NODES, 0, offsetof (dnode_t, children), 0);
	tree_case (&s, CMB_ERR_NODE_TREE, "Map nodes are not a tree", 0);
	spec_free (&s);
	// a tree of nodes 0 and 1, and nodes 2 and 3 each other's child with node 4 under 3: every parent chain from 2, 3 or
	// 4 goes round the cycle without coming back to where it started
	smallest (&s);
	records (&s, LUMP_NODES, 5);
	node_children (&s, 0, 1, 0xffffffffu);
	node_children (&s, 1, 0xffffffffu, 0xffffffffu);
	node_children (&s, 2, 3, 0xffffffffu);
	node_children (&s, 3, 2, 4);
	node_children (&s, 4, 0xffffffffu, 0xffffffffu);
	tree_case (&s, CMB_ERR_NODE_TREE, "Map nodes are not a tree", 0);
	spec_free (&s);
	// two separate trees, one node and two: the deeper
	smallest (&s);
	records (&s, LUMP_NODES, 3);
	node_children (&s, 0, 0xffffffffu, 0xffffffffu);
	node_children (&s, 1, 0xffffffffu, 2);
	node_children (&s, 2, 0xffffffffu, 0xffffffffu);
	tree_case (&s, CMB_OK, NULL, 2);
	spec_free (&s);
	// child 1 before child 0 on the deep side, child 0 a node with child 1 a leaf: the walk comes back up each way
	smallest (&s);
	records (&s, LUMP_NODES, 5);
	node_children (&s, 0, 1, 2);
	node_children (&s, 1, 0xffffffffu, 0xffffffffu);
	node_children (&s, 2, 3, 0xffffffffu);
	node_children (&s, 3, 0xffffffffu, 4);
	node_children (&s, 4, 0xffffffffu, 0xffffffffu);
	tree_case (&s, CMB_OK, NULL, 4);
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
	chain_nodes (&deep, 2050);
	good (&flat);
	smallest (&bad);
	records (&bad, LUMP_NODES, 2);
	node_children (&bad, 0, 1, 0xffffffffu);
	node_children (&bad, 1, 0, 0xffffffffu);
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

// ---- QBSP ----

#define QBS_PLANE	offsetof (dqbrushside_t, planenum)
#define QBS_TEX		offsetof (dqbrushside_t, texinfo)
#define QLF_CONT	offsetof (dqleaf_t, contents)
#define QLF_CLUS	offsetof (dqleaf_t, cluster)
#define QLF_AREA	offsetof (dqleaf_t, area)
#define QLF_FIRST	offsetof (dqleaf_t, firstleafbrush)
#define QLF_NUM		offsetof (dqleaf_t, numleafbrushes)
#define QND_PLANE	offsetof (dqnode_t, planenum)
#define QND_CHILD	offsetof (dqnode_t, children)

// the good map as a QBSP file: its brush sides, leaf brushes, leafs and nodes in the wider records, the rest as they are
static void good_qbsp (spec_t *s)
{
	static const unsigned int	leaf[3][5] =		// contents, cluster, area, first and number of leaf brushes
	{
		{ CONTENTS_SOLID, 0xffffffffu, 0, 0, 0 }, { 0, 0, 1, 0, 2 }, { 0x40, 1, 1, 2, 1 }
	};
	int		i, j;

	good (s);
	s->qbsp = 1;
	records (s, LUMP_BRUSHSIDES, 3);
	for (i = 0; i < 3; i++)
	{
		set32 (s, LUMP_BRUSHSIDES, i, QBS_PLANE, (unsigned int)i);
		set32 (s, LUMP_BRUSHSIDES, i, QBS_TEX, i == 2 ? 0xffffffffu : (unsigned int)i);
	}
	records (s, LUMP_LEAFBRUSHES, 3);
	set32 (s, LUMP_LEAFBRUSHES, 1, 0, 1);
	set32 (s, LUMP_LEAFBRUSHES, 2, 0, 1);
	records (s, LUMP_LEAFS, 3);
	for (i = 0; i < 3; i++)
		for (j = 0; j < 5; j++)
			set32 (s, LUMP_LEAFS, i, j < 3 ? (int)(QLF_CONT + 4 * j) : (int)(QLF_FIRST + 4 * (j - 3)), leaf[i][j]);
	records (s, LUMP_NODES, 2);
	set32 (s, LUMP_NODES, 1, QND_PLANE, 1);
	set32 (s, LUMP_NODES, 0, QND_CHILD, 1);
	set32 (s, LUMP_NODES, 0, QND_CHILD + 4, 0xffffffffu);
	set32 (s, LUMP_NODES, 1, QND_CHILD, 0xfffffffeu);
	set32 (s, LUMP_NODES, 1, QND_CHILD + 4, 0xfffffffdu);
}

// the good map in QBSP records decodes to the records of the good map in IBSP ones
static void test_qbsp_good (void)
{
	spec_t	ib, qb;
	dec_t	a, b;

	Fake_Reset ();
	good (&ib);
	good_qbsp (&qb);
	dec_init (&a);
	decode_spec (&a, &ib);
	dec_init (&b);
	decode_spec (&b, &qb);
	expect (&b, CMB_OK, NOFAULT);
	expect_stage (&b, 12, 1);
	TEST_CHECK (same_records (&a, &b));
	check_brushes (&b.m);
	check_leafs_nodes (&b.m);
	dec_free (&a);
	dec_free (&b);
	spec_free (&ib);
	spec_free (&qb);
}

// QBSP fields past 16 bits: each number above 65,535 that is inside its count passes; one above INT_MAX reads as -1 and is
// refused, as is one past the count; a cluster whose count would pass INT_MAX - 31 is refused, and with no visibility
// so is one at or above the leaf count (70,003)
static const mut_t qmuts[] =
{
	M32(LUMP_BRUSHSIDES, 1, QBS_PLANE, 70000) PASS(0),
	M32(LUMP_BRUSHSIDES, 1, QBS_PLANE, 70001) FAIL(CMB_ERR_BRUSHSIDE_PLANE, "Map brush side 1 has a bad plane", 1),
	M32(LUMP_BRUSHSIDES, 1, QBS_PLANE, 0x80000000u) FAIL(CMB_ERR_BRUSHSIDE_PLANE, "Map brush side 1 has a bad plane", 1),
	M32(LUMP_BRUSHSIDES, 1, QBS_TEX, 0x80000000u) PASS(0),
	M32(LUMP_LEAFBRUSHES, 1, 0, 70000) PASS(0),
	M32(LUMP_LEAFBRUSHES, 1, 0, 70001) FAIL(CMB_ERR_LEAFBRUSH_BRUSH, "Map leaf brush 1 is not a brush", 1),
	M32(LUMP_LEAFBRUSHES, 1, 0, 0xffffffffu) FAIL(CMB_ERR_LEAFBRUSH_BRUSH, "Map leaf brush 1 is not a brush", 1),
	M32(LUMP_LEAFS, 2, QLF_CLUS, 70000) PASS(0),
	M32(LUMP_LEAFS, 2, QLF_CLUS, 70002) PASS(0),
	M32(LUMP_LEAFS, 2, QLF_CLUS, 70003) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M32(LUMP_LEAFS, 2, QLF_CLUS, INT_MAX - 32) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M32(LUMP_LEAFS, 2, QLF_CLUS, INT_MAX - 31) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M32(LUMP_LEAFS, 2, QLF_CLUS, INT_MAX) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M32(LUMP_LEAFS, 2, QLF_CLUS, 0xfffffffeu) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M32(LUMP_LEAFS, 2, QLF_AREA, 70000) PASS(0),
	M32(LUMP_LEAFS, 2, QLF_AREA, 70001) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M32x2(LUMP_LEAFS, 2, QLF_FIRST, 70000, QLF_NUM, 1) PASS(0),
	M32x2(LUMP_LEAFS, 2, QLF_FIRST, 1, QLF_NUM, 70000) PASS(0),
	M32x2(LUMP_LEAFS, 2, QLF_FIRST, 70000, QLF_NUM, 2) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M32x2(LUMP_LEAFS, 2, QLF_FIRST, 0xffffffffu, QLF_NUM, 1) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M32x2(LUMP_LEAFS, 2, QLF_FIRST, 0, QLF_NUM, 0x80000000u) FAIL(CMB_ERR_LEAF, "Map leaf 2 has a bad cluster, area or brushes", 2),
	M32(LUMP_NODES, 1, QND_PLANE, 70000) PASS(0),
	M32(LUMP_NODES, 1, QND_PLANE, 70001) FAIL(CMB_ERR_NODE_PLANE, "Map node 1 has a bad plane", 1),
	M32(LUMP_NODES, 1, QND_CHILD, (unsigned int)-70003) PASS(0),
	M32(LUMP_NODES, 1, QND_CHILD, (unsigned int)-70004) FAIL(CMB_ERR_NODE_CHILD, "Map node 1 has a bad child", 1)
};

// the good QBSP map with 70,001 planes, brushes, leaf brushes, leafs and areas, and no visibility (its clusters are not
// compared with one): numbers above 65,535 are inside their counts
static void qbsp_wide (spec_t *s)
{
	good_qbsp (s);
	records (s, LUMP_PLANES, 70001);
	records (s, LUMP_BRUSHES, 70001);
	records (s, LUMP_AREAS, 70001);
	blob_set (s, LUMP_VISIBILITY, "", 0);
	records (s, LUMP_LEAFBRUSHES, 70001);
	set32 (s, LUMP_LEAFBRUSHES, 1, 0, 1);
	set32 (s, LUMP_LEAFBRUSHES, 2, 0, 1);
	records (s, LUMP_LEAFS, 70003);
	set32 (s, LUMP_LEAFS, 0, QLF_CONT, CONTENTS_SOLID);
	set32 (s, LUMP_LEAFS, 0, QLF_CLUS, 0xffffffffu);
	set32 (s, LUMP_LEAFS, 2, QLF_CONT, 0x40);
	set32 (s, LUMP_LEAFS, 2, QLF_CLUS, 1);
	set32 (s, LUMP_LEAFS, 2, QLF_NUM, 1);
}

static void test_qbsp_fields (void)
{
	size_t	i;

	Fake_Reset ();
	for (i = 0; i < sizeof(qmuts) / sizeof(qmuts[0]); i++)
	{
		const mut_t	*r = &qmuts[i];
		spec_t		s;
		dec_t		d;

		qbsp_wide (&s);
		set32 (&s, r->lump, r->rec, r->off, r->value);
		if (r->off2 >= 0)
			set32 (&s, r->lump, r->rec, r->off2, r->value2);
		dec_init (&d);
		decode_spec (&d, &s);
		expect (&d, r->code, r->text);
		TEST_MSG ("row %d (lump %d, record %d, offset %d, value 0x%x)", (int)i, r->lump, r->rec, r->off, r->value);
		expect_rest_untouched (&d);
		if (r->code == CMB_OK && r->lump == LUMP_LEAFS && r->off == QLF_CLUS)
			TEST_CHECK (d.m.numclusters == (int)r->value + 1);
		dec_free (&d);
		spec_free (&s);
	}
}

TEST_LIST = {
	{ "good_map", test_good_map },
	{ "smallest_map", test_smallest_map },
	{ "header_short", test_header_short },
	{ "header_only", test_header_only },
	{ "version", test_version },
	{ "ident", test_ident },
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
	{ "qbsp_good", test_qbsp_good },
	{ "qbsp_fields", test_qbsp_fields },
	{ NULL, NULL }
};
