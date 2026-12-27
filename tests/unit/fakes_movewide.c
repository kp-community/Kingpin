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
// the server services server/sv_movewide.c calls, as the tests control them: the extension registry and the memory
// of the zone, maxclients (set by the test, from fakes.c's Cvar_Get), the client slots and the game's entities, and the
// server's step with no movement module loaded
#include <stdlib.h>
#include "fakes.h"
#include "../../server/server.h"
#include "../../qcommon/movelevel.h"

cvar_t			*maxclients;
server_static_t	svs;				// the test points clients at its own slots
game_export_t	*ge;				// the test points it at its own game with its own entities

const char		*fake_ext_name;		// what the last SV_RegisterExtension was given
const void		*fake_ext_table;

void SV_RegisterExtension (const char *name, const void *table)
{
	fake_ext_name = name;
	fake_ext_table = table;
}

void *Z_Malloc (int size)
{
	void	*p = calloc (1, size);

	if (!p)
		abort ();
	return p;
}

void Z_Free (void *ptr)
{
	free (ptr);
}

// the server runs no movement module: its step is the engine's
void Movelevel_ServerStep (pmove_t *pm, pmstep_t *step, pmstate_t *state, int slot)
{
	PM_Step (pm, step);
}
