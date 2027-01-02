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
// sv_hud.c: the extension KP_DRAFT_HUD_1 (game/kp_hud.h): the HUD elements a game library puts on a player's screen,
// and the level's stat bindings.
//
// sv_kpnphud.c keeps each KPNP client's set of elements (SV_ClientHudSet) and sends the client what changed; the
// bindings are kept here and sent as a KPNP table (sv_kpnpsnap.c). Each call tests its arguments in the header's
// order before it changes anything. No call ends in the error routine: every failure is a status.

#include "server.h"
#include "../qcommon/hudstat.h"
#include "../qcommon/movelevel.h"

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

// the level's bindings by number (size 0: none), emptied at the first use in a new level
static kp_hud_binding_t	svh_bindings[KP_HUD_BINDINGS];
static int				svh_bindings_lev;

static kp_hud_binding_t *SVH_Bindings (void)
{
	if (svh_bindings_lev != sv.lev)
	{
		memset (svh_bindings, 0, sizeof(svh_bindings));
		svh_bindings_lev = sv.lev;
	}
	return svh_bindings;
}

// whether this level's KPNP clients get bindings: the level was declared with the table, or is not declared yet and
// its tables have room for it
static qboolean SVH_BindingsSent (void)
{
	const int	declared = SV_KpnpHudTableDeclared ();

	return declared > 0 || (declared < 0 && SV_HudBindingEntries () > 0);
}

// copies the library's record into *b: the members within both its size and the server's, the rest zero. False when
// it is too short or breaks a rule that needs no movement module
static qboolean SVH_BindingRecord (const kp_hud_binding_t *record, kp_hud_binding_t *b)
{
	if (record->size < KP_HUD_BINDING_SIZE_MIN)
		return false;
	memset (b, 0, sizeof(*b));
	memcpy (b, record, SV_RecordBytes (record->size, sizeof(*b)));
	b->size = (int32_t)sizeof(*b);
	return HudStat_BindingRule (b, SV_TableSize (RT_IMAGES));
}

// the status of b's source against the server's movement module: OK for SPEED, which needs none
static int SVH_BindingModule (const kp_hud_binding_t *b)
{
	int		values, words, floats;

	if (b->source == KP_HUD_BIND_SOURCE_SPEED)
		return KP_HUD_OK;
	if (!Movelevel_ServerRecords (&values, &words))
		return KP_HUD_NO_MODULE;
	floats = Movelevel_ServerStateFloats ();
	if (!Movelevel_ServerRuns (b->mode))
		return KP_HUD_BAD_VALUE;
	if (b->index >= (b->source == KP_HUD_BIND_SOURCE_RECORD_FLOAT ? floats : words - floats))
		return KP_HUD_BAD_VALUE;
	return KP_HUD_OK;
}

// whether a binding other than number binding has b's stat and mode
static qboolean SVH_BindingTaken (const kp_hud_binding_t *b, int binding)
{
	const kp_hud_binding_t	*held = SVH_Bindings ();
	int						i;

	for (i = 0; i < KP_HUD_BINDINGS; i++)
		if (i != binding && held[i].size && held[i].stat == b->stat && held[i].mode == b->mode)
			return true;
	return false;
}

_Static_assert (sizeof(kp_hud_binding_t) == KP_HUD_BINDING_SIZE_MIN, "SVH_BindingSame compares every member");

// whether a and b are the same binding, member by member (a stored record's floats are finite, so == compares them)
static qboolean SVH_BindingSame (const kp_hud_binding_t *a, const kp_hud_binding_t *b)
{
	return a->size == b->size && a->stat == b->stat && a->mode == b->mode && a->source == b->source
		&& a->index == b->index && a->kind == b->kind && a->factor == b->factor && a->base == b->base
		&& a->levels == b->levels && a->limit == b->limit && a->hold == b->hold;
}

// binding number binding becomes *record (NULL: none). Only OK changes it, and only a changed binding is sent
static int32_t KP_EXT_CALL SVH_Bind (int32_t binding, const kp_hud_binding_t *record)
{
	kp_hud_binding_t	b, *held = SVH_Bindings ();
	int					status;

	if (binding < 0 || binding >= KP_HUD_BINDINGS)
		return KP_HUD_BAD_VALUE;
	memset (&b, 0, sizeof(b));
	if (record && !SVH_BindingRecord (record, &b))
		return KP_HUD_BAD_VALUE;
	if (!SVH_BindingsSent ())
		return KP_HUD_NOT_SHOWN;
	status = record ? SVH_BindingModule (&b) : KP_HUD_OK;
	if (status != KP_HUD_OK)
		return status;
	if (record && SVH_BindingTaken (&b, binding))
		return KP_HUD_BAD_VALUE;
	if (!SVH_BindingSame (&held[binding], &b))
	{
		held[binding] = b;
		SV_KpnpHudBinding (binding);
	}
	return KP_HUD_OK;
}

static const kp_hud_draft1_t	svh_table =
{
	sizeof (kp_hud_draft1_t),
	SVH_Shown, SVH_Set, SVH_Text, SVH_Value, SVH_Remove, SVH_Clear, SVH_Bind
};

void SV_HudRegister (void)
{
	SV_RegisterExtension (KP_HUD_DRAFT1, &svh_table);
}

qboolean SV_HudUsed (void)
{
	return SV_ExtensionRequested (KP_HUD_DRAFT1);
}

qboolean SV_HudBinding (int binding, kp_hud_binding_t *record)
{
	const kp_hud_binding_t	*held = SVH_Bindings ();

	if (binding < 0 || binding >= KP_HUD_BINDINGS || !held[binding].size)
		return false;
	*record = held[binding];
	return true;
}

int SV_HudBindingEntries (void)
{
	return (SV_HudUsed () && SV_TablesFit (NULL, (int64_t)SV_PartLayoutEntries () + SV_EntityLightEntries (),
		SV_PartLayoutTableBytes () + SV_EntityLightTableBytes ())) ? KP_HUD_BINDINGS : 0;
}

void SV_HudTableReserve (int64_t *entries, int64_t *bytes)
{
	const qboolean	used = SV_HudUsed ();

	*entries = used ? KP_HUD_BINDINGS : 0;
	*bytes = used ? (int64_t)KP_HUD_BINDINGS * HUDSTAT_TEXT_LONGEST : 0;
}
