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
// unit tests of the units server/sv_kpnp.c gives a KPNP client, against the fake libkpnp of fakes_svkpnp.c: a unit's
// kind (protocol 32's bytes, or GAMEDATA on a wide level), and the units held while the client's level is due, which
// follow the level in their order and kinds, each a unit of its own, and never overflow the slot's buffer; and the door
// a remote client's HELLO goes through when the game runs a movement module
#include "acutest.h"
#include "fakes.h"
#include "fakes_svkpnp.h"
#include "../../qcommon/net_kpnp.h"
#include "../../qcommon/kpmovecode.h"
#include "../../game/kp_move_wide.h"

#define TEST_SLOTS		2

static client_t		test_clients[TEST_SLOTS];
static client_t		*cl;
static msglog_t		test_log;
static msgitem_t	test_items[8];
static byte			test_data[MAX_MSGLEN];

// a wide level, the server's object made for the local client, and slot 0 a KPNP client whose level is due
static void setup (void)
{
	Fake_Reset ();
	FakeSv_Reset ();
	memset (test_clients, 0, sizeof(test_clients));
	svs.clients = test_clients;
	maxclients = Cvar_Get ("maxclients", "2", 0);
	dedicated = Cvar_Get ("dedicated", "0", 0);
	sv_movement = Cvar_Get ("sv_movement", "", 0);
	fake_unit_count = 0;
	fake_level_result = KPNP_OK;
	fake_level_wide = true;
	fake_gamedata_size = 12;
	fake_drops = 0;
	fake_requests = 0;
	memset (&net_from, 0, sizeof(net_from));
	net_from.type = NA_LOOPBACK;
	SV_KpnpWideLevel ();

	cl = &test_clients[0];
	cl->state = cs_spawned;
	cl->kpnp.id = 1;
	cl->kpnp.hello = true;
	cl->kpnp.wide = true;
	cl->kpnp.level_due = true;
	SZ_Init (&cl->netchan.message, cl->netchan.message_buf, sizeof(cl->netchan.message_buf));
	cl->netchan.message.allowoverflow = true;
}

// a unit of size bytes, message svc_print then fill; logged: the game wrote it (a buffer with a log of one item)
static sizebuf_t *unit (int size, byte fill, qboolean logged)
{
	static sizebuf_t	u;

	memset (test_data, fill, sizeof(test_data));
	test_data[0] = svc_print;
	SZ_Init (&u, test_data, sizeof(test_data));
	u.cursize = size;
	memset (&test_log, 0, sizeof(test_log));
	test_log.item = test_items;
	test_log.max = 8;
	test_log.count = 1;
	u.log = logged ? &test_log : NULL;
	return &u;
}

// unit i given to the library is of kind with size bytes, the first of them first
static int given (int i, uint32_t kind, int size, byte first)
{
	return i < fake_unit_count && fake_units[i].kind == kind && fake_units[i].size == size && fake_units[i].reliable
		&& fake_units[i].data[0] == first;
}

// a client whose level is not due gets each unit at once: GAMEDATA for what the game wrote on a wide level, protocol 32's
// bytes for the server's own and on a classic level; a game's unit whose log no longer matches its bytes is dropped
static void test_unit_kinds (void)
{
	sizebuf_t	*u;

	setup ();
	cl->kpnp.level_due = false;
	SV_KpnpUnit (cl, unit (5, 'a', true), true, NULL);
	SV_KpnpUnit (cl, unit (6, 'b', false), true, NULL);
	TEST_CHECK (given (0, KPNP_GB_GAMEDATA, 12, 'G') && given (1, KPNP_GB_LEGACY, 6, svc_print));

	u = unit (5, 'c', true);
	test_log.unusable = true;
	SV_KpnpUnit (cl, u, true, NULL);
	TEST_CHECK (fake_unit_count == 2 && strstr (fake_log, "cannot be written as GAMEDATA (a raw write)"));

	fake_level_wide = false;
	SV_KpnpUnit (cl, unit (7, 'd', true), true, NULL);
	TEST_CHECK (given (2, KPNP_GB_LEGACY, 7, svc_print));
}

// while the level is due, reliable units are held and unreliable ones dropped; once the level is sent, each follows it
// as a unit of its own, in order and with its kind, each GAMEDATA unit as the items made when it was written
static void test_held_kinds (void)
{
	setup ();
	SV_KpnpUnit (cl, unit (5, 'a', false), true, NULL);
	SV_KpnpUnit (cl, unit (5, 'b', true), true, NULL);
	SV_KpnpUnit (cl, unit (4, 'c', false), true, NULL);
	SV_KpnpUnit (cl, unit (3, 'd', false), true, NULL);
	SV_KpnpUnit (cl, unit (9, 'e', false), false, NULL);
	SV_KpnpUnit (cl, unit (5, 'f', true), true, NULL);
	TEST_CHECK (fake_unit_count == 0 && cl->netchan.message.cursize == 5 * 3 + 5 + 12 + 4 + 3 + 12);

	fake_level_result = KPNP_E_BUFFER;		// the level does not fit yet: still due, nothing sent
	SV_KpnpFrame ();
	TEST_CHECK (cl->kpnp.level_due && fake_unit_count == 0 && cl->netchan.message.cursize == 51);

	fake_level_result = KPNP_OK;
	SV_KpnpFrame ();
	TEST_CHECK (!cl->kpnp.level_due && cl->netchan.message.cursize == 0 && !cl->kpnp.overflowed);
	TEST_CHECK (fake_unit_count == 5);
	TEST_CHECK (given (0, KPNP_GB_LEGACY, 5, svc_print) && given (1, KPNP_GB_GAMEDATA, 12, 'G'));
	TEST_CHECK (given (2, KPNP_GB_LEGACY, 4, svc_print) && given (3, KPNP_GB_LEGACY, 3, svc_print));
	TEST_CHECK (given (4, KPNP_GB_GAMEDATA, 12, 'G'));
	TEST_CHECK (fake_units[2].data[3] == 'c' && fake_units[3].data[2] == 'd');
}

// a unit that does not fit beside what is held is not written: the client loses its place, the buffer holds whole
// records only, nothing is sent once the level is, and the client is dropped at its send
static void test_held_overflow (void)
{
	int		held;

	setup ();
	SV_KpnpUnit (cl, unit (500, 'a', false), true, NULL);
	SV_KpnpUnit (cl, unit (500, 'b', false), true, NULL);
	held = cl->netchan.message.cursize;
	TEST_CHECK (held == 2 * 503 && !cl->kpnp.overflowed);
	SV_KpnpUnit (cl, unit (500, 'c', false), true, NULL);
	TEST_CHECK (cl->kpnp.overflowed && cl->netchan.message.cursize == held && !cl->netchan.message.overflowed);
	SV_KpnpUnit (cl, unit (5, 'd', false), true, NULL);
	TEST_CHECK (cl->netchan.message.cursize == held);

	SV_KpnpFrame ();
	TEST_CHECK (!cl->kpnp.level_due && fake_unit_count == 0 && cl->netchan.message.cursize == 0);
	sv.state = ss_game;
	SV_KpnpSend (cl);
	TEST_CHECK (fake_drops == 1);
	sv.state = ss_dead;
}

// a unit whose record (its kind, length and bytes) fills the buffer exactly is held and sent; one a byte larger costs
// the client its place
static void test_held_edge (void)
{
	int		full = (int)sizeof(cl->netchan.message_buf) - 3;

	setup ();
	SV_KpnpUnit (cl, unit (full, 'a', false), true, NULL);
	TEST_CHECK (!cl->kpnp.overflowed && cl->netchan.message.cursize == cl->netchan.message.maxsize);
	SV_KpnpFrame ();
	TEST_CHECK (fake_unit_count == 1 && given (0, KPNP_GB_LEGACY, full, svc_print));
	TEST_CHECK (fake_units[0].data[full - 1] == 'a');

	setup ();
	SV_KpnpUnit (cl, unit (full + 1, 'b', false), true, NULL);
	TEST_CHECK (cl->kpnp.overflowed && cl->netchan.message.cursize == 0 && !cl->netchan.message.overflowed);
	SV_KpnpFrame ();
	TEST_CHECK (fake_unit_count == 0);
}

// a unit larger than the whole buffer, protocol 32's bytes or GAMEDATA, is no fatal error: the client loses its place
static void test_held_too_big (void)
{
	setup ();
	// (a Com_Error aborts the test)
	SV_KpnpUnit (cl, unit ((int)sizeof(cl->netchan.message_buf) + 1, 'a', false), true, NULL);
	TEST_CHECK (cl->kpnp.overflowed && cl->netchan.message.cursize == 0 && !cl->netchan.message.overflowed);
	SV_KpnpFrame ();
	TEST_CHECK (fake_unit_count == 0);

	setup ();
	fake_gamedata_size = sizeof(cl->netchan.message_buf) + 1000;
	SV_KpnpUnit (cl, unit (900, 'a', true), true, NULL);
	TEST_CHECK (cl->kpnp.overflowed && cl->netchan.message.cursize == 0 && !cl->netchan.message.overflowed);
	SV_KpnpFrame ();
	TEST_CHECK (fake_unit_count == 0);
}

// the object a wide level made for the local client (sv_kpnp 0) puts nothing of another machine's to the library: its
// datagrams are protocol 32's, its connect request is refused on the wide level as protocol 32's is and answered as
// protocol 32 on an open one; the local client's datagrams go to the library
static void test_local_only (void)
{
	client_t			*other = &test_clients[1];
	const client_kpnp_t	old = { 0 };

	setup ();
	net_from.type = NA_IP;
	net_from.ip[0] = 10;
	TEST_CHECK (!SV_KpnpDatagram ());
	TEST_CHECK (SV_KpnpClosedDoor ("closed") == SV_DOOR_P32);
	TEST_CHECK (SV_KpnpConnect (other, &old) == NULL);		// refused: the level is not open
	fake_level_wide = false;
	TEST_CHECK (SV_KpnpConnect (other, &old) && !*SV_KpnpConnect (other, &old));	// protocol 32 on an open level
	TEST_CHECK (fake_requests == 0 && !other->kpnp.id);

	net_from.type = NA_LOOPBACK;
	SV_KpnpDatagram ();
	TEST_CHECK (fake_requests == 1);
}

#define SENTENCE	"This server's movement module needs a newer Community Kingpin client."
#define CLOSED		"This level needs movement-module support: use a Community Kingpin client over KPNP with cl_movecode 1."

// the extensions a HELLO lists, by what a client offers: movement modules (and wide movement), the declaring modules, the
// oriented trace, the presentation and the sphere trace
static const char *const	hello_movecode[] = { KP_MOVE_WIDE_DRAFT1, NETKPNP_EXT_MOVECODE, NULL };
static const char *const	hello_modes[] = { KP_MOVE_WIDE_DRAFT1, NETKPNP_EXT_MOVECODE, NETKPNP_EXT_MOVEMODES, NULL };
static const char *const	hello_all[] = { KP_MOVE_WIDE_DRAFT1, NETKPNP_EXT_MOVECODE, NETKPNP_EXT_MOVEMODES,
							NETKPNP_EXT_MOVEORIENTED, NULL };
static const char *const	hello_four[] = { KP_MOVE_WIDE_DRAFT1, NETKPNP_EXT_MOVECODE, NETKPNP_EXT_MOVEMODES,
							NETKPNP_EXT_MOVEORIENTED, NETKPNP_EXT_MOVEPRESENT, NULL };
static const char *const	hello_five[] = { KP_MOVE_WIDE_DRAFT1, NETKPNP_EXT_MOVECODE, NETKPNP_EXT_MOVEMODES,
							NETKPNP_EXT_MOVEORIENTED, NETKPNP_EXT_MOVEPRESENT, NETKPNP_EXT_MOVESPHERE, NULL };
static const char *const	hello_wide[] = { KP_MOVE_WIDE_DRAFT1, NULL };

// slot 0 is a new connection whose HELLO lists ext, on a server whose game runs a movement module that declares its
// movement types, with imports imports the calls it names (a space-separated list) and with presents declares more
// than KPM_DECL_SIZE_1 bytes (the presentation's view rules); the HELLO is taken
static void hello_imports (const char *const *ext, qboolean declares, const char *imports, qboolean local,
	qboolean presents)
{
	setup ();
	fake_module = true;
	svs.frame_msec = 25;
	fake_declares = declares;
	fake_imports = imports;
	fake_presents = presents;
	fake_hello_ext = ext;
	cl->kpnp.hello = false;
	cl->kpnp.level_due = false;
	cl->netchan.remote_address.type = local ? NA_LOOPBACK : NA_IP;
	Fake_Connected (1);
	SV_KpnpFrame ();
}

// the same, for a module that imports the oriented trace or nothing
static void hello (const char *const *ext, qboolean declares, qboolean oriented, qboolean local, qboolean presents)
{
	hello_imports (ext, declares, oriented ? KPM_IMPORT_TRACE_ORIENTED : NULL, local, presents);
}

// the client was closed once with reason 3 and text, and dropped, and never took its place in the level
static qboolean refused (const char *text)
{
	return fake_close_count == 1 && fake_close_reason == KPNP_CLOSE_EXTENSION && !strcmp (fake_close_text, text)
		&& fake_drops == 1 && !cl->kpnp.hello;
}

static qboolean admitted (void)
{
	return fake_close_count == 0 && fake_drops == 0 && cl->kpnp.hello;
}

// a module that imports the oriented trace admits a remote client only when its HELLO lists the oriented trace's
// extension, and the local client without it; a module that does not import it admits the older client
static void test_door_oriented (void)
{
	hello (hello_modes, true, true, false, false);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVEORIENTED ")"));
	TEST_CHECK (cl->state == cs_zombie);

	hello (hello_all, true, true, false, false);
	TEST_CHECK (admitted ());

	hello (hello_modes, true, true, true, false);
	TEST_CHECK (admitted ());

	hello (hello_modes, true, false, false, false);
	TEST_CHECK (admitted ());

	hello (hello_movecode, false, true, false, false);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVEORIENTED ")"));
}

// a client that lacks several gates is told of each, in the order of the gates, in one text, with the sentence of the
// first it lacks (the closed level's when that is the movement modules')
static void test_door_order (void)
{
	hello (hello_movecode, true, true, false, false);
	TEST_CHECK (refused (SENTENCE " (extensions " NETKPNP_EXT_MOVEMODES ", " NETKPNP_EXT_MOVEORIENTED ")"));

	hello (hello_movecode, true, false, false, false);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVEMODES ")"));

	hello (hello_wide, true, true, false, false);
	TEST_CHECK (refused (CLOSED " (extensions " NETKPNP_EXT_MOVECODE ", " NETKPNP_EXT_MOVEMODES ", "
		NETKPNP_EXT_MOVEORIENTED ")"));

	hello (hello_wide, false, true, false, false);
	TEST_CHECK (refused (CLOSED " (extensions " NETKPNP_EXT_MOVECODE ", " NETKPNP_EXT_MOVEORIENTED ")"));

	hello (hello_wide, true, false, false, false);
	TEST_CHECK (refused (CLOSED " (extensions " NETKPNP_EXT_MOVECODE ", " NETKPNP_EXT_MOVEMODES ")"));

	hello (hello_wide, false, false, false, false);
	TEST_CHECK (refused (CLOSED " (extension " NETKPNP_EXT_MOVECODE ")"));

	hello (hello_wide, true, true, true, false);
	TEST_CHECK (admitted ());

	fake_module = false;
	cl->kpnp.hello = false;
	cl->netchan.remote_address.type = NA_IP;
	Fake_Connected (1);
	SV_KpnpFrame ();
	TEST_CHECK (admitted ());
}

// a module whose declaration is longer than KPM_DECL_SIZE_1 admits a remote client only when its HELLO lists the
// presentation's extension too, and the local client without it; one whose declaration is KPM_DECL_SIZE_1 bytes
// admits the older client
static void test_door_present (void)
{
	hello (hello_all, true, true, false, true);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVEPRESENT ")"));
	TEST_CHECK (cl->state == cs_zombie);

	hello (hello_four, true, true, false, true);
	TEST_CHECK (admitted ());

	hello (hello_all, true, true, true, true);
	TEST_CHECK (admitted ());

	hello (hello_all, true, true, false, false);
	TEST_CHECK (admitted ());

	// a client with the movement modules alone, on a module that declares nothing else
	hello (hello_movecode, false, false, false, true);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVEPRESENT ")"));
}

// a module that imports the sphere trace admits a remote client only when its HELLO lists the sphere trace's extension,
// and the local client without it; a module that does not import it admits the older client
static void test_door_sphere (void)
{
	hello_imports (hello_four, true, KPM_IMPORT_TRACE_SPHERE, false, true);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVESPHERE ")"));
	TEST_CHECK (cl->state == cs_zombie);

	hello_imports (hello_five, true, KPM_IMPORT_TRACE_SPHERE, false, true);
	TEST_CHECK (admitted ());

	hello_imports (hello_four, true, KPM_IMPORT_TRACE_SPHERE, true, true);
	TEST_CHECK (admitted ());

	hello_imports (hello_four, true, KPM_IMPORT_TRACE_ORIENTED, false, true);
	TEST_CHECK (admitted ());

	// the oriented trace's import does not stand for the sphere's: a module that imports both needs both names
	hello_imports (hello_modes, true, KPM_IMPORT_TRACE_ORIENTED " " KPM_IMPORT_TRACE_SPHERE, false, false);
	TEST_CHECK (refused (SENTENCE " (extensions " NETKPNP_EXT_MOVEORIENTED ", " NETKPNP_EXT_MOVESPHERE ")"));

	hello_imports (hello_movecode, false, KPM_IMPORT_TRACE_SPHERE, false, false);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVESPHERE ")"));
}

// every gate, in the order MOVECODE, MODES, ORIENTED, PRESENT, SPHERE, in the text of a client that lacks them all: the
// longest text a client can be closed with, pinned byte for byte. It is 233 of KPNP_CLOSE_TEXT_MAX's 255 bytes with the
// sentence of the closed level; a sixth gate would not fit with this sentence
static void test_door_five (void)
{
	const char	*all = "This level needs movement-module support: use a Community Kingpin client over KPNP with "
		"cl_movecode 1. (extensions KP_DRAFT_MOVECODE_1, KP_DRAFT_MOVE_MODES_1, KP_DRAFT_MOVE_ORIENTED_1, "
		"KP_DRAFT_MOVE_PRESENT_1, KP_DRAFT_MOVE_SPHERE_1)";

	hello_imports (hello_wide, true, KPM_IMPORT_TRACE_ORIENTED " " KPM_IMPORT_TRACE_SPHERE, false, true);
	TEST_CHECK (refused (all));
	TEST_CHECK (strlen (fake_close_text) == 233);
	TEST_CHECK (strlen (all) == 233 && 233 <= KPNP_CLOSE_TEXT_MAX);

	hello_imports (hello_movecode, true, KPM_IMPORT_TRACE_ORIENTED " " KPM_IMPORT_TRACE_SPHERE, false, true);
	TEST_CHECK (refused (SENTENCE " (extensions " NETKPNP_EXT_MOVEMODES ", " NETKPNP_EXT_MOVEORIENTED ", "
		NETKPNP_EXT_MOVEPRESENT ", " NETKPNP_EXT_MOVESPHERE ")"));

	hello_imports (hello_modes, true, KPM_IMPORT_TRACE_ORIENTED " " KPM_IMPORT_TRACE_SPHERE, false, true);
	TEST_CHECK (refused (SENTENCE " (extensions " NETKPNP_EXT_MOVEORIENTED ", " NETKPNP_EXT_MOVEPRESENT ", "
		NETKPNP_EXT_MOVESPHERE ")"));

	hello_imports (hello_all, true, KPM_IMPORT_TRACE_ORIENTED " " KPM_IMPORT_TRACE_SPHERE, false, true);
	TEST_CHECK (refused (SENTENCE " (extensions " NETKPNP_EXT_MOVEPRESENT ", " NETKPNP_EXT_MOVESPHERE ")"));

	hello_imports (hello_wide, false, KPM_IMPORT_TRACE_SPHERE, false, true);
	TEST_CHECK (refused (CLOSED " (extensions " NETKPNP_EXT_MOVECODE ", " NETKPNP_EXT_MOVEPRESENT ", "
		NETKPNP_EXT_MOVESPHERE ")"));

	hello_imports (hello_wide, true, KPM_IMPORT_TRACE_ORIENTED " " KPM_IMPORT_TRACE_SPHERE, true, true);
	TEST_CHECK (admitted ());
}

TEST_LIST = {
	{ "unit_kinds", test_unit_kinds },
	{ "held_kinds", test_held_kinds },
	{ "held_overflow", test_held_overflow },
	{ "held_edge", test_held_edge },
	{ "held_too_big", test_held_too_big },
	{ "local_only", test_local_only },
	{ "door_oriented", test_door_oriented },
	{ "door_order", test_door_order },
	{ "door_present", test_door_present },
	{ "door_sphere", test_door_sphere },
	{ "door_five", test_door_five },
	{ NULL, NULL }
};
