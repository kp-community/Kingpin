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
#include <string.h>

#include "../game/q_shared.h"
#include "bsplump.h"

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

int BSP_RecordSize (bsplayout_t layout, int lump)
{
	assert (layout == BSP_IBSP || layout == BSP_QBSP);
	assert (lump >= 0 && lump < HEADER_LUMPS);
	return record_size[layout][lump];
}

qboolean BSP_CountFits (int count, int memsize)
{
	assert (count >= 0 && memsize > 0);
	return count <= INT_MAX / memsize;
}

// the facts of the lump whose header entry is at p, in a file of length bytes (no addition that can overflow)
static void ReadLump (const byte *p, int length, int size, bsplump_t *l)
{
	l->fileofs = BSP_Int (p);
	l->filelen = BSP_Int (p + 4);
	l->size = size;
	l->inside = l->fileofs >= 0 && l->filelen >= 0 && l->fileofs <= length - l->filelen;
	l->whole = l->filelen >= 0 && l->filelen % size == 0;
	l->count = l->filelen >= 0 ? l->filelen / size : 0;
}

int BSP_ReadHeader (const void *data, int length, bsplayout_t layout, bspinfo_t *out)
{
	const byte	*p = data;
	int			i;

	assert (out);
	assert (layout == BSP_IBSP || layout == BSP_QBSP);
	memset (out, 0, sizeof(*out));
	if (length < (int)sizeof(dheader_t))
		return BSP_ERR_SHORT;

	out->ident = BSP_Int (p);
	out->version = BSP_Int (p + 4);
	out->layout = layout;
	for (i = 0; i < HEADER_LUMPS; i++)
		ReadLump (p + 8 + i * (int)sizeof(lump_t), length, record_size[layout][i], &out->lumps[i]);
	return 0;
}
