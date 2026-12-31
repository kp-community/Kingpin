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
// the services server/sv_partlayout.c calls that a test sets: the level's KPNP table budget (SV_TablesFit, whose own
// test is unit.widetables), answering what the test set and keeping what it was asked, and the lights' table, whose
// entries and bytes the budget counts with the layouts'
#include "fakes.h"
#include "../../server/server.h"

qboolean	fake_tables_fit = true;		// what SV_TablesFit answers
int			fake_fit_calls;				// the calls to it
qboolean	fake_fit_sizes;				// the last call's sizes were not NULL
int64_t		fake_fit_entries;			// the last call's extra_entries and extra_bytes
int64_t		fake_fit_bytes;
int			fake_light_entries;			// what SV_EntityLightEntries answers
int64_t		fake_light_bytes;			// what SV_EntityLightTableBytes answers

qboolean SV_TablesFit (const int sizes[RT_NUM], int64_t extra_entries, int64_t extra_bytes)
{
	fake_fit_calls++;
	fake_fit_sizes = sizes != NULL;
	fake_fit_entries = extra_entries;
	fake_fit_bytes = extra_bytes;
	return fake_tables_fit;
}

int SV_EntityLightEntries (void)
{
	return fake_light_entries;
}

int64_t SV_EntityLightTableBytes (void)
{
	return fake_light_bytes;
}
