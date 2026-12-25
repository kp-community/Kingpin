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
// gl_bsp.h: the renderer's map decoder (gl_bsp.c). The bytes of a map file, IBSP or QBSP, and its header's facts in;
// its records out as plain values in native byte order, each checked against the counts of the lumps it numbers. It
// allocates nothing and prints nothing: a function that finds a record not sound returns false (or -1) with the
// refusal, which names the file where today's message does, in the map's error. Needs bsplump.h first.
#ifndef GL_BSP_H
#define GL_BSP_H

#define RBSP_ERRORLEN	256

// a map file being decoded
typedef struct
{
	const byte	*data;
	int			length;
	const char	*name;					// the file's name, which the refusals give
	bspinfo_t	info;					// the header's facts, in the file's layout
	qboolean	vis;					// the map has a visibility lump
	int			numclusters;			// its cluster count (0 without one)
	char		error[RBSP_ERRORLEN];	// the refusal of the last function that returned false or -1
} rbsp_t;

// The file's header and the checks of the whole file: its length, its version, every lump the renderer reads inside the
// file and a whole number of records, the counts that may not be 0, and the visibility's table of rows.
qboolean	RBSP_Open (rbsp_t *map, const void *data, int length, const char *name);

// The node tree: every child inside its lump, no node the child of two nodes, and one tree under node 0 with no cycle.
// parent: an entry for each node, which this fills (-1: none). The tree's depth, the most nodes on a path from a node
// with no parent down to a leaf, or -1.
int			RBSP_TreeDepth (rbsp_t *map, int *parent);

// the records of a lump (its count of whole records)
int			RBSP_Count (const rbsp_t *map, int lump);

// Record i of a lump (0 <= i < its count), checked against the counts of the lumps it numbers.
void		RBSP_Vertex (const rbsp_t *map, int i, vec3_t out);
qboolean	RBSP_Edge (rbsp_t *map, int i, bspedge_t *out);
qboolean	RBSP_Surfedge (rbsp_t *map, int i, int *edge);
void		RBSP_Plane (const rbsp_t *map, int i, dplane_t *out);
qboolean	RBSP_Texinfo (rbsp_t *map, int i, texinfo_t *out);		// texture: as long as its field, not ended by a zero
qboolean	RBSP_Face (rbsp_t *map, int i, bspface_t *out);
qboolean	RBSP_LeafFace (rbsp_t *map, int i, int *face);
qboolean	RBSP_Leaf (rbsp_t *map, int i, bspleaf_t *out);
qboolean	RBSP_Node (rbsp_t *map, int i, bspnode_t *out);			// its children: RBSP_TreeDepth checks them
void		RBSP_Model (const rbsp_t *map, int i, dmodel_t *out);

// a lump of bytes (lighting, visibility) as the file holds it
const byte	*RBSP_Bytes (const rbsp_t *map, int lump, int *length);

// Before the faces are checked, for sizing what they will take: a face's edge count and its texinfo's flags (-1: its
// texinfo or its edges are not in their lumps), and its vertexes in its edges' order, an edge 0 or
// one used backwards giving its second vertex (the count, or -1 for a face whose edges or vertexes are not in their
// lumps, or that has more than max).
int			RBSP_FaceShape (const rbsp_t *map, int i, int *flags);
int			RBSP_FacePoints (const rbsp_t *map, int i, vec3_t *out, int max);

// the BSPX directory after the lumps, as BSP_ReadBspx reads it
int			RBSP_Bspx (const rbsp_t *map, bspxlump_t *out, int max);

// A BSPX lump by name (BSP_FindBspx): 1 with its bytes and length; 0 when the map has none; -1 when the directory is
// damaged or the lump does not lie in the file (map->error says which)
int			RBSP_BspxLump (rbsp_t *map, const char *name, const byte **data, int *length);

#endif
