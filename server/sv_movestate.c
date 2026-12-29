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
// sv_movestate.c: a player's movement state record for game modules, the extension KP_DRAFT_MOVE_STATE_1
// (game/kp_move_state.h, whose comments are its rules).
//
// The record lives in the client slots (client_t.movestate, SV_ClientMoveState); Get and Set copy it out and in after
// checking their arguments in the header's order, with whether the server runs a module and which state words it
// declares floats from movelevel. Steps read and write it through movelevel (Movelevel_ServerPlayer) and the wide
// Pmove (sv_movewide.c). Nothing here calls the error routine: every failure is a status.

#include "server.h"
#include "../qcommon/movelevel.h"
#include "../game/kp_move_state.h"

_Static_assert (KP_MOVE_STATE_WORDS == PM_STATE_WORDS && sizeof(int) == sizeof(int32_t),
	"the library's record words are a slot's");

// the slot's record for a call of the table, or NULL with *status the failure, in the header's order; valid: the
// call's own argument (Get's mode pointer, Set's mode) is in range
static pmstate_t *MS_Slot (int32_t client, qboolean valid, const int32_t *words, int32_t count, int32_t *status)
{
	int			values, numwords;
	pmstate_t	*slot;

	*status = KP_MOVE_STATE_NO_MODULE;
	if (!Movelevel_ServerRecords (&values, &numwords))
		return NULL;
	*status = KP_MOVE_STATE_BAD_CLIENT;
	slot = SV_ClientMoveState (client);
	if (!slot)
		return NULL;
	*status = KP_MOVE_STATE_BAD_VALUE;
	if (!valid || count < 0 || count > KP_MOVE_STATE_WORDS || (count > 0 && !words))
		return NULL;
	*status = KP_MOVE_STATE_OK;
	return slot;
}

static int32_t KP_EXT_CALL MS_Get (int32_t client, int32_t *mode, int32_t *words, int32_t count)
{
	int32_t		status;
	pmstate_t	*slot = MS_Slot (client, mode != NULL, words, count, &status);

	if (!slot)
		return status;
	*mode = slot->mode;
	if (count > 0)
		memcpy (words, slot->words, (size_t)count * sizeof(slot->words[0]));
	return status;
}

// the new record is built whole before the slot is written: a refused one leaves the slot as it was
static int32_t KP_EXT_CALL MS_Set (int32_t client, int32_t mode, const int32_t *words, int32_t count)
{
	int32_t		status;
	pmstate_t	*slot = MS_Slot (client, mode >= 0 && mode <= PM_MODE_LAST, words, count, &status);
	pmstate_t	record;

	if (!slot)
		return status;
	memset (&record, 0, sizeof(record));
	record.mode = mode;
	if (count > 0)
		memcpy (record.words, words, (size_t)count * sizeof(record.words[0]));
	if (Movelevel_ServerStateRefused (record.words) >= 0)
		return KP_MOVE_STATE_BAD_VALUE;
	*slot = record;
	return status;
}

static const kp_move_state_draft1_t	ms_table = { MS_Get, MS_Set };

/*
===============
SV_MoveStateRegister
===============
*/
void SV_MoveStateRegister (void)
{
	SV_RegisterExtension (KP_MOVE_STATE_DRAFT1, &ms_table);
}
