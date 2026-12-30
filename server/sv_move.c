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
// sv_move.c: player movement for game libraries, the extension KP_DRAFT_MOVE_1 (game/kp_move.h, whose comments are its
// rules). This file serves ModuleRuns, ModuleDeclares and the values and state calls; the wide calls are in
// sv_movewide.c. Nothing here calls the error routine: every failure is a status.
#include "server.h"
#include "../qcommon/movelevel.h"
#include "sv_move.h"

_Static_assert (KP_MOVE_VALUES_COUNT == PM_NUM_VALUES && KP_MOVE_STATE_WORDS == PM_STATE_WORDS
	&& sizeof(int) == sizeof(int32_t), "kp_move.h's value and word counts and sizes must match a slot's");

// whether the server runs a movement module in this game
static qboolean SV_MoveModuleLoaded (void)
{
	int		values, words;

	return Movelevel_ServerRecords (&values, &words);
}

// a values or state call's status, tested in the header's order; valid: the call's other arguments are good
static int32_t SV_MoveSlotStatus (int32_t client, qboolean valid)
{
	if (!SV_MoveModuleLoaded ())
		return KP_MOVE_NO_MODULE;
	if (!SV_ClientMoveValues (client))
		return KP_MOVE_BAD_CLIENT;
	if (!valid)
		return KP_MOVE_BAD_VALUE;
	return KP_MOVE_OK;
}

static int32_t KP_EXT_CALL SV_MoveModuleRuns (int32_t pm_type, int32_t *runs)
{
	if (!SV_MoveModuleLoaded ())
		return KP_MOVE_NO_MODULE;
	if (pm_type < 0 || pm_type > PM_MODE_LAST || !runs)
		return KP_MOVE_BAD_VALUE;
	*runs = Movelevel_ServerRuns (pm_type);
	return KP_MOVE_OK;
}

static int32_t KP_EXT_CALL SV_MoveModuleDeclares (int32_t *num_values, int32_t *state_floats, int32_t *state_ints)
{
	int		values, words;

	if (!Movelevel_ServerRecords (&values, &words))
		return KP_MOVE_NO_MODULE;
	if (!num_values || !state_floats || !state_ints)
		return KP_MOVE_BAD_VALUE;
	*num_values = values;
	*state_floats = Movelevel_ServerStateFloats ();
	*state_ints = words - *state_floats;
	return KP_MOVE_OK;
}

static int32_t KP_EXT_CALL SV_MoveValuesSet (int32_t client, const kp_move_values_t *values)
{
	int32_t	status = SV_MoveSlotStatus (client, values != NULL);

	if (status == KP_MOVE_OK)
		memcpy (SV_ClientMoveValues (client), values->v, sizeof(values->v));
	return status;
}

static int32_t KP_EXT_CALL SV_MoveValuesGet (int32_t client, kp_move_values_t *values)
{
	int32_t	status = SV_MoveSlotStatus (client, values != NULL);

	if (status == KP_MOVE_OK)
		memcpy (values->v, SV_ClientMoveValues (client), sizeof(values->v));
	return status;
}

// whether a state call's words and count are good
static qboolean SV_MoveWordsValid (const int32_t *words, int32_t count)
{
	return count >= 0 && count <= KP_MOVE_STATE_WORDS && (count == 0 || words);
}

static int32_t KP_EXT_CALL SV_MoveStateGet (int32_t client, int32_t *mode, int32_t *words, int32_t count)
{
	int32_t			status = SV_MoveSlotStatus (client, mode && SV_MoveWordsValid (words, count));
	const pmstate_t	*slot;

	if (status != KP_MOVE_OK)
		return status;
	slot = SV_ClientMoveState (client);
	*mode = slot->mode;
	if (count > 0)
		memcpy (words, slot->words, (size_t)count * sizeof(slot->words[0]));
	return status;
}

// the new record is built whole before the slot is written: a refused one leaves the slot as it was
static int32_t KP_EXT_CALL SV_MoveStateSet (int32_t client, int32_t mode, const int32_t *words, int32_t count)
{
	qboolean	valid = mode >= 0 && mode <= PM_MODE_LAST && SV_MoveWordsValid (words, count);
	int32_t		status = SV_MoveSlotStatus (client, valid);
	pmstate_t	record;

	if (status != KP_MOVE_OK)
		return status;
	memset (&record, 0, sizeof(record));
	record.mode = mode;
	if (count > 0)
		memcpy (record.words, words, (size_t)count * sizeof(record.words[0]));
	if (Movelevel_ServerStateRefused (record.words) >= 0)
		return KP_MOVE_BAD_VALUE;
	*SV_ClientMoveState (client) = record;
	return status;
}

static const kp_move_draft1_t	sv_move_table =
{
	(int32_t)sizeof(kp_move_draft1_t),
	SV_MoveModuleRuns,
	SV_MoveValuesSet,
	SV_MoveValuesGet,
	SV_MoveStateGet,
	SV_MoveStateSet,
	SV_MoveWideDeclareLevel,
	SV_MoveWideSetPos,
	SV_MoveWidePmove,
	SV_MoveModuleDeclares
};

/*
===============
SV_MoveRegister
===============
*/
void SV_MoveRegister (void)
{
	SV_RegisterExtension (KP_MOVE_DRAFT1, &sv_move_table);
}
