/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// cmodel.c -- model loading

#define KPLOG_AREA	LA_MAP		// this file's prints are in this log area (qcommon.h, kplog.h)
#include <limits.h>

#include "qcommon.h"
#include "bsplump.h"
#include "cmbsp.h"
#include "cmsphere.h"

int			checkcount;

char		map_name[MAX_QPATH];
static qboolean		map_fits_original;	// the loaded map is one clients of protocol 32 can play (CM_FitsOriginal)

// The collision map's memory, two blocks freed when the next map replaces them: the records of the map file, with room
// after them for the box hull's (CM_AllocMap), and the visibility rows, the area portal states and the walks' stacks,
// sized once the records are known (CM_AllocWalks). The arrays below point into them, but for the models, which are
// copied out of the records into a table of their own. Before the first load there are no blocks and every count is 0:
// only the box hull, the traces and the point queries may be asked.
static void	*cm_records, *cm_walks;

int			numbrushsides;
cbrushside_t *map_brushsides;

int			numtexinfo;
mapsurface_t	*map_surfaces;

int			numplanes;
cplane_t	*map_planes;		// and 12 more for the box hull (CM_InitBoxHull)

int			numnodes;
cnode_t		*map_nodes;			// and 6 more for the box hull

int			numleafs;
cleaf_t		*map_leafs;			// and 1 more for the box hull
int			emptyleaf, solidleaf;

int			numleafbrushes;
int			*map_leafbrushes;	// and 1 more for the box hull

int			numcmodels;
cmodel_t	map_cmodels[MAX_MAP_MODELS];	// kept across loads (callers keep pointers to them); one the map lacks has no hull
static qboolean	cm_sources_changed;	// the files a map is read from changed: the next load reads the file again

int			numbrushes;
cbrush_t	*map_brushes;		// and 1 more for the box hull

int			numvisibility;
byte		*map_visibility;
dvis_t		*map_vis;

int			numentitychars;
char		*map_entitystring;	// and its terminator

int			numareas;
carea_t		*map_areas;

int			numareaportals;
dareaportal_t *map_areaportals;

int			numclusters;

mapsurface_t	nullsurface;

int			floodvalid;

qboolean	*portalopen;		// CMB_PortalStates (numareaportals) of them

// the stacks of the walks of the node tree and of the flood, each as deep as the walk can go (cmbsp.h, the trees' depth):
// a walk pushes only what is still to do on the path from its head node, so it needs no test of room
typedef struct
{
	int			num;			// the node or leaf the far side of a split starts at
	float		p1f, p2f;		// the fractions of the trace at its start and end
	vec3_t		p1, p2;			// its start and end
} cmtrace_t;

typedef struct
{
	int			area;			// an area the flood has reached
	int			next;			// its first area portal still to look at
} cmflood_t;

static byte			*pvsrow, *phsrow;	// the rows CM_ClusterPVS and CM_ClusterPHS fill: (numclusters + 31) >> 5 words
static cmtrace_t	*trace_stack;
static int			*node_stack;	// CM_BoxLeafnums_r and CM_HeadnodeVisible: the second child of a node, still to do
static cmflood_t	*flood_stack;	// numareas entries: each area is on it at most once

// the shaped traces' room for one brush of the map's largest side count (the box hull's six at least)
typedef struct
{
	float		*sides;			// the brush's planes: 4 floats a side (normal, dist), the input of CMO_Separate
	double		*scratch;		// CMO_ScratchDoubles of them, which holds CMH_ScratchDoubles
	cmhplane_t	*planes;		// CMO_MaxPlanes of them: the separating planes
} cmshaperoom_t;

static cmshaperoom_t	shape_room;

// the second block of a map (CM_AllocWalks) and where its rows, states and stacks are in it
typedef struct
{
	byte		*block;
	byte		*pvsrow, *phsrow;
	qboolean	*portalopen;
	cmtrace_t	*trace_stack;
	int			*node_stack;
	cmflood_t	*flood_stack;
	cmshaperoom_t	shapes;
} cmwalks_t;


cvar_t		*map_noareas;

void	CM_InitBoxHull (void);
void	FloodAreaConnections (void);

// the box hull: CM_InitBoxHull builds it after the planes, nodes and brushes of the map; box_planes is NULL until then
cplane_t	*box_planes;
int			box_headnode;
cbrush_t	*box_brush;
cleaf_t		*box_leaf;


int		c_pointcontents;
int		c_traces, c_brush_traces;


/*
===============================================================================

					MAP LOADING

===============================================================================
*/

// the records of a lump the decode can write: none for a lump that is not inside the file or not whole (the decode refuses
// it before it writes), and at least least; least for every lump of the empty map (facts NULL)
static int64_t CM_LumpRecords (const bspinfo_t *facts, int lump, int least)
{
	const bsplump_t	*l;

	if (!facts)
		return least;
	l = &facts->lumps[lump];
	return l->inside && l->whole && l->count > least ? l->count : least;
}

typedef struct
{
	int64_t		bytes;		// the block so far, each array's start aligned for any record
	qboolean	fits;		// every count and the total fit an int
} cmlayout_t;

// the offset of an array of count records of size bytes in the block, counted into the layout
static size_t CM_Place (cmlayout_t *l, int64_t count, size_t size)
{
	size_t	at = (size_t)l->bytes;

	if (count > INT_MAX || !BSP_CountFits ((int)count, (int)size))
		l->fits = false;
	else
		l->bytes += (count * (int64_t)size + 7) & ~(int64_t)7;
	if (l->bytes > INT_MAX)
		l->fits = false;
	return at;
}

/*
==================
CM_AllocMap

The arrays the decode of the file with these facts writes (facts NULL: the empty map's), each with room for the box hull's
records after the file's, in one zeroed block: map's arrays point into it, and its size is *bytes. NULL when the block
would pass INT_MAX bytes or cannot be had.
==================
*/
static byte *CM_AllocMap (const bspinfo_t *facts, cmbmap_t *map, int *bytes)
{
	cmlayout_t	l = {0, true};
	size_t		surfaces, planes, brushsides, brushes, leafbrushes, areaportals, areas, visibility, leafs, nodes, parents;
	size_t		models, entities;
	byte		*block;

	surfaces = CM_Place (&l, CM_LumpRecords (facts, LUMP_TEXINFO, 0), sizeof (mapsurface_t));
	planes = CM_Place (&l, CM_LumpRecords (facts, LUMP_PLANES, 0) + 12, sizeof (cplane_t));
	brushsides = CM_Place (&l, CM_LumpRecords (facts, LUMP_BRUSHSIDES, 0) + 6, sizeof (cbrushside_t));
	brushes = CM_Place (&l, CM_LumpRecords (facts, LUMP_BRUSHES, 0) + 1, sizeof (cbrush_t));
	leafbrushes = CM_Place (&l, CM_LumpRecords (facts, LUMP_LEAFBRUSHES, 0) + 1, sizeof (int));
	areaportals = CM_Place (&l, CM_LumpRecords (facts, LUMP_AREAPORTALS, 0), sizeof (dareaportal_t));
	areas = CM_Place (&l, CM_LumpRecords (facts, LUMP_AREAS, 1), sizeof (carea_t));
	visibility = CM_Place (&l, CM_LumpRecords (facts, LUMP_VISIBILITY, sizeof (int)), 1);
	leafs = CM_Place (&l, CM_LumpRecords (facts, LUMP_LEAFS, 1) + 1, sizeof (cleaf_t));
	nodes = CM_Place (&l, CM_LumpRecords (facts, LUMP_NODES, 0) + 6, sizeof (cnode_t));
	parents = CM_Place (&l, CM_LumpRecords (facts, LUMP_NODES, 0), sizeof (int));
	models = CM_Place (&l, CM_LumpRecords (facts, LUMP_MODELS, 1), sizeof (cmodel_t));
	entities = CM_Place (&l, CM_LumpRecords (facts, LUMP_ENTITIES, 0) + 1, 1);
	if (!l.fits || !(block = calloc (1, (size_t)l.bytes)))
		return NULL;
	map->surfaces = (mapsurface_t *)(block + surfaces);
	map->planes = (cplane_t *)(block + planes);
	map->brushsides = (cbrushside_t *)(block + brushsides);
	map->brushes = (cbrush_t *)(block + brushes);
	map->leafbrushes = (int *)(block + leafbrushes);
	map->areaportals = (dareaportal_t *)(block + areaportals);
	map->areas = (carea_t *)(block + areas);
	map->visibility = block + visibility;
	map->leafs = (cleaf_t *)(block + leafs);
	map->nodes = (cnode_t *)(block + nodes);
	map->nodeparents = (int *)(block + parents);
	map->models = (cmodel_t *)(block + models);
	map->entitystring = (char *)(block + entities);
	map->nullsurface = &nullsurface;
	*bytes = (int)l.bytes;
	return block;
}

// the shaped traces' arrays for a brush of the map's largest side count (6 at least) in the layout, their offsets into
// at: the planes' copy, the scratch, the separating planes
static void CM_PlaceShapes (cmlayout_t *l, const cmbmap_t *map, size_t at[3])
{
	int		i, maxsides = 6;

	for (i=0 ; i<map->numbrushes ; i++)
		if (map->brushes[i].numsides > maxsides)
			maxsides = map->brushes[i].numsides;
	at[0] = CM_Place (l, 4 * (int64_t)maxsides, sizeof (float));
	at[1] = CM_Place (l, CMO_ScratchDoubles (maxsides), sizeof (double));
	at[2] = CM_Place (l, CMO_MaxPlanes (maxsides), sizeof (cmhplane_t));
}

/*
==================
CM_AllocWalks

The visibility rows, the area portal states and the walks' stacks of a decoded map in one zeroed block, into *w: rows for
its clusters (one word at least), the states of its area portals, stacks for the walks of its node trees and of the box
hull's chain of six nodes, and for the flood through its areas, and the shaped traces' room for its largest brush.
False when the block and the map's records (records bytes) would pass INT_MAX bytes or it cannot be had.
==================
*/
static qboolean CM_AllocWalks (const cmbmap_t *map, int records, cmwalks_t *w)
{
	cmlayout_t	l = {0, true};
	int64_t		words = ((int64_t)map->numclusters + 31) >> 5, depth = (map->depth > 6 ? map->depth : 6) + 1;
	size_t		pvs, phs, states, traces, nodes, floods, at[3];
	byte		*block;

	pvs = CM_Place (&l, words > 1 ? words : 1, 4);
	phs = CM_Place (&l, words > 1 ? words : 1, 4);
	states = CM_Place (&l, CMB_PortalStates (map->numareaportals), sizeof (qboolean));
	traces = CM_Place (&l, depth, sizeof (cmtrace_t));
	nodes = CM_Place (&l, depth, sizeof (int));
	floods = CM_Place (&l, map->numareas > 1 ? map->numareas : 1, sizeof (cmflood_t));
	CM_PlaceShapes (&l, map, at);
	if (!l.fits || l.bytes + records > INT_MAX || !(block = calloc (1, (size_t)l.bytes)))
		return false;
	w->block = block;
	w->pvsrow = block + pvs;
	w->phsrow = block + phs;
	w->portalopen = (qboolean *)(block + states);
	w->trace_stack = (cmtrace_t *)(block + traces);
	w->node_stack = (int *)(block + nodes);
	w->flood_stack = (cmflood_t *)(block + floods);
	w->shapes = (cmshaperoom_t){(float *)(block + at[0]), (double *)(block + at[1]), (cmhplane_t *)(block + at[2])};
	return true;
}

// the collision map becomes the decoded map, its records in the block records and its rows, states and stacks in w's
// (CM_AllocWalks); the blocks of the map it replaces are freed, with the box hull that was built in them
static void CM_Adopt (const cmbmap_t *map, byte *records, const cmwalks_t *w)
{
	int		i;

	free (cm_records);
	free (cm_walks);
	cm_records = records;
	cm_walks = w->block;
	pvsrow = w->pvsrow;
	phsrow = w->phsrow;
	portalopen = w->portalopen;
	trace_stack = w->trace_stack;
	node_stack = w->node_stack;
	flood_stack = w->flood_stack;
	shape_room = w->shapes;
	box_planes = NULL;
	// the map's models, and no hull (the solid leaf) for every model it does not have
	memcpy (map_cmodels, map->models, map->numcmodels * sizeof (*map_cmodels));
	for (i=map->numcmodels ; i<MAX_MAP_MODELS ; i++)
	{
		memset (&map_cmodels[i], 0, sizeof (map_cmodels[i]));
		map_cmodels[i].headnode = -1;
	}
	map_surfaces = map->surfaces;
	map_planes = map->planes;
	map_brushsides = map->brushsides;
	map_brushes = map->brushes;
	map_leafbrushes = map->leafbrushes;
	map_areaportals = map->areaportals;
	map_areas = map->areas;
	map_visibility = map->visibility;
	map_vis = (dvis_t *)map_visibility;
	map_leafs = map->leafs;
	map_nodes = map->nodes;
	map_entitystring = map->entitystring;
	numtexinfo = map->numtexinfo;
	numplanes = map->numplanes;
	numbrushsides = map->numbrushsides;
	numbrushes = map->numbrushes;
	numleafbrushes = map->numleafbrushes;
	numareaportals = map->numareaportals;
	numareas = map->numareas;
	numvisibility = map->numvisibility;
	numleafs = map->numleafs;
	numclusters = map->numclusters;
	numnodes = map->numnodes;
	numcmodels = map->numcmodels;
	numentitychars = map->numentitychars;
	emptyleaf = map->emptyleaf;
	solidleaf = map->solidleaf;
}

/*
==================
CM_Decode

The map file data, length bytes, decoded into arrays of its own. On CMB_OK they are the collision map's, and whether
clients of protocol 32 can play it is kept (CM_FitsOriginal); on a refusal, or with *fits false (the arrays could not
be had), they are freed and the collision map stays the empty map CM_LoadMap made.
==================
*/
static cmbcode_t CM_Decode (const byte *data, int length, cmberror_t *err, qboolean *fits)
{
	bspinfo_t	facts;
	cmbmap_t	map;
	cmbcode_t	code = CMB_OK;
	cmwalks_t	walks;
	byte		*records;
	int			bytes;
	qboolean	walked = false;

	BSP_ReadHeader (data, length, BSP_Layout (data, length), &facts);
	memset (&map, 0, sizeof (map));
	records = CM_AllocMap (&facts, &map, &bytes);
	if (records)
		code = CMB_Decode (data, length, &facts, &map, err);
	if (records && code == CMB_OK)
		walked = CM_AllocWalks (&map, bytes, &walks);
	*fits = records && (code != CMB_OK || walked);
	if (!walked)
	{
		free (records);
		return code;
	}
	CM_Adopt (&map, records, &walks);
	map_fits_original = BSP_FitsOriginal (&facts) && BSP_LightmapsFitOriginal (&facts, data);
	return CMB_OK;
}

/*
==================
CM_EmptyMap

The empty map: one leaf, one cluster and one area, no nodes, in blocks of its own. It is the collision map while a file
is read and after a load that is refused.
==================
*/
static void CM_EmptyMap (void)
{
	cmbmap_t	map;
	cmwalks_t	walks;
	byte		*records;
	int			bytes;

	memset (&map, 0, sizeof (map));
	map.numleafs = map.numclusters = map.numareas = 1;
	records = CM_AllocMap (NULL, &map, &bytes);
	if (!records || !CM_AllocWalks (&map, bytes, &walks))
	{
		free (records);
		Com_Error (ERR_DROP, "not enough memory for the empty map");
	}
	CM_Adopt (&map, records, &walks);
	map_fits_original = false;
}

/*
==================
CM_SourcesChanged

The files maps are read from have changed (the game folder, a link): a map of the same name that is loaded is not the file
the next load would read, so the next CM_LoadMap reads it again (a client load while the local server runs does not: it
keeps the server's map).
==================
*/
void CM_SourcesChanged (void)
{
	cm_sources_changed = true;
}

/*
==================
CM_KeepLoaded

Whether the loaded map still answers for this load. A client load keeps the map of the server that runs in this process
(reading the file again would close the server's open area portals, and the server decides which file its map is), and
the change stays marked for the server's next load of the name; otherwise a change of the files the map is read from
makes the load read it again.
==================
*/
static qboolean CM_KeepLoaded (const char *name, qboolean clientload)
{
	if (!name || !cm_records || strcmp (map_name, name))		// before the first load there is nothing to keep
		return false;
	if (!clientload && Cvar_VariableValue ("flushmap"))
		return false;
	return !cm_sources_changed || (clientload && Com_ServerState ());
}

/*
==================
CM_SourcesStale

Whether a change of the sources is still marked after a load: that load kept the loaded map and did not read the file
==================
*/
qboolean CM_SourcesStale (void)
{
	return cm_sources_changed;
}

/*
==================
CM_LoadMap

Loads in the map and all submodels
==================
*/
cmodel_t *CM_LoadMap (char *name, qboolean clientload, unsigned *checksum)
{
	byte			*buf;
	cmberror_t		err;
	cmbcode_t		code;
	qboolean		fits;
	int				length;
	static unsigned	last_checksum;

	map_noareas = Cvar_Get ("map_noareas", "0", 0);

	if (CM_KeepLoaded (name, clientload))
	{
		*checksum = last_checksum;
		if (!clientload)
		{
			memset (portalopen, 0, CMB_PortalStates (numareaportals) * sizeof (*portalopen));
			FloodAreaConnections ();
		}
		return &map_cmodels[0];		// still have the right version
	}

	cm_sources_changed = false;

	CM_EmptyMap ();
	map_name[0] = 0;

	if (!name || !name[0])
	{
		*checksum = 0;
		return &map_cmodels[0];			// cinematic servers won't have anything at all
	}

	//
	// load the file
	//
	length = FS_LoadFile (name, (void **)&buf);
	if (!buf)
		Com_Error (ERR_DROP, "Couldn't load %s", name);

	code = CM_Decode (buf, length, &err, &fits);
	if (code != CMB_ERR_SHORT)
	{
		last_checksum = LittleLong (Com_BlockChecksum (buf, length));
		*checksum = last_checksum;
	}
	FS_FreeFile (buf);

	if (!fits)
		Com_Error (ERR_DROP, "not enough memory for map %s", name);
	if (code == CMB_ERR_SHORT)
		Com_Error (ERR_DROP, "CMod_LoadBrushModel: %s is shorter than a map's header", name);
	if (code == CMB_ERR_VERSION)
		Com_Error (ERR_DROP, "CMod_LoadBrushModel: %s has wrong version number (%i should be %i)"
		, name, err.value, BSPVERSION);
	if (code != CMB_OK)
		Com_Error (ERR_DROP, "%s", err.text);

	CM_InitBoxHull ();

	memset (portalopen, 0, CMB_PortalStates (numareaportals) * sizeof (*portalopen));
	FloodAreaConnections ();

	strcpy (map_name, name);

	return &map_cmodels[0];
}

/*
==================
CM_FitsOriginal

Whether the loaded map is one clients of protocol 32 can play: its lumps and counts are within what they load
(BSP_FitsOriginal) and every face's lightmap is one their renderer builds (BSP_LightmapsFitOriginal). False with no map
loaded (none asked for, or a refused load)
==================
*/
qboolean CM_FitsOriginal (void)
{
	return map_fits_original;
}

/*
==================
CM_InlineModel
==================
*/
cmodel_t	*CM_InlineModel (char *name)
{
	int		num;

	if (!name || name[0] != '*')
		Com_Error (ERR_DROP, "CM_InlineModel: bad name");
	num = atoi (name+1);
	if (num < 1 || num >= numcmodels)		// the message says which and what the loaded map has
		Com_Error (ERR_DROP, "CM_InlineModel: bad number: %s, map \"%s\" has %d brush models", name, map_name, numcmodels);

	return &map_cmodels[num];
}

int		CM_NumClusters (void)
{
	return numclusters;
}

int		CM_NumAreas (void)
{
	return numareas;
}

int		CM_NumInlineModels (void)
{
	return numcmodels;
}

int		CM_NumTextures (void)
{
	return numtexinfo;
}

const char	*CM_TextureName (int i)
{
	if (i < 0 || i >= numtexinfo)
		return "";
	return map_surfaces[i].rname;
}

char	*CM_EntityString (void)
{
	return map_entitystring;
}

int		CM_LeafCluster (int leafnum)
{
	if (leafnum < 0 || leafnum >= numleafs)
		Com_Error (ERR_DROP, "CM_LeafCluster: bad number");
	return map_leafs[leafnum].cluster;
}

int		CM_LeafArea (int leafnum)
{
	if (leafnum < 0 || leafnum >= numleafs)
		Com_Error (ERR_DROP, "CM_LeafArea: bad number");
	return map_leafs[leafnum].area;
}

//=======================================================================


/*
===================
CM_InitBoxHull

Set up the planes and nodes so that the six floats of a bounding box
can just be stored out and get a proper clipping hull structure.
===================
*/
void CM_InitBoxHull (void)
{
	int			i;
	int			side;
	cnode_t		*c;
	cplane_t	*p;
	cbrushside_t	*s;

	if (!cm_records)
		CM_EmptyMap ();		// no map was loaded: the empty map's arrays
	box_headnode = numnodes;
	box_planes = &map_planes[numplanes];

	box_brush = &map_brushes[numbrushes];
	box_brush->numsides = 6;
	box_brush->firstbrushside = numbrushsides;
	box_brush->contents = CONTENTS_MONSTER;

	box_leaf = &map_leafs[numleafs];
	box_leaf->contents = CONTENTS_MONSTER;
	box_leaf->firstleafbrush = numleafbrushes;
	box_leaf->numleafbrushes = 1;

	map_leafbrushes[numleafbrushes] = numbrushes;

	for (i=0 ; i<6 ; i++)
	{
		side = i&1;

		// brush sides
		s = &map_brushsides[numbrushsides+i];
		s->plane = 	map_planes + (numplanes+i*2+side);
		s->surface = &nullsurface;

		// nodes
		c = &map_nodes[box_headnode+i];
		c->plane = map_planes + (numplanes+i*2);
		c->children[side] = -1 - emptyleaf;
		if (i != 5)
			c->children[side^1] = box_headnode+i + 1;
		else
			c->children[side^1] = -1 - numleafs;

		// planes
		p = &box_planes[i*2];
		p->type = i>>1;
		p->signbits = 0;
		VectorClear (p->normal);
		p->normal[i>>1] = 1;

		p = &box_planes[i*2+1];
		p->type = 3 + (i>>1);
		p->signbits = 0;
		VectorClear (p->normal);
		p->normal[i>>1] = -1;
	}	
}


/*
===================
CM_HeadnodeForBox

To keep everything totally uniform, bounding boxes are turned into small
BSP trees instead of being compared directly.
Before any map has loaded, the hull is built in the empty map's arrays.
===================
*/
int	CM_HeadnodeForBox (vec3_t mins, vec3_t maxs)
{
	if (!box_planes)
		CM_InitBoxHull ();

	box_planes[0].dist = maxs[0];
	box_planes[1].dist = -maxs[0];
	box_planes[2].dist = mins[0];
	box_planes[3].dist = -mins[0];
	box_planes[4].dist = maxs[1];
	box_planes[5].dist = -maxs[1];
	box_planes[6].dist = mins[1];
	box_planes[7].dist = -mins[1];
	box_planes[8].dist = maxs[2];
	box_planes[9].dist = -maxs[2];
	box_planes[10].dist = mins[2];
	box_planes[11].dist = -mins[2];

	return box_headnode;
}


/*
==================
CM_PointLeafnum_r

==================
*/
int CM_PointLeafnum_r (vec3_t p, int num)
{
	float		d;
	cnode_t		*node;
	cplane_t	*plane;

	while (num >= 0)
	{
		node = map_nodes + num;
		plane = node->plane;
		
		if (plane->type < 3)
			d = p[plane->type] - plane->dist;
		else
			d = DotProduct (plane->normal, p) - plane->dist;
		if (d < 0)
			num = node->children[1];
		else
			num = node->children[0];
	}

	c_pointcontents++;		// optimize counter

	return -1 - num;
}

int CM_PointLeafnum (vec3_t p)
{
	if (!numplanes)
		return 0;		// sound may call this without map loaded
	return CM_PointLeafnum_r (p, 0);
}



/*
=============
CM_BoxLeafnums

Fills in a list of all the leafs touched
=============
*/
int		leaf_count, leaf_maxcount;
int		*leaf_list;
float	*leaf_mins, *leaf_maxs;
int		leaf_topnode;

void CM_BoxLeafnums_r (int nodenum)
{
	cplane_t	*plane;
	cnode_t		*node;
	int		s, top = 0;

	while (1)
	{
		if (nodenum < 0)
		{
			if (leaf_count >= leaf_maxcount)
				return;		// the list is full: the rest of the walk would add nothing to it
			leaf_list[leaf_count++] = -1 - nodenum;
			if (!top)
				return;
			nodenum = node_stack[--top];
			continue;
		}

		node = &map_nodes[nodenum];
		plane = node->plane;
		s = BOX_ON_PLANE_SIDE(leaf_mins, leaf_maxs, plane);
		if (s == 1)
			nodenum = node->children[0];
		else if (s == 2)
			nodenum = node->children[1];
		else
		{	// go down both, the front first
			if (leaf_topnode == -1)
				leaf_topnode = nodenum;
			node_stack[top++] = node->children[1];
			nodenum = node->children[0];
		}

	}
}

int	CM_BoxLeafnums_headnode (vec3_t mins, vec3_t maxs, int *list, int listsize, int headnode, int *topnode)
{
	leaf_list = list;
	leaf_count = 0;
	leaf_maxcount = listsize;
	leaf_mins = mins;
	leaf_maxs = maxs;

	leaf_topnode = -1;

	CM_BoxLeafnums_r (headnode);

	// the bounds and the list are the caller's, and only the walk reads them
	leaf_mins = leaf_maxs = NULL;
	leaf_list = NULL;
	if (topnode)
		*topnode = leaf_topnode;

	return leaf_count;
}

int	CM_BoxLeafnums (vec3_t mins, vec3_t maxs, int *list, int listsize, int *topnode)
{
	return CM_BoxLeafnums_headnode (mins, maxs, list,
		listsize, map_cmodels[0].headnode, topnode);
}



/*
==================
CM_PointContents

==================
*/
int CM_PointContents (vec3_t p, int headnode)
{
	int		l;

	if (!numnodes)	// map not loaded
		return 0;

	l = CM_PointLeafnum_r (p, headnode);

	return map_leafs[l].contents;
}

/*
==================
CM_TransformedPointContents

Handles offseting and rotation of the end points for moving and
rotating entities
==================
*/
int	CM_TransformedPointContents (vec3_t p, int headnode, vec3_t origin, vec3_t angles)
{
	vec3_t		p_l;
	vec3_t		temp;
	vec3_t		forward, right, up;
	int			l;

	// subtract origin offset
	VectorSubtract (p, origin, p_l);

	// rotate start and end into the models frame of reference
	if (headnode != box_headnode && 
	(angles[0] || angles[1] || angles[2]) )
	{
		AngleVectors (angles, forward, right, up);

		VectorCopy (p_l, temp);
		p_l[0] = DotProduct (temp, forward);
		p_l[1] = -DotProduct (temp, right);
		p_l[2] = DotProduct (temp, up);
	}

	l = CM_PointLeafnum_r (p_l, headnode);

	return map_leafs[l].contents;
}


/*
===============================================================================

BOX TRACING

===============================================================================
*/

// 1/32 epsilon to keep floating point happy
#define	DIST_EPSILON	(0.03125)

vec3_t	trace_start, trace_end;
vec3_t	trace_mins, trace_maxs;
vec3_t	trace_extents;

trace_t	trace_trace;
int		trace_contents;
qboolean	trace_ispoint;		// optimized case
static const cmobody_t	*trace_body;	// the box of the oriented trace that is walking; NULL for every other trace
static float			trace_radius;	// the radius of the sphere trace that is walking

// a shaped trace's clip of one brush and its position test in one brush, which the walk calls in place of the box's
typedef struct
{
	void	(*clip) (cbrush_t *brush);
	void	(*test) (cbrush_t *brush);
} cmshapeclip_t;

static const cmshapeclip_t	*trace_clip;	// the shaped trace that is walking; NULL for every box trace

// a brush's clip so far: where the sweep enters and leaves its planes
typedef struct
{
	float		enterfrac, leavefrac;
	int			enter;				// the plane entered last (the caller's number for it), or -1
	qboolean	getout, startout;	// the end, the start is in front of a plane
} cmclip_t;

static const cmclip_t	clip_none = {-1, 1, -1, false, false};	// a clip before its first plane

/*
================
CM_ClipPlane

One plane of a brush in the clip, with the start d1 and the end d2 in front of it (the plane moved out by the box); the
box and the oriented clips share it. False when the sweep is completely in front of it: it misses the brush.
================
*/
static qboolean CM_ClipPlane (cmclip_t *c, float d1, float d2, int index)
{
	float	f;

	if (d2 > 0)
		c->getout = true;	// endpoint is not in solid
	if (d1 > 0)
		c->startout = true;

	// if completely in front of face, no intersection
	if (d1 > 0 && d2 >= d1)
		return false;

	if (d1 <= 0 && d2 <= 0)
		return true;

	// crosses face
	if (d1 > d2)
	{	// enter
		f = (d1-DIST_EPSILON) / (d1-d2);
		// a box counts every plane it enters: from within DIST_EPSILON, f can be -1 or less, and a box sliding
		// along a face would otherwise end inside it. A point keeps Kingpin 1.21's rule, where such an entry does
		// not count (a particle sliding along a floor slips under it)
		if ((!trace_ispoint && c->enter == -1) || f > c->enterfrac)
		{
			c->enterfrac = f;
			c->enter = index;
		}
	}
	else
	{	// leave
		f = (d1+DIST_EPSILON) / (d1-d2);
		if (f < c->leavefrac)
			c->leavefrac = f;
	}
	return true;
}

// whether the clip enters the brush before it leaves it and nearer than the trace's hit so far
static qboolean CM_ClipHits (const cmclip_t *c, const trace_t *trace)
{
	return c->enter != -1 && c->enterfrac < c->leavefrac && c->enterfrac < trace->fraction;
}

/*
================
CM_ClipEnd

The end of a brush's clip: start solid (and all solid when the end is inside too) when the start is behind every
plane; else, when it hits the brush (CM_ClipHits), the hit with the plane, surface and contents given
================
*/
static void CM_ClipEnd (const cmclip_t *c, trace_t *trace, const cplane_t *plane, csurface_t *surface, int contents)
{
	if (!c->startout)
	{	// original point was inside brush
		trace->startsolid = true;
		if (!c->getout)
			trace->allsolid = true;
		return;
	}
	if (CM_ClipHits (c, trace))
	{
		trace->fraction = c->enterfrac < 0 ? 0 : c->enterfrac;
		trace->plane = *plane;
		trace->surface = surface;
		trace->contents = contents;
	}
}

/*
================
CM_ClipBoxToBrush
================
*/
void CM_ClipBoxToBrush (vec3_t mins, vec3_t maxs, vec3_t p1, vec3_t p2,
					  trace_t *trace, cbrush_t *brush)
{
	int			i, j;
	cplane_t	*plane;
	float		dist;
	vec3_t		ofs;
	float		d1, d2;
	cbrushside_t	*side;
	cmclip_t	c = clip_none;

	if (!brush->numsides)
		return;

	c_brush_traces++;

	for (i=0 ; i<brush->numsides ; i++)
	{
		side = &map_brushsides[brush->firstbrushside+i];
		plane = side->plane;

		// FIXME: special case for axial

		if (!trace_ispoint)
		{	// general box case

			// push the plane out apropriately for mins/maxs

			// FIXME: use signbits into 8 way lookup for each mins/maxs
			for (j=0 ; j<3 ; j++)
			{
				if (plane->normal[j] < 0)
					ofs[j] = maxs[j];
				else
					ofs[j] = mins[j];
			}
			dist = DotProduct (ofs, plane->normal);
			dist = plane->dist - dist;
		}
		else
		{	// special point case
			dist = plane->dist;
		}

		d1 = DotProduct (p1, plane->normal) - dist;
		d2 = DotProduct (p2, plane->normal) - dist;

		if (!CM_ClipPlane (&c, d1, d2, i))
			return;
	}

	side = &map_brushsides[brush->firstbrushside + (c.enter == -1 ? 0 : c.enter)];
	CM_ClipEnd (&c, trace, side->plane, &side->surface->c, brush->contents);
}

/*
================
CM_TestBoxInBrush
================
*/
void CM_TestBoxInBrush (vec3_t mins, vec3_t maxs, vec3_t p1,
					  trace_t *trace, cbrush_t *brush)
{
	int			i, j;
	cplane_t	*plane;
	float		dist;
	vec3_t		ofs;
	float		d1;
	cbrushside_t	*side;

	if (!brush->numsides)
		return;

	for (i=0 ; i<brush->numsides ; i++)
	{
		side = &map_brushsides[brush->firstbrushside+i];
		plane = side->plane;

		// FIXME: special case for axial

		// general box case

		// push the plane out apropriately for mins/maxs

		// FIXME: use signbits into 8 way lookup for each mins/maxs
		for (j=0 ; j<3 ; j++)
		{
			if (plane->normal[j] < 0)
				ofs[j] = maxs[j];
			else
				ofs[j] = mins[j];
		}
		dist = DotProduct (ofs, plane->normal);
		dist = plane->dist - dist;

		d1 = DotProduct (p1, plane->normal) - dist;

		// if completely in front of face, no intersection
		if (d1 > 0)
			return;

	}

	// inside this brush
	trace->startsolid = trace->allsolid = true;
	trace->fraction = 0;
	trace->contents = brush->contents;
}

// the least normal . q over the points q of the shape that is walking, from its centre: the oriented box's corner pick,
// or the sphere's -radius
static float CM_ShapeLow (const vec3_t normal)
{
	return trace_body ? CMO_Low (trace_body, normal) : -trace_radius;
}

/*
================
CM_ShapeSides

The first pass of a shaped clip: the brush's own sides, each moved out by the shape (CM_ShapeLow) as CM_ClipBoxToBrush
moves it for a box; *nearest gets the side the start is nearest to (the greatest distance in front). False when the
sweep is completely in front of a side.
================
*/
static qboolean CM_ShapeSides (const cbrush_t *brush, cmclip_t *c, int *nearest)
{
	int			i;
	cplane_t	*plane;
	float		dist, d1, d2, most = 0;

	*nearest = 0;
	for (i=0 ; i<brush->numsides ; i++)
	{
		plane = map_brushsides[brush->firstbrushside+i].plane;
		dist = plane->dist - CM_ShapeLow (plane->normal);
		d1 = DotProduct (trace_start, plane->normal) - dist;
		d2 = DotProduct (trace_end, plane->normal) - dist;
		if (i == 0 || d1 > most)
		{
			most = d1;
			*nearest = i;
		}

		if (!CM_ClipPlane (c, d1, d2, i))
			return false;
	}
	return true;
}

// whether the trace's start is in front of one of the brush's sides moved out by the shape: outside the brush
static qboolean CM_ShapeOutside (const cbrush_t *brush)
{
	int			i;
	cplane_t	*plane;
	float		dist;

	for (i=0 ; i<brush->numsides ; i++)
	{
		plane = map_brushsides[brush->firstbrushside+i].plane;
		dist = plane->dist - CM_ShapeLow (plane->normal);
		if (DotProduct (trace_start, plane->normal) - dist > 0)
			return true;
	}
	return false;
}

// the brush's planes into shape_room.sides, 4 floats a side (normal, dist): the input of the shapes' clips
static void CM_CopySides (const cbrush_t *brush)
{
	int			i;
	cplane_t	*plane;
	float		*out;

	for (i=0 ; i<brush->numsides ; i++)
	{
		plane = map_brushsides[brush->firstbrushside+i].plane;
		out = shape_room.sides + 4 * i;
		VectorCopy (plane->normal, out);
		out[3] = plane->dist;
	}
}

// the planes that separate the oriented box from the brush where it meets an edge or a corner, into
// shape_room.planes: how many, or -1 when the brush's corners cannot be found (CMO_Separate)
static int CM_SeparatingPlanes (const cbrush_t *brush)
{
	CM_CopySides (brush);
	return CMO_Separate (trace_body, shape_room.sides, brush->numsides, shape_room.scratch, shape_room.planes);
}

/*
================
CM_OrientedSeparate

The second pass of the oriented clip: the separating planes, numbered after the brush's sides, moved out by the box as
its sides are. False when the sweep is completely in front of one; with none found the brush's own sides decide.
================
*/
static qboolean CM_OrientedSeparate (const cbrush_t *brush, cmclip_t *c)
{
	int			i, count = CM_SeparatingPlanes (brush);
	cmhplane_t	*p;
	float		dist, d1, d2;

	for (i=0 ; i<count ; i++)
	{
		p = &shape_room.planes[i];
		dist = p->dist - CMO_Low (trace_body, p->normal);
		d1 = DotProduct (trace_start, p->normal) - dist;
		d2 = DotProduct (trace_end, p->normal) - dist;

		if (!CM_ClipPlane (c, d1, d2, brush->numsides + i))
			return false;
	}
	return true;
}

// a hull's plane (a separating plane, or the plane that touches a sphere) as a map plane, for a trace's answer
static void CM_HullPlane (const cmhplane_t *p, cplane_t *out)
{
	memset (out, 0, sizeof (*out));
	VectorCopy (p->normal, out->normal);
	out->dist = p->dist;
	out->type = p->type;
	out->signbits = p->signbits;
}

/*
================
CM_ClipOrientedToBrush

The oriented box's sweep against a brush: by its own sides first, which never give less contact than the whole set, so
the separating planes are clipped only when the sides give a hit nearer than the trace's or the start inside. A hit's
plane is the brush side's, or the separating plane with the surface of the side the first pass entered last (none
entered: the side the start is nearest to).
================
*/
static void CM_ClipOrientedToBrush (cbrush_t *brush)
{
	cmclip_t		c = clip_none;
	cbrushside_t	*side;
	cplane_t		separating;
	const cplane_t	*plane;
	int				lead;

	if (!brush->numsides)
		return;

	c_brush_traces++;

	if (!CM_ShapeSides (brush, &c, &lead))
		return;
	if (c.startout && !CM_ClipHits (&c, &trace_trace))
		return;		// the separating planes can only take contact away
	if (c.enter != -1)
		lead = c.enter;

	if (!CM_OrientedSeparate (brush, &c))
		return;

	side = &map_brushsides[brush->firstbrushside+lead];
	plane = side->plane;
	if (c.enter >= brush->numsides)
	{
		CM_HullPlane (&shape_room.planes[c.enter - brush->numsides], &separating);
		plane = &separating;
	}
	CM_ClipEnd (&c, &trace_trace, plane, &side->surface->c, brush->contents);
}

/*
================
CM_TestOrientedInBrush

The oriented box at the trace's start is inside the brush when it is behind each of its sides and each separating plane,
each moved out by the box
================
*/
static void CM_TestOrientedInBrush (cbrush_t *brush)
{
	int			i, count;
	cmhplane_t	*p;
	float		dist;

	if (!brush->numsides || CM_ShapeOutside (brush))
		return;

	count = CM_SeparatingPlanes (brush);
	for (i=0 ; i<count ; i++)
	{
		p = &shape_room.planes[i];
		dist = p->dist - CMO_Low (trace_body, p->normal);
		if (DotProduct (trace_start, p->normal) - dist > 0)
			return;
	}

	// inside this brush
	trace_trace.startsolid = trace_trace.allsolid = true;
	trace_trace.fraction = 0;
	trace_trace.contents = brush->contents;
}

static const cmshapeclip_t	oriented_clip = {CM_ClipOrientedToBrush, CM_TestOrientedInBrush};

// the sphere's sweep from start to end, stopping DIST_EPSILON before the brush rounded by the radius
static void CM_SphereSweep (cmsweep_t *sweep, const vec3_t start, const vec3_t end)
{
	VectorCopy (start, sweep->start);
	VectorCopy (end, sweep->end);
	sweep->radius = trace_radius;
	sweep->stop = DIST_EPSILON;
}

// whether the sphere, where the first pass enters side c->enter, touches that side's face: the point it touches on the
// side's plane, p(max (f, 0)) - (radius + DIST_EPSILON) n, is behind every other side (CMS_Inside, on the brush's planes
// in shape_room.sides)
static qboolean CM_TouchesFace (const cbrush_t *brush, const cmclip_t *c)
{
	const cplane_t	*plane = map_brushsides[brush->firstbrushside+c->enter].plane;
	float			f = c->enterfrac > 0 ? c->enterfrac : 0, reach = trace_radius + DIST_EPSILON;
	vec3_t			q;
	int				i;

	for (i=0 ; i<3 ; i++)
		q[i] = trace_start[i] + f * (trace_end[i] - trace_start[i]) - reach * plane->normal[i];
	return CMS_Inside (shape_room.sides, brush->numsides, c->enter, q);
}

// the end of a sphere's clip by the brush rounded by the radius (CMS_Clip's answer): a face's hit is its side's plane and
// surface, an edge's or a corner's the plane that touches the sphere there, with the surface of side lead
static void CM_RoundedEnd (const cmsclip_t *round, const cbrush_t *brush, int lead)
{
	cmclip_t		c = clip_none;
	int				index = round->face >= 0 ? round->face : lead;
	cbrushside_t	*side = &map_brushsides[brush->firstbrushside+index];
	cplane_t		touching;
	const cplane_t	*plane = side->plane;

	c.startout = round->startout;
	c.getout = round->getout;
	if (round->hit)
	{
		c.enter = index;
		c.enterfrac = round->fraction;
	}
	if (round->face < 0)
	{
		CM_HullPlane (&round->plane, &touching);
		plane = &touching;
	}
	CM_ClipEnd (&c, &trace_trace, plane, &side->surface->c, brush->contents);
}

/*
================
CM_ClipSphereToBrush

The sphere's sweep against a brush: by its sides moved out by the radius first, which never give less contact than the
brush rounded by the radius, so the rounding is looked at only when they give a hit nearer than the trace's or the start
inside. A hit where the sphere touches the entered side's face is the sides' own; else the brush rounded by the radius
decides (CMS_Clip), or its sides alone when its corners cannot be found. The plane of an edge's or a corner's hit has
the surface of the side the first pass entered last (none entered: the side the start is nearest to).
================
*/
static void CM_ClipSphereToBrush (cbrush_t *brush)
{
	cmclip_t		c = clip_none;
	cbrushside_t	*side;
	cmsweep_t		sweep;
	cmsclip_t		round;
	int				lead;

	if (!brush->numsides)
		return;

	c_brush_traces++;

	if (!CM_ShapeSides (brush, &c, &lead))
		return;
	if (c.startout && !CM_ClipHits (&c, &trace_trace))
		return;		// the rounding can only take contact away
	if (c.enter != -1)
		lead = c.enter;

	CM_CopySides (brush);
	if (!c.startout || !CM_TouchesFace (brush, &c))
	{
		CM_SphereSweep (&sweep, trace_start, trace_end);
		if (CMS_Clip (&sweep, shape_room.sides, brush->numsides, shape_room.scratch, &round))
		{
			CM_RoundedEnd (&round, brush, lead);
			return;
		}
	}

	side = &map_brushsides[brush->firstbrushside+lead];
	CM_ClipEnd (&c, &trace_trace, side->plane, &side->surface->c, brush->contents);
}

/*
================
CM_TestSphereInBrush

The sphere at the trace's start is inside the brush when it is behind each of its sides moved out by the radius and,
where the brush's corners are found, within the radius of the brush
================
*/
static void CM_TestSphereInBrush (cbrush_t *brush)
{
	cmsweep_t	sweep;
	cmsclip_t	round;

	if (!brush->numsides || CM_ShapeOutside (brush))
		return;

	CM_CopySides (brush);
	CM_SphereSweep (&sweep, trace_start, trace_start);
	if (CMS_Clip (&sweep, shape_room.sides, brush->numsides, shape_room.scratch, &round) && round.startout)
		return;		// beside an edge or a corner, in the sides' overshoot

	// inside this brush
	trace_trace.startsolid = trace_trace.allsolid = true;
	trace_trace.fraction = 0;
	trace_trace.contents = brush->contents;
}

static const cmshapeclip_t	sphere_clip = {CM_ClipSphereToBrush, CM_TestSphereInBrush};


/*
================
CM_TraceToLeaf
================
*/
void CM_TraceToLeaf (int leafnum)
{
	int			k;
	int			brushnum;
	cleaf_t		*leaf;
	cbrush_t	*b;

	leaf = &map_leafs[leafnum];
	if ( !(leaf->contents & trace_contents))
		return;
	// trace line against all brushes in the leaf
	for (k=0 ; k<leaf->numleafbrushes ; k++)
	{
		brushnum = map_leafbrushes[leaf->firstleafbrush+k];
		b = &map_brushes[brushnum];
		if (b->checkcount == checkcount)
			continue;	// already checked this brush in another leaf
		b->checkcount = checkcount;

		if ( !(b->contents & trace_contents))
			continue;
		if (trace_clip)
			trace_clip->clip (b);
		else
			CM_ClipBoxToBrush (trace_mins, trace_maxs, trace_start, trace_end, &trace_trace, b);
		if (!trace_trace.fraction)
			return;
	}

}


/*
================
CM_TestInLeaf
================
*/
void CM_TestInLeaf (int leafnum)
{
	int			k;
	int			brushnum;
	cleaf_t		*leaf;
	cbrush_t	*b;

	leaf = &map_leafs[leafnum];
	if ( !(leaf->contents & trace_contents))
		return;
	// trace line against all brushes in the leaf
	for (k=0 ; k<leaf->numleafbrushes ; k++)
	{
		brushnum = map_leafbrushes[leaf->firstleafbrush+k];
		b = &map_brushes[brushnum];
		if (b->checkcount == checkcount)
			continue;	// already checked this brush in another leaf
		b->checkcount = checkcount;

		if ( !(b->contents & trace_contents))
			continue;
		if (trace_clip)
			trace_clip->test (b);
		else
			CM_TestBoxInBrush (trace_mins, trace_maxs, trace_start, &trace_trace, b);
		if (!trace_trace.fraction)
			return;
	}

}


/*
==================
CM_HullDistances

The distances of the points p1 and p2 from the plane, into *t1 and *t2; returns the offset of the trace's box from it
==================
*/
static float CM_HullDistances (const cplane_t *plane, const float *p1, const float *p2, float *t1, float *t2)
{
	if (plane->type < 3)
	{
		*t1 = p1[plane->type] - plane->dist;
		*t2 = p2[plane->type] - plane->dist;
		return trace_extents[plane->type];
	}
	*t1 = DotProduct (plane->normal, p1) - plane->dist;
	*t2 = DotProduct (plane->normal, p2) - plane->dist;
	if (trace_ispoint)
		return 0;
	return fabs(trace_extents[0]*plane->normal[0]) +
		fabs(trace_extents[1]*plane->normal[1]) +
		fabs(trace_extents[2]*plane->normal[2]);
}

/*
==================
CM_RecursiveHullCheck

The part p1f to p2f of the trace, from p1 to p2, through the tree from node num: where it crosses a node, the near side
first and the far side, kept on the stack, after it; a part that starts past the nearest hit so far is not looked at
==================
*/
void CM_RecursiveHullCheck (int num, float p1f, float p2f, vec3_t p1, vec3_t p2)
{
	cnode_t		*node;
	float		t1, t2, offset;
	float		frac, frac2;
	float		idist;
	int			i;
	vec3_t		start, end;
	int			side;
	int			top = 0;
	cmtrace_t	*later;

	if (trace_trace.fraction <= p1f)
		return;		// already hit something nearer
	VectorCopy (p1, start);
	VectorCopy (p2, end);

	while (1)
	{
		// if < 0, we are in a leaf node
		if (num < 0)
		{
			CM_TraceToLeaf (-1-num);
			do
			{
				if (!top)
					return;
				later = &trace_stack[--top];
			} while (trace_trace.fraction <= later->p1f);		// already hit something nearer
			num = later->num;
			p1f = later->p1f;
			p2f = later->p2f;
			VectorCopy (later->p1, start);
			VectorCopy (later->p2, end);
			continue;
		}

		//
		// find the point distances to the seperating plane
		// and the offset for the size of the box
		//
		node = map_nodes + num;
		offset = CM_HullDistances (node->plane, start, end, &t1, &t2);

		// see which sides we need to consider
		if (t1 >= offset && t2 >= offset)
		{
			num = node->children[0];
			continue;
		}
		if (t1 < -offset && t2 < -offset)
		{
			num = node->children[1];
			continue;
		}

		// put the crosspoint DIST_EPSILON pixels on the near side
		if (t1 < t2)
		{
			idist = 1.0/(t1-t2);
			side = 1;
			frac2 = (t1 + offset + DIST_EPSILON)*idist;
			frac = (t1 - offset + DIST_EPSILON)*idist;
		}
		else if (t1 > t2)
		{
			idist = 1.0/(t1-t2);
			side = 0;
			frac2 = (t1 - offset - DIST_EPSILON)*idist;
			frac = (t1 + offset + DIST_EPSILON)*idist;
		}
		else
		{
			side = 0;
			frac = 1;
			frac2 = 0;
		}

		// go past the node: later
		if (frac2 < 0)
			frac2 = 0;
		if (frac2 > 1)
			frac2 = 1;

		later = &trace_stack[top++];
		later->num = node->children[side^1];
		later->p1f = p1f + (p2f - p1f)*frac2;
		for (i=0 ; i<3 ; i++)
			later->p1[i] = start[i] + frac2*(end[i] - start[i]);
		later->p2f = p2f;
		VectorCopy (end, later->p2);

		// move up to the node
		if (frac < 0)
			frac = 0;
		if (frac > 1)
			frac = 1;

		p2f = p1f + (p2f - p1f)*frac;
		for (i=0 ; i<3 ; i++)
			end[i] = start[i] + frac*(end[i] - start[i]);
		num = node->children[side];
	}
}



//======================================================================

/*
==================
CM_TraceBegin

The default answer (nothing hit) in trace_trace, the statistics, and the start, end and mask for the walk. False when no
map is loaded: the default answer is the answer.
==================
*/
static qboolean CM_TraceBegin (const vec3_t start, const vec3_t end, int brushmask)
{
	checkcount++;		// for multi-check avoidance

	c_traces++;			// for statistics, may be zeroed

	// fill in a default trace
	memset (&trace_trace, 0, sizeof(trace_trace));
	trace_trace.fraction = 1;
	trace_trace.surface = &(nullsurface.c);

	if (!numnodes)	// map not loaded
		return false;

	trace_contents = brushmask;
	VectorCopy (start, trace_start);
	VectorCopy (end, trace_end);
	return true;
}

/*
==================
CM_PositionTest

A trace whose start is its end: the brushes of the first 1,024 leaves the box mins..maxs at start reaches, and one unit
more, under the head node
==================
*/
static void CM_PositionTest (const vec3_t start, const vec3_t mins, const vec3_t maxs, int headnode)
{
	int		leafs[1024];
	int		i, numleafs;
	vec3_t	c1, c2;
	int		topnode;

	VectorAdd (start, mins, c1);
	VectorAdd (start, maxs, c2);
	for (i=0 ; i<3 ; i++)
	{
		c1[i] -= 1;
		c2[i] += 1;
	}

	numleafs = CM_BoxLeafnums_headnode (c1, c2, leafs, 1024, headnode, &topnode);
	for (i=0 ; i<numleafs ; i++)
	{
		CM_TestInLeaf (leafs[i]);
		if (trace_trace.allsolid)
			break;
	}
	VectorCopy (start, trace_trace.endpos);
}

// the end point of a sweep from start to end, at the trace's fraction
static void CM_TraceEnd (const vec3_t start, const vec3_t end)
{
	int		i;

	if (trace_trace.fraction == 1)
	{
		VectorCopy (end, trace_trace.endpos);
	}
	else
	{
		for (i=0 ; i<3 ; i++)
			trace_trace.endpos[i] = start[i] + trace_trace.fraction * (end[i] - start[i]);
	}
}

/*
==================
CM_BoxTrace
==================
*/
trace_t		CM_BoxTrace (vec3_t start, vec3_t end,
						  vec3_t mins, vec3_t maxs,
						  int headnode, int brushmask)
{
	if (!CM_TraceBegin (start, end, brushmask))
		return trace_trace;

	VectorCopy (mins, trace_mins);
	VectorCopy (maxs, trace_maxs);

	//
	// check for position test special case
	//
	if (start[0] == end[0] && start[1] == end[1] && start[2] == end[2])
	{
		CM_PositionTest (start, mins, maxs, headnode);
		return trace_trace;
	}

	//
	// check for point special case
	//
	if (mins[0] == 0 && mins[1] == 0 && mins[2] == 0
		&& maxs[0] == 0 && maxs[1] == 0 && maxs[2] == 0)
	{
		trace_ispoint = true;
		VectorClear (trace_extents);
	}
	else
	{
		trace_ispoint = false;
		trace_extents[0] = -mins[0] > maxs[0] ? -mins[0] : maxs[0];
		trace_extents[1] = -mins[1] > maxs[1] ? -mins[1] : maxs[1];
		trace_extents[2] = -mins[2] > maxs[2] ? -mins[2] : maxs[2];
	}

	//
	// general sweeping through world
	//
	CM_RecursiveHullCheck (headnode, 0, 1, start, end);

	CM_TraceEnd (start, end);
	return trace_trace;
}


/*
==================
CM_TransformedBoxTrace

Handles offseting and rotation of the end points for moving and
rotating entities
==================
*/
#ifdef _MSC_VER
#pragma optimize( "", off )
#endif

// v taken into a model's frame of reference, whose axes are forward, right and up
static void CM_TurnIn (vec3_t v, const vec3_t forward, const vec3_t right, const vec3_t up)
{
	vec3_t	temp;

	VectorCopy (v, temp);
	v[0] = DotProduct (temp, forward);
	v[1] = -DotProduct (temp, right);
	v[2] = DotProduct (temp, up);
}

// v turned back out of that frame into the world: the inverse of CM_TurnIn's rotation is its transpose
static void CM_TurnOut (vec3_t v, const vec3_t forward, const vec3_t right, const vec3_t up)
{
	vec3_t	temp;
	int		i;

	VectorCopy (v, temp);
	for (i=0 ; i<3 ; i++)
		v[i] = temp[0]*forward[i] - temp[1]*right[i] + temp[2]*up[i];
}

trace_t		CM_TransformedBoxTrace (vec3_t start, vec3_t end,
						  vec3_t mins, vec3_t maxs,
						  int headnode, int brushmask,
						  vec3_t origin, vec3_t angles)
{
	trace_t		trace;
	vec3_t		start_l, end_l;
	vec3_t		forward, right, up;
	qboolean	rotated;

	// subtract origin offset
	VectorSubtract (start, origin, start_l);
	VectorSubtract (end, origin, end_l);

	// rotate start and end into the models frame of reference
	if (headnode != box_headnode && 
	(angles[0] || angles[1] || angles[2]) )
		rotated = true;
	else
		rotated = false;

	if (rotated)
	{
		AngleVectors (angles, forward, right, up);
		CM_TurnIn (start_l, forward, right, up);
		CM_TurnIn (end_l, forward, right, up);
	}

	// sweep the box through the model
	trace = CM_BoxTrace (start_l, end_l, mins, maxs, headnode, brushmask);

	if (rotated && trace.fraction != 1.0)
		CM_TurnOut (trace.plane.normal, forward, right, up);

	trace.endpos[0] = start[0] + trace.fraction * (end[0] - start[0]);
	trace.endpos[1] = start[1] + trace.fraction * (end[1] - start[1]);
	trace.endpos[2] = start[2] + trace.fraction * (end[2] - start[2]);

	return trace;
}

#ifdef _MSC_VER
#pragma optimize( "", on )
#endif


/*
==================
CM_ShapeWalk

The rest of a shaped trace that CM_TraceBegin began: the walk with the shape's bounds (mins, maxs) made symmetric as its
extents, each brush clipped (or, for a position test, tested) by the shape's own functions
==================
*/
static void CM_ShapeWalk (const vec3_t start, const vec3_t end, const vec3_t mins, const vec3_t maxs, int headnode,
						  const cmshapeclip_t *shape)
{
	int		i;

	trace_ispoint = false;
	for (i=0 ; i<3 ; i++)
		trace_extents[i] = -mins[i] > maxs[i] ? -mins[i] : maxs[i];

	trace_clip = shape;
	if (start[0] == end[0] && start[1] == end[1] && start[2] == end[2])
		CM_PositionTest (start, mins, maxs, headnode);
	else
	{
		CM_RecursiveHullCheck (headnode, 0, 1, trace_start, trace_end);
		CM_TraceEnd (start, end);
	}
	trace_clip = NULL;
}

// whether a box with axes of its own is of no size: a point
static qboolean CM_BoxPoint (const cmobox_t *box)
{
	return box->mins[0] == 0 && box->mins[1] == 0 && box->mins[2] == 0
		&& box->maxs[0] == 0 && box->maxs[1] == 0 && box->maxs[2] == 0;
}

/*
==================
CM_OrientedBoxTrace

CM_BoxTrace for a box with axes of its own: the walk takes the box's bounds made symmetric, and each brush is clipped by
CM_ClipOrientedToBrush (tested by CM_TestOrientedInBrush for a position test). A box of no size is a point, which
CM_BoxTrace answers.
==================
*/
static trace_t CM_OrientedBoxTrace (const vec3_t start, const vec3_t end, const cmobox_t *box, int headnode,
						  int brushmask)
{
	cmobody_t	body;
	vec3_t		from, to;

	if (CM_BoxPoint (box))
	{
		VectorCopy (start, from);
		VectorCopy (end, to);
		return CM_BoxTrace (from, to, vec3_origin, vec3_origin, headnode, brushmask);
	}

	if (!CM_TraceBegin (start, end, brushmask))
		return trace_trace;

	CMO_Body (box, &body);
	trace_body = &body;
	CM_ShapeWalk (start, end, body.bounds[0], body.bounds[1], headnode, &oriented_clip);
	trace_body = NULL;

	return trace_trace;
}

/*
==================
CM_SphereTrace

CM_BoxTrace for a sphere of the radius: the walk takes the box of half side radius, and each brush is clipped by
CM_ClipSphereToBrush (tested by CM_TestSphereInBrush for a position test). A radius of 0 is a point, which CM_BoxTrace
answers.
==================
*/
static trace_t CM_SphereTrace (const vec3_t start, const vec3_t end, float radius, int headnode, int brushmask)
{
	vec3_t	from, to, bounds[2];

	if (radius == 0)
	{
		VectorCopy (start, from);
		VectorCopy (end, to);
		return CM_BoxTrace (from, to, vec3_origin, vec3_origin, headnode, brushmask);
	}

	if (!CM_TraceBegin (start, end, brushmask))
		return trace_trace;

	VectorSet (bounds[0], -radius, -radius, -radius);
	VectorSet (bounds[1], radius, radius, radius);
	trace_radius = radius;
	CM_ShapeWalk (start, end, bounds[0], bounds[1], headnode, &sphere_clip);

	return trace_trace;
}

/*
==================
CM_ShapeTrace
==================
*/
trace_t		CM_ShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int headnode, int brushmask)
{
	if (shape->box)
		return CM_OrientedBoxTrace (start, end, shape->box, headnode, brushmask);
	return CM_SphereTrace (start, end, shape->radius, headnode, brushmask);
}

// a hull placed in the world: the tree under headnode at origin, turned (when turned) to the axes forward, right and up
// as CM_TurnIn takes them
typedef struct
{
	int			headnode;
	vec3_t		origin;
	qboolean	turned;
	vec3_t		forward, right, up;
} cmplaced_t;

// the end point of a sweep from start to end in the world, at the trace's fraction
static void CM_SweepEnd (trace_t *trace, const vec3_t start, const vec3_t end)
{
	int		i;

	for (i=0 ; i<3 ; i++)
		trace->endpos[i] = start[i] + trace->fraction * (end[i] - start[i]);
}

/*
==================
CM_PlacedShapeTrace

CM_ShapeTrace through a placed hull: the points and a box's axes taken into its frame, the plane's normal turned back,
the end point in the world
==================
*/
static trace_t CM_PlacedShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int brushmask,
						  const cmplaced_t *hull)
{
	trace_t		trace;
	cmshape_t	local = *shape;
	cmobox_t	box;
	vec3_t		start_l, end_l;
	int			i;

	// subtract origin offset
	VectorSubtract (start, hull->origin, start_l);
	VectorSubtract (end, hull->origin, end_l);

	// rotate start, end and a box's axes into the hull's frame of reference
	if (hull->turned)
	{
		CM_TurnIn (start_l, hull->forward, hull->right, hull->up);
		CM_TurnIn (end_l, hull->forward, hull->right, hull->up);
		if (shape->box)
		{
			box = *shape->box;
			for (i=0 ; i<3 ; i++)
				CM_TurnIn (box.axis[i], hull->forward, hull->right, hull->up);
			local.box = &box;
		}
	}

	// sweep the shape through the hull
	trace = CM_ShapeTrace (start_l, end_l, &local, hull->headnode, brushmask);

	if (hull->turned && trace.fraction != 1.0)
		CM_TurnOut (trace.plane.normal, hull->forward, hull->right, hull->up);

	CM_SweepEnd (&trace, start, end);
	return trace;
}

/*
==================
CM_TransformedShapeTrace

CM_ShapeTrace through a moved and turned model (a box hull is not turned)
==================
*/
trace_t		CM_TransformedShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int headnode,
						  int brushmask, const vec3_t origin, const vec3_t angles)
{
	cmplaced_t	model;
	vec3_t		turn;

	model.headnode = headnode;
	VectorCopy (origin, model.origin);
	model.turned = headnode != box_headnode && (angles[0] || angles[1] || angles[2]);
	if (model.turned)
	{
		VectorCopy (angles, turn);
		AngleVectors (turn, model.forward, model.right, model.up);
	}
	return CM_PlacedShapeTrace (start, end, shape, brushmask, &model);
}

/*
==================
CM_EntityAxes
==================
*/
void CM_EntityAxes (const vec3_t angles, vec3_t axis[3])
{
	vec3_t	turn, right;

	VectorSet (turn, angles[PITCH], angles[YAW], -angles[ROLL]);
	AngleVectors (turn, axis[0], right, axis[2]);
	VectorNegate (right, axis[1]);
}

// an entity's shape placed at origin in CM_EntityAxes' frame for angles (CM_TurnIn's right is minus its left)
static void CM_EntityFrame (const vec3_t origin, const vec3_t angles, cmplaced_t *frame)
{
	vec3_t	axis[3];

	CM_EntityAxes (angles, axis);
	VectorCopy (origin, frame->origin);
	frame->turned = true;
	VectorCopy (axis[0], frame->forward);
	VectorNegate (axis[1], frame->right);
	VectorCopy (axis[2], frame->up);
}

// the middle of an entity's shape (mins..maxs) turned out of its frame: its offset from the entity's origin
static void CM_EntityMiddle (const cmentshape_t *entity, const cmplaced_t *frame, vec3_t middle)
{
	int		i;

	for (i=0 ; i<3 ; i++)
		middle[i] = (entity->mins[i] + entity->maxs[i]) * 0.5f;
	CM_TurnOut (middle, frame->forward, frame->right, frame->up);
}

// the type and sign bits of a trace's plane set from its normal as a map plane's are: a turned face's or a ball's normal
// is not along an axis, where the box hull's planes are
static void CM_EntityPlaneBits (cplane_t *plane)
{
	const float	*n = plane->normal;
	int			i;

	plane->type = 5;
	if (fabs (n[0]) >= fabs (n[1]) && fabs (n[0]) >= fabs (n[2]))
		plane->type = 3;
	else if (fabs (n[1]) >= fabs (n[2]))
		plane->type = 4;
	plane->signbits = 0;
	for (i=0 ; i<3 ; i++)
	{
		if (n[i] == 1 || n[i] == -1)
			plane->type = i;
		if (n[i] < 0)
			plane->signbits |= 1<<i;
	}
}

static qboolean	cm_entityreject = true;		// CM_EntityShapeTrace makes its bound reject (CM_EntityReach)

// the unit test's switch of the bound reject (tests/unit/test_cmentshape.c): every answer is the same either way
void CM_EntityRejectTest (qboolean on)
{
	cm_entityreject = on;
}

/*
==================
CM_EntityReach

Whether a sweep can reach an entity's shape, by bounds alone (no trigonometry): the box from start to end grown by the
swept shape's bounds along the world's axes (a box's CMO_Body bounds, a sphere's radius) and one unit, against the ball
about the entity's origin through the farthest corner of its mins..maxs, which holds the shape however it is turned
==================
*/
static qboolean CM_EntityReach (const vec3_t start, const vec3_t end, const cmshape_t *shape,
						  const cmentshape_t *entity, const vec3_t origin)
{
	cmobody_t	body;
	double		corner, ball = 0, gap = 0, d;
	int			i;

	if (shape->box)
		CMO_Body (shape->box, &body);
	else
	{
		VectorSet (body.bounds[0], -shape->radius, -shape->radius, -shape->radius);
		VectorSet (body.bounds[1], shape->radius, shape->radius, shape->radius);
	}

	for (i=0 ; i<3 ; i++)
	{
		corner = fabs (entity->mins[i]) > fabs (entity->maxs[i]) ? fabs (entity->mins[i]) : fabs (entity->maxs[i]);
		ball += corner * corner;
		d = (double)(start[i] < end[i] ? start[i] : end[i]) + body.bounds[0][i] - 1 - origin[i];
		if (d > 0)
			gap += d * d;
		d = origin[i] - ((double)(start[i] > end[i] ? start[i] : end[i]) + body.bounds[1][i] + 1);
		if (d > 0)
			gap += d * d;
	}
	return gap <= ball;
}

// an entity's ball: its centre's offset from the entity's origin and its place in the world, and its radius
typedef struct
{
	vec3_t	middle, centre;
	float	radius;
} cmball_t;

/*
==================
CM_BallFromBox

A box swept against a ball: the same contact seen from the box, the ball's centre swept the other way (from centre -
start to centre - end) by the sphere trace in the box's frame against the box's hull, the normal turned back and
reversed (the mask is the entity's contents: CM_EntityShapeTrace has checked the trace's)
==================
*/
static trace_t CM_BallFromBox (const vec3_t start, const vec3_t end, const cmobox_t *box, const cmball_t *ball)
{
	cmplaced_t	mover;
	cmshape_t	sphere = { NULL, 0 };
	vec3_t		mins, maxs, from, to;
	trace_t		trace;

	VectorCopy (box->mins, mins);
	VectorCopy (box->maxs, maxs);
	mover.headnode = CM_HeadnodeForBox (mins, maxs);
	VectorClear (mover.origin);
	mover.turned = true;
	VectorCopy (box->axis[0], mover.forward);
	VectorNegate (box->axis[1], mover.right);
	VectorCopy (box->axis[2], mover.up);
	sphere.radius = ball->radius;
	VectorSubtract (ball->centre, start, from);
	VectorSubtract (ball->centre, end, to);

	trace = CM_PlacedShapeTrace (from, to, &sphere, CONTENTS_MONSTER, &mover);
	if (trace.fraction != 1 && !trace.startsolid)
	{
		VectorNegate (trace.plane.normal, trace.plane.normal);
		trace.plane.dist = DotProduct (trace.plane.normal, ball->middle) + ball->radius;
		CM_EntityPlaneBits (&trace.plane);
	}
	return trace;
}

/*
==================
CM_BallClip

A sphere of the radius (0: a point) swept against a ball by CMS_ClipBall, the radii summed, answered as the box trace
answers a brush's clip (CM_ClipEnd), or its position test when start equals end
==================
*/
static trace_t CM_BallClip (const vec3_t start, const vec3_t end, float radius, const cmball_t *ball)
{
	cmsweep_t	sweep;
	cmsclip_t	round;
	cmclip_t	c = clip_none;
	cplane_t	plane = { { 0 } };

	if (!CM_TraceBegin (start, end, CONTENTS_MONSTER))
		return trace_trace;

	VectorCopy (start, sweep.start);
	VectorCopy (end, sweep.end);
	sweep.radius = ball->radius + radius;
	sweep.stop = DIST_EPSILON;
	CMS_ClipBall (&sweep, ball->centre, &round);

	if (start[0] == end[0] && start[1] == end[1] && start[2] == end[2])
	{
		if (!round.startout)
		{
			trace_trace.startsolid = trace_trace.allsolid = true;
			trace_trace.fraction = 0;
			trace_trace.contents = CONTENTS_MONSTER;
		}
		return trace_trace;
	}

	c.startout = round.startout;
	c.getout = round.getout;
	if (round.hit)
	{
		c.enter = 0;
		c.enterfrac = round.fraction;
		CM_HullPlane (&round.plane, &plane);
		plane.dist = DotProduct (plane.normal, ball->middle) + ball->radius;
	}
	CM_ClipEnd (&c, &trace_trace, &plane, &nullsurface.c, CONTENTS_MONSTER);
	return trace_trace;
}

/*
==================
CM_EntityShapeTrace

A sweep that cannot reach the shape (CM_EntityReach), or whose mask lacks CONTENTS_MONSTER, is answered at once as one
that hits nothing. A box is the box hull of mins..maxs placed in the entity's frame (CM_PlacedShapeTrace, which
CM_TransformedShapeTrace also sweeps by, but with a box hull upright); a ball's centre is the middle of its cube and its
radius half the cube's side. A hit's plane dist is from the entity's origin.
==================
*/
trace_t		CM_EntityShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape,
						  const cmentshape_t *entity, const vec3_t origin, const vec3_t angles, int brushmask)
{
	cmplaced_t	frame;
	cmball_t	ball;
	vec3_t		mins, maxs;
	trace_t		trace;

	if (!(brushmask & CONTENTS_MONSTER) || (entity->kind != CM_ENTSHAPE_BOX && entity->kind != CM_ENTSHAPE_BALL)
		|| (cm_entityreject && !CM_EntityReach (start, end, shape, entity, origin)))
	{
		CM_TraceBegin (start, end, brushmask);
		trace = trace_trace;
		CM_SweepEnd (&trace, start, end);
		return trace;
	}

	CM_EntityFrame (origin, angles, &frame);
	if (entity->kind == CM_ENTSHAPE_BOX)
	{
		VectorCopy (entity->mins, mins);
		VectorCopy (entity->maxs, maxs);
		frame.headnode = CM_HeadnodeForBox (mins, maxs);
		trace = CM_PlacedShapeTrace (start, end, shape, brushmask, &frame);
		if (trace.fraction != 1 && !trace.startsolid)
			CM_EntityPlaneBits (&trace.plane);
		return trace;
	}

	CM_EntityMiddle (entity, &frame, ball.middle);
	VectorAdd (origin, ball.middle, ball.centre);
	ball.radius = (entity->maxs[0] - entity->mins[0]) * 0.5f;
	if (shape->box && !CM_BoxPoint (shape->box))
		trace = CM_BallFromBox (start, end, shape->box, &ball);
	else
		trace = CM_BallClip (start, end, shape->box ? 0 : shape->radius, &ball);
	CM_SweepEnd (&trace, start, end);
	return trace;
}

/*
==================
CM_EntityShapeBounds
==================
*/
void		CM_EntityShapeBounds (const cmentshape_t *entity, const vec3_t origin, const vec3_t angles,
						  vec3_t mins, vec3_t maxs)
{
	cmplaced_t	frame;
	vec3_t		middle, half;
	float		reach;
	int			i;

	CM_EntityFrame (origin, angles, &frame);
	CM_EntityMiddle (entity, &frame, middle);
	for (i=0 ; i<3 ; i++)
		half[i] = (entity->maxs[i] - entity->mins[i]) * 0.5f;
	for (i=0 ; i<3 ; i++)
	{
		reach = half[0];
		if (entity->kind != CM_ENTSHAPE_BALL)
			reach = fabs (frame.forward[i]) * half[0] + fabs (frame.right[i]) * half[1] + fabs (frame.up[i]) * half[2];
		mins[i] = origin[i] + middle[i] - reach;
		maxs[i] = origin[i] + middle[i] + reach;
	}
}



/*
===============================================================================

PVS / PHS

===============================================================================
*/

/*
===================
CM_DecompressVis
===================
*/
void CM_DecompressVis (byte *in, byte *out)
{
	int		c;
	byte	*out_p, *in_end;
	int		row;

	row = (numclusters+7)>>3;	
	out_p = out;
	in_end = map_visibility + numvisibility;

	if (!in || !numvisibility)
	{	// no vis info, so make all visible
		while (row)
		{
			*out_p++ = 0xff;
			row--;
		}
		return;		
	}

	// the rows are inside the lump; what runs out is left not visible
	do
	{
		if (in >= in_end)
		{
			memset (out_p, 0, row - (out_p - out));
			return;
		}
		if (*in)
		{
			*out_p++ = *in++;
			continue;
		}
		if (in_end - in < 2)
		{
			memset (out_p, 0, row - (out_p - out));
			return;
		}
	
		c = in[1];
		in += 2;
		if ((out_p - out) + c > row)
		{
			c = row - (out_p - out);
			Com_DPrintf ("warning: Vis decompression overrun\n");
		}
		while (c)
		{
			*out_p++ = 0;
			c--;
		}
	} while (out_p - out < row);
}

// the start of a cluster's compressed row of a kind (DVIS_PVS, DVIS_PHS); NULL with no visibility lump
static byte *CM_VisRow (int cluster, int kind)
{
	return numvisibility ? map_visibility + map_vis->bitofs[cluster][kind] : NULL;
}

byte	*CM_ClusterPVS (int cluster)
{
	if (cluster < 0 || cluster >= numclusters)
		memset (pvsrow, 0, (numclusters+7)>>3);
	else
		CM_DecompressVis (CM_VisRow (cluster, DVIS_PVS), pvsrow);
	return pvsrow;
}

byte	*CM_ClusterPHS (int cluster)
{
	if (cluster < 0 || cluster >= numclusters)
		memset (phsrow, 0, (numclusters+7)>>3);
	else
		CM_DecompressVis (CM_VisRow (cluster, DVIS_PHS), phsrow);
	return phsrow;
}


/*
===============================================================================

AREAPORTALS

===============================================================================
*/

// the flood from area through the open portals: each area it reaches is given floodnum, and its portals are followed in
// their order before those of the area it was reached from
void FloodArea_r (carea_t *area, int floodnum)
{
	cmflood_t	*f;
	dareaportal_t	*p;
	int			top = 0;

	while (area)
	{
		if (area->floodvalid != floodvalid)
		{
			area->floodnum = floodnum;
			area->floodvalid = floodvalid;
			flood_stack[top++] = (cmflood_t){ (int)(area - map_areas), 0 };
		}
		else if (area->floodnum != floodnum)
			Com_Error (ERR_DROP, "FloodArea_r: reflooded");
		for (area = NULL; top && !area; )
		{
			f = &flood_stack[top - 1];
			if (f->next == map_areas[f->area].numareaportals)
			{
				top--;
				continue;
			}
			p = &map_areaportals[map_areas[f->area].firstareaportal + f->next++];
			if (portalopen[p->portalnum])
				area = &map_areas[p->otherarea];
		}
	}
}

/*
====================
FloodAreaConnections


====================
*/
void	FloodAreaConnections (void)
{
	int		i;
	carea_t	*area;
	int		floodnum;

	// all current floods are now invalid
	floodvalid++;
	floodnum = 0;

	// area 0 is not used
	for (i=1 ; i<numareas ; i++)
	{
		area = &map_areas[i];
		if (area->floodvalid == floodvalid)
			continue;		// already flooded into
		floodnum++;
		FloodArea_r (area, floodnum);
	}

}

void	CM_SetAreaPortalState (int portalnum, qboolean open)
{
	if (portalnum < 0 || portalnum >= numareaportals)
		Com_Error (ERR_DROP, "areaportal > numareaportals");

	portalopen[portalnum] = open;
	FloodAreaConnections ();
}

qboolean	CM_AreasConnected (int area1, int area2)
{
	if (map_noareas->value)
		return true;

	if (area1 < 0 || area1 >= numareas || area2 < 0 || area2 >= numareas)
		Com_Error (ERR_DROP, "area > numareas");

	if (map_areas[area1].floodnum == map_areas[area2].floodnum)
		return true;
	return false;
}


/*
=================
CM_WriteAreaBits

Writes a length byte followed by a bit vector of all the areas
that area in the same flood as the area parameter

This is used by the client refreshes to cull visibility
=================
*/
int CM_WriteAreaBits (byte *buffer, int area)
{
	int		i;
	int		floodnum;
	int		bytes;

	bytes = (numareas+7)>>3;

	if (map_noareas->value)
	{	// for debugging, send everything
		memset (buffer, 255, bytes);
	}
	else
	{
		memset (buffer, 0, bytes);

		floodnum = map_areas[area].floodnum;
		for (i=0 ; i<numareas ; i++)
		{
			if (map_areas[i].floodnum == floodnum || !area)
				buffer[i>>3] |= 1<<(i&7);
		}
	}

	return bytes;
}


/*
===================
CM_WritePortalState

Writes the portal state to a savegame file
===================
*/
void	CM_WritePortalState (FILE *f)
{
	fwrite (portalopen, CMB_PortalStates (numareaportals) * sizeof (*portalopen), 1, f);
}

/*
===================
CM_ReadPortalState

Reads the portal state from a savegame file
and recalculates the area connections
===================
*/
void	CM_ReadPortalState (FILE *f)
{
	FS_Read (portalopen, CMB_PortalStates (numareaportals) * sizeof (*portalopen), f);
	FloodAreaConnections ();
}

/*
=============
CM_HeadnodeVisible

Returns true if any leaf under headnode has a cluster that
is potentially visible
=============
*/
qboolean CM_HeadnodeVisible (int nodenum, byte *visbits)
{
	int		cluster;
	int		top = 0;
	cnode_t	*node;

	while (1)
	{
		if (nodenum >= 0)
		{	// the first child first
			node = &map_nodes[nodenum];
			node_stack[top++] = node->children[1];
			nodenum = node->children[0];
			continue;
		}
		cluster = map_leafs[-1-nodenum].cluster;
		if (cluster != -1 && (visbits[cluster>>3] & (1<<(cluster&7))))
			return true;
		if (!top)
			return false;
		nodenum = node_stack[--top];
	}
}

