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

#define	MD3_IDENT		(('3' << 24) + ('P' << 16) + ('D' << 8) + 'I')
#define	MD3_VERSION		15
#define	MD3_HEADER		108		// the file's header, and each surface's
#define	MD3_SHADER		68		// a shader: its name (64 bytes) and an index
#define	MD3_NAME		64
#define	MD3_MAX_SURFACES	256		// the renderer's limits (ref_gl/gl_rmmd3.c)
#define	MD3_MAX_SHADERS		256

_Static_assert (MD3_NAME <= MAX_QPATH, "a shader name fits a name of the list");

static int CL_Md3Int (const byte *p)
{
	int		v;

	memcpy (&v, p, sizeof(v));
	return LittleLong (v);
}

// [ofs, ofs + count * size) lies inside [0, end)
static qboolean CL_Md3Span (int end, int ofs, int count, int size)
{
	return ofs >= 0 && count >= 0 && (int64_t)ofs + (int64_t)count * size <= end;
}

// the image file a shader names, as the renderer reads it: a .tga when its last part has no type; false when it does not fit
static qboolean CL_Md3File (const char *name, char file[MAX_QPATH])
{
	const char	*last = strrchr (name, '/');
	int			made = snprintf (file, MAX_QPATH, "%s%s", name, strchr (last ? last : name, '.') ? "" : ".tga");

	return made >= 0 && made < MAX_QPATH;
}

// adds the surface's image file to names; false for a damaged shader list, a name too long, or one name too many
static qboolean CL_Md3Surface (const byte *surf, int size, char names[][MAX_QPATH], int max, int *num)
{
	int			nshaders = CL_Md3Int (surf + 76), ofs = CL_Md3Int (surf + 92), i;
	const char	*name;
	char		file[MAX_QPATH];

	if (nshaders < 0 || nshaders > MD3_MAX_SHADERS)
		return false;
	if (!nshaders)
		return true;
	if (ofs < MD3_HEADER || !CL_Md3Span (size, ofs, nshaders, MD3_SHADER))
		return false;
	for (i = 0; i < nshaders; i++)
		if (!memchr (surf + ofs + i * MD3_SHADER, 0, MD3_NAME))
			return false;
	name = (const char *)surf + ofs;
	if (!name[0])
		return true;
	if (!CL_Md3File (name, file))
		return false;
	for (i = 0; i < *num; i++)
		if (!strcmp (names[i], file))
			return true;
	if (*num == max)
		return false;
	strcpy (names[(*num)++], file);
	return true;
}

int CL_Md3SkinNames (const byte *buf, int len, char names[][MAX_QPATH], int max)
{
	int		nsurf, ofs, end, size, s, num = 0;

	if (len < MD3_HEADER || CL_Md3Int (buf) != MD3_IDENT || CL_Md3Int (buf + 4) != MD3_VERSION)
		return 0;
	nsurf = CL_Md3Int (buf + 84);
	ofs = CL_Md3Int (buf + 100);
	end = CL_Md3Int (buf + 104);
	if (nsurf < 1 || nsurf > MD3_MAX_SURFACES || end < MD3_HEADER || end > len)
		return 0;
	for (s = 0; s < nsurf; s++)
	{
		if (!CL_Md3Span (end, ofs, 1, MD3_HEADER) || CL_Md3Int (buf + ofs) != MD3_IDENT)
			return 0;
		size = CL_Md3Int (buf + ofs + 104);
		if (size < MD3_HEADER || !CL_Md3Span (end, ofs, 1, size)
			|| !CL_Md3Surface (buf + ofs, size, names, max, &num))
			return 0;
		ofs += size;
	}
	return num;
}
