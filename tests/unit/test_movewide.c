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
// unit tests of the server's side of wide movement (server/sv_movewide.c, game/kp_move_wide.h), with the engine's
// move, against the fakes of fakes_movewide.c
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_move_wide.h"

extern const char	*fake_ext_name;
extern const void	*fake_ext_table;

// the table is offered under its name
static void test_register (void)
{
	Fake_Reset ();
	SV_MoveWideRegister ();
	TEST_CHECK (fake_ext_name && !strcmp (fake_ext_name, KP_MOVE_WIDE_DRAFT1) && fake_ext_table);
}

TEST_LIST = {
	{ "register", test_register },
	{ NULL, NULL }
};
