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
 * gl_rmgltf.h (include after gl_rmodel.h and gl_rmshare.h): what the glTF replacement loader's two files share, the morph and
 * common part (gl_rmgltf.c) and the skeletal part (gl_rmgltfskin.c). Nothing else includes it.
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

// the engine's keys in the extras
enum { GK_MODEL, GK_SUBOBJECT, GK_EMITTER, GK_FRAMES, GK_WINDING, GK_MORPH, GK_DRAW, GK_SHADING, GK_EMITTER_FRAMES, GK_NUM };

void	Gltf_VFail (rm_error_t *err, const char *name, const char *fmt, va_list ap);	// Gltf_Fail with the arguments as a va_list
void	Gltf_ToQuake (const float *g, float *q);								// glTF axes -> Quake axes
int		Gltf_KpBool (const cgltf_extras *x, int k, int *out);					// extras.kingpin.KEY (k: GK_*): 1 found, 0 absent, -1 not a boolean
int		Gltf_KpString (const cgltf_extras *x, int k, char *out, int size);	// 1 found, 0 absent, -1 not a string (or too long)
const cgltf_accessor	*Gltf_PrimUv (const cgltf_primitive *p);			// the TEXCOORD set the primitive's material samples (NULL: none)
int		Gltf_PrimMaterial (const cgltf_data *data, const cgltf_primitive *p);	// 1 + the index of the primitive's material in the file, 0 for none
int		Gltf_PrimSubobject (const cgltf_data *data, const cgltf_primitive *p, int *obj);	// 1 and *obj: the number the primitive or its material gives; 0 (*obj 0): none
void	Gltf_Materials (rm_arena_t *arena, rmodel_t *rm, const cgltf_data *data, const byte *glb, int len);	// rm->materials from the file

// what the pbr rules need to know of the vertices and triangles (rmodel_t.bad_normals, zero_uv_tris)
void	Gltf_NoteNormal (const float *n, int v, int *count, char *msg, int size);
int		Gltf_ZeroUvTri (const cgltf_primitive *p, const cgltf_size *ix);

// tangents (models whose materials have a normalTexture)
int		Gltf_NeedTangents (const cgltf_node *const *dnl, int ndn);
int		Gltf_TangentAttrOk (const cgltf_accessor *ta, const cgltf_accessor *pa, char *msg, int size);
int		Gltf_TangentValueOk (const float *t, int v, char *msg, int size);
int		Gltf_NodeTangents (const float *pos, const float *nrm, const float *uv, const float *given, int n, const int *tris, int ntri,
	float **vt, int **src, int *corner, char *msg, int size);
void	Gltf_TangentToQuake (const float *t, const float *M3, int detneg, float *out);
void	Gltf_FreeCorners (int **pc, int nparts);

// what RM_LoadGltf hands the skeletal loader: its own arguments and the parsed file's drawn mesh nodes
typedef struct
{
	rm_arena_t			*arena;
	const char			*name;
	const rmodel_t		*orig;
	const byte			*glb;
	int					len;
	int					verbose;
	rm_error_t			*err;
	const cgltf_data	*data;
	const cgltf_node	*const *dnl;		// the mesh nodes drawn
	int					ndn;
} gltf_load_t;

// gl_rmgltfskin.c: the model of a file with a skinned mesh node; NULL and in->err filled when it is refused
rmodel_t	*Gltf_LoadSkinned (const gltf_load_t *in);

#endif
