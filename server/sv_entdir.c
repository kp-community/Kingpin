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
// The directions are kept here by entity number, each angle reduced to -180 to 180; the KPNP snapshot reads them
// (SV_EntityDirection) on a level whose library has looked the extension up (SV_EntityDirectionUsed). A level starts
// with none (SV_EntityDirectionBegin), and after each of the library's frames an entity it no longer uses loses its
// own (SV_EntityDirectionSweep). The library's entities are read through ge->edicts, as the collision extension reads
// them. Nothing here calls the error routine: every failure is a status.

#include "server.h"
#include "../game/kp_entity_direction.h"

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

static int32_t KP_EXT_CALL ED_Set (int32_t entity, float yaw, float pitch)
{
	svdir_t	*d;

	if (!ED_Entity (entity))
		return KP_ENTITY_DIRECTION_BAD_ENTITY;
	if (!isfinite (yaw) || !isfinite (pitch))
		return KP_ENTITY_DIRECTION_BAD_VALUE;
	d = &ed_dirs[entity];
	if (!d->set)
		ed_count++;
	d->set = true;
	d->angles[PITCH] = ED_Reduced (pitch);
	d->angles[YAW] = ED_Reduced (yaw);
	return KP_ENTITY_DIRECTION_OK;
}

static void ED_Drop (int entity)
{
	if (!ed_dirs[entity].set)
		return;
	memset (&ed_dirs[entity], 0, sizeof(ed_dirs[entity]));
	ed_count--;
}

static int32_t KP_EXT_CALL ED_Clear (int32_t entity)
{
	if (!ED_Entity (entity))
		return KP_ENTITY_DIRECTION_BAD_ENTITY;
	ED_Drop (entity);
	return KP_ENTITY_DIRECTION_OK;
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

qboolean SV_EntityDirectionUsed (void)
{
	return SV_ExtensionRequested (KP_ENTITY_DIRECTION_DRAFT1);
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
