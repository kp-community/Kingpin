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
// unit tests of the movement modules' check and bridge (qcommon/movecode.c, movecode_check.c) and their runtime seam
// (qcommon/movecode_wamr.c)
#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../qcommon/movecode.h"

// a module's stored file is named by the hex of its hash's first bytes
static void test_store_path (void)
{
	byte	hash[SHA256_BYTES];
	char	path[MAX_QPATH];
	int		i;

	for (i = 0; i < SHA256_BYTES; i++)
		hash[i] = (byte)(i * 11);
	Movecode_StorePath (hash, path, sizeof(path));
	TEST_CHECK (!strcmp (path, "kpmove/000b16212c37424d58636e79848f9aa5b0bbc6d1dce7f2fd.wasm"));
	TEST_MSG ("%s", path);
}

TEST_LIST = {
	{ "store_path", test_store_path },
	{ NULL, NULL }
};
