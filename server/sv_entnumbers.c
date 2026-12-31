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
// sv_entnumbers.c: the numbers entities carry for the entity extension's numbered stores (sv_partlayout.c's layouts,
// sv_entlight.c's lights), kept for one level and set by LayoutSet and LightSet (game/kp_entity.h).

#include "server.h"
#include "../game/kp_entity.h"

void SV_EntNumbersBegin (sventnumbers_t *n)
{
	memset (n->entity, 0, sizeof(n->entity));
	n->level = sv.lev;
	n->spawning = true;
}

void SV_EntNumbersShutdown (sventnumbers_t *n)
{
	memset (n->entity, 0, sizeof(n->entity));
	n->level = 0;
	n->spawning = false;
}

// a new level's server clears sv.lev before its Begin, so its tables, sized before then, see none of the last level's
// numbers or stores
qboolean SV_EntNumbersThisLevel (const sventnumbers_t *n)
{
	return n->level == sv.lev;
}

int32_t SV_EntNumberSet (sventnumbers_t *n, int32_t entity, int32_t number, int max, int32_t bad_number)
{
	if (!SV_LibraryEntity (entity))
		return KP_ENTITY_BAD_ENTITY;
	if (number < 0 || number > max)
		return bad_number;
	n->entity[entity] = (byte)number;
	return KP_ENTITY_OK;
}

int SV_EntNumber (const sventnumbers_t *n, int number)
{
	if (number < 0 || number >= MAX_EDICTS || !SV_EntNumbersThisLevel (n))
		return 0;
	return n->entity[number];
}
