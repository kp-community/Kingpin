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
// bsplump.c: the header and the lump table of a map file (see bsplump.h)
#include <assert.h>
#include <limits.h>
#include <stddef.h>
#include <string.h>

#include "../game/q_shared.h"
#include "bsplump.h"

#define QBSPHEADER	(('P'<<24)+('S'<<16)+('B'<<8)+'Q')		// little-endian "QBSP"
#define BSPX_ENTRY	(BSPX_NAMELEN + 8)						// a BSPX directory entry: the name, the offset and the length

// the size of one record of each lump in each layout; the lumps of bytes are 1
static const int record_size[2][HEADER_LUMPS] =
{
	[BSP_IBSP] =
	{
		[LUMP_ENTITIES] = 1, [LUMP_PLANES] = sizeof(dplane_t), [LUMP_VERTEXES] = sizeof(dvertex_t), [LUMP_VISIBILITY] = 1,
		[LUMP_NODES] = sizeof(dnode_t), [LUMP_TEXINFO] = sizeof(texinfo_t), [LUMP_FACES] = sizeof(dface_t),
		[LUMP_LIGHTING] = 1, [LUMP_LEAFS] = sizeof(dleaf_t), [LUMP_LEAFFACES] = sizeof(unsigned short),
		[LUMP_LEAFBRUSHES] = sizeof(unsigned short), [LUMP_EDGES] = sizeof(dedge_t), [LUMP_SURFEDGES] = sizeof(int),
		[LUMP_MODELS] = sizeof(dmodel_t), [LUMP_BRUSHES] = sizeof(dbrush_t), [LUMP_BRUSHSIDES] = sizeof(dbrushside_t),
		[LUMP_POP] = 1, [LUMP_AREAS] = sizeof(darea_t), [LUMP_AREAPORTALS] = sizeof(dareaportal_t)
	},
	[BSP_QBSP] =
	{
		[LUMP_ENTITIES] = 1, [LUMP_PLANES] = sizeof(dplane_t), [LUMP_VERTEXES] = sizeof(dvertex_t), [LUMP_VISIBILITY] = 1,
		[LUMP_NODES] = sizeof(dqnode_t), [LUMP_TEXINFO] = sizeof(texinfo_t), [LUMP_FACES] = sizeof(dqface_t),
		[LUMP_LIGHTING] = 1, [LUMP_LEAFS] = sizeof(dqleaf_t), [LUMP_LEAFFACES] = sizeof(unsigned int),
		[LUMP_LEAFBRUSHES] = sizeof(unsigned int), [LUMP_EDGES] = sizeof(dqedge_t), [LUMP_SURFEDGES] = sizeof(int),
		[LUMP_MODELS] = sizeof(dmodel_t), [LUMP_BRUSHES] = sizeof(dbrush_t), [LUMP_BRUSHSIDES] = sizeof(dqbrushside_t),
		[LUMP_POP] = 1, [LUMP_AREAS] = sizeof(darea_t), [LUMP_AREAPORTALS] = sizeof(dareaportal_t)
	}
};

// the most of each lump a client that joins with protocol 32 can load: records, or bytes for the lumps of bytes; no
// limit on the lump no loader reads. The collision loader adds the box hull (CM_InitBoxHull) after the map's own records
// and drops a map that leaves it no room: 6 nodes, 1 leaf, 1 leaf brush, 1 brush and 6 brush sides. The models are
// numbered in a byte (MAX_MODELS) and the world is model 1. The clients read a leaf's face number as a signed 16-bit
// value, so at most 32768 faces; Kingpin 1.21's renderer reads leaf-face and plane numbers as signed 16-bit values too,
// so at most 32767 of each. The lighting is at most 4 * MAX_MAP_LIGHTING bytes, the area portals at most MAX_MAP_AREAS.
static const int original_limit[HEADER_LUMPS] =
{
	[LUMP_ENTITIES] = MAX_MAP_ENTSTRING, [LUMP_PLANES] = 32767, [LUMP_VERTEXES] = MAX_MAP_VERTS,
	[LUMP_VISIBILITY] = MAX_MAP_VISIBILITY, [LUMP_NODES] = MAX_MAP_NODES - 6, [LUMP_TEXINFO] = MAX_MAP_TEXINFO,
	[LUMP_FACES] = 32768, [LUMP_LIGHTING] = 4 * MAX_MAP_LIGHTING, [LUMP_LEAFS] = MAX_MAP_LEAFS - 1,
	[LUMP_LEAFFACES] = 32767, [LUMP_LEAFBRUSHES] = MAX_MAP_LEAFBRUSHES - 1, [LUMP_EDGES] = MAX_MAP_EDGES,
	[LUMP_SURFEDGES] = MAX_MAP_SURFEDGES - 1, [LUMP_MODELS] = MAX_MODELS - 1, [LUMP_BRUSHES] = MAX_MAP_BRUSHES - 1,
	[LUMP_BRUSHSIDES] = MAX_MAP_BRUSHSIDES - 6, [LUMP_POP] = INT_MAX, [LUMP_AREAS] = MAX_MAP_AREAS,
	[LUMP_AREAPORTALS] = MAX_MAP_AREAS
};

// The original game's lightmap page and light block: its renderer stops on a lightmap 128 luxels or more wide, or more
// than 128 high (a page is 128 by 128, and a lightmap is placed wholly inside one with a column to spare), or of more
// luxels than its light block holds (34 * 34 * 3 floats, 16 bytes a luxel).
#define ORIGINAL_LM_WIDTH	128
#define ORIGINAL_LM_HEIGHT	128
#define ORIGINAL_LM_LUXELS	(34 * 34 * 3 * 4 >> 4)

// the record sizes of a layout: a file of an unknown layout has the IBSP ones
static const int *RecordSizes (bsplayout_t layout)
{
	assert (layout == BSP_IBSP || layout == BSP_QBSP || layout == BSP_UNKNOWN);
	return record_size[layout == BSP_QBSP ? BSP_QBSP : BSP_IBSP];
}

int BSP_RecordSize (bsplayout_t layout, int lump)
{
	assert (lump >= 0 && lump < HEADER_LUMPS);
	return RecordSizes (layout)[lump];
}

qboolean BSP_CountFits (int count, int memsize)
{
	assert (count >= 0 && memsize > 0);
	return count <= INT_MAX / memsize;
}

// whether ofs and len name bytes of a file of length bytes (no addition that can overflow)
static qboolean Inside (int ofs, int len, int length)
{
	return ofs >= 0 && len >= 0 && ofs <= length - len;
}

// the facts of the lump whose header entry is at p, in a file of length bytes
static void ReadLump (const byte *p, int length, int size, bsplump_t *l)
{
	l->fileofs = BSP_Int (p);
	l->filelen = BSP_Int (p + 4);
	l->size = size;
	l->inside = Inside (l->fileofs, l->filelen, length);
	l->whole = l->filelen >= 0 && l->filelen % size == 0;
	l->count = l->filelen >= 0 ? l->filelen / size : 0;
}

int BSP_ReadHeader (const void *data, int length, bsplayout_t layout, bspinfo_t *out)
{
	const byte	*p = data;
	const int	*size = RecordSizes (layout);
	int			i;

	assert (out);
	memset (out, 0, sizeof(*out));
	if (length < (int)sizeof(dheader_t))
		return BSP_ERR_SHORT;

	out->ident = BSP_Int (p);
	out->version = BSP_Int (p + 4);
	out->layout = layout;
	for (i = 0; i < HEADER_LUMPS; i++)
		ReadLump (p + 8 + i * (int)sizeof(lump_t), length, size[i], &out->lumps[i]);
	return 0;
}

bsplayout_t BSP_Layout (const void *data, int length)
{
	int		ident;

	if (length < 4)
		return BSP_UNKNOWN;
	ident = BSP_Int (data);
	if (ident == IDBSPHEADER)
		return BSP_IBSP;
	if (ident == QBSPHEADER)
		return BSP_QBSP;
	return BSP_UNKNOWN;
}

/*
==============================================================================

The records of the widened lumps

==============================================================================
*/

// the first byte of record i of a lump
static const byte *Record (const bspinfo_t *info, const void *data, int lump, int i)
{
	const bsplump_t	*l = &info->lumps[lump];

	assert (l->inside && l->whole && i >= 0 && i < l->count);
	return (const byte *)data + l->fileofs + (ptrdiff_t)i * l->size;
}

// an unsigned field: 16 bits in IBSP; 32 bits in QBSP, read as -1 above INT_MAX
static int Unsigned (const byte *p, qboolean wide)
{
	unsigned int	v = wide ? BSP_UInt (p) : BSP_UShort (p);

	return v > INT_MAX ? -1 : (int)v;
}

// a box: three minima then three maxima, 16-bit integers in IBSP and floats in QBSP
static void ReadBounds (const byte *p, qboolean wide, float *mins, float *maxs)
{
	int		j;

	for (j = 0; j < 3; j++)
	{
		mins[j] = wide ? BSP_Float (p + 4 * j) : (float)BSP_Short (p + 2 * j);
		maxs[j] = wide ? BSP_Float (p + 12 + 4 * j) : (float)BSP_Short (p + 6 + 2 * j);
	}
}

void BSP_Node (const bspinfo_t *info, const void *data, int i, bspnode_t *out)
{
	const byte	*in = Record (info, data, LUMP_NODES, i);

	out->planenum = BSP_Int (in + offsetof (dnode_t, planenum));
	out->children[0] = BSP_Int (in + offsetof (dnode_t, children));
	out->children[1] = BSP_Int (in + offsetof (dnode_t, children) + sizeof(int));
	if (info->layout == BSP_QBSP)
	{
		ReadBounds (in + offsetof (dqnode_t, mins), true, out->mins, out->maxs);
		out->firstface = Unsigned (in + offsetof (dqnode_t, firstface), true);
		out->numfaces = Unsigned (in + offsetof (dqnode_t, numfaces), true);
		return;
	}
	ReadBounds (in + offsetof (dnode_t, mins), false, out->mins, out->maxs);
	out->firstface = Unsigned (in + offsetof (dnode_t, firstface), false);
	out->numfaces = Unsigned (in + offsetof (dnode_t, numfaces), false);
}

void BSP_Leaf (const bspinfo_t *info, const void *data, int i, bspleaf_t *out)
{
	const byte	*in = Record (info, data, LUMP_LEAFS, i);

	out->contents = BSP_Int (in + offsetof (dleaf_t, contents));
	if (info->layout == BSP_QBSP)
	{
		out->cluster = BSP_Int (in + offsetof (dqleaf_t, cluster));
		out->area = BSP_Int (in + offsetof (dqleaf_t, area));
		ReadBounds (in + offsetof (dqleaf_t, mins), true, out->mins, out->maxs);
		out->firstleafface = Unsigned (in + offsetof (dqleaf_t, firstleafface), true);
		out->numleaffaces = Unsigned (in + offsetof (dqleaf_t, numleaffaces), true);
		out->firstleafbrush = Unsigned (in + offsetof (dqleaf_t, firstleafbrush), true);
		out->numleafbrushes = Unsigned (in + offsetof (dqleaf_t, numleafbrushes), true);
		return;
	}
	out->cluster = BSP_Short (in + offsetof (dleaf_t, cluster));
	out->area = BSP_Short (in + offsetof (dleaf_t, area));
	ReadBounds (in + offsetof (dleaf_t, mins), false, out->mins, out->maxs);
	out->firstleafface = Unsigned (in + offsetof (dleaf_t, firstleafface), false);
	out->numleaffaces = Unsigned (in + offsetof (dleaf_t, numleaffaces), false);
	out->firstleafbrush = Unsigned (in + offsetof (dleaf_t, firstleafbrush), false);
	out->numleafbrushes = Unsigned (in + offsetof (dleaf_t, numleafbrushes), false);
}

void BSP_Face (const bspinfo_t *info, const void *data, int i, bspface_t *out)
{
	const byte	*in = Record (info, data, LUMP_FACES, i);

	if (info->layout == BSP_QBSP)
	{
		out->planenum = Unsigned (in + offsetof (dqface_t, planenum), true);
		out->side = BSP_Int (in + offsetof (dqface_t, side));
		out->firstedge = BSP_Int (in + offsetof (dqface_t, firstedge));
		out->numedges = BSP_Int (in + offsetof (dqface_t, numedges));
		out->texinfo = BSP_Int (in + offsetof (dqface_t, texinfo));
		memcpy (out->styles, in + offsetof (dqface_t, styles), MAXLIGHTMAPS);
		out->lightofs = BSP_Int (in + offsetof (dqface_t, lightofs));
		return;
	}
	out->planenum = Unsigned (in + offsetof (dface_t, planenum), false);
	out->side = BSP_Short (in + offsetof (dface_t, side));
	out->firstedge = BSP_Int (in + offsetof (dface_t, firstedge));
	out->numedges = BSP_Short (in + offsetof (dface_t, numedges));
	out->texinfo = BSP_Short (in + offsetof (dface_t, texinfo));
	memcpy (out->styles, in + offsetof (dface_t, styles), MAXLIGHTMAPS);
	out->lightofs = BSP_Int (in + offsetof (dface_t, lightofs));
}

void BSP_Edge (const bspinfo_t *info, const void *data, int i, bspedge_t *out)
{
	const byte	*in = Record (info, data, LUMP_EDGES, i);
	qboolean	wide = info->layout == BSP_QBSP;

	out->v[0] = Unsigned (in, wide);
	out->v[1] = Unsigned (in + (wide ? sizeof(unsigned int) : sizeof(unsigned short)), wide);
}

void BSP_BrushSide (const bspinfo_t *info, const void *data, int i, bspbrushside_t *out)
{
	const byte	*in = Record (info, data, LUMP_BRUSHSIDES, i);

	if (info->layout == BSP_QBSP)
	{
		out->planenum = Unsigned (in + offsetof (dqbrushside_t, planenum), true);
		out->texinfo = BSP_Int (in + offsetof (dqbrushside_t, texinfo));
		return;
	}
	out->planenum = Unsigned (in + offsetof (dbrushside_t, planenum), false);
	out->texinfo = BSP_Short (in + offsetof (dbrushside_t, texinfo));
}

int BSP_LeafFace (const bspinfo_t *info, const void *data, int i)
{
	return Unsigned (Record (info, data, LUMP_LEAFFACES, i), info->layout == BSP_QBSP);
}

int BSP_LeafBrush (const bspinfo_t *info, const void *data, int i)
{
	return Unsigned (Record (info, data, LUMP_LEAFBRUSHES, i), info->layout == BSP_QBSP);
}

/*
==============================================================================

The BSPX directory

==============================================================================
*/

// where the directory would start: the end of the lump that ends last (the header's end at least), rounded up to 4
static int BspxStart (const bspinfo_t *info)
{
	int		i, end = (int)sizeof(dheader_t);

	for (i = 0; i < HEADER_LUMPS; i++)
	{
		const bsplump_t	*l = &info->lumps[i];

		if (l->inside && l->fileofs > end - l->filelen)
			end = l->fileofs + l->filelen;
	}
	return end;
}

// The entry count of the directory, and in *at where its first entry starts: 0 when the file holds no directory,
// BSP_ERR_BSPX when it starts one that does not lie in the file (no count, or more entries than the bytes after it
// hold)
static int BspxDirectory (const byte *p, int length, const bspinfo_t *info, int *at)
{
	int		pad, count;

	*at = BspxStart (info);
	pad = -*at & 3;
	if (length - *at < pad + 4 || memcmp (p + *at + pad, "BSPX", 4))
		return 0;
	*at += pad + 4;
	if (length - *at < 4)
		return BSP_ERR_BSPX;
	count = BSP_Int (p + *at);
	*at += 4;
	if (count < 0 || count > (length - *at) / BSPX_ENTRY)
		return BSP_ERR_BSPX;
	return count;
}

// the directory entry at p, in a file of length bytes
static void BspxEntry (const byte *p, int length, bspxlump_t *out)
{
	memcpy (out->name, p, BSPX_NAMELEN);
	out->name[BSPX_NAMELEN] = 0;
	out->fileofs = BSP_Int (p + BSPX_NAMELEN);
	out->filelen = BSP_Int (p + BSPX_NAMELEN + 4);
	out->inside = Inside (out->fileofs, out->filelen, length);
}

int BSP_ReadBspx (const void *data, int length, const bspinfo_t *info, bspxlump_t *out, int max)
{
	const byte	*p = data;
	int			at, count, i;

	assert (info && max >= 0 && (out || !max));
	count = BspxDirectory (p, length, info, &at);
	for (i = 0; i < count && i < max; i++, at += BSPX_ENTRY)
		BspxEntry (p + at, length, &out[i]);
	return count;
}

int BSP_FindBspx (const void *data, int length, const bspinfo_t *info, const char *name, bspxlump_t *out)
{
	const byte	*p = data;
	byte		key[BSPX_NAMELEN] = {0};		// the name as an entry holds it: zero bytes after it
	int			at, count, i;

	assert (info && name && out);
	for (i = 0; i < BSPX_NAMELEN && name[i]; i++)
		key[i] = (byte)name[i];
	assert (!name[i]);
	count = BspxDirectory (p, length, info, &at);
	for (i = 0; i < count; i++, at += BSPX_ENTRY)
	{
		if (!memcmp (p + at, key, BSPX_NAMELEN))
		{
			BspxEntry (p + at, length, out);
			return 1;
		}
	}
	return count < 0 ? count : 0;
}

qboolean BSP_FitsOriginal (const bspinfo_t *info)
{
	int		i;

	if (info->layout != BSP_IBSP)
		return false;
	for (i = 0; i < HEADER_LUMPS; i++)
		if (info->lumps[i].count > original_limit[i] || (i != LUMP_POP && !(info->lumps[i].inside && info->lumps[i].whole)))
			return false;
	return true;
}

// the extents of a face on the texture axes of its texinfo record, from its vertexes; false when an index the face
// leads to is outside its lump, or the face has no extents
static qboolean FaceExtents (const bspinfo_t *info, const void *data, const bspface_t *face, const byte *texinfo,
	int extents[2])
{
	bspedge_t		edge;
	bspaxis_t		axis[2] = {{0}};
	float			vecs[2][4], position[3];
	const byte		*vertex;
	int				texturemins, j, k, n, e, edgeNum, v;

	for (k = 0; k < 2; k++)
		for (n = 0; n < 4; n++)
			vecs[k][n] = BSP_Float (texinfo + offsetof (texinfo_t, vecs) + (k * 4 + n) * sizeof(float));
	if (face->firstedge < 0 || face->numedges <= 0 || face->firstedge > info->lumps[LUMP_SURFEDGES].count - face->numedges)
		return false;
	for (j = 0; j < face->numedges; j++)
	{
		e = BSP_Int (Record (info, data, LUMP_SURFEDGES, face->firstedge + j));
		if (e == INT_MIN)
			return false;
		edgeNum = e >= 0 ? e : -e;
		if (edgeNum >= info->lumps[LUMP_EDGES].count)
			return false;
		BSP_Edge (info, data, edgeNum, &edge);
		v = edge.v[e < 0];
		if (v < 0 || v >= info->lumps[LUMP_VERTEXES].count)
			return false;
		vertex = Record (info, data, LUMP_VERTEXES, v);
		for (n = 0; n < 3; n++)
			position[n] = BSP_Float (vertex + n * sizeof(float));
		for (k = 0; k < 2; k++)
			BSP_AxisAdd (&axis[k], BSP_TexCoord (position, vecs[k]), j == 0);
	}
	for (k = 0; k < 2; k++)
		if (!BSP_AxisExtents (&axis[k], &texturemins, &extents[k]))
			return false;
	return true;
}

// whether face i of the file has extents and a lightmap the original game takes; a face without a lightmap does
static qboolean FaceLightmapFits (const bspinfo_t *info, const void *data, int i)
{
	bspface_t		face;
	const byte		*texinfo;
	int				extents[2], w, h;

	BSP_Face (info, data, i, &face);
	if (face.texinfo < 0 || face.texinfo >= info->lumps[LUMP_TEXINFO].count)
		return false;
	texinfo = Record (info, data, LUMP_TEXINFO, face.texinfo);
	if (BSP_Int (texinfo + offsetof (texinfo_t, flags)) & (SURF_SKY | SURF_WARP))
		return true;
	if (!FaceExtents (info, data, &face, texinfo, extents))
		return false;
	w = (extents[0] >> 4) + 1;
	h = (extents[1] >> 4) + 1;
	return w < ORIGINAL_LM_WIDTH && h <= ORIGINAL_LM_HEIGHT && w * h <= ORIGINAL_LM_LUXELS;
}

qboolean BSP_LightmapsFitOriginal (const bspinfo_t *info, const void *data)
{
	int		i;

	for (i = 0; i < info->lumps[LUMP_FACES].count; i++)
		if (!FaceLightmapFits (info, data, i))
			return false;
	return true;
}
