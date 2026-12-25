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
// gl_bspx.c: the BSPX lighting lumps (gl_bspx.h)
#include <stdio.h>
#include <string.h>

#include "../game/q_shared.h"
#include "../qcommon/bsplump.h"
#include "gl_bspx.h"

qboolean LGrid_Check (const byte *lump, int length, lgridfacts_t *facts, char *reason, int reasonsize)
{
	snprintf (reason, reasonsize, "not built");
	return false;
}

long long LGrid_Bytes (const lgridfacts_t *facts, int length)
{
	return 0;
}

qboolean LGrid_Build (const byte *lump, int length, const lgridfacts_t *facts, void *mem, lightgrid_t *out)
{
	return false;
}

qboolean LGrid_Sample (const lightgrid_t *grid, const vec3_t p, lgridlight_t *out)
{
	return false;
}
