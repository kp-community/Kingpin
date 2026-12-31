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
// the server's own services server/sv_entlight.c calls, as a test sets them: the level's KPNP table budget
// (SV_TablesFit, whose own test is unit.widetables) and the part layouts' table, whose entries and bytes the budget
// counts with the lights'
#include "fakes.h"
#include "../../server/server.h"

qboolean	fake_tables_fit = true;		// what SV_TablesFit answers
int64_t		fake_fit_entries;			// the last call's extra_entries and extra_bytes
int64_t		fake_fit_bytes;
int			fake_layout_entries;		// what SV_PartLayoutEntries answers
int64_t		fake_layout_bytes;			// what SV_PartLayoutTableBytes answers

qboolean SV_TablesFit (const int sizes[RT_NUM], int64_t extra_entries, int64_t extra_bytes)
{
	fake_fit_entries = extra_entries;
	fake_fit_bytes = extra_bytes;
	return fake_tables_fit;
}

int SV_PartLayoutEntries (void)
{
	return fake_layout_entries;
}

int64_t SV_PartLayoutTableBytes (void)
{
	return fake_layout_bytes;
}
