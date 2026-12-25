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
// unit tests of the server's side of the movement values (server/sv_movevalues.c, game/kp_move_values.h): the table it
// registers, every status of Set and Get in the header's order, and Set and Get on a slot. The server's slots and its
// movement module are fakes here: SV_ClientMoveValues answers for the slots that hold an accepted connection
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_move_values.h"

#define TEST_SLOTS	4

static const char		*registered_name;	// what SV_MoveValuesRegister registered
static const void		*registered_table;
static qboolean			fake_module;		// the game runs a movement module
static qboolean			fake_connected[TEST_SLOTS];
static int				fake_values[TEST_SLOTS][PM_NUM_VALUES];

void SV_RegisterExtension (const char *name, const void *table)
{
	registered_name = name;
	registered_table = table;
}

qboolean SV_MovementModule (void)
{
	return fake_module;
}

int *SV_ClientMoveValues (int client)
{
	if (client < 0 || client >= TEST_SLOTS || !fake_connected[client])
		return NULL;
	return fake_values[client];
}

// the registered table, with a module, slot 1 connected and every value zero
static const kp_move_values_draft1_t *Table (void)
{
	registered_name = NULL;
	registered_table = NULL;
	SV_MoveValuesRegister ();
	fake_module = true;
	memset (fake_connected, 0, sizeof(fake_connected));
	fake_connected[1] = true;
	memset (fake_values, 0, sizeof(fake_values));
	return registered_table;
}

// the extension is registered under its name
static void test_register (void)
{
	const kp_move_values_draft1_t	*t = Table ();

	TEST_CHECK (registered_name && !strcmp (registered_name, KP_MOVE_VALUES_DRAFT1));
	TEST_CHECK (t && t->Set && t->Get);
}

// the statuses in the header's order: NO_MODULE before BAD_CLIENT before BAD_VALUE; a failure changes nothing
static void test_statuses (void)
{
	const kp_move_values_draft1_t	*t = Table ();
	kp_move_values_t				v;
	int								i;

	for (i = 0; i < KP_MOVE_VALUES_COUNT; i++)
		v.v[i] = 100 + i;
	fake_module = false;
	TEST_CHECK (t->Set (1, &v) == KP_MOVE_VALUES_NO_MODULE);
	TEST_CHECK (t->Set (-1, NULL) == KP_MOVE_VALUES_NO_MODULE);
	TEST_CHECK (t->Get (1, &v) == KP_MOVE_VALUES_NO_MODULE && v.v[0] == 100);
	fake_module = true;
	TEST_CHECK (t->Set (-1, NULL) == KP_MOVE_VALUES_BAD_CLIENT);
	TEST_CHECK (t->Set (TEST_SLOTS, &v) == KP_MOVE_VALUES_BAD_CLIENT);
	TEST_CHECK (t->Set (0, &v) == KP_MOVE_VALUES_BAD_CLIENT);		// a slot with no accepted connection
	TEST_CHECK (t->Get (2, &v) == KP_MOVE_VALUES_BAD_CLIENT);
	TEST_CHECK (t->Set (1, NULL) == KP_MOVE_VALUES_BAD_VALUE);
	TEST_CHECK (t->Get (1, NULL) == KP_MOVE_VALUES_BAD_VALUE);
	for (i = 0; i < TEST_SLOTS; i++)
		TEST_CHECK (!fake_values[i][0] && !fake_values[i][PM_NUM_VALUES - 1]);
}

// Set writes the slot's values, every one of them, and Get reads them back; other slots are left
static void test_set_get (void)
{
	const kp_move_values_draft1_t	*t = Table ();
	kp_move_values_t				v, back;
	int								i;

	for (i = 0; i < KP_MOVE_VALUES_COUNT; i++)
		v.v[i] = i % 2 ? INT32_MIN + i : INT32_MAX - i;
	TEST_CHECK (t->Set (1, &v) == KP_MOVE_VALUES_OK);
	TEST_CHECK (!memcmp (fake_values[1], v.v, sizeof(v.v)));
	TEST_CHECK (!fake_values[0][0] && !fake_values[2][0]);
	memset (&back, 0x55, sizeof(back));
	TEST_CHECK (t->Get (1, &back) == KP_MOVE_VALUES_OK);
	TEST_CHECK (!memcmp (&back, &v, sizeof(v)));
}

TEST_LIST = {
	{ "register", test_register },
	{ "statuses", test_statuses },
	{ "set_get", test_set_get },
	{ NULL, NULL }
};
