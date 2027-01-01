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
// unit tests of the keys of the lines printed once (qcommon/kplogonce.c, KPLog_Once in qcommon/kplog.h). Every case clears
// every scope when it ends, so no table is left allocated.
//
// Partitions (what, partition, representative input, case):
//
//   ask           the first and the second time        1, then 0                                      first_then_again
//   key           a key with two indexes, two keys     the four pairs each answer 1, then 0           key_and_index
//                 with one index
//   scope         the three scopes                     the same key in each, 1 in each                scopes_apart
//   clear         one scope                            the other two keep their keys                  clear_one_scope
//                 a scope with no keys                 nothing happens                                clear_empty
//                 a key asked after a clear            1 again                                        ask_after_clear
//   growth        past the first 64 slots              1000 keys, each earlier key still 0            growth_keeps_keys
//   limit         a full scope                         LOG_ONCE_MAX keys kept at 0; a new key 1       full_scope
//   bad input     the scope LO_NUM, a NULL key         1, nothing kept                                bad_input
#include "acutest.h"
#include "../../qcommon/kplog.h"

static void clear_all (void)
{
	int	scope;

	for (scope = 0; scope < LO_NUM; scope++)
		KPLog_OnceClear ((logonce_t)scope);
}

static void test_first_then_again (void)
{
	TEST_CHECK (KPLog_Once (LO_RUN, "a.key", 0) == 1);
	TEST_CHECK (KPLog_Once (LO_RUN, "a.key", 0) == 0);
	TEST_CHECK (KPLog_Once (LO_RUN, "a.key", 0) == 0);
	clear_all ();
}

static void test_key_and_index (void)
{
	TEST_CHECK (KPLog_Once (LO_RUN, "k.one", 1) == 1);
	TEST_CHECK (KPLog_Once (LO_RUN, "k.one", 2) == 1);
	TEST_CHECK (KPLog_Once (LO_RUN, "k.two", 1) == 1);
	TEST_CHECK (KPLog_Once (LO_RUN, "k.two", 2) == 1);
	TEST_CHECK (KPLog_Once (LO_RUN, "k.one", 1) == 0);
	TEST_CHECK (KPLog_Once (LO_RUN, "k.one", 2) == 0);
	TEST_CHECK (KPLog_Once (LO_RUN, "k.two", 1) == 0);
	TEST_CHECK (KPLog_Once (LO_RUN, "k.two", 2) == 0);
	clear_all ();
}

static void test_scopes_apart (void)
{
	int	scope;

	for (scope = 0; scope < LO_NUM; scope++)
		TEST_CHECK (KPLog_Once ((logonce_t)scope, "s.key", 0) == 1);
	for (scope = 0; scope < LO_NUM; scope++)
		TEST_CHECK (KPLog_Once ((logonce_t)scope, "s.key", 0) == 0);
	clear_all ();
}

static void test_clear_one_scope (void)
{
	KPLog_Once (LO_RUN, "c.key", 0);
	KPLog_Once (LO_SERVER_LEVEL, "c.key", 0);
	KPLog_Once (LO_CLIENT_LEVEL, "c.key", 0);

	KPLog_OnceClear (LO_SERVER_LEVEL);
	TEST_CHECK (KPLog_Once (LO_RUN, "c.key", 0) == 0);
	TEST_CHECK (KPLog_Once (LO_SERVER_LEVEL, "c.key", 0) == 1);
	TEST_CHECK (KPLog_Once (LO_CLIENT_LEVEL, "c.key", 0) == 0);

	KPLog_OnceClear (LO_CLIENT_LEVEL);
	TEST_CHECK (KPLog_Once (LO_RUN, "c.key", 0) == 0);
	TEST_CHECK (KPLog_Once (LO_SERVER_LEVEL, "c.key", 0) == 0);
	TEST_CHECK (KPLog_Once (LO_CLIENT_LEVEL, "c.key", 0) == 1);
	clear_all ();
}

static void test_clear_empty (void)
{
	KPLog_OnceClear (LO_RUN);
	KPLog_OnceClear (LO_RUN);
	TEST_CHECK (KPLog_Once (LO_RUN, "e.key", 0) == 1);
	clear_all ();
}

static void test_ask_after_clear (void)
{
	TEST_CHECK (KPLog_Once (LO_CLIENT_LEVEL, "z.key", 5) == 1);
	TEST_CHECK (KPLog_Once (LO_CLIENT_LEVEL, "z.key", 5) == 0);
	KPLog_OnceClear (LO_CLIENT_LEVEL);
	TEST_CHECK (KPLog_Once (LO_CLIENT_LEVEL, "z.key", 5) == 1);
	TEST_CHECK (KPLog_Once (LO_CLIENT_LEVEL, "z.key", 5) == 0);
	clear_all ();
}

static void test_growth_keeps_keys (void)
{
	unsigned	i;
	int			wrong = 0;

	for (i = 0; i < 1000; i++)
		wrong += KPLog_Once (LO_SERVER_LEVEL, "g.key", i) != 1;
	TEST_CHECK (wrong == 0);
	for (i = 0; i < 1000; i++)
		wrong += KPLog_Once (LO_SERVER_LEVEL, "g.key", i) != 0;
	TEST_CHECK (wrong == 0);
	clear_all ();
}

static void test_full_scope (void)
{
	unsigned	i;
	int			wrong = 0;

	for (i = 0; i < LOG_ONCE_MAX; i++)
		wrong += KPLog_Once (LO_RUN, "f.key", i) != 1;
	TEST_CHECK (wrong == 0);
	for (i = 0; i < LOG_ONCE_MAX; i++)
		wrong += KPLog_Once (LO_RUN, "f.key", i) != 0;
	TEST_CHECK (wrong == 0);

	// a new key is never kept: it answers 1 each time
	TEST_CHECK (KPLog_Once (LO_RUN, "f.new", 0) == 1);
	TEST_CHECK (KPLog_Once (LO_RUN, "f.new", 0) == 1);
	TEST_CHECK (KPLog_Once (LO_RUN, "f.key", 7) == 0);

	// another scope is not full
	TEST_CHECK (KPLog_Once (LO_SERVER_LEVEL, "f.new", 0) == 1);
	TEST_CHECK (KPLog_Once (LO_SERVER_LEVEL, "f.new", 0) == 0);

	KPLog_OnceClear (LO_RUN);
	TEST_CHECK (KPLog_Once (LO_RUN, "f.new", 0) == 1);
	TEST_CHECK (KPLog_Once (LO_RUN, "f.new", 0) == 0);
	clear_all ();
}

static void test_bad_input (void)
{
	TEST_CHECK (KPLog_Once (LO_NUM, "b.key", 0) == 1);
	TEST_CHECK (KPLog_Once (LO_NUM, "b.key", 0) == 1);
	TEST_CHECK (KPLog_Once (LO_RUN, NULL, 0) == 1);
	TEST_CHECK (KPLog_Once (LO_RUN, NULL, 0) == 1);
	TEST_CHECK (KPLog_Once (LO_RUN, "", 0) == 1);
	TEST_CHECK (KPLog_Once (LO_RUN, "", 0) == 0);
	KPLog_OnceClear (LO_NUM);
	TEST_CHECK (KPLog_Once (LO_RUN, "b.key", 0) == 1);
	clear_all ();
}

TEST_LIST = {
	{ "first_then_again", test_first_then_again },
	{ "key_and_index", test_key_and_index },
	{ "scopes_apart", test_scopes_apart },
	{ "clear_one_scope", test_clear_one_scope },
	{ "clear_empty", test_clear_empty },
	{ "ask_after_clear", test_ask_after_clear },
	{ "growth_keeps_keys", test_growth_keeps_keys },
	{ "full_scope", test_full_scope },
	{ "bad_input", test_bad_input },
	{ NULL, NULL }
};
