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
// unit tests of the light calls of KP_DRAFT_ENTITY_1 for game libraries (server/sv_entlight.c), called directly
// (unit.sventity tests the table), with the extensions' entity check (server/sv_ext.c), the light's rule and text
// (qcommon/kplight.c) and the server's own services as fakes (fakes_entlight.c)
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../server/sv_entity.h"

game_export_t	*ge;		// no game library: the server's entity check (sv_ext.c) finds no good entity

qboolean SV_GameLoaded (void)
{
	return false;
}

// a number outside 0 to MAX_EDICTS - 1 carries no light
static void test_outside (void)
{
	TEST_CHECK (SV_EntityLight (-1) == 0 && SV_EntityLight (MAX_EDICTS) == 0);
}

TEST_LIST = {
	{ "outside", test_outside },
	{ NULL, NULL }
};
