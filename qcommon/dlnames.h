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
 * dlnames.h: the names of the files a level uses, as both protocols' downloads name them (dlnames.c). The protocol 32
 * client asks for them one by one (CL_RequestNextDownload); a KPNP server lists them in a level's file list. Each
 * function that writes a name writes it whole into out or returns false (0 names): a name is never cut.
 *
 * qcommon.h comes first: this header needs its types.
 */
#ifndef DLNAMES_H
#define DLNAMES_H

// files every game needs that a server does not name (armour and health pictures, player sounds, weapon sounds and
// models), as the community patch asks for them
extern const char *const	dl_fixed_files[];
extern const int			dl_num_fixed;

// the sky's six sides and its window reflection (DL_SkyFile)
extern const char *const	dl_sky_sides[7];

/*
The new model formats a server may send (the renderer's .glb and .md3) and the files beside such a model: the frame
mapping and animation (X.frames) and the casing file an eject event needs (X.eject). They are downloaded only for a new
model: one with no original (X.mdx or X.md2, fs_original_types in qcommon.h) anywhere. A server never sends a
replacement of a model the player has; a .gltf is never sent (its buffers and images are other files).
*/
typedef struct
{
	const char	*type;		// ".glb"
	qboolean	model;		// a model (else a file beside one)
	const char	*setting;	// the renderer's setting that turns the format on, NULL for a file beside a model
} dl_newtype_t;

extern const dl_newtype_t	dl_new_types[];
extern const int			dl_num_new_types;

enum { DL_SIDECARS = 2 };	// the files beside a new model (.frames, .eject): the most DL_SidecarFiles gives

qboolean	DL_HasType (const char *name, const char *type);	// the name's type (from its last '.' after its last '/') is type, in any letter case
qboolean	DL_SoundFile (const char *cs, char *out, int size);		// a sound's configuration string as its file: "sound/" + name, a "#" name as the path; false for a per-model ("*") sound and an empty string
qboolean	DL_ImageFile (const char *cs, char *out, int size);		// a picture's configuration string as its file: only a "/" name is a path from the game folder
qboolean	DL_TextureFile (const char *name, char *out, int size);	// a map texture's file: "textures/" + name + ".tga"
qboolean	DL_SkyFile (const char *sky, int side, char *out, int size);	// a side of the sky's (dl_sky_sides): "env/" + sky + side + ".tga"

int			DL_SidecarFiles (const char *model, char out[DL_SIDECARS][MAX_QPATH]);	// beside a new model (X.glb, X.md3): X.frames and X.eject, each whole (one that does not fit is left out); none beside another name
const dl_newtype_t	*DL_NewModelType (const char *name);	// the row of a new model format or a file beside one (.glb, .md3, .frames, .eject), or NULL
qboolean	DL_ModelStem (const char *name, char *out, int size);	// a new model's or its file's name without its type: its original, if there is one, is out + a fs_original_types type
enum { DL_MODEL_NAMES = 2 };	// the files of a model in one kind: X.mdx and X.md2 (an original), X.glb and X.md3 (a new model)
int			DL_ModelNames (const char *stem, qboolean original, char out[DL_MODEL_NAMES][MAX_QPATH]);	// the model stem's files of that kind (fs_original_types, or dl_new_types' models), those that fit
qboolean	DL_ModelFound (const char *stem, qboolean original);	// the search finds one of DL_ModelNames
qboolean	DL_FormatOn (const char *name);	// the renderer's setting of the name's format is on (r_gltf, r_md3); true for a file beside a model
qboolean	DL_RendererKeeps (const char *name);	// an image the renderer keeps when the files behind names change (the console fonts): a server's copy would outlive its level

#endif
