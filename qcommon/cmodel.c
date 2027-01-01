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

// the shaped traces' working memory, sized for the brush with the most sides in the map (the box hull's six at least)
typedef struct
{
	float		*sides;			// the planes CMS_Clip and the hull read: the brush's, or a capsule's grown
								// brush's; 4 floats a side (normal, dist)
	double		*scratch;		// the hull's working doubles: CMH_ScratchDoubles of the largest grown brush,
								// which holds CMO_ScratchDoubles too
	cmhplane_t	*planes;		// the separating planes: room for CMO_MaxPlanes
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

// *grown gets the most sides a capsule's grown brush can have for a brush of maxsides sides (its own and
// CMO_SegmentMaxPlanes), INT_MAX when the sum passes an int. Returns the doubles of scratch a hull of that many needs
static int CM_ShapeScratch (int maxsides, int *grown)
{
	int64_t	sides = (int64_t)maxsides + CMO_SegmentMaxPlanes (maxsides);

	*grown = sides > INT_MAX ? INT_MAX : (int)sides;
	return CMH_ScratchDoubles (*grown);
}

// places the shaped traces' three arrays in the layout, sized for the brush with the most sides in the map (6 at
// least). at gets their offsets: the sides, the scratch, the separating planes
static void CM_PlaceShapes (cmlayout_t *l, const cmbmap_t *map, size_t at[3])
{
	int		i, maxsides = 6, grown;

	for (i=0 ; i<map->numbrushes ; i++)
		if (map->brushes[i].numsides > maxsides)
			maxsides = map->brushes[i].numsides;
	at[1] = CM_Place (l, CM_ShapeScratch (maxsides, &grown), sizeof (double));
	at[0] = CM_Place (l, 4 * (int64_t)grown, sizeof (float));
	at[2] = CM_Place (l, CMO_MaxPlanes (maxsides), sizeof (cmhplane_t));
}

/*
==================
CM_AllocWalks

Allocates in one zeroed block, into *w, the working memory a decoded map needs: its visibility rows, its area portal
states, the stacks of its walks and of the flood through its areas, and the shaped traces' arrays. False when the block
and the map's records (records bytes) would pass INT_MAX bytes or the memory cannot be had.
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
static const cmobody_t	*trace_body;	// the oriented trace's box or the capsule trace's segment while it
										// walks; NULL for every other trace
static float			trace_radius;	// the radius of the sphere or capsule trace that is walking; 0 for an
										// oriented one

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

One plane of a brush in the clip, with start distance d1 and end distance d2 in front of the plane moved out by the box
or shape. Shared by the box and shaped clips. Returns false when the sweep stays in front of the plane.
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

Ends a brush's clip. The trace starts solid when the start is behind every plane (all solid when the end is too);
otherwise a hit (CM_ClipHits) is recorded with the plane, surface and contents given.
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

// how far below its moving point the shape being traced reaches along normal: the lowest corner of its box or
// segment (a sphere has neither: 0), less its radius (0 for a box)
static float CM_ShapeLow (const vec3_t normal)
{
	return (trace_body ? CMO_Low (trace_body, normal) : 0) - trace_radius;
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

Clips the oriented box's sweep against a brush. The brush's own sides come first; the separating planes can only take
contact away, so they are clipped only when the sides give a hit nearer than the trace's or a start inside. A hit on a
separating plane takes the surface of the side entered last (none entered: the side the start is nearest to).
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

// whether the sphere touches the face of the side it enters (c->enter), not that side's plane beyond the face's edge:
// the point of the sphere nearest the plane, where the sphere stops, is behind every other side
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

// the plane a round clip's hit reports. A face of the brush: that side's own. A grown face: the separating plane.
// An edge or a corner: the plane touching there, moved from the grown brush back to the brush by the segment's lowest
// point along its normal
static const cplane_t *CM_RoundedPlane (const cmsclip_t *round, const cplane_t *side, int numsides, cplane_t *out)
{
	if (round->face >= 0 && round->face < numsides)
		return side;
	if (round->face >= 0)
		CM_HullPlane (&shape_room.planes[round->face - numsides], out);
	else
	{
		CM_HullPlane (&round->plane, out);
		if (trace_body)
			out->dist += CMO_Low (trace_body, out->normal);
	}
	return out;
}

// ends a sphere's or a capsule's clip of a brush with CMS_Clip's answer. The surface is that of the side whose face
// was hit; for a grown face, an edge or a corner it is side lead's
static void CM_RoundedEnd (const cmsclip_t *round, const cbrush_t *brush, int lead)
{
	cmclip_t		c = clip_none;
	int				index = round->face >= 0 && round->face < brush->numsides ? round->face : lead;
	cbrushside_t	*side = &map_brushsides[brush->firstbrushside+index];
	cplane_t		touching;
	const cplane_t	*plane = side->plane;

	c.startout = round->startout;
	c.getout = round->getout;
	if (round->hit)
	{
		c.enter = index;
		c.enterfrac = round->fraction;
		plane = CM_RoundedPlane (round, plane, brush->numsides, &touching);
	}
	CM_ClipEnd (&c, &trace_trace, plane, &side->surface->c, brush->contents);
}

// whether a segment's ends are no more than CMH_EPSILON apart: its capsule is then the ball about the first end
static qboolean CM_SegmentShort (const cmsegment_t *segment)
{
	double	d[3];
	int		i;

	for (i=0 ; i<3 ; i++)
		d[i] = (double)segment->b[i] - segment->a[i];
	return CMH_IsShort (d);
}

// the segment as a box of no thickness in body: its first axis along the segment, the other two across it. False for
// ends no more than CMH_EPSILON apart, which have no direction
static qboolean CM_SegmentBody (const cmsegment_t *segment, cmobody_t *body)
{
	cmobox_t	box;
	float		last;
	int			i;

	if (CM_SegmentShort (segment))
		return false;
	VectorSubtract (segment->b, segment->a, box.axis[0]);
	VectorNormalize (box.axis[0]);
	PerpendicularVector (box.axis[1], box.axis[0]);
	CrossProduct (box.axis[0], box.axis[1], box.axis[2]);
	for (i=0 ; i<3 ; i++)
		box.mins[i] = box.maxs[i] = DotProduct (segment->a, box.axis[i]);
	last = DotProduct (segment->b, box.axis[0]);
	if (last < box.mins[0])
		box.mins[0] = last;
	else
		box.maxs[0] = last;
	CMO_Body (&box, body);
	return true;
}

// writes the capsule's grown brush to shape_room.sides: the brush's sides, then the planes CMO_SeparateSegment finds
// (kept in shape_room.planes), each moved out by the segment's lowest point along its normal. Returns the side
// count, or 0 when the brush's corners cannot be found
static int CM_GrownSides (const cbrush_t *brush)
{
	int			i, count;
	cmhplane_t	*p;
	float		*out;

	CM_CopySides (brush);
	count = CMO_SeparateSegment (trace_body, shape_room.sides, brush->numsides, shape_room.scratch, shape_room.planes);
	if (count < 0)
		return 0;
	for (i=0 ; i<brush->numsides ; i++)
		shape_room.sides[4*i+3] -= CMO_Low (trace_body, shape_room.sides + 4*i);
	for (i=0 ; i<count ; i++)
	{
		p = &shape_room.planes[i];
		out = shape_room.sides + 4 * (brush->numsides + i);
		VectorCopy (p->normal, out);
		out[3] = p->dist - CMO_Low (trace_body, p->normal);
	}
	return brush->numsides + count;
}

// the sides CMS_Clip takes for the brush, in shape_room.sides: the brush's own for a sphere, the grown brush's for a
// capsule. Returns how many; 0 when the grown brush cannot be found
static int CM_RoundSides (const cbrush_t *brush)
{
	if (trace_body)
		return CM_GrownSides (brush);
	CM_CopySides (brush);
	return brush->numsides;
}

/*
================
CM_ClipRoundToBrush

Clips a sphere's or a capsule's sweep against a brush. The brush's sides moved out by the shape come first and never
miss a real contact; then CMS_Clip sweeps the moving point as a sphere against the brush (for a capsule, the grown
brush). A sphere that hits inside its entering side's face, and a brush whose corners cannot be found, keep the moved
sides' answer.
================
*/
static void CM_ClipRoundToBrush (cbrush_t *brush)
{
	cmclip_t		c = clip_none;
	cbrushside_t	*side;
	cmsweep_t		sweep;
	cmsclip_t		round;
	int				lead, sides;

	if (!brush->numsides)
		return;

	c_brush_traces++;

	if (!CM_ShapeSides (brush, &c, &lead))
		return;
	if (c.startout && !CM_ClipHits (&c, &trace_trace))
		return;		// the rounding can only take contact away
	if (c.enter != -1)
		lead = c.enter;

	sides = CM_RoundSides (brush);
	if (sides && (trace_body || !c.startout || !CM_TouchesFace (brush, &c)))
	{
		CM_SphereSweep (&sweep, trace_start, trace_end);
		if (CMS_Clip (&sweep, shape_room.sides, sides, shape_room.scratch, &round))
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
CM_TestRoundInBrush

The sphere or capsule at the trace's start is inside the brush when it is behind each of its sides moved out by the
shape and, where the brush's corners are found, within the radius of the brush (a capsule: of the grown brush)
================
*/
static void CM_TestRoundInBrush (cbrush_t *brush)
{
	cmsweep_t	sweep;
	cmsclip_t	round;
	int			sides;

	if (!brush->numsides || CM_ShapeOutside (brush))
		return;

	sides = CM_RoundSides (brush);
	CM_SphereSweep (&sweep, trace_start, trace_start);
	if (sides && CMS_Clip (&sweep, shape_room.sides, sides, shape_room.scratch, &round) && round.startout)
		return;		// inside the moved sides but outside the rounded brush: beside an edge or a corner

	// inside this brush
	trace_trace.startsolid = trace_trace.allsolid = true;
	trace_trace.fraction = 0;
	trace_trace.contents = brush->contents;
}

static const cmshapeclip_t	round_clip = {CM_ClipRoundToBrush, CM_TestRoundInBrush};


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

Starts a trace: sets trace_trace to the default answer (nothing hit), counts the trace, and keeps the start, end and
mask for the walk. False when no map is loaded: the default answer stands.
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

Answers a trace whose start is its end: tests the brushes of the leaves under headnode that the box mins..maxs at
start, grown by one unit, reaches (the first 1,024 of them)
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

// v turned out of a model's frame back into the world, by the transpose of CM_TurnIn's rotation (its inverse)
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

Finishes a shaped trace that CM_TraceBegin began. The tree is walked with the shape's bounds (mins, maxs, made
symmetric), and each brush is clipped, or for a position test tested, by the shape's own functions.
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
	trace_radius = 0;
	CM_ShapeWalk (start, end, body.bounds[0], body.bounds[1], headnode, &oriented_clip);
	trace_body = NULL;

	return trace_trace;
}

/*
==================
CM_SphereTrace

Sweeps a sphere as CM_BoxTrace sweeps a box. The tree is walked with the box that holds the sphere, and each brush
found is clipped by the sphere itself. A radius of 0 is a point, which CM_BoxTrace answers.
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
	trace_body = NULL;
	trace_radius = radius;
	CM_ShapeWalk (start, end, bounds[0], bounds[1], headnode, &round_clip);

	return trace_trace;
}

/*
==================
CM_CapsuleTrace

Sweeps a capsule as CM_SphereTrace sweeps a sphere: the tree is walked with the capsule's bounds, and each brush found
is clipped by CM_ClipRoundToBrush. Ends no more than CMH_EPSILON apart are the sphere about the first end; a radius
of 0 is the segment as a box of no thickness (CM_OrientedBoxTrace).
==================
*/
static trace_t CM_CapsuleTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int headnode,
						  int brushmask)
{
	const cmsegment_t	*segment = shape->segment;
	cmobody_t			body;
	vec3_t				mins, maxs, from, to;

	if (!CM_SegmentBody (segment, &body))
	{
		VectorAdd (start, segment->a, from);
		VectorAdd (end, segment->a, to);
		trace_trace = CM_SphereTrace (from, to, shape->radius, headnode, brushmask);
		CM_TraceEnd (start, end);
		return trace_trace;
	}
	if (shape->radius == 0)
		return CM_OrientedBoxTrace (start, end, &body.box, headnode, brushmask);

	if (!CM_TraceBegin (start, end, brushmask))
		return trace_trace;

	CMO_ShapeBounds (shape, mins, maxs);
	trace_body = &body;
	trace_radius = shape->radius;
	CM_ShapeWalk (start, end, mins, maxs, headnode, &round_clip);
	trace_body = NULL;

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
	if (shape->segment)
		return CM_CapsuleTrace (start, end, shape, headnode, brushmask);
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

// turns a box's axes or a capsule's ends into the hull's frame: the turned copy is written to box or segment, and
// local is pointed at it
static void CM_ShapeInto (const cmshape_t *shape, const cmplaced_t *hull, cmshape_t *local, cmobox_t *box,
						  cmsegment_t *segment)
{
	int		i;

	if (shape->box)
	{
		*box = *shape->box;
		for (i=0 ; i<3 ; i++)
			CM_TurnIn (box->axis[i], hull->forward, hull->right, hull->up);
		local->box = box;
	}
	else if (shape->segment)
	{
		*segment = *shape->segment;
		CM_TurnIn (segment->a, hull->forward, hull->right, hull->up);
		CM_TurnIn (segment->b, hull->forward, hull->right, hull->up);
		local->segment = segment;
	}
}

/*
==================
CM_PlacedShapeTrace

CM_ShapeTrace through a placed hull: the points, a box's axes and a capsule's ends taken into its frame, the plane's
normal turned back, the end point in the world
==================
*/
static trace_t CM_PlacedShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int brushmask,
						  const cmplaced_t *hull)
{
	trace_t		trace;
	cmshape_t	local = *shape;
	cmobox_t	box;
	cmsegment_t	segment;
	vec3_t		start_l, end_l;

	// subtract origin offset
	VectorSubtract (start, hull->origin, start_l);
	VectorSubtract (end, hull->origin, end_l);

	// rotate start, end and the shape's axes or ends into the hull's frame of reference
	if (hull->turned)
	{
		CM_TurnIn (start_l, hull->forward, hull->right, hull->up);
		CM_TurnIn (end_l, hull->forward, hull->right, hull->up);
		CM_ShapeInto (shape, hull, &local, &box, &segment);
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

// frame is CMO_EntityAxes' frame for angles at origin, its right as CM_TurnIn takes it (minus the frame's left). The
// caller sets headnode
static void CM_EntityFrame (const vec3_t origin, const vec3_t angles, cmplaced_t *frame)
{
	vec3_t	axis[3];

	CMO_EntityAxes (angles, axis);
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

/*
==================
CM_EntityBall
==================
*/
void		CM_EntityBall (const cmentshape_t *entity, const vec3_t angles, vec3_t offset, float *radius)
{
	cmplaced_t	frame;

	CM_EntityFrame (vec3_origin, angles, &frame);
	CM_EntityMiddle (entity, &frame, offset);
	*radius = (entity->maxs[0] - entity->mins[0]) * 0.5f;
}

/*
==================
CM_EntityCapsule

The ends turned out of the entity's frame; the radius is how far mins lies below the lower end along the first axis
==================
*/
void		CM_EntityCapsule (const cmentshape_t *entity, const vec3_t angles, cmsegment_t *turned, float *radius)
{
	cmplaced_t	frame;

	CM_EntityFrame (vec3_origin, angles, &frame);
	VectorCopy (entity->a, turned->a);
	VectorCopy (entity->b, turned->b);
	CM_TurnOut (turned->a, frame.forward, frame.right, frame.up);
	CM_TurnOut (turned->b, frame.forward, frame.right, frame.up);
	*radius = (entity->a[0] < entity->b[0] ? entity->a[0] : entity->b[0]) - entity->mins[0];
}

/*
==================
CM_EntityReach

Whether a sweep can come near an entity's shape, from bounds alone. However it is turned, the shape lies inside the
ball about the entity's origin through the farthest corner of mins..maxs. The sweep lies inside the box from start to
end grown by the swept shape's bounds (CMO_ShapeBounds) and one unit. False when the two are apart.
==================
*/
static qboolean CM_EntityReach (const vec3_t start, const vec3_t end, const cmshape_t *shape,
						  const cmentshape_t *entity, const vec3_t origin)
{
	vec3_t		mins, maxs;
	double		corner, ball = 0, gap = 0, d;
	int			i;

	CMO_ShapeBounds (shape, mins, maxs);
	for (i=0 ; i<3 ; i++)
	{
		corner = fabs (entity->mins[i]) > fabs (entity->maxs[i]) ? fabs (entity->mins[i]) : fabs (entity->maxs[i]);
		ball += corner * corner;
		d = (double)(start[i] < end[i] ? start[i] : end[i]) + mins[i] - 1 - origin[i];
		if (d > 0)
			gap += d * d;
		d = origin[i] - ((double)(start[i] > end[i] ? start[i] : end[i]) + maxs[i] + 1);
		if (d > 0)
			gap += d * d;
	}
	return gap <= ball;
}

// an entity's ball or capsule, turned and placed in the world. A ball is a capsule whose ends are one point
typedef struct
{
	cmsegment_t	offset, place;	// the ends: from the entity's origin, and in the world
	vec3_t		middle, centre;	// halfway between the ends: its offset from the entity's origin, and its place
	float		radius;
	qboolean	ball;			// the ends are one point
} cmround_t;

// round is the entity's ball or capsule turned out of its frame, at origin. A capsule whose ends are no more than
// CMH_EPSILON apart is the ball about its first end
static void CM_EntityRound (const cmentshape_t *entity, const vec3_t origin, const vec3_t angles, cmround_t *round)
{
	int		i;

	if (entity->kind == CM_ENTSHAPE_CAPSULE)
	{
		CM_EntityCapsule (entity, angles, &round->offset, &round->radius);
		round->ball = CM_SegmentShort (&round->offset);
	}
	else
	{
		CM_EntityBall (entity, angles, round->offset.a, &round->radius);
		round->ball = true;
	}
	if (round->ball)
		VectorCopy (round->offset.a, round->offset.b);
	for (i=0 ; i<3 ; i++)
	{
		round->middle[i] = (round->offset.a[i] + round->offset.b[i]) * 0.5f;
		round->centre[i] = origin[i] + round->middle[i];
		round->place.a[i] = origin[i] + round->offset.a[i];
		round->place.b[i] = origin[i] + round->offset.b[i];
	}
}

// the dist, from the entity's origin, of the plane that touches the round shape along normal: its farther end along
// normal, plus the radius
static float CM_RoundPlaneDist (const vec3_t normal, const cmround_t *round)
{
	float	a = DotProduct (normal, round->offset.a), b = DotProduct (normal, round->offset.b);

	return (a > b ? a : b) + round->radius;
}

// frame is the placed hull of box's mins..maxs at the origin, turned to the box's own axes
static void CM_BoxFrame (const cmobox_t *box, cmplaced_t *frame)
{
	vec3_t	mins, maxs;

	VectorCopy (box->mins, mins);
	VectorCopy (box->maxs, maxs);
	frame->headnode = CM_HeadnodeForBox (mins, maxs);
	VectorClear (frame->origin);
	frame->turned = true;
	VectorCopy (box->axis[0], frame->forward);
	VectorNegate (box->axis[1], frame->right);
	VectorCopy (box->axis[2], frame->up);
}

/*
==================
CM_RoundFromBox

A box swept against a round shape, solved the other way round: the shape (a sphere, or a capsule about its middle) is
swept from centre - start to centre - end through the box's hull in the box's frame, and the normal is turned back and
reversed. The mask is the entity's contents: CM_EntityShapeTrace has already checked the trace's mask.
==================
*/
static trace_t CM_RoundFromBox (const vec3_t start, const vec3_t end, const cmobox_t *box, const cmround_t *round)
{
	cmplaced_t	mover;
	cmshape_t	moving = { NULL, 0, NULL };
	cmsegment_t	ends;
	vec3_t		from, to;
	trace_t		trace;

	CM_BoxFrame (box, &mover);
	moving.radius = round->radius;
	if (!round->ball)
	{
		VectorSubtract (round->offset.a, round->middle, ends.a);
		VectorSubtract (round->offset.b, round->middle, ends.b);
		moving.segment = &ends;
	}
	VectorSubtract (round->centre, start, from);
	VectorSubtract (round->centre, end, to);

	trace = CM_PlacedShapeTrace (from, to, &moving, CONTENTS_MONSTER, &mover);
	if (trace.fraction != 1 && !trace.startsolid)
	{
		VectorNegate (trace.plane.normal, trace.plane.normal);
		trace.plane.dist = CM_RoundPlaneDist (trace.plane.normal, round);
		CMH_PlaneBits (trace.plane.normal, &trace.plane.type, &trace.plane.signbits);
	}
	return trace;
}

// clips the sweep of a point (mover NULL) or of a capsule's segment against the round shape, both radii already in
// sweep->radius. The moving point is swept against the target less the mover's segment: for a point, the ball's
// centre or the capsule's segment; for a capsule, a segment (a ball target) or a parallelogram (a capsule target)
static void CM_RoundSweep (const cmsweep_t *sweep, const cmsegment_t *mover, const cmround_t *round, cmsclip_t *out)
{
	vec3_t	a, b, corner, u, v;

	if (!mover && round->ball)
		CMS_ClipBall (sweep, round->centre, out);
	else if (!mover)
		CMS_ClipSegment (sweep, round->place.a, round->place.b, out);
	else if (round->ball)
	{
		VectorSubtract (round->centre, mover->a, a);
		VectorSubtract (round->centre, mover->b, b);
		CMS_ClipSegment (sweep, a, b, out);
	}
	else
	{
		VectorSubtract (round->place.a, mover->a, corner);
		VectorSubtract (round->offset.b, round->offset.a, u);
		VectorSubtract (mover->a, mover->b, v);
		CMS_ClipParallelogram (sweep, corner, u, v, out);
	}
}

/*
==================
CM_RoundClip

A point, a sphere or a capsule swept against a round shape: CM_RoundSweep with the two radii summed. The answer is
filled as the box trace fills a brush's (CM_ClipEnd); when start equals end it says only whether the two overlap.
==================
*/
static trace_t CM_RoundClip (const vec3_t start, const vec3_t end, const cmshape_t *shape, const cmround_t *round)
{
	cmsweep_t	sweep;
	cmsclip_t	round_clip;
	cmclip_t	c = clip_none;
	cplane_t	plane = { { 0 } };

	if (!CM_TraceBegin (start, end, CONTENTS_MONSTER))
		return trace_trace;

	VectorCopy (start, sweep.start);
	VectorCopy (end, sweep.end);
	sweep.radius = round->radius + (shape->box ? 0 : shape->radius);
	sweep.stop = DIST_EPSILON;
	CM_RoundSweep (&sweep, shape->box ? NULL : shape->segment, round, &round_clip);

	if (start[0] == end[0] && start[1] == end[1] && start[2] == end[2])
	{
		if (!round_clip.startout)
		{
			trace_trace.startsolid = trace_trace.allsolid = true;
			trace_trace.fraction = 0;
			trace_trace.contents = CONTENTS_MONSTER;
		}
		return trace_trace;
	}

	c.startout = round_clip.startout;
	c.getout = round_clip.getout;
	if (round_clip.hit)
	{
		c.enter = 0;
		c.enterfrac = round_clip.fraction;
		CM_HullPlane (&round_clip.plane, &plane);
		plane.dist = CM_RoundPlaneDist (plane.normal, round);
	}
	CM_ClipEnd (&c, &trace_trace, &plane, &nullsurface.c, CONTENTS_MONSTER);
	return trace_trace;
}

/*
==================
CM_EntityShapeSweep

The sweep of CM_EntityShapeTrace once the shape can be met. A box is the box hull of mins..maxs turned to the entity's
frame; a ball or a capsule is CM_EntityRound's. A hit's plane dist is from the entity's origin.
==================
*/
static trace_t CM_EntityShapeSweep (const vec3_t start, const vec3_t end, const cmshape_t *shape,
						  const cmentshape_t *entity, const vec3_t origin, const vec3_t angles, int brushmask)
{
	cmplaced_t	frame;
	cmround_t	round;
	vec3_t		mins, maxs;
	trace_t		trace;

	if (entity->kind == CM_ENTSHAPE_BOX)
	{
		CM_EntityFrame (origin, angles, &frame);
		VectorCopy (entity->mins, mins);
		VectorCopy (entity->maxs, maxs);
		frame.headnode = CM_HeadnodeForBox (mins, maxs);
		trace = CM_PlacedShapeTrace (start, end, shape, brushmask, &frame);
		if (trace.fraction != 1 && !trace.startsolid)
			CMH_PlaneBits (trace.plane.normal, &trace.plane.type, &trace.plane.signbits);
		return trace;
	}

	CM_EntityRound (entity, origin, angles, &round);
	if (shape->box && !CM_BoxPoint (shape->box))
		trace = CM_RoundFromBox (start, end, shape->box, &round);
	else
		trace = CM_RoundClip (start, end, shape, &round);
	CM_SweepEnd (&trace, start, end);
	return trace;
}

/*
==================
CM_EntityShapeTrace

A sweep that cannot reach the shape (CM_EntityReach), or whose mask lacks CONTENTS_MONSTER, is answered at once as one
that hits nothing; any other is CM_EntityShapeSweep's.
==================
*/
trace_t		CM_EntityShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape,
						  const cmentshape_t *entity, const vec3_t origin, const vec3_t angles, int brushmask)
{
	trace_t		trace;

	if (!(brushmask & CONTENTS_MONSTER) || entity->kind < CM_ENTSHAPE_BOX || entity->kind > CM_ENTSHAPE_CAPSULE
		|| !CM_EntityReach (start, end, shape, entity, origin))
	{
		CM_TraceBegin (start, end, brushmask);
		trace = trace_trace;
		CM_SweepEnd (&trace, start, end);
		return trace;
	}
	return CM_EntityShapeSweep (start, end, shape, entity, origin, angles, brushmask);
}

// a round shape's bounds in the world: on each axis from the lower of its ends less the radius to the higher plus it
static void CM_RoundBounds (const cmround_t *round, const vec3_t origin, vec3_t mins, vec3_t maxs)
{
	const float	*a = round->offset.a, *b = round->offset.b;
	int			i;

	for (i=0 ; i<3 ; i++)
	{
		mins[i] = origin[i] + (a[i] < b[i] ? a[i] : b[i]) - round->radius;
		maxs[i] = origin[i] + (a[i] < b[i] ? b[i] : a[i]) + round->radius;
	}
}

// a box shape's bounds in the world: its middle less and plus the reach of its turned half sides
static void CM_BoxBounds (const cmentshape_t *entity, const vec3_t origin, const vec3_t angles, vec3_t mins,
						  vec3_t maxs)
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
		reach = fabs (frame.forward[i]) * half[0] + fabs (frame.right[i]) * half[1] + fabs (frame.up[i]) * half[2];
		mins[i] = origin[i] + middle[i] - reach;
		maxs[i] = origin[i] + middle[i] + reach;
	}
}

/*
==================
CM_EntityShapeBounds
==================
*/
void		CM_EntityShapeBounds (const cmentshape_t *entity, const vec3_t origin, const vec3_t angles,
						  vec3_t mins, vec3_t maxs)
{
	cmround_t	round;

	if (entity->kind == CM_ENTSHAPE_BOX)
	{
		CM_BoxBounds (entity, origin, angles, mins, maxs);
		return;
	}
	CM_EntityRound (entity, origin, angles, &round);
	CM_RoundBounds (&round, origin, mins, maxs);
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

