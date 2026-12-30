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
// sv_entdir.c: the direction calls of the entity extension KP_DRAFT_ENTITY_1 (game/kp_entity.h, whose comments are
// their rules), and the directions they give, kept by entity number with each angle reduced to -180 to 180. The KPNP
// snapshot reads them (SV_EntityDirection); a level starts with none (SV_EntityDirectionBegin), and after each of the
// library's frames an entity it no longer uses loses its own (SV_EntityDirectionSweep). Every failure is a status.

#include "server.h"
#include "sv_entity.h"

typedef struct
{
	qboolean	set;			// the entity has a direction
	float		angles[2];		// [PITCH] and [YAW], degrees from -180 to 180
} svdir_t;

static svdir_t	ed_dirs[MAX_EDICTS];	// by entity number
static int		ed_count;				// the entities that have one

// whether entity is one the library may give a direction: from 1 to its num_edicts - 1, below MAX_EDICTS, in use
static qboolean ED_Entity (int32_t entity)
{
	if (!ge || !ge->edicts || entity < 1 || entity >= ge->num_edicts || entity >= MAX_EDICTS)
		return false;
	return EDICT_NUM (entity)->inuse;
}

// a finite angle reduced to -180 up to, not including, 180
static float ED_Reduced (float angle)
{
	angle = fmodf (angle, 360);
	if (angle >= 180)
		angle -= 360;
	else if (angle < -180)
		angle += 360;
	return angle;
}

int32_t KP_EXT_CALL SV_DirectionSet (int32_t entity, float yaw, float pitch)
{
	svdir_t	*d;

	if (!ED_Entity (entity))
		return KP_ENTITY_BAD_ENTITY;
	if (!isfinite (yaw) || !isfinite (pitch))
		return KP_ENTITY_BAD_VALUE;
	d = &ed_dirs[entity];
	if (!d->set)
		ed_count++;
	d->set = true;
	d->angles[PITCH] = ED_Reduced (pitch);
	d->angles[YAW] = ED_Reduced (yaw);
	return KP_ENTITY_OK;
}

static void ED_Drop (int entity)
{
	if (!ed_dirs[entity].set)
		return;
	memset (&ed_dirs[entity], 0, sizeof(ed_dirs[entity]));
	ed_count--;
}

int32_t KP_EXT_CALL SV_DirectionClear (int32_t entity)
{
	if (!ED_Entity (entity))
		return KP_ENTITY_BAD_ENTITY;
	ED_Drop (entity);
	return KP_ENTITY_OK;
}

void SV_EntityDirectionBegin (void)
{
	memset (ed_dirs, 0, sizeof(ed_dirs));
	ed_count = 0;
}

void SV_EntityDirectionSweep (void)
{
	int		e, end;

	if (!ed_count || !ge || !ge->edicts)
		return;
	end = ge->num_edicts < MAX_EDICTS ? ge->num_edicts : MAX_EDICTS;
	for (e = 1; e < end; e++)
		if (ed_dirs[e].set && !EDICT_NUM (e)->inuse)
			ED_Drop (e);
}

qboolean SV_EntityDirection (int number, float angles[2])
{
	if (number < 0 || number >= MAX_EDICTS || !ed_dirs[number].set)
	{
		angles[0] = angles[1] = 0;
		return false;
	}
	angles[PITCH] = ed_dirs[number].angles[PITCH];
	angles[YAW] = ed_dirs[number].angles[YAW];
	return true;
}
