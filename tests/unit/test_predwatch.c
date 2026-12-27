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
// unit tests of the client's prediction watch (client/cl_predwatch.c), with the fake log
//
// Partitions (what, partition, case):
//
//   CL_PredWatchClear   a watch with an open episode, counts and limits: all zero, no event   clear
#include "acutest.h"
#include "fakes.h"
#include "../../client/cl_predwatch.h"

static void test_clear (void)
{
	predwatch_t	w;
	const byte	*b = (const byte *)&w;
	size_t		i, set = 0;

	Fake_Reset ();
	kplog_max[LA_MOVE] = LL_DEBUG;
	memset (&w, 0x5a, sizeof(w));
	w.stuck = "solid";
	CL_PredWatchClear (&w);
	for (i = 0; i < sizeof(w); i++)
		set += b[i] != 0;
	TEST_CHECK (set == 0);
	TEST_CHECK (fake_log[0] == 0);
}

TEST_LIST = {
	{ "clear", test_clear },
	{ NULL, NULL }
};
