/*
Copyright (C) 1997-2001 Id Software, Inc.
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
// cmbsp.c: a map file decoded into the collision map's records (see cmbsp.h): no files, no variables, no allocation and
// no state; the records go into the arrays the caller supplies
#include <assert.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../game/q_shared.h"
#include "bsplump.h"
#include "cmbsp.h"

/*
=================
CMB_Fail

Records a refusal: the code and the message the engine prints. Returns the code.
=================
*/
static cmbcode_t CMB_Fail (cmberror_t *err, cmbcode_t code, const char *fmt, ...) KP_PRINTF (3, 4);

static cmbcode_t CMB_Fail (cmberror_t *err, cmbcode_t code, const char *fmt, ...)
{
	va_list		args;

	err->code = code;
	err->value = 0;
	va_start (args, fmt);
	vsnprintf (err->text, sizeof (err->text), fmt, args);
	va_end (args);
	return code;
}

// A refusal of the header: the caller's message names the file, so there is no text here
static cmbcode_t CMB_FailHeader (cmberror_t *err, cmbcode_t code, int value)
{
	err->code = code;
	err->value = value;
	err->text[0] = 0;
	return code;
}

/*
=================
CMB_Lump

The records of a lump: the lump must be inside the map file and a whole number of records (bsplump.c says whether it is).
NULL, with the refusal in err, when it is not.
=================
*/
static const byte *CMB_Lump (const byte *data, const bsplump_t *l, int *count, cmberror_t *err)
{
	if (!l->inside || !l->whole)
	{
		CMB_Fail (err, CMB_ERR_LUMP, "MOD_LoadBmodel: funny lump size");
		return NULL;
	}
	*count = l->count;
	return data + l->fileofs;
}

// the jth float of an array of floats in a record
static float CMB_Float (const byte *array, int j)
{
	return BSP_Float (array + j * sizeof (float));
}

// an int of the visibility lump, in native order, in the caller's copy
static int CMB_GetInt (const byte *p)
{
	int		v;

	memcpy (&v, p, sizeof (v));
	return v;
}

static void CMB_PutInt (byte *p, int v)
{
	memcpy (p, &v, sizeof (v));
}

/*
=================
CMB_LoadSubmodels
=================
*/
static cmbcode_t CMB_LoadSubmodels (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err)
{
	const byte	*in;
	cmodel_t	*out;
	int			i, j, count;

	if (!(in = CMB_Lump (data, l, &count, err)))
		return err->code;

	if (count < 1)
		return CMB_Fail (err, CMB_ERR_MODELS_NONE, "Map with no models");
	if (count > MAX_MAP_MODELS)
		return CMB_Fail (err, CMB_ERR_MODELS_MANY, "Map has too many models");

	map->numcmodels = count;

	for ( i=0 ; i<count ; i++, in += l->size)
	{
		out = &map->models[i];

		for (j=0 ; j<3 ; j++)
		{	// spread the mins / maxs by a pixel
			out->mins[j] = CMB_Float (in + offsetof (dmodel_t, mins), j) - 1;
			out->maxs[j] = CMB_Float (in + offsetof (dmodel_t, maxs), j) + 1;
			out->origin[j] = CMB_Float (in + offsetof (dmodel_t, origin), j);
		}
		out->headnode = BSP_Int (in + offsetof (dmodel_t, headnode));
		if (out->headnode >= map->numnodes || -1 - out->headnode >= map->numleafs)
			return CMB_Fail (err, CMB_ERR_MODEL_HEADNODE, "Map model %i has a bad headnode", i);
	}
	return CMB_OK;
}


/*
=================
CMB_LoadSurfaces
=================
*/
static cmbcode_t CMB_LoadSurfaces (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err)
{
	const byte	*in;
	mapsurface_t	*out;
	int			i, count;

	if (!(in = CMB_Lump (data, l, &count, err)))
		return err->code;
	if (count < 1)
		return CMB_Fail (err, CMB_ERR_TEXINFO_NONE, "Map with no surfaces");
	if (count > MAX_MAP_TEXINFO)
		return CMB_Fail (err, CMB_ERR_TEXINFO_MANY, "Map has too many surfaces");

	map->numtexinfo = count;
	out = map->surfaces;

	for ( i=0 ; i<count ; i++, in += l->size, out++)
	{
		strncpy (out->c.name, (const char *)in + offsetof (texinfo_t, texture), sizeof(out->c.name)-1);
		strncpy (out->rname, (const char *)in + offsetof (texinfo_t, texture), sizeof(out->rname)-1);
		out->c.flags = BSP_Int (in + offsetof (texinfo_t, flags));
		out->c.value = BSP_Int (in + offsetof (texinfo_t, value));
	}
	return CMB_OK;
}


/*
=================
CMB_CheckNodeTree

The nodes are trees: a node is the child of one node at most, and no node is its own ancestor (the walks of the tree would
not end). The path from a node to the top of its tree is no longer than MAX_NODE_DEPTH nodes.
=================
*/
#define	MAX_NODE_DEPTH	2048

static cmbcode_t CMB_CheckNodeTree (cmbmap_t *map, cmberror_t *err)
{
	int			*parent = map->nodeparents;
	int			i, j, up;

	for (i=0 ; i<map->numnodes ; i++)
		parent[i] = -1;
	for (i=0 ; i<map->numnodes ; i++)
		for (j=0 ; j<2 ; j++)
		{
			if (map->nodes[i].children[j] < 0)
				continue;
			if (parent[map->nodes[i].children[j]] != -1)
				return CMB_Fail (err, CMB_ERR_NODE_PARENTS, "Map node %i has two parents", map->nodes[i].children[j]);
			parent[map->nodes[i].children[j]] = i;
		}
	for (i=0 ; i<map->numnodes ; i++)
		for (up = parent[i], j = 0 ; up != -1 ; up = parent[up], j++)
			if (j >= MAX_NODE_DEPTH || up == i)
				return CMB_Fail (err, CMB_ERR_NODE_TREE, "Map nodes are not a tree");
	return CMB_OK;
}

/*
=================
CMB_LoadNodes

=================
*/
static cmbcode_t CMB_LoadNodes (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err)
{
	const byte	*in;
	int			child;
	cnode_t		*out;
	int			i, j, count;
	
	if (!(in = CMB_Lump (data, l, &count, err)))
		return err->code;

	if (count < 1)
		return CMB_Fail (err, CMB_ERR_NODES_NONE, "Map has no nodes");
	if (count > MAX_MAP_NODES)
		return CMB_Fail (err, CMB_ERR_NODES_MANY, "Map has too many nodes");

	out = map->nodes;

	map->numnodes = count;

	for (i=0 ; i<count ; i++, out++, in += l->size)
	{
		child = BSP_Int (in + offsetof (dnode_t, planenum));
		if (child < 0 || child >= map->numplanes)
			return CMB_Fail (err, CMB_ERR_NODE_PLANE, "Map node %i has a bad plane", i);
		out->plane = map->planes + child;
		for (j=0 ; j<2 ; j++)
		{
			child = BSP_Int (in + offsetof (dnode_t, children) + j * sizeof (int));
			if (child >= 0 ? child >= count : -1 - child >= map->numleafs)
				return CMB_Fail (err, CMB_ERR_NODE_CHILD, "Map node %i has a bad child", i);
			out->children[j] = child;
		}
	}

	return CMB_CheckNodeTree (map, err);
}

/*
=================
CMB_LoadBrushes

=================
*/
static cmbcode_t CMB_LoadBrushes (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err)
{
	const byte	*in;
	cbrush_t	*out;
	int			i, count;
	
	if (!(in = CMB_Lump (data, l, &count, err)))
		return err->code;

	if (count > MAX_MAP_BRUSHES)
		return CMB_Fail (err, CMB_ERR_BRUSHES_MANY, "Map has too many brushes");

	out = map->brushes;

	map->numbrushes = count;

	for (i=0 ; i<count ; i++, out++, in += l->size)
	{
		out->firstbrushside = BSP_Int (in + offsetof (dbrush_t, firstside));
		out->numsides = BSP_Int (in + offsetof (dbrush_t, numsides));
		out->contents = BSP_Int (in + offsetof (dbrush_t, contents));
		if (out->firstbrushside < 0 || out->numsides < 0 || out->firstbrushside > map->numbrushsides - out->numsides)
			return CMB_Fail (err, CMB_ERR_BRUSH_SIDES, "Map brush %i has bad sides", i);
	}

	return CMB_OK;
}

// a leaf record: its fields as they are in the file (the widths of the file's layout are here and in the two readers after it)
static void CMB_ReadLeaf (const byte *in, cleaf_t *out)
{
	out->contents = BSP_Int (in + offsetof (dleaf_t, contents));
	out->cluster = BSP_Short (in + offsetof (dleaf_t, cluster));
	out->area = BSP_Short (in + offsetof (dleaf_t, area));
	out->firstleafbrush = (unsigned short)BSP_UShort (in + offsetof (dleaf_t, firstleafbrush));
	out->numleafbrushes = (unsigned short)BSP_UShort (in + offsetof (dleaf_t, numleafbrushes));
}

// a brush side record: the plane number (unsigned) and the texinfo number (signed)
static void CMB_ReadBrushSide (const byte *in, int *planenum, int *texinfo)
{
	*planenum = (int)BSP_UShort (in + offsetof (dbrushside_t, planenum));
	*texinfo = BSP_Short (in + offsetof (dbrushside_t, texinfo));
}

// a leaf brush record: the number of the brush
static unsigned short CMB_ReadLeafBrush (const byte *in)
{
	return (unsigned short)BSP_UShort (in);
}

// leaf 0 is solid, and the first leaf from 1 with no contents is the empty leaf
static cmbcode_t CMB_CheckSpecialLeafs (cmbmap_t *map, cmberror_t *err)
{
	int		i;

	if (map->leafs[0].contents != CONTENTS_SOLID)
		return CMB_Fail (err, CMB_ERR_LEAF0, "Map leaf 0 is not CONTENTS_SOLID");
	map->solidleaf = 0;
	map->emptyleaf = -1;
	for (i=1 ; i<map->numleafs ; i++)
	{
		if (!map->leafs[i].contents)
		{
			map->emptyleaf = i;
			break;
		}
	}
	if (map->emptyleaf == -1)
		return CMB_Fail (err, CMB_ERR_NO_EMPTY_LEAF, "Map does not have an empty leaf");
	return CMB_OK;
}

/*
=================
CMB_LoadLeafs
=================
*/
static cmbcode_t CMB_LoadLeafs (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err)
{
	int			i;
	cleaf_t		*out;
	const byte	*in;
	int			count;
	
	if (!(in = CMB_Lump (data, l, &count, err)))
		return err->code;

	if (count < 1)
		return CMB_Fail (err, CMB_ERR_LEAFS_NONE, "Map with no leafs");
	// need to save space for box planes
	if (count > MAX_MAP_PLANES)
		return CMB_Fail (err, CMB_ERR_LEAFS_MANY, "Map has too many planes");

	out = map->leafs;	
	map->numleafs = count;
	map->numclusters = 0;

	for ( i=0 ; i<count ; i++, in += l->size, out++)
	{
		CMB_ReadLeaf (in, out);
		if (out->cluster < -1 || out->area < 0 || out->area >= map->numareas
			|| out->firstleafbrush + out->numleafbrushes > map->numleafbrushes)
			return CMB_Fail (err, CMB_ERR_LEAF, "Map leaf %i has a bad cluster, area or brushes", i);

		if (out->cluster >= map->numclusters)
			map->numclusters = out->cluster + 1;
	}
	if (map->numvisibility && map->numclusters > CMB_GetInt (map->visibility))
		return CMB_Fail (err, CMB_ERR_LEAF_CLUSTERS, "Map leaves use more clusters than its visibility has");

	return CMB_CheckSpecialLeafs (map, err);
}

/*
=================
CMB_LoadPlanes
=================
*/
static cmbcode_t CMB_LoadPlanes (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err)
{
	int			i, j;
	cplane_t	*out;
	const byte	*in;
	int			count;
	int			bits;
	
	if (!(in = CMB_Lump (data, l, &count, err)))
		return err->code;

	if (count < 1)
		return CMB_Fail (err, CMB_ERR_PLANES_NONE, "Map with no planes");
	// need to save space for box planes
	if (count > MAX_MAP_PLANES)
		return CMB_Fail (err, CMB_ERR_PLANES_MANY, "Map has too many planes");

	out = map->planes;	
	map->numplanes = count;

	for ( i=0 ; i<count ; i++, in += l->size, out++)
	{
		bits = 0;
		for (j=0 ; j<3 ; j++)
		{
			out->normal[j] = CMB_Float (in + offsetof (dplane_t, normal), j);
			if (out->normal[j] < 0)
				bits |= 1<<j;
		}

		out->dist = BSP_Float (in + offsetof (dplane_t, dist));
		out->type = (byte)BSP_Int (in + offsetof (dplane_t, type));
		out->signbits = bits;
	}
	return CMB_OK;
}

/*
=================
CMB_LoadLeafBrushes
=================
*/
static cmbcode_t CMB_LoadLeafBrushes (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err)
{
	int			i;
	unsigned short	*out;
	const byte	*in;
	int			count;
	
	if (!(in = CMB_Lump (data, l, &count, err)))
		return err->code;

	if (count < 1)
		return CMB_Fail (err, CMB_ERR_LEAFBRUSHES_NONE, "Map with no planes");
	// need to save space for box planes
	if (count > MAX_MAP_LEAFBRUSHES)
		return CMB_Fail (err, CMB_ERR_LEAFBRUSHES_MANY, "Map has too many leafbrushes");

	out = map->leafbrushes;
	map->numleafbrushes = count;

	for ( i=0 ; i<count ; i++, in += l->size, out++)
	{
		*out = CMB_ReadLeafBrush (in);
		if (*out >= map->numbrushes)
			return CMB_Fail (err, CMB_ERR_LEAFBRUSH_BRUSH, "Map leaf brush %i is not a brush", i);
	}
	return CMB_OK;
}

/*
=================
CMB_LoadBrushSides
=================
*/
static cmbcode_t CMB_LoadBrushSides (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err)
{
	int			i, j;
	cbrushside_t	*out;
	const byte	*in;
	int			count;
	int			num;

	if (!(in = CMB_Lump (data, l, &count, err)))
		return err->code;

	// need to save space for box planes
	if (count > MAX_MAP_BRUSHSIDES)
		return CMB_Fail (err, CMB_ERR_BRUSHSIDES_MANY, "Map has too many planes");

	out = map->brushsides;	
	map->numbrushsides = count;

	for ( i=0 ; i<count ; i++, in += l->size, out++)
	{
		CMB_ReadBrushSide (in, &num, &j);
		if (num >= map->numplanes)
			return CMB_Fail (err, CMB_ERR_BRUSHSIDE_PLANE, "Map brush side %i has a bad plane", i);
		out->plane = &map->planes[num];
		if (j >= map->numtexinfo)
			return CMB_Fail (err, CMB_ERR_BRUSHSIDE_TEXINFO, "Bad brushside texinfo");
		out->surface = j < 0 ? map->nullsurface : &map->surfaces[j];
	}
	return CMB_OK;
}

/*
=================
CMB_LoadAreas
=================
*/
static cmbcode_t CMB_LoadAreas (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err)
{
	int			i;
	carea_t		*out;
	const byte	*in;
	int			count;

	if (!(in = CMB_Lump (data, l, &count, err)))
		return err->code;

	if (count > MAX_MAP_AREAS)
		return CMB_Fail (err, CMB_ERR_AREAS_MANY, "Map has too many areas");

	out = map->areas;
	map->numareas = count;

	for ( i=0 ; i<count ; i++, in += l->size, out++)
	{
		out->numareaportals = BSP_Int (in + offsetof (darea_t, numareaportals));
		out->firstareaportal = BSP_Int (in + offsetof (darea_t, firstareaportal));
		if (out->numareaportals < 0 || out->firstareaportal < 0
			|| out->firstareaportal > map->numareaportals - out->numareaportals)
			return CMB_Fail (err, CMB_ERR_AREA_PORTALS, "Map area %i has bad area portals", i);
		out->floodvalid = 0;
		out->floodnum = 0;
	}

	for (i=0 ; i<map->numareaportals ; i++)
		if (map->areaportals[i].otherarea < 0 || map->areaportals[i].otherarea >= count)
			return CMB_Fail (err, CMB_ERR_AREAPORTAL_AREA, "Map area portal %i has a bad area", i);
	return CMB_OK;
}

/*
=================
CMB_LoadAreaPortals
=================
*/
static cmbcode_t CMB_LoadAreaPortals (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err)
{
	int			i;
	dareaportal_t		*out;
	const byte	*in;
	int			count;

	if (!(in = CMB_Lump (data, l, &count, err)))
		return err->code;

	if (count > MAX_MAP_AREAPORTALS)
		return CMB_Fail (err, CMB_ERR_AREAPORTALS_MANY, "Map has too many area portals");

	out = map->areaportals;
	map->numareaportals = count;

	for ( i=0 ; i<count ; i++, in += l->size, out++)
	{
		out->portalnum = BSP_Int (in + offsetof (dareaportal_t, portalnum));
		out->otherarea = BSP_Int (in + offsetof (dareaportal_t, otherarea));
		if (out->portalnum < 0 || out->portalnum >= MAX_MAP_AREAPORTALS)
			return CMB_Fail (err, CMB_ERR_AREAPORTAL_NUMBER, "Map area portal %i has a bad number", i);
	}
	return CMB_OK;
}

/*
=================
CMB_LoadVisibility

The lump as it is, with the cluster count and the table of offsets (one pair per cluster) in native order.
=================
*/
static cmbcode_t CMB_LoadVisibility (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err)
{
	const byte	*in;
	size_t		at;
	int			i, j, size, clusters, ofs;

	if (!(in = CMB_Lump (data, l, &size, err)))
		return err->code;
	map->numvisibility = size;
	if (size > MAX_MAP_VISIBILITY)
		return CMB_Fail (err, CMB_ERR_VIS_LARGE, "Map has too large visibility lump");
	if (!size)
	{
		CMB_PutInt (map->visibility, 0);
		return CMB_OK;
	}
	if (size < (int)sizeof(int))
		return CMB_Fail (err, CMB_ERR_VIS_FUNNY, "Map has a funny visibility lump");

	memcpy (map->visibility, in, size);

	// the table of offsets (one pair per cluster) and the rows it points to are inside the lump
	clusters = BSP_Int (in);
	CMB_PutInt (map->visibility, clusters);
	if (clusters < 0 || clusters > (size - (int)sizeof(int)) / (int)sizeof(((dvis_t *)0)->bitofs[0]))
		return CMB_Fail (err, CMB_ERR_VIS_CLUSTERS, "Map has a bad cluster count in its visibility lump");
	for (i=0 ; i<clusters ; i++)
		for (j=0 ; j<2 ; j++)
		{
			at = offsetof (dvis_t, bitofs) + (i * 2 + j) * sizeof (int);
			ofs = BSP_Int (in + at);
			CMB_PutInt (map->visibility + at, ofs);
			if (ofs < 0 || ofs >= size)
				return CMB_Fail (err, CMB_ERR_VIS_OFFSET, "Map has a bad offset in its visibility lump");
		}
	return CMB_OK;
}


/*
=================
CMB_LoadEntityString
=================
*/
static cmbcode_t CMB_LoadEntityString (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err)
{
	const byte	*in;
	int			size;

	if (!(in = CMB_Lump (data, l, &size, err)))
		return err->code;
	map->numentitychars = size;
	if (size > MAX_MAP_ENTSTRING)
		return CMB_Fail (err, CMB_ERR_ENTS_LARGE, "Map has too large entity lump");

	memcpy (map->entitystring, in, size);
	map->entitystring[size] = 0;
	return CMB_OK;
}


// the lumps of a map in the order they are loaded, each after the ones its indices refer to
static const struct
{
	int			lump;
	cmbcode_t	(*load) (cmbmap_t *map, const byte *data, const bsplump_t *l, cmberror_t *err);
} cmb_loaders[] =
{
	{LUMP_TEXINFO, CMB_LoadSurfaces},
	{LUMP_PLANES, CMB_LoadPlanes},
	{LUMP_BRUSHSIDES, CMB_LoadBrushSides},
	{LUMP_BRUSHES, CMB_LoadBrushes},
	{LUMP_LEAFBRUSHES, CMB_LoadLeafBrushes},
	{LUMP_AREAPORTALS, CMB_LoadAreaPortals},
	{LUMP_AREAS, CMB_LoadAreas},
	{LUMP_VISIBILITY, CMB_LoadVisibility},
	{LUMP_LEAFS, CMB_LoadLeafs},
	{LUMP_NODES, CMB_LoadNodes},
	{LUMP_MODELS, CMB_LoadSubmodels},
	{LUMP_ENTITIES, CMB_LoadEntityString}
};

/*
=================
CMB_Decode

The map file in data, length bytes, loaded into the arrays of map: CMB_OK, or the first refusal in the order the file is
read, with err saying which and why.
=================
*/
cmbcode_t CMB_Decode (const byte *data, int length, cmbmap_t *map, cmberror_t *err)
{
	bspinfo_t	info;
	cmbcode_t	code;
	int			i;

	assert (length >= 0 && (data || !length));
	assert (map && err);
	if (BSP_ReadHeader (data, length, BSP_IBSP, &info) == BSP_ERR_SHORT)
		return CMB_FailHeader (err, CMB_ERR_SHORT, 0);
	if (info.version != BSPVERSION)
		return CMB_FailHeader (err, CMB_ERR_VERSION, info.version);

	for (i=0 ; i<(int)(sizeof (cmb_loaders) / sizeof (cmb_loaders[0])) ; i++)
		if ((code = cmb_loaders[i].load (map, data, &info.lumps[cmb_loaders[i].lump], err)) != CMB_OK)
			return code;
	return CMB_OK;
}
