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
// the services server/sv_partlayout.c calls that a test sets, besides the table budget (fakes_tablesfit.c): the
// lights' table, whose entries and bytes the budget counts with the layouts'
#include "fakes.h"
#include "../../server/server.h"

int			fake_light_entries;			// what SV_EntityLightEntries answers
int64_t		fake_light_bytes;			// what SV_EntityLightTableBytes answers

int SV_EntityLightEntries (void)
{
	return fake_light_entries;
}

int64_t SV_EntityLightTableBytes (void)
{
	return fake_light_bytes;
}
