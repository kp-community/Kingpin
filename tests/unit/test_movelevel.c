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
// unit tests of which player movement each side runs (qcommon/movelevel.c), on files the test adds
#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../qcommon/movelevel.h"

// with no module named the server's game library runs Pmove
static void test_server_no_module (void)
{
	const byte	*id;
	int			idlen;

	Fake_Reset ();
	FakeFS_Reset ();
	TEST_CHECK (Movelevel_ServerStart ("") == Pmove);
	TEST_CHECK (!strcmp (Movelevel_ServerMovement (&id, &idlen), MOVELEVEL_PMOVE));
	TEST_CHECK (id == NULL && idlen == 0);
	Movelevel_ServerStop ();
}

TEST_LIST = {
	{ "server_no_module", test_server_no_module },
	{ NULL, NULL }
};
