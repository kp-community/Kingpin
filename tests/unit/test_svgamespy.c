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
// unit tests of the info section of the server's GameSpy query reply (server/sv_gamespy.c): the text for a server's
// usual values, and a hostname too long for its pair, which is cut. No socket is opened.
//
// Partitions (what, partition, representative input, case):
//
//   values        a server's usual values; slots free,   each key with its value, in order; only     info_values
//                 connected, spawned, disconnected       connected and spawned players counted
//   long value    a hostname of 300 characters           the hostname cut to fit its pair; every     info_long_value
//                                                        other pair whole
#include "acutest.h"
#include "../../server/sv_gamespy.c"		// NOLINT(bugprone-suspicious-include): the unit under test (its sections are static)
#include "fakes.h"

// what sv_gamespy.c reads from the rest of the server (sv_main.c, common.c)
server_static_t	svs;
cvar_t			*maxclients, *dedicated, *public_server;

char *SV_BrowserInfo (void) { return "\\mapname\\kpdm1"; }
const char *Com_VersionString (void) { return "1.23"; }

#define	SLOTS	8

static client_t	slots[SLOTS];
static char		section[GS_SECTION];

// a server with SLOTS slots, two players in it, and the given hostname
static void Start (char *hostname)
{
	Fake_Reset ();
	memset (slots, 0, sizeof(slots));
	svs.clients = slots;
	maxclients = Cvar_Get ("maxclients", "8", 0);
	slots[0].state = cs_spawned;
	slots[2].state = cs_connected;
	slots[3].state = cs_zombie;
	Cvar_Get ("hostname", "0", 0)->string = hostname;
	Cvar_Get ("port", "27910", 0);
	Cvar_Get ("mapname", "kpdm1", 0);
	Cvar_Get ("gamename", "main", 0);
	section[0] = 0;
}

static void test_info_values (void)
{
	Start ("Poison'ville");
	SV_GameSpyInfo (section);
	TEST_CHECK (!strcmp (section, "\\hostname\\Poison'ville\\hostport\\27910\\mapname\\kpdm1\\gametype\\main"
		"\\numplayers\\2\\maxplayers\\8\\gamemode\\openplaying"));
	TEST_MSG ("section: %s", section);
	TEST_CHECK (!fake_log[0]);
	TEST_MSG ("log: %s", fake_log);
}

static void test_info_long_value (void)
{
	static char	hostname[301], expected[512];

	memset (hostname, 'h', sizeof(hostname) - 1);
	Start (hostname);
	SV_GameSpyInfo (section);
	// the pair is cut to 199 characters, the buffer less its terminator: \hostname\ and the first 189 of the value
	Com_sprintf (expected, sizeof(expected), "\\hostname\\%.189s\\hostport\\27910\\mapname\\kpdm1\\gametype\\main"
		"\\numplayers\\2\\maxplayers\\8\\gamemode\\openplaying", hostname);
	TEST_CHECK (!strcmp (section, expected));
	TEST_MSG ("section: %s", section);
	TEST_CHECK (strstr (fake_log, "Com_sprintf: overflow of 310 in 200") != NULL);
	TEST_MSG ("log: %s", fake_log);
}

TEST_LIST = {
	{ "info_values", test_info_values },
	{ "info_long_value", test_info_long_value },
	{ NULL, NULL }
};
