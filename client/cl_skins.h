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
 * holds, which is none for a file the client cannot trust.
 *
 * qcommon.h comes first: this header needs its types.
 */
#ifndef CL_SKINS_H
#define CL_SKINS_H

// The skins of an MD2 or MDX file image of len bytes: how many there are, and the offset of the first name (each name is
// MAX_SKINNAME bytes). 0 when the file is shorter than its header, has another ident, holds more than MAX_MD2SKINS skins (the
// renderer loads no more) or its table does not lie inside the file.
int CL_ModelSkinTable (const byte *buf, int len, int *ofs);

#endif
