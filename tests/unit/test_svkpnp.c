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
// unit tests of what server/sv_kpnp.c does for a KPNP client, against the fake libkpnp of fakes_svkpnp.c: the units of
// game bytes it sends (their kind, and the ones held until the client's level is sent), the snapshot time an INPUT
// gives lag compensation, and the software text of its HELLO
#include <limits.h>
#include "acutest.h"
#include "fakes.h"
#include "fakes_svkpnp.h"
#include "kp_build.h"

#define TEST_SLOTS		2
#define ACK_NOT_CALLED	(-2)	// acked_time's answer when SV_AntilagAck was not called

static client_t		test_clients[TEST_SLOTS];
static client_t		*cl;
static msglog_t		test_log;
static msgitem_t	test_items[8];
static byte			test_data[MAX_MSGLEN];

// a wide level, the server's object made for the local client, and slot 0 a KPNP client whose level is due
static void setup (void)
{
	Fake_Reset ();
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
	fake_event_count = 0;
	memset (&fake_ack, 0, sizeof(fake_ack));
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

// sends an INPUT that acknowledges the snapshot of the given tick while the server is at frame now, and returns the
// time SV_AntilagAck was given, or ACK_NOT_CALLED. known is the event's acked_known
static int acked_time (uint64_t tick, uint32_t known, int now)
{
	static usercmd_t	cmd;
	kpnp_server_event	*ev = &fake_events[0];

	memset (ev, 0, sizeof(*ev));
	ev->kind = KPNP_SEV_INPUT;
	ev->conn = kpnp_conn_id_of (cl->kpnp.id);
	ev->u.input.cmd = kpnp_cmd_num_of (1);
	ev->u.input.row.p = (const uint8_t *)&cmd;
	ev->u.input.row.n = sizeof(cmd);
	ev->acked = kpnp_snap_num_of (known ? 1 : 0);
	ev->acked_tick = kpnp_tick_of (tick);
	ev->acked_known = known;
	fake_event_count = 1;
	sv.framenum = now;
	memset (&fake_ack, 0, sizeof(fake_ack));
	SV_KpnpDatagram ();
	return fake_ack.calls ? fake_ack.acked : ACK_NOT_CALLED;
}

// an INPUT gives lag compensation the time of the snapshot it acknowledges and the client's snapshot interval, both in
// milliseconds: -1 for a snapshot the server cannot use; no call while the game is paused or the client is not in it
static void test_input_acked (void)
{
	static edict_t	player;
	const int		max_tick = INT_MAX / 25;	// the largest tick whose time fits an int, at 25 ms a tick

	setup ();
	cl->edict = &player;
	cl->kpnp.level_due = false;
	sv_paused = Cvar_Get ("paused", "0", 0);
	svs.frame_msec = 25;
	cl->kpnp.snap_own = 25000;		// the client asks for a snapshot every 25000 microseconds, one tick
	TEST_CHECK (acked_time (390, 1, 400) == 390 * 25);
	TEST_CHECK (fake_ack.interval == 25 && fake_ack.player == &player);
	TEST_CHECK (acked_time (400, 1, 400) == 400 * 25);
	TEST_CHECK (acked_time (385, 1, 400) == 385 * 25);
	TEST_CHECK (acked_time (384, 1, 400) == -1);		// UPDATE_BACKUP ticks old: too old
	TEST_CHECK (acked_time (401, 1, 400) == -1);
	TEST_CHECK (acked_time (UINT64_MAX, 1, 400) == -1);
	TEST_CHECK (acked_time (0, 1, 400) == -1);
	TEST_CHECK (acked_time (390, 0, 400) == -1);
	TEST_CHECK (acked_time ((uint64_t)max_tick, 1, max_tick + 5) == max_tick * 25);
	TEST_CHECK (acked_time ((uint64_t)max_tick + 1, 1, max_tick + 5) == -1);

	cl->kpnp.snap_own = 30000;		// rounds up to two ticks (50 ms): a snapshot under 2 * UPDATE_BACKUP ticks old is used
	TEST_CHECK (acked_time (369, 1, 400) == 369 * 25 && fake_ack.interval == 50);
	TEST_CHECK (acked_time (368, 1, 400) == -1);

	cl->kpnp.snap_want = 4;			// the interval sv_maxrate gives the client: four ticks, 100 ms
	TEST_CHECK (acked_time (337, 1, 400) == 337 * 25 && fake_ack.interval == 100);
	TEST_CHECK (acked_time (336, 1, 400) == -1);

	sv_paused->value = 1;
	TEST_CHECK (acked_time (390, 1, 400) == ACK_NOT_CALLED);
	sv_paused->value = 0;
	cl->state = cs_connected;
	TEST_CHECK (acked_time (390, 1, 400) == ACK_NOT_CALLED);
}

// a build that does not set KP_RELEASE has the release the build reads from qcommon.h into kp_build.h, and the server
// gives libkpnp "Kingpin " and that release as its HELLO's software text
static void test_software (void)
{
	setup ();
	TEST_CHECK (!strcmp (KP_RELEASE, KP_BUILD_RELEASE));
	TEST_CHECK (fake_software && !strcmp (fake_software, "Kingpin " KP_BUILD_RELEASE));
}

TEST_LIST = {
	{ "unit_kinds", test_unit_kinds },
	{ "held_kinds", test_held_kinds },
	{ "held_overflow", test_held_overflow },
	{ "held_edge", test_held_edge },
	{ "held_too_big", test_held_too_big },
	{ "local_only", test_local_only },
	{ "input_acked", test_input_acked },
	{ "software", test_software },
	{ NULL, NULL }
};
