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
// unit tests of the server's movement extension for game libraries (server/sv_move.c, game/kp_move.h), with the real
// movelevel and movement modules' bridge and the declaring test module (movedecl.h: by default modes 16 and 17, a float
// word and an integer word). The server's slots are fakes here: SV_ClientMoveValues and SV_ClientMoveState answer for
// the slots that hold an accepted connection. The wide calls are stand-ins that count their calls (unit.movewide tests
// the real ones). Float words are written and compared as bits.
//
// Partitions (function, partition, case):
//
//   SV_MoveRegister        one name, KP_DRAFT_MOVE_1; size the table's; every call present        registered
//                          a table cut short before a call: that call and the later ones absent  cut_short
//                          each wide member reaches its function                                 wide_members
//   ModuleRuns             no module (none named, or the named one refused), whatever the        runs_no_module
//                          arguments: NO_MODULE
//                          -1, 256, the 32-bit ends, runs NULL: BAD_VALUE; the declared types    runs_declared
//                          16 and 17: 1; 0, 9, 10, 15, 18 and 255: 0
//                          a module that declares an engine type (0) runs it, not the others     runs_engine_type
//                          a new game's module: the answers follow it, NO_MODULE in between      runs_module_change
//   ModuleDeclares         no module: NO_MODULE; a NULL count: BAD_VALUE; a failure writes none  declares_statuses
//                          the counts a module declares; 16, 0 and 0 for one that declares none  declares_counts
//   ValuesSet, ValuesGet   no module, then client -1, maxclients, a slot with no connection,     values_statuses
//                          then values NULL, in that order; a failure changes nothing
//                          every value written and read back; other slots left                   values_set_get
//   StateGet, StateSet     no module: NO_MODULE; client -1, maxclients, a slot with no           state_statuses
//                          connection: BAD_CLIENT; count -1 and 65, words NULL with a count,
//                          mode NULL (Get), mode -1 and 256 (Set), a float word not finite
//                          (Set): BAD_VALUE; count 0 with words NULL, count 64: OK; a failed
//                          call changes nothing
//   StateGet               the record two steps of mode 16 left                                  state_after_step
//   StateSet               a step of the same mode reads what Set wrote; of another, zeros       state_then_step
//                          NaN and infinities in the float word refused, in the integer word     state_nonfinite
//                          kept
#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../server/server.h"
#include "../../server/sv_move.h"
#include "../../qcommon/movelevel.h"
#include "../../qcommon/kpmovecode.h"
#include "movedecl.h"
#include "../movecode/move_wasm.h"

#define TEST_SLOTS	4
#define COUNT(a)	((int)(sizeof(a) / sizeof((a)[0])))

static int				registrations;		// SV_RegisterExtension's calls, and the last one's arguments
static const char		*registered_name;
static const void		*registered_table;
static qboolean			fake_connected[TEST_SLOTS];
static int				fake_values[TEST_SLOTS][PM_NUM_VALUES];
static pmstate_t		fake_state[TEST_SLOTS];
static int				wide_calls[3];		// how often each wide stand-in was called, in the table's order

void SV_RegisterExtension (const char *name, const void *table)
{
	registrations++;
	registered_name = name;
	registered_table = table;
}

int *SV_ClientMoveValues (int client)
{
	if (client < 0 || client >= TEST_SLOTS || !fake_connected[client])
		return NULL;
	return fake_values[client];
}

pmstate_t *SV_ClientMoveState (int client)
{
	if (client < 0 || client >= TEST_SLOTS || !fake_connected[client])
		return NULL;
	return &fake_state[client];
}

int32_t KP_EXT_CALL SV_MoveWideDeclareLevel (const kp_move_wide_level_t *level)
{
	wide_calls[0]++;
	return KP_MOVE_OK;
}

int32_t KP_EXT_CALL SV_MoveWideSetPos (int32_t client, const kp_move_wide_pos_t *pos)
{
	wide_calls[1]++;
	return KP_MOVE_OK;
}

int32_t KP_EXT_CALL SV_MoveWidePmove (int32_t client, kp_move_wide_pmove_t *pm, const kp_move_wide_world_t *move_world)
{
	wide_calls[2]++;
	return KP_MOVE_OK;
}

// the table SV_MoveRegister gives
static const kp_move_draft1_t *Table (void)
{
	SV_MoveRegister ();
	return registered_table;
}

// no module, no file, every slot empty, the log empty
static void Reset (void)
{
	Movelevel_ServerStop ();
	Fake_Reset ();
	FakeFS_Reset ();
	memset (fake_connected, 0, sizeof(fake_connected));
	memset (fake_values, 0, sizeof(fake_values));
	memset (fake_state, 0, sizeof(fake_state));
}

// starts a game whose server runs the declaring test module (variant), added at path: it declares modes[0] to
// modes[count - 1], or the default types when modes is NULL. Slot 0 holds a connection
static void Start (const char *path, const int32_t *modes, int count, int variant)
{
	kpm_decl_t	d;
	byte		data[MOVEDECL_MAX];
	int			length;

	Movedecl_Default (&d);
	if (modes)
	{
		d.num_modes = count;
		memcpy (d.modes, modes, (size_t)count * sizeof(d.modes[0]));
	}
	length = Movedecl_Make (data, &d, variant);
	FakeFS_Add (path, data, length, false);
	TEST_ASSERT (Movelevel_ServerStart (path, NULL) == Movelevel_Server);
	fake_connected[0] = true;
}

// ---- the table ----

// one name is registered, KP_DRAFT_MOVE_1; size is the table's, and every call is there
static void test_registered (void)
{
	const kp_move_draft1_t	*t;

	registrations = 0;
	registered_name = NULL;
	registered_table = NULL;
	SV_MoveRegister ();
	t = registered_table;
	TEST_CHECK (registrations == 1 && registered_name && !strcmp (registered_name, KP_MOVE_DRAFT1));
	TEST_ASSERT (t != NULL);
	TEST_CHECK (t->size == (int32_t)sizeof(kp_move_draft1_t));
	TEST_CHECK (KP_MOVE_HAS (t, ModuleRuns) && t->ModuleRuns);
	TEST_CHECK (KP_MOVE_HAS (t, ValuesSet) && t->ValuesSet && KP_MOVE_HAS (t, ValuesGet) && t->ValuesGet);
	TEST_CHECK (KP_MOVE_HAS (t, StateGet) && t->StateGet && KP_MOVE_HAS (t, StateSet) && t->StateSet);
	TEST_CHECK (KP_MOVE_HAS (t, WideDeclareLevel) && t->WideDeclareLevel);
	TEST_CHECK (KP_MOVE_HAS (t, WideSetPos) && t->WideSetPos && KP_MOVE_HAS (t, WidePmove) && t->WidePmove);
	TEST_CHECK (KP_MOVE_HAS (t, ModuleDeclares) && t->ModuleDeclares);
}

// a call's place in the table: the offset of its first byte and of the byte after its last
#define CUT_AT(member)	{ offsetof (kp_move_draft1_t, member), \
	offsetof (kp_move_draft1_t, member) + sizeof(((kp_move_draft1_t *)0)->member) }

// a table whose size ends inside a call, or just before it, has every call before that one and none from it on; a
// NULL table has none
static void test_cut_short (void)
{
	static const struct
	{
		size_t	start, end;
	} calls[] = { CUT_AT (ModuleRuns), CUT_AT (ValuesSet), CUT_AT (ValuesGet), CUT_AT (StateGet), CUT_AT (StateSet),
		CUT_AT (WideDeclareLevel), CUT_AT (WideSetPos), CUT_AT (WidePmove), CUT_AT (ModuleDeclares) };
	kp_move_draft1_t	t = *Table ();
	qboolean			has[COUNT (calls)];
	int					cut, i;

	for (cut = 0; cut < COUNT (calls); cut++)
	{
		t.size = (int32_t)calls[cut].end - 1;
		has[0] = KP_MOVE_HAS (&t, ModuleRuns);
		has[1] = KP_MOVE_HAS (&t, ValuesSet);
		has[2] = KP_MOVE_HAS (&t, ValuesGet);
		has[3] = KP_MOVE_HAS (&t, StateGet);
		has[4] = KP_MOVE_HAS (&t, StateSet);
		has[5] = KP_MOVE_HAS (&t, WideDeclareLevel);
		has[6] = KP_MOVE_HAS (&t, WideSetPos);
		has[7] = KP_MOVE_HAS (&t, WidePmove);
		has[8] = KP_MOVE_HAS (&t, ModuleDeclares);
		for (i = 0; i < COUNT (calls); i++)
		{
			TEST_CHECK (has[i] == (i < cut));
			TEST_MSG ("size %d: call %d", (int)t.size, i);
		}
		t.size = (int32_t)calls[cut].start;
		TEST_CHECK (!KP_MOVE_HAS (&t, ModuleDeclares) && KP_MOVE_HAS (&t, ModuleRuns) == (cut > 0));
	}
	t.size = 0;
	TEST_CHECK (!KP_MOVE_HAS (&t, ModuleRuns));
	t.size = -1;
	TEST_CHECK (!KP_MOVE_HAS (&t, ModuleRuns));
	TEST_CHECK (!KP_MOVE_HAS ((const kp_move_draft1_t *)NULL, ModuleRuns));
}

// each wide member of the table calls its own function (a stand-in here), once
static void test_wide_members (void)
{
	const kp_move_draft1_t	*t = Table ();

	memset (wide_calls, 0, sizeof(wide_calls));
	TEST_CHECK (t->WideDeclareLevel (NULL) == KP_MOVE_OK);
	TEST_CHECK (wide_calls[0] == 1 && !wide_calls[1] && !wide_calls[2]);
	TEST_CHECK (t->WideSetPos (0, NULL) == KP_MOVE_OK);
	TEST_CHECK (wide_calls[0] == 1 && wide_calls[1] == 1 && !wide_calls[2]);
	TEST_CHECK (t->WidePmove (0, NULL, NULL) == KP_MOVE_OK);
	TEST_CHECK (wide_calls[0] == 1 && wide_calls[1] == 1 && wide_calls[2] == 1);
}

// ---- ModuleRuns ----

static const int32_t	bad_types[] = { -1, PM_MODE_LAST + 1, INT32_MIN, INT32_MAX };
static const int32_t	modes_16_17[] = { 16, 17 };

// checks that ModuleRuns answers status for each of the count types: when OK it writes runs, otherwise nothing
static void Runs (const int32_t *types, int count, int32_t status, int32_t runs)
{
	const kp_move_draft1_t	*t = Table ();
	int32_t		got, answer;
	int			i;

	for (i = 0; i < count; i++)
	{
		answer = -7;
		got = t->ModuleRuns (types[i], &answer);
		TEST_CHECK (got == status && answer == (status == KP_MOVE_OK ? runs : -7));
		TEST_MSG ("type %d: status %d, runs %d", (int)types[i], (int)got, (int)answer);
	}
}

// with no module named, and with a named module the server refused, every type answers NO_MODULE, a bad one too
static void test_runs_no_module (void)
{
	static const int32_t	types[] = { 0, 9, 16, 17, PM_MODE_LAST };
	static const byte		not_a_module[] = { 'n', 'o', 't', ' ', 'w', 'a', 's', 'm' };

	Reset ();
	Runs (types, COUNT (types), KP_MOVE_NO_MODULE, 0);
	Runs (bad_types, COUNT (bad_types), KP_MOVE_NO_MODULE, 0);
	TEST_CHECK (Table ()->ModuleRuns (16, NULL) == KP_MOVE_NO_MODULE);

	TEST_CHECK (Movelevel_ServerStart ("", NULL) == Pmove);
	Runs (types, COUNT (types), KP_MOVE_NO_MODULE, 0);

	FakeFS_Add ("move/bad.wasm", not_a_module, (int)sizeof(not_a_module), false);
	TEST_CHECK (Movelevel_ServerStart ("move/bad.wasm", NULL) == Pmove);
	Runs (types, COUNT (types), KP_MOVE_NO_MODULE, 0);
	Runs (bad_types, COUNT (bad_types), KP_MOVE_NO_MODULE, 0);
	Reset ();
}

// a module that declares 16 and 17 runs those; every other type from 0 to 255 is the engine's; the rest are refused
static void test_runs_declared (void)
{
	static const int32_t	engine[] = { 0, 9, 10, 15, 18, PM_MODE_LAST };

	Reset ();
	Start ("move/d.wasm", modes_16_17, COUNT (modes_16_17), MOVEDECL_COUNTER);
	Runs (bad_types, COUNT (bad_types), KP_MOVE_BAD_VALUE, 0);
	TEST_CHECK (Table ()->ModuleRuns (16, NULL) == KP_MOVE_BAD_VALUE);
	Runs (modes_16_17, COUNT (modes_16_17), KP_MOVE_OK, 1);
	Runs (engine, COUNT (engine), KP_MOVE_OK, 0);
	Reset ();
}

// a module that declares the engine's PM_NORMAL (0) and 16 runs those two and no other type
static void test_runs_engine_type (void)
{
	static const int32_t	declared[] = { 0, 16 };
	static const int32_t	others[] = { 1, 9, 17 };

	Reset ();
	Start ("move/n.wasm", declared, COUNT (declared), MOVEDECL_COUNTER);
	Runs (declared, COUNT (declared), KP_MOVE_OK, 1);
	Runs (others, COUNT (others), KP_MOVE_OK, 0);
	Reset ();
}

// each game's module gives that game's answers: a game with 16 and 17, the end of that game (no module), a game with 20
static void test_runs_module_change (void)
{
	static const int32_t	second[] = { 20 };

	Reset ();
	Start ("move/a.wasm", modes_16_17, COUNT (modes_16_17), MOVEDECL_COUNTER);
	Runs (modes_16_17, COUNT (modes_16_17), KP_MOVE_OK, 1);
	Runs (second, COUNT (second), KP_MOVE_OK, 0);

	Movelevel_ServerStop ();
	Runs (modes_16_17, COUNT (modes_16_17), KP_MOVE_NO_MODULE, 0);

	Start ("move/b.wasm", second, COUNT (second), MOVEDECL_COUNTER);
	Runs (modes_16_17, COUNT (modes_16_17), KP_MOVE_OK, 0);
	Runs (second, COUNT (second), KP_MOVE_OK, 1);
	Reset ();
}

// ---- ModuleDeclares ----

// checks ModuleDeclares's answer: status, and when OK the three counts; a failure writes none of them
static void Declares (int32_t status, int32_t values, int32_t floats, int32_t ints)
{
	int32_t		got, v = -7, f = -7, i = -7;

	got = Table ()->ModuleDeclares (&v, &f, &i);
	if (status == KP_MOVE_OK)
		TEST_CHECK (got == KP_MOVE_OK && v == values && f == floats && i == ints);
	else
		TEST_CHECK (got == status && v == -7 && f == -7 && i == -7);
	TEST_MSG ("status %d: %d values, %d float and %d integer words", (int)got, (int)v, (int)f, (int)i);
}

// no module: NO_MODULE, NULL counts too; with a module, any NULL count: BAD_VALUE, and nothing written
static void test_declares_statuses (void)
{
	const kp_move_draft1_t	*t = Table ();
	int32_t					v = -7, f = -7, i = -7;

	Reset ();
	Declares (KP_MOVE_NO_MODULE, 0, 0, 0);
	TEST_CHECK (t->ModuleDeclares (NULL, NULL, NULL) == KP_MOVE_NO_MODULE);
	Start ("move/d.wasm", NULL, 0, MOVEDECL_COUNTER);
	TEST_CHECK (t->ModuleDeclares (NULL, &f, &i) == KP_MOVE_BAD_VALUE);
	TEST_CHECK (t->ModuleDeclares (&v, NULL, &i) == KP_MOVE_BAD_VALUE);
	TEST_CHECK (t->ModuleDeclares (&v, &f, NULL) == KP_MOVE_BAD_VALUE);
	TEST_CHECK (v == -7 && f == -7 && i == -7);
	Movelevel_ServerStop ();
	Declares (KP_MOVE_NO_MODULE, 0, 0, 0);
	Reset ();
}

// the counts are the module's own: the test module's 2, 1 and 1, a module with other counts, and 16, 0 and 0 for the
// reference module, which declares nothing
static void test_declares_counts (void)
{
	kpm_decl_t	d;
	byte		data[MOVEDECL_MAX];
	int			length;

	Reset ();
	Start ("move/d.wasm", NULL, 0, MOVEDECL_COUNTER);
	Declares (KP_MOVE_OK, 2, 1, 1);
	Reset ();

	Movedecl_Default (&d);
	d.num_values = 0;
	d.state_floats = 3;
	d.state_ints = 0;
	length = Movedecl_Make (data, &d, MOVEDECL_COUNTER);
	FakeFS_Add ("move/c.wasm", data, length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/c.wasm", NULL) == Movelevel_Server);
	Declares (KP_MOVE_OK, 0, 3, 0);
	Reset ();

	FakeFS_Add ("move/m.wasm", move_wasm, MOVE_WASM_LENGTH, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/m.wasm", NULL) == Movelevel_Server);
	Declares (KP_MOVE_OK, KP_MOVE_VALUES_COUNT, 0, 0);
	Reset ();
}

// ---- the values ----

// the statuses in the header's order: NO_MODULE before BAD_CLIENT before BAD_VALUE; a failure changes nothing
static void test_values_statuses (void)
{
	const kp_move_draft1_t	*t = Table ();
	kp_move_values_t		v;
	int						i;

	Reset ();
	fake_connected[1] = true;
	for (i = 0; i < KP_MOVE_VALUES_COUNT; i++)
		v.v[i] = 100 + i;
	TEST_CHECK (t->ValuesSet (1, &v) == KP_MOVE_NO_MODULE);
	TEST_CHECK (t->ValuesSet (-1, NULL) == KP_MOVE_NO_MODULE);
	TEST_CHECK (t->ValuesGet (1, &v) == KP_MOVE_NO_MODULE && v.v[0] == 100);

	Start ("move/d.wasm", NULL, 0, MOVEDECL_COUNTER);
	fake_connected[0] = false;
	TEST_CHECK (t->ValuesSet (-1, NULL) == KP_MOVE_BAD_CLIENT);
	TEST_CHECK (t->ValuesSet (TEST_SLOTS, &v) == KP_MOVE_BAD_CLIENT);
	TEST_CHECK (t->ValuesSet (0, &v) == KP_MOVE_BAD_CLIENT);		// a slot with no accepted connection
	TEST_CHECK (t->ValuesGet (2, &v) == KP_MOVE_BAD_CLIENT);
	TEST_CHECK (t->ValuesSet (1, NULL) == KP_MOVE_BAD_VALUE);
	TEST_CHECK (t->ValuesGet (1, NULL) == KP_MOVE_BAD_VALUE);
	for (i = 0; i < TEST_SLOTS; i++)
		TEST_CHECK (!fake_values[i][0] && !fake_values[i][PM_NUM_VALUES - 1]);
	Reset ();
}

// ValuesSet writes the slot's values, every one of them, and ValuesGet reads them back; other slots are left
static void test_values_set_get (void)
{
	const kp_move_draft1_t	*t = Table ();
	kp_move_values_t		v, back;
	int						i;

	Reset ();
	Start ("move/d.wasm", NULL, 0, MOVEDECL_COUNTER);
	fake_connected[1] = true;
	for (i = 0; i < KP_MOVE_VALUES_COUNT; i++)
		v.v[i] = i % 2 ? INT32_MIN + i : INT32_MAX - i;
	TEST_CHECK (t->ValuesSet (1, &v) == KP_MOVE_OK);
	TEST_CHECK (!memcmp (fake_values[1], v.v, sizeof(v.v)));
	TEST_CHECK (!fake_values[0][0] && !fake_values[2][0]);
	memset (&back, 0x55, sizeof(back));
	TEST_CHECK (t->ValuesGet (1, &back) == KP_MOVE_OK);
	TEST_CHECK (!memcmp (&back, &v, sizeof(v)));
	Reset ();
}

// ---- the state record ----

// the bits of the floats 1.0, 2.0 and 3.0
#define WORD_ONE	0x3F800000
#define WORD_TWO	0x40000000
#define WORD_THREE	0x40400000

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

// one command of slot 0's player, with movement type pm_type and value0 as its first movement value, run as the
// server runs the game library's ClientThink and the gi.Pmove inside it
static void Step (int pm_type, int value0)
{
	int		values[PM_NUM_VALUES];
	pmove_t	pm;

	memset (values, 0, sizeof(values));
	values[0] = value0;
	memset (&pm, 0, sizeof(pm));
	PM_SetType (&pm.s, pm_type);
	pm.cmd.msec = 50;
	pm.trace = Open_Trace;
	pm.pointcontents = No_Contents;
	Movelevel_ServerPlayer (NULL, false, values, SV_ClientMoveState (0));
	Movelevel_Server (&pm);
	Movelevel_ServerPlayer (NULL, false, NULL, NULL);
	TEST_CHECK (pm.viewheight == 7);
}

// StateGet and StateSet with these arguments must both answer status, and leave every slot's record and StateGet's
// outputs as they were
static void Refused (int status, int client, qboolean pass_mode, int setmode, qboolean pass_words, int count)
{
	const kp_move_draft1_t	*t = Table ();
	int32_t		buf[KP_MOVE_STATE_WORDS + 1], mode = -7;
	pmstate_t	before[TEST_SLOTS];
	int			i;

	memcpy (before, fake_state, sizeof(before));
	for (i = 0; i < KP_MOVE_STATE_WORDS + 1; i++)
		buf[i] = -7;
	TEST_CHECK (t->StateGet (client, pass_mode ? &mode : NULL, pass_words ? buf : NULL, count) == status);
	TEST_CHECK (mode == -7 && buf[0] == -7 && buf[KP_MOVE_STATE_WORDS] == -7);
	TEST_CHECK (t->StateSet (client, setmode, pass_words ? buf : NULL, count) == status);
	TEST_CHECK (!memcmp (before, fake_state, sizeof(before)));
	TEST_MSG ("status %d: client %d, count %d", status, client, count);
}

// every status in the header's order, for StateGet and StateSet; a failed call changes nothing
static void test_state_statuses (void)
{
	const kp_move_draft1_t	*t = Table ();
	int32_t		words[KP_MOVE_STATE_WORDS], mode;
	int			i;

	Reset ();
	fake_connected[0] = true;
	fake_state[0].mode = 16;
	fake_state[0].words[1] = 5;
	Refused (KP_MOVE_NO_MODULE, 0, true, 16, true, 2);
	Refused (KP_MOVE_NO_MODULE, -1, false, 999, false, 99);

	Start ("move/d.wasm", NULL, 0, MOVEDECL_COUNTER);
	fake_state[0].mode = 16;
	fake_state[0].words[1] = 5;
	Refused (KP_MOVE_BAD_CLIENT, -1, true, 16, true, 2);
	Refused (KP_MOVE_BAD_CLIENT, TEST_SLOTS, true, 16, true, 2);
	Refused (KP_MOVE_BAD_CLIENT, 1, true, 16, true, 2);
	Refused (KP_MOVE_BAD_CLIENT, 1, false, -1, false, -1);		// BAD_CLIENT comes before any BAD_VALUE
	Refused (KP_MOVE_BAD_VALUE, 0, true, 16, true, -1);
	Refused (KP_MOVE_BAD_VALUE, 0, true, 16, true, KP_MOVE_STATE_WORDS + 1);
	Refused (KP_MOVE_BAD_VALUE, 0, true, 16, false, 1);
	TEST_CHECK (t->StateGet (0, NULL, words, 2) == KP_MOVE_BAD_VALUE);
	TEST_CHECK (t->StateSet (0, -1, words, 2) == KP_MOVE_BAD_VALUE);
	TEST_CHECK (t->StateSet (0, PM_MODE_LAST + 1, words, 2) == KP_MOVE_BAD_VALUE);
	memset (words, 0, sizeof(words));
	words[0] = 0x7F800000;
	TEST_CHECK (t->StateSet (0, 16, words, 1) == KP_MOVE_BAD_VALUE);
	TEST_CHECK (fake_state[0].mode == 16 && fake_state[0].words[0] == 0 && fake_state[0].words[1] == 5);

	// OK: count 0 with no words gives the mode only; 64 words in and out
	mode = -1;
	TEST_CHECK (t->StateGet (0, &mode, NULL, 0) == KP_MOVE_OK && mode == 16);
	for (i = 0; i < KP_MOVE_STATE_WORDS; i++)
		words[i] = i + 1;
	TEST_CHECK (t->StateSet (0, PM_MODE_LAST, words, KP_MOVE_STATE_WORDS) == KP_MOVE_OK);
	memset (words, 0, sizeof(words));
	TEST_CHECK (t->StateGet (0, &mode, words, KP_MOVE_STATE_WORDS) == KP_MOVE_OK && mode == PM_MODE_LAST);
	TEST_CHECK (words[0] == 1 && words[KP_MOVE_STATE_WORDS - 1] == KP_MOVE_STATE_WORDS);
	TEST_CHECK (t->StateSet (0, 0, NULL, 0) == KP_MOVE_OK);
	TEST_CHECK (fake_state[0].mode == 0 && !fake_state[0].words[0] && !fake_state[0].words[KP_MOVE_STATE_WORDS - 1]);
	Reset ();
}

// two steps of mode 16 from a fresh slot: StateGet gives mode 16 and the counter's words
static void test_state_after_step (void)
{
	int32_t	words[2], mode;

	Reset ();
	Start ("move/d.wasm", NULL, 0, MOVEDECL_COUNTER);
	Step (16, 0);
	Step (16, 0);
	TEST_CHECK (Table ()->StateGet (0, &mode, words, 2) == KP_MOVE_OK);
	TEST_CHECK (mode == 16 && words[0] == WORD_TWO && words[1] == 2);
	Reset ();
}

// a step of the mode StateSet gave reads its words; a step of another mode reads zeros (and makes the record its own)
static void test_state_then_step (void)
{
	const kp_move_draft1_t	*t;
	int32_t		words[2] = { WORD_TWO, 40 }, mode;

	Reset ();
	Start ("move/d.wasm", NULL, 0, MOVEDECL_COUNTER);
	t = Table ();
	TEST_CHECK (t->StateSet (0, 16, words, 2) == KP_MOVE_OK);
	Step (16, 5);
	TEST_CHECK (t->StateGet (0, &mode, words, 2) == KP_MOVE_OK);
	TEST_CHECK (mode == 16 && words[0] == WORD_THREE && words[1] == 46);

	words[0] = WORD_TWO;
	words[1] = 40;
	TEST_CHECK (t->StateSet (0, 17, words, 2) == KP_MOVE_OK);
	Step (16, 5);
	TEST_CHECK (t->StateGet (0, &mode, words, 2) == KP_MOVE_OK);
	TEST_CHECK (mode == 16 && words[0] == WORD_ONE && words[1] == 6);
	Reset ();
}

// a float word that is not finite is refused, and the same bits in the integer word are kept
static void test_state_nonfinite (void)
{
	static const int32_t	bad[] = { 0x7FC00000, 0x7F800000, (int32_t)0xFF800000 };
	const kp_move_draft1_t	*t;
	int32_t		words[2], got[2], mode;
	int			i;

	Reset ();
	Start ("move/d.wasm", NULL, 0, MOVEDECL_COUNTER);
	t = Table ();
	for (i = 0; i < COUNT (bad); i++)
	{
		words[0] = bad[i];
		words[1] = 0;
		TEST_CHECK (t->StateSet (0, 16, words, 2) == KP_MOVE_BAD_VALUE);
		TEST_CHECK (fake_state[0].mode == 0 && !fake_state[0].words[0]);
		words[0] = WORD_ONE;
		words[1] = bad[i];
		TEST_CHECK (t->StateSet (0, 16, words, 2) == KP_MOVE_OK);
		TEST_CHECK (t->StateGet (0, &mode, got, 2) == KP_MOVE_OK && mode == 16 && got[0] == WORD_ONE
			&& got[1] == bad[i]);
		TEST_CHECK (t->StateSet (0, 0, NULL, 0) == KP_MOVE_OK);
		TEST_MSG ("bits %08x", (unsigned)bad[i]);
	}
	Reset ();
}

TEST_LIST = {
	{ "registered", test_registered },
	{ "cut_short", test_cut_short },
	{ "wide_members", test_wide_members },
	{ "runs_no_module", test_runs_no_module },
	{ "runs_declared", test_runs_declared },
	{ "runs_engine_type", test_runs_engine_type },
	{ "runs_module_change", test_runs_module_change },
	{ "declares_statuses", test_declares_statuses },
	{ "declares_counts", test_declares_counts },
	{ "values_statuses", test_values_statuses },
	{ "values_set_get", test_values_set_get },
	{ "state_statuses", test_state_statuses },
	{ "state_after_step", test_state_after_step },
	{ "state_then_step", test_state_then_step },
	{ "state_nonfinite", test_state_nonfinite },
	{ NULL, NULL }
};
