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
#include "../game/kp_part_layout.h"

// the engine's record and the table's header give the same numbers; the part bits of the model and the attached models
// and the real limits, which are not plain integer constants, are compared by unit.svpartlayout
_Static_assert (PL_MAX_LAYOUTS == KP_PART_LAYOUT_MAX, "the layouts' numbers");
_Static_assert (PL_MAX_GROUPS == KP_PART_LAYOUT_GROUPS, "a layout's groups");
_Static_assert (PL_MAX_FRAME == KP_PART_LAYOUT_MAX_FRAME, "the fixed frames");
_Static_assert (PL_PART_ALL == KP_PART_LAYOUT_ALL, "the part bits");
_Static_assert (PL_TURN_ENTITY == KP_PART_LAYOUT_TURN_ENTITY, "the entity's turn");
_Static_assert (PL_TURN_DIRECTION == KP_PART_LAYOUT_TURN_DIRECTION, "the direction's turn");
_Static_assert (PL_FRAME_ENTITY == KP_PART_LAYOUT_FRAME_ENTITY, "the entity's frame");
_Static_assert (PL_FRAME_FIXED == KP_PART_LAYOUT_FRAME_FIXED, "a fixed frame");

static partlayout_t	pl_layouts[PL_TABLE_ENTRIES];	// by layout number; 0 is never set
static byte			pl_entity[MAX_EDICTS];			// each entity's layout number, 0 for none
static int			pl_carried;						// the entities whose number is not 0
static int			pl_level;						// the serial (sv.lev) of the level they are kept for
static qboolean		pl_spawning;					// SetLayout's window: the level's SpawnEntities

// whether what is kept is the running level's: from its SV_PartLayoutBegin until the next level's server is set up,
// which clears sv (its serial 0 until that level's Begin). So the next level's tables, sized before its Begin, see no
// layout of the last one
static qboolean PL_ThisLevel (void)
{
	return pl_level == sv.lev;
}

// the layouts' table if layout held count groups and the others as they are: its entries (one more than the highest
// layout set, 0 for none) and its values' bytes (PL_GROUP_TEXT a group). Layout 0 asks for the table as it is
static void PL_Need (int layout, int count, int64_t *entries, int64_t *bytes)
{
	int		l, n;

	*entries = *bytes = 0;
	for (l = 1; l <= PL_MAX_LAYOUTS; l++)
	{
		n = l == layout ? count : pl_layouts[l].count;
		if (!n)
			continue;
		*entries = l + 1;
		*bytes += (int64_t)n * PL_GROUP_TEXT;
	}
}

// a group as the library gave it, in the engine's record, field by field
static void PL_GameGroup (const kp_part_group_draft1_t *in, partgroup_t *out)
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

static int32_t KP_EXT_CALL PL_SetLayout (int32_t layout, const kp_part_group_draft1_t *groups, int32_t count)
{
	partgroup_t	in[PL_MAX_GROUPS];
	int64_t		entries, bytes;
	int			i;

	if (!pl_spawning)
		return KP_PART_LAYOUT_NOT_NOW;
	if (layout < 1 || layout > PL_MAX_LAYOUTS)
		return KP_PART_LAYOUT_BAD_LAYOUT;
	if (count < 0 || count > PL_MAX_GROUPS || (count > 0 && !groups))
		return KP_PART_LAYOUT_BAD_VALUE;
	for (i = 0; i < count; i++)
		PL_GameGroup (&groups[i], &in[i]);
	if (count > 0 && !PL_GroupsValid (in, count))
		return KP_PART_LAYOUT_BAD_VALUE;
	if (count > 0)
	{
		PL_Need (layout, count, &entries, &bytes);
		if (!SV_TablesFit (NULL, entries, bytes))
			return KP_PART_LAYOUT_NO_ROOM;
	}
	memset (&pl_layouts[layout], 0, sizeof(pl_layouts[layout]));
	memcpy (pl_layouts[layout].groups, in, (size_t)count * sizeof(in[0]));
	pl_layouts[layout].count = count;
	return KP_PART_LAYOUT_OK;
}

static int32_t KP_EXT_CALL PL_SetEntity (int32_t entity, int32_t layout)
{
	if (!SV_LibraryEntity (entity))
		return KP_PART_LAYOUT_BAD_ENTITY;
	if (layout < 0 || layout > PL_MAX_LAYOUTS)
		return KP_PART_LAYOUT_BAD_LAYOUT;
	pl_carried += (layout != 0) - (pl_entity[entity] != 0);
	pl_entity[entity] = (byte)layout;
	return KP_PART_LAYOUT_OK;
}

static const kp_part_layout_draft1_t	pl_table = { PL_SetLayout, PL_SetEntity };

/*
===============
SV_PartLayoutRegister
===============
*/
void SV_PartLayoutRegister (void)
{
	SV_RegisterExtension (KP_PART_LAYOUT_DRAFT1, &pl_table);
}

// a SpawnEntities that ends in an error leaves the window open only until the next level's Begin
void SV_PartLayoutBegin (void)
{
	memset (pl_layouts, 0, sizeof(pl_layouts));
	memset (pl_entity, 0, sizeof(pl_entity));
	pl_carried = 0;
	pl_level = sv.lev;
	pl_spawning = true;
}

void SV_PartLayoutSpawned (void)
{
	pl_spawning = false;
}

void SV_PartLayoutSweep (void)
{
	int		e, end;

	if (!pl_carried || !ge || !ge->edicts)
		return;
	end = ge->num_edicts < MAX_EDICTS ? ge->num_edicts : MAX_EDICTS;
	for (e = 1; e < end; e++)
		if (pl_entity[e] && !EDICT_NUM (e)->inuse)
		{
			pl_entity[e] = 0;
			pl_carried--;
		}
}

qboolean SV_PartLayoutUsed (void)
{
	return SV_ExtensionRequested (KP_PART_LAYOUT_DRAFT1);
}

const partgroup_t *SV_PartLayout (int layout, int *count)
{
	if (layout < 1 || layout > PL_MAX_LAYOUTS || !PL_ThisLevel () || !pl_layouts[layout].count)
	{
		*count = 0;
		return NULL;
	}
	*count = pl_layouts[layout].count;
	return pl_layouts[layout].groups;
}

// 0 also outside the level the layouts were set for (PL_ThisLevel)
int SV_PartLayoutEntries (void)
{
	int64_t	entries, bytes;

	if (!PL_ThisLevel ())
		return 0;
	PL_Need (0, 0, &entries, &bytes);
	return (int)entries;
}

int SV_EntityPartLayout (int number)
{
	if (number < 0 || number >= MAX_EDICTS || !PL_ThisLevel ())
		return 0;
	return pl_entity[number];
}
