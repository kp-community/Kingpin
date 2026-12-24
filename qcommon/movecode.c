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
// movecode.c: a movement module's instance and one movement step run in it (movecode.h)
#include "qcommon.h"
#include "movecode.h"

movecode_t *Movecode_Open (const byte *data, int length, char *why, int whysize)
{
	snprintf (why, whysize, "movement modules are not built");
	return NULL;
}

void Movecode_Close (movecode_t *m)
{
}

qboolean Movecode_Run (movecode_t *m, pmove_t *pm, pmstep_t *step, char *why, int whysize)
{
	snprintf (why, whysize, "movement modules are not built");
	return false;
}
