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

// the sky's six sides and its window reflection: "env/" + the sky's name + a side + ".tga"
extern const char *const	dl_sky_sides[7];

/*
The files a model can have beside it. The candidates of the renderer's replacement search are copied from it
(ref_gl/gl_rmgltf.c, RM_FindRep: X.glb, X.gltf, X.md3 beside X.mdx or X.md2, each under its format's setting), because
the engine cannot ask the renderer; the sidecars are the frame mapping and animation (X.frames) and the casing file an
eject event needs (X.eject). A .gltf is never downloaded: its buffers and images are other files.
*/
typedef struct
{
	const char	*type;		// ".glb"
	qboolean	model;		// a candidate of the replacement search (else a sidecar)
	qboolean	download;	// a server may send it
	const char	*setting;	// the renderer's setting that turns the format on, NULL for a sidecar
} dl_beside_t;

extern const dl_beside_t	dl_beside[];
extern const int			dl_num_beside;

// the types of the original model a replacement or sidecar stands beside
extern const char *const	dl_original_types[2];	// ".mdx", ".md2"

qboolean	DL_SoundFile (const char *cs, char *out, int size);		// a sound's configuration string as its file: "sound/" + name, a "#" name as the path; false for a per-model ("*") sound and an empty string
qboolean	DL_ImageFile (const char *cs, char *out, int size);		// a picture's configuration string as its file: only a "/" name is a path from the game folder
qboolean	DL_TextureFile (const char *name, char *out, int size);	// a map texture's file: "textures/" + name + ".tga"

int			DL_ReplacementFiles (const char *model, char out[][MAX_QPATH], int max);	// beside an .mdx or .md2: X.glb, X.md3, X.frames, X.eject (the types a server may send), at most max; a name that does not fit is left out
qboolean	DL_ReplacementType (const char *name);	// a type a server may send beside a model (.glb, .md3, .frames, .eject)
qboolean	DL_OriginalOf (const char *replacement, char *out, int size);	// the name beside which a replacement or sidecar stands, without its type: the original is out + a dl_original_types type
qboolean	DL_FormatOn (const char *name);	// the renderer's setting of the name's format is on (r_gltf, r_md3); true for a sidecar
qboolean	DL_PlayerReplacement (const char *model);	// the player has a replacement of their own for model (X.mdx or X.md2): a candidate whose format is on, found by the search, not tied

#endif
