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
// sv_entdir.c: the direction calls of KP_DRAFT_ENTITY_1 (game/kp_entity.h, whose comments are their rules), and the
// directions they give, kept by entity number with each angle reduced to -180 to 180. SV_LibraryEntity (sv_ext.c)
// checks each call's entity. The KPNP snapshot reads the directions (SV_EntityDirection); a level starts with none
// (SV_EntityDirectionsClear), and an entity the library's frame left not in use loses its own (SV_EntityFrameEnd).

#include "server.h"
#include "sv_entity.h"
#include "../qcommon/entdir.h"

static entdir_t	svd_dirs[MAX_EDICTS];	// by entity number

int32_t KP_EXT_CALL SV_DirectionSet (int32_t entity, float yaw, float pitch)
{
	entdir_t	*d;

	if (!SV_LibraryEntity (entity))
		return KP_ENTITY_BAD_ENTITY;
	if (!isfinite (yaw) || !isfinite (pitch))
		return KP_ENTITY_BAD_VALUE;
	d = &svd_dirs[entity];
	d->set = true;
	d->angles[PITCH] = DirAngleReduced (pitch);
	d->angles[YAW] = DirAngleReduced (yaw);
	return KP_ENTITY_OK;
}

void SV_EntityDirectionDrop (int number)
{
	memset (&svd_dirs[number], 0, sizeof(svd_dirs[number]));
}

int32_t KP_EXT_CALL SV_DirectionClear (int32_t entity)
{
	if (!SV_LibraryEntity (entity))
		return KP_ENTITY_BAD_ENTITY;
	SV_EntityDirectionDrop (entity);
	return KP_ENTITY_OK;
}

void SV_EntityDirectionsClear (void)
{
	memset (svd_dirs, 0, sizeof(svd_dirs));
}

qboolean SV_EntityDirection (int number, float angles[2])
{
	if (number < 0 || number >= MAX_EDICTS || !svd_dirs[number].set)
	{
		angles[0] = angles[1] = 0;
		return false;
	}
	angles[PITCH] = svd_dirs[number].angles[PITCH];
	angles[YAW] = svd_dirs[number].angles[YAW];
	return true;
}
