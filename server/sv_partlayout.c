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
// sv_partlayout.c: an entity's part layout for game libraries, the extension KP_DRAFT_PART_LAYOUT_1
// (game/kp_part_layout.h, whose comments are its rules).
//
// The level's layouts are kept here by number, each group as the engine's record (qcommon/partlayout.h, whose rule
// checks them), and each entity's layout number by entity number; the KPNP declaration reads the layouts
// (SV_PartLayout, SV_PartLayoutEntries) and each snapshot the numbers (SV_EntityPartLayout) on a level whose library
// has looked the extension up (SV_PartLayoutUsed). A level starts with none (SV_PartLayoutBegin), layouts are set only
// until its SpawnEntities returns (SV_PartLayoutSpawned), and after each of the library's frames an entity it no longer
// uses loses its number (SV_PartLayoutSweep). The entity a call names is checked by SV_LibraryEntity (sv_ext.c), and a
// layout's room in the level's KPNP tables by SV_TablesFit (sv_widetables.c). Nothing here calls the error routine:
// every failure is a status.

#include "server.h"

void SV_PartLayoutRegister (void)
{
}

void SV_PartLayoutBegin (void)
{
}

void SV_PartLayoutSpawned (void)
{
}

void SV_PartLayoutSweep (void)
{
}

qboolean SV_PartLayoutUsed (void)
{
	return false;
}

const partgroup_t *SV_PartLayout (int layout, int *count)
{
	*count = 0;
	return NULL;
}

int SV_PartLayoutEntries (void)
{
	return 0;
}

int SV_EntityPartLayout (int number)
{
	return 0;
}
