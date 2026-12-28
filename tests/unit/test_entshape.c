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
// unit tests of the game library's table of KP_DRAFT_ENTITY_SHAPE_1 (server/sv_entshape.c, game/kp_entity_shape.h)
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_entity_shape.h"

static const char		*registered_name;	// what SV_EntityShapeRegister registered
static const void		*registered_table;

void SV_RegisterExtension (const char *name, const void *table)
{
	registered_name = name;
	registered_table = table;
}

// the server registers the table under the header's name
static void test_registered (void)
{
	SV_EntityShapeRegister ();
	TEST_CHECK (registered_name && !strcmp (registered_name, "KP_DRAFT_ENTITY_SHAPE_1"));
	TEST_CHECK (registered_table != NULL);
}

TEST_LIST =
{
	{ "registered", test_registered },
	{ NULL, NULL }
};
