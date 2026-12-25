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
// unit tests of the units server/sv_kpnp.c holds for a KPNP client while its level is due, against the fake libkpnp of
// fakes_svkpnp.c: they follow the level in their order, each a unit of its own, and never overflow the slot's buffer
#include "acutest.h"
#include "fakes.h"
#include "fakes_svkpnp.h"

#define TEST_SLOTS		2

static client_t		test_clients[TEST_SLOTS];
static client_t		*cl;
static byte			test_data[MAX_MSGLEN];

// the server's object, and slot 0 a KPNP client whose level is due
static void setup (void)
{
	Fake_Reset ();
	memset (test_clients, 0, sizeof(test_clients));
	svs.clients = test_clients;
	maxclients = Cvar_Get ("maxclients", "2", 0);
	Cvar_Get ("sv_kpnp", "1", 0);
	sv_movement = Cvar_Get ("sv_movement", "", 0);
	fake_unit_count = 0;
	fake_level_result = KPNP_OK;
	fake_drops = 0;
	SV_KpnpShutdown (false);
	SV_KpnpInit ();
	SV_KpnpStart ();

	cl = &test_clients[0];
	cl->state = cs_spawned;
	cl->kpnp.id = 1;
	cl->kpnp.hello = true;
	cl->kpnp.level_due = true;
	SZ_Init (&cl->netchan.message, cl->netchan.message_buf, sizeof(cl->netchan.message_buf));
	cl->netchan.message.allowoverflow = true;
}

// a unit of size bytes, message svc_print then fill
static sizebuf_t *unit (int size, byte fill)
{
	static sizebuf_t	u;

	memset (test_data, fill, sizeof(test_data));
	test_data[0] = svc_print;
	SZ_Init (&u, test_data, sizeof(test_data));
	u.cursize = size;
	return &u;
}

// unit i given to the library is reliable, of size bytes, and filled with fill after its message byte
static int given (int i, int size, byte fill)
{
	return i < fake_unit_count && fake_units[i].reliable && fake_units[i].size == size
		&& fake_units[i].data[0] == svc_print && fake_units[i].data[size - 1] == fill;
}

// while the level is due, reliable units are held and unreliable ones dropped; once the level is sent, each follows it
// as a unit of its own, in order
static void test_held (void)
{
	int		held;

	setup ();
	SV_KpnpUnit (cl, unit (5, 'a'), true, NULL);
	SV_KpnpUnit (cl, unit (9, 'b'), false, NULL);
	SV_KpnpUnit (cl, unit (4, 'c'), true, NULL);
	SV_KpnpUnit (cl, unit (3, 'd'), true, NULL);
	held = cl->netchan.message.cursize;
	TEST_CHECK (fake_unit_count == 0 && held == 2 + 5 + 2 + 4 + 2 + 3);

	fake_level_result = KPNP_E_BUFFER;		// the level does not fit yet: still due, nothing sent
	SV_KpnpFrame ();
	TEST_CHECK (cl->kpnp.level_due && fake_unit_count == 0 && cl->netchan.message.cursize == held);

	fake_level_result = KPNP_OK;
	SV_KpnpFrame ();
	TEST_CHECK (!cl->kpnp.level_due && cl->netchan.message.cursize == 0 && !cl->kpnp.overflowed);
	TEST_CHECK (fake_unit_count == 3);
	TEST_CHECK (given (0, 5, 'a') && given (1, 4, 'c') && given (2, 3, 'd'));
}

// a unit that does not fit beside what is held is not written: the client loses its place, the buffer holds whole
// units only, nothing is sent once the level is, and the client is dropped at its send
static void test_held_overflow (void)
{
	int		held;

	setup ();
	SV_KpnpUnit (cl, unit (500, 'a'), true, NULL);
	SV_KpnpUnit (cl, unit (500, 'b'), true, NULL);
	held = cl->netchan.message.cursize;
	TEST_CHECK (held == 2 * 502 && !cl->kpnp.overflowed);
	SV_KpnpUnit (cl, unit (500, 'c'), true, NULL);
	TEST_CHECK (cl->kpnp.overflowed && cl->netchan.message.cursize == held && !cl->netchan.message.overflowed);
	SV_KpnpUnit (cl, unit (5, 'd'), true, NULL);
	TEST_CHECK (cl->netchan.message.cursize == held);

	SV_KpnpFrame ();
	TEST_CHECK (!cl->kpnp.level_due && fake_unit_count == 0 && cl->netchan.message.cursize == 0);
	sv.state = ss_game;
	SV_KpnpSend (cl);
	TEST_CHECK (fake_drops == 1);
	sv.state = ss_dead;
}

// a unit whose length and bytes fill the buffer exactly is held and sent; one a byte larger costs the client its place
static void test_held_edge (void)
{
	int		full = (int)sizeof(cl->netchan.message_buf) - 2;

	setup ();
	SV_KpnpUnit (cl, unit (full, 'a'), true, NULL);
	TEST_CHECK (!cl->kpnp.overflowed && cl->netchan.message.cursize == cl->netchan.message.maxsize);
	SV_KpnpFrame ();
	TEST_CHECK (fake_unit_count == 1 && given (0, full, 'a'));

	setup ();
	SV_KpnpUnit (cl, unit (full + 1, 'b'), true, NULL);
	TEST_CHECK (cl->kpnp.overflowed && cl->netchan.message.cursize == 0 && !cl->netchan.message.overflowed);
	SV_KpnpFrame ();
	TEST_CHECK (fake_unit_count == 0);
}

// a unit larger than the whole buffer is no fatal error: the client loses its place
static void test_held_too_big (void)
{
	int		size = (int)sizeof(cl->netchan.message_buf) + 1;

	setup ();
	SV_KpnpUnit (cl, unit (size, 'a'), true, NULL);		// (a Com_Error aborts the test)
	TEST_CHECK (cl->kpnp.overflowed && cl->netchan.message.cursize == 0 && !cl->netchan.message.overflowed);
	SV_KpnpFrame ();
	TEST_CHECK (fake_unit_count == 0);
}

TEST_LIST = {
	{ "held", test_held },
	{ "held_overflow", test_held_overflow },
	{ "held_edge", test_held_edge },
	{ "held_too_big", test_held_too_big },
	{ NULL, NULL }
};
