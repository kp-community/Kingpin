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
// the services server/sv_widetables.c calls, as the tests control them: the level's state, the extension registry, the
// configuration strings sent to clients, the entries the level's part layouts and lights take
#include <stdlib.h>

#include "fakes.h"
#include "../../server/server.h"

server_t	sv;

const char	*fake_ext_name;		// what the last SV_RegisterExtension was given
const void	*fake_ext_table;

void SV_RegisterExtension (const char *name, const void *table)
{
	fake_ext_name = name;
	fake_ext_table = table;
}

qboolean SV_ExtensionRequested (const char *name)
{
	return fake_ext_name && !strcmp (name, fake_ext_name);
}

int		fake_sent_index;		// the last configuration string SV_SendConfigstring was given, and its value
char	fake_sent_value[MAX_QPATH];

void SV_SendConfigstring (int index, const char *val)
{
	fake_sent_index = index;
	snprintf (fake_sent_value, sizeof(fake_sent_value), "%s", val);
}

int		fake_kpnp_count;		// the entries past the configuration strings SV_KpnpTableEntry was given, and the last one
int		fake_kpnp_table, fake_kpnp_index;

void SV_KpnpTableEntry (restable_t t, int index)
{
	fake_kpnp_count++;
	fake_kpnp_table = t;
	fake_kpnp_index = index;
}

int		fake_layout_entries;	// what SV_PartLayoutEntries answers: the entries the level's part layouts take

int SV_PartLayoutEntries (void)
{
	return fake_layout_entries;
}

int		fake_light_entries;		// what SV_EntityLightEntries answers: the entries the level's lights take

int SV_EntityLightEntries (void)
{
	return fake_light_entries;
}

int64_t	fake_reserve_entries, fake_reserve_bytes;	// what SV_HudTableReserve answers: KP_hud_binding's share

void SV_HudTableReserve (int64_t *entries, int64_t *bytes)
{
	*entries = fake_reserve_entries;
	*bytes = fake_reserve_bytes;
}

// the tables' allocator: the C library's, failing the call after fake_alloc_pass more that succeed (-1: none fails)
int		fake_alloc_pass = -1;

void *SV_LevelRealloc (void *block, size_t bytes)
{
	if (fake_alloc_pass == 0)
		return NULL;
	if (fake_alloc_pass > 0)
		fake_alloc_pass--;
	return realloc (block, bytes);
}
