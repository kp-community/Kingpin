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
// (fakes_tablesfit.c): the part layouts' table, whose entries and bytes the budget counts with the lights', and zone
// memory, counting the blocks held
#include "fakes.h"
#include "../../server/server.h"

int			fake_layout_entries;		// what SV_PartLayoutEntries answers
int64_t		fake_layout_bytes;			// what SV_PartLayoutTableBytes answers
int			fake_zone_blocks;			// the blocks Z_Malloc gave that Z_Free has not taken back

int SV_PartLayoutEntries (void)
{
	return fake_layout_entries;
}

int64_t SV_PartLayoutTableBytes (void)
{
	return fake_layout_bytes;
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
