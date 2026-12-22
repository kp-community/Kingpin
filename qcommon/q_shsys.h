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
// q_shsys.h -- the system functions that the engine and the renderer both have from their platform files (q_shwin.c,
// q_shunix.c). game/q_shared.h comes first: this header needs its types.

#ifndef Q_SHSYS_H
#define Q_SHSYS_H

qboolean	Sys_CasePath (char *path, int keep);	// path after its first keep characters: the names on disk, whatever their case (-1: none)
const char	*Sys_HomeDir (void);	// the folder for the player's own files (~/.kingpin), "" when there is none

#endif
