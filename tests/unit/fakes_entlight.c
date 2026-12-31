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
// the server's own services server/sv_entlight.c calls, as a test sets them, besides the table budget
// (fakes_tablesfit.c): the part layouts' table, whose entries and bytes the budget counts with the lights'; the level's
// bytes in a client's queue, which the test sets but for the lights' entries; and zone memory, counting the blocks held
#include "fakes.h"
#include "../../server/server.h"

int			fake_layout_entries;		// what SV_PartLayoutEntries answers
int64_t		fake_layout_bytes;			// what SV_PartLayoutTableBytes answers
int64_t		fake_level_bytes;			// the level's declarations but the lights' entries, in SV_KpnpLevelBytes
int			fake_level_calls;			// the calls to it
int			fake_level_light;			// the last call's light and length
int			fake_level_length;
int			fake_zone_blocks;			// the blocks Z_Malloc gave that Z_Free has not taken back

int SV_PartLayoutEntries (void)
{
	return fake_layout_entries;
}

int64_t SV_PartLayoutTableBytes (void)
{
	return fake_layout_bytes;
}

// fake_level_bytes, and each light number's entry with light's at length; the fake frames none of them
int64_t SV_KpnpLevelBytes (int light, int length)
{
	int64_t	bytes = fake_level_bytes;
	int		l;

	fake_level_calls++;
	fake_level_light = light;
	fake_level_length = length;
	for (l = 1; l <= KL_MAX_NUMBER; l++)
		bytes += l == light ? length : SV_EntityLightLength (l);
	return bytes;
}

void *Z_Malloc (int size)
{
	void	*p = calloc (1, size > 0 ? (size_t)size : 1);

	if (!p)
		abort ();
	fake_zone_blocks++;
	return p;
}

void Z_Free (void *ptr)
{
	if (!ptr)
		abort ();	// the engine's Z_Free does not take NULL either
	fake_zone_blocks--;
	free (ptr);
}
