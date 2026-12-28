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
// unit tests of the server's side of an entity's direction (server/sv_entdir.c, game/kp_entity_direction.h): the table
// it registers
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_entity_direction.h"

static const char		*registered_name;	// what SV_EntityDirectionRegister registered
static const void		*registered_table;

void SV_RegisterExtension (const char *name, const void *table)
{
	registered_name = name;
	registered_table = table;
}

// the table is registered under the extension's name
static void test_register (void)
{
	const kp_entity_direction_draft1_t	*table;

	SV_EntityDirectionRegister ();
	TEST_CHECK (registered_name && !strcmp (registered_name, KP_ENTITY_DIRECTION_DRAFT1));
	table = registered_table;
	TEST_CHECK (table && table->Set && table->Clear);
}

TEST_LIST =
{
	{ "register", test_register },
	{ NULL, NULL }
};
