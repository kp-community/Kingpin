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
// The record lives in the client slots (client_t.movestate, SV_ClientMoveState). Steps read and write it through
// movelevel (Movelevel_ServerPlayer) and the wide Pmove (sv_movewide.c). Nothing here calls the error routine: every
// failure is a status.

#include "server.h"
#include "../game/kp_move_state.h"

_Static_assert (KP_MOVE_STATE_WORDS == PM_STATE_WORDS && sizeof(int) == sizeof(int32_t),
	"the library's record words are a slot's");

static int32_t KP_EXT_CALL MS_Get (int32_t client, int32_t *mode, int32_t *words, int32_t count)
{
	return KP_MOVE_STATE_NO_MODULE;
}

static int32_t KP_EXT_CALL MS_Set (int32_t client, int32_t mode, const int32_t *words, int32_t count)
{
	return KP_MOVE_STATE_NO_MODULE;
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
