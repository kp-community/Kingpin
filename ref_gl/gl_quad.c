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
 * gl_quad.c: the quad and triangle queue of the shared GL layer (gl_core.h). It has no ring yet: nothing is queued.
 */
#include "gl_local.h"
#include "gl_core.h"

glqvert_t *GLQ_Quads (const glqstate_t *st, int quads)
{
	return NULL;
}

glqvert_t *GLQ_Tris (const glqstate_t *st, int tris)
{
	return NULL;
}

void GLQ_Flush (void)
{
}

int GLQ_MaxQuads (void)
{
	return 0;
}

void GLQ_Shutdown (void)
{
}
