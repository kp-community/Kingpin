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
// unit tests of the server's movement watch (qcommon/movewatch.c) and the log's rate limit (KPLog_Limit, kplog.h), with
// the fake log
//
// Partitions (what, partition, case):
//
//   KPLog_Limit       a zeroed limit: the first one is logged, skipped 0                       limit_first
//                     within msec of the last logged: not logged, counted; at msec: logged     limit_window
//                     with the count, which is then cleared
//                     a clock that wraps past INT_MAX: still one per msec                      limit_wrap
//   Movewatch_Keys    a KPNP client: slot, client, conn, lev, sv_frame and nothing else       keys_conn
//                     a protocol 32 client (conn 0): no conn key                               keys_no_conn
//                     a buffer too small: cut, terminated                                      keys_cut
#include <limits.h>
#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/movewatch.h"

// a player of slot 2 in level 3, server frame 7; conn its KPNP connection (0: protocol 32)
static movewho_t Who (unsigned conn)
{
	movewho_t	who;

	memset (&who, 0, sizeof(who));
	who.slot = 2;
	who.name = "racer";
	who.conn = conn;
	who.map = "track";
	who.lev = 3;
	who.frame = 7;
	who.frame_msec = 25;
	return who;
}

static void test_limit_first (void)
{
	kplimit_t	l;
	int			skipped = -1;

	Fake_Reset ();
	memset (&l, 0, sizeof(l));
	TEST_CHECK (KPLog_Limit (&l, 0, 1000, &skipped) && skipped == 0);
	memset (&l, 0, sizeof(l));
	skipped = -1;
	TEST_CHECK (KPLog_Limit (&l, 123456, 1000, &skipped) && skipped == 0);
}

static void test_limit_window (void)
{
	kplimit_t	l;
	int			skipped = -1, i;

	Fake_Reset ();
	memset (&l, 0, sizeof(l));
	TEST_CHECK (KPLog_Limit (&l, 5000, 1000, &skipped));
	for (i = 0; i < 3; i++)
		TEST_CHECK (!KPLog_Limit (&l, 5000 + 300 * i, 1000, &skipped));
	TEST_CHECK (!KPLog_Limit (&l, 5999, 1000, &skipped));
	TEST_CHECK (KPLog_Limit (&l, 6000, 1000, &skipped) && skipped == 4);
	TEST_CHECK (!KPLog_Limit (&l, 6500, 1000, &skipped));
	TEST_CHECK (KPLog_Limit (&l, 9000, 1000, &skipped) && skipped == 1);
	TEST_CHECK (KPLog_Limit (&l, 10000, 1000, &skipped) && skipped == 0);
}

static void test_limit_wrap (void)
{
	kplimit_t	l;
	int			skipped = -1;

	Fake_Reset ();
	memset (&l, 0, sizeof(l));
	TEST_CHECK (KPLog_Limit (&l, INT_MAX - 100, 250, &skipped));
	TEST_CHECK (!KPLog_Limit (&l, INT_MAX, 250, &skipped));
	TEST_CHECK (!KPLog_Limit (&l, INT_MIN + 100, 250, &skipped));
	TEST_CHECK (KPLog_Limit (&l, INT_MIN + 149, 250, &skipped) && skipped == 2);
}

static void test_keys_conn (void)
{
	movewho_t	who = Who (0xc0ffee);
	char		buf[MOVEWATCH_KEYS];

	Fake_Reset ();
	TEST_CHECK (Movewatch_Keys (&who, buf, sizeof(buf)) == buf);
	TEST_CHECK (!strcmp (buf, "slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=7"));
	TEST_MSG ("%s", buf);
}

static void test_keys_no_conn (void)
{
	movewho_t	who = Who (0);
	char		buf[MOVEWATCH_KEYS];

	Fake_Reset ();
	Movewatch_Keys (&who, buf, sizeof(buf));
	TEST_CHECK (!strcmp (buf, "slot=2 client=\"racer\" lev=3 sv_frame=7"));
	TEST_MSG ("%s", buf);
}

static void test_keys_cut (void)
{
	movewho_t	who = Who (0xc0ffee);
	char		buf[12];

	Fake_Reset ();
	Movewatch_Keys (&who, buf, sizeof(buf));
	TEST_CHECK (!strcmp (buf, "slot=2 clie"));
	TEST_MSG ("%s", buf);
}

TEST_LIST = {
	{ "limit_first", test_limit_first },
	{ "limit_window", test_limit_window },
	{ "limit_wrap", test_limit_wrap },
	{ "keys_conn", test_keys_conn },
	{ "keys_no_conn", test_keys_no_conn },
	{ "keys_cut", test_keys_cut },
	{ NULL, NULL }
};
