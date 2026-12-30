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
// rules). This file serves which movement types the server's module runs and each player's movement values and state
// record; the wide calls are sv_movewide.c's. Nothing here calls the error routine: every failure is a status.
#include "server.h"
#include "../qcommon/movelevel.h"
#include "sv_move.h"

_Static_assert (KP_MOVE_VALUES_COUNT == PM_NUM_VALUES && KP_MOVE_STATE_WORDS == PM_STATE_WORDS
	&& sizeof(int) == sizeof(int32_t), "the library's values and record words are a slot's");
_Static_assert (PM_MODE_LAST == 255, "the header's pm_type range ends at 255");

// whether the server runs a movement module in this game
static qboolean SV_MoveModuleLoaded (void)
{
	int		values, words;

	return Movelevel_ServerRecords (&values, &words);
}

// the status of a values or state call for client's slot, in the header's order; valid: the call's other arguments
// are good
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
	*runs = Movelevel_ServerRuns (pm_type) ? 1 : 0;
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
	SV_MoveWidePmove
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
