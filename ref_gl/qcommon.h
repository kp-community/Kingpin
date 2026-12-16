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

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

// qcommon.h -- the declarations of the engine's qcommon/qcommon.h that the renderer compiles against

#include "q_shared.h"
#include "qfiles.h"

extern	qboolean		bigendien;

float	frand(void);	// 0 ti 1

#define NUMVERTEXNORMALS	162

_Noreturn void	Sys_Error (char *error, ...) KP_PRINTF (1, 2);
qboolean	Sys_CasePath (char *path, int keep);	// path after its first keep characters: the names on disk, whatever their case (-1: none)
const char	*Sys_HomeDir (void);	// the folder for the player's own files (~/.kingpin), "" when there is none
