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
// unit tests of the message buffers' write log and item reader (qcommon/msg.c), which GAMEDATA carries
#include "acutest.h"
#include "fakes.h"

// a buffer starts with no log, no item reader and nothing refused
static void test_init (void)
{
	sizebuf_t	sb;
	byte		data[16];

	Fake_Reset ();
	memset (&sb, 0xff, sizeof(sb));
	SZ_Init (&sb, data, sizeof(data));
	TEST_CHECK (!sb.log && !sb.item && !sb.item_refused && sb.data == data && sb.maxsize == sizeof(data));
}

TEST_LIST = {
	{ "init", test_init },
	{ NULL, NULL }
};
