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
// the fake client slots and set of fakes_hudset.c, as test_svhud.c controls them
#ifndef KP_UNIT_FAKES_HUDSET_H
#define KP_UNIT_FAKES_HUDSET_H

#include "../../qcommon/hudset.h"

// a call that changes the set: HUD_SetElement, HUD_SetSlot, HUD_Remove or HUD_Clear, with what it was given
typedef struct
{
	const char	*name;		// "element", "slot", "remove" or "clear"
	int32_t		id;
	int			slot, source;
	int32_t		number;
	char		text[KP_HUD_TEXT_MAX + 1];
	size_t		len;
	kp_hud_element_t	element;	// HUD_SetElement's
} fake_hud_call_t;

// what HUD_SlotRule was last given
typedef struct
{
	int			kind, slot;
	qboolean	has_text, has_number;
	int			source;
	int32_t		number;
} fake_hud_rule_t;

extern const char		*fake_hud_name;		// what the last SV_RegisterExtension was given
extern const void		*fake_hud_table;
// what SV_ClientHudSet answers for every client; KP_HUD_OK gives fake_hud_set
extern int				fake_hud_client;
extern hudset_t			fake_hud_set;		// the set SV_ClientHudSet gives; the fakes read only its room
extern const hudelem_t	*fake_hud_element;	// what HUD_Find gives for its id unless its kind is 0; NULL: no element
extern int				fake_hud_element_rule;	// what HUD_ElementRule answers
extern int				fake_hud_images;		// the image table size it was last given
#define	FAKE_HUD_IMAGES	400					// the size of the level's image table (SV_TableSize)
extern int				fake_hud_slot_rule;		// what HUD_SlotRule answers
extern fake_hud_rule_t	fake_hud_rule;			// what it was last given
extern int				fake_hud_answer;		// what HUD_SetElement, HUD_SetSlot and HUD_Remove answer
extern fake_hud_call_t	fake_hud_last;			// the last call that changes the set
extern int				fake_hud_calls;			// the calls that change the set

// what the functions Bind calls answer, and what they were asked
extern qboolean			fake_hud_requested;		// SV_ExtensionRequested: the library has looked the extension up
extern int				fake_bind_declared;		// SV_KpnpHudTableDeclared
extern qboolean			fake_tables_fit;		// SV_TablesFit
extern int				fake_tables_fit_calls;		// the calls of SV_TablesFit
extern int64_t			fake_tables_fit_entries;	// the extra entries the last call was given
extern int				fake_layout_entries;	// SV_PartLayoutEntries
extern int				fake_bind_sent;			// the calls of SV_KpnpHudBinding, and the binding of the last
extern int				fake_bind_last;
extern qboolean			fake_hud_module;		// Movelevel_ServerRecords: a movement module runs
extern int				fake_module_words;		// its record's words
extern int				fake_module_floats;		// of them the floats (Movelevel_ServerStateFloats)
extern unsigned			fake_module_modes;		// a bit for each movement type below 32 it runs (Movelevel_ServerRuns)

void Fake_HudReset (void);		// every client accepted and drawing every kind and source; every rule passes

#endif
