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
 * cl_skins.c: the skin names an alias model file holds (see cl_skins.h).
 */
#include "../qcommon/qcommon.h"
#include "cl_skins.h"

int CL_ModelSkinTable (const byte *buf, int len, int *ofs)
{
	int		num;

	num = 0;
	*ofs = 0;
	if (len >= (int)sizeof(dmdl_t) && LittleLong (((const dmdl_t *)buf)->ident) == IDALIASHEADER)
	{
		num = LittleLong (((const dmdl_t *)buf)->num_skins);
		*ofs = LittleLong (((const dmdl_t *)buf)->ofs_skins);
	}
	else if (len >= (int)sizeof(dmdx_t) && LittleLong (((const dmdx_t *)buf)->ident) == IDMDXHEADER)
	{
		num = LittleLong (((const dmdx_t *)buf)->num_skins);
		*ofs = LittleLong (((const dmdx_t *)buf)->ofs_skins);
	}
	if (num < 0 || num > MAX_MD2SKINS || *ofs < 0 || *ofs > len - num * MAX_SKINNAME)
		return 0;
	return num;
}
