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
// sv_partlayout.c: the layout calls of KP_DRAFT_ENTITY_1 (game/kp_entity.h, whose comments are their rules), and what
// they give: the level's layouts by number (groups as qcommon/partlayout.h's record, checked by its rule) and each
// entity's layout number. A level starts with none, layouts are defined only until its SpawnEntities returns, and an
// entity no longer in use loses its number after the library's frame.

#include "server.h"
#include "sv_entity.h"

static partlayout_t	spl_layouts[PL_TABLE_ENTRIES];	// by layout number; 0 is never set
static byte			spl_entity[MAX_EDICTS];			// each entity's layout number, 0 for none
static int			spl_level;						// the serial (sv.lev) of the level they are kept for
static qboolean		spl_spawning;					// LayoutDefine's window: the level's SpawnEntities

// whether the layouts kept are the running level's. A new level's server clears sv.lev before its Begin, so its tables,
// sized before then, see none of the last level's layouts
static qboolean SPL_ThisLevel (void)
{
	return spl_level == sv.lev;
}

// what KP_part_layouts would take if layout held count groups and the other layouts stayed as they are: its entries
// (one more than the highest layout set, 0 for none) and its values' bytes (PL_GROUP_TEXT a group). Layout 0 measures
// the table as it is
static void SPL_TableNeed (int layout, int count, int64_t *entries, int64_t *bytes)
{
	int		l, n;

	*entries = *bytes = 0;
	for (l = 1; l <= PL_MAX_LAYOUTS; l++)
	{
		n = l == layout ? count : spl_layouts[l].count;
		if (!n)
			continue;
		*entries = l + 1;
		*bytes += (int64_t)n * PL_GROUP_TEXT;
	}
}

// a group as the library gave it, in the engine's record, field by field
static void SPL_GameGroup (const kp_entity_layout_group_t *in, partgroup_t *out)
{
	out->parts = in->parts;
	out->turn = in->turn;
	out->yaw_factor = in->yaw_factor;
	out->pitch_factor = in->pitch_factor;
	out->yaw_min = in->yaw_min;
	out->yaw_max = in->yaw_max;
	out->pitch_min = in->pitch_min;
	out->pitch_max = in->pitch_max;
	VectorCopy (in->pivot, out->pivot);
	VectorCopy (in->offset, out->offset);
	out->frame_rule = in->frame_rule;
	out->frame = in->frame;
}

int32_t KP_EXT_CALL SV_LayoutDefine (int32_t layout, const kp_entity_layout_group_t *groups, int32_t count)
{
	partgroup_t	in[PL_MAX_GROUPS];
	int64_t		entries, bytes;
	int			i;

	if (!spl_spawning)
		return KP_ENTITY_BAD_TIME;
	if (layout < 1 || layout > PL_MAX_LAYOUTS)
		return KP_ENTITY_BAD_LAYOUT;
	if (count < 0 || count > PL_MAX_GROUPS || (count > 0 && !groups))
		return KP_ENTITY_BAD_VALUE;
	if (count > 0)
	{
		for (i = 0; i < count; i++)
			SPL_GameGroup (&groups[i], &in[i]);
		if (!PL_GroupsValid (in, count))
			return KP_ENTITY_BAD_VALUE;
		SPL_TableNeed (layout, count, &entries, &bytes);
		if (!SV_TablesFit (NULL, entries + SV_EntityLightEntries (), bytes + SV_EntityLightTableBytes ()))
			return KP_ENTITY_NO_ROOM;
	}
	memset (&spl_layouts[layout], 0, sizeof(spl_layouts[layout]));
	memcpy (spl_layouts[layout].groups, in, (size_t)count * sizeof(in[0]));
	spl_layouts[layout].count = count;
	return KP_ENTITY_OK;
}

int32_t KP_EXT_CALL SV_LayoutSet (int32_t entity, int32_t layout)
{
	if (!SV_LibraryEntity (entity))
		return KP_ENTITY_BAD_ENTITY;
	if (layout < 0 || layout > PL_MAX_LAYOUTS)
		return KP_ENTITY_BAD_LAYOUT;
	spl_entity[entity] = (byte)layout;
	return KP_ENTITY_OK;
}

void SV_PartLayoutBegin (void)
{
	memset (spl_layouts, 0, sizeof(spl_layouts));
	memset (spl_entity, 0, sizeof(spl_entity));
	spl_level = sv.lev;
	spl_spawning = true;
}

void SV_PartLayoutSpawned (void)
{
	spl_spawning = false;
}

void SV_PartLayoutShutdown (void)
{
	memset (spl_layouts, 0, sizeof(spl_layouts));
	memset (spl_entity, 0, sizeof(spl_entity));
	spl_level = 0;
	spl_spawning = false;
}

void SV_PartLayoutNumbersClear (void)
{
	memset (spl_entity, 0, sizeof(spl_entity));
}

void SV_EntityPartLayoutDrop (int number)
{
	spl_entity[number] = 0;
}

const partgroup_t *SV_PartLayout (int layout, int *count)
{
	if (layout < 1 || layout > PL_MAX_LAYOUTS || !SPL_ThisLevel () || !spl_layouts[layout].count)
	{
		*count = 0;
		return NULL;
	}
	*count = spl_layouts[layout].count;
	return spl_layouts[layout].groups;
}

// 0 also outside the level the layouts were set for (SPL_ThisLevel)
int SV_PartLayoutEntries (void)
{
	int64_t	entries, bytes;

	if (!SPL_ThisLevel ())
		return 0;
	SPL_TableNeed (0, 0, &entries, &bytes);
	return (int)entries;
}

// 0 also outside the level the layouts were set for (SPL_ThisLevel)
int64_t SV_PartLayoutTableBytes (void)
{
	int64_t	entries, bytes;

	if (!SPL_ThisLevel ())
		return 0;
	SPL_TableNeed (0, 0, &entries, &bytes);
	return bytes;
}

int SV_EntityPartLayout (int number)
{
	if (number < 0 || number >= MAX_EDICTS || !SPL_ThisLevel ())
		return 0;
	return spl_entity[number];
}
