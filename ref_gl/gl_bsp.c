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
*/
// gl_bsp.c: the renderer's map decoder: the lumps of the map file being loaded
#include "gl_local.h"
#include "gl_bsp.h"

byte	*mod_base;

static void		*mod_lumpcopy;			// the map lump being loaded, copied when it does not start on a 4-byte boundary

void Mod_FreeLumpCopy (void)
{
	free (mod_lumpcopy);
	mod_lumpcopy = NULL;
}

/*
=================
Mod_LumpItems

The items of a lump of the map being loaded (bsplump.c reports its facts). A lump that is not inside the file, is not a
whole number of items, or holds more than max items (what: of these) refuses the map. Records (items of more than one
byte) at an offset that is not a multiple of 4, as some community maps have them, are returned in a copy, kept until the
next call or the end of the load.
=================
*/
void *Mod_LumpItems (const bsplump_t *l, int max, const char *what, int *count)
{
	Mod_FreeLumpCopy ();
	if (!l->inside || !l->whole)
		ri.Sys_Error (ERR_DROP, "MOD_LoadBmodel: funny lump size in %s", loadmodel->name);
	*count = l->count;
	if (*count > max)
		ri.Sys_Error (ERR_DROP, "MOD_LoadBmodel: too many %s in %s: %i", what, loadmodel->name, *count);
	if (l->size > 1 && *count && (l->fileofs & 3))
	{
		mod_lumpcopy = malloc (l->filelen);
		if (!mod_lumpcopy)
			ri.Sys_Error (ERR_DROP, "MOD_LoadBmodel: no memory for the %s of %s", what, loadmodel->name);
		memcpy (mod_lumpcopy, mod_base + l->fileofs, l->filelen);
		return mod_lumpcopy;
	}
	return mod_base + l->fileofs;
}
