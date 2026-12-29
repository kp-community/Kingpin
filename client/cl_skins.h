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
 * cl_skins.h: the skin names an alias model file holds, without the client around it.
 *
 * The client checks the skins of every model the server names, to download the ones it lacks (CL_CheckModelSkins in cl_main.c).
 * CL_ModelSkinTable reads the part of that check that looks at the file: where the table of skin names is and how many names it
 * holds, which is none for a file the client cannot trust. CL_Md3SkinNames reads the image names a Quake III model (.md3)
 * names, for the same check and for a server's list of a level's files.
 *
 * qcommon.h comes first: this header needs its types.
 */
#ifndef CL_SKINS_H
#define CL_SKINS_H

// The skins of an MD2 or MDX file image of len bytes: how many there are, and the offset of the first name (each name is
// MAX_SKINNAME bytes). 0 when the file is shorter than its header, has another ident, holds more than MAX_MD2SKINS skins (the
// renderer loads no more) or its table does not lie inside the file.
int CL_ModelSkinTable (const byte *buf, int len, int *ofs);

#define	CL_MD3_IMAGES	64		// the most images an MD3 names that the renderer loads: it refuses a model that names more

// The image files an MD3 file image of len bytes gives its surfaces (each surface's first shader, which is what the
// renderer draws), as the renderer reads them: a name whose last part has no type is a .tga. Each file once, in the order
// of the surfaces: how many there are, at most max. 0 when the file is shorter than its header, has another ident or
// version, has a surface or shader list that does not lie inside the file or a shader name with no end inside its 64
// bytes, names a file whose name does not fit MAX_QPATH with its .tga, or names more than max images.
int CL_Md3SkinNames (const byte *buf, int len, char names[][MAX_QPATH], int max);

#endif
