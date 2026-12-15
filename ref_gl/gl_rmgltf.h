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
/*
 * gl_rmgltf.h (include after gl_rmodel.h and gl_rmshare.h): what the glTF replacement loader's files share: the common part
 * (gl_rmgltf.c), the checks (gl_rmgltfcheck.c), the morph targets (gl_rmgltfmorph.c), the materials (gl_rmgltfmat.c) and the skeletal
 * part (gl_rmgltfskin.c). Nothing else includes it.
 */
#ifndef GL_RMGLTF_H
#define GL_RMGLTF_H

#if defined _MSC_VER
#pragma warning (push, 0)
#elif defined __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "cgltf.h"
#if defined _MSC_VER
#pragma warning (pop)
#elif defined __GNUC__
#pragma GCC diagnostic pop
#endif

#define GLTF_MAX_BYTES		(512u << 20)		// vertex stream of all frames
#define GLTF_MAX_COORD		1e7f					// a position beyond this (or not finite) rejects the file
#define GLTF_MAX_MATERIALS	64
#define GLTF_MAX_NODE_DEPTH	64					// ancestors of a node the loaders follow (to a joint, to an emitter's mesh node); a node with more is refused
#define GLTF_EMITTER_FRAMES_MAX	256			// characters of extras.kingpin.emitter_frames

// the engine's keys in the extras
enum { GK_MODEL, GK_SUBOBJECT, GK_EMITTER, GK_FRAMES, GK_WINDING, GK_MORPH, GK_DRAW, GK_SHADING, GK_EMITTER_FRAMES, GK_NUM };

void	Gltf_ToQuake (const float *g, float *q);								// glTF axes -> Quake axes
int		Gltf_KpBool (const cgltf_extras *x, int k, int *out);					// extras.kingpin.KEY (k: GK_*): 1 found, 0 absent, -1 not a boolean
int		Gltf_KpString (const cgltf_extras *x, int k, char *out, int size);	// 1 found, 0 absent, -1 not a string (or too long)
const cgltf_accessor	*Gltf_PrimUv (const cgltf_primitive *p);			// the TEXCOORD set the primitive's material samples (NULL: none)
cgltf_size	Gltf_PrimIndices (const cgltf_primitive *p);					// the primitive's index count (its vertex count when it has no indices)
int		Gltf_PrimMaterial (const cgltf_data *data, const cgltf_primitive *p);	// 1 + the index of the primitive's material in the file, 0 for none
int		Gltf_PrimSubobject (const cgltf_data *data, const cgltf_primitive *p, int *obj);	// 1 and *obj: the number the primitive or its material gives; 0 (*obj 0): none
int		Gltf_FrameList (const char *s, int nframes, byte *mask, char *msg, int msgsize);	// an emitter_frames list into a frame mask: 1, else 0 and msg
int		Gltf_ExtensionSupported (const char *ext);
int		Gltf_ImagePath (const char *gpath, const char *uri, char *out, int outsize, char *msg, int msgsize);	// an image uri's game path (gpath: the model's): 0 refused
int		Gltf_ViewSet (const cgltf_texture_view *tv);						// the TEXCOORD set a texture view samples
const cgltf_animation_channel	*Gltf_WeightsChannel (const cgltf_animation *an, const cgltf_node *node);	// the node's weights channel (NULL: none)
float	Gltf_ClipDuration (const cgltf_animation *an, const cgltf_node *node);	// a clip's last key time (node: of its weights channels only)

// what the pbr rules need to know of the vertices and triangles (rmodel_t.bad_normals, zero_uv_tris)
void	Gltf_NoteNormal (const float *n, int v, int *count, char *msg, int size);
int		Gltf_ZeroUvTri (const cgltf_primitive *p, const cgltf_size *ix);

// tangents (models whose materials have a normalTexture)
int		Gltf_NeedTangents (const cgltf_node *const *dnl, int ndn);
int		Gltf_TangentAttrOk (const cgltf_accessor *ta, const cgltf_accessor *pa, char *msg, int size);
int		Gltf_TangentValueOk (const float *t, int v, char *msg, int size);
void	Gltf_TangentToQuake (const float *t, const float *M3, int detneg, float *out);
void	Gltf_FreeCorners (int **pc, int nparts);

// one mesh node's tangents: the caller sets n and ntri, allocates the inputs with Gltf_TanAlloc and fills them (glTF node space);
// Gltf_NodeTangents fills the outputs; Gltf_TanFree releases every array
typedef struct
{
	int		n, ntri;					// vertices and triangles
	float	*pos, *nrm, *uv;			// [n][3], [n][3], [n][2]
	float	*given;						// [n][4] the file's TANGENT; w 0 where the primitive has none
	int		*tris;						// [ntri * 3] the vertex of every corner
	int		*corner;					// out: [ntri * 3] the vertex a corner uses after the split
	float	*vt;						// out: [n + copies][4] the tangent of every vertex, then of the split copies
	int		*src;						// out: [n + copies] the vertex each copy duplicates
	char	msg[200];					// why the tangents are refused
} gltf_tan_t;

int		Gltf_TanAlloc (gltf_tan_t *t);										// 0: out of memory
void	Gltf_TanFree (gltf_tan_t *t);
int		Gltf_NodeTangents (gltf_tan_t *t);									// the number of split copies, -1 with t->msg
int		Gltf_TanCorners (const gltf_tan_t *t, const cgltf_mesh *mesh, int g0, int xbase, int **pc);	// corners -> model vertices; 0: out of memory

// what RM_LoadGltf hands the checks and the loaders: its own arguments, the file's names and the parsed file's drawn mesh nodes
typedef struct
{
	rm_arena_t			*arena;
	const char			*name;
	const rmodel_t		*orig;
	const byte			*glb;
	int					len;
	int					verbose;
	rm_error_t			*err;
	const char			*label;				// the file's name in diagnostics
	const char			*gpath;				// the file's game path (external files are resolved against its folder)
	const cgltf_data	*data;
	const cgltf_node	*const *dnl;		// the mesh nodes drawn
	int					ndn;
} gltf_load_t;

int		Gltf_LoadFail (const gltf_load_t *in, const char *fmt, ...) KP_PRINTF (2, 3);	// Gltf_Fail for in's model; returns 0
int		Gltf_CheckExtrasOf (const gltf_load_t *in, const cgltf_extras *x, const char *what);	// unknown keys, wrong types: 0 after Gltf_LoadFail
int		Gltf_CheckTexCoord (const gltf_load_t *in, const float *st, const cgltf_node *n, int prim, int v);	// vertex v of primitive prim of node n: its texture coordinate must be finite and in range; else 0 after Gltf_LoadFail
void	Gltf_ClipName (const cgltf_data *data, int i, char *out, size_t size);	// the name the engine gives animation i (its own, or clip<i>), cut to size - 1 characters (RM_CLIP_NAME)
int		Gltf_CheckClipNames (const gltf_load_t *in, int n);			// the first n animations have different names (as Gltf_ClipName cuts them, ignoring case); else 0 after Gltf_LoadFail
int		Gltf_EmitterEntry (const cgltf_node *n);							// the sfx entry an emitter node marks, -1: none
void	Gltf_MaterialViews (const cgltf_material *m, const cgltf_texture_view **tv);	// tv[RM_TEX_SLOTS], in RM_TEX_* order
int		Gltf_MaterialSet (const cgltf_material *m);						// the TEXCOORD set its textures sample

// gl_rmgltfcheck.c: what the loaders cannot honour is refused (0, in->err filled), what is not drawn announced
int		Gltf_Preflight (const gltf_load_t *in);

// gl_rmgltfmat.c: rm->materials from the file
void	Gltf_Materials (const gltf_load_t *in, rmodel_t *rm);

// gl_rmgltfskin.c: the model of a file with a skinned mesh node; NULL and in->err filled when it is refused
rmodel_t	*Gltf_LoadSkinned (const gltf_load_t *in);

// gl_rmgltfmorph.c: the model of a file whose mesh nodes have no skin; NULL and in->err filled when it is refused
rmodel_t	*Gltf_LoadMorph (const gltf_load_t *in);

#endif
