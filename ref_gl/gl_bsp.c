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
// gl_bsp.c: the renderer's map decoder (see gl_bsp.h): the records of a map file, checked, as plain values
#include <stddef.h>

#include "../game/q_shared.h"
#include "../qcommon/qfiles.h"
#include "../qcommon/bsplump.h"
#include "gl_bsp.h"

static qboolean RBSP_Refuse (rbsp_t *map, const char *fmt, ...) KP_PRINTF (2, 3);

// the refusal's text into the map's error; false
static qboolean RBSP_Refuse (rbsp_t *map, const char *fmt, ...)
{
	va_list	ap;

	va_start (ap, fmt);
	vsnprintf (map->error, sizeof(map->error), fmt, ap);
	va_end (ap);
	return false;
}

int RBSP_Count (const rbsp_t *map, int lump)
{
	return map->info.lumps[lump].count;
}

// the first byte of record i of a lump (inside the file: RBSP_Open checked it)
static const byte *RBSP_Item (const rbsp_t *map, int lump, int i)
{
	const bsplump_t	*l = &map->info.lumps[lump];

	return map->data + l->fileofs + (ptrdiff_t)i * l->size;
}

/*
==============================================================================

The whole file

==============================================================================
*/

// the visibility lump: its cluster count, and the two rows of every cluster inside it
static qboolean RBSP_OpenVisibility (rbsp_t *map)
{
	const bsplump_t	*l = &map->info.lumps[LUMP_VISIBILITY];
	const byte		*vis = map->data + l->fileofs;
	int				i, numclusters, offset;

	if (!l->filelen)
		return true;
	if (l->filelen < (int)sizeof(int))
		return RBSP_Refuse (map, "MOD_LoadBmodel: funny visibility lump in %s", map->name);
	numclusters = BSP_Int (vis);
	if (numclusters < 0 || numclusters > (l->filelen - (int)sizeof(int)) / (int)sizeof(((dvis_t *)0)->bitofs[0]))
		return RBSP_Refuse (map, "MOD_LoadBmodel: bad cluster count %i in %s", numclusters, map->name);
	for (i = 0; i < 2 * numclusters; i++)
	{
		offset = BSP_Int (vis + sizeof(int) + i * sizeof(int));
		if (offset < 0 || offset >= l->filelen)
			return RBSP_Refuse (map, "MOD_LoadBmodel: bad visibility offset %i in %s", offset, map->name);
	}
	map->vis = true;
	map->numclusters = numclusters;
	return true;
}

qboolean RBSP_Open (rbsp_t *map, const void *data, int length, const char *name)
{
	// the lumps the renderer reads, in the order it builds from them, and the areas, whose count bounds a leaf's area
	static const int	lumps[] = { LUMP_VERTEXES, LUMP_EDGES, LUMP_SURFEDGES, LUMP_LIGHTING, LUMP_PLANES, LUMP_TEXINFO,
		LUMP_FACES, LUMP_LEAFFACES, LUMP_VISIBILITY, LUMP_LEAFS, LUMP_NODES, LUMP_MODELS, LUMP_AREAS };
	int					i;

	memset (map, 0, sizeof(*map));
	map->data = data;
	map->length = length;
	map->name = name;
	if (BSP_ReadHeader (data, length, BSP_Layout (data, length), &map->info) == BSP_ERR_SHORT)
		return RBSP_Refuse (map, "Mod_LoadBrushModel: %s is shorter than a map's header", name);
	if (map->info.version != BSPVERSION)
		return RBSP_Refuse (map, "Mod_LoadBrushModel: %s has wrong version number (%i should be %i)", name, map->info.version,
			BSPVERSION);

	for (i = 0; i < (int)(sizeof(lumps) / sizeof(lumps[0])); i++)
		if (!map->info.lumps[lumps[i]].inside || !map->info.lumps[lumps[i]].whole)
			return RBSP_Refuse (map, "MOD_LoadBmodel: funny lump size in %s", name);
	if (RBSP_Count (map, LUMP_SURFEDGES) < 1)
		return RBSP_Refuse (map, "MOD_LoadBmodel: bad surfedges count in %s: %i", name, RBSP_Count (map, LUMP_SURFEDGES));
	if (RBSP_Count (map, LUMP_PLANES) < 1)
		return RBSP_Refuse (map, "MOD_LoadBmodel: no planes in %s", name);
	if (RBSP_Count (map, LUMP_LEAFS) < 1)
		return RBSP_Refuse (map, "MOD_LoadBmodel: no leafs in %s", name);
	if (RBSP_Count (map, LUMP_NODES) < 1)
		return RBSP_Refuse (map, "MOD_LoadBmodel: no nodes in %s", name);
	if (RBSP_Count (map, LUMP_MODELS) < 1)
		return RBSP_Refuse (map, "MOD_LoadBmodel: no models in %s", name);
	return RBSP_OpenVisibility (map);
}

/*
==============================================================================

The node tree

==============================================================================
*/

/*
The depth of the tree under root, a node with no parent, and the nodes it holds added to *visited. The walk needs no
stack: it goes down child 0 first, and back up through the parents, where the child it comes up from says whether the
parent's child 1 is still to do. With one parent at most for every node, it never meets a cycle: no node on a cycle can
be reached from a node with no parent.
*/
static int RBSP_WalkDepth (const rbsp_t *map, const int *parent, int root, int *visited)
{
	bspnode_t	n;
	int			node = root, next = 0, path = 1, depth = 1, child;

	(*visited)++;
	for (;;)
	{
		if (next < 2)
		{
			BSP_Node (&map->info, map->data, node, &n);
			child = n.children[next];
			if (child < 0)
			{
				next++;
				continue;
			}
			node = child;
			next = 0;
			(*visited)++;
			if (++path > depth)
				depth = path;
			continue;
		}
		if (node == root)
			return depth;
		BSP_Node (&map->info, map->data, parent[node], &n);
		next = n.children[0] == node ? 1 : 2;
		node = parent[node];
		path--;
	}
}

// every child inside its lump, and no node the child of two nodes: each node's parent into parent (-1: none)
static qboolean RBSP_SetParents (rbsp_t *map, int *parent)
{
	bspnode_t	n;
	int			i, j, child, count = RBSP_Count (map, LUMP_NODES);

	for (i = 0; i < count; i++)
		parent[i] = -1;
	for (i = 0; i < count; i++)
	{
		BSP_Node (&map->info, map->data, i, &n);
		for (j = 0; j < 2; j++)
		{
			child = n.children[j];
			if (child >= 0 && (child >= count || parent[child] >= 0))
				return RBSP_Refuse (map, "MOD_LoadBmodel: bad child %i of node %i in %s", child, i, map->name);
			if (child < 0 && -1 - child >= RBSP_Count (map, LUMP_LEAFS))
				return RBSP_Refuse (map, "MOD_LoadBmodel: bad leaf %i of node %i in %s", -1 - child, i, map->name);
			if (child >= 0)
				parent[child] = i;
		}
	}
	return true;
}

int RBSP_TreeDepth (rbsp_t *map, int *parent)
{
	int		i, count = RBSP_Count (map, LUMP_NODES), visited = 0, depth = 0, d;

	if (!RBSP_SetParents (map, parent))
		return -1;

	// every node is in the tree of a node with no parent: fewer than all of them means a cycle
	for (i = 0; i < count; i++)
	{
		if (parent[i] >= 0)
			continue;
		d = RBSP_WalkDepth (map, parent, i, &visited);
		if (d > depth)
			depth = d;
	}
	if (visited < count)
		RBSP_Refuse (map, "MOD_LoadBmodel: the nodes of %s are not a tree", map->name);
	else if (parent[0] >= 0)
		RBSP_Refuse (map, "MOD_LoadBmodel: the root node of %s has a parent", map->name);
	else
		return depth;
	return -1;
}

/*
==============================================================================

The records

==============================================================================
*/

void RBSP_Vertex (const rbsp_t *map, int i, vec3_t out)
{
	const byte	*in = RBSP_Item (map, LUMP_VERTEXES, i);

	out[0] = BSP_Float (in);
	out[1] = BSP_Float (in + 4);
	out[2] = BSP_Float (in + 8);
}

qboolean RBSP_Edge (rbsp_t *map, int i, bspedge_t *out)
{
	int		numvertexes = RBSP_Count (map, LUMP_VERTEXES);

	BSP_Edge (&map->info, map->data, i, out);
	if (out->v[0] < 0 || out->v[0] >= numvertexes || out->v[1] < 0 || out->v[1] >= numvertexes)
		return RBSP_Refuse (map, "MOD_LoadBmodel: bad vertex number in edge %i of %s", i, map->name);
	return true;
}

qboolean RBSP_Surfedge (rbsp_t *map, int i, int *edge)
{
	*edge = BSP_Int (RBSP_Item (map, LUMP_SURFEDGES, i));
	if (*edge <= -RBSP_Count (map, LUMP_EDGES) || *edge >= RBSP_Count (map, LUMP_EDGES))
		return RBSP_Refuse (map, "MOD_LoadBmodel: bad edge number %i in %s", *edge, map->name);
	return true;
}

void RBSP_Plane (const rbsp_t *map, int i, dplane_t *out)
{
	const byte	*in = RBSP_Item (map, LUMP_PLANES, i);
	int			j;

	for (j = 0; j < 3; j++)
		out->normal[j] = BSP_Float (in + offsetof (dplane_t, normal) + j * sizeof(float));
	out->dist = BSP_Float (in + offsetof (dplane_t, dist));
	out->type = BSP_Int (in + offsetof (dplane_t, type));
}

qboolean RBSP_Texinfo (rbsp_t *map, int i, texinfo_t *out)
{
	const byte	*in = RBSP_Item (map, LUMP_TEXINFO, i);
	int			j;

	for (j = 0; j < 8; j++)
		(&out->vecs[0][0])[j] = BSP_Float (in + offsetof (texinfo_t, vecs) + j * sizeof(float));
	out->flags = BSP_Int (in + offsetof (texinfo_t, flags));
	out->value = BSP_Int (in + offsetof (texinfo_t, value));
	memcpy (out->texture, in + offsetof (texinfo_t, texture), sizeof(out->texture));
	out->nexttexinfo = BSP_Int (in + offsetof (texinfo_t, nexttexinfo));
	if (out->nexttexinfo >= RBSP_Count (map, LUMP_TEXINFO))
		return RBSP_Refuse (map, "MOD_LoadBmodel: bad texinfo chain number %i in %s", out->nexttexinfo, map->name);
	return true;
}

qboolean RBSP_Face (rbsp_t *map, int i, bspface_t *out)
{
	BSP_Face (&map->info, map->data, i, out);
	if (out->numedges < 0 || out->firstedge < 0 || out->firstedge > RBSP_Count (map, LUMP_SURFEDGES) - out->numedges)
		return RBSP_Refuse (map, "MOD_LoadBmodel: bad edges of face %i in %s", i, map->name);
	if (out->planenum < 0 || out->planenum >= RBSP_Count (map, LUMP_PLANES))
		return RBSP_Refuse (map, "MOD_LoadBmodel: bad plane number %i of face %i in %s", out->planenum, i, map->name);
	if (out->texinfo < 0 || out->texinfo >= RBSP_Count (map, LUMP_TEXINFO))
		return RBSP_Refuse (map, "MOD_LoadBmodel: bad texinfo number %i of face %i in %s", out->texinfo, i, map->name);
	return true;
}

qboolean RBSP_LeafFace (rbsp_t *map, int i, int *face)
{
	*face = BSP_LeafFace (&map->info, map->data, i);
	if (*face < 0 || *face >= RBSP_Count (map, LUMP_FACES))
		return RBSP_Refuse (map, "Mod_ParseMarksurfaces: bad surface number %i in %s", *face, map->name);
	return true;
}

qboolean RBSP_Leaf (rbsp_t *map, int i, bspleaf_t *out)
{
	BSP_Leaf (&map->info, map->data, i, out);
	if (out->contents == -1)		// the walks of the tree tell a node from a leaf by this value
		return RBSP_Refuse (map, "Mod_LoadLeafs: bad contents of leaf %i in %s", i, map->name);
	if (out->cluster < -1 || (map->vis && out->cluster >= map->numclusters))
		return RBSP_Refuse (map, "Mod_LoadLeafs: bad cluster number %i in %s", out->cluster, map->name);
	if (out->area < 0 || out->area >= RBSP_Count (map, LUMP_AREAS))
		return RBSP_Refuse (map, "MOD_LoadBmodel: bad area number %i of leaf %i in %s", out->area, i, map->name);
	if (out->firstleafface < 0 || out->numleaffaces < 0 || out->firstleafface > RBSP_Count (map, LUMP_LEAFFACES) - out->numleaffaces)
		return RBSP_Refuse (map, "Mod_LoadLeafs: bad firstleafface number %i (%i faces) in %s", out->firstleafface, out->numleaffaces,
			map->name);
	return true;
}

qboolean RBSP_Node (rbsp_t *map, int i, bspnode_t *out)
{
	BSP_Node (&map->info, map->data, i, out);
	if (out->planenum < 0 || out->planenum >= RBSP_Count (map, LUMP_PLANES))
		return RBSP_Refuse (map, "MOD_LoadBmodel: bad plane number %i of node %i in %s", out->planenum, i, map->name);
	if (out->firstface < 0 || out->numfaces < 0 || out->firstface > RBSP_Count (map, LUMP_FACES) - out->numfaces)
		return RBSP_Refuse (map, "MOD_LoadBmodel: bad faces of node %i in %s", i, map->name);
	return true;
}

void RBSP_Model (const rbsp_t *map, int i, dmodel_t *out)
{
	const byte	*in = RBSP_Item (map, LUMP_MODELS, i);
	int			j;

	for (j = 0; j < 3; j++)
	{
		out->mins[j] = BSP_Float (in + offsetof (dmodel_t, mins) + j * sizeof(float));
		out->maxs[j] = BSP_Float (in + offsetof (dmodel_t, maxs) + j * sizeof(float));
		out->origin[j] = BSP_Float (in + offsetof (dmodel_t, origin) + j * sizeof(float));
	}
	out->headnode = BSP_Int (in + offsetof (dmodel_t, headnode));
	out->firstface = BSP_Int (in + offsetof (dmodel_t, firstface));
	out->numfaces = BSP_Int (in + offsetof (dmodel_t, numfaces));
}

const byte *RBSP_Bytes (const rbsp_t *map, int lump, int *length)
{
	*length = map->info.lumps[lump].filelen;
	return map->data + map->info.lumps[lump].fileofs;
}

/*
==============================================================================

The faces' shapes, before they are checked

==============================================================================
*/

int RBSP_FaceShape (const rbsp_t *map, int i, int *flags)
{
	bspface_t	f;

	BSP_Face (&map->info, map->data, i, &f);
	if (f.texinfo < 0 || f.texinfo >= RBSP_Count (map, LUMP_TEXINFO) || f.numedges < 0 || f.firstedge < 0
		|| f.firstedge > RBSP_Count (map, LUMP_SURFEDGES) - f.numedges)
		return -1;
	*flags = BSP_Int (RBSP_Item (map, LUMP_TEXINFO, f.texinfo) + offsetof (texinfo_t, flags));
	return f.numedges;
}

int RBSP_FacePoints (const rbsp_t *map, int i, vec3_t *out, int max)
{
	bspface_t	f;
	bspedge_t	e;
	int			k, edge, v, numedges = RBSP_Count (map, LUMP_EDGES);

	BSP_Face (&map->info, map->data, i, &f);
	if (f.numedges < 0 || f.numedges > max || f.firstedge < 0 || f.firstedge > RBSP_Count (map, LUMP_SURFEDGES) - f.numedges)
		return -1;
	for (k = 0; k < f.numedges; k++)
	{
		edge = BSP_Int (RBSP_Item (map, LUMP_SURFEDGES, f.firstedge + k));
		if (edge <= -numedges || edge >= numedges)
			return -1;
		BSP_Edge (&map->info, map->data, edge > 0 ? edge : -edge, &e);
		v = edge > 0 ? e.v[0] : e.v[1];
		if (v < 0 || v >= RBSP_Count (map, LUMP_VERTEXES))
			return -1;
		RBSP_Vertex (map, v, out[k]);
	}
	return f.numedges;
}

int RBSP_Bspx (const rbsp_t *map, bspxlump_t *out, int max)
{
	return BSP_ReadBspx (map->data, map->length, &map->info, out, max);
}

int RBSP_BspxLump (rbsp_t *map, const char *name, const byte **data, int *length)
{
	bspxlump_t	lump;
	int			found = BSP_FindBspx (map->data, map->length, &map->info, name, &lump);

	if (!found)
		return 0;
	if (found == BSP_ERR_BSPX)
	{
		RBSP_Refuse (map, "the BSPX directory of %s is damaged", map->name);
		return -1;
	}
	if (!lump.inside)
	{
		RBSP_Refuse (map, "the BSPX lump %s of %s does not lie in the file", name, map->name);
		return -1;
	}
	*data = map->data + lump.fileofs;
	*length = lump.filelen;
	return 1;
}
