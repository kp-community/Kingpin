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
// gltf.c: the glTF replacement loader on a file (kploader's `gltf` and `gltffn` loaders)
#ifndef GLTF_H
#define GLTF_H

#include <stdio.h>

// RM_LoadGltf as the engine calls it: model_name is the original's game path; orig_file is the original model's file
void Gltf_Case (FILE *results, const char *name, const char *model_name, const unsigned char *glb, int glblen,
	const unsigned char *orig_file, int orig_len, int verbose);
// RM_GltfOrigin on the file: the frame count and sub-object count of the original it makes
void Gltf_Origin (FILE *results, const char *name, const char *model_name, const unsigned char *glb, int glblen);
// Skel_ParseMapping ("mapping"), Gltf_NameSubobject ("subobject") or Gltf_EmitterNodeNumber ("emitter") on the text
void Gltf_Functions (FILE *results, const char *name, const char *fn, const char *text);

#endif
