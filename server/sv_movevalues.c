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
// sv_movevalues.c: a player's movement values for game modules, the extension KP_DRAFT_MOVE_VALUES_1
// (game/kp_move_values.h).
//
// The values live in the client slots (client_t.movevalues, SV_ClientMoveValues); Set and Get copy them in and out
// after checking their arguments in the header's order. Steps read them through movelevel (Movelevel_ServerPlayer) and
// the wide Pmove (sv_movewide.c). Nothing here calls the error routine: every failure is a status.

#include "server.h"
#include "../game/kp_move_values.h"

_Static_assert (KP_MOVE_VALUES_COUNT == PM_NUM_VALUES && sizeof(int) == sizeof(int32_t),
	"the library's values are a slot's");

// the slot's values for a call of the table, or NULL with *status the failure
static int *MV_Slot (int32_t client, const void *values, int32_t *status)
{
	int		*slot;

	*status = KP_MOVE_VALUES_NO_MODULE;
	if (!SV_MovementModule ())
		return NULL;
	*status = KP_MOVE_VALUES_BAD_CLIENT;
	slot = SV_ClientMoveValues (client);
	if (!slot)
		return NULL;
	*status = KP_MOVE_VALUES_BAD_VALUE;
	if (!values)
		return NULL;
	*status = KP_MOVE_VALUES_OK;
	return slot;
}

static int32_t KP_EXT_CALL MV_Set (int32_t client, const kp_move_values_t *values)
{
	int32_t	status;
	int		*slot = MV_Slot (client, values, &status);

	if (slot)
		memcpy (slot, values->v, sizeof(values->v));
	return status;
}

static int32_t KP_EXT_CALL MV_Get (int32_t client, kp_move_values_t *values)
{
	int32_t	status;
	int		*slot = MV_Slot (client, values, &status);

	if (slot)
		memcpy (values->v, slot, sizeof(values->v));
	return status;
}

static const kp_move_values_draft1_t	mv_table = { MV_Set, MV_Get };

/*
===============
SV_MoveValuesRegister
===============
*/
void SV_MoveValuesRegister (void)
{
	SV_RegisterExtension (KP_MOVE_VALUES_DRAFT1, &mv_table);
}
