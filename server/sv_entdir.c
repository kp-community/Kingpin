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
// sv_entdir.c: an entity's direction for game libraries, the extension KP_DRAFT_ENTITY_DIRECTION_1
// (game/kp_entity_direction.h, whose comments are its rules).
//
// The directions are kept here by entity number; the KPNP snapshot reads them (SV_EntityDirection) on a level whose
// library has looked the extension up (SV_EntityDirectionUsed). Nothing here calls the error routine: every failure is
// a status.

#include "server.h"
#include "../game/kp_entity_direction.h"

// a stub until the extension's behaviour is written: every call is refused and no entity has a direction

static int32_t KP_EXT_CALL ED_Set (int32_t entity, float yaw, float pitch)
{
	return KP_ENTITY_DIRECTION_BAD_ENTITY;
}

static int32_t KP_EXT_CALL ED_Clear (int32_t entity)
{
	return KP_ENTITY_DIRECTION_BAD_ENTITY;
}

static const kp_entity_direction_draft1_t	ed_table = { ED_Set, ED_Clear };

/*
===============
SV_EntityDirectionRegister
===============
*/
void SV_EntityDirectionRegister (void)
{
	SV_RegisterExtension (KP_ENTITY_DIRECTION_DRAFT1, &ed_table);
}

void SV_EntityDirectionBegin (void)
{
}

void SV_EntityDirectionSweep (void)
{
}

qboolean SV_EntityDirectionUsed (void)
{
	return false;
}

qboolean SV_EntityDirection (int number, float angles[2])
{
	angles[0] = angles[1] = 0;
	return false;
}
