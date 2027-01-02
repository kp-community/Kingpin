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
// fakes of what server/sv_hud.c calls: the extension registry, the server's client slots (SV_ClientHudSet) and the set
// (qcommon/hudset.c), which records the calls that change it. test_svhud.c sets what they answer through fakes_hudset.h
#include "fakes.h"
#include "fakes_hudset.h"
#include "../../server/server.h"

server_t			sv;

const char			*fake_hud_name;
const void			*fake_hud_table;
int					fake_hud_client;
hudset_t			fake_hud_set;
const hudelem_t		*fake_hud_element;
int					fake_hud_element_rule;
int					fake_hud_images;
int					fake_hud_slot_rule;
fake_hud_rule_t		fake_hud_rule;
int					fake_hud_answer;
fake_hud_call_t		fake_hud_last;
int					fake_hud_calls;
qboolean			fake_hud_requested;
int					fake_bind_declared;
qboolean			fake_tables_fit;
int					fake_tables_fit_calls;
int64_t				fake_tables_fit_entries;
int					fake_layout_entries;
int					fake_bind_sent;
int					fake_bind_last;
qboolean			fake_hud_module;
int					fake_module_words;
int					fake_module_floats;
unsigned			fake_module_modes;

void Fake_HudReset (void)
{
	static int	level;

	memset (&sv, 0, sizeof(sv));
	sv.lev = ++level;		// a level the store has not seen
	fake_hud_requested = true;
	fake_bind_declared = 1;
	fake_tables_fit = true;
	fake_tables_fit_calls = 0;
	fake_tables_fit_entries = -1;
	fake_layout_entries = 0;
	fake_bind_sent = 0;
	fake_bind_last = -1;
	fake_hud_module = false;
	fake_module_words = 0;
	fake_module_floats = 0;
	fake_module_modes = 0;
	fake_hud_client = KP_HUD_OK;
	memset (&fake_hud_set, 0, sizeof(fake_hud_set));
	fake_hud_set.room.kinds = HUD_ALL_KINDS;
	fake_hud_set.room.sources = HUD_ALL_SOURCES;
	fake_hud_element = NULL;
	fake_hud_element_rule = KP_HUD_OK;
	fake_hud_images = -1;
	fake_hud_slot_rule = KP_HUD_OK;
	memset (&fake_hud_rule, 0, sizeof(fake_hud_rule));
	fake_hud_answer = KP_HUD_OK;
	memset (&fake_hud_last, 0, sizeof(fake_hud_last));
	fake_hud_calls = 0;
}

// ---- the registry and the client slots ----

int SV_TableSize (restable_t t)
{
	return t == RT_IMAGES ? FAKE_HUD_IMAGES : 0;
}

void SV_RegisterExtension (const char *name, const void *table)
{
	fake_hud_name = name;
	fake_hud_table = table;
}

qboolean SV_ExtensionRequested (const char *name)
{
	return fake_hud_requested;
}

hudset_t *SV_ClientHudSet (int client, int *status)
{
	*status = fake_hud_client;
	return fake_hud_client == KP_HUD_OK ? &fake_hud_set : NULL;
}

// ---- the set ----

// a call that changes the set, recorded
static int Fake_Call (const char *name, int32_t id)
{
	memset (&fake_hud_last, 0, sizeof(fake_hud_last));
	fake_hud_last.name = name;
	fake_hud_last.id = id;
	fake_hud_calls++;
	return fake_hud_answer;
}

int HUD_ElementRule (const kp_hud_element_t *e, int images)
{
	fake_hud_images = images;
	return fake_hud_element_rule;
}

int HUD_SlotRule (int kind, int slot, qboolean has_text, qboolean has_number, int source, int32_t number)
{
	fake_hud_rule.kind = kind;
	fake_hud_rule.slot = slot;
	fake_hud_rule.has_text = has_text;
	fake_hud_rule.has_number = has_number;
	fake_hud_rule.source = source;
	fake_hud_rule.number = number;
	return fake_hud_slot_rule;
}

int HUD_Shown (const hudset_t *set, int kind)
{
	return set->room.kinds & (1u << kind) ? KP_HUD_OK : KP_HUD_NOT_SHOWN;
}

int HUD_SetElement (hudset_t *set, int32_t id, const kp_hud_element_t *e)
{
	const int	answer = Fake_Call ("element", id);

	fake_hud_last.element = *e;
	return answer;
}

int HUD_SetSlot (hudset_t *set, int32_t id, int slot, int source, int32_t number, const char *text, size_t len)
{
	int		answer = Fake_Call ("slot", id);

	fake_hud_last.slot = slot;
	fake_hud_last.source = source;
	fake_hud_last.number = number;
	fake_hud_last.len = len;
	if (text && len <= KP_HUD_TEXT_MAX)
		memcpy (fake_hud_last.text, text, len);
	return answer;
}

int HUD_Remove (hudset_t *set, int32_t id)
{
	return Fake_Call ("remove", id);
}

void HUD_Clear (hudset_t *set)
{
	Fake_Call ("clear", 0);
}

const hudelem_t *HUD_Find (const hudset_t *set, int32_t id)
{
	return fake_hud_element && fake_hud_element->id == id && fake_hud_element->e.kind ? fake_hud_element : NULL;
}

// ---- what Bind calls ----

int SV_KpnpHudTableDeclared (void)
{
	return fake_bind_declared;
}

void SV_KpnpHudBinding (int binding)
{
	fake_bind_sent++;
	fake_bind_last = binding;
}

qboolean SV_TablesFit (const int sizes[RT_NUM], int64_t extra_entries, int64_t extra_bytes)
{
	fake_tables_fit_calls++;
	fake_tables_fit_entries = extra_entries;
	return fake_tables_fit;
}

int SV_PartLayoutEntries (void)
{
	return fake_layout_entries;
}

int SV_EntityLightEntries (void)
{
	return 0;
}

int64_t SV_PartLayoutTableBytes (void)
{
	return 0;
}

int64_t SV_EntityLightTableBytes (void)
{
	return 0;
}

qboolean Movelevel_ServerRecords (int *values, int *words)
{
	*values = 0;
	*words = fake_module_words;
	return fake_hud_module;
}

qboolean Movelevel_ServerRuns (int pm_type)
{
	return pm_type >= 0 && pm_type < 32 && (fake_module_modes & (1u << pm_type));
}

int Movelevel_ServerStateFloats (void)
{
	return fake_module_floats;
}
