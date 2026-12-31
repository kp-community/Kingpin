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
// sv_hud.c: the HUD elements a game library puts on a player's screen, the extension KP_DRAFT_HUD_1 (game/kp_hud.h).
//
// sv_kpnphud.c keeps each KPNP client's set of elements (SV_ClientHudSet) and sends the client what changed. Each
// call here tests its arguments in the header's order, then changes the set (qcommon/hudset.c). No call ends in the
// error routine: every failure is a status.

#include "server.h"

// a slot of element el; one never set reads as empty: no text, and the number 0
static const hudslot_t *SVH_Slot (const hudelem_t *el, int32_t slot)
{
	static const hudslot_t	empty = {0};

	return slot < el->numslots ? &el->slots[slot] : &empty;
}

static int32_t KP_EXT_CALL SVH_Shown (int32_t client, int32_t kind)
{
	int			status;
	hudset_t	*set = SV_ClientHudSet (client, &status);

	if (status == KP_HUD_BAD_CLIENT)
		return status;
	if (kind < KP_HUD_KIND_TEXT || kind > KP_HUD_KIND_NUMBER)
		return KP_HUD_BAD_VALUE;
	return set ? HUD_Shown (set, kind) : status;
}

// reads the members of the library's element that lie within both its size and this server's record, the rest as
// zero, and drops the flag bits this server does not know (game/kp_hud.h)
static int32_t KP_EXT_CALL SVH_Set (int32_t client, int32_t id, const kp_hud_element_t *element)
{
	int					status;
	hudset_t			*set = SV_ClientHudSet (client, &status);
	kp_hud_element_t	e;

	if (status == KP_HUD_BAD_CLIENT)
		return status;
	if (id < 0 || !element || element->size < KP_HUD_ELEMENT_SIZE_MIN)
		return KP_HUD_BAD_VALUE;
	memset (&e, 0, sizeof(e));
	memcpy (&e, element, SV_RecordBytes (element->size, sizeof(e)));	// size is at least KP_HUD_ELEMENT_SIZE_MIN here
	e.size = (int32_t)sizeof(e);
	e.flags &= KP_HUD_FLAGS_ALL;
	if (HUD_ElementRule (&e, SV_TableSize (RT_IMAGES)) != KP_HUD_OK)
		return KP_HUD_BAD_VALUE;
	return set ? HUD_SetElement (set, id, &e) : status;
}

// sets the slot's text and keeps its number; text is read up to its zero, and never past KP_HUD_TEXT_MAX + 1 bytes
static int32_t KP_EXT_CALL SVH_Text (int32_t client, int32_t id, int32_t slot, const char *text)
{
	int				status;
	hudset_t		*set = SV_ClientHudSet (client, &status);
	const char		*end;
	const hudelem_t	*el;
	const hudslot_t	*s;
	qboolean		has_number;

	if (status == KP_HUD_BAD_CLIENT)
		return status;
	end = text ? memchr (text, 0, KP_HUD_TEXT_MAX + 1) : NULL;
	if (id < 0 || slot < 0 || slot >= KP_HUD_SLOTS || !end)
		return KP_HUD_BAD_VALUE;
	if (!set)
		return status;
	el = HUD_Find (set, id);
	if (!el)
		return KP_HUD_NO_ELEMENT;
	s = SVH_Slot (el, slot);
	has_number = s->source != KP_HUD_SOURCE_NUMBER || s->number;
	if (HUD_SlotRule (el->e.kind, slot, true, has_number, s->source, s->number) != KP_HUD_OK)
		return KP_HUD_BAD_VALUE;
	return HUD_SetSlot (set, id, slot, s->source, s->number, text, (size_t)(end - text));
}

// the number the set stores for a value: a clock's frame offset becomes the level's tick. False for an unknown source, a
// stat out of range, or a tick outside 0 to INT32_MAX
static qboolean SVH_StoredNumber (int32_t source, int32_t number, int32_t *stored)
{
	const int64_t	tick = (int64_t)sv.framenum + number;

	*stored = number;
	if (source == KP_HUD_SOURCE_STAT)
		return number >= 0 && number < KP_HUD_STATS;
	if (source != KP_HUD_SOURCE_CLOCK)
		return source == KP_HUD_SOURCE_NUMBER;
	if (tick < 0 || tick > INT32_MAX)
		return false;
	*stored = (int32_t)tick;
	return true;
}

// sets the slot's number and its source and keeps its text
static int32_t KP_EXT_CALL SVH_Value (int32_t client, int32_t id, int32_t slot, int32_t source, int32_t number)
{
	int				status;
	int32_t			stored;
	hudset_t		*set = SV_ClientHudSet (client, &status);
	const hudelem_t	*el;
	const hudslot_t	*s;

	if (status == KP_HUD_BAD_CLIENT)
		return status;
	if (id < 0 || slot < 0 || slot >= KP_HUD_SLOTS || !SVH_StoredNumber (source, number, &stored))
		return KP_HUD_BAD_VALUE;
	if (!set || !(set->room.sources & (1u << source)))
		return KP_HUD_NOT_SHOWN;
	el = HUD_Find (set, id);
	if (!el)
		return KP_HUD_NO_ELEMENT;
	s = SVH_Slot (el, slot);
	if (HUD_SlotRule (el->e.kind, slot, s->len > 0, true, source, stored) != KP_HUD_OK)
		return KP_HUD_BAD_VALUE;
	return HUD_SetSlot (set, id, slot, source, stored, s->text, s->len);
}

static int32_t KP_EXT_CALL SVH_Remove (int32_t client, int32_t id)
{
	int			status;
	hudset_t	*set = SV_ClientHudSet (client, &status);

	if (status == KP_HUD_BAD_CLIENT)
		return status;
	if (id < 0)
		return KP_HUD_BAD_VALUE;
	return set ? HUD_Remove (set, id) : status;
}

static int32_t KP_EXT_CALL SVH_Clear (int32_t client)
{
	int			status;
	hudset_t	*set = SV_ClientHudSet (client, &status);

	if (set)
		HUD_Clear (set);
	return status;
}

static const kp_hud_draft1_t	svh_table =
{
	sizeof (kp_hud_draft1_t),
	SVH_Shown, SVH_Set, SVH_Text, SVH_Value, SVH_Remove, SVH_Clear
};

void SV_HudRegister (void)
{
	SV_RegisterExtension (KP_HUD_DRAFT1, &svh_table);
}

qboolean SV_HudUsed (void)
{
	return SV_ExtensionRequested (KP_HUD_DRAFT1);
}
