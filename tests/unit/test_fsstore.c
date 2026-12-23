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
// unit tests of the store of fetched files and the tie of a level's paths (qcommon/fs_store.c).
//
// Partitions (what, partition, representative input, case):
//
//   store         any hash                               not held                                  store_empty
//   tie           a level tied, a name                   not tied                                  tie_empty
#include "acutest.h"
#include "fakes.h"

static void test_store_empty (void)
{
	fs_hash_t	hash;
	int			held = 7;

	Fake_Reset ();
	memset (&hash, 0xab, sizeof(hash));
	TEST_CHECK (!FS_StoreHas (&hash, 100));
	TEST_CHECK (FS_StorePartOpen (&hash, &held) == NULL);
	TEST_CHECK (held == 0);
}

static void test_tie_empty (void)
{
	fs_tie_t	tie;
	char		path[MAX_OSPATH];

	Fake_Reset ();
	memset (&tie, 0, sizeof(tie));
	strcpy (tie.path, "maps/x.bsp");
	tie.length = 100;
	FS_TieLevel (&tie, 1);
	TEST_CHECK (!FS_FileTied ("maps/x.bsp"));
	TEST_CHECK (!FS_TieFind ("maps/x.bsp", path, sizeof(path)));
	FS_UntieLevel ();
}

TEST_LIST = {
	{ "store_empty", test_store_empty },
	{ "tie_empty", test_tie_empty },
	{ NULL, NULL }
};
