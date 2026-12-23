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
// cmbsp.h: a map file decoded into the collision map's records: bytes and a length in, checked records or an error out.
// Needs q_shared.h and bsplump.h first.
#ifndef CMBSP_H
#define CMBSP_H

typedef struct
{
	cplane_t	*plane;
	int			children[2];		// negative numbers are leafs
} cnode_t;

typedef struct
{
	cplane_t	*plane;
	mapsurface_t	*surface;
} cbrushside_t;

typedef struct
{
	int			contents;
	int			cluster;
	int			area;
	int			firstleafbrush;
	int			numleafbrushes;
} cleaf_t;

typedef struct
{
	int			contents;
	int			numsides;
	int			firstbrushside;
	int			checkcount;		// to avoid repeated testings (the traces', not written by the decode)
} cbrush_t;

typedef struct
{
	int		numareaportals;
	int		firstareaportal;
	int		floodnum;			// if two areas have equal floodnums, they are connected
	int		floodvalid;
} carea_t;

// The collision map's records in the caller's memory, and their counts. Each array holds the records of its lump in the file
// (the lump's count in the header facts; none for a lump that is not inside the file or not whole, which the decode
// refuses before it writes), visibility the lump's bytes and at least an int, entitystring the lump's bytes and a
// terminator, nodeparents an int for each node; the decode writes only records below the counts it sets. A count is set
// at the point the lump's reading reaches it, so a refused decode leaves the counts of what it read and the caller's values
// for the rest. depth is set once the nodes are known to be trees.
typedef struct
{
	mapsurface_t	*surfaces;
	cplane_t		*planes;
	cbrushside_t	*brushsides;
	cbrush_t		*brushes;
	int				*leafbrushes;
	dareaportal_t	*areaportals;
	carea_t			*areas;
	byte			*visibility;		// the lump, its cluster count and offsets in native order (a dvis_t)
	cleaf_t			*leafs;
	cnode_t			*nodes;
	cmodel_t		*models;
	char			*entitystring;
	int				*nodeparents;		// scratch for the node tree check
	mapsurface_t	*nullsurface;		// a brush side with no texinfo points here
	int		numtexinfo, numplanes, numbrushsides, numbrushes, numleafbrushes, numareaportals, numareas;
	int		numvisibility, numleafs, numclusters, numnodes, numcmodels, numentitychars;
	int		emptyleaf, solidleaf;
	int		depth;						// the most nodes on a path from a node with no parent down to a leaf
} cmbmap_t;

// The area portal states the collision map keeps for a map of numareaportals records: the portal state a saved level holds
// (Kingpin 1.21's, for every map) up to that many records, one for each record past it. A record's portal number is below it.
#define CMB_SAVED_PORTALS	1024

static inline int CMB_PortalStates (int numareaportals)
{
	return numareaportals > CMB_SAVED_PORTALS ? numareaportals : CMB_SAVED_PORTALS;
}

// What a refused decode says. One code for each place the decode can refuse a map, in the order the decode reads the file.
typedef enum
{
	CMB_OK,
	CMB_ERR_SHORT,				// the file is shorter than a map's header
	CMB_ERR_VERSION,			// the version is not BSPVERSION
	CMB_ERR_IDENT,				// the identifier is neither IBSP nor QBSP
	CMB_ERR_LUMP,				// a lump is not inside the file or not a whole number of records
	CMB_ERR_TEXINFO_NONE,
	CMB_ERR_PLANES_NONE,
	CMB_ERR_BRUSHSIDE_PLANE, CMB_ERR_BRUSHSIDE_TEXINFO,
	CMB_ERR_BRUSH_SIDES,
	CMB_ERR_LEAFBRUSHES_NONE, CMB_ERR_LEAFBRUSH_BRUSH,
	CMB_ERR_AREAPORTAL_NUMBER,
	CMB_ERR_AREA_PORTALS, CMB_ERR_AREAPORTAL_AREA,
	CMB_ERR_VIS_FUNNY, CMB_ERR_VIS_CLUSTERS, CMB_ERR_VIS_OFFSET,
	CMB_ERR_LEAFS_NONE, CMB_ERR_LEAF, CMB_ERR_LEAF_CLUSTERS, CMB_ERR_LEAF0, CMB_ERR_NO_EMPTY_LEAF,
	CMB_ERR_NODES_NONE, CMB_ERR_NODE_PLANE, CMB_ERR_NODE_CHILD, CMB_ERR_NODE_PARENTS, CMB_ERR_NODE_TREE,
	CMB_ERR_MODELS_NONE, CMB_ERR_MODELS_MANY, CMB_ERR_MODEL_HEADNODE
} cmbcode_t;

typedef struct
{
	cmbcode_t	code;
	int			value;			// CMB_ERR_VERSION: the version the file has
	char		text[80];		// the message the engine prints; empty for SHORT and VERSION, which name the file
} cmberror_t;

// Decodes data[0 .. length) (length >= 0), whose header facts are info (BSP_ReadHeader in the layout BSP_Layout gives),
// into map. Returns CMB_OK, or the first fault in the order the loader has always read the file: the header (length,
// version, identifier), then texinfo, planes, brush sides, brushes, leaf brushes, area portals, areas, visibility, leafs,
// nodes, models and entities; err says which, with the message.
cmbcode_t CMB_Decode (const byte *data, int length, const bspinfo_t *info, cmbmap_t *map, cmberror_t *err);

#endif
