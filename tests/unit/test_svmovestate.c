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
// unit tests of the server's side of the movement state record (server/sv_movestate.c, game/kp_move_state.h), with the
// real movelevel and movement modules' bridge and the declaring test module (movedecl.h: modes 16 and 17, a float word
// and an integer word). The server's slots are fakes here: SV_ClientMoveState answers for the slots that hold an
// accepted connection. Float words are written and compared as bits.
//
// Partitions (function, partition, case):
//
//   SV_MoveStateRegister   the name and both functions                                          registered
//   Get, Set               no module, whatever the other arguments: NO_MODULE                   statuses
//                          client -1, maxclients, a slot with no connection: BAD_CLIENT
//                          count -1 and 65, words NULL with a count, mode NULL (Get), mode -1
//                          and 256 (Set), a float word not finite (Set): BAD_VALUE
//                          count 0 with words NULL, count 64: OK; a failed call changes nothing
//   Get                    the record two steps of mode 16 left                                 get_after_step
//   Set                    a step of the same mode reads what Set wrote; of another, zeros      set_then_step
//                          NaN and infinities in the float word refused, in the integer word    set_nonfinite
//                          kept
#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../server/server.h"
#include "../../qcommon/movelevel.h"
#include "../../qcommon/kpmovecode.h"
#include "../../game/kp_move_state.h"
#include "movedecl.h"

#define TEST_SLOTS	4

static const char		*registered_name;	// what SV_MoveStateRegister registered
static const void		*registered_table;
static qboolean			fake_connected[TEST_SLOTS];
static pmstate_t		fake_state[TEST_SLOTS];

void SV_RegisterExtension (const char *name, const void *table)
{
	registered_name = name;
	registered_table = table;
}

pmstate_t *SV_ClientMoveState (int client)
{
	if (client < 0 || client >= TEST_SLOTS || !fake_connected[client])
		return NULL;
	return &fake_state[client];
}

// the extension is registered under its name, with both functions
static void test_registered (void)
{
	const kp_move_state_draft1_t	*t;

	registered_name = NULL;
	registered_table = NULL;
	SV_MoveStateRegister ();
	t = registered_table;
	TEST_CHECK (registered_name && !strcmp (registered_name, KP_MOVE_STATE_DRAFT1));
	TEST_CHECK (t && t->Get && t->Set);
}

#define WORD_ONE	0x3F800000		// 1.0f, 2.0f and 3.0f
#define WORD_TWO	0x40000000
#define WORD_THREE	0x40400000

// the table SV_MoveStateRegister gives
static const kp_move_state_draft1_t *Table (void)
{
	SV_MoveStateRegister ();
	return registered_table;
}

// no module, every slot empty, the log empty
static void Reset (void)
{
	Movelevel_ServerStop ();
	Fake_Reset ();
	FakeFS_Reset ();
	memset (fake_connected, 0, sizeof(fake_connected));
	memset (fake_state, 0, sizeof(fake_state));
}

// the declaring test module of variant runs on the server, and slot 0 holds a connection
static void Start (int variant)
{
	kpm_decl_t	d;
	byte		data[MOVEDECL_MAX];
	int			length;

	Movedecl_Default (&d);
	length = Movedecl_Make (data, &d, variant);
	FakeFS_Add ("move/d.wasm", data, length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/d.wasm") == Movelevel_Server);
	fake_connected[0] = true;
}

static trace_t Open_Trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	static csurface_t	surface;
	trace_t				t;

	memset (&t, 0, sizeof(t));
	t.fraction = 1;
	t.surface = &surface;
	VectorCopy (end, t.endpos);
	return t;
}

static int No_Contents (vec3_t point)
{
	return 0;
}

// one command of slot 0 in mode pm_type, with movement value 0 value0: the game library's ClientThink and its Pmove
static void Step (int pm_type, int value0)
{
	int		values[PM_NUM_VALUES];
	pmove_t	pm;

	memset (values, 0, sizeof(values));
	values[0] = value0;
	memset (&pm, 0, sizeof(pm));
	pm.s.pm_type = pm_type;		// NOLINT(clang-analyzer-optin.core.EnumCastOutOfRange): a type past pmtype_t's names
	pm.cmd.msec = 50;
	pm.trace = Open_Trace;
	pm.pointcontents = No_Contents;
	Movelevel_ServerPlayer (false, values, SV_ClientMoveState (0));
	Movelevel_Server (&pm);
	Movelevel_ServerPlayer (false, NULL, NULL);
	TEST_CHECK (pm.viewheight == 7);
}

// a Get and a Set that must fail with status, leaving the slot, and what Get writes, as they were
static void Refused (int status, int client, qboolean getmode, int setmode, qboolean words, int count)
{
	const kp_move_state_draft1_t	*t = Table ();
	int32_t		buf[KP_MOVE_STATE_WORDS + 1], mode = -7;
	pmstate_t	before[TEST_SLOTS];
	int			i;

	memcpy (before, fake_state, sizeof(before));
	for (i = 0; i < KP_MOVE_STATE_WORDS + 1; i++)
		buf[i] = -7;
	TEST_CHECK (t->Get (client, getmode ? &mode : NULL, words ? buf : NULL, count) == status);
	TEST_CHECK (mode == -7 && buf[0] == -7 && buf[KP_MOVE_STATE_WORDS] == -7);
	TEST_CHECK (t->Set (client, setmode, words ? buf : NULL, count) == status);
	TEST_CHECK (!memcmp (before, fake_state, sizeof(before)));
	TEST_MSG ("status %d: client %d, count %d", status, client, count);
}

// every status in the header's order, for Get and Set; a failed call changes nothing
static void test_statuses (void)
{
	const kp_move_state_draft1_t	*t = Table ();
	int32_t		words[KP_MOVE_STATE_WORDS], mode;
	int			i;

	Reset ();
	fake_connected[0] = true;
	fake_state[0].mode = 16;
	fake_state[0].words[1] = 5;
	Refused (KP_MOVE_STATE_NO_MODULE, 0, true, 16, true, 2);
	Refused (KP_MOVE_STATE_NO_MODULE, -1, false, 999, false, 99);

	Start (MOVEDECL_COUNTER);
	fake_state[0].mode = 16;
	fake_state[0].words[1] = 5;
	Refused (KP_MOVE_STATE_BAD_CLIENT, -1, true, 16, true, 2);
	Refused (KP_MOVE_STATE_BAD_CLIENT, TEST_SLOTS, true, 16, true, 2);
	Refused (KP_MOVE_STATE_BAD_CLIENT, 1, true, 16, true, 2);
	Refused (KP_MOVE_STATE_BAD_CLIENT, 1, false, -1, false, -1);		// before every value
	Refused (KP_MOVE_STATE_BAD_VALUE, 0, true, 16, true, -1);
	Refused (KP_MOVE_STATE_BAD_VALUE, 0, true, 16, true, KP_MOVE_STATE_WORDS + 1);
	Refused (KP_MOVE_STATE_BAD_VALUE, 0, true, 16, false, 1);
	TEST_CHECK (t->Get (0, NULL, words, 2) == KP_MOVE_STATE_BAD_VALUE);
	TEST_CHECK (t->Set (0, -1, words, 2) == KP_MOVE_STATE_BAD_VALUE);
	TEST_CHECK (t->Set (0, PM_MODE_LAST + 1, words, 2) == KP_MOVE_STATE_BAD_VALUE);
	memset (words, 0, sizeof(words));
	words[0] = 0x7F800000;
	TEST_CHECK (t->Set (0, 16, words, 1) == KP_MOVE_STATE_BAD_VALUE);
	TEST_CHECK (fake_state[0].mode == 16 && fake_state[0].words[0] == 0 && fake_state[0].words[1] == 5);

	// OK: count 0 with no words gives the mode only; 64 words in and out
	mode = -1;
	TEST_CHECK (t->Get (0, &mode, NULL, 0) == KP_MOVE_STATE_OK && mode == 16);
	for (i = 0; i < KP_MOVE_STATE_WORDS; i++)
		words[i] = i + 1;
	TEST_CHECK (t->Set (0, PM_MODE_LAST, words, KP_MOVE_STATE_WORDS) == KP_MOVE_STATE_OK);
	memset (words, 0, sizeof(words));
	TEST_CHECK (t->Get (0, &mode, words, KP_MOVE_STATE_WORDS) == KP_MOVE_STATE_OK && mode == PM_MODE_LAST);
	TEST_CHECK (words[0] == 1 && words[KP_MOVE_STATE_WORDS - 1] == KP_MOVE_STATE_WORDS);
	TEST_CHECK (t->Set (0, 0, NULL, 0) == KP_MOVE_STATE_OK);
	TEST_CHECK (fake_state[0].mode == 0 && !fake_state[0].words[0] && !fake_state[0].words[KP_MOVE_STATE_WORDS - 1]);
	Reset ();
}

// two steps of mode 16 from a fresh slot: Get gives mode 16 and the counter's words
static void test_get_after_step (void)
{
	int32_t	words[2], mode;

	Reset ();
	Start (MOVEDECL_COUNTER);
	Step (16, 0);
	Step (16, 0);
	TEST_CHECK (Table ()->Get (0, &mode, words, 2) == KP_MOVE_STATE_OK);
	TEST_CHECK (mode == 16 && words[0] == WORD_TWO && words[1] == 2);
	Reset ();
}

// a step of the mode Set gave reads its words; a step of another mode reads zeros (and makes the record its own)
static void test_set_then_step (void)
{
	const kp_move_state_draft1_t	*t;
	int32_t		words[2] = { WORD_TWO, 40 }, mode;

	Reset ();
	Start (MOVEDECL_COUNTER);
	t = Table ();
	TEST_CHECK (t->Set (0, 16, words, 2) == KP_MOVE_STATE_OK);
	Step (16, 5);
	TEST_CHECK (t->Get (0, &mode, words, 2) == KP_MOVE_STATE_OK);
	TEST_CHECK (mode == 16 && words[0] == WORD_THREE && words[1] == 46);

	words[0] = WORD_TWO;
	words[1] = 40;
	TEST_CHECK (t->Set (0, 17, words, 2) == KP_MOVE_STATE_OK);
	Step (16, 5);
	TEST_CHECK (t->Get (0, &mode, words, 2) == KP_MOVE_STATE_OK);
	TEST_CHECK (mode == 16 && words[0] == WORD_ONE && words[1] == 6);
	Reset ();
}

// a float word that is not finite is refused, and the same bits in the integer word are kept
static void test_set_nonfinite (void)
{
	static const int32_t	bad[] = { 0x7FC00000, 0x7F800000, (int32_t)0xFF800000 };
	const kp_move_state_draft1_t	*t;
	int32_t		words[2], got[2], mode;
	int			i;

	Reset ();
	Start (MOVEDECL_COUNTER);
	t = Table ();
	for (i = 0; i < 3; i++)
	{
		words[0] = bad[i];
		words[1] = 0;
		TEST_CHECK (t->Set (0, 16, words, 2) == KP_MOVE_STATE_BAD_VALUE);
		TEST_CHECK (fake_state[0].mode == 0 && !fake_state[0].words[0]);
		words[0] = WORD_ONE;
		words[1] = bad[i];
		TEST_CHECK (t->Set (0, 16, words, 2) == KP_MOVE_STATE_OK);
		TEST_CHECK (t->Get (0, &mode, got, 2) == KP_MOVE_STATE_OK && mode == 16 && got[0] == WORD_ONE && got[1] == bad[i]);
		TEST_CHECK (t->Set (0, 0, NULL, 0) == KP_MOVE_STATE_OK);
		TEST_MSG ("bits %08x", (unsigned)bad[i]);
	}
	Reset ();
}

TEST_LIST = {
	{ "registered", test_registered },
	{ "statuses", test_statuses },
	{ "get_after_step", test_get_after_step },
	{ "set_then_step", test_set_then_step },
	{ "set_nonfinite", test_set_nonfinite },
	{ NULL, NULL }
};
