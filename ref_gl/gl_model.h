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

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

#include "../qcommon/bsplump.h"

/*

d*_t structures are on-disk representations
m*_t structures are in-memory

*/

/*
==============================================================================

BRUSH MODELS

==============================================================================
*/


//
// in memory representation
//
// !!! if this is changed, it must be changed in asm_draw.h too !!!
typedef struct
{
	vec3_t		position;
} mvertex_t;

typedef struct
{
	vec3_t		mins, maxs;
	vec3_t		origin;		// for sounds or lights
	float		radius;
	int			headnode;
	int			visleafs;		// not including the solid leaf 0
	int			firstface, numfaces;
} mmodel_t;


#define	SIDE_FRONT	0
#define	SIDE_BACK	1
#define	SIDE_ON		2


#define	SURF_PLANEBACK		2
#define	SURF_DRAWSKY		4
#define SURF_DRAWTURB		0x10
#define SURF_DRAWBACKGROUND	0x40
#define SURF_UNDERWATER		0x80
#define SURF_RECACHE		0x100		// rebuild the lightmap once on the next draw (cleared when used)
// faces a map overlay draws instead. Hidden faces are skipped by the world, inline-model and
// reflection loops only; R_LightPoint, dynamic-light marking, lightpaint, the world vertex buffer and the lightmap pages keep them.
#define SURF_HIDDEN_OVL		0x200		// hidden by the map's overlay (set at load)
#define SURF_HIDDEN_DIAG	0x400		// hidden by the r_hidefaces diagnostic
#define SURF_HIDDEN			(SURF_HIDDEN_OVL|SURF_HIDDEN_DIAG)
// surfaces of the map overlay (gl_rovl.c), stored after the BSP faces in the world's surface array
#define SURF_OVERLAY		0x800		// an overlay triangle: in no node or leaf list; drawn by OVL_Draw through GL_RenderLightmappedPoly
#define SURF_OVL_GPU		0x1000		// its lightmap rectangle is more than OVL_CPU_TEXELS luxels: drawn by the world shader only, not the CPU lightmap paths (R_BuildLightMap)
// a translucent face without light data: no lightmap, drawn flat (set at load)
#define SURF_UNLIT			0x2000
// an alpha-tested face whose polygon fits one tile of its texture: the texture's T wrap is clamped to the edge (set at load)
#define SURF_CLAMP_T		0x4000

// groups of texinfo flags (SURF_*, q_shared.h)
#define SURF_NOLIGHTMAP		(SURF_SKY | SURF_WARP)						// no lightmap: sky, and water (drawn warped, unlit)
#define SURF_SEE_THROUGH	(SURF_TRANS33 | SURF_TRANS66 | SURF_ALPHA)	// blended or alpha-tested: not in the world's vertex buffer, never an overlay's base material
// a map author's flag on a translucent face: it keeps the lightmap the map was compiled with (no neutral fill)
#define SURF_BAKED_LIGHT	0x10000

typedef struct
{
	int				v[2];
	unsigned int	cachededgeoffset;
} medge_t;

// the world's material properties of one texinfo: the values derived from the BSP surface flags and
// the legacy rules, then the texture's own .props (image_t.props). The world draw reads these; differs says which a .props changed.
enum { RMW_ALPHA_OPAQUE, RMW_ALPHA_MASK, RMW_ALPHA_BLEND };
enum { RMW_DLIGHT_AUTO, RMW_DLIGHT_ON, RMW_DLIGHT_OFF };
#define RMW_D_SPEC		0x0001		// specular, roughness
#define RMW_D_ENV		0x0002		// env, env strength
#define RMW_D_RGB		0x0004		// lighting rgb
#define RMW_D_ALPHA		0x0008
#define RMW_D_REFL		0x0010		// reflection strength (window reflections)
#define RMW_D_FLOW		0x0020
#define RMW_D_DLIGHT	0x0040
#define RMW_D_SHADER	(RMW_D_SPEC | RMW_D_ENV | RMW_D_RGB)	// a lightmapped surface with one of these takes the world shader's PROPS program

typedef struct rm_wmat_s
{
	int			spec;				// specular: flag 0x400 (the BSP's, or gl_test_specular's name rules at load)
	float		roughness;			// 1
	int			env;				// 0 none, 1 engine (textures/reflmap.tga), 2 PATH
	char		env_path[64];
	struct image_s	*env_image;
	float		env_strength;		// 0.4
	float		refl_strength;		// window reflection: 0.1 (SURF_REFLECT_WEAK), 0.3 (SURF_REFLECT_STRONG), 0 none (doubled on the hardware renderers at draw)
	int			refl_fake;			// SURF_REFLECT_FAKE (with gl_reflections: blended GL_ONE, GL_SRC_COLOR)
	int			alpha;				// RMW_ALPHA_*: SURF_ALPHA -> mask (alpha test GL_GREATER 0.6, 0.03 with a transparent border), TRANS33 / TRANS66 -> blend
	float		alpha_value;		// mask: the cutoff; blend: 0.33 / 0.66; opaque 1
	float		flow;				// flow speed, units per second: SURF_FLOWING -> 32 (64 units every 2 s), else 0
	int			dlight;				// RMW_DLIGHT_*: auto = no dynamic lights on a specular surface while gl_specular is on
	float		rgb[3];				// lighting rgb (1, 1, 1)
	int			differs;			// RMW_D_*: keys a texture's .props set to another value than the derived one
} rm_wmat_t;

typedef struct mtexinfo_s
{
	float		vecs[2][4];
	int			flags;
	int			numframes;
	struct mtexinfo_s	*next;		// animation chain
	image_t		*image;
	rm_wmat_t	*wmat;				// the material properties (always set at load)
} mtexinfo_t;

#define	VERTEXSIZE	7

typedef struct glpoly_s
{
	struct	glpoly_s	*next;
	struct	glpoly_s	*chain;
	int		numverts;
	int		flags;			// for SURF_UNDERWATER (not needed anymore?)
	float	verts[4][VERTEXSIZE];	// variable sized (xyz s1t1 s2t2)
} glpoly_t;

typedef struct msurface_s
{
	int			visframe;		// should be drawn when node is crossed

	cplane_t	*plane;
	int			flags;

	int			firstedge;	// look up in model->surfedges[], negative numbers
	int			numedges;	// are backwards edges

	int			texturemins[2];	// the lightmap's frame: luxel 0's position on its axes (R_LightmapVecs), and
	int			extents[2];		// 16 x (its size in luxels - 1); a fine lightmap's (DECOUPLED_LM) where the face has one

	int			light_s, light_t;	// gl lightmap coordinates
	int			dlight_s, dlight_t; // gl lightmap coordinates for dynamic lightmaps
	glpoly_t	*polys;				// multiple if warped
	struct	msurface_s	*texturechain;
	struct  msurface_s	*lightmapchain;
	struct entity_s	*alpha_entity;		// on the translucent chain: the brush entity it belongs to (NULL = the world)
	int			alpha_frame;		// the frame (r_framecount) a brush entity put it on the chain

	mtexinfo_t	*texinfo;

// lighting info
	int			dlightframe;
	unsigned	dlightbits;

	int			lightmaptexturenum;
	byte		styles[MAXLIGHTMAPS];
	float		cached_light[MAXLIGHTMAPS];	// values currently used in lightmap
	byte		*samples;		// [numstyles*surfsize]
	float		(*lmvecs)[4];	// a fine lightmap's axes (DECOUPLED_LM: 16 x its record's rows); NULL: the texinfo's

	// world vertex buffer: the first vertex of the surface's polygons and how many they have (vbo_n 0: not in the buffer)
	int			vbo_first;
	int			vbo_n;
	int			styles_frame;		// the frame the style variants last took the surface (WL_Queue)
} msurface_t;

// The axes of a surface's lightmap: a world point's position on them less texturemins, divided by 16, is its luxel
// position (luxel (i, j) lit at (i, j)). A fine lightmap's own, else the texinfo's.
static inline float (*R_LightmapVecs (const msurface_t *surf))[4]
{
	return surf->lmvecs ? surf->lmvecs : surf->texinfo->vecs;
}

typedef struct mnode_s
{
// common with leaf
	int			contents;		// -1, to differentiate from leafs
	int			visframe;		// node needs to be traversed if current
	
	float		minmaxs[6];		// for bounding box culling

	struct mnode_s	*parent;

// node specific
	cplane_t	*plane;
	struct mnode_s	*children[2];	

	int			firstsurface;
	int			numsurfaces;
} mnode_t;



typedef struct mleaf_s
{
// common with node
	int			contents;		// wil be a negative contents number
	int			visframe;		// node needs to be traversed if current

	float		minmaxs[6];		// for bounding box culling

	struct mnode_s	*parent;

// leaf specific
	int			cluster;
	int			area;

	msurface_t	**firstmarksurface;
	int			nummarksurfaces;
} mleaf_t;

// one entry of a walk of the node tree on the map's stack; each walk uses the fields its recursive form passed down
// (node and side first: the world walk writes only them)
typedef struct mwalk_s
{
	struct mnode_s	*node;		// the node or leaf to visit
	int				side;		// a walk with work between its two children: the side it took first
	struct mnode_s	*parent;	// Mod_SetParent: the parent it gets
	vec3_t			start, end;	// a segment walk: the part of the segment past this node
	float			frac[2];	// OVL_RayFrac: the fractions at start and end
} mwalk_t;


//===================================================================

//
// Whole model
//

typedef enum {mod_bad, mod_brush, mod_sprite, mod_alias } modtype_t;

typedef struct model_s
{
	char		name[MAX_QPATH];

	int			registration_sequence;

	modtype_t	type;
	int			numframes;
	
	int			flags;

//
// volume occupied by the model graphics
//		
	vec3_t		mins, maxs;
	float		radius;
	float		diagonal;		// the world: its bounds' diagonal (Mod_WorldSize), 0 when its far plane would not be finite

//
// solid volume for clipping 
//
	qboolean	clipbox;
	vec3_t		clipmins, clipmaxs;

//
// brush model
//
	int			firstmodelsurface, nummodelsurfaces;
	int			lightmap;		// only for submodels

	int			numsubmodels;
	mmodel_t	*submodels;

	int			numplanes;
	cplane_t	*planes;

	int			numleafs;		// number of visible leafs, not counting 0
	mleaf_t		*leafs;

	int			numvertexes;
	mvertex_t	*vertexes;

	int			numedges;
	medge_t		*edges;

	int			numnodes;
	int			firstnode;
	mnode_t		*nodes;
	int			nodedepth;		// the most nodes on a path from a head node down, measured when the tree is checked
	mwalk_t		*walk;			// nodedepth + 1 entries, from the map's memory: the stack of the walks of the node tree,
								// one walk at a time; a push past nodedepth is an ERR_DROP naming the walk

	int			numtexinfo;
	mtexinfo_t	*texinfo;

	int			numsurfaces;
	msurface_t	*surfaces;
	int			numovlsurfaces;	// map overlay surfaces at surfaces[numsurfaces ..], 0 without an overlay

	int			numsurfedges;
	int			*surfedges;

	int			nummarksurfaces;
	msurface_t	**marksurfaces;

	dvis_t		*vis;
	int			vissize;		// bytes of vis
	// three rows of the clusters (vis->numclusters + 31) >> 5 four-byte words long, from the map's memory (none without
	// vis): every cluster visible, Mod_DecompressVis's row, and Mod_ViewPVS's row of two clusters
	byte		*novis, *pvsrow, *mergedpvs;

	struct mskyclip_s	*skyscratch;	// the scratch of the sky's clip (gl_warp.c) for the map's sky polygons, from the
										// map's memory; NULL without sky faces

	byte		*lightdata;
	int			lightsize;		// bytes of lightdata; the map's own copy of it follows, which light paint never changes
	struct lightgrid_s	*lightgrid;	// the map's light grid (BSPX LIGHTGRID_OCTREE, gl_bspx.h) in its memory; NULL: none

	// for alias models and skins
	image_t		*skins[MAX_MD2SKINS];

	int			extradatasize;
	void		*extradata;

	void			*fxprops;	// sprite models: their .props resolved (an fx_props_t in the hunk), NULL when none
	struct rmodel_s	*rm;		// MD2 / MDX: the render model (gl_rmodel.h), allocated in the model's hunk
} model_t;

//============================================================================

void	Mod_ClearAll (void);
model_t *Mod_ForName (char *name, qboolean crash);
extern model_t	*loadmodel;				// the model being loaded (gl_model.c)
float	Mod_LinearToSrgb (float x);
void	LP_LoadMapFile (model_t *map);		// the map's light paint file (maps/NAME.pnt)
mleaf_t *Mod_PointInLeaf (vec3_t p, model_t *model);
byte	*Mod_ClusterPVS (int cluster, model_t *model);
byte	*Mod_ViewPVS (int cluster, int cluster2, model_t *model);	// the row of the clusters visible from cluster, merged with cluster2's when they differ

void	Mod_Modellist_f (void);

// the bytes Hunk_Alloc takes for size bytes: whole cache lines
#define	HUNK_BYTES(size)	(((long long)(size) + 31) & ~31LL)
void	*Mod_Alloc (int size);		// the map's hunk while a map loads: refuses the map past the reservation
_Noreturn void	Mod_NoMemory (void);	// refuses the map being loaded: not enough memory for it

// The sky's clip (gl_warp.c, ClipSkyPolygon), sized at load for the map's largest sky polygon: each of its stages cuts a
// polygon by a plane into two halves, the polygons of the next stage. Each array has room for the copy of a polygon's
// first vertex that closes it.
#define	SKY_STAGES	6
typedef struct
{
	float		*dists;				// the distance and the side of each vertex of the stage's polygon
	int			*sides;
	vec3_t		*halves[2];
} mskystage_t;
typedef struct mskyclip_s
{
	vec3_t		*input;				// stage 0's polygon (R_AddSkySurface)
	mskystage_t	stage[SKY_STAGES];
} mskyclip_t;
long long	GL_SkyClipBytes (int maxverts);		// the hunk bytes of the scratch for polygons of maxverts vertexes
void		GL_SkyClipSet (mskyclip_t *clip, int maxverts, byte *mem);	// the scratch laid out in mem

// A warped face is cut by GL_SubdivideSurface (gl_warp.c) in levels, on buffers sized from the counts of each cut.
// GL_WarpRange sets, from the world's bounds, the range of the faces' vertexes and the most levels. GL_WarpPoints gives
// room for a face's vertexes in the order of its edges (no memory refuses the map); GL_WarpBytes, the hunk bytes the
// pieces of the numverts vertexes put there take, and the most vertexes of a piece's polygon (with its centre and the
// closing copy) into *largest (0 and 0 for a face that is refused when it is built: numverts below 0, a vertex out of
// range); the count stops once it passes INT_MAX (the map is refused), so a larger result is not exact. GL_WarpFree
// gives the buffers back.
void		GL_WarpRange (const vec3_t mins, const vec3_t maxs);
vec3_t		*GL_WarpPoints (int numedges);
long long	GL_WarpBytes (int numverts, int *largest);
void		GL_WarpFree (void);

void	Mod_FreeAll (void);
void	Mod_Shutdown (void);
model_t	*Mod_KnownModel (int slot);
void	Mod_Free (model_t *mod);
