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
// unit tests of the server's side of the movement state record (server/sv_movestate.c, game/kp_move_state.h), with the
// real movelevel and movement modules' bridge: the table it registers. The server's slots are fakes here:
// SV_ClientMoveState answers for the slots that hold an accepted connection
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_move_state.h"

#define TEST_SLOTS	4

static const char		*registered_name;	// what SV_MoveStateRegister registered
static const void		*registered_table;
static qboolean			fake_connected[TEST_SLOTS];
static pmstate_t		fake_state[TEST_SLOTS];

void SV_RegisterExtension (const char *name, const void *table)
{
	registered_name = name;
	registered_table = table;
}

pmstate_t *SV_ClientMoveState (int client)
{
	if (client < 0 || client >= TEST_SLOTS || !fake_connected[client])
		return NULL;
	return &fake_state[client];
}

// the extension is registered under its name, with both functions
static void test_registered (void)
{
	const kp_move_state_draft1_t	*t;

	registered_name = NULL;
	registered_table = NULL;
	SV_MoveStateRegister ();
	t = registered_table;
	TEST_CHECK (registered_name && !strcmp (registered_name, KP_MOVE_STATE_DRAFT1));
	TEST_CHECK (t && t->Get && t->Set);
}

TEST_LIST = {
	{ "registered", test_registered },
	{ NULL, NULL }
};
