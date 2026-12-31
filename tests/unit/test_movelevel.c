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
// unit tests of which player movement each side runs (qcommon/movelevel.c), with the real movement modules' bridge and
// runtime, on small modules and files the test adds
#include <stddef.h>

#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../qcommon/movelevel.h"
#include "../../qcommon/movecode.h"
#include "../../qcommon/kpmovecode.h"
#include "movedecl.h"
#include "../movecode/vehicle/vehicle_wasm.h"

// ---- the modules: the same types, imports, functions and memory (one page), then their exports and code ----

static const byte module_head[] = {
	0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,		// WebAssembly 1.0
	0x01, 0x20, 0x04,		// types: kp_trace, kp_pointcontents, () -> i32, () -> ()
	0x60, 0x0e, 0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x7f, 0x7f, 0x00,
	0x60, 0x03, 0x7d, 0x7d, 0x7d, 0x01, 0x7f,
	0x60, 0x00, 0x01, 0x7f,
	0x60, 0x00, 0x00,
	0x02, 0x27, 0x02,		// imports: env.kp_trace, env.kp_pointcontents
	0x03, 0x65, 0x6e, 0x76, 0x08, 0x6b, 0x70, 0x5f, 0x74, 0x72, 0x61, 0x63, 0x65, 0x00, 0x00,
	0x03, 0x65, 0x6e, 0x76, 0x10, 0x6b, 0x70, 0x5f, 0x70, 0x6f, 0x69, 0x6e, 0x74, 0x63, 0x6f, 0x6e, 0x74, 0x65, 0x6e,
	0x74, 0x73, 0x00, 0x01,
	0x03, 0x03, 0x02, 0x02, 0x03,		// functions 2 and 3: () -> i32, () -> ()
	0x05, 0x04, 0x01, 0x01, 0x01, 0x01,	// memory: one page, at least and at most
};

// memory, kp_io_offset (function 2), kp_move (function 3)
static const byte module_exports[] = {
	0x07, 0x23, 0x03,
	0x06, 0x6d, 0x65, 0x6d, 0x6f, 0x72, 0x79, 0x02, 0x00,
	0x0c, 0x6b, 0x70, 0x5f, 0x69, 0x6f, 0x5f, 0x6f, 0x66, 0x66, 0x73, 0x65, 0x74, 0x00, 0x02,
	0x07, 0x6b, 0x70, 0x5f, 0x6d, 0x6f, 0x76, 0x65, 0x00, 0x03,
};

// memory and kp_io_offset only: the check refuses a module without kp_move
static const byte module_exports_nomove[] = {
	0x07, 0x19, 0x02,
	0x06, 0x6d, 0x65, 0x6d, 0x6f, 0x72, 0x79, 0x02, 0x00,
	0x0c, 0x6b, 0x70, 0x5f, 0x69, 0x6f, 0x5f, 0x6f, 0x66, 0x66, 0x73, 0x65, 0x74, 0x00, 0x02,
};

// kp_io_offset: 1024; kp_move: out.s = in.s (14 words, 1024 -> 1196), out.viewheight (1196 + 200) = 7
static const byte module_code_copy[] = {
	0x0a, 0x32, 0x02,
	0x05, 0x00, 0x41, 0x80, 0x08, 0x0b,
	0x2a, 0x01, 0x01, 0x7f,
	0x03, 0x40, 0x20, 0x00, 0x20, 0x00, 0x28, 0x02, 0x80, 0x08, 0x36, 0x02, 0xac, 0x09,
	0x20, 0x00, 0x41, 0x04, 0x6a, 0x22, 0x00, 0x41, 0x38, 0x49, 0x0d, 0x00, 0x0b,
	0x41, 0x00, 0x43, 0x00, 0x00, 0xe0, 0x40, 0x38, 0x02, 0xf4, 0x0a, 0x0b,
};

// kp_io_offset: 1024; kp_move: out.s = in.s, out.s.pm_time (1196 + 32) = in.values[0] (1024 + 108)
static const byte module_code_value[] = {
	0x0a, 0x33, 0x02,
	0x05, 0x00, 0x41, 0x80, 0x08, 0x0b,
	0x2b, 0x01, 0x01, 0x7f,
	0x03, 0x40, 0x20, 0x00, 0x20, 0x00, 0x28, 0x02, 0x80, 0x08, 0x36, 0x02, 0xac, 0x09,
	0x20, 0x00, 0x41, 0x04, 0x6a, 0x22, 0x00, 0x41, 0x38, 0x49, 0x0d, 0x00, 0x0b,
	0x41, 0x00, 0x41, 0x00, 0x28, 0x02, 0xec, 0x08, 0x36, 0x02, 0xcc, 0x09, 0x0b,
};
_Static_assert (offsetof (kpm_io_t, out) == 1196 - 1024 && offsetof (kpm_io_t, in.values) == 1132 - 1024,
	"the modules' places");

// kp_io_offset: 1024; kp_move: unreachable (every step traps)
static const byte module_code_trap[] = {
	0x0a, 0x0b, 0x02,
	0x05, 0x00, 0x41, 0x80, 0x08, 0x0b,
	0x03, 0x00, 0x00, 0x0b,
};

#define MODULE_VIEWHEIGHT	7		// what the copying module writes as the view height

typedef struct
{
	byte	data[256];
	int		length;
	byte	hash[SHA256_BYTES];
} testmodule_t;

static testmodule_t Module_Make (const byte *exports, int exportslen, const byte *code, int codelen)
{
	testmodule_t	m;
	sha256_t		c;

	memcpy (m.data, module_head, sizeof(module_head));
	memcpy (m.data + sizeof(module_head), exports, exportslen);
	memcpy (m.data + sizeof(module_head) + exportslen, code, codelen);
	m.length = (int)sizeof(module_head) + exportslen + codelen;
	SHA256_Init (&c);
	SHA256_Update (&c, m.data, m.length);
	SHA256_Final (&c, m.hash);
	return m;
}

static testmodule_t Module_Copy (void)
{
	return Module_Make (module_exports, sizeof(module_exports), module_code_copy, sizeof(module_code_copy));
}

static testmodule_t Module_Value (void)
{
	return Module_Make (module_exports, sizeof(module_exports), module_code_value, sizeof(module_code_value));
}

static testmodule_t Module_Trap (void)
{
	return Module_Make (module_exports, sizeof(module_exports), module_code_trap, sizeof(module_code_trap));
}

static testmodule_t Module_NoMove (void)
{
	return Module_Make (module_exports_nomove, sizeof(module_exports_nomove), module_code_trap, sizeof(module_code_trap));
}

// ---- the world and the player ----

static csurface_t	no_surface;

static trace_t open_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	trace_t	t;

	memset (&t, 0, sizeof(t));
	t.fraction = 1;
	t.surface = &no_surface;
	VectorCopy (end, t.endpos);
	return t;
}

// a floor at z 0, of the entity floor_entity: a box whose bottom moves down through it stops on it
static byte	floor_entity;

static trace_t floor_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	trace_t	t = open_trace (start, mins, maxs, end);
	float	bottom = start[2] + mins[2];

	if (end[2] < start[2] && bottom >= 0 && end[2] + mins[2] < 0)
	{
		t.fraction = bottom / (start[2] - end[2]);
		t.endpos[0] = start[0] + t.fraction * (end[0] - start[0]);
		t.endpos[1] = start[1] + t.fraction * (end[1] - start[1]);
		t.endpos[2] = -mins[2];
		t.plane.normal[2] = 1;
		t.contents = CONTENTS_SOLID;
		t.ent = (struct edict_s *)&floor_entity;
	}
	return t;
}

static int no_contents (vec3_t point)
{
	return 0;
}

static pmove_t Player (void)
{
	pmove_t	pm;

	memset (&pm, 0, sizeof(pm));
	pm.s.pm_type = PM_NORMAL;
	pm.s.origin[0] = 80;
	pm.s.origin[2] = 200;
	pm.s.velocity[0] = 40;
	pm.s.gravity = 800;
	pm.cmd.msec = 50;
	pm.cmd.forwardmove = 200;
	pm.cmd.angles[YAW] = ANGLE2SHORT (90.0f);
	pm.trace = open_trace;
	pm.pointcontents = no_contents;
	return pm;
}

// the same state, member by member
static int Same_State (const pmove_state_t *a, const pmove_state_t *b)
{
	return a->pm_type == b->pm_type && !memcmp (a->origin, b->origin, sizeof(a->origin))
		&& !memcmp (a->velocity, b->velocity, sizeof(a->velocity)) && a->pm_flags == b->pm_flags
		&& a->pm_time == b->pm_time && a->gravity == b->gravity
		&& !memcmp (a->delta_angles, b->delta_angles, sizeof(a->delta_angles)) && a->runscale == b->runscale;
}

// the same state and results of a step, member by member
static int Same_Step (pmove_t *a, pmove_t *b)
{
	return Same_State (&a->s, &b->s) && VectorCompare (a->viewangles, b->viewangles) && a->viewheight == b->viewheight
		&& VectorCompare (a->mins, b->mins) && VectorCompare (a->maxs, b->maxs)
		&& a->numtouch == b->numtouch && a->groundentity == b->groundentity;
}

// move is the client's step for the engine's movement: PM_Step's result, the record untouched
static qboolean Is_Native (pmstepfn_t move)
{
	pmove_t		a = Player (), b = Player ();
	pmstep_t	sa, sb;
	pmstate_t	state, before;

	if (!move)
		return false;
	memset (&sa, 0, sizeof(sa));
	sb = sa;
	memset (&state, 0x55, sizeof(state));
	before = state;
	move (&a, &sa, &state, NULL);
	PM_Step (&b, &sb);
	return Same_Step (&a, &b) && !memcmp (&state, &before, sizeof(state));
}

// the server's step for WidePmove of a player it does not watch, as a step function
static void Server_Step (pmove_t *pm, pmstep_t *step, pmstate_t *state, const pmworld_t *world)
{
	Movelevel_ServerStep (pm, step, state, NULL);
}

// the server stopped, the client back on PM_Step, no file and the log empty and on
static void Reset (void)
{
	Movelevel_ServerStop ();
	Movelevel_ClientClear ();
	Fake_Reset ();
	FakeFS_Reset ();
	kplog_max[LA_SERVER] = kplog_max[LA_CLIENT] = kplog_max[LA_MOVE] = LL_DEBUG;
}

// ---- the server ----

// with no module named the server's game library runs Pmove; with none held, a stop does nothing and the module's slot
// runs Pmove too
static void test_server_no_module (void)
{
	const byte	*id;
	int			idlen;
	pmove_t		a = Player (), b = Player ();

	Reset ();
	TEST_CHECK (Movelevel_ServerStart ("", NULL) == Pmove);
	TEST_CHECK (!strcmp (Movelevel_ServerMovement (&id, &idlen), MOVELEVEL_PMOVE));
	TEST_CHECK (id == NULL && idlen == 0);
	TEST_CHECK (fake_log[0] == 0);
	Movelevel_ServerStop ();
	Movelevel_ServerStop ();
	TEST_CHECK (fake_zone_blocks == 0 && fake_log[0] == 0);

	Pmove (&a);
	Movelevel_Server (&b);
	TEST_CHECK (Same_Step (&a, &b) && a.s.origin[0] != 80);
}

// a module that is missing, too large or refused leaves Pmove, with a line and an event that say why
static void test_server_refused (void)
{
	static const char	*whys[] = { "not found", "more than", "refused" };
	testmodule_t		nomove = Module_NoMove ();
	byte				*big;
	const byte			*id;
	int					i, idlen, length;

	for (i = 0; i < 3; i++)
	{
		Reset ();
		if (i == 1)
		{
			big = calloc (1, KPM_MAX_FILE + 1);
			TEST_ASSERT (big != NULL);
			FakeFS_Add ("move/m.wasm", big, KPM_MAX_FILE + 1, false);
			free (big);
		}
		if (i == 2)
			FakeFS_Add ("move/m.wasm", nomove.data, nomove.length, false);
		TEST_CHECK (Movelevel_ServerStart ("move/m.wasm", NULL) == Pmove);
		TEST_CHECK (!strcmp (Movelevel_ServerMovement (&id, &idlen), MOVELEVEL_PMOVE));
		TEST_CHECK (Movelevel_ServerFile (&length, &id) == NULL && length == 0 && id == NULL);
		TEST_CHECK (strstr (fake_log, "move.module side=server source=\"move/m.wasm\"") != NULL);
		TEST_CHECK (strstr (fake_log, "result=refused") != NULL);
		TEST_CHECK (strstr (fake_log, whys[i]) != NULL);
		TEST_CHECK (fake_zone_blocks == 0);
		TEST_MSG ("case %d: %s", i, fake_log);
	}
	Reset ();
}

// a module that loads runs in Pmove's place; the level names it by its SHA-256 and the clients get its bytes as read
static void test_server_module (void)
{
	testmodule_t	m = Module_Copy ();
	const byte		*id, *hash, *file;
	int				idlen, length, blocks;
	pmove_t			pm;

	Reset ();
	FakeFS_Add ("move/m.wasm", m.data, m.length, false);
	TEST_CHECK (Movelevel_ServerStart ("move/m.wasm", NULL) == Movelevel_Server);
	TEST_CHECK (!strcmp (Movelevel_ServerMovement (&id, &idlen), MOVELEVEL_MODULE));
	TEST_CHECK (idlen == SHA256_BYTES && !memcmp (id, m.hash, SHA256_BYTES));
	file = Movelevel_ServerFile (&length, &hash);
	TEST_CHECK (file && length == m.length && !memcmp (file, m.data, m.length) && !memcmp (hash, m.hash, SHA256_BYTES));
	TEST_CHECK (strstr (fake_log, "result=loaded") != NULL);
	TEST_CHECK (strstr (fake_log, "Movement module move/m.wasm loaded (") != NULL);

	pm = Player ();
	Movelevel_Server (&pm);
	TEST_CHECK (pm.viewheight == MODULE_VIEWHEIGHT && pm.s.origin[0] == 80 && pm.s.origin[2] == 200);

	// a start while a module is held lets it go first
	blocks = fake_zone_blocks;
	TEST_CHECK (Movelevel_ServerStart ("move/m.wasm", NULL) == Movelevel_Server);
	TEST_CHECK (fake_zone_blocks == blocks);

	Movelevel_ServerStop ();
	TEST_CHECK (!strcmp (Movelevel_ServerMovement (&id, &idlen), MOVELEVEL_PMOVE));
	TEST_CHECK (Movelevel_ServerFile (&length, &hash) == NULL);
	TEST_CHECK (fake_zone_blocks == 0);
	Reset ();
}

// ---- the local client ----

// a local connection predicts with the server's module while the server holds one, then with PM_Step again; a remote one
// never does; with prediction off neither predicts
static void test_local_client (void)
{
	testmodule_t	m = Module_Copy ();
	pmove_t			pm;
	pmstep_t		step;

	Reset ();
	Movelevel_ClientLocal (true);
	FakeFS_Add ("move/m.wasm", m.data, m.length, false);
	Movelevel_ServerStart ("move/m.wasm", NULL);
	TEST_ASSERT (Movelevel_Client (true) != NULL && !Is_Native (Movelevel_Client (true)));
	TEST_CHECK (Movelevel_Client (false) == NULL);
	pm = Player ();
	memset (&step, 0, sizeof(step));
	Movelevel_Client (true) (&pm, &step, NULL, NULL);
	TEST_CHECK (pm.viewheight == MODULE_VIEWHEIGHT);

	Movelevel_ClientLocal (false);
	TEST_CHECK (Is_Native (Movelevel_Client (true)));
	TEST_CHECK (Movelevel_Client (false) == NULL);
	Movelevel_ClientLocal (true);
	Movelevel_ServerStop ();
	TEST_CHECK (Is_Native (Movelevel_Client (true)));
	Reset ();
}

// ---- a failed step ----

// a step that traps holds the player in place: Pmove's answer with no time passed (the box, view height, ground and water
// where the player stands, the view angles from the command), the state and command kept, the same through the server's
// and the client's function; a line says so at the first failure and each time the count doubles
static void test_failed_step (void)
{
	static const struct
	{
		int			pm_flags, upmove;
		qboolean	floor;
		float		maxs2, viewheight;
	} rows[] = {
		{ 0, 0, false, 48, 36 },								// standing in the air
		{ PMF_DUCKED | PMF_ON_GROUND, -200, false, 24, 18 },	// ducked
		{ PMF_ON_GROUND, 200, true, 48, 36 },					// a jump on a floor: no jump, still on the floor
	};
	testmodule_t	m = Module_Trap ();
	pmove_t			server, client, before;
	pmstep_t		step;
	const char		*p;
	int				i, lines = 0;

	Reset ();
	FakeFS_Add ("move/m.wasm", m.data, m.length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/m.wasm", NULL) == Movelevel_Server);
	Movelevel_ClientLocal (true);
	memset (&step, 0, sizeof(step));

	for (i = 0; i < (int)(sizeof(rows) / sizeof(rows[0])); i++)
	{
		server = Player ();
		server.s.origin[1] = 3;
		server.s.pm_time = 20;
		server.s.pm_flags = (byte)rows[i].pm_flags;
		server.cmd.upmove = (short)rows[i].upmove;
		if (rows[i].floor)
		{
			server.s.origin[2] = 24 * 8;
			server.trace = floor_trace;
		}
		before = client = server;
		Movelevel_Server (&server);
		step.vehicle_vec[0] = 5;
		Movelevel_Client (true) (&client, &step, NULL, NULL);
		TEST_CASE_ ("row %d", i);
		TEST_CHECK (Same_State (&server.s, &before.s) && server.cmd.msec == before.cmd.msec
			&& server.cmd.upmove == before.cmd.upmove && server.cmd.forwardmove == before.cmd.forwardmove);
		TEST_CHECK (fabs (server.viewangles[YAW] - 90) < 0.01 && server.viewheight == rows[i].viewheight);
		TEST_CHECK (server.mins[0] == -16 && server.mins[1] == -16 && server.mins[2] == -24);
		TEST_CHECK (server.maxs[0] == 16 && server.maxs[1] == 16 && server.maxs[2] == rows[i].maxs2);
		TEST_CHECK (rows[i].floor ? server.groundentity == (struct edict_s *)&floor_entity : server.groundentity == NULL);
		TEST_CHECK (Same_Step (&server, &client));
		TEST_CHECK (step.vehicle_vec[0] == 0);
	}

	for (i = 0; i < 2; i++)
		Movelevel_Server (&server);		// 8 failures in all
	for (p = fake_log; (p = strstr (p, "a step failed")) != NULL; p++)
		lines++;
	TEST_CHECK (lines == 4);
	TEST_CHECK (strstr (fake_log, "(8 so far), the player is held in place for it") != NULL);
	TEST_MSG ("%s", fake_log);
	Reset ();
}

// ---- a wide step ----

// the server's step for WidePmove: PM_Step without a module, the module's with one, on the 32-bit position and
// velocity; a failed one holds them as they were
static void test_wide_step (void)
{
	testmodule_t	copy = Module_Copy (), trap = Module_Trap ();
	pmove_t			a = Player (), b = Player ();
	pmwide_t		wa = { { 400000, 0, 200 }, { 40, 0, 0 } }, wb = wa, before = wa;
	pmstep_t		sa, sb;

	Reset ();
	memset (&sa, 0, sizeof(sa));
	sa.wide = &wa;
	sb = sa;
	sb.wide = &wb;
	Movelevel_ServerStep (&a, &sa, NULL, NULL);
	PM_Step (&b, &sb);
	TEST_CHECK (Same_Step (&a, &b) && !memcmp (&wa, &wb, sizeof(wa)) && wa.origin[0] != before.origin[0]);

	FakeFS_Add ("move/c.wasm", copy.data, copy.length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/c.wasm", NULL) == Movelevel_Server);
	a = Player ();
	wa = before;
	Movelevel_ServerStep (&a, &sa, NULL, NULL);
	TEST_CHECK (a.viewheight == MODULE_VIEWHEIGHT && !memcmp (&wa, &before, sizeof(wa)) && a.s.origin[0] == 80);

	FakeFS_Add ("move/t.wasm", trap.data, trap.length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/t.wasm", NULL) == Movelevel_Server);
	a = Player ();
	Movelevel_ServerStep (&a, &sa, NULL, NULL);
	TEST_CHECK (a.viewheight == 36 && a.maxs[2] == 48 && !memcmp (&wa, &before, sizeof(wa)) && a.s.origin[0] == 80);
	TEST_CHECK (strstr (fake_log, "a step failed on the server (1 so far)") != NULL);
	Reset ();
}

// ---- the movement values ----

// the server's step reads the values of the player bound by Movelevel_ServerPlayer, as they are at the step, and zeros
// with none bound; the binding sets the rounding too; a stop lets it go (an error can leave ClientThink without the
// second call), and a step of the next game reads zeros
static void test_server_values (void)
{
	testmodule_t	m = Module_Value ();
	int				values[PM_NUM_VALUES];
	pmove_t			pm;

	Reset ();
	FakeFS_Add ("move/v.wasm", m.data, m.length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/v.wasm", NULL) == Movelevel_Server);
	memset (values, 0, sizeof(values));
	values[0] = 42;
	Movelevel_ServerPlayer (NULL, true, values, NULL);
	TEST_CHECK (pm_snap_nearest);
	pm = Player ();
	Movelevel_Server (&pm);
	TEST_CHECK (pm.s.pm_time == 42 && values[0] == 42);
	values[0] = 43;									// a Set between steps: the next step reads it
	pm = Player ();
	Movelevel_Server (&pm);
	TEST_CHECK (pm.s.pm_time == 43);
	Movelevel_ServerPlayer (NULL, false, NULL, NULL);
	TEST_CHECK (!pm_snap_nearest);
	pm = Player ();
	Movelevel_Server (&pm);
	TEST_CHECK (pm.s.pm_time == 0);

	// bound, then the game stops with no second call, and a new one starts: its steps read zeros
	Movelevel_ServerPlayer (NULL, true, values, NULL);
	Movelevel_ServerStop ();
	TEST_CHECK (!pm_snap_nearest);
	TEST_ASSERT (Movelevel_ServerStart ("move/v.wasm", NULL) == Movelevel_Server);
	pm = Player ();
	Movelevel_Server (&pm);
	TEST_CHECK (pm.s.pm_time == 0);
	Reset ();
}

// the local client's protocol 32 frame takes the values and state words the server kept with the last frame it sent; a
// remote connection, a new connection and a game's start or end read zeros
static void test_local_records (void)
{
	int		sent[PM_NUM_VALUES], got[PM_NUM_VALUES];
	int		sentstate[PM_STATE_WORDS], gotstate[PM_STATE_WORDS];
	int		i;

	Reset ();
	for (i = 0; i < PM_NUM_VALUES; i++)
		sent[i] = -i - 1;
	for (i = 0; i < PM_STATE_WORDS; i++)
		sentstate[i] = i + 1;
	Movelevel_ClientLocal (true);
	Movelevel_ServerLocalRecords (sent, sentstate);
	memset (got, 0x55, sizeof(got));
	memset (gotstate, 0x55, sizeof(gotstate));
	Movelevel_ClientLocalRecords (got, gotstate);
	TEST_CHECK (!memcmp (got, sent, sizeof(got)) && !memcmp (gotstate, sentstate, sizeof(gotstate)));

	Movelevel_ClientLocal (true);					// a new connection
	Movelevel_ClientLocalRecords (got, gotstate);
	TEST_CHECK (!got[0] && !got[PM_NUM_VALUES - 1] && !gotstate[0] && !gotstate[PM_STATE_WORDS - 1]);
	Movelevel_ServerLocalRecords (sent, sentstate);
	Movelevel_ServerStart ("", NULL);						// a game's start
	Movelevel_ClientLocalRecords (got, gotstate);
	TEST_CHECK (!got[0] && !got[PM_NUM_VALUES - 1] && !gotstate[0] && !gotstate[PM_STATE_WORDS - 1]);
	Movelevel_ServerLocalRecords (sent, sentstate);
	Movelevel_ServerStop ();						// a game's end
	Movelevel_ClientLocalRecords (got, gotstate);
	TEST_CHECK (!got[0] && !got[PM_NUM_VALUES - 1] && !gotstate[0] && !gotstate[PM_STATE_WORDS - 1]);
	Movelevel_ServerLocalRecords (sent, sentstate);
	Movelevel_ClientLocal (false);
	Movelevel_ServerLocalRecords (sent, sentstate);
	Movelevel_ClientLocalRecords (got, gotstate);
	TEST_CHECK (!got[0] && !got[PM_NUM_VALUES - 1] && !gotstate[0] && !gotstate[PM_STATE_WORDS - 1]);
	Reset ();
}

// ---- the client's selection ----

typedef struct
{
	const char	*movement;
	int			idlen;
	qboolean	offered;
	int			file;		// what the store path holds: 0 nothing, 1 another file, 2 the module (search path only),
							// 3 the module, refused by the check
	const char	*why;
} selectcase_t;

// every way a level's movement is not predicted: no prediction, a line that says why, and the reason for the caller
static void test_select_refused (void)
{
	static const selectcase_t	cases[] = {
		{ "kp.other", SHA256_BYTES, true, 0, "does not know" },
		{ MOVELEVEL_PMOVE, SHA256_BYTES, true, 0, "does not know" },	// the engine's movement names no identity
		{ MOVELEVEL_MODULE, SHA256_BYTES, false, 0, "did not ask" },
		{ MOVELEVEL_MODULE, SHA256_BYTES - 1, true, 0, "not named by a SHA-256" },
		{ MOVELEVEL_MODULE, SHA256_BYTES, true, 0, "not in the game folder" },
		{ MOVELEVEL_MODULE, SHA256_BYTES, true, 1, "SHA-256 is not" },
		{ MOVELEVEL_MODULE, SHA256_BYTES, true, 2, "not in the game folder" },
		{ MOVELEVEL_MODULE, SHA256_BYTES, true, 3, "was refused: no export kp_move" },
	};
	testmodule_t	m = Module_NoMove (), other = Module_Copy ();
	char			path[MAX_QPATH], why[128];
	size_t			i;

	Movecode_StorePath (m.hash, path, sizeof(path));
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		Reset ();
		if (cases[i].file == 1)
			FakeFS_Add (path, other.data, other.length, true);
		if (cases[i].file >= 2)
			FakeFS_Add (path, m.data, m.length, cases[i].file == 3);
		why[0] = 0;
		TEST_CHECK (!Movelevel_ClientSelect (cases[i].movement, m.hash, cases[i].idlen, cases[i].offered, why, sizeof(why)));
		TEST_CHECK (Movelevel_Client (true) == NULL);
		TEST_CHECK (strstr (fake_log, "No movement prediction for this level: ") != NULL);
		TEST_CHECK (strstr (fake_log, cases[i].why) != NULL);
		TEST_CHECK (why[0] && strstr (fake_log, why) != NULL && strlen (why) < sizeof(why));
		TEST_CHECK (strstr (why, "No movement prediction") == NULL && strstr (why, path) == NULL);
		TEST_CHECK (fake_zone_blocks == 0);
		TEST_MSG ("case %d: %s", (int)i, fake_log);

		Movelevel_ClientClear ();
		TEST_CHECK (Is_Native (Movelevel_Client (true)));
	}
	Reset ();
}

// the engine's movement is predicted with PM_Step, with no line, as is a local connection's when the server has no module
static void test_select_pmove (void)
{
	char	why[128];

	Reset ();
	Movelevel_ClientLocal (true);
	TEST_CHECK (Is_Native (Movelevel_Client (true)));
	Movelevel_ClientSelect ("kp.other", NULL, 0, true, why, sizeof(why));
	TEST_CHECK (Movelevel_ClientSelect (MOVELEVEL_PMOVE, NULL, 0, false, why, sizeof(why)));
	TEST_CHECK (Is_Native (Movelevel_Client (true)));
	fake_log[0] = 0;
	TEST_CHECK (Movelevel_ClientSelect (MOVELEVEL_PMOVE, NULL, 0, true, why, sizeof(why)));
	TEST_CHECK (fake_log[0] == 0);
	Reset ();
}

// the level's module, held in the game folder under its store path, is predicted with until the connection closes
static void test_select_module (void)
{
	testmodule_t	m = Module_Copy ();
	char			path[MAX_QPATH];
	pmove_t			pm;
	pmstep_t		step;
	pmstepfn_t		move;
	char			why[128];

	Reset ();
	Movecode_StorePath (m.hash, path, sizeof(path));
	FakeFS_Add (path, m.data, m.length, true);
	TEST_CHECK (Movelevel_ClientSelect (MOVELEVEL_MODULE, m.hash, SHA256_BYTES, true, why, sizeof(why)));
	move = Movelevel_Client (true);
	TEST_ASSERT (move != NULL && !Is_Native (move));
	TEST_CHECK (strstr (fake_log, "move.module side=client") != NULL && strstr (fake_log, "result=loaded") != NULL);
	pm = Player ();
	memset (&step, 0, sizeof(step));
	move (&pm, &step, NULL, NULL);
	TEST_CHECK (pm.viewheight == MODULE_VIEWHEIGHT);

	Movelevel_ClientClear ();
	TEST_CHECK (Is_Native (Movelevel_Client (true)));
	TEST_CHECK (fake_zone_blocks == 0);
	Reset ();
}

// a module selected for the level, then a new connection: Movelevel_ClientLocal lets it go
static void test_local_lets_go (void)
{
	testmodule_t	m = Module_Copy ();
	char			path[MAX_QPATH], why[128];

	Reset ();
	Movecode_StorePath (m.hash, path, sizeof(path));
	FakeFS_Add (path, m.data, m.length, true);
	TEST_ASSERT (Movelevel_ClientSelect (MOVELEVEL_MODULE, m.hash, SHA256_BYTES, true, why, sizeof(why)));
	Movelevel_ClientLocal (false);
	TEST_CHECK (Is_Native (Movelevel_Client (true)));
	TEST_CHECK (fake_zone_blocks == 0);
	Reset ();
}

// ---- declared modes and the state record ----

#define WORD_ONE	0x3F800000		// 1.0f, 2.0f and 3.0f as state words: float words are written and compared as bits
#define WORD_TWO	0x40000000
#define WORD_THREE	0x40400000
#define WORD_NAN	0x7FC00000

// the declaring test module of variant (movedecl.h: modes 16 and 17, a float word and an integer word) on the server
static void Decl_Start (int variant)
{
	kpm_decl_t	d;
	byte		data[MOVEDECL_MAX];
	int			length;

	Movedecl_Default (&d);
	length = Movedecl_Make (data, &d, variant);
	FakeFS_Add ("move/d.wasm", data, length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/d.wasm", NULL) == Movelevel_Server);
}

// a record of mode with its first two words
static pmstate_t Record (int mode, int word0, int word1)
{
	pmstate_t	state;

	memset (&state, 0, sizeof(state));
	state.mode = mode;
	state.words[0] = word0;
	state.words[1] = word1;
	return state;
}

// the same results of two steps, every output of pmove_t and pmstep_t, member by member
static int Same_Output (pmove_t *a, pmstep_t *sa, pmove_t *b, pmstep_t *sb)
{
	return Same_Step (a, b) && !memcmp (a->touchents, b->touchents, sizeof(a->touchents))
		&& a->watertype == b->watertype && a->waterlevel == b->waterlevel && a->footsteptype == b->footsteptype
		&& a->wall_collision == b->wall_collision && sa->snap_nearest == sb->snap_nearest && sa->wide == sb->wide
		&& VectorCompare (sa->vehicle_vec, sb->vehicle_vec) && !memcmp (sa->values, sb->values, sizeof(sa->values));
}

// the player, in movement type pm_type
static pmove_t Player_In (int pm_type)
{
	pmove_t	pm = Player ();

	PM_SetType (&pm.s, pm_type);
	return pm;
}

// a declared mode runs the module; PM_NORMAL and an undeclared 20 give PM_Step's results, through the server's and the
// client's step, with their record made theirs (zeros) and not counted
static void test_dispatch (void)
{
	static const int	native[] = { PM_NORMAL, 20 };
	pmstepfn_t			steps[2];
	pmove_t				a, b;
	pmstep_t			sa, sb;
	pmstate_t			state;
	int					i, j;

	Reset ();
	Decl_Start (MOVEDECL_COUNTER);
	Movelevel_ClientLocal (true);
	steps[0] = Server_Step;
	steps[1] = Movelevel_Client (true);
	for (i = 0; i < 2; i++)
	{
		a = Player_In (16);
		memset (&sa, 0, sizeof(sa));
		state = Record (0, 0, 0);
		steps[i] (&a, &sa, &state, NULL);
		TEST_CASE_ ("side %d, mode 16", i);
		TEST_CHECK (a.viewheight == MODULE_VIEWHEIGHT && a.s.origin[0] == 80 && a.s.pm_type == 16);
		TEST_CHECK (state.mode == 16 && state.words[0] == WORD_ONE && state.words[1] == 1);
		for (j = 0; j < 2; j++)
		{
			a = b = Player_In (native[j]);
			memset (&sa, 0, sizeof(sa));
			sb = sa;
			state = Record (16, WORD_TWO, 40);
			steps[i] (&a, &sa, &state, NULL);
			PM_Step (&b, &sb);
			TEST_CASE_ ("side %d, pm_type %d", i, native[j]);
			TEST_CHECK (Same_Output (&a, &sa, &b, &sb) && a.s.origin[2] != 200);
			TEST_CHECK (state.mode == native[j] && !state.words[0] && !state.words[1]);
		}
	}
	Reset ();
}

// the engine's own step gives the hovercar on the ground and the bike the vehicle angles Pmove set. Every other type
// gets 0, not the angles an earlier vehicle step left in pm_vehicle_vec
static void test_native_vehicle_vec (void)
{
	static const int	types[] = { PM_NORMAL, PM_HOVERCAR, PM_SPECTATOR, PM_DEAD, 20, PM_BIKE, PM_HOVERCAR_GROUND };
	pmove_t				pm;
	pmstep_t			step;
	int					i;

	Reset ();
	for (i = 0; i < (int)(sizeof(types) / sizeof(types[0])); i++)
	{
		pm = Player_In (types[i]);
		memset (&step, 0, sizeof(step));
		VectorSet (pm_vehicle_vec, 55, 0, -55);
		Movelevel_Client (true) (&pm, &step, NULL, NULL);
		TEST_CASE_ ("pm_type %d", types[i]);
		if (types[i] == PM_BIKE || types[i] == PM_HOVERCAR_GROUND)
			TEST_CHECK (VectorCompare (step.vehicle_vec, pm_vehicle_vec));
		else
			TEST_CHECK (step.vehicle_vec[0] == 0 && step.vehicle_vec[1] == 0 && step.vehicle_vec[2] == 0);
		TEST_MSG ("%g %g %g", step.vehicle_vec[0], step.vehicle_vec[1], step.vehicle_vec[2]);
	}
	VectorClear (pm_vehicle_vec);
	Reset ();
}

// the declaring test module (movedecl.h) with a presentation of one entry (mode 17, a view of roll) and local words over
// its record, a float and an integer, on the server
static void Present_Start (int variant)
{
	kpm_decl_t		d;
	kpm_present_t	entry;
	byte			data[MOVEDECL_TABLES_BUF];
	int				length;

	Movedecl_Default (&d);
	d.local_offset = MOVEDECL_STATE;
	d.local_floats = 1;
	d.local_ints = 1;
	d.present.offset = MOVEDECL_TABLES;
	d.present.count = 1;
	d.present.size = sizeof(entry);
	memset (&entry, 0, sizeof(entry));
	entry.mode = 17;
	entry.view = KPM_VIEW_ROLL;
	length = Movedecl_MakeTables (data, &d, variant, &entry, sizeof(entry));
	FakeFS_Add ("move/d.wasm", data, length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/d.wasm", NULL) == Movelevel_Server);
}

// Movelevel_ClientModuleView is true for the movement types the local server's module runs, with the module's view of
// the type (its presentation entry if it has one, the image and the counts). It is false, with the view all 0, for a type
// left to the engine's own step, with prediction off, and on a connection that is not local; a level's module with no
// declaration runs every type and has no view
static void test_client_module_view (void)
{
	testmodule_t	m = Module_Copy ();
	movecode_view_t	view, none;
	char			path[MAX_QPATH], why[128];

	memset (&none, 0, sizeof(none));
	Reset ();
	memset (&view, 0xFF, sizeof(view));
	TEST_CHECK (!Movelevel_ClientModuleView (true, PM_NORMAL, &view) && !memcmp (&view, &none, sizeof(view)));
	Present_Start (MOVEDECL_COUNTER);
	Movelevel_ClientLocal (true);

	memset (&view, 0xFF, sizeof(view));
	TEST_CHECK (Movelevel_ClientModuleView (true, 16, &view));
	TEST_CHECK (view.present == NULL && view.image != NULL);
	TEST_CHECK (view.state_floats == 1 && view.state_ints == 1 && view.local_floats == 1 && view.local_ints == 1);

	memset (&view, 0xFF, sizeof(view));
	TEST_CHECK (Movelevel_ClientModuleView (true, 17, &view));
	TEST_ASSERT (view.present != NULL && view.image != NULL);
	TEST_CHECK ((const byte *)view.present == view.image + MOVEDECL_TABLES);
	TEST_CHECK (view.present->mode == 17 && view.present->view == KPM_VIEW_ROLL);
	TEST_CHECK (view.local_floats == 1 && view.local_ints == 1);

	memset (&view, 0xFF, sizeof(view));
	TEST_CHECK (!Movelevel_ClientModuleView (true, PM_NORMAL, &view) && !memcmp (&view, &none, sizeof(view)));
	memset (&view, 0xFF, sizeof(view));
	TEST_CHECK (!Movelevel_ClientModuleView (true, 18, &view) && !memcmp (&view, &none, sizeof(view)));
	memset (&view, 0xFF, sizeof(view));
	TEST_CHECK (!Movelevel_ClientModuleView (false, 17, &view) && !memcmp (&view, &none, sizeof(view)));
	memset (&view, 0xFF, sizeof(view));
	Movelevel_ClientLocal (false);
	TEST_CHECK (!Movelevel_ClientModuleView (true, 17, &view) && !memcmp (&view, &none, sizeof(view)));

	Movelevel_ServerStop ();
	Movecode_StorePath (m.hash, path, sizeof(path));
	FakeFS_Add (path, m.data, m.length, true);
	TEST_ASSERT (Movelevel_ClientSelect (MOVELEVEL_MODULE, m.hash, SHA256_BYTES, true, why, sizeof(why)));
	memset (&view, 0xFF, sizeof(view));
	TEST_CHECK (Movelevel_ClientModuleView (true, PM_NORMAL, &view) && !memcmp (&view, &none, sizeof(view)));
	TEST_CHECK (Movelevel_ClientModuleView (true, 16, &view) && !memcmp (&view, &none, sizeof(view)));
	TEST_CHECK (!Movelevel_ClientModuleView (false, 16, &view));
	Reset ();
}

// Movelevel_ServerPresents: the server's module has a declaration longer than 88 bytes (so a remote client needs the
// presentation's extension); not without a module, with a declaration of 88 bytes, or with none
static void test_server_presents (void)
{
	testmodule_t	m = Module_Copy ();
	kpm_decl_t		d;
	byte			data[MOVEDECL_MAX];
	int				length;

	Reset ();
	TEST_CHECK (!Movelevel_ServerPresents ());
	Decl_Start (MOVEDECL_COUNTER);
	TEST_CHECK (Movelevel_ServerPresents ());
	Movelevel_ServerStop ();
	TEST_CHECK (!Movelevel_ServerPresents ());

	Movedecl_Default (&d);
	d.size = KPM_DECL_SIZE_1;
	length = Movedecl_Make (data, &d, MOVEDECL_COUNTER);
	FakeFS_Add ("move/d88.wasm", data, length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/d88.wasm", NULL) == Movelevel_Server);
	TEST_CHECK (Movelevel_ServerDeclares () && !Movelevel_ServerPresents ());
	Movelevel_ServerStop ();

	FakeFS_Add ("move/m.wasm", m.data, m.length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/m.wasm", NULL) == Movelevel_Server);
	TEST_CHECK (!Movelevel_ServerDeclares () && !Movelevel_ServerPresents ());
	Reset ();
}

// Movelevel_ClientLocalWords: the words of the client's last step (a copy: the server's steps run the same module on a
// local connection), with that step's movement type; none before a step, after a step the engine ran, after a refused
// step, once the level's movement is selected again or the client is cleared, and when the client runs no module
static void test_client_local_words (void)
{
	const movecode_local_t	*local;
	pmstepfn_t				client;
	pmove_t					pm;
	pmstep_t				step;
	pmstate_t				state;
	char					why[128];
	int						mode = -1;

	Reset ();
	TEST_CHECK (Movelevel_ClientLocalWords (&mode) == NULL);			// no module
	Present_Start (MOVEDECL_COUNTER);
	Movelevel_ClientLocal (true);
	client = Movelevel_Client (true);
	TEST_ASSERT (client != NULL);
	TEST_CHECK (Movelevel_ClientLocalWords (&mode) == NULL);			// no step yet

	pm = Player_In (16);
	memset (&step, 0, sizeof(step));
	state = Record (16, WORD_TWO, 40);
	client (&pm, &step, &state, NULL);
	local = Movelevel_ClientLocalWords (&mode);
	TEST_ASSERT (local != NULL);
	TEST_CHECK (mode == 16 && local->floats == 1 && local->ints == 1);
	TEST_CHECK_ (local->words[0] == WORD_THREE && local->words[1] == 41, "words %#x %d", local->words[0], local->words[1]);

	pm = Player_In (17);												// the next step's type, and its words
	state = Record (17, WORD_ONE, 5);
	client (&pm, &step, &state, NULL);
	local = Movelevel_ClientLocalWords (&mode);
	TEST_ASSERT (local != NULL);
	TEST_CHECK (mode == 17 && local->words[0] == WORD_TWO && local->words[1] == 6);

	pm = Player_In (16);												// a server step does not change the client's copy
	state = Record (16, WORD_THREE, 100);
	Server_Step (&pm, &step, &state, NULL);
	local = Movelevel_ClientLocalWords (&mode);
	TEST_ASSERT (local != NULL);
	TEST_CHECK (mode == 17 && local->words[0] == WORD_TWO && local->words[1] == 6);

	pm = Player_In (PM_NORMAL);											// a step the engine ran leaves none
	client (&pm, &step, &state, NULL);
	TEST_CHECK (Movelevel_ClientLocalWords (&mode) == NULL);

	pm = Player_In (16);
	state = Record (16, WORD_TWO, 40);
	client (&pm, &step, &state, NULL);
	TEST_CHECK (Movelevel_ClientLocalWords (&mode) != NULL);
	TEST_CHECK (Movelevel_ClientSelect (MOVELEVEL_PMOVE, NULL, 0, true, why, sizeof(why)));
	TEST_CHECK (Movelevel_ClientLocalWords (&mode) == NULL);			// selecting the level's movement again
	client = Movelevel_Client (true);
	pm = Player_In (16);
	client (&pm, &step, &state, NULL);
	TEST_CHECK (Movelevel_ClientLocalWords (&mode) != NULL);

	Movelevel_ClientLocal (false);										// a connection that is not local runs no module
	TEST_CHECK (Movelevel_ClientLocalWords (&mode) == NULL);
	Movelevel_ClientLocal (true);
	Movelevel_ClientClear ();
	TEST_CHECK (Movelevel_ClientLocalWords (&mode) == NULL);
	Reset ();
	TEST_CHECK (fake_zone_blocks == 0);

	// a module whose step's movement type is cmd.upmove: 16 is taken, 12 refused
	Present_Start (MOVEDECL_PMTYPE);
	Movelevel_ClientLocal (true);
	client = Movelevel_Client (true);
	pm = Player_In (16);
	pm.cmd.upmove = 16;
	client (&pm, &step, NULL, NULL);
	local = Movelevel_ClientLocalWords (&mode);
	TEST_ASSERT (local != NULL);
	TEST_CHECK_ (mode == 16 && local->words[0] == WORD_ONE && local->words[1] == 1, "words %#x %d", local->words[0],
		local->words[1]);
	pm = Player_In (16);
	pm.cmd.upmove = 12;
	client (&pm, &step, NULL, NULL);
	TEST_CHECK (Movelevel_ClientLocalWords (&mode) == NULL);			// refused: none
	TEST_CHECK (strstr (fake_log, "a step failed on the client") != NULL);
	pm = Player_In (16);
	pm.cmd.upmove = 16;
	client (&pm, &step, NULL, NULL);
	TEST_CHECK (Movelevel_ClientLocalWords (&mode) != NULL);			// and the next step that succeeds has them
	Reset ();
	TEST_CHECK (fake_zone_blocks == 0);
}

// the owner rule: the words a step of a type reads are the record's for its own type, zeros for another, and the record
// read is not changed; a step of mode 16 reads a mode 17 record as zeros, on the server and in the local client's
// prediction, and its own mode's record as it is
static void test_owner_rule (void)
{
	pmstate_t	state, before;
	int			words[PM_STATE_WORDS];
	pmstepfn_t	steps[2];
	pmove_t		pm;
	pmstep_t	step;
	int			i;

	Reset ();
	state = Record (16, WORD_TWO, 40);
	state.words[PM_STATE_WORDS - 1] = 9;
	before = state;
	Movelevel_StateWords (&state, 16, words);
	TEST_CHECK (!memcmp (words, state.words, sizeof(words)) && !memcmp (&state, &before, sizeof(state)));
	Movelevel_StateWords (&state, 17, words);
	TEST_CHECK (!words[0] && !words[1] && !words[PM_STATE_WORDS - 1] && !memcmp (&state, &before, sizeof(state)));

	Decl_Start (MOVEDECL_COUNTER);
	Movelevel_ClientLocal (true);
	steps[0] = Server_Step;
	steps[1] = Movelevel_Client (true);
	for (i = 0; i < 2; i++)
	{
		TEST_CASE_ ("side %d", i);
		pm = Player_In (16);
		memset (&step, 0, sizeof(step));
		state = Record (17, WORD_TWO, 40);
		steps[i] (&pm, &step, &state, NULL);
		TEST_CHECK (state.mode == 16 && state.words[0] == WORD_ONE && state.words[1] == 1);
		state = Record (16, WORD_TWO, 40);
		steps[i] (&pm, &step, &state, NULL);
		TEST_CHECK (state.mode == 16 && state.words[0] == WORD_THREE && state.words[1] == 41);
	}
	Reset ();
}

// a step the module refuses (a NaN written into a float word) holds the player, and leaves the record as the step found
// it: as it was for the step's own mode, zeros of the step's mode after another's; on the server and the local client
static void test_failed_step_record (void)
{
	pmstepfn_t	steps[2];
	pmove_t		pm, before;
	pmstep_t	step;
	pmstate_t	state;
	int			i;

	Reset ();
	Decl_Start (MOVEDECL_NAN);
	Movelevel_ClientLocal (true);
	steps[0] = Server_Step;
	steps[1] = Movelevel_Client (true);
	for (i = 0; i < 2; i++)
	{
		TEST_CASE_ ("side %d", i);
		pm = Player_In (16);
		memset (&step, 0, sizeof(step));
		before = pm;
		state = Record (16, WORD_TWO, 40);
		steps[i] (&pm, &step, &state, NULL);
		TEST_CHECK (Same_State (&pm.s, &before.s));
		TEST_CHECK (state.mode == 16 && state.words[0] == WORD_TWO && state.words[1] == 40);
		state = Record (17, WORD_TWO, 40);
		steps[i] (&pm, &step, &state, NULL);
		TEST_CHECK (state.mode == 16 && !state.words[0] && !state.words[1]);
	}
	TEST_CHECK (strstr (fake_log, "a step failed on the server") != NULL);
	Reset ();
}

static movewatch_player_t Who (movewatch_t *record);

static int	shape_calls, shape_mover;	// Record_Shape's calls, and the mover of the last

// the server's world for shaped traces, recording the mover it is given; nothing is hit
static trace_t Record_Shape (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	trace_t	tr;

	shape_calls++;
	shape_mover = mover;
	memset (&tr, 0, sizeof(tr));
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	return tr;
}

// one server step of the example vehicle's bike, whose body is swept by kp_trace_oriented and its wheels and head by
// kp_trace_sphere: wide, the step of WidePmove for the player who (NULL: none), else gi.Pmove's; the mover its shaped
// traces were given (-2: none traced)
static int Bike_Mover (qboolean wide, const movewatch_player_t *who)
{
	pmove_t		pm = Player_In (17);
	pmstep_t	step;
	pmstate_t	state;

	memset (&step, 0, sizeof(step));
	memset (&state, 0, sizeof(state));
	shape_calls = 0;
	shape_mover = -2;
	if (wide)
		Movelevel_ServerStep (&pm, &step, &state, who);
	else
		Movelevel_Server (&pm);
	return shape_calls ? shape_mover : -2;
}

// the server's world gets the slot of the player whose command runs (Movelevel_ServerPlayer), -1 outside a command, and
// WidePmove's own player's slot; after a stop and a start with no world, the module's first shaped trace traps
static void test_server_mover (void)
{
	movewatch_t			record;
	movewatch_player_t	who = Who (&record), wide = Who (&record);
	pmstate_t			state;
	int					mover;

	Reset ();
	FakeFS_Add ("move/v.wasm", vehicle_wasm, VEHICLE_WASM_LENGTH, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/v.wasm", Record_Shape) == Movelevel_Server);
	memset (&state, 0, sizeof(state));
	memset (&record, 0, sizeof(record));
	who.slot = 3;
	wide.slot = 5;
	Movelevel_ServerPlayer (&who, false, NULL, &state);
	mover = Bike_Mover (false, NULL);
	TEST_CHECK_ (mover == 3, "in slot 3's command: mover %d", mover);
	mover = Bike_Mover (true, &wide);
	TEST_CHECK_ (mover == 5, "slot 5's wide Pmove in slot 3's command: mover %d", mover);
	Movelevel_ServerPlayer (NULL, false, NULL, NULL);
	mover = Bike_Mover (false, NULL);
	TEST_CHECK_ (mover == -1, "outside a command: mover %d", mover);
	mover = Bike_Mover (true, NULL);
	TEST_CHECK_ (mover == -1, "the wide Pmove of no player: mover %d", mover);

	Movelevel_ServerStop ();
	TEST_ASSERT (Movelevel_ServerStart ("move/v.wasm", NULL) == Movelevel_Server);
	fake_log[0] = 0;
	mover = Bike_Mover (false, NULL);
	TEST_CHECK_ (mover == -2, "with no world: mover %d", mover);
	TEST_CHECK (strstr (fake_log, "the step has no world for oriented traces") != NULL);
	TEST_MSG ("%s", fake_log);
	Reset ();
}

// gi.Pmove between Movelevel_ServerPlayer with a record and (NULL, false, NULL, NULL) steps that record; one outside it
// keeps nothing; a stop lets the binding go, so a step of the next game keeps nothing either
static void test_binding_state (void)
{
	pmstate_t	state;
	pmove_t		pm;

	Reset ();
	Decl_Start (MOVEDECL_COUNTER);
	state = Record (0, 0, 0);
	Movelevel_ServerPlayer (NULL, false, NULL, &state);
	pm = Player_In (16);
	Movelevel_Server (&pm);
	Movelevel_Server (&pm);
	TEST_CHECK (state.mode == 16 && state.words[0] == WORD_TWO && state.words[1] == 2);
	Movelevel_ServerPlayer (NULL, false, NULL, NULL);
	pm.viewheight = 0;
	Movelevel_Server (&pm);
	TEST_CHECK (pm.viewheight == MODULE_VIEWHEIGHT && state.words[0] == WORD_TWO && state.words[1] == 2);

	// bound, then the game stops with no second call, and a new one starts
	Movelevel_ServerPlayer (NULL, false, NULL, &state);
	Movelevel_ServerStop ();
	TEST_ASSERT (Movelevel_ServerStart ("move/d.wasm", NULL) == Movelevel_Server);
	pm.viewheight = 0;
	Movelevel_Server (&pm);
	TEST_CHECK (pm.viewheight == MODULE_VIEWHEIGHT && state.words[0] == WORD_TWO && state.words[1] == 2);
	Reset ();
}

// what the server's module declares: nothing without one; a version 1 module, 16 values and no words, whose record no
// word of refuses; the declaring module, its counts, and its float word refused when it is not finite
static void test_server_records (void)
{
	testmodule_t	m = Module_Copy ();
	int				values, words, record[PM_STATE_WORDS];

	Reset ();
	memset (record, 0, sizeof(record));
	record[0] = WORD_NAN;
	TEST_CHECK (!Movelevel_ServerRecords (&values, &words) && values == 0 && words == 0);
	TEST_CHECK (Movelevel_ServerStateRefused (record) == -1 && !Movelevel_ServerDeclares ());

	FakeFS_Add ("move/m.wasm", m.data, m.length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/m.wasm", NULL) == Movelevel_Server);
	TEST_CHECK (Movelevel_ServerRecords (&values, &words) && values == PM_NUM_VALUES && words == 0);
	TEST_CHECK (Movelevel_ServerStateRefused (record) == -1 && !Movelevel_ServerDeclares ());

	Decl_Start (MOVEDECL_COUNTER);
	TEST_CHECK (Movelevel_ServerRecords (&values, &words) && values == 2 && words == 2);
	TEST_CHECK (Movelevel_ServerStateRefused (record) == 0 && Movelevel_ServerDeclares ());
	record[0] = WORD_ONE;
	record[1] = WORD_NAN;
	TEST_CHECK (Movelevel_ServerStateRefused (record) == -1);

	Movelevel_ServerStop ();
	TEST_CHECK (!Movelevel_ServerRecords (&values, &words) && values == 0 && words == 0 && !Movelevel_ServerDeclares ());
	Reset ();
}

// which movement types the server's module runs: none without a module; every type for a module that declares none;
// the declared ones for a module that declares (movedecl.h: 16 and 17); none again once the module is let go
static void test_server_runs (void)
{
	testmodule_t	m = Module_Copy ();

	Reset ();
	TEST_CHECK (!Movelevel_ServerRuns (0) && !Movelevel_ServerRuns (16));

	FakeFS_Add ("move/m.wasm", m.data, m.length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/m.wasm", NULL) == Movelevel_Server);
	TEST_CHECK (Movelevel_ServerRuns (0) && Movelevel_ServerRuns (9) && Movelevel_ServerRuns (10));
	TEST_CHECK (Movelevel_ServerRuns (16) && Movelevel_ServerRuns (PM_MODE_LAST));

	Decl_Start (MOVEDECL_COUNTER);
	TEST_CHECK (Movelevel_ServerRuns (16) && Movelevel_ServerRuns (17));
	TEST_CHECK (!Movelevel_ServerRuns (0) && !Movelevel_ServerRuns (10) && !Movelevel_ServerRuns (18));

	Movelevel_ServerStop ();
	TEST_CHECK (!Movelevel_ServerRuns (16));
	Reset ();
}

// ---- the movement watch ----

static byte		wall_entity;
static float	solid_x;		// a box from x solid_x on is inside a solid

// the open world, with a solid of wall_entity from x solid_x on: a box that starts in it starts inside a solid, and stays
// there when its end is in it too
static trace_t wall_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	trace_t	t = open_trace (start, mins, maxs, end);

	if (start[0] >= solid_x)
	{
		t.startsolid = true;
		t.allsolid = end[0] >= solid_x;
		t.contents = CONTENTS_SOLID;
		t.ent = (struct edict_s *)&wall_entity;
		if (t.allsolid)
		{
			t.fraction = 0;
			VectorCopy (start, t.endpos);
		}
	}
	return t;
}

#define STOP_TOP	25.0f		// the highest a box stands clear in stop_trace's world: Player's height

// a world where a box that moves stops where it starts, on a floor, and one that stays where it is is clear up to
// STOP_TOP (a step up is refused)
static trace_t stop_trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	trace_t	t = open_trace (start, mins, maxs, end);

	if (!VectorCompare (start, end) || start[2] > STOP_TOP)
	{
		t.fraction = 0;
		VectorCopy (start, t.endpos);
		t.plane.normal[2] = 1;
		t.contents = CONTENTS_SOLID;
		t.startsolid = t.allsolid = start[2] > STOP_TOP;
	}
	return t;
}

// the wall's entity is number 1, any other 2
static int Entity_Number (struct edict_s *ent)
{
	if (!ent)
		return -1;
	return ent == (struct edict_s *)&wall_entity ? 1 : 2;
}

// a KPNP player in slot 2, whose stuck record is record
static movewatch_player_t Who (movewatch_t *record)
{
	movewatch_player_t	who;

	memset (&who, 0, sizeof(who));
	who.record = record;
	who.slot = 2;
	who.name = "racer";
	who.conn = 0xc0ffee;
	who.map = "track";
	who.lev = 3;
	who.frame = 7;
	who.entity = Entity_Number;
	return who;
}

// the lines of event in the log
static int Events (const char *event)
{
	const char	*p;
	char		start[64];
	int			n = 0;

	snprintf (start, sizeof(start), "%s slot=", event);
	for (p = fake_log; (p = strstr (p, start)) != NULL; p++)
		n++;
	return n;
}

// the declaring module on the server (PM_NORMAL is PM_Step's), the player bound with who, its steps in world
static void Watch_Start (const movewatch_player_t *who, pmove_t *pm, trace_t (*world) (vec3_t, vec3_t, vec3_t, vec3_t))
{
	Reset ();
	Decl_Start (MOVEDECL_COUNTER);
	Movelevel_ServerPlayer (who, false, NULL, NULL);
	*pm = Player ();
	pm->trace = world;
}

// a step that ends inside a solid opens an episode: one move.stuck with everything the step had, none for the next step,
// one move.free at the first clear one; a spectator is not watched
static void test_watch_solid (void)
{
	movewatch_t	record;
	movewatch_player_t	who = Who (&record);
	pmove_t		pm;

	memset (&record, 0, sizeof(record));
	Watch_Start (&who, &pm, wall_trace);
	solid_x = 0;
	Movelevel_Server (&pm);
	Movelevel_Server (&pm);
	TEST_CHECK (Events ("move.stuck") == 1 && Events ("move.free") == 0);
	TEST_CHECK (strstr (fake_log, "move.stuck slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=7 map=\"track\" "
		"episode=1 why=solid skipped=0 step=pmove type=0>0 mode=- msec=50 fwd=200 ") != NULL);
	TEST_CHECK (strstr (fake_log, " from=10,0,25 to=10,0,25 ") && strstr (fake_log, " solid=1 allsolid=1 contents=0x1 ")
		&& strstr (fake_log, " ent=1 ") && strstr (fake_log, " traces=- to_traced=- values=0,0 words=-"));
	solid_x = 1e6f;
	Movelevel_Server (&pm);
	Movelevel_Server (&pm);
	TEST_CHECK (Events ("move.stuck") == 1 && Events ("move.free") == 1);
	TEST_CHECK (strstr (fake_log, "move.free slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=7 map=\"track\" "
		"episode=1 why=solid step=pmove type=0 steps=2 msec=100 stuck_at=10,0,25 ") != NULL);
	TEST_CHECK (record.total.episodes == 1 && record.total.msec == 100 && record.total.held == 0);

	pm = Player ();
	pm.trace = wall_trace;
	pm.s.pm_type = PM_SPECTATOR;
	solid_x = 0;
	Movelevel_Server (&pm);
	TEST_CHECK (Events ("move.stuck") == 1 && record.total.episodes == 1);
	TEST_MSG ("%s", fake_log);
	Reset ();
}

// a step the module fails opens an episode (why=held), which the next step that is not held ends
static void test_watch_held (void)
{
	testmodule_t	trap = Module_Trap (), copy = Module_Copy ();
	movewatch_t		record;
	movewatch_player_t		who = Who (&record);
	pmove_t			pm;

	Reset ();
	memset (&record, 0, sizeof(record));
	FakeFS_Add ("move/t.wasm", trap.data, trap.length, false);
	FakeFS_Add ("move/c.wasm", copy.data, copy.length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/t.wasm", NULL) == Movelevel_Server);
	Movelevel_ServerPlayer (&who, false, NULL, NULL);
	pm = Player ();
	Movelevel_Server (&pm);
	Movelevel_Server (&pm);
	TEST_CHECK (Events ("move.stuck") == 1 && strstr (fake_log, " why=held skipped=0 step=held ") != NULL);
	TEST_CHECK (strstr (fake_log, " traces=0 traces_startsolid=0 traces_allsolid=0 to_traced=0 stop=0 ") != NULL);
	TEST_CHECK (record.total.held == 2);
	TEST_ASSERT (Movelevel_ServerStart ("move/c.wasm", NULL) == Movelevel_Server);
	Movelevel_ServerPlayer (&who, false, NULL, NULL);
	Movelevel_Server (&pm);
	TEST_CHECK (Events ("move.free") == 1 && strstr (fake_log, " why=held step=module ") != NULL);
	TEST_MSG ("%s", fake_log);
	Reset ();
}

// a command that asks to move and leaves the player where it was opens an episode once its time reaches
// MOVEWATCH_BLOCKED_MSEC (why=blocked); a step that moves the player ends it
static void test_watch_blocked (void)
{
	movewatch_t	record;
	movewatch_player_t	who = Who (&record);
	pmove_t		pm;
	int			i;

	memset (&record, 0, sizeof(record));
	Watch_Start (&who, &pm, stop_trace);
	for (i = 0; i < MOVEWATCH_BLOCKED_MSEC / 50 - 1; i++)
		Movelevel_Server (&pm);
	TEST_CHECK (Events ("move.stuck") == 0);
	for (i = 0; i < 3; i++)
		Movelevel_Server (&pm);
	TEST_CHECK (Events ("move.stuck") == 1 && strstr (fake_log, " why=blocked ") && strstr (fake_log, " still_ms=500 "));
	pm.trace = open_trace;
	Movelevel_Server (&pm);
	TEST_CHECK (Events ("move.free") == 1 && strstr (fake_log, " why=blocked step=pmove type=0 steps=3 msec=150 "));
	TEST_MSG ("%s", fake_log);
	Reset ();
}

// a slot's next connection starts with a record of zeros, and a level's start ends the episode: neither inherits the
// open episode, so the next step inside a solid opens one with its event
static void test_watch_new_record (void)
{
	movewatch_t	record;
	movewatch_player_t	who = Who (&record);
	pmove_t		pm;

	memset (&record, 0, sizeof(record));
	Watch_Start (&who, &pm, wall_trace);
	solid_x = 0;
	Movelevel_Server (&pm);
	memset (&record, 0, sizeof(record));
	Movelevel_Server (&pm);
	TEST_CHECK (Events ("move.stuck") == 2 && record.total.episodes == 1);
	Movewatch_Level (&record);
	Movelevel_Server (&pm);
	TEST_CHECK (Events ("move.stuck") == 3 && record.total.episodes == 2 && strstr (fake_log, " episode=2 "));
	TEST_MSG ("%s", fake_log);
	Reset ();
}

// a player in and out of a solid at every step: one episode logged a second of command time, the next says how many
// were not, and an episode not logged ends with no event
static void test_watch_rate (void)
{
	movewatch_t	record;
	movewatch_player_t	who = Who (&record);
	pmove_t		pm;
	int			i;

	memset (&record, 0, sizeof(record));
	Watch_Start (&who, &pm, wall_trace);
	for (i = 1; i <= 22; i++)
	{
		solid_x = i & 1 ? 0 : 1e6f;
		Movelevel_Server (&pm);
	}
	TEST_CHECK (Events ("move.stuck") == 2 && Events ("move.free") == 2 && record.total.episodes == 11);
	TEST_CHECK (strstr (fake_log, " episode=11 why=solid skipped=9 ") != NULL);
	TEST_MSG ("%s", fake_log);
	Reset ();
}

// ---- the level and the failures' events ----

// move.level: the engine's movement without a module; with one, its SHA-256, its records and the modes it declares
static void test_server_level (void)
{
	testmodule_t	m = Module_Copy ();
	mllevel_t		level = { 4, "track", 20, 2 + 200 };
	char			hex[SHA256_HEX], want[256];

	Reset ();
	Movelevel_ServerLevel (&level);
	TEST_CHECK (strstr (fake_log, "move.level lev=4 map=\"track\" fps=20 game_frame_offset=202 movement=kp.pmove "
		"sha256=none modes=- values=0 words=0") != NULL);
	TEST_MSG ("%s", fake_log);

	FakeFS_Add ("move/m.wasm", m.data, m.length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/m.wasm", NULL) == Movelevel_Server);
	fake_log[0] = 0;
	Movelevel_ServerLevel (&level);
	SHA256_DigestHex (m.hash, hex);
	snprintf (want, sizeof(want), "movement=kp.movecode sha256=%s modes=- values=%d words=0", hex, PM_NUM_VALUES);
	TEST_CHECK (strstr (fake_log, want) != NULL);
	TEST_MSG ("%s", fake_log);

	Decl_Start (MOVEDECL_COUNTER);
	fake_log[0] = 0;
	Movelevel_ServerLevel (&level);
	TEST_CHECK (strstr (fake_log, " modes=16,17 values=2 words=2") != NULL);
	TEST_MSG ("%s", fake_log);
	Reset ();
}

// move.fail with the line, at the first failure and each time the count doubles: the server's with its player's keys
// (none for a step of no player), the client's with the server frame of its last snapshot
static void test_failed_events (void)
{
	testmodule_t	trap = Module_Trap ();
	movewatch_t		record;
	movewatch_player_t		who = Who (&record);
	pmove_t			pm;
	pmstep_t		step;
	const char		*p;
	int				i, lines = 0;

	Reset ();
	memset (&record, 0, sizeof(record));
	FakeFS_Add ("move/t.wasm", trap.data, trap.length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/t.wasm", NULL) == Movelevel_Server);
	Movelevel_ClientLocal (true);
	perf_srv_frame = 42;
	pm = Player ();
	memset (&step, 0, sizeof(step));
	Movelevel_Client (true) (&pm, &step, NULL, NULL);
	TEST_CHECK (strstr (fake_log, "move.fail side=client srv_frame=42 failures=1 why=\"") != NULL);
	TEST_CHECK (strstr (fake_log, "\" type=0 mode=-") != NULL);

	pm = Player ();
	Movelevel_Server (&pm);
	TEST_CHECK (strstr (fake_log, "move.fail side=server failures=2 why=\"") != NULL);
	TEST_CHECK (strstr (fake_log, " type=0 mode=- pos=10,0,25") != NULL);

	Movelevel_ServerPlayer (&who, false, NULL, NULL);
	for (i = 0; i < 6; i++)
	{
		pm = Player ();
		Movelevel_Server (&pm);
	}
	TEST_CHECK (strstr (fake_log, "move.fail side=server slot=2 client=\"racer\" conn=00c0ffee lev=3 sv_frame=7 "
		"failures=4 why=\"") != NULL);
	TEST_CHECK (strstr (fake_log, " failures=8 why=\"") != NULL);
	for (p = fake_log; (p = strstr (p, "move.fail ")) != NULL; p++)
		lines++;
	TEST_CHECK (lines == 4);
	TEST_MSG ("%s", fake_log);
	perf_srv_frame = 0;
	Reset ();
}

// the client runs a module: the local server's on a local connection while it has one, or the level's, selected
static void test_client_runs_module (void)
{
	testmodule_t	m = Module_Copy ();
	char			path[MAX_QPATH], why[128];

	Reset ();
	TEST_CHECK (!Movelevel_ClientRunsModule ());
	Movelevel_ClientLocal (true);
	TEST_CHECK (!Movelevel_ClientRunsModule ());
	FakeFS_Add ("move/m.wasm", m.data, m.length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/m.wasm", NULL) == Movelevel_Server);
	TEST_CHECK (Movelevel_ClientRunsModule ());
	Movelevel_ClientLocal (false);
	TEST_CHECK (!Movelevel_ClientRunsModule ());

	Movecode_StorePath (m.hash, path, sizeof(path));
	FakeFS_Add (path, m.data, m.length, true);
	TEST_CHECK (Movelevel_ClientSelect (MOVELEVEL_MODULE, m.hash, SHA256_BYTES, true, why, sizeof(why)));
	TEST_CHECK (Movelevel_ClientRunsModule ());
	Movelevel_ClientClear ();
	TEST_CHECK (!Movelevel_ClientRunsModule ());
	Reset ();
}

TEST_LIST = {
	{ "server_no_module", test_server_no_module },
	{ "server_refused", test_server_refused },
	{ "server_module", test_server_module },
	{ "local_client", test_local_client },
	{ "failed_step", test_failed_step },
	{ "wide_step", test_wide_step },
	{ "server_values", test_server_values },
	{ "local_records", test_local_records },
	{ "select_refused", test_select_refused },
	{ "select_pmove", test_select_pmove },
	{ "select_module", test_select_module },
	{ "local_lets_go", test_local_lets_go },
	{ "dispatch", test_dispatch },
	{ "native_vehicle_vec", test_native_vehicle_vec },
	{ "client_module_view", test_client_module_view },
	{ "server_presents", test_server_presents },
	{ "client_local_words", test_client_local_words },
	{ "owner_rule", test_owner_rule },
	{ "failed_step_record", test_failed_step_record },
	{ "binding_state", test_binding_state },
	{ "server_mover", test_server_mover },
	{ "server_records", test_server_records },
	{ "server_runs", test_server_runs },
	{ "watch_solid", test_watch_solid },
	{ "watch_held", test_watch_held },
	{ "watch_blocked", test_watch_blocked },
	{ "watch_new_record", test_watch_new_record },
	{ "watch_rate", test_watch_rate },
	{ "server_level", test_server_level },
	{ "failed_events", test_failed_events },
	{ "client_runs_module", test_client_runs_module },
	{ NULL, NULL }
};
