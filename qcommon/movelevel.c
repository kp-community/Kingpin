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
// movelevel.c: which player movement each side runs (movelevel.h)
#include "qcommon.h"
#include "movelevel.h"

pmovefn_t Movelevel_ServerStart (const char *path)
{
	return Pmove;
}

void Movelevel_ServerStop (void)
{
}

void Movelevel_Server (pmove_t *pm)
{
	Pmove (pm);
}

const char *Movelevel_ServerMovement (const byte **id, int *idlen)
{
	*id = NULL;
	*idlen = 0;
	return MOVELEVEL_PMOVE;
}

const byte *Movelevel_ServerFile (int *length, const byte **hash)
{
	*length = 0;
	*hash = NULL;
	return NULL;
}

void Movelevel_ClientLocal (qboolean local)
{
}

qboolean Movelevel_ClientSelect (const char *movement, const byte *id, int idlen, qboolean offered)
{
	return !strcmp (movement, MOVELEVEL_PMOVE);
}

void Movelevel_ClientClear (void)
{
}

pmstepfn_t Movelevel_Client (void)
{
	return PM_Step;
}
