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
#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../qcommon/movelevel.h"
#include "../../qcommon/movecode.h"
#include "../../qcommon/kpmovecode.h"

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

// kp_io_offset: 1024; kp_move: out.s = in.s (14 words, 1024 -> 1128), out.viewheight (1128 + 200) = 7
static const byte module_code_copy[] = {
	0x0a, 0x32, 0x02,
	0x05, 0x00, 0x41, 0x80, 0x08, 0x0b,
	0x2a, 0x01, 0x01, 0x7f,
	0x03, 0x40, 0x20, 0x00, 0x20, 0x00, 0x28, 0x02, 0x80, 0x08, 0x36, 0x02, 0xe8, 0x08,
	0x20, 0x00, 0x41, 0x04, 0x6a, 0x22, 0x00, 0x41, 0x38, 0x49, 0x0d, 0x00, 0x0b,
	0x41, 0x00, 0x43, 0x00, 0x00, 0xe0, 0x40, 0x38, 0x02, 0xb0, 0x0a, 0x0b,
};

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

static testmodule_t Module_Trap (void)
{
	return Module_Make (module_exports, sizeof(module_exports), module_code_trap, sizeof(module_code_trap));
}

static testmodule_t Module_NoMove (void)
{
	return Module_Make (module_exports_nomove, sizeof(module_exports_nomove), module_code_trap, sizeof(module_code_trap));
}

// whether this build runs modules: while the bridge refuses every module as not built, a case that needs one that loads
// is skipped
static int Modules_Built (void)
{
	testmodule_t	m = Module_Copy ();
	movecode_t		*code;
	char			why[256];

	code = Movecode_Open (m.data, m.length, why, sizeof(why));
	Movecode_Close (code);
	if (!code && strstr (why, "not built"))
	{
		TEST_SKIP ("%s", why);
		return 0;
	}
	return 1;
}

// ---- the engine services the unit calls that fakes.c does not give ----

const char *KPLog_Q (const char *s)
{
	static char	buf[4][512];
	static int	next;

	next = (next + 1) & 3;
	snprintf (buf[next], sizeof(buf[next]), "\"%s\"", s);
	return buf[next];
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

// the same state and results of a step, member by member
static int Same_Step (pmove_t *a, pmove_t *b)
{
	return a->s.pm_type == b->s.pm_type && !memcmp (a->s.origin, b->s.origin, sizeof(a->s.origin))
		&& !memcmp (a->s.velocity, b->s.velocity, sizeof(a->s.velocity)) && a->s.pm_flags == b->s.pm_flags
		&& a->s.pm_time == b->s.pm_time && a->s.gravity == b->s.gravity
		&& !memcmp (a->s.delta_angles, b->s.delta_angles, sizeof(a->s.delta_angles)) && a->s.runscale == b->s.runscale
		&& VectorCompare (a->viewangles, b->viewangles) && a->viewheight == b->viewheight
		&& VectorCompare (a->mins, b->mins) && VectorCompare (a->maxs, b->maxs)
		&& a->numtouch == b->numtouch && a->groundentity == b->groundentity;
}

// the server stopped, the client back on PM_Step, no file and the log empty and on
static void Reset (void)
{
	Movelevel_ServerStop ();
	Movelevel_ClientClear ();
	Fake_Reset ();
	FakeFS_Reset ();
	kplog_max[LA_SERVER] = kplog_max[LA_CLIENT] = LL_DEBUG;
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
	TEST_CHECK (Movelevel_ServerStart ("") == Pmove);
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
		TEST_CHECK (Movelevel_ServerStart ("move/m.wasm") == Pmove);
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

	if (!Modules_Built ())
		return;
	Reset ();
	FakeFS_Add ("move/m.wasm", m.data, m.length, false);
	TEST_CHECK (Movelevel_ServerStart ("move/m.wasm") == Movelevel_Server);
	TEST_CHECK (!strcmp (Movelevel_ServerMovement (&id, &idlen), MOVELEVEL_MODULE));
	TEST_CHECK (idlen == SHA256_BYTES && !memcmp (id, m.hash, SHA256_BYTES));
	file = Movelevel_ServerFile (&length, &hash);
	TEST_CHECK (file && length == m.length && !memcmp (file, m.data, m.length) && !memcmp (hash, m.hash, SHA256_BYTES));
	TEST_CHECK (strstr (fake_log, "result=loaded") != NULL);

	pm = Player ();
	Movelevel_Server (&pm);
	TEST_CHECK (pm.viewheight == MODULE_VIEWHEIGHT && pm.s.origin[0] == 80 && pm.s.origin[2] == 200);

	// a start while a module is held lets it go first
	blocks = fake_zone_blocks;
	TEST_CHECK (Movelevel_ServerStart ("move/m.wasm") == Movelevel_Server);
	TEST_CHECK (fake_zone_blocks == blocks);

	Movelevel_ServerStop ();
	TEST_CHECK (!strcmp (Movelevel_ServerMovement (&id, &idlen), MOVELEVEL_PMOVE));
	TEST_CHECK (Movelevel_ServerFile (&length, &hash) == NULL);
	TEST_CHECK (fake_zone_blocks == 0);
	Reset ();
}

// ---- the local client ----

// a local connection predicts with the server's module while the server holds one, then with PM_Step again; a remote one
// never does
static void test_local_client (void)
{
	testmodule_t	m = Module_Copy ();
	pmove_t			pm;
	pmstep_t		step;

	if (!Modules_Built ())
		return;
	Reset ();
	Movelevel_ClientLocal (true);
	FakeFS_Add ("move/m.wasm", m.data, m.length, false);
	Movelevel_ServerStart ("move/m.wasm");
	TEST_CHECK (Movelevel_Client () != PM_Step && Movelevel_Client () != NULL);
	pm = Player ();
	step.snap_nearest = false;
	Movelevel_Client () (&pm, &step);
	TEST_CHECK (pm.viewheight == MODULE_VIEWHEIGHT);

	Movelevel_ClientLocal (false);
	TEST_CHECK (Movelevel_Client () == PM_Step);
	Movelevel_ClientLocal (true);
	Movelevel_ServerStop ();
	TEST_CHECK (Movelevel_Client () == PM_Step);
	Reset ();
}

// ---- a failed step ----

// a step that traps is answered as Pmove answers for a frozen player, the same through the server's and the client's
// function; a line says so at the first failure and each time the count doubles
static void test_failed_step (void)
{
	testmodule_t	m = Module_Trap ();
	pmove_t			server, client;
	pmstep_t		step;
	const char		*p;
	int				i, lines = 0;

	if (!Modules_Built ())
		return;
	Reset ();
	FakeFS_Add ("move/m.wasm", m.data, m.length, false);
	TEST_ASSERT (Movelevel_ServerStart ("move/m.wasm") == Movelevel_Server);
	Movelevel_ClientLocal (true);

	server = Player ();
	Movelevel_Server (&server);
	client = Player ();
	step.vehicle_vec[0] = 5;
	Movelevel_Client () (&client, &step);
	TEST_CHECK (server.s.pm_type == PM_NORMAL && server.s.origin[0] == 80 && server.s.origin[2] == 200
		&& server.s.velocity[0] == 40 && server.cmd.forwardmove == 200);
	TEST_CHECK (fabs (server.viewangles[YAW] - 90) < 0.01 && server.viewheight == 0 && server.numtouch == 0
		&& server.groundentity == NULL);
	TEST_CHECK (Same_Step (&server, &client));
	TEST_CHECK (step.vehicle_vec[0] == 0);

	for (i = 0; i < 6; i++)
		Movelevel_Server (&server);		// 8 failures in all
	for (p = fake_log; (p = strstr (p, "a step failed")) != NULL; p++)
		lines++;
	TEST_CHECK (lines == 4);
	TEST_CHECK (strstr (fake_log, "(8 so far)") != NULL);
	TEST_MSG ("%s", fake_log);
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

// every way a level's movement is not predicted: no prediction, and a line that says why
static void test_select_refused (void)
{
	static const selectcase_t	cases[] = {
		{ "kp.other", SHA256_BYTES, true, 0, "does not know" },
		{ MOVELEVEL_MODULE, SHA256_BYTES, false, 0, "did not ask" },
		{ MOVELEVEL_MODULE, SHA256_BYTES - 1, true, 0, "not named by a SHA-256" },
		{ MOVELEVEL_MODULE, SHA256_BYTES, true, 0, "not in the game folder" },
		{ MOVELEVEL_MODULE, SHA256_BYTES, true, 1, "SHA-256 is not" },
		{ MOVELEVEL_MODULE, SHA256_BYTES, true, 2, "not in the game folder" },
		{ MOVELEVEL_MODULE, SHA256_BYTES, true, 3, "refused on the client" },
	};
	testmodule_t	m = Module_NoMove (), other = Module_Copy ();
	char			path[MAX_QPATH];
	size_t			i;

	Movecode_StorePath (m.hash, path, sizeof(path));
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		Reset ();
		if (cases[i].file == 1)
			FakeFS_Add (path, other.data, other.length, true);
		if (cases[i].file >= 2)
			FakeFS_Add (path, m.data, m.length, cases[i].file == 3);
		TEST_CHECK (!Movelevel_ClientSelect (cases[i].movement, m.hash, cases[i].idlen, cases[i].offered));
		TEST_CHECK (Movelevel_Client () == NULL);
		TEST_CHECK (strstr (fake_log, cases[i].why) != NULL);
		TEST_CHECK (fake_zone_blocks == 0);
		TEST_MSG ("case %d: %s", (int)i, fake_log);

		Movelevel_ClientClear ();
		TEST_CHECK (Movelevel_Client () == PM_Step);
	}
	Reset ();
}

// the engine's movement is predicted with PM_Step, with no line, as is a local connection's when the server has no module
static void test_select_pmove (void)
{
	Reset ();
	Movelevel_ClientLocal (true);
	TEST_CHECK (Movelevel_Client () == PM_Step);
	Movelevel_ClientSelect ("kp.other", NULL, 0, true);
	TEST_CHECK (Movelevel_ClientSelect (MOVELEVEL_PMOVE, NULL, 0, false));
	TEST_CHECK (Movelevel_Client () == PM_Step);
	fake_log[0] = 0;
	TEST_CHECK (Movelevel_ClientSelect (MOVELEVEL_PMOVE, NULL, 0, true));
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

	if (!Modules_Built ())
		return;
	Reset ();
	Movecode_StorePath (m.hash, path, sizeof(path));
	FakeFS_Add (path, m.data, m.length, true);
	TEST_CHECK (Movelevel_ClientSelect (MOVELEVEL_MODULE, m.hash, SHA256_BYTES, true));
	move = Movelevel_Client ();
	TEST_CHECK (move != NULL && move != PM_Step);
	TEST_CHECK (strstr (fake_log, "move.module side=client") != NULL && strstr (fake_log, "result=loaded") != NULL);
	pm = Player ();
	step.snap_nearest = false;
	move (&pm, &step);
	TEST_CHECK (pm.viewheight == MODULE_VIEWHEIGHT);

	Movelevel_ClientClear ();
	TEST_CHECK (Movelevel_Client () == PM_Step);
	TEST_CHECK (fake_zone_blocks == 0);
	Reset ();
}

TEST_LIST = {
	{ "server_no_module", test_server_no_module },
	{ "server_refused", test_server_refused },
	{ "server_module", test_server_module },
	{ "local_client", test_local_client },
	{ "failed_step", test_failed_step },
	{ "select_refused", test_select_refused },
	{ "select_pmove", test_select_pmove },
	{ "select_module", test_select_module },
	{ NULL, NULL }
};
