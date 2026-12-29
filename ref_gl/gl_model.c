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
// models.c -- model loading and caching

#define R_LOG_AREA	LA_MODEL		// this file's prints are in this log area (R_Printf, gl_local.h)
#include "gl_local.h"
#include "gl_bsp.h"
#include "gl_bspx.h"
#include "gl_prof.h"
#include "gl_rmodel.h"
#include "gl_core.h"
#include "gl_rmgpu.h"
#include "gl_crash.h"
#include "../qcommon/fmt_image.h"
#include <limits.h>

model_t	*loadmodel;
int		modfilelen;

static void Mod_LoadSpriteModel (model_t *mod, void *buffer);
static void Mod_LoadBrushModel (model_t *mod, void *buffer);
static void Mod_LoadAliasModel (model_t *mod, void *buffer);
static void Mod_LoadAliasModelEx (model_t *mod, void *buffer, byte *gonly, int gonlylen, int gkind);
static void Mod_DiscardRefused (void);

// The known models live in blocks that are added as the table grows and are not moved or freed before shutdown, so
// a model_t pointer the client holds stays valid however many models are registered. Slot 0 is the world.
#define	MOD_BLOCK_MODELS	64

static model_t	**mod_blocks;
static int		mod_numknown;		// slots in use (some may be empty)

// the inline * models of the current map are kept separate, in blocks as many as the map needs: a block the map uses is
// not moved, so a model_t pointer the client holds stays valid while the map is loaded
static model_t	**mod_inline;
static int		mod_inlineroom;		// the inline models the blocks hold

/*
===============
Mod_Slot

The model in a slot of the table (slot < mod_numknown)
===============
*/
static model_t *Mod_Slot (int slot)
{
	return &mod_blocks[slot / MOD_BLOCK_MODELS][slot % MOD_BLOCK_MODELS];
}

/*
===============
Mod_KnownModel

The model in a slot of the table, or NULL past the last one: for walking every model
===============
*/
model_t *Mod_KnownModel (int slot)
{
	if (slot < 0 || slot >= mod_numknown)
		return NULL;
	return Mod_Slot (slot);
}

/*
===============
Mod_NewSlot

Takes the next slot of the table, adding a block when the last one is full
===============
*/
static model_t *Mod_NewSlot (void)
{
	if (mod_numknown % MOD_BLOCK_MODELS == 0)
	{
		int		numBlocks = mod_numknown / MOD_BLOCK_MODELS;

		mod_blocks = R_Realloc (mod_blocks, (numBlocks + 1) * sizeof(*mod_blocks), "Mod_NewSlot");
		mod_blocks[numBlocks] = R_Calloc (MOD_BLOCK_MODELS, sizeof(model_t), "Mod_NewSlot");
	}
	return Mod_Slot (mod_numknown++);
}

// inline model num of the current map (num < mod_inlineroom)
static model_t *Mod_Inline (int num)
{
	return &mod_inline[num / MOD_BLOCK_MODELS][num % MOD_BLOCK_MODELS];
}

// room for count inline models, and no more blocks than that (the models past a map's count are not reached: "*N" is
// checked against the map's); false when there is no memory for it
static qboolean Mod_InlineRoom (int count)
{
	model_t	**blocks, *block;

	while (mod_inlineroom - MOD_BLOCK_MODELS >= count)
	{
		mod_inlineroom -= MOD_BLOCK_MODELS;
		free (mod_inline[mod_inlineroom / MOD_BLOCK_MODELS]);
	}
	while (mod_inlineroom < count)
	{
		blocks = realloc (mod_inline, (mod_inlineroom / MOD_BLOCK_MODELS + 1) * sizeof(*mod_inline));
		if (!blocks)
			return false;
		mod_inline = blocks;
		block = calloc (MOD_BLOCK_MODELS, sizeof(model_t));
		if (!block)
			return false;
		mod_inline[mod_inlineroom / MOD_BLOCK_MODELS] = block;
		mod_inlineroom += MOD_BLOCK_MODELS;
	}
	return true;
}

int		registration_sequence;

/*
===============
Mod_PointInLeaf
===============
*/
mleaf_t *Mod_PointInLeaf (vec3_t p, model_t *model)
{
	mnode_t		*node;
	float		d;
	cplane_t	*plane;
	
	if (!model || !model->nodes)
		ri.Sys_Error (ERR_DROP, "Mod_PointInLeaf: bad model");

	node = model->nodes;
	while (1)
	{
		if (node->contents != -1)
			return (mleaf_t *)node;
		plane = node->plane;
		d = DotProduct (p,plane->normal) - plane->dist;
		if (d > 0)
			node = node->children[0];
		else
			node = node->children[1];
	}
	
	return NULL;	// never reached
}


/*
===================
Mod_DecompressVis
===================
*/
byte *Mod_DecompressVis (byte *in, model_t *model)
{
	byte	*decompressed = model->pvsrow;
	int		c;
	byte	*out, *inend;
	int		row;

	row = (model->vis->numclusters+7)>>3;	
	out = decompressed;
	inend = (byte *)model->vis + model->vissize;

	if (!in)
	{	// no vis info, so make all visible
		while (row)
		{
			*out++ = 0xff;
			row--;
		}
		return decompressed;		
	}

	// the rows are inside the lump and as long as the clusters need; what runs out is left not visible
	do
	{
		if (in >= inend)
			break;
		if (*in)
		{
			*out++ = *in++;
			continue;
		}
		if (inend - in < 2)
			break;

		c = in[1];
		in += 2;
		if (c > row - (out - decompressed))
			c = row - (int)(out - decompressed);
		while (c)
		{
			*out++ = 0;
			c--;
		}
	} while (out - decompressed < row);
	while (out - decompressed < row)
		*out++ = 0;
	
	return decompressed;
}

/*
==============
Mod_ClusterPVS
==============
*/
byte *Mod_ClusterPVS (int cluster, model_t *model)
{
	if (cluster < 0 || !model->vis || cluster >= model->vis->numclusters)
		return model->novis;
	return Mod_DecompressVis ( (byte *)model->vis + model->vis->bitofs[cluster][DVIS_PVS],
		model);
}

/*
==============
Mod_ViewPVS

The row of the clusters visible from cluster, merged with cluster2's when they differ (a view that straddles two)
==============
*/
byte *Mod_ViewPVS (int cluster, int cluster2, model_t *model)
{
	byte	*pvs;
	int		i, numlongs;

	pvs = Mod_ClusterPVS (cluster, model);

	// the view may straddle two clusters (at a water surface): see from both
	if (cluster2 != cluster)
	{
		numlongs = (model->vis->numclusters + 31) >> 5;
		memcpy (model->mergedpvs, pvs, numlongs * 4);
		pvs = Mod_ClusterPVS (cluster2, model);
		for (i = 0; i < numlongs; i++)
			((int *)model->mergedpvs)[i] |= ((int *)pvs)[i];
		pvs = model->mergedpvs;
	}
	return pvs;
}


//===============================================================================

// the modellist mark of an MD2 / MDX model: H its file has sub-unit positions (HD frames), D r_dewobble smoothed them
static char Mod_ListMark (const model_t *mod)
{
	const rmodel_t	*rm = mod->type == mod_alias ? mod->rm : NULL;

	if (!rm || rm->gltf || !rm->fpos)
		return ' ';
	return rm->dewobbled ? 'D' : 'H';
}

/*
================
Mod_Modellist_f
================
*/
void Mod_Modellist_f (void)
{
	int		i;
	model_t	*mod;
	int		total;

	total = 0;
	Mod_DiscardRefused ();
	R_Printf (PRINT_ALL,"Loaded models:\n");
	for (i = 0; (mod = Mod_KnownModel (i)) != NULL; i++)
	{
		if (!mod->name[0])
			continue;
		R_Printf (PRINT_ALL, "%c %8i : %s\n", Mod_ListMark (mod), mod->extradatasize, mod->name);
		total += mod->extradatasize;
	}
	R_Printf (PRINT_ALL, "Total resident: %i\n", total);
}


/*
==================
Mod_ForName

Loads in a model for the given name
==================
*/
static model_t *Mod_ForName_ (char *name, qboolean crash);
model_t *Mod_ForName (char *name, qboolean crash)
{
	model_t	*m, *r;
	int		i, known = 0;
	double	t0;

	if (!Lag_Active () || !name || !name[0] || name[0] == '*')
		return Mod_ForName_ (name, crash);
	for (i = 0; (m = Mod_KnownModel (i)) != NULL; i++)
		if (m->name[0] && !strcmp (m->name, name))
		{
			known = 1;
			break;
		}
	if (known)
		return Mod_ForName_ (name, crash);
	t0 = Prof_NowMs ();
	PROF_BEGIN (PROF_MODLOAD);
	r = Mod_ForName_ (name, crash);
	PROF_END (PROF_MODLOAD);
	PROF_COUNT (PROFC_MODEL_LOADS, 1);
	Lag_Event ("model", name, Prof_NowMs () - t0);
	return r;
}

/*
===============
Mod_DiscardRefused

A load that a loader refuses leaves the model's slot (named, no size recorded) and the file's block taken, because the
refusal does not return. Whatever asks for models next gives them back first, so that a refused model is not found as loaded.
===============
*/
static model_t	*mod_loading;			// the model of a load that has not finished
static void		*mod_loadingfile;		// its file, until a loader takes it over

static void Mod_DiscardRefused (void)
{
	model_t		*model = mod_loading;

	if (!model)
		return;
	mod_loading = NULL;
	if (mod_loadingfile)
		ri.FS_FreeFile (mod_loadingfile);
	mod_loadingfile = NULL;
	if (model == Mod_Slot (0))		// the world's slot only: a refused model of another slot never owned the world's buffers
	{
		LM_FreeMap ();
		GL_WarpFree ();
	}
	Mod_Free (model);
}

static model_t *Mod_ForName_ (char *name, qboolean crash)
{
	model_t		*model;
	unsigned	*fileData;
	int			inlineNum, slot, gltfLen, nameLen;

	Mod_DiscardRefused ();
	if (!name || !name[0])
		ri.Sys_Error (ERR_DROP, "Mod_ForName: NULL name");

	// "*N" names a submodel of the current world
	if (name[0] == '*')
	{
		inlineNum = atoi (name+1);
		if (inlineNum < 1 || !r_worldmodel || inlineNum >= r_worldmodel->numsubmodels)
			ri.Sys_Error (ERR_DROP, "bad inline model number");
		return Mod_Inline (inlineNum);
	}

	// already loaded
	for (slot = 0; (model = Mod_KnownModel (slot)) != NULL; slot++)
	{
		if (!model->name[0])
			continue;
		if (!strcmp (model->name, name))
			return model;
	}

	// take the first empty slot, or grow the table by one
	for (slot = 0; (model = Mod_KnownModel (slot)) != NULL; slot++)
	{
		if (!model->name[0])
			break;
	}
	if (!model)
		model = Mod_NewSlot ();
	strncpy (model->name, name, sizeof(model->name) - 1);
	model->name[sizeof(model->name) - 1] = 0;

	CR_Asset (model->name);
	mod_loading = model;
	mod_loadingfile = NULL;
	modfilelen = ri.FS_LoadFile (model->name, (void **)&fileData);
	if (!fileData)
	{
		// a model that exists only as X.glb, X.gltf or X.md3
		int		repKind = 0;
		byte	*gltfData = RM_FindReplacementOnly (model->name, &gltfLen, &repKind);

		if (gltfData)
		{
			loadmodel = model;
			modfilelen = gltfLen;
			Mod_LoadAliasModelEx (model, NULL, gltfData, gltfLen, repKind);		// frees gltfData
			loadmodel->extradatasize = Hunk_End ();
			mod_loading = NULL;
			return model;
		}
		if (crash)
			ri.Sys_Error (ERR_DROP, "Mod_NumForName: %s not found", model->name);
		memset (model->name, 0, sizeof(model->name));
		mod_loading = NULL;
		return NULL;
	}

	loadmodel = model;

	// a glTF file named directly
	nameLen = strlen (model->name);
	if ((nameLen > 4 && !Q_stricmp (model->name + nameLen - 4, ".glb"))
		|| (nameLen > 5 && !Q_stricmp (model->name + nameLen - 5, ".gltf")))
	{
		Mod_LoadAliasModelEx (model, NULL, (byte *)fileData, modfilelen,
			!Q_stricmp (model->name + nameLen - 4, ".glb") ? RM_REP_GLB : RM_REP_GLTF);		// frees fileData
		loadmodel->extradatasize = Hunk_End ();
		mod_loading = NULL;
		return model;
	}

	// a Quake III MD3 file named directly (or found by its magic number): an MD3-only model
	if (modfilelen >= 4 && LittleLong (*(unsigned *)fileData) == IDMD3HEADER)
	{
		Mod_LoadAliasModelEx (model, NULL, (byte *)fileData, modfilelen, RM_REP_MD3);		// frees fileData
		loadmodel->extradatasize = Hunk_End ();
		mod_loading = NULL;
		return model;
	}

	// pick the loader from the file's magic number; a file shorter than the number has none
	mod_loadingfile = fileData;
	switch (modfilelen >= 4 ? LittleLong (*(unsigned *)fileData) : 0)
	{
	case IDALIASHEADER:
	case IDMDXHEADER:
		Mod_LoadAliasModel (model, fileData);		// starts its own hunk
		break;

	case IDSPRITEHEADER:
		loadmodel->extradata = Hunk_Begin (0x10000);
		Mod_LoadSpriteModel (model, fileData);
		break;

	default:
		if (BSP_Layout (fileData, modfilelen) == BSP_UNKNOWN)
			ri.Sys_Error (ERR_DROP, "Mod_NumForName: unknown fileid for %s", model->name);
		Mod_LoadBrushModel (model, fileData);		// IBSP or QBSP: starts its own hunk, sized from the map
		break;
	}

	loadmodel->extradatasize = Hunk_End ();

	ri.FS_FreeFile (fileData);
	mod_loadingfile = NULL;
	mod_loading = NULL;

	return model;
}

/*
===============================================================================

					BRUSHMODEL LOADING

===============================================================================
*/

// the map refused with the decoder's reason (an ERR_DROP leaves the load: ri.Sys_Error does not return)
static _Noreturn void Mod_Refuse (const rbsp_t *map)
{
	ri.Sys_Error (ERR_DROP, "%s", map->error);
	abort ();
}

_Noreturn void Mod_NoMemory (void)
{
	ri.Sys_Error (ERR_DROP, "Mod_LoadBrushModel: not enough memory for map %s", loadmodel->name);
	abort ();
}

// memory of the map's hunk, which the map's counts reserved (Hunk_TryBegin); past the reservation the map is refused
void *Mod_Alloc (int size)
{
	void	*p = Hunk_Alloc (size);

	if (!p)
		Mod_NoMemory ();
	return p;
}

/*
=================
Mod_BuildLighting
=================
*/
static void Mod_BuildLighting (const rbsp_t *map)
{
	const byte	*data;
	int			size;

	data = RBSP_Bytes (map, LUMP_LIGHTING, &size);
	if (!size)
	{
		loadmodel->lightdata = NULL;
		loadmodel->lightsize = 0;
		return;
	}
	// the lighting twice: the second copy is the map's light, which light paint leaves alone (R_LightPoint reads it)
	loadmodel->lightdata = Mod_Alloc (2 * size);
	loadmodel->lightsize = size;
	memcpy (loadmodel->lightdata, data, size);
	memcpy (loadmodel->lightdata + size, data, size);
}


/*
=================
Mod_BuildVisibility

The visibility lump (RBSP_Open checked its table) in native byte order, and the map's three rows of the clusters
=================
*/
static void Mod_BuildVisibility (const rbsp_t *map)
{
	const byte	*data;
	int			i, size, rowbytes;

	data = RBSP_Bytes (map, LUMP_VISIBILITY, &size);
	loadmodel->vissize = size;
	if (!map->vis)
	{
		loadmodel->vis = NULL;
		return;
	}
	loadmodel->vis = Mod_Alloc (size);
	memcpy (loadmodel->vis, data, size);
	loadmodel->vis->numclusters = map->numclusters;
	for (i = 0; i < map->numclusters; i++)
	{
		loadmodel->vis->bitofs[i][DVIS_PVS] = LittleLong (loadmodel->vis->bitofs[i][DVIS_PVS]);
		loadmodel->vis->bitofs[i][DVIS_PHS] = LittleLong (loadmodel->vis->bitofs[i][DVIS_PHS]);
	}

	rowbytes = ((map->numclusters + 31) >> 5) * 4;
	loadmodel->novis = Mod_Alloc (rowbytes);
	memset (loadmodel->novis, 0xff, rowbytes);
	loadmodel->pvsrow = Mod_Alloc (rowbytes);
	loadmodel->mergedpvs = Mod_Alloc (rowbytes);
}


/*
=================
Mod_BuildVertexes
=================
*/
static void Mod_BuildVertexes (const rbsp_t *map)
{
	mvertex_t	*out;
	int			i, count = RBSP_Count (map, LUMP_VERTEXES);

	out = Mod_Alloc (count * sizeof(*out));
	loadmodel->vertexes = out;
	loadmodel->numvertexes = count;
	for (i = 0; i < count; i++, out++)
		RBSP_Vertex (map, i, out->position);
}

/*
=================
RadiusFromBounds
=================
*/
float RadiusFromBounds (vec3_t mins, vec3_t maxs)
{
	int		i;
	vec3_t	corner;

	for (i=0 ; i<3 ; i++)
	{
		corner[i] = fabs(mins[i]) > fabs(maxs[i]) ? fabs(mins[i]) : fabs(maxs[i]);
	}

	return VectorLength (corner);
}



/*
=================
Mod_BuildSubmodels
=================
*/
static void Mod_BuildSubmodels (const rbsp_t *map)
{
	dmodel_t	in;
	mmodel_t	*out;
	int			i, j, count = RBSP_Count (map, LUMP_MODELS);

	out = Mod_Alloc (count * sizeof(*out));
	loadmodel->submodels = out;
	loadmodel->numsubmodels = count;
	for (i = 0; i < count; i++, out++)
	{
		RBSP_Model (map, i, &in);
		for (j=0 ; j<3 ; j++)
		{	// spread the mins / maxs by a pixel
			out->mins[j] = in.mins[j] - 1;
			out->maxs[j] = in.maxs[j] + 1;
			out->origin[j] = in.origin[j];
		}
		out->radius = RadiusFromBounds (out->mins, out->maxs);
		out->headnode = in.headnode;
		out->firstface = in.firstface;
		out->numfaces = in.numfaces;
	}
}

/*
=================
Mod_WorldSize

The bounds of the world's first node, where the world walk starts, which hold every face the world draws; not submodel
0's bounds, which some compilers write as +-99999 or past it. Read from the file, before the faces are counted: they
give the range of the warped faces' vertexes (GL_WarpRange), and the length of their diagonal is the map's (no two of
its points are farther apart; 0 when the far plane it gives would not be a finite number)
=================
*/
static void Mod_WorldSize (rbsp_t *map)
{
	bspnode_t	node;
	vec3_t		size;
	float		length;

	if (!RBSP_Node (map, 0, &node))		// RBSP_Open refuses a map without nodes; a bad node 0 refuses it here
		Mod_Refuse (map);
	VectorSubtract (node.maxs, node.mins, size);
	length = VectorLength (size);
	loadmodel->diagonal = isfinite (length * 2) ? length : 0;
	GL_WarpRange (node.mins, node.maxs);
}

/*
=================
Mod_BuildEdges
=================
*/
static void Mod_BuildEdges (rbsp_t *map)
{
	bspedge_t	in;
	medge_t		*out;
	int			i, count = RBSP_Count (map, LUMP_EDGES);

	out = Mod_Alloc ((count + 1) * sizeof(*out));
	loadmodel->edges = out;
	loadmodel->numedges = count;
	for (i = 0; i < count; i++, out++)
	{
		if (!RBSP_Edge (map, i, &in))
			Mod_Refuse (map);
		out->v[0] = in.v[0];
		out->v[1] = in.v[1];
	}
}

/*
=================
Mod_BuildTexinfo
=================
*/
// gl_test_specular 1: the textures (matched anywhere in the name) that get the specular flag
static const char	*spec_alpha_names[] =
{
	"bricks/b_sr_v26",
	"bricks/b_sr_v27",
	"bricks/b_sr_v30",
	"bricks/b_sr_v31",
	"floors/dr_sr_v1",
	"props/w_sr_m6d",
	"props/w_sr_m6e",
	"pvglass/pv_g10",
	"wood/wd_st_m3",
};

// the specular flag (0x400) that gl_test_specular adds to a texture
static int Mod_TestSpecular (int surfFlags, const char *textureName)
{
	int		testLevel, nameNum, notChosen;

	testLevel = (int)gl_test_specular->value;
	if (!testLevel)
		return surfFlags;

	if (testLevel == 1)
	{
		for (nameNum = 0; nameNum < sizeof(spec_alpha_names) / sizeof(spec_alpha_names[0]); nameNum++)
		{
			if (strstr (textureName, spec_alpha_names[nameNum]))
			{
				surfFlags |= SURF_SPECULAR;
				break;
			}
		}
		return surfFlags;
	}

	notChosen = 0;
	if (surfFlags & SURF_METAL)
	{
		if (surfFlags & (SURF_SEE_THROUGH | SURF_NOLIGHTMAP))
			notChosen = 1;
		else
			surfFlags |= SURF_SPECULAR;
	}
	else
	{
		if ((surfFlags & (SURF_SEE_THROUGH | SURF_NOLIGHTMAP)) || (gl_test_specular->value != 3.0f && !strstr (textureName, "metals/")))
			notChosen = 1;
		else
			surfFlags |= SURF_SPECULAR;
	}

	// level 4 and up also takes most of the rest
	if (notChosen && testLevel >= 4 && !(surfFlags & (SURF_ALPHA | SURF_NOLIGHTMAP)))
		surfFlags |= SURF_SPECULAR;

	return surfFlags;
}

// the name of a texinfo's texture, which is as long as its field and need not end in a zero (name: room for one more)
static void Mod_TexName (const texinfo_t *in, char *name)
{
	memcpy (name, in->texture, sizeof(in->texture));
	name[sizeof(in->texture)] = 0;
}

// the texinfo's axes, flags and animation chains (Mod_TexinfoImages gives them their pictures and materials)
static void Mod_BuildTexinfo (rbsp_t *map)
{
	texinfo_t	src;
	mtexinfo_t	*dst, *frame;
	int			texNum, count = RBSP_Count (map, LUMP_TEXINFO);
	char		texName[sizeof(src.texture) + 1];

	dst = Mod_Alloc (count*sizeof(*dst));

	loadmodel->texinfo = dst;
	loadmodel->numtexinfo = count;

	for (texNum = 0; texNum < count; texNum++, dst++)
	{
		if (!RBSP_Texinfo (map, texNum, &src))
			Mod_Refuse (map);
		// both texture axes, each with its offset
		memcpy (dst->vecs, src.vecs, sizeof(dst->vecs));
		if (src.nexttexinfo > 0)
			dst->next = loadmodel->texinfo + src.nexttexinfo;
		Mod_TexName (&src, texName);
		dst->flags = Mod_TestSpecular (src.flags, texName);
	}

	// the length of each texture animation chain (a chain that does not come back to its start is not one)
	for (texNum = 0; texNum < count; texNum++)
	{
		dst = &loadmodel->texinfo[texNum];
		dst->numframes = 1;
		for (frame = dst->next; frame && frame != dst; frame = frame->next)
			if (++dst->numframes > count)
				ri.Sys_Error (ERR_DROP, "MOD_LoadBmodel: texinfo chain %i does not end in %s", texNum, loadmodel->name);
	}
}

// the texinfo's pictures, and their materials: derived from the flags, then the texture's own .props
static void Mod_TexinfoImages (rbsp_t *map)
{
	texinfo_t	src;
	mtexinfo_t	*dst;
	int			texNum;
	char		imageName[MAX_QPATH];
	char		texName[sizeof(src.texture) + 1];
	rm_wmat_t	*material;

	for (texNum = 0, dst = loadmodel->texinfo; texNum < loadmodel->numtexinfo; texNum++, dst++)
	{
		RBSP_Texinfo (map, texNum, &src);		// checked by Mod_BuildTexinfo
		Mod_TexName (&src, texName);
		Com_sprintf (imageName, sizeof(imageName), "textures/%s.tga", texName);

		if (dst->flags & SURF_ALPHA)
			dst->image = GL_FindImage (imageName, IT_ALPHA_WALL);
		else if (dst->flags & SURF_NOLIGHTMAP)
			dst->image = GL_FindImage (imageName, it_wall);
		else
			dst->image = GL_FindWorldImage (imageName);
		if (!dst->image)
		{
			R_Printf (PRINT_ALL, "Couldn't load %s\n", imageName);
			dst->image = r_notexture;
		}

		material = (rm_wmat_t *)Mod_Alloc (sizeof(*material));
		dst->wmat = material;
		if (RM_WorldMat (material, dst->flags, (const rm_propset_t *)dst->image->props) && material->differs)
			R_Printf (PRINT_ALL, "%s: material from its .props (differs %x)\n", imageName, material->differs);
		// a fence's alpha test: above 0.6, or above 0.03 for a picture with a transparent border (a .props alpha wins)
		if ((dst->flags & SURF_ALPHA) && !RM_ImagePropsAlpha ((const rm_propset_t *)dst->image->props))
			material->alpha_value = dst->image->alpha_border ? 0.03f : 0.6f;
		if (material->env == 2)
		{
			material->env_image = GL_FindImage (material->env_path, it_skin);
			if (!material->env_image || material->env_image == r_notexture)
			{
				R_Printf (PRINT_ALL, "%s: env %s: no such image (the engine's reflection map is used)\n", imageName, material->env_path);
				material->env_image = NULL;
				material->env = 1;
			}
		}
	}
}

/*
================
CalcSurfaceExtents

Fills in s->texturemins[] and s->extents[]
================
*/
void CalcSurfaceExtents (msurface_t *s)
{
	bspaxis_t	axis[2] = {{0}};
	int			i, j, e;
	mvertex_t	*v;
	mtexinfo_t	*tex = s->texinfo;

	for (i=0 ; i<s->numedges ; i++)
	{
		e = loadmodel->surfedges[s->firstedge+i];
		if (e >= 0)
			v = &loadmodel->vertexes[loadmodel->edges[e].v[0]];
		else
			v = &loadmodel->vertexes[loadmodel->edges[-e].v[1]];

		for (j=0 ; j<2 ; j++)
			BSP_AxisAdd (&axis[j], BSP_TexCoord (v->position, tex->vecs[j]), i == 0);
	}

	for (i=0 ; i<2 ; i++)
	{
		// no edges, or a coordinate that is not a number or out of range: no extents (Mod_FaceSamples refuses a lit surface)
		if (s->numedges <= 0 || !BSP_AxisExtents (&axis[i], &s->texturemins[i], &s->extents[i]))
		{
			s->texturemins[i] = 0;
			s->extents[i] = -1;
		}
	}
}


/*
=================
Mod_NeutralLightmap

The first style of a translucent surface's lightmap, at the given offset in the lightdata, is set
to the texture's own brightness, the level the original game draws translucent surfaces at;
dynamic lights and light paint add to it. The map's own copy of the lighting gets the same level.
False when the samples' offset is not inside the lightdata.
=================
*/
static qboolean Mod_NeutralLightmap (msurface_t *surf)
{
	int		size = ((surf->extents[0] >> 4) + 1) * ((surf->extents[1] >> 4) + 1) * 3;		// Mod_FaceSamples has seen that this fits an int
	int		level = (int)(gl_state.inverse_intensity * 255);
	int		lightOffset = (int)(surf->samples - loadmodel->lightdata);

	if (lightOffset < 0 || size > loadmodel->lightsize - lightOffset)
		return false;
	memset (surf->samples, level, size);
	memset (surf->samples + loadmodel->lightsize, level, size);
	return true;
}

/*
=================
Mod_TranslucentLightmap

A translucent face (SURF_TRANS33 / SURF_TRANS66, not water) is lit: its lightmap starts at the level it was
drawn at before, and dynamic lights and light paint add to it. A face with the map author's SURF_BAKED_LIGHT, and
a fence (SURF_ALPHA), keep the lightmap the map was compiled with. A face without light data is drawn flat, as
before: SURF_UNLIT, no lightmap.
=================
*/
static void Mod_TranslucentLightmap (msurface_t *surf)
{
	if (surf->texinfo->flags & (SURF_ALPHA | SURF_BAKED_LIGHT))
		return;
	if (!surf->samples || !Mod_NeutralLightmap (surf))
		surf->flags |= SURF_UNLIT;
}

/*
=================
Mod_FitFenceTile

A fence (SURF_ALPHA with an image that has alpha) whose polygon fits one tile of its texture from top to bottom
(to within half a texel) has its texture coordinates moved into that tile. Unless it stays half a texel clear of
both edges, or the texture's .props already clamps it, it is drawn with the texture's T wrap clamped to the edge
(SURF_CLAMP_T): a fence's edge row would otherwise blend with the opposite edge's.
=================
*/
static void Mod_FitFenceTile (msurface_t *surf)
{
	glpoly_t	*poly = surf->polys;
	image_t		*image = surf->texinfo->image;
	float		half, base, lowest, highest, *vert;
	int			vertNum;

	if (!(surf->texinfo->flags & SURF_ALPHA) || !image->has_alpha || !poly || poly->numverts < 1 || poly->next || poly->chain)
		return;

	lowest = highest = poly->verts[0][4];
	for (vertNum = 1, vert = poly->verts[1]; vertNum < poly->numverts; vertNum++, vert += VERTEXSIZE)
	{
		if (vert[4] < lowest)
			lowest = vert[4];
		else if (vert[4] > highest)
			highest = vert[4];
	}

	half = 0.5f / image->height;
	base = floor (half + lowest);
	if (half <= highest - base - 1.0f)
		return;

	for (vertNum = 0, vert = poly->verts[0]; vertNum < poly->numverts; vertNum++, vert += VERTEXSIZE)
		vert[4] -= base;
	if ((lowest - base < half || highest - base > 1.0f - half) && !RM_ImagePropsWrap ((const rm_propset_t *)image->props))
		surf->flags |= SURF_CLAMP_T;
}

/*
=================
Mod_FaceSamples

The lighting samples of a face, at lightOffset in the lightdata (-1: none, NULL). A surface with a lightmap is refused when it
has no extents, or its lightmap is larger than the video driver's textures, with or without samples, or its lightmap (one for
each of its styles) is not inside the lighting. A surface without a lightmap has no samples when its offset is outside the
lighting. A map without lighting has no samples on any face.
=================
*/
static byte *Mod_FaceSamples (const msurface_t *surf, int lightOffset, int faceNum)
{
	int		nummaps, luxels, w, h;

	if (surf->texinfo->flags & SURF_NOLIGHTMAP)
		return (lightOffset >= 0 && lightOffset <= loadmodel->lightsize) ? loadmodel->lightdata + lightOffset : NULL;

	if (surf->extents[0] < 0 || surf->extents[1] < 0)
		ri.Sys_Error (ERR_DROP, "Bad surface extents of face %i in %s", faceNum, loadmodel->name);
	w = (surf->extents[0] >> 4) + 1;
	h = (surf->extents[1] >> 4) + 1;
	if (!GL_LightmapFits (w, h))
		ri.Sys_Error (ERR_DROP, "Mod_LoadBrushModel: the lightmap of face %i in %s is %i by %i luxels, more than the video driver's textures hold (%i)",
			faceNum, loadmodel->name, w, h, GL_MaxLightmapSide ());
	// a lightmap is built in the light block (12 bytes a luxel) and its scratch (4): the byte counts must fit an int
	if (!BSP_CountFits (w, h) || !BSP_CountFits (w * h, 16))
		Mod_NoMemory ();
	if (lightOffset == -1 || !loadmodel->lightdata)
		return NULL;
	luxels = w * h;
	for (nummaps = 0; nummaps < MAXLIGHTMAPS && surf->styles[nummaps] != 255; nummaps++)
		;
	if (lightOffset < 0 || lightOffset > loadmodel->lightsize || (nummaps > 0 && luxels > (loadmodel->lightsize - lightOffset) / (3 * nummaps)))
		ri.Sys_Error (ERR_DROP, "MOD_LoadBmodel: bad lighting offset %i of face %i in %s", lightOffset, faceNum, loadmodel->name);
	return loadmodel->lightdata + lightOffset;
}

/*
=================
Mod_BuildFaces

The faces as surfaces: edges, plane, texinfo, extents, light styles and samples; a warped face is cut into its pieces
(Mod_LoadFaces gives the others their lightmaps and polygons)
=================
*/
static void Mod_BuildFaces (rbsp_t *map)
{
	bspface_t	src;
	msurface_t	*dst;
	int			count = RBSP_Count (map, LUMP_FACES), faceNum;
	int			styleNum, axis;

	// with a map overlay the array has room for its surfaces after the faces
	dst = OVL_SurfaceArray (loadmodel, count);
	if (!dst)
		dst = Mod_Alloc (count*sizeof(*dst));

	loadmodel->surfaces = dst;
	loadmodel->numsurfaces = count;

	for (faceNum = 0; faceNum < count; faceNum++, dst++)
	{
		if (!RBSP_Face (map, faceNum, &src))
			Mod_Refuse (map);
		dst->firstedge = src.firstedge;
		dst->numedges = src.numedges;
		dst->flags = src.side ? SURF_PLANEBACK : 0;
		dst->plane = loadmodel->planes + src.planenum;
		dst->texinfo = loadmodel->texinfo + src.texinfo;

		CalcSurfaceExtents (dst);

		// light styles and the lightmap samples
		for (styleNum = 0; styleNum < MAXLIGHTMAPS; styleNum++)
			dst->styles[styleNum] = src.styles[styleNum];
		dst->samples = Mod_FaceSamples (dst, src.lightofs, faceNum);

		// warped surfaces are cut into small polygons and have no lightmap extents
		if (dst->texinfo->flags & SURF_WARP)
		{
			dst->flags |= SURF_DRAWTURB;
			for (axis = 0; axis < 2; axis++)
			{
				dst->extents[axis] = 16384;
				dst->texturemins[axis] = -8192;
			}
			GL_SubdivideSurface (dst);
		}
	}
}

// the sky's clip scratch, for polygons of skyverts vertexes (below 0: the map has no sky face)
static void Mod_BuildSkyScratch (int skyverts)
{
	if (skyverts < 0)
		return;
	loadmodel->skyscratch = Mod_Alloc (sizeof(mskyclip_t));
	GL_SkyClipSet (loadmodel->skyscratch, skyverts, Mod_Alloc ((int)GL_SkyClipBytes (skyverts)));
}

/*
==============================================================================

Fine lightmaps (DECOUPLED_LM, gl_bspx.c): a face whose record fits takes its fine lightmap in place of its 16-unit one,
in the same frame (texturemins, extents, samples) with its own axes (lmvecs, R_LightmapVecs)

==============================================================================
*/

// why the map's fine lightmaps are not used, NULL when they are: the cvar, or a map overlay (made against 16-unit pages)
static const char *Mod_NoFineLightmaps (void)
{
	if (!r_finelightmaps->value)
		return "r_finelightmaps is 0";
	if (OVL_Present (loadmodel))
		return "the map has an overlay";
	return NULL;
}

// the map's lump with a record for each face: 1 and *lump; 0 when it has none; -1 and why when it cannot be used
static int Mod_FineLightmapLump (rbsp_t *map, const byte **lump, char *reason, int reasonsize)
{
	int		length, found = RBSP_BspxLump (map, DLM_NAME, lump, &length);

	if (found < 0)
		snprintf (reason, reasonsize, "%s", map->error);
	else if (found && !DLM_Check (length, RBSP_Count (map, LUMP_FACES), reason, reasonsize))
		found = -1;
	return found;
}

/*
=================
Mod_FineLightmapBytes

The memory of the fine lightmaps' axes, one pair of rows a face, when they are used and the map has a lump that can be;
else 0 (the samples are in the lighting, which is already reserved)
=================
*/
static long long Mod_FineLightmapBytes (rbsp_t *map, qboolean use)
{
	const byte	*lump;
	char		reason[RBSP_ERRORLEN];

	if (!use || Mod_FineLightmapLump (map, &lump, reason, (int)sizeof(reason)) <= 0)
		return 0;
	return HUNK_BYTES ((long long)RBSP_Count (map, LUMP_FACES) * sizeof(float [2][4]));
}

// whether a face's record fits the face: in the lighting, on a lightmap page, its block's byte counts within an int, and
// every vertex of the face on it (walked as CalcSurfaceExtents walks them)
static qboolean Mod_FineLightmapFits (const msurface_t *surf, const dlmface_t *rec, char *reason, int reasonsize)
{
	mvertex_t	*v;
	int			nummaps, i, e;

	for (nummaps = 0; nummaps < MAXLIGHTMAPS && surf->styles[nummaps] != 255; nummaps++)
		;
	if (!DLM_RecordFits (rec, nummaps, loadmodel->lightsize, reason, reasonsize))
		return false;
	if (!GL_LightmapFits (rec->width, rec->height) || !BSP_CountFits (rec->width, rec->height) || !BSP_CountFits (rec->width * rec->height, 16))
	{
		snprintf (reason, reasonsize, "%d by %d luxels, more than a lightmap page holds", rec->width, rec->height);
		return false;
	}
	for (i = 0; i < surf->numedges; i++)
	{
		e = loadmodel->surfedges[surf->firstedge + i];
		v = &loadmodel->vertexes[e >= 0 ? loadmodel->edges[e].v[0] : loadmodel->edges[-e].v[1]];
		if (!DLM_PointFits (rec, v->position))
		{
			snprintf (reason, reasonsize, "a vertex off its lightmap");
			return false;
		}
	}
	return true;
}

// a face's frame set to its fine lightmap's, its axes (16 x the record's rows, so a luxel is 16 units on them) in axes
static void Mod_FineLightmapSet (msurface_t *surf, const dlmface_t *rec, float (*axes)[4])
{
	int		j, k;

	for (j = 0; j < 2; j++)
	{
		for (k = 0; k < 4; k++)
			axes[j][k] = 16 * rec->rows[j][k];
		surf->texturemins[j] = 0;
	}
	surf->extents[0] = 16 * (rec->width - 1);
	surf->extents[1] = 16 * (rec->height - 1);
	surf->samples = loadmodel->lightdata + rec->offset;
	surf->lmvecs = axes;
}

// each face with a 16-unit lightmap and a record takes its fine lightmap where the record fits; counted into *m, with
// the first face kept at 16 units and why
static void Mod_FineLightmapFaces (const byte *lump, r_logmap_t *m)
{
	float		(*axes)[2][4] = Mod_Alloc (loadmodel->numsurfaces * (int)sizeof(*axes));
	msurface_t	*surf;
	dlmface_t	rec;
	char		reason[BSPX_REASONLEN];
	int			faceNum;

	for (faceNum = 0, surf = loadmodel->surfaces; faceNum < loadmodel->numsurfaces; faceNum++, surf++)
	{
		if ((surf->texinfo->flags & SURF_NOLIGHTMAP) || !surf->samples)
			continue;
		DLM_Face (lump, faceNum, &rec);
		if (rec.offset == DLM_NONE)
			continue;
		if (Mod_FineLightmapFits (surf, &rec, reason, (int)sizeof(reason)))
		{
			Mod_FineLightmapSet (surf, &rec, axes[faceNum]);
			m->finelm_faces++;
		}
		else
		{
			if (!m->finelm_kept16)
				snprintf (m->finelm_reason, sizeof(m->finelm_reason), "face %d: %s", faceNum, reason);
			m->finelm_kept16++;
		}
	}
}

/*
=================
Mod_FineLightmaps

The faces given their fine lightmaps (Mod_LoadFaces, after Mod_BuildFaces; Mod_FineLightmapBytes reserved their axes),
or, with off (why they are not used), only that said. What became of them goes to the developer log and the map's wide
event; a map without the lump says nothing.
=================
*/
static void Mod_FineLightmaps (rbsp_t *map, const char *off)
{
	r_logmap_t	*m = &r_logstats.map;		// gl_logstats.c
	const byte	*lump;
	char		reason[RBSP_ERRORLEN];
	int			found = Mod_FineLightmapLump (map, &lump, reason, (int)sizeof(reason));

	if (!found)
		return;
	m->finelm = 1;
	if (off || found < 0)
	{
		R_Printf (PRINT_DEVELOPER, "map fine lightmaps: %s: %s\n", off ? "not used" : "ignored", off ? off : reason);
		snprintf (m->finelm_reason, sizeof(m->finelm_reason), "%s", off ? off : reason);
		return;
	}
	Mod_FineLightmapFaces (lump, m);
	R_Printf (PRINT_DEVELOPER, "map fine lightmaps: %d faces, %d kept at 16 units%s%s%s\n", m->finelm_faces, m->finelm_kept16,
		m->finelm_kept16 ? " (" : "", m->finelm_reason, m->finelm_kept16 ? ")" : "");
}

/*
=================
Mod_LoadFaces

The surfaces (Mod_BuildFaces) and their fine lightmaps (nofine: why they are not used), then, in the faces' order, the
lightmaps and the polygons of those that are not warped, the map overlay's triangles as surfaces too, and the sky's clip
scratch for sky polygons of skyverts vertexes
=================
*/
static void Mod_LoadFaces (rbsp_t *map, int skyverts, const char *nofine)
{
	msurface_t	*surf;
	int			faceNum, widest = 0, tallest = 0;

	Mod_BuildFaces (map);
	Mod_FineLightmaps (map, nofine);
	GL_WarpFree ();

	// the lightmap pages are sized for the largest lightmap (a translucent face found unlit later is counted too)
	for (faceNum = 0, surf = loadmodel->surfaces; faceNum < loadmodel->numsurfaces; faceNum++, surf++)
	{
		if (surf->texinfo->flags & SURF_NOLIGHTMAP)
			continue;
		if ((surf->extents[0] >> 4) + 1 > widest)
			widest = (surf->extents[0] >> 4) + 1;
		if ((surf->extents[1] >> 4) + 1 > tallest)
			tallest = (surf->extents[1] >> 4) + 1;
	}

	currentmodel = loadmodel;
	GL_BeginBuildingLightmaps (loadmodel, widest, tallest);
	for (faceNum = 0, surf = loadmodel->surfaces; faceNum < loadmodel->numsurfaces; faceNum++, surf++)
	{
		if (!(surf->texinfo->flags & SURF_NOLIGHTMAP))
		{
			if (surf->texinfo->flags & (SURF_TRANS33|SURF_TRANS66))
				Mod_TranslucentLightmap (surf);
			if (!(surf->flags & SURF_UNLIT))
				GL_CreateSurfaceLightmap (surf);
		}

		if (!(surf->texinfo->flags & SURF_WARP))
		{
			GL_BuildPolygonFromSurface (surf);
			Mod_FitFenceTile (surf);
		}
	}

	OVL_BuildSurfaces (loadmodel, loadmodel->numsurfaces);
	GL_EndBuildingLightmaps ();
	Mod_BuildSkyScratch (skyverts);
}


/*
=================
Mod_SetParent

Every node and leaf of the tree under node gets its parent, node itself parent: in the order of a walk that takes a
node, then the tree of its child 0, then the tree of its child 1, so that a leaf that two nodes hold keeps the last.
=================
*/
void Mod_SetParent (mnode_t *node, mnode_t *parent)
{
	mwalk_t	*walk = loadmodel->walk;
	int		top = 0;

	for (;;)
	{
		node->parent = parent;
		if (node->contents == -1)
		{
			if (top > loadmodel->nodedepth)
				ri.Sys_Error (ERR_DROP, "Mod_SetParent: the walk is deeper than the node tree of %s", loadmodel->name);
			walk[top].node = node->children[1];
			walk[top++].parent = node;
			parent = node;
			node = node->children[0];
		}
		else if (!top)
			return;
		else
		{
			top--;
			node = walk[top].node;
			parent = walk[top].parent;
		}
	}
}

/*
A face belongs to one node: the world's walk links a face into the chain of its texture once for each node it meets, and a face
that two nodes claim would be linked twice in one frame, which closes the chain into a loop. Returns the number of a face that more
than one node holds, or -1.
*/
static int Mod_FaceClaimedTwice (const mnode_t *nodes, int count)
{
	byte		*claimed;
	int			i, f, twice = -1;

	claimed = calloc ((size_t)loadmodel->numsurfaces + 1, 1);
	if (!claimed)
		Mod_NoMemory ();
	for (i = 0 ; i < count && twice < 0 ; i++)
		for (f = nodes[i].firstsurface ; f < nodes[i].firstsurface + nodes[i].numsurfaces ; f++)
		{
			if (claimed[f])
			{
				twice = f;
				break;
			}
			claimed[f] = 1;
		}
	free (claimed);
	return twice;
}

/*
=================
Mod_BuildNodes

The nodes, their children checked (Mod_TreeDepth); the walks' stack for a tree of depth nodes; the parent of every node
and leaf of the world's tree (the nodes of other trees keep the hunk's zero: no parent)
=================
*/
static void Mod_BuildNodes (rbsp_t *map, int depth)
{
	int			i, j, count = RBSP_Count (map, LUMP_NODES);
	bspnode_t	in;
	mnode_t 	*out;

	out = Mod_Alloc ( count*sizeof(*out));

	loadmodel->nodes = out;
	loadmodel->numnodes = count;

	for ( i=0 ; i<count ; i++, out++)
	{
		if (!RBSP_Node (map, i, &in))
			Mod_Refuse (map);
		for (j=0 ; j<3 ; j++)
		{
			out->minmaxs[j] = in.mins[j];
			out->minmaxs[3+j] = in.maxs[j];
		}
		out->plane = loadmodel->planes + in.planenum;
		out->firstsurface = in.firstface;
		out->numsurfaces = in.numfaces;
		out->contents = -1;	// differentiate from leafs

		for (j=0 ; j<2 ; j++)
		{
			if (in.children[j] >= 0)
				out->children[j] = loadmodel->nodes + in.children[j];
			else
				out->children[j] = (mnode_t *)(loadmodel->leafs + (-1 - in.children[j]));
		}
	}

	i = Mod_FaceClaimedTwice (loadmodel->nodes, count);
	if (i >= 0)
		ri.Sys_Error (ERR_DROP, "MOD_LoadBmodel: face %i of %s belongs to more than one node", i, loadmodel->name);

	loadmodel->nodedepth = depth;
	loadmodel->walk = Mod_Alloc ((depth + 1) * sizeof (mwalk_t));
	Mod_SetParent (loadmodel->nodes, NULL);	// sets nodes and leafs
}

/*
=================
Mod_BuildLeafs
=================
*/
static void Mod_BuildLeafs (rbsp_t *map)
{
	bspleaf_t	src;
	mleaf_t		*dst;
	int			leafNum, axis, count = RBSP_Count (map, LUMP_LEAFS);

	dst = Mod_Alloc (count*sizeof(*dst));

	loadmodel->leafs = dst;
	loadmodel->numleafs = count;

	for (leafNum = 0; leafNum < count; leafNum++, dst++)
	{
		if (!RBSP_Leaf (map, leafNum, &src))
			Mod_Refuse (map);
		for (axis = 0; axis < 3; axis++)
		{
			dst->minmaxs[axis] = src.mins[axis];
			dst->minmaxs[3+axis] = src.maxs[axis];
		}
		dst->contents = src.contents;
		dst->cluster = src.cluster;
		dst->area = src.area;
		dst->firstmarksurface = loadmodel->marksurfaces + src.firstleafface;
		dst->nummarksurfaces = src.numleaffaces;
	}
}

/*
=================
Mod_BuildMarksurfaces
=================
*/
static void Mod_BuildMarksurfaces (rbsp_t *map)
{
	int			i, j, count = RBSP_Count (map, LUMP_LEAFFACES);
	msurface_t	**out;

	out = Mod_Alloc ( count*sizeof(*out));

	loadmodel->marksurfaces = out;
	loadmodel->nummarksurfaces = count;

	for ( i=0 ; i<count ; i++)
	{
		if (!RBSP_LeafFace (map, i, &j))
			Mod_Refuse (map);
		out[i] = loadmodel->surfaces + j;
	}
}

/*
=================
Mod_BuildSurfedges
=================
*/
static void Mod_BuildSurfedges (rbsp_t *map)
{
	int		i, *out, count = RBSP_Count (map, LUMP_SURFEDGES);

	out = Mod_Alloc ( count*sizeof(*out));

	loadmodel->surfedges = out;
	loadmodel->numsurfedges = count;

	for ( i=0 ; i<count ; i++)
		if (!RBSP_Surfedge (map, i, &out[i]))
			Mod_Refuse (map);
}


/*
=================
Mod_BuildPlanes
=================
*/
static void Mod_BuildPlanes (const rbsp_t *map)
{
	int			i, j;
	cplane_t	*out;
	dplane_t 	in;
	int			count = RBSP_Count (map, LUMP_PLANES);
	int			bits;

	out = Mod_Alloc ( count*2*sizeof(*out));

	loadmodel->planes = out;
	loadmodel->numplanes = count;

	for ( i=0 ; i<count ; i++, out++)
	{
		RBSP_Plane (map, i, &in);
		bits = 0;
		for (j=0 ; j<3 ; j++)
		{
			out->normal[j] = in.normal[j];
			if (out->normal[j] < 0)
				bits |= 1<<j;
		}

		out->dist = in.dist;
		out->type = in.type;
		out->signbits = bits;
	}
}

/*
=================
Mod_TreeDepth

The depth of the map's node tree, which RBSP_TreeDepth checks on a scratch of a parent for each node
=================
*/
static int Mod_TreeDepth (rbsp_t *map)
{
	int		*parent, depth;

	parent = malloc (RBSP_Count (map, LUMP_NODES) * sizeof(*parent));
	if (!parent)
		Mod_NoMemory ();
	depth = RBSP_TreeDepth (map, parent);
	free (parent);
	if (depth < 0)
		Mod_Refuse (map);
	return depth;
}

/*
=================
Mod_FaceBytes

The hunk bytes of the faces' polygons: GL_BuildPolygonFromSurface's for a face that is not warped, the pieces
GL_SubdivideSurface cuts a warped face into, and the sky's clip scratch for the most vertexes of a sky polygon (into
*skyverts; -1 without a sky face), a warped one's pieces included. A face the faces' checks refuse counts for nothing;
the count stops once the map's memory passes INT_MAX bytes (the map is refused).
=================
*/
static long long Mod_FaceBytes (const rbsp_t *map, int *skyverts)
{
	long long	bytes = 0;
	vec3_t		*points;
	int			faceNum, numedges, flags, largest;

	*skyverts = -1;
	GL_WarpFree ();			// what a refused load left
	for (faceNum = 0; faceNum < RBSP_Count (map, LUMP_FACES) && bytes <= INT_MAX; faceNum++)
	{
		numedges = RBSP_FaceShape (map, faceNum, &flags);
		if (numedges < 0)
			continue;
		if (flags & SURF_WARP)
		{
			points = GL_WarpPoints (numedges);
			bytes += GL_WarpBytes (RBSP_FacePoints (map, faceNum, points, numedges), &largest);
		}
		else
		{
			bytes += HUNK_BYTES ((long long)sizeof(glpoly_t) + (numedges - 4LL) * VERTEXSIZE * (long long)sizeof(float));
			largest = numedges;
		}
		if ((flags & SURF_SKY) && largest > *skyverts)
			*skyverts = largest;
	}
	if (*skyverts >= 0)
		bytes += HUNK_BYTES (sizeof(mskyclip_t)) + HUNK_BYTES (GL_SkyClipBytes (*skyverts));
	return bytes;
}

/*
=================
Mod_MapBytes

The map's memory, from its counts: what the Mod_Build functions and the faces' polygons take from the hunk, each
allocation in whole cache lines, summed in 64 bits
=================
*/
static long long Mod_MapBytes (const rbsp_t *map, int depth, int *skyverts)
{
	int			numtexinfo = RBSP_Count (map, LUMP_TEXINFO);
	long long	rowbytes = ((map->numclusters + 31LL) >> 5) * 4, bytes;

	bytes = HUNK_BYTES ((long long)RBSP_Count (map, LUMP_VERTEXES) * sizeof(mvertex_t))
		+ HUNK_BYTES ((RBSP_Count (map, LUMP_EDGES) + 1LL) * sizeof(medge_t))
		+ HUNK_BYTES ((long long)RBSP_Count (map, LUMP_SURFEDGES) * sizeof(int))
		+ HUNK_BYTES (2LL * map->info.lumps[LUMP_LIGHTING].filelen)
		+ HUNK_BYTES (2LL * RBSP_Count (map, LUMP_PLANES) * sizeof(cplane_t))
		+ HUNK_BYTES ((long long)numtexinfo * sizeof(mtexinfo_t)) + numtexinfo * HUNK_BYTES (sizeof(rm_wmat_t))
		+ HUNK_BYTES ((long long)RBSP_Count (map, LUMP_FACES) * sizeof(msurface_t))
		+ HUNK_BYTES ((long long)RBSP_Count (map, LUMP_LEAFFACES) * sizeof(msurface_t *))
		+ (map->vis ? HUNK_BYTES (map->info.lumps[LUMP_VISIBILITY].filelen) + 3 * HUNK_BYTES (rowbytes) : 0)
		+ HUNK_BYTES ((long long)RBSP_Count (map, LUMP_LEAFS) * sizeof(mleaf_t))
		+ HUNK_BYTES ((long long)RBSP_Count (map, LUMP_NODES) * sizeof(mnode_t))
		+ HUNK_BYTES ((depth + 1LL) * sizeof(mwalk_t))				// the walks' stack
		+ HUNK_BYTES ((long long)RBSP_Count (map, LUMP_MODELS) * sizeof(mmodel_t));
	return bytes + Mod_FaceBytes (map, skyverts);
}

/*
=================
Mod_LogBspx

The BSPX directory some compilers write after the lumps, listed: the developer log says what is there. The lumps the
renderer reads are read by their own functions; a damaged directory refuses nothing.
=================
*/
#define	MOD_BSPX_LOGGED	16		// the entries the log names

static void Mod_LogBspx (const rbsp_t *map)
{
	bspxlump_t	lumps[MOD_BSPX_LOGGED];
	char		names[MOD_BSPX_LOGGED * (BSPX_NAMELEN + 16)], *c;
	int			i, count;
	size_t		used = 0;

	if (!RLOG_ON (LA_MAP, LL_DEBUG))
		return;
	count = RBSP_Bspx (map, lumps, MOD_BSPX_LOGGED);
	if (count == BSP_ERR_BSPX)
		RLOG (LA_MAP, LL_DEBUG, "map.bspx", "map=%s damaged=1", KPLOG_RQ (map->name));
	if (count <= 0)
		return;
	names[0] = 0;
	for (i = 0; i < count && i < MOD_BSPX_LOGGED; i++)
	{
		for (c = lumps[i].name; *c; c++)
			if ((unsigned char)*c <= ' ' || (unsigned char)*c > '~')
				*c = '?';
		Com_sprintf (names + used, (int)(sizeof(names) - used), "%s%s:%d", i ? "," : "", lumps[i].name, lumps[i].filelen);
		used += strlen (names + used);
	}
	RLOG (LA_MAP, LL_DEBUG, "map.bspx", "map=%s lumps=%d names=%s", KPLOG_RQ (map->name), count, KPLOG_RQ (names));
}

/*
==============================================================================

The light grid (LIGHTGRID_OCTREE, gl_bspx.c): found and checked before the map's memory is reserved, laid out in it
after the lighting

==============================================================================
*/

typedef struct
{
	const byte		*lump;				// the lump's bytes in the file, and their length
	int				length;
	lgridfacts_t	facts;				// what LGrid_Check counted
	long long		bytes;				// the block LGrid_Build lays the grid out in (LGrid_Bytes)
	qboolean		present;			// the map has the lump, or a damaged BSPX directory that may hold it
	qboolean		usable;				// it passed LGrid_Check
	char			reason[RBSP_ERRORLEN];	// why it is not used
} modlightgrid_t;

/*
=================
Mod_LightGridBytes

The map's light grid found and checked: the memory it will take, 0 when the map has no lump that can be used
=================
*/
static long long Mod_LightGridBytes (rbsp_t *map, modlightgrid_t *grid)
{
	int		found;

	memset (grid, 0, sizeof(*grid));
	found = RBSP_BspxLump (map, LGRID_NAME, &grid->lump, &grid->length);
	grid->present = found != 0;
	if (found < 0)
		snprintf (grid->reason, sizeof(grid->reason), "%s", map->error);
	else if (found)
		grid->usable = LGrid_Check (grid->lump, grid->length, &grid->facts, grid->reason, (int)sizeof(grid->reason));
	if (!grid->usable)
		return 0;
	grid->bytes = LGrid_Bytes (&grid->facts, grid->length);
	return HUNK_BYTES (sizeof(lightgrid_t)) + HUNK_BYTES (grid->bytes);
}

// what became of the map's light grid, in the developer log and the map's wide event
static void Mod_LightGridLog (const modlightgrid_t *grid)
{
	r_logmap_t	*m = &r_logstats.map;		// gl_logstats.c

	if (loadmodel->lightgrid)
	{
		R_Printf (PRINT_DEVELOPER, "map light grid: %d points\n", grid->facts.numpoints);
		m->lightgrid = 1;
		m->lightgrid_points = grid->facts.numpoints;
		return;
	}
	R_Printf (PRINT_DEVELOPER, "map light grid: ignored: %s\n", grid->reason);
	m->lightgrid = -1;
	snprintf (m->lightgrid_reason, sizeof(m->lightgrid_reason), "%s", grid->reason);
}

/*
=================
Mod_BuildLightGrid

The map's light grid laid out in the map's memory (Mod_LightGridBytes reserved it); none when the map has no usable
lump or the octree is not a tree
=================
*/
static void Mod_BuildLightGrid (modlightgrid_t *grid)
{
	lightgrid_t	*lightgrid;

	loadmodel->lightgrid = NULL;
	if (!grid->present)
		return;
	if (grid->usable)
	{
		lightgrid = Mod_Alloc (sizeof(*lightgrid));
		if (LGrid_Build (grid->lump, grid->length, &grid->facts, Mod_Alloc ((int)grid->bytes), lightgrid))
			loadmodel->lightgrid = lightgrid;
		else
			snprintf (grid->reason, sizeof(grid->reason), "the octree is not a tree");
	}
	Mod_LightGridLog (grid);
}

/*
=================
Mod_BuildInline

Each submodel becomes an inline model sharing the world's data (the first is the world itself)
=================
*/
static void Mod_BuildInline (model_t *mod)
{
	mmodel_t	*submodel;
	int			subNum;

	for (subNum = 0; subNum < mod->numsubmodels; subNum++)
	{
		model_t	*inlineModel;

		submodel = &mod->submodels[subNum];
		inlineModel = Mod_Inline (subNum);

		*inlineModel = *loadmodel;

		inlineModel->firstmodelsurface = submodel->firstface;
		inlineModel->nummodelsurfaces = submodel->numfaces;
		inlineModel->firstnode = submodel->headnode;
		if (inlineModel->firstnode >= loadmodel->numnodes || (inlineModel->firstnode < 0 && -1 - inlineModel->firstnode >= loadmodel->numleafs))
			ri.Sys_Error (ERR_DROP, "Inline model %i has bad firstnode", subNum);
		if (submodel->firstface < 0 || submodel->numfaces < 0 || submodel->firstface > loadmodel->numsurfaces - submodel->numfaces)
			ri.Sys_Error (ERR_DROP, "Inline model %i has bad faces", subNum);

		VectorCopy (submodel->maxs, inlineModel->maxs);
		VectorCopy (submodel->mins, inlineModel->mins);
		inlineModel->radius = submodel->radius;

		if (subNum == 0)
			*loadmodel = *inlineModel;

		inlineModel->numleafs = submodel->visleafs;
	}
}

/*
=================
Mod_LoadBrushModel

A map, IBSP or QBSP: its file checked whole (RBSP_Open, gl_bsp.c), its memory reserved from its counts, then each lump
built after the ones it refers to
=================
*/
static void Mod_LoadBrushModel (model_t *mod, void *buffer)
{
	rbsp_t			map;
	modlightgrid_t	grid;
	const char		*nofine;
	long long		bytes;
	int				depth, skyverts;

	loadmodel->type = mod_brush;
	if (loadmodel != Mod_Slot (0))
		ri.Sys_Error (ERR_DROP, "Loaded a brush model after the world");
	if (!RBSP_Open (&map, buffer, modfilelen, mod->name))
		Mod_Refuse (&map);
	Mod_LogBspx (&map);

	// the map overlay (maps/NAME.overlay.glb), checked against this file
	OVL_Begin (mod, (const byte *)buffer, modfilelen, &map.info);
	nofine = Mod_NoFineLightmaps ();		// once, before the reservation that depends on it

	depth = Mod_TreeDepth (&map);
	Mod_WorldSize (&map);
	bytes = Mod_MapBytes (&map, depth, &skyverts) + Mod_LightGridBytes (&map, &grid) + Mod_FineLightmapBytes (&map, !nofine);
	loadmodel->extradata = bytes <= INT_MAX ? Hunk_TryBegin ((int)bytes) : NULL;
	if (!loadmodel->extradata || !Mod_InlineRoom (RBSP_Count (&map, LUMP_MODELS)))
		Mod_NoMemory ();

	Mod_BuildVertexes (&map);
	Mod_BuildEdges (&map);
	Mod_BuildSurfedges (&map);
	Mod_BuildLighting (&map);
	Mod_BuildLightGrid (&grid);
	Mod_BuildPlanes (&map);
	Mod_BuildTexinfo (&map);
	Mod_TexinfoImages (&map);
	Mod_LoadFaces (&map, skyverts, nofine);
	Mod_BuildMarksurfaces (&map);
	Mod_BuildVisibility (&map);
	Mod_BuildLeafs (&map);
	Mod_BuildNodes (&map, depth);
	Mod_BuildSubmodels (&map);
	mod->numframes = 2;		// regular and alternate animation
	Mod_BuildInline (mod);

	OVL_Finish (mod);			// the overlay surfaces' leaves
	LP_LoadMapFile (mod);		// the map's light paint
}

/*
==============================================================================

ALIAS MODELS

==============================================================================
*/

/*
=================
Mod_LoadAliasModel

MD2 (version 8) and Kingpin MDX (version 4, dmdx_t header) files: parsed into the model's rmodel_t (gl_rmload.c) and
the skins registered. The model's hunk holds only the rmodel_t: the file is parsed once into a malloc'd arena to
size it (Hunk_End keeps the whole reservation), then again into the hunk.
=================
*/
/*
=================
Mod_PropsImages

The images a model's resolved properties name, in the order the loader has always registered them:
1. a replacement's embedded base-colour images, for the materials that use them as their skin (skin = embedded / PATH) or
   when the original names no skin at all;
2. the metallicRoughness images of the materials with specular = 1 (data textures, whatever the skin is);
3. the model's own skins (the file's skin names; MD2: it_skin, MDX: it_sprite = the derived `skins` upload rule);
4. skin = PATH: the file, else the embedded image. A material left with no image goes back to skin = engine; when none of the
   materials that asked for an own skin has one, the console says so once.
=================
*/
static void Mod_PropsReport (const char *msg)
{
	R_Printf (PRINT_ALL, "%s\n", msg);
}

/*
=================
Mod_PropsTextures

Layer 4 of the property model: the X.props of the image a material shows (its own image, skin = embedded / PATH,
else the model's first skin) applies its material keys to that material, under whatever the model's own X.props set. Called when
the model's images are known (Mod_PropsImages) and again when R_AddModelSkin gives a player or actor model its first skin.
=================
*/
static void Mod_PropsTextures (model_t *mod)
{
	rmodel_t	*rm = mod->type == mod_alias ? mod->rm : NULL;
	int			m;

	if (!rm)
		return;
	for (m = 0; m < rm->num_mats; m++)
	{
		rm_matprops_t	*mp = &rm->mats[m];
		image_t			*img = (mp->skin != RMP_SKIN_ENGINE && mp->image) ? mp->image : mod->skins[0];

		if (!img || !img->props)
			continue;
		if (img == mod->skins[0] && (mp->skin == RMP_SKIN_ENGINE || !mp->image) && rm->gltf && RM_PropsHasPbr ((const rm_propset_t *)img->props))
		{
			// a pbr material cannot show the 1999 skin, so that skin's .props cannot make it one (one error policy: the file is not applied)
			R_Printf (PRINT_ALL, "%s.props line %i: shading = pbr in the .props of a 1999 skin (skin = engine): write shading = pbr in %s.props with skin = embedded or skin = PATH; the file is not applied to %s\n",
				img->name, RM_PropsHasPbr ((const rm_propset_t *)img->props), mod->name, mod->name);
			continue;
		}
		if (!RM_PropsApplyTexture (rm, m, (const rm_propset_t *)img->props))
			continue;
		R_Printf (PRINT_DEVELOPER, "Mod_ForName: %s: material %s takes the properties of %s\n", mod->name, mp->name, img->name);
		// the images a texture's keys name (environment, metallicRoughness, reflection map)
		if (mp->env == RMP_ENV_PATH && !mp->env_image)
		{
			mp->env_image = GL_FindImage (mp->env_path, it_skin);
			if (!mp->env_image || mp->env_image == r_notexture)
			{
				mp->env_image = NULL;
				mp->env = RMP_ENV_ENGINE;
			}
		}
		if (mp->reflection == RMP_REFL_MAP && mp->refl_path[0] && !mp->refl_image)
		{
			mp->refl_image = GL_FindImage (mp->refl_path, it_skin);
			if (mp->refl_image == r_notexture)
				mp->refl_image = NULL;
		}
		if (mp->mr == RMP_MR_PATH && mp->spec && !mp->mr_image)
		{
			byte	*buf = NULL;
			int		len = ri.FS_LoadFile (mp->mr_path, (void **)&buf);
			char	imgname[MAX_QPATH];
			static int	trcount;

			if (len > 0 && buf)
			{
				Com_sprintf (imgname, sizeof(imgname), "*texmr%d", trcount++);
				mp->mr_image = GL_LoadEmbeddedData (imgname, buf, len);
			}
			if (buf)
				ri.FS_FreeFile (buf);
			if (!mp->mr_image)
				mp->mr = RMP_MR_NONE;
		}
	}
	RM_PropsUpdate (rm);
}

// the glTF colour values are linear, the 1999 engine's colours are display values (sRGB-like): the piecewise sRGB encoding
// (IEC 61966-2-1); values above 1 (emissive strength) continue the same curve
float Mod_LinearToSrgb (float x)
{
	if (x <= 0)
		return 0;
	if (x <= 0.0031308f)
		return 12.92f * x;
	return 1.055f * (float)pow (x, 1.0 / 2.4) - 0.055f;
}

// the bytes of a material slot's image: in the .glb, in the model's arena, or a file beside the model (*tofree: FS_FreeFile it after)
static const byte *Mod_SlotBytes (const rm_material_t *mat, int slot, int ofs, int len, const byte *glb, int *n, void **tofree)
{
	*tofree = NULL;
	*n = len;
	if (ofs >= 0 && glb)
		return glb + ofs;
	if (mat->src_ptr[slot])
		return mat->src_ptr[slot];
	if (mat->src_path[slot][0])
	{
		int		l = ri.FS_LoadFile ((char *)mat->src_path[slot], tofree);

		if (l > 0 && *tofree)
		{
			*n = l;
			return (const byte *)*tofree;
		}
		if (*tofree)
			ri.FS_FreeFile (*tofree);
		*tofree = NULL;
		R_Printf (PRINT_ALL, "Mod_ForName: %s can no longer be read\n", mat->src_path[slot]);
	}
	return NULL;
}

static void Mod_EmbedOptions (gl_embed_t *opt, const rm_material_t *mat, int slot, int scale)
{
	memset (opt, 0, sizeof(*opt));
	opt->scale = scale;
	opt->mul[0] = opt->mul[1] = opt->mul[2] = opt->mul[3] = 1;
	opt->wrap_s = mat->samp[slot][0];
	opt->wrap_t = mat->samp[slot][1];
	opt->min_filter = mat->samp[slot][2];
	opt->mag_filter = mat->samp[slot][3];
}

/*
=================
Mod_PbrImages

The uploads of the materials with shading = pbr (GL_LoadPbr): the base colour (the glTF baseColorTexture, or skin = PATH; the
factor is not baked in: it is a uniform), skin N = PATH, the metallic-roughness texture (or mr texture = PATH), the normal and occlusion
textures (the occlusion texture shares the metallic-roughness upload when it is the same image, sampler, set and transform), the emissive
texture, and the environment image (env = engine: textures/reflmap.tga; PATH). A slot without an image gets the neutral image of its kind
(white, or the flat normal), so the program always samples something. The content of the normal and metallic-roughness images is checked
here, where they are decoded (RM_PbrImageCheck): the errors are counted in mod_pbr_errors. Idempotent per material (pbr_done).
=================
*/
static int	mod_pbr_errors;

static image_t *Mod_PbrNeutral (int kind)
{
	static const char	*names[5] = { "", "*pbr_white", "*pbr_flat", "*pbr_one", "*pbr_grey" };
	image_t				*img = GL_FindPbr (names[kind], kind);
	byte				px[4] = { 255, 255, 255, 255 };

	if (img)
		return img;
	if (kind == PBR_IMG_NORMAL)
		px[0] = px[1] = 128;
	return GL_LoadPbr ((char *)names[kind], px, 1, 1, kind, NULL);
}

// an embedded (or arena, or beside-the-model) image of a material slot
static image_t *Mod_PbrSlot (const char *label, rm_material_t *mat, int slot, int ofs, int len, const byte *glb, int kind)
{
	void		*tofree;
	int			n, w, h;
	const byte	*bytes = Mod_SlotBytes (mat, slot, ofs, len, glb, &n, &tofree);
	const char	*reason = NULL;
	byte		*px;
	char		name[MAX_QPATH];
	gl_embed_t	opt;
	image_t		*img;

	if (!bytes)
		return NULL;

	// an image already uploaded from the same encoded bytes, kind and sampler (the two hands of a view weapon carry the same
	// 4096 x 4096 skin) is shared: no second decode and mip chain. The name is the content: FNV-1a 64 of the bytes and the options.
	Mod_EmbedOptions (&opt, mat, slot, 0);
	{
		unsigned long long	hsh = 14695981039346656037ull;
		int					i;

		for (i = 0; i < n; i++)
			hsh = (hsh ^ bytes[i]) * 1099511628211ull;
		Com_sprintf (name, sizeof(name), "*pbrc_%08x%08x_%d_%d_%d_%d_%d_%d", (unsigned)(hsh >> 32), (unsigned)hsh, n, kind,
			opt.wrap_s, opt.wrap_t, opt.min_filter, opt.mag_filter);
	}
	img = GL_FindPbr (name, kind);
	if (img)
	{
		if (tofree)
			ri.FS_FreeFile (tofree);
		R_Printf (PRINT_DEVELOPER, "GL_LoadPbr: %s: material '%s' shares an upload of the same image (%dx%d)\n", label,
			mat->name[0] ? mat->name : "(unnamed)", img->upload_width, img->upload_height);
		return img;
	}

	px = IMG_DecodePNGJPEG (bytes, n, &w, &h, &reason);
	if (tofree)
		ri.FS_FreeFile (tofree);
	if (!px)
	{
		RM_Diag (RMD_ERROR, label, 0, "material '%s': an image does not decode: %s", mat->name[0] ? mat->name : "(unnamed)", reason ? reason : "unknown error");
		mod_pbr_errors++;
		return NULL;
	}
	if (RM_PbrImageCheck (label, mat->name[0] ? mat->name : "(unnamed)", slot, px, w, h))
	{
		mod_pbr_errors++;
		free (px);
		return NULL;
	}
	img = GL_LoadPbr (name, px, w, h, kind, &opt);
	free (px);
	return img;
}

// a file named by a .props key (skin = PATH, skin N = PATH, mr texture = PATH, env = PATH / engine)
static image_t *Mod_PbrFile (const char *modname, const char *what, const char *path, int kind)
{
	image_t		*img = GL_FindPbr (path, kind);
	const char	*reason = "";
	int			w, h;
	byte		*px;

	if (img)
		return img;
	px = GL_DecodePath (path, &w, &h, &reason);
	if (!px)
	{
		RM_Diag (RMD_ERROR, modname, 0, "%s %s: %s", what, path, reason);
		mod_pbr_errors++;
		return NULL;
	}
	if (kind == PBR_IMG_DATA && RM_MrSingleChannel (px, w, h))
		RM_Diag (RMD_WARN, modname, 0, "mr texture %s has G = B in every texel: a single-channel map? (roughness is read from G and metallic from B)", path);
	img = GL_LoadPbr ((char *)path, px, w, h, kind, NULL);
	free (px);
	if (img && kind == PBR_IMG_COLOUR)
		img->props = RM_ImagePropsLoad ((char *)path);		// layer 4: the image's own .props (Mod_PropsTextures)
	return img;
}

static void Mod_PbrImages (model_t *mod, rmodel_t *rm, const byte *glb)
{
	char	label[MAX_QPATH + 8];
	int		m, k;

	if (!rm->gltf || !rm->mats)
		return;
	if (!RM_GltfName (mod->name, label, sizeof(label)))
		Com_sprintf (label, sizeof(label), "%s", mod->name);
	for (m = 0; m < rm->num_mats; m++)
	{
		rm_matprops_t	*mp = &rm->mats[m];
		rm_material_t	*mat = (m > 0 && m <= rm->num_materials) ? &rm->materials[m - 1] : NULL;

		if (mp->shading != RMP_SHADING_PBR || mp->pbr_done)
			continue;
		mp->pbr_done = 1;
		// base colour
		mp->pbr_base = NULL;
		if (mp->skin == RMP_SKIN_PATH)
			mp->pbr_base = Mod_PbrFile (mod->name, "skin", mp->skin_path, PBR_IMG_COLOUR);
		else if (mat)
		{
			if (!mat->pbr_base)
				mat->pbr_base = Mod_PbrSlot (label, mat, RM_TEX_BASE, mat->image_ofs, mat->image_len, glb, PBR_IMG_COLOUR);
			mp->pbr_base = mat->pbr_base;
		}
		if (!mp->pbr_base)
			mp->pbr_base = Mod_PbrNeutral (PBR_IMG_COLOUR);
		mp->image = mp->pbr_base;
		for (k = 0; k < mp->num_skinvars; k++)
			mp->skinvars[k].image = Mod_PbrFile (mod->name, "skin N", mp->skinvars[k].path, PBR_IMG_COLOUR);
		// metallic-roughness: mr texture = PATH, the embedded texture (mr = embedded), none
		mp->pbr_mr = NULL;
		if (mp->mr == RMP_MR_PATH)
			mp->pbr_mr = Mod_PbrFile (mod->name, "mr texture", mp->mr_path, PBR_IMG_DATA);
		else if (mp->mr == RMP_MR_EMBEDDED && mat)
		{
			if (!mat->pbr_mr)
				mat->pbr_mr = Mod_PbrSlot (label, mat, RM_TEX_MR, mat->mr_ofs, mat->mr_len, glb, PBR_IMG_DATA);
			mp->pbr_mr = mat->pbr_mr;
		}
		if (!mp->pbr_mr)
			mp->pbr_mr = Mod_PbrNeutral (PBR_IMG_DATA);
		mp->mr_image = mp->pbr_mr;
		if (mat)
		{
			if (mat->has_nrm && !mat->pbr_nrm)
				mat->pbr_nrm = Mod_PbrSlot (label, mat, RM_TEX_NORMAL, mat->nrm_ofs, mat->nrm_len, glb, PBR_IMG_NORMAL);
			if (mat->has_occ && !mat->pbr_occ)
				mat->pbr_occ = mat->occ_same && mat->pbr_mr ? mat->pbr_mr : Mod_PbrSlot (label, mat, RM_TEX_OCCL, mat->occ_ofs, mat->occ_len, glb, PBR_IMG_DATA);
			if (mat->emis_tex && !mat->pbr_emis)
				mat->pbr_emis = Mod_PbrSlot (label, mat, RM_TEX_EMIS, mat->emis_ofs, mat->emis_len, glb, PBR_IMG_COLOUR);
		}
		// the environment of the ambient specular term
		mp->pbr_env = NULL;
		if (mp->env == RMP_ENV_PATH)
			mp->pbr_env = Mod_PbrFile (mod->name, "env", mp->env_path, PBR_IMG_ENV);
		else if (mp->env == RMP_ENV_ENGINE)
			mp->pbr_env = Mod_PbrFile (mod->name, "env = engine:", "textures/reflmap.tga", PBR_IMG_ENV);
		if (mp->pbr_env && mp->pbr_env->lin_mean <= 0)
		{
			RM_Diag (RMD_ERROR, mod->name, 0, "env %s is black (its mean linear luminance is 0): it cannot shape the ambient specular term", mp->pbr_env->name);
			mod_pbr_errors++;
		}
	}
}

/*
=================
Mod_PbrErrors

After Mod_PropsImages, the rules of normal maps and pbr materials of a glTF model (RM_PbrCheck) and the image errors Mod_PbrImages
counted; each problem was printed in one line. Returns the number of errors: the caller rejects the replacement.
=================
*/
cvar_t	*r_pbr;

// pbr materials are drawn as retail ones (as the files without the key) with r_pbr 0 or when the pbr program does not fit the driver
int Mod_PbrDisabled (void)
{
	return !(r_pbr && r_pbr->value) || !glcaps.pbr_ok;
}

int Mod_PbrErrors (rmodel_t *rm, const char *name)
{
	int		bad;

	if (!rm->gltf)
		return 0;
	bad = mod_pbr_errors + RM_PbrCheck (rm, name);
	mod_pbr_errors = 0;
	return bad;
}

// the image an MD3 replacement's shader names, a game file read with the engine's image rules (GL_FindImage: TGA, replacement by
// name, the texture's .props). A TGA the 1999 reader does not take (LoadTGA would drop the client: only true colour, 24 or 32 bit) counts as
// missing. NULL, with one console line, when it is missing.
static image_t *Mod_Md3Image (model_t *mod, const char *path, imagetype_t stype)
{
	int		n = (int)strlen (path);
	image_t	*img;

	if (n > 4 && !Q_stricmp ((char *)path + n - 4, ".tga"))
	{
		byte	*b = NULL;
		int		len = ri.FS_LoadFile ((char *)path, (void **)&b);

		if (len > 0 && b)
		{
			int		ok = len >= 18 && (b[2] == 2 || b[2] == 10) && (b[16] == 24 || b[16] == 32);
			int		topdown = len >= 18 && (b[17] & 0x20);

			ri.FS_FreeFile (b);
			if (ok && topdown)		// (LoadTGA reads every TGA bottom-up, as in 1999; installed community images rely on it, so that is not changed)
				R_Printf (PRINT_ALL, "Mod_ForName: %s: shader image %s is stored top-down (TGA image descriptor bit 5): the engine reads it bottom-up, so it is drawn upside down (save it bottom-up)\n", mod->name, path);
			if (!ok)
			{
				R_Printf (PRINT_ALL, "Mod_ForName: %s: shader image %s is a TGA the engine does not read (true colour, 24 or 32 bit, only): the engine's skin is drawn\n", mod->name, path);
				return NULL;
			}
		}
	}
	img = GL_FindImage ((char *)path, stype);
	if (!img || img == r_notexture)
	{
		R_Printf (PRINT_ALL, "Mod_ForName: %s: shader %s: no such image (the engine's skin is drawn)\n", mod->name, path);
		return NULL;
	}
	return img;
}

void Mod_PropsImages (model_t *mod, rmodel_t *rm, const byte *glb)
{
	imagetype_t	stype = rm->props.skin_scale == RMP_TEXSCALE_INTENSITY ? it_skin : it_sprite;
	gl_embed_t	opt;
	char		imgname[MAX_QPATH], skinname[MAX_SKINNAME + 1];
	static int	imgcount, mrcount;
	int			i, m, asked = 0, found = 0, md3_said = 0;

	mod_pbr_errors = 0;
	if (rm->gltf && rm->num_materials > 0 && glb)
	{
		for (m = 0; m < rm->num_meshes; m++)
		{
			rm_matprops_t	*mp = &rm->mats[rm->meshes[m].mat];
			rm_material_t	*mat;

			if (!rm->meshes[m].material)
				continue;
			if (rm->num_skinnames != 0 && mp->skin == RMP_SKIN_ENGINE)
			{
				// the engine's skin wins; an existing shader image that is not drawn is said once
				const char	*sp = rm->materials[rm->meshes[m].material - 1].src_path[RM_TEX_BASE];

				if (rm->md3 && !md3_said && sp[0] && ri.FS_LoadFile ((char *)sp, NULL) > 0)
				{
					R_Printf (PRINT_ALL, "Mod_ForName: %s: its MD3 shader image %s is not drawn: the original names a skin, which is (write `skin = embedded` in %s.props to draw the MD3's own)\n",
						mod->name, sp, mod->name);
					md3_said = 1;
				}
				continue;
			}
			if (mp->shading == RMP_SHADING_PBR)
				continue;			// handled by Mod_PbrImages
			mat = &rm->materials[rm->meshes[m].material - 1];
			if (mat->image)
				continue;
			if (rm->md3)
			{
				mat->image = Mod_Md3Image (mod, mat->src_path[RM_TEX_BASE], stype);
				continue;
			}
			// the material's own base colour: baseColorTexture x baseColorFactor, or the factor alone (glTF 2.0 3.9.2); the
			// factor is linear and the engine works in display space, so it is encoded with the sRGB transfer function first (alpha stays linear)
			Mod_EmbedOptions (&opt, mat, RM_TEX_BASE, 0);
			for (i = 0; i < 3; i++)
				opt.mul[i] = Mod_LinearToSrgb (mat->base[i]);
			opt.mul[3] = mat->base[3];
			{
				void		*tofree;
				int			bn;
				const byte	*bytes = Mod_SlotBytes (mat, RM_TEX_BASE, mat->image_ofs, mat->image_len, glb, &bn, &tofree);

				if (!bytes && !rm->synth_origin && opt.mul[0] == 1 && opt.mul[1] == 1 && opt.mul[2] == 1 && opt.mul[3] == 1)
					continue;			// no texture, white: nothing of its own (the original's rules stay; a glTF-only model has none: white)
				Com_sprintf (imgname, sizeof(imgname), "*glb%d", imgcount++);
				mat->image = GL_LoadEmbeddedEx (imgname, bytes, bn, &opt);
				if (tofree)
					ri.FS_FreeFile (tofree);
			}
		}
		for (m = 0; m < rm->num_materials; m++)
		{
			rm_material_t	*mat = &rm->materials[m];

			if (!mat->mr_image && (mat->mr_ofs >= 0 || mat->src_ptr[RM_TEX_MR] || mat->src_path[RM_TEX_MR][0]) && rm->mats[m + 1].spec)
			{
				void		*tofree;
				int			bn;
				const byte	*bytes = Mod_SlotBytes (mat, RM_TEX_MR, mat->mr_ofs, mat->mr_len, glb, &bn, &tofree);

				Com_sprintf (imgname, sizeof(imgname), "*glbmr%d", mrcount++);
				Mod_EmbedOptions (&opt, mat, RM_TEX_MR, 3);			// data, not colour: raw
				if (bytes)
					mat->mr_image = GL_LoadEmbeddedEx (imgname, bytes, bn, &opt);
				if (tofree)
					ri.FS_FreeFile (tofree);
			}
			// emission (glTF 2.0 3.9.3, KHR_materials_emissive_strength): emissiveTexture x emissiveFactor x strength, the factor sRGB-encoded and
			// baked into the texels like the base colour factor (each texel clamped at 255: the emission is added to the lit colour, which the frame buffer
			// clamps at 1 anyway), or the factor alone as a solid image; emitted light, so gamma only (the intensity brightening of skins makes
			// up for the dim 1999 lighting)
			if (!mat->emis_image && (mat->emis[0] > 0 || mat->emis[1] > 0 || mat->emis[2] > 0) && rm->mats[m + 1].shading != RMP_SHADING_PBR)
			{
				Com_sprintf (imgname, sizeof(imgname), "*glbem%d", mrcount++);
				Mod_EmbedOptions (&opt, mat, RM_TEX_EMIS, 2);
				for (i = 0; i < 3; i++)
					opt.mul[i] = Mod_LinearToSrgb (mat->emis[i]);		// above 1 with a strength: each texel is clamped at 255
				{
					void		*tofree;
					int			bn;
					const byte	*bytes = Mod_SlotBytes (mat, RM_TEX_EMIS, mat->emis_ofs, mat->emis_len, glb, &bn, &tofree);

					mat->emis_image = GL_LoadEmbeddedEx (imgname, bytes, bn, &opt);		// (no bytes: the factor alone)
					if (tofree)
						ri.FS_FreeFile (tofree);
				}
			}
		}
		for (m = 0; m < rm->num_materials; m++)
		{
			if (rm->mats[m + 1].shading == RMP_SHADING_PBR)
				continue;
			rm->mats[m + 1].image = rm->materials[m].image;
			if (rm->mats[m + 1].mr == RMP_MR_EMBEDDED)
				rm->mats[m + 1].mr_image = rm->materials[m].mr_image;
		}
	}

	// register all skins (MD2: it_skin; MDX: it_sprite, except for the player/actor body parts, which get theirs from
	// R_AddModelSkin: the loader leaves their names out)
	for (i = 0; i < rm->num_skinnames; i++)
	{
		memcpy (skinname, rm->skinnames[i], MAX_SKINNAME);
		skinname[MAX_SKINNAME] = 0;
		mod->skins[i] = GL_FindImage (skinname, stype);
	}

	// the materials with shading = pbr get their own uploads, and none of the retail ones below
	Mod_PbrImages (mod, rm, glb);

	// env = PATH (an environment image instead of the engine's reflection map), mr texture = PATH (a metallicRoughness image: data, PNG / JPEG)
	for (m = 0; m < rm->num_mats; m++)
	{
		rm_matprops_t	*mp = &rm->mats[m];

		if (mp->shading == RMP_SHADING_PBR)
			continue;

		if (mp->env == RMP_ENV_PATH)
		{
			mp->env_image = GL_FindImage (mp->env_path, it_skin);
			if (!mp->env_image || mp->env_image == r_notexture)
			{
				R_Printf (PRINT_ALL, "Mod_ForName: %s: env %s: no such image (the engine's reflection map is used)\n", mod->name, mp->env_path);
				mp->env_image = NULL;
				mp->env = RMP_ENV_ENGINE;
			}
		}
		if (mp->mr == RMP_MR_PATH && mp->spec)
		{
			byte	*buf = NULL;
			int		len = ri.FS_LoadFile (mp->mr_path, (void **)&buf);

			mp->mr_image = NULL;
			if (len > 0 && buf)
			{
				Com_sprintf (imgname, sizeof(imgname), "*glbmr%d", mrcount++);
				mp->mr_image = GL_LoadEmbeddedData (imgname, buf, len);
			}
			if (buf)
				ri.FS_FreeFile (buf);
			if (!mp->mr_image)
			{
				R_Printf (PRINT_ALL, "Mod_ForName: %s: mr texture %s: no such PNG / JPEG image (the factors are used)\n", mod->name, mp->mr_path);
				mp->mr = RMP_MR_NONE;
			}
		}
		else if (mp->mr == RMP_MR_NONE)
			mp->mr_image = NULL;
	}

	// skin = embedded / PATH: the material's own image wins over the original's skin, entity skins and part skins
	for (m = 0; m < rm->num_mats; m++)
	{
		rm_matprops_t	*mp = &rm->mats[m];

		if (mp->skin == RMP_SKIN_ENGINE || mp->shading == RMP_SHADING_PBR)
			continue;
		asked = 1;
		if (mp->skin == RMP_SKIN_PATH)
		{
			image_t	*pathimg = GL_FindImage (mp->skin_path, stype);

			if (!pathimg || pathimg == r_notexture)
				R_Printf (PRINT_ALL, "Mod_ForName: %s: skin %s: no such image (the embedded image is used)\n", mod->name, mp->skin_path);
			else
				mp->image = pathimg;
		}
		if (!mp->image)
			mp->skin = RMP_SKIN_ENGINE;
	}
	if (asked)
	{
		for (m = 0; m < rm->num_meshes; m++)
		{
			rm_matprops_t	*mp = &rm->mats[rm->meshes[m].mat];

			if (mp->skin == RMP_SKIN_ENGINE || !mp->image || mp->shading == RMP_SHADING_PBR)
				continue;
			found++;
			// reflection = auto follows the model's own skin when it has one: a developer note when that changes the decision
			if (m == 0 && mod->skins[0] && !mp->image->pending && !mod->skins[0]->pending && mp->image->has_alpha != mod->skins[0]->has_alpha)
				R_Printf (PRINT_DEVELOPER, "Mod_ForName: %s: the own skin %s alpha, the original's skin %s: the two-pass reflection follows the own skin (reflection = auto)\n",
					mod->name, mp->image->has_alpha ? "has" : "has no", mod->skins[0]->has_alpha ? "has" : "has none");
		}
		if (!found)
			R_Printf (PRINT_ALL, "Mod_ForName: %s: skin = embedded / PATH, but no material has a base-colour image (embedded PNG / JPEG) and no usable PATH: the original's skin is used\n", mod->name);
		else
			R_Printf (PRINT_ALL, "Mod_ForName: %s uses its own skin (%i meshes)\n", mod->name, found);
	}

	// skin N = PATH (the image for skin number N: skinnum, part skins, pain-skin slots) and reflection = PATH (the map of the two-pass reflection)
	for (m = 0; m < rm->num_mats; m++)
	{
		rm_matprops_t	*mp = &rm->mats[m];
		int				k;

		if (mp->shading == RMP_SHADING_PBR)
			continue;
		for (k = 0; k < mp->num_skinvars; k++)
		{
			mp->skinvars[k].image = GL_FindImage (mp->skinvars[k].path, stype);
			if (!mp->skinvars[k].image || mp->skinvars[k].image == r_notexture)
			{
				R_Printf (PRINT_ALL, "Mod_ForName: %s: skin %i %s: no such image (the engine's skin is used)\n", mod->name, mp->skinvars[k].num, mp->skinvars[k].path);
				mp->skinvars[k].image = NULL;
			}
		}
		if (mp->reflection == RMP_REFL_MAP && mp->refl_path[0])
		{
			mp->refl_image = GL_FindImage (mp->refl_path, it_skin);
			if (!mp->refl_image || mp->refl_image == r_notexture)
			{
				R_Printf (PRINT_ALL, "Mod_ForName: %s: reflection %s: no such image (the engine's reflection map is used)\n", mod->name, mp->refl_path);
				mp->refl_image = NULL;
			}
		}
	}
	RM_PropsUpdate (rm);
	Mod_PropsTextures (mod);
	Mod_PbrImages (mod, rm, glb);			// a material an image's own .props made pbr (layer 4)
}

// hires/X.mdx / hires/X.md2 from the community patch's overlay (r_hires), same format as the original; the rank rule of
// the other replacements (a mod's own original beats main/hires). NULL when there is none.
static byte *Mod_FindHires (const char *name, int *len)
{
	char			alt[MAX_QPATH + 8];
	void			*buf = NULL;
	int				orank, rrank, n;

	if (!r_hires || !r_hires->value || strlen (name) + 6 >= sizeof(alt))
		return NULL;
	Com_sprintf (alt, sizeof(alt), "hires/%s", name);
	if (ri.FS_LoadFile (alt, NULL) <= 0)
		return NULL;
	orank = ri.FS_FileGamedir ((char *)name);
	rrank = ri.FS_FileGamedir (alt);
	if (orank >= 0 && rrank < orank)
	{
		R_Printf (PRINT_DEVELOPER, "Mod_ForName: %s ignored, %s comes from a higher-priority game directory\n", alt, name);
		return NULL;
	}
	n = ri.FS_LoadFile (alt, &buf);
	if (n <= 0 || !buf)
		return NULL;
	*len = n;
	return (byte *)buf;
}

static void Mod_LoadAliasModel (model_t *mod, void *buffer)
{
	Mod_LoadAliasModelEx (mod, buffer, NULL, 0, 0);
}

// buffer: the original's file (X.mdx / X.md2), loaded and replaced as before; or NULL with gonly: a glTF-only model or, with
// gkind RM_REP_MD3, an MD3-only model, whose synthetic original (RM_GltfOrigin / RM_Md3Origin) supplies what an original
// would; gonly is freed here (FS_FreeFile)
static void Mod_LoadAliasModelEx (model_t *mod, void *buffer, byte *gonly, int gonlylen, int gkind)
{
	rm_arena_t	arena, orig_arena, garena;
	rm_error_t	err;
	rmodel_t	*rm, *rm0;
	size_t		total;
	int			glblen = 0, use_gltf = 0, kind = RM_REP_GLB;
	byte		*glb;
	int			hireslen = 0, use_hires = 0;
	byte		*hires = NULL;

	RM_ArenaInit (&orig_arena, 0);
	orig_arena.file_only = 1;		// the original as its file has it: r_dewobble runs once, in the real load below
	if (gonly)
		rm0 = gkind == RM_REP_MD3 ? RM_Md3Origin (&orig_arena, mod->name, gonly, gonlylen, &err) : RM_GltfOrigin (&orig_arena, mod->name, gonly, gonlylen, &err);
	else
		rm0 = RM_Load (&orig_arena, mod->name, (const byte *)buffer, modfilelen, 0, &err);
	if (!rm0)
	{
		RM_ArenaFree (&orig_arena);
		if (gonly)
			ri.FS_FreeFile (gonly);
		if (gonly && gkind == RM_REP_MD3)
			ri.Sys_Error (ERR_DROP, "Mod_ForName: MD3-only model %s rejected: %s", mod->name, err.drop_msg);		// (the synthetic original checks the file)
		ri.Sys_Error (ERR_DROP, "%s", err.drop_msg);
	}
	total = orig_arena.total;

	// a replacement X.glb for X.mdx / X.md2: the original above supplies the frame count, the emitters and the
	// sub-object structure; a first load into a malloc'd arena sizes the hunk and shows whether the file is acceptable
	if (gonly)
	{
		glb = gonly;
		glblen = gonlylen;
		kind = gkind == RM_REP_MD3 ? RM_REP_MD3 : RM_REP_GLB;
	}
	else
		glb = RM_FindReplacement (mod->name, &glblen, &kind);		// X.glb, X.gltf or X.md3
	if (glb)
	{
		RM_ArenaInit (&garena, 0);
		garena.sizing = 1;
		rm = kind == RM_REP_MD3 ? RM_LoadMd3 (&garena, mod->name, rm0, glb, glblen, 0, &err) : RM_LoadGltf (&garena, mod->name, rm0, glb, glblen, 0, &err);
		if (rm)
		{
			use_gltf = 1;
			total += garena.total;		// the original's size stays in the reservation: it is the fallback below (Hunk_End counts committed bytes only)
		}
		else if (gonly)
		{
			// a glTF-only or MD3-only model has nothing to fall back to
			RM_ArenaFree (&garena);
			RM_ArenaFree (&orig_arena);
			ri.FS_FreeFile (gonly);
			ri.Sys_Error (ERR_DROP, "Mod_ForName: %s-only model %s rejected: %s", RM_RepFormat (kind), mod->name, err.drop_msg);
		}
		else
			R_Printf (PRINT_ALL, "Mod_ForName: replacement for %s rejected: %s (using the original)\n", mod->name, err.drop_msg);
		RM_ArenaFree (&garena);
	}

	// with no .glb, hires/X.mdx|md2 (the patch's overlay). The original still has to load (above); the hires file must have its frame count
	if (!use_gltf && (hires = Mod_FindHires (mod->name, &hireslen)) != NULL)
	{
		RM_ArenaInit (&garena, 0);
		garena.file_only = 1;
		rm = RM_Load (&garena, mod->name, hires, hireslen, 0, &err);
		if (rm && rm->num_frames == rm0->num_frames)
		{
			use_hires = 1;
			total += garena.total;
		}
		else
			R_Printf (PRINT_ALL, "Mod_ForName: hires/%s rejected: %s (using the original)\n", mod->name,
				rm ? "its frame count differs from the original's" : err.drop_msg);
		RM_ArenaFree (&garena);
	}

	loadmodel->extradata = Hunk_Begin ((int)total + 0x1000);
	RM_ArenaInit (&arena, 1);
	rm = NULL;
	if (use_gltf)
	{
		rm = kind == RM_REP_MD3 ? RM_LoadMd3 (&arena, mod->name, rm0, glb, glblen, 1, &err) : RM_LoadGltf (&arena, mod->name, rm0, glb, glblen, 1, &err);
		if (!rm)
			R_Printf (PRINT_ALL, "Mod_ForName: replacement for %s rejected: %s (using the original)\n", mod->name, err.drop_msg);
		else if (gonly)
			R_Printf (PRINT_DEVELOPER, "Mod_ForName: %s loaded from its %s file (no MD2/MDX file)\n", mod->name, RM_RepFormat (kind));
		else
			R_Printf (PRINT_DEVELOPER, "Mod_ForName: %s replaced by its %s file\n", mod->name, kind == RM_REP_MD3 ? "MD3" : "glTF");
	}
	if (!rm && use_hires)
	{
		rm = RM_Load (&arena, mod->name, hires, hireslen, 1, &err);
		if (rm)
			R_Printf (PRINT_DEVELOPER, "Mod_ForName: %s replaced by hires/%s\n", mod->name, mod->name);
	}
	if (hires)
		ri.FS_FreeFile (hires);
	if (!rm && !gonly)
		rm = RM_Load (&arena, mod->name, (const byte *)buffer, modfilelen, 1, &err);
	if (!rm)
	{
		if (glb)
			ri.FS_FreeFile (glb);
		RM_ArenaFree (&orig_arena);
		ri.Sys_Error (ERR_DROP, "%s", err.drop_msg);
	}
	mod->rm = rm;
	mod->type = mod_alias;

	// the property model: every value the draw reads, resolved from the layers (gl_rmprops.c); then the images the
	// properties name are registered: the skins, the embedded and PATH skins, the metallicRoughness images
	rmp_report = Mod_PropsReport;
	rm_pbr_disabled = Mod_PbrDisabled ();
	RM_PropsResolve (rm, mod->name, RMP_RESOLVE_IMAGES);
	if (rm->props.pbr_off)
		R_Printf (PRINT_DEVELOPER, "Mod_ForName: %s: its pbr materials are drawn with retail shading (%s)\n", mod->name,
			!glcaps.pbr_ok ? glcaps.pbr_reason : "r_pbr 0");
	RM_GltfColourCheck (rm, mod->name);			// a glTF base colour factor the resolved skin does not show, and how colours are drawn
	Mod_PropsImages (mod, rm, glb);
	if (rm->gltf)
	{
		// the rules of normal maps and pbr materials, after every layer of properties and the images (fail early: one line per
		// problem above, then the replacement is rejected as a whole and the original drawn; a glTF-only model has nothing to fall back to)
		int		bad = Mod_PbrErrors (rm, mod->name);

		if (bad)
		{
			if (gonly)
			{
				RM_ArenaFree (&orig_arena);
				ri.FS_FreeFile (gonly);
				ri.Sys_Error (ERR_DROP, "Mod_ForName: %s-only model %s rejected: %i error(s) of its materials (above)", RM_RepFormat (kind), mod->name, bad);
			}
			R_Printf (PRINT_ALL, "Mod_ForName: replacement for %s rejected: %i error(s) of its materials (above) (using the original)\n", mod->name, bad);
			rm = RM_Load (&arena, mod->name, (const byte *)buffer, modfilelen, 1, &err);
			if (!rm)
			{
				if (glb)
					ri.FS_FreeFile (glb);
				RM_ArenaFree (&orig_arena);
				ri.Sys_Error (ERR_DROP, "%s", err.drop_msg);
			}
			mod->rm = rm;
			RM_PropsResolve (rm, mod->name, RMP_RESOLVE_IMAGES);
			Mod_PropsImages (mod, rm, NULL);
		}
	}
	if (glb)
		ri.FS_FreeFile (glb);
	RM_ArenaFree (&orig_arena);

	// the sidecar's animation declaration; a bad one is reported and the model loads without it
	{
		char	amsg[160];

		if (RM_AnimAttach (rm, mod->name, amsg, sizeof(amsg)) < 0)
			R_Printf (PRINT_ALL, "Mod_ForName: animation declaration for %s rejected: %s (the model loads without it)\n", mod->name, amsg);
	}

	mod->mins[0] = -32;
	mod->mins[1] = -32;
	mod->mins[2] = -32;
	mod->maxs[0] = 32;
	mod->maxs[1] = 32;
	mod->maxs[2] = 32;

	// the GPU path's vertex buffers (gl_rmgpu.c); Mod_Free releases them
	RMG_Upload (rm);
	RM_WarmModel (mod);			// every program the model's materials can select, built now, not at its first draw
}

/*
==============================================================================

SPRITE MODELS

==============================================================================
*/

/*
=================
Mod_LoadSpriteModel
=================
*/
static void Mod_LoadSpriteModel (model_t *mod, void *buffer)
{
	dsprite_t	*sprin, *sprout;
	int			i, numframes;

	// the header and the frames the header counts are inside the file
	if (modfilelen < (int)offsetof (dsprite_t, frames))
		ri.Sys_Error (ERR_DROP, "%s is shorter than a sprite's header", mod->name);
	sprin = (dsprite_t *)buffer;
	numframes = LittleLong (sprin->numframes);

	if (LittleLong (sprin->version) != SPRITE_VERSION)
		ri.Sys_Error (ERR_DROP, "%s has wrong version number (%i should be %i)",
				 mod->name, LittleLong (sprin->version), SPRITE_VERSION);

	if (numframes > MAX_MD2SKINS)
		ri.Sys_Error (ERR_DROP, "%s has too many frames (%i > %i)",
				 mod->name, numframes, MAX_MD2SKINS);
	if (numframes < 1)
		ri.Sys_Error (ERR_DROP, "%s has no frames", mod->name);
	if (modfilelen < (int)offsetof (dsprite_t, frames) + numframes * (int)sizeof(dsprframe_t))
		ri.Sys_Error (ERR_DROP, "%s is shorter than its %i frames", mod->name, numframes);

	sprout = Hunk_Alloc (offsetof (dsprite_t, frames) + numframes * sizeof(dsprframe_t));
	sprout->ident = LittleLong (sprin->ident);
	sprout->version = LittleLong (sprin->version);
	sprout->numframes = numframes;

	// byte swap everything
	for (i=0 ; i<sprout->numframes ; i++)
	{
		sprout->frames[i].width = LittleLong (sprin->frames[i].width);
		sprout->frames[i].height = LittleLong (sprin->frames[i].height);
		sprout->frames[i].origin_x = LittleLong (sprin->frames[i].origin_x);
		sprout->frames[i].origin_y = LittleLong (sprin->frames[i].origin_y);
		memcpy (sprout->frames[i].name, sprin->frames[i].name, MAX_SKINNAME);
		sprout->frames[i].name[MAX_SKINNAME - 1] = 0;
		mod->skins[i] = GL_FindImage (sprout->frames[i].name,
			it_sprite);
	}

	mod->type = mod_sprite;

	// the sprite model's own .props beside it (effect keys, no blocks)
	mod->fxprops = NULL;
	{
		rm_propset_t	*set = FX_PropsLoad (mod->name, RMP_FILE_SPRITE);

		if (set)
		{
			fx_props_t	*fp = (fx_props_t *)Hunk_Alloc (sizeof (fx_props_t)), d;

			FX_PropsDefaults (fp);
			FX_PropsDerive (fp, -1, sprout->numframes > 0 ? sprout->frames[0].name : NULL, NULL);
			d = *fp;
			FX_PropsApply (fp, -1, set, 5, rmp_report, mod->name);
			FX_PropsDiffers (fp, &d);
			free (set);
			if (fp->differs)
				mod->fxprops = fp;
		}
	}
}

//=============================================================================

/*
@@@@@@@@@@@@@@@@@@@@@
R_BeginRegistration

Specifies the model that will be used as the world
@@@@@@@@@@@@@@@@@@@@@
*/
void R_BeginRegistration (char *mapName)
{
	char	bspPath[MAX_QPATH];

	// every model goes, the old world included, so the world is always the first slot
	Mod_FreeAll ();
	r_worldmodel = NULL;
	GL_ImageAsyncRegistering (true);

	// "pawn" maps keep the images of the previous sequence
	if (!strstr (mapName, "pawn"))
		registration_sequence++;

	RMG_LateReset ();
	R_LogStatsNewMap ();

	r_oldviewcluster = -1;		// the visible leaves are marked again

	Com_sprintf (bspPath, sizeof(bspPath), "maps/%s.bsp", mapName);

	// flushmap is read by the engine's collision map loader; make the cvar exist
	ri.Cvar_Get ("flushmap", "0", 0);
	GLV_LegacyBegin ("R_BeginRegistration");	// the map's load builds lightmaps and GLSL 1.20 programs with fixed-function calls
	r_worldmodel = Mod_ForName(bspPath, true);
	GLV_LegacyEnd ();

	r_viewcluster = -1;
}


/*
@@@@@@@@@@@@@@@@@@@@@
R_RegisterModel

@@@@@@@@@@@@@@@@@@@@@
*/
struct model_s *R_RegisterModel (char *name)
{
	model_t		*model;
	int			index;
	dsprite_t	*spriteHeader;

	GLV_LegacyBegin ("R_RegisterModel");		// a model's load warms its GLSL 1.20 programs with a dry draw
	model = Mod_ForName (name, false);
	GLV_LegacyEnd ();
	if (!model)
		return NULL;

	model->registration_sequence = registration_sequence;

	// register any images used by the model (alias model skins come through R_AddModelSkin)
	if (model->type == mod_sprite)
	{
		spriteHeader = (dsprite_t *)model->extradata;
		for (index = 0; index < spriteHeader->numframes; index++)
			model->skins[index] = GL_FindImage (spriteHeader->frames[index].name, it_sprite);
	}
	else if (model->type == mod_brush)
	{
		for (index = 0; index < model->numtexinfo; index++)
			model->texinfo[index].image->registration_sequence = registration_sequence;
	}
	return model;
}


/*
@@@@@@@@@@@@@@@@@@@@@
R_AddModelSkin

Adds a skin to a character model. The image lives next to the model, named
<model>_<skin>.tga; some model directories share the skins of another one.
@@@@@@@@@@@@@@@@@@@@@
*/

// a model directory whose skins are found in another directory
typedef struct
{
	char	*dir;		// model directory
	char	*need;		// and this must also be in the path (NULL: no condition)
	char	*skindir;	// directory holding the skins
} skindir_t;

// checked in this order; the first match is used
static const skindir_t	skin_dirs[] =
{
	{"/punk/",		NULL,		"/thug/"},
	{"/thug_sit/",	NULL,		"/thug/"},
	{"/bitch_sit/",	NULL,		"/bitch/"},
	{"/whore/",		NULL,		"/bitch/"},
	{"/shorty/",	"/legs",	"/thug/"},
	{"/shorty/",	NULL,		"/runt/"},
	{"/runt/",		"/legs",	"/thug/"},
	{"/bum_sit/",	NULL,		"/thug/"},
};

// head models whose skins are the plain head skins (first match is used)
static char	*skin_heads[] = {"/bald_", "/ski_", "/weld_", "/pony_"};

// bounded string copy, always terminated
// GCC sees no terminator once the copy is inlined into a caller whose source is size - 1 characters long
#if defined __GNUC__ && !defined __clang__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstringop-truncation"
#endif
static void Mod_CopyName (char *dest, const char *source, int destSize)
{
	strncpy (dest, source, destSize - 1);
	dest[destSize - 1] = 0;
}
#if defined __GNUC__ && !defined __clang__
#pragma GCC diagnostic pop
#endif

// a skin image; a missing pain skin (<skin>p1.tga, <skin>p2.tga) falls back to the plain <skin>.tga
static image_t *Mod_FindSkin (char *path)
{
	image_t	*skin = GL_FindImage (path, it_sprite);
	int		len;

	if (skin)
		return skin;
	len = strlen (path);
	if (len > 6 && path[len - 6] == 'p' && (path[len - 5] == '1' || path[len - 5] == '2'))
	{
		strcpy (path + len - 6, ".tga");
		skin = GL_FindImage (path, it_sprite);
	}
	return skin;
}

void R_AddModelSkin (struct model_s *model, char *name)
{
	char	skinPath[MAX_QPATH], modelBase[MAX_QPATH], scratch[MAX_QPATH];
	char	*found;
	int		index, nameLen;

	if (!model)
		return;

	// model name without its extension
	Mod_CopyName (skinPath, model->name, sizeof(skinPath));
	nameLen = strlen (skinPath);
	if (nameLen >= 4)
		skinPath[nameLen - 4] = 0;

	// pain skins: 0 never, 1 only the heavier one, 2 both
	nameLen = strlen (name);
	if (nameLen >= 2 && name[nameLen - 2] == 'p')
	{
		if (r_painskins->value == 0)
		{
			if (name[nameLen - 1] == '1' || name[nameLen - 1] == '2')
				name[nameLen - 2] = 0;
		}
		else if (r_painskins->value < 2)
		{
			if (name[nameLen - 1] == '1')
				name[nameLen - 1] = '2';
		}
	}

	found = strrchr (skinPath, '/');
	Mod_CopyName (modelBase, found ? found + 1 : skinPath, sizeof(modelBase));

	for (index = 0; index < sizeof(skin_dirs) / sizeof(skin_dirs[0]); index++)
	{
		found = strstr (skinPath, skin_dirs[index].dir);
		if (!found || (skin_dirs[index].need && !strstr (skinPath, skin_dirs[index].need)))
			continue;
		*found = 0;
		Com_sprintf (scratch, sizeof(scratch), "%s%s%s", skinPath, skin_dirs[index].skindir, modelBase);
		Mod_CopyName (skinPath, scratch, sizeof(skinPath));
		break;
	}

	for (index = 0; index < sizeof(skin_heads) / sizeof(skin_heads[0]); index++)
	{
		found = strstr (skinPath, skin_heads[index]);
		if (!found)
			continue;
		*found = 0;
		Mod_CopyName (scratch, skinPath, sizeof(scratch));
		Com_sprintf (skinPath, sizeof(skinPath), "%s/head", scratch);
		break;
	}

	Com_sprintf (scratch, sizeof(scratch), "%s_%s.tga", skinPath, name);

	// the first free skin slot
	for (index = 0; index < MAX_MD2SKINS; index++)
	{
		if (model->skins[index])
			continue;
		model->skins[index] = Mod_FindSkin (scratch);
		if (index == 0)
			Mod_PropsTextures (model);
		break;
	}
}


/*
@@@@@@@@@@@@@@@@@@@@@
R_EndRegistration

@@@@@@@@@@@@@@@@@@@@@
*/
void R_EndRegistration (void)
{
	int		slot;
	model_t	*model;

	R_ModulesMapRegistering ();		// the downstream modules register again what they keep, before anything is freed
	Mod_DiscardRefused ();
	for (slot = 0; (model = Mod_KnownModel (slot)) != NULL; slot++)
	{
		if (!model->name[0])
			continue;
		if (model->registration_sequence != registration_sequence)
			Mod_Free (model);		// not needed by this map
	}

	GL_FreeUnusedImages ();
	GL_ImageAsyncRegistering (false);
	RMG_PrintTotals ();
}


//=============================================================================

/*
================
Mod_Free
================
*/
void Mod_Free (model_t *model)
{
	if (model->type == mod_alias && model->rm)
	{
		RM_AnimFree (model->rm);
		RM_PoseFree (model->rm);
		RM_PropsFree (model->rm);
		RMG_Free (model->rm);
	}
	else if (model->type == mod_brush)
	{
		RW_FreeModel (model);
		OVL_FreeModel (model);
	}
	Hunk_Free (model->extradata);
	memset (model, 0, sizeof(*model));
}

/*
================
Mod_FreeAll
================
*/
void Mod_FreeAll (void)
{
	int		i;
	model_t	*mod;

	Mod_DiscardRefused ();
	for (i = 0; (mod = Mod_KnownModel (i)) != NULL; i++)
	{
		if (mod->extradatasize)
			Mod_Free (mod);
	}
}

/*
================
Mod_Shutdown

Frees every model and the table's blocks
================
*/
void Mod_Shutdown (void)
{
	int		i;

	Mod_FreeAll ();
	for (i = 0; i * MOD_BLOCK_MODELS < mod_numknown; i++)
		free (mod_blocks[i]);
	free (mod_blocks);
	mod_blocks = NULL;
	mod_numknown = 0;
	for (i = 0; i * MOD_BLOCK_MODELS < mod_inlineroom; i++)
		free (mod_inline[i]);
	free (mod_inline);
	mod_inline = NULL;
	mod_inlineroom = 0;
}
