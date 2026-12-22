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
// gl_bsp.h: the renderer's map decoder (gl_bsp.c). Needs bsplump.h first.
#ifndef GL_BSP_H
#define GL_BSP_H

extern byte	*mod_base;					// the file of the map being loaded

// the items of a lump of the map being loaded; a lump that is not inside the file, not whole or holds more than max
// items (what: of these) refuses the map
void	*Mod_LumpItems (const bsplump_t *l, int max, const char *what, int *count);
// frees the copy Mod_LumpItems made of a lump, if any (a refused load leaves it)
void	Mod_FreeLumpCopy (void);

#endif
