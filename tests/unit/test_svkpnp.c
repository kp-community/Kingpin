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
// gives lag compensation, whether SV_KpnpStart makes the server object (for each local client, sv_kpnp and maxclients),
// a level the library refuses, which restarts or drops each KPNP client, whether a level's file list is made (only
// when other machines may join), the software text of its HELLO, and the door a remote client's HELLO goes through
// when the game runs a movement module
#include <limits.h>
#include "acutest.h"
#include "fakes.h"
#include "fakes_svkpnp.h"
#include "kp_build.h"
#include "../../qcommon/net_kpnp.h"
#include "../../qcommon/kpmovecode.h"

#define TEST_SLOTS		2
#define ACK_NOT_CALLED	(-2)	// acked_time's answer when SV_AntilagAck was not called

static client_t		test_clients[TEST_SLOTS];
static client_t		*cl;
static msglog_t		test_log;
static msgitem_t	test_items[8];
static byte			test_data[MAX_MSGLEN];

// a wide level, the server's object of a game with a local client (sv_kpnp 0), and slot 0 a KPNP client whose level
// is due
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
	fake_event_count = 0;
	fake_item_count = 0;
	fake_sent_event_count = 0;
	fake_event_result = KPNP_OK;
	fake_level_closed = false;
	fake_close_count = 0;
	fake_close_reason = 0;
	fake_begin_result = KPNP_E_STATE;
	fake_manifest_calls = 0;
	fake_files_builds = 0;
	fake_files_clears = 0;
	memset (&fake_ack, 0, sizeof(fake_ack));
	memset (&net_from, 0, sizeof(net_from));
	net_from.type = NA_LOOPBACK;
	SV_KpnpInit ();				// sv_kpnp 0
	SV_KpnpShutdown (false);
	SV_KpnpStart (true);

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

#define TEST_SOUND_INDEX	9
#define TEST_SOUND_SHORT	(37 * 8 + 4)	// entity 37, channel 4

// a unit the game wrote by hand, not logged: a sound message with these flags, sound TEST_SOUND_INDEX, entity and
// channel TEST_SOUND_SHORT, volume 128, attenuation 128, offset 50 and position (100, -200.5, 300)
static sizebuf_t *sound_unit (int flags)
{
	static sizebuf_t	u;

	SZ_Init (&u, test_data, sizeof(test_data));
	MSG_WriteByte (&u, svc_sound);
	MSG_WriteByte (&u, flags);
	MSG_WriteByte (&u, TEST_SOUND_INDEX);
	if (flags & SND_VOLUME)
		MSG_WriteByte (&u, 128);
	if (flags & SND_ATTENUATION)
		MSG_WriteByte (&u, 128);
	if (flags & (SND_OFFSET | SND_OFFSET_NEG))
		MSG_WriteByte (&u, 50);
	if (flags & SND_ENT)
		MSG_WriteShort (&u, TEST_SOUND_SHORT);
	if (flags & SND_POS)
	{
		MSG_WriteShort (&u, 100 * 8);
		MSG_WriteShort (&u, -200 * 8 - 4);
		MSG_WriteShort (&u, 300 * 8);
	}
	return &u;
}

// the values protocol 32's client reads from sound_unit (flags)
static msgk_sound_t read_sound (int flags)
{
	msgk_sound_t	s;

	memset (&s, 0, sizeof(s));
	s.index = TEST_SOUND_INDEX;
	s.volume = flags & SND_VOLUME ? (float)(128 / 255.0) : (float)DEFAULT_SOUND_PACKET_VOLUME;
	s.attenuation = flags & SND_ATTENUATION ? 2.0f : (float)DEFAULT_SOUND_PACKET_ATTENUATION;
	if (flags & SND_OFFSET)
		s.offset = (float)(50 / 1000.0);
	else if (flags & SND_OFFSET_NEG)
		s.offset = (float)(-50 / 64.0);
	if (flags & SND_ENT)
	{
		s.entity = 37;
		s.channel = 4;
	}
	if (flags & SND_POS)
	{
		s.flags = MSGK_SOUND_POSITIONED;
		VectorSet (s.origin, 100, -200.5f, 300);
	}
	return s;
}

static qboolean sound_equal (const msgk_sound_t *a, const msgk_sound_t *b)
{
	return a->index == b->index && a->entity == b->entity && a->channel == b->channel && a->flags == b->flags
		&& a->origin[0] == b->origin[0] && a->origin[1] == b->origin[1] && a->origin[2] == b->origin[2]
		&& a->volume == b->volume && a->attenuation == b->attenuation && a->offset == b->offset;
}

// event i given to the library is a sound with the values protocol 32's client reads from sound_unit (flags)
static qboolean sent_sound (int i, int flags, qboolean reliable)
{
	msgk_sound_t	exp = read_sound (flags);

	return i < fake_sent_event_count && fake_sent_events[i].cls == MSGK_SOUND
		&& fake_sent_events[i].reliable == reliable && sound_equal (&fake_sent_events[i].sound, &exp);
}

// a unit of one sound message the game wrote itself is one sound event with the values protocol 32's client reads, for
// each flag alone and all together, reliable or not; no game bytes are sent, and the counts say so
static void test_sound_unit (void)
{
	static const int	flags[] = { 0, SND_VOLUME, SND_ATTENUATION, SND_OFFSET, SND_OFFSET_NEG, SND_ENT, SND_POS,
		SND_VOLUME | SND_ATTENUATION | SND_OFFSET | SND_ENT | SND_POS };
	qboolean			reliable = false;
	int					i;

	setup ();
	cl->kpnp.level_due = false;
	for (i = 0; i < (int)(sizeof(flags) / sizeof(flags[0])); i++)
	{
		TEST_CASE_ ("flags %d", flags[i]);
		reliable = !reliable;
		SV_KpnpUnit (cl, sound_unit (flags[i]), reliable, NULL);
		TEST_CHECK (fake_sent_event_count == i + 1 && sent_sound (i, flags[i], reliable));
	}
	TEST_CHECK (fake_unit_count == 0);
	TEST_CHECK (cl->kpnp.counts.game_sounds == 8 && cl->kpnp.counts.sound_events == 8);
	TEST_CHECK (cl->kpnp.counts.game_sounds_unsent == 0 && !cl->kpnp.overflowed);
}

// a sound unit that is cut short, has a byte after the sound, a print after it, or a channel short of 0x8000 or more (a
// negative entity) is not sent, and counted
static void test_sound_unsent (void)
{
	sizebuf_t	*u;

	setup ();
	cl->kpnp.level_due = false;
	u = sound_unit (SND_ENT);
	u->cursize--;
	SV_KpnpUnit (cl, u, true, NULL);
	u = sound_unit (SND_ENT);
	MSG_WriteByte (u, 0);
	SV_KpnpUnit (cl, u, true, NULL);
	u = sound_unit (SND_ENT);
	MSG_WriteByte (u, svc_print);
	MSG_WriteByte (u, PRINT_HIGH);
	MSG_WriteString (u, "after the sound\n");
	SV_KpnpUnit (cl, u, true, NULL);
	u = sound_unit (0);
	u->data[1] = SND_ENT;
	MSG_WriteShort (u, 0x8000);
	SV_KpnpUnit (cl, u, false, NULL);
	TEST_CHECK (fake_sent_event_count == 0 && fake_unit_count == 0 && !cl->kpnp.overflowed);
	TEST_CHECK (cl->kpnp.counts.game_sounds_unsent == 4 && cl->kpnp.counts.game_sounds == 0);
}

// a sound unit the library refuses (its buffer is full) is counted as unsent, not as a game sound; a reliable one also
// costs the client its place, as game bytes do
static void test_sound_refused (void)
{
	setup ();
	cl->kpnp.level_due = false;
	fake_event_result = KPNP_E_BUFFER;
	SV_KpnpUnit (cl, sound_unit (SND_ENT), false, NULL);
	TEST_CHECK (fake_sent_event_count == 1 && !cl->kpnp.overflowed);
	TEST_CHECK (cl->kpnp.counts.game_sounds == 0 && cl->kpnp.counts.game_sounds_unsent == 1);
	TEST_CHECK (cl->kpnp.counts.sound_events == 0);
	SV_KpnpUnit (cl, sound_unit (SND_ENT), true, NULL);
	TEST_CHECK (fake_sent_event_count == 2 && cl->kpnp.overflowed);
	TEST_CHECK (cl->kpnp.counts.game_sounds == 0 && cl->kpnp.counts.game_sounds_unsent == 2);
}

// a reliable sound unit written while the client's level is due is held and carried as a sound event once the level
// is sent, in its order among the units held; an unreliable one is dropped, as any unreliable unit then
static void test_sound_held (void)
{
	setup ();
	SV_KpnpUnit (cl, unit (5, 'a', false), true, NULL);
	SV_KpnpUnit (cl, sound_unit (SND_ENT | SND_VOLUME), true, NULL);
	SV_KpnpUnit (cl, sound_unit (SND_ENT), false, NULL);
	SV_KpnpUnit (cl, unit (4, 'b', false), true, NULL);
	TEST_CHECK (fake_sent_event_count == 0 && fake_unit_count == 0);

	SV_KpnpFrame ();
	TEST_CHECK (!cl->kpnp.level_due && cl->netchan.message.cursize == 0);
	TEST_CHECK (fake_sent_event_count == 1 && sent_sound (0, SND_ENT | SND_VOLUME, true));
	TEST_CHECK (fake_unit_count == 2);
	TEST_CHECK (given (0, KPNP_GB_LEGACY, 5, svc_print) && given (1, KPNP_GB_LEGACY, 4, svc_print));
	TEST_CHECK (cl->kpnp.counts.game_sounds == 1 && cl->kpnp.counts.game_sounds_unsent == 0);
}

// a sound the game wrote on a wide level is read from its GAMEDATA items: a position past 4096 units is carried as
// written; a unit with an item after the sound's is not sent, and counted
static void test_sound_gamedata (void)
{
	static const msgitem_t	items[] = {
		{ MI_BYTE, { .num = svc_sound } }, { MI_BYTE, { .num = SND_ENT | SND_POS } },
		{ MI_BYTE, { .num = TEST_SOUND_INDEX } }, { MI_SHORT, { .num = TEST_SOUND_SHORT } },
		{ MI_POS, { .pos = { 5000 * 8 + 4, -6000 * 8, 8 } } }, { MI_BYTE, { .num = 0 } } };

	setup ();
	cl->kpnp.level_due = false;
	memcpy (fake_items, items, sizeof(items));
	fake_item_count = 6;
	fake_gamedata_size = 5;
	SV_KpnpUnit (cl, unit (12, 'a', true), true, NULL);
	TEST_CHECK (fake_sent_event_count == 1 && fake_unit_count == 0);
	TEST_CHECK (fake_sent_events[0].sound.entity == 37 && fake_sent_events[0].sound.channel == 4);
	TEST_CHECK (fake_sent_events[0].sound.index == TEST_SOUND_INDEX);
	TEST_CHECK (fake_sent_events[0].sound.flags == MSGK_SOUND_POSITIONED);
	TEST_CHECK (fake_sent_events[0].sound.origin[0] == 5000.5f && fake_sent_events[0].sound.origin[1] == -6000);
	TEST_CHECK (fake_sent_events[0].sound.origin[2] == 1);

	fake_gamedata_size = 6;
	SV_KpnpUnit (cl, unit (12, 'b', true), true, NULL);
	TEST_CHECK (fake_sent_event_count == 1 && fake_unit_count == 0);
	TEST_CHECK (cl->kpnp.counts.game_sounds == 1 && cl->kpnp.counts.game_sounds_unsent == 1);
}

// units that do not start with a sound message: a configuration string message goes nowhere (the tables carry
// them), and any other reaches the library unchanged, which judges it by its first byte (message 22 included)
static void test_unit_others (void)
{
	sizebuf_t	*u;

	setup ();
	cl->kpnp.level_due = false;
	u = unit (8, 'a', false);
	u->data[0] = svc_configstring;
	SV_KpnpUnit (cl, u, true, NULL);
	TEST_CHECK (fake_unit_count == 0 && fake_sent_event_count == 0);

	u = unit (8, 'b', false);
	SV_KpnpUnit (cl, u, true, NULL);
	TEST_CHECK (given (0, KPNP_GB_LEGACY, 8, svc_print) && !memcmp (fake_units[0].data, u->data, 8));
	u = unit (3, 'c', false);
	u->data[0] = 22;
	SV_KpnpUnit (cl, u, false, NULL);
	TEST_CHECK (fake_unit_count == 2 && fake_units[1].data[0] == 22 && !memcmp (fake_units[1].data, u->data, 3));
	TEST_CHECK (fake_sent_event_count == 0);
	TEST_CHECK (cl->kpnp.counts.game_sounds_unsent == 0 && cl->kpnp.counts.game_sounds == 0);
}

// the object a game with a local client has (sv_kpnp 0) puts nothing of another machine's to the library: its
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

// there is a server object: a datagram from net_from, the loopback, reaches the library
static qboolean has_object (void)
{
	const int	before = fake_requests;

	SV_KpnpDatagram ();
	return fake_requests > before;
}

// SV_KpnpStart for each local client, sv_kpnp and maxclients: whether it makes an object, and what SV_KpnpOn,
// SV_KpnpServesWide and the server information then say
static void test_start_matrix (void)
{
	static const struct
	{
		qboolean	local;
		int			sv_kpnp, clients;
		qboolean	object, on;
	} row[] = {
		{ true, 0, 2, true, false },
		{ true, 0, 1, true, false },
		{ true, 1, 1, true, false },
		{ true, 1, 2, true, true },
		{ false, 0, 2, false, false },
		{ false, 0, 1, false, false },
		{ false, 1, 1, false, false },
		{ false, 1, 2, true, true },
	};
	char	info[MAX_INFO_STRING];
	int		i;

	for (i = 0; i < (int)(sizeof(row) / sizeof(row[0])); i++)
	{
		setup ();
		SV_KpnpShutdown (false);
		TEST_CHECK (!has_object ());
		Cvar_Get ("sv_kpnp", "0", 0)->value = (float)row[i].sv_kpnp;
		maxclients->value = (float)row[i].clients;
		dedicated->value = row[i].local ? 0.0f : 1.0f;
		SV_KpnpStart (row[i].local);
		TEST_CHECK (has_object () == row[i].object);
		TEST_CHECK (SV_KpnpServesWide () == (row[i].local || row[i].on));
		TEST_CHECK (SV_KpnpOn () == row[i].on);
		*info = 0;
		SV_KpnpInfo (info);
		TEST_CHECK (!strcmp (Info_ValueForKey (info, "kpnp"), row[i].on ? "1" : ""));
		TEST_MSG ("row %d", i);
	}
}

// a game's object with sv_kpnp 0 and a second slot, on an open level: a remote connect request is answered as
// protocol 32's and never reaches the library, nor does a remote datagram; a loopback request and datagram do
static void test_start_remote (void)
{
	client_t			*other = &test_clients[1];
	const client_kpnp_t	old = { 0 };
	const char			*text;

	setup ();
	fake_level_wide = false;
	net_from.type = NA_IP;
	net_from.ip[0] = 10;
	text = SV_KpnpConnect (other, &old);
	TEST_CHECK (text && !*text);
	TEST_CHECK (SV_KpnpClosedDoor ("closed") == SV_DOOR_P32);
	TEST_CHECK (!SV_KpnpDatagram ());
	TEST_CHECK (fake_requests == 0 && !other->kpnp.id);

	net_from.type = NA_LOOPBACK;
	text = SV_KpnpConnect (other, &old);
	TEST_CHECK (text && fake_requests == 1);
	SV_KpnpDatagram ();
	TEST_CHECK (fake_requests == 2);
}

// declares a level, which the fake library refuses; true when that raised an error (Com_Error). Call two_clients first
static qboolean refuse_level (void)
{
	static game_export_t	game;

	game.max_edicts = 64;
	ge = &game;
	fake_error_armed = 1;
	if (setjmp (fake_error_jump) == 0)
	{
		SV_KpnpLevel ("", "q2dm1", "a title", 25);
		fake_error_armed = 0;
		return false;
	}
	return true;
}

// declares a level that the fake library takes
static void declare_level (void)
{
	static game_export_t	game;

	game.max_edicts = 64;
	ge = &game;
	fake_begin_result = KPNP_OK;
	SV_KpnpLevel ("", "q2dm1", "a title", 25);
}

// a server only its own player can join (sv_kpnp 0, or one slot even with sv_kpnp 1) makes no file list for a level,
// declares none and clears any list kept before: its player reads the server's own files. One other machines may join
// (sv_kpnp 1, two slots) makes the list and declares it; shutting down clears it.
static void test_file_list (void)
{
	setup ();
	fake_files_clears = 0;
	declare_level ();
	TEST_CHECK (fake_files_builds == 0 && fake_manifest_calls == 0 && fake_files_clears == 1);
	TEST_MSG ("sv_kpnp 0: %d builds, %d declarations, %d clears",
		fake_files_builds, fake_manifest_calls, fake_files_clears);

	setup ();
	SV_KpnpShutdown (false);
	Cvar_Get ("sv_kpnp", "0", 0)->value = 1;
	maxclients->value = 1;
	SV_KpnpStart (true);
	fake_files_clears = 0;
	declare_level ();
	TEST_CHECK (fake_files_builds == 0 && fake_manifest_calls == 0 && fake_files_clears == 1);
	TEST_MSG ("one slot: %d builds, %d declarations, %d clears",
		fake_files_builds, fake_manifest_calls, fake_files_clears);

	setup ();
	SV_KpnpShutdown (false);
	Cvar_Get ("sv_kpnp", "0", 0)->value = 1;
	SV_KpnpStart (true);
	fake_files_clears = 0;
	declare_level ();
	TEST_CHECK (fake_files_builds == 1 && fake_manifest_calls == 1 && fake_files_clears == 0);
	TEST_MSG ("remote: %d builds, %d declarations, %d clears",
		fake_files_builds, fake_manifest_calls, fake_files_clears);
	SV_KpnpShutdown (false);
	TEST_CHECK (fake_files_clears == 1);
	Cvar_Get ("sv_kpnp", "0", 0)->value = 0;
}

// slot 0 the local client and slot 1 another machine's, both KPNP clients of an object made with sv_kpnp 1
static void two_clients (void)
{
	setup ();
	SV_KpnpShutdown (false);
	Cvar_Get ("sv_kpnp", "0", 0)->value = 1;
	SV_KpnpStart (true);
	fake_close_count = 0;
	test_clients[0].kpnp.id = 1;		// (the object that setup made had closed it)
	test_clients[0].netchan.remote_address.type = NA_LOOPBACK;
	svs.realtime = 500000;
	test_clients[0].lastmessage = 0;
	test_clients[1] = test_clients[0];
	test_clients[1].kpnp.id = 2;
	test_clients[1].netchan.remote_address.type = NA_IP;
	test_clients[1].netchan.remote_address.ip[0] = 10;
}

// the library refuses an open level: every KPNP client is closed as a restart and kept, marked as awaiting its
// reconnect with its time-out started again; none is dropped, and the object is gone. A later wide level makes the
// object again for the local client
static void test_refused_open (void)
{
	two_clients ();
	fake_level_wide = false;
	TEST_CHECK (!refuse_level ());
	TEST_CHECK (fake_close_count == 2 && fake_close_reason == KPNP_CLOSE_RESTART && fake_drops == 0);
	TEST_CHECK (test_clients[0].awaiting_reconnect && test_clients[1].awaiting_reconnect);
	TEST_CHECK (!test_clients[0].kpnp.id && !test_clients[1].kpnp.id);
	TEST_CHECK (test_clients[0].state == cs_spawned && test_clients[1].state == cs_spawned);
	TEST_CHECK (test_clients[0].lastmessage == svs.realtime && test_clients[1].lastmessage == svs.realtime);
	TEST_CHECK (!has_object () && strstr (fake_log, "KPNP off: the level"));
	TEST_CHECK (SV_KpnpServesWide ());
	SV_KpnpWideLevel ();
	TEST_CHECK (has_object ());
}

// the library refuses a level closed only by its map: protocol 32 takes back the local client alone. It is restarted
// and kept; the other is dropped (and closed with the object's shutdown)
static void test_refused_map (void)
{
	two_clients ();
	fake_level_wide = false;
	fake_level_closed = true;
	TEST_CHECK (!refuse_level ());
	TEST_CHECK (test_clients[0].awaiting_reconnect && !test_clients[0].kpnp.id && test_clients[0].state == cs_spawned);
	TEST_CHECK (!test_clients[1].awaiting_reconnect && test_clients[1].state == cs_zombie && fake_drops == 1);
	TEST_CHECK (fake_close_count == 2 && fake_close_reason == KPNP_CLOSE_FINISHED);
	TEST_CHECK (!has_object ());
}

// the library refuses a level beyond protocol 32: protocol 32 can take no client, so every client is dropped, the
// object is gone and the level ends with an error that says why
static void test_refused_beyond (void)
{
	two_clients ();
	fake_level_wide = true;
	TEST_CHECK (refuse_level ());
	TEST_CHECK (fake_error_code == ERR_DROP && strstr (fake_error_text, "uses wide movement"));
	TEST_CHECK (fake_drops == 2 && !test_clients[0].awaiting_reconnect && !test_clients[1].awaiting_reconnect);
	TEST_CHECK (test_clients[0].state == cs_zombie && test_clients[1].state == cs_zombie);
	TEST_CHECK (!has_object ());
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

#define SENTENCE	"This server's movement module needs a newer Community Kingpin client."

// the extensions a HELLO lists, by what a client offers: movement modules (and wide movement), the declaring
// modules, the oriented trace and the sphere trace
static const char *const	hello_movecode[] = { NETKPNP_EXT_MOVE_WIDE, NETKPNP_EXT_MOVECODE, NULL };
static const char *const	hello_modes[] = { NETKPNP_EXT_MOVE_WIDE, NETKPNP_EXT_MOVECODE, NETKPNP_EXT_MOVE_MODES,
							NULL };
static const char *const	hello_all[] = { NETKPNP_EXT_MOVE_WIDE, NETKPNP_EXT_MOVECODE, NETKPNP_EXT_MOVE_MODES,
							NETKPNP_EXT_MOVE_ORIENTED, NULL };
static const char *const	hello_sphere[] = { NETKPNP_EXT_MOVE_WIDE, NETKPNP_EXT_MOVECODE, NETKPNP_EXT_MOVE_MODES,
							NETKPNP_EXT_MOVE_ORIENTED, NETKPNP_EXT_MOVE_SPHERE, NULL };
static const char *const	hello_wide[] = { NETKPNP_EXT_MOVE_WIDE, NULL };

// slot 0 is a new connection whose HELLO lists ext, on a server whose game runs a movement module that declares its
// movement types and imports the calls imports names (a space-separated list); the HELLO is taken
static void hello_imports (const char *const *ext, qboolean declares, const char *imports, qboolean local)
{
	setup ();
	fake_module = true;
	svs.frame_msec = 25;
	fake_declares = declares;
	fake_imports = imports;
	fake_hello_ext = ext;
	cl->kpnp.hello = false;
	cl->kpnp.level_due = false;
	cl->netchan.remote_address.type = local ? NA_LOOPBACK : NA_IP;
	Fake_Connected (1);
	SV_KpnpFrame ();
}

// the same, for a module that imports the oriented trace or nothing
static void hello (const char *const *ext, qboolean declares, qboolean oriented, qboolean local)
{
	hello_imports (ext, declares, oriented ? KPM_IMPORT_TRACE_ORIENTED : NULL, local);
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
	hello (hello_modes, true, true, false);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVE_ORIENTED ")"));
	TEST_CHECK (cl->state == cs_zombie);

	hello (hello_all, true, true, false);
	TEST_CHECK (admitted ());

	hello (hello_modes, true, true, true);
	TEST_CHECK (admitted ());

	hello (hello_modes, true, false, false);
	TEST_CHECK (admitted ());

	hello (hello_movecode, false, true, false);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVE_ORIENTED ")"));
}

// a client that lacks several gates is told of each, in the order of the gates, in one text, with the sentence of the
// first it lacks (the closed level's when that is the movement modules')
static void test_door_order (void)
{
	hello (hello_movecode, true, true, false);
	TEST_CHECK (refused (SENTENCE " (extensions " NETKPNP_EXT_MOVE_MODES ", " NETKPNP_EXT_MOVE_ORIENTED ")"));

	hello (hello_movecode, true, false, false);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVE_MODES ")"));

	hello (hello_wide, true, true, false);
	TEST_CHECK (refused (FAKE_CLOSED " (extensions " NETKPNP_EXT_MOVECODE ", " NETKPNP_EXT_MOVE_MODES ", "
		NETKPNP_EXT_MOVE_ORIENTED ")"));

	hello (hello_wide, false, true, false);
	TEST_CHECK (refused (FAKE_CLOSED " (extensions " NETKPNP_EXT_MOVECODE ", " NETKPNP_EXT_MOVE_ORIENTED ")"));

	hello (hello_wide, true, false, false);
	TEST_CHECK (refused (FAKE_CLOSED " (extensions " NETKPNP_EXT_MOVECODE ", " NETKPNP_EXT_MOVE_MODES ")"));

	hello (hello_wide, false, false, false);
	TEST_CHECK (refused (FAKE_CLOSED " (extension " NETKPNP_EXT_MOVECODE ")"));

	hello (hello_wide, true, true, true);
	TEST_CHECK (admitted ());

	fake_module = false;
	cl->kpnp.hello = false;
	cl->netchan.remote_address.type = NA_IP;
	Fake_Connected (1);
	SV_KpnpFrame ();
	TEST_CHECK (admitted ());
}

// a build that does not set KP_RELEASE has the release the build reads from qcommon.h into kp_build.h, and the server
// gives libkpnp "Kingpin " and that release as its HELLO's software text
static void test_software (void)
{
	setup ();
	TEST_CHECK (!strcmp (KP_RELEASE, KP_BUILD_RELEASE));
	TEST_CHECK (fake_software && !strcmp (fake_software, "Kingpin " KP_BUILD_RELEASE));
}

// a module that imports the sphere trace admits a remote client only when its HELLO lists the sphere trace's extension,
// and the local client without it; a module that does not import it admits the older client
static void test_door_sphere (void)
{
	hello_imports (hello_all, true, KPM_IMPORT_TRACE_SPHERE, false);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVE_SPHERE ")"));
	TEST_CHECK (cl->state == cs_zombie);

	hello_imports (hello_sphere, true, KPM_IMPORT_TRACE_SPHERE, false);
	TEST_CHECK (admitted ());

	hello_imports (hello_all, true, KPM_IMPORT_TRACE_SPHERE, true);
	TEST_CHECK (admitted ());

	hello_imports (hello_all, true, KPM_IMPORT_TRACE_ORIENTED, false);
	TEST_CHECK (admitted ());

	// the oriented trace's import does not stand for the sphere's: a module that imports both needs both names
	hello_imports (hello_modes, true, KPM_IMPORT_TRACE_ORIENTED " " KPM_IMPORT_TRACE_SPHERE, false);
	TEST_CHECK (refused (SENTENCE " (extensions " NETKPNP_EXT_MOVE_ORIENTED ", " NETKPNP_EXT_MOVE_SPHERE ")"));

	hello_imports (hello_movecode, false, KPM_IMPORT_TRACE_SPHERE, false);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVE_SPHERE ")"));
}

// every gate, in the order MOVECODE, MODES, ORIENTED, SPHERE, in the text of a client that lacks them all: the longest
// text a client can be closed with, pinned byte for byte. It is 208 of KPNP_CLOSE_TEXT_MAX's 255 bytes with the
// sentence of the closed level
static void test_door_all (void)
{
	const char	*all = FAKE_CLOSED " (extensions KP_DRAFT_MOVECODE_1, KP_DRAFT_MOVE_MODES_1, KP_DRAFT_MOVE_ORIENTED_1, "
		"KP_DRAFT_MOVE_SPHERE_1)";

	hello_imports (hello_wide, true, KPM_IMPORT_TRACE_ORIENTED " " KPM_IMPORT_TRACE_SPHERE, false);
	TEST_CHECK (refused (all));
	TEST_CHECK (strlen (fake_close_text) == 208);
	TEST_CHECK (strlen (all) == 208 && 208 <= KPNP_CLOSE_TEXT_MAX);

	hello_imports (hello_movecode, true, KPM_IMPORT_TRACE_ORIENTED " " KPM_IMPORT_TRACE_SPHERE, false);
	TEST_CHECK (refused (SENTENCE " (extensions " NETKPNP_EXT_MOVE_MODES ", " NETKPNP_EXT_MOVE_ORIENTED ", "
		NETKPNP_EXT_MOVE_SPHERE ")"));

	hello_imports (hello_modes, true, KPM_IMPORT_TRACE_ORIENTED " " KPM_IMPORT_TRACE_SPHERE, false);
	TEST_CHECK (refused (SENTENCE " (extensions " NETKPNP_EXT_MOVE_ORIENTED ", " NETKPNP_EXT_MOVE_SPHERE ")"));

	hello_imports (hello_all, true, KPM_IMPORT_TRACE_ORIENTED " " KPM_IMPORT_TRACE_SPHERE, false);
	TEST_CHECK (refused (SENTENCE " (extension " NETKPNP_EXT_MOVE_SPHERE ")"));

	hello_imports (hello_wide, false, KPM_IMPORT_TRACE_SPHERE, false);
	TEST_CHECK (refused (FAKE_CLOSED " (extensions " NETKPNP_EXT_MOVECODE ", " NETKPNP_EXT_MOVE_SPHERE ")"));

	hello_imports (hello_wide, true, KPM_IMPORT_TRACE_ORIENTED " " KPM_IMPORT_TRACE_SPHERE, true);
	TEST_CHECK (admitted ());
}

TEST_LIST = {
	{ "unit_kinds", test_unit_kinds },
	{ "held_kinds", test_held_kinds },
	{ "held_overflow", test_held_overflow },
	{ "held_edge", test_held_edge },
	{ "held_too_big", test_held_too_big },
	{ "sound_unit", test_sound_unit },
	{ "sound_unsent", test_sound_unsent },
	{ "sound_refused", test_sound_refused },
	{ "sound_held", test_sound_held },
	{ "sound_gamedata", test_sound_gamedata },
	{ "unit_others", test_unit_others },
	{ "local_only", test_local_only },
	{ "start_matrix", test_start_matrix },
	{ "start_remote", test_start_remote },
	{ "file_list", test_file_list },
	{ "refused_open", test_refused_open },
	{ "refused_map", test_refused_map },
	{ "refused_beyond", test_refused_beyond },
	{ "input_acked", test_input_acked },
	{ "software", test_software },
	{ "door_oriented", test_door_oriented },
	{ "door_order", test_door_order },
	{ "door_sphere", test_door_sphere },
	{ "door_all", test_door_all },
	{ NULL, NULL }
};
