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
// server's step with no movement module loaded, with the movement watch's test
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

#define FAKE_WATCH_BOTTOM	-99		// the bottom of the watch's test box (as test_movewide.c's)

static movewatch_player_t	fake_who_copy;
const movewatch_player_t	*fake_who;			// the player the last Movelevel_ServerStep was given (a copy; NULL: none)

// the server runs no movement module, so its step is the engine's. For a watched player it then tests a box where the
// step ended, through who's trace as the movement watch does; the box's bottom is at FAKE_WATCH_BOTTOM
void Movelevel_ServerStep (pmove_t *pm, pmstep_t *step, pmstate_t *state, const movewatch_player_t *who)
{
	vec3_t	origin, mins = { -16, -16, FAKE_WATCH_BOTTOM }, maxs = { 16, 16, 32 };
	int		i;

	PM_Step (pm, step);
	fake_who = NULL;
	if (!who)
		return;
	fake_who_copy = *who;
	fake_who = &fake_who_copy;
	for (i = 0; i < 3; i++)
		origin[i] = step->wide->origin[i] * 0.125f;
	who->trace (origin, mins, maxs, origin);
}

// the player of slot cl, as the server names it to the movement watch
void SV_WatchWho (client_t *cl, movewatch_player_t *who)
{
	memset (who, 0, sizeof(*who));
	who->slot = (int)(cl - svs.clients);
}
