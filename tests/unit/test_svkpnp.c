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
// unit tests of what server/sv_kpnp.c and server/sv_kpnphud.c do for a KPNP client, against the fake libkpnp of
// fakes_svkpnp.c and the real HUD set (qcommon/hudset.c): the units of game bytes it sends (their kind, and the ones
// held until the client's level is sent), the snapshot time an INPUT gives lag compensation, whether SV_KpnpStart
// makes the server object (for each local client, sv_kpnp and maxclients), a level the library refuses, which restarts
// or drops each KPNP client, whether a level's file list is made (only when other machines may join), the software text
// of its HELLO, the door a remote client's HELLO goes through when the game runs a movement module, and the client's
// HUD elements: its room from the HELLO, which offers and levels give it a set, its set's lifetime, and the events that
// carry its changes within half its rate and a burst of at most 2048 bytes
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

/*
==============================================================================

the HUD elements (sv_kpnphud.c)

==============================================================================
*/

// client 0 is a KPNP client in a classic level that declared the HUD classes, offering a room for every kind and
// source, with nothing in its set; the library takes every event
static void hud_setup (void)
{
	static const hudroom_t	room = {0x7e, 0x7, 256, 4096, 65536};

	setup ();
	fake_level_wide = false;
	cl->kpnp.level_due = false;
	cl->kpnp.level.hud = true;
	cl->kpnp.hudroom = room;
	cl->kpnp.rate_stated = 25000;
	strcpy (cl->name, "hudplayer");
	svs.frame_msec = 25;
	sv.framenum = 40;
	fake_begin_result = KPNP_OK;
	fake_event_result = KPNP_OK;
	fake_sent_event_count = 0;
	memset (&fake_hello_room, 0, sizeof(fake_hello_room));
	fake_hello_room_read = false;
	fake_hello_hud = false;
	SV_KpnpHudShutdown ();
}

// begins a level that declares the HUD classes or not; it is sent to every client that has said hello
static void hud_level (qboolean declared)
{
	static game_export_t	game;

	game.max_edicts = 8;
	ge = &game;
	fake_declare_hud = declared;
	SV_KpnpLevel ("", "hudmap", "a HUD level", 25);
}

// sets element id of the set to a plain element of that kind
static void hud_set (hudset_t *set, int32_t id, int kind, int32_t x)
{
	kp_hud_element_t	e;

	memset (&e, 0, sizeof(e));
	e.size = sizeof(e);
	e.kind = kind;
	e.x = x;
	e.text_scale = 16;
	TEST_CHECK (HUD_SetElement (set, id, &e) == KP_HUD_OK);
}

// marks every change of the set sent, as though the client had been sent them
static void hud_mark_sent (hudset_t *set)
{
	hudchange_t	c;

	while (HUD_NextChange (set, &c))
		HUD_ChangeSent (set, &c);
}

// whether the set has a change not yet sent
static qboolean hud_pending (const hudset_t *set)
{
	hudchange_t	c;

	return HUD_NextChange (set, &c);
}

// client 0's set as the game's calls find it: element 3 sent, then removed, and element 1 (TEXT) set with "abc" in
// its slot 0 and the number 7 in its slot 1. Not yet sent: the removal of 3, element 1, its two slots
static hudset_t *hud_filled (void)
{
	hudset_t	*set;
	int			status;

	set = SV_ClientHudSet (0, &status);
	TEST_ASSERT (set != NULL);
	hud_set (set, 3, KP_HUD_KIND_TEXT, 0);
	hud_mark_sent (set);
	TEST_CHECK (HUD_Remove (set, 3) == KP_HUD_OK);
	hud_set (set, 1, KP_HUD_KIND_TEXT, 0);
	TEST_CHECK (HUD_SetSlot (set, 1, 0, KP_HUD_SOURCE_NUMBER, 0, "abc", 3) == KP_HUD_OK);
	TEST_CHECK (HUD_SetSlot (set, 1, 1, KP_HUD_SOURCE_NUMBER, 7, NULL, 0) == KP_HUD_OK);
	return set;
}

// event i the library took is of class cls for id, with kind (an element) or slot and text length (a slot)
static int hud_sent (int i, uint32_t cls, uint32_t id, uint32_t kind, uint32_t slot, uint32_t len)
{
	const fake_event_t	*e = &fake_sent_events[i];

	return i < fake_sent_event_count && e->cls == cls && e->id == id && e->kind == kind && e->slot == slot
		&& e->len == len && e->reliable && e->tick == (uint64_t)sv.framenum;
}

// a client's HELLO: the room its offer reads as is kept; an offer that does not read whole leaves a zero room, a
// developer line, and a client that draws no elements. A HELLO on a level that did not declare the HUD classes draws
// nothing either
static void test_hud_hello (void)
{
	static kpnp_limits	limits;
	kpnp_server_event	*ev = &fake_events[0];
	int					status;

	hud_setup ();
	memset (&cl->kpnp.hudroom, 0, sizeof(cl->kpnp.hudroom));
	cl->kpnp.hello = false;
	hud_level (true);
	cl->state = cs_connected;
	cl->netchan.remote_address.type = NA_LOOPBACK;
	memset (&limits, 0, sizeof(limits));
	limits.rate = kpnp_rate_of (25000);
	memset (ev, 0, sizeof(*ev));
	ev->kind = KPNP_SEV_CONNECTED;
	ev->conn = kpnp_conn_id_of (cl->kpnp.id);
	ev->u.connected.limits = &limits;

	fake_hello_room.kinds = 1u << KP_HUD_KIND_TEXT;
	fake_hello_room.sources = 1u << KP_HUD_SOURCE_NUMBER;
	fake_hello_room.elements = 3;
	fake_hello_room_read = true;
	fake_event_count = 1;
	SV_KpnpDatagram ();
	TEST_CHECK (cl->kpnp.hello && !memcmp (&cl->kpnp.hudroom, &fake_hello_room, sizeof(fake_hello_room)));
	TEST_CHECK (SV_ClientHudSet (0, &status) && status == KP_HUD_OK);

	fake_hello_room_read = false;
	fake_hello_hud = true;
	fake_event_count = 1;
	fake_log[0] = 0;
	SV_KpnpDatagram ();
	TEST_CHECK (cl->kpnp.hudroom.kinds == 0 && cl->kpnp.hudroom.elements == 0);
	TEST_CHECK (strstr (fake_log, "hudplayer's KP_DRAFT_HUD_1 offer is malformed; it draws no elements") != NULL);
	TEST_CHECK (!SV_ClientHudSet (0, &status) && status == KP_HUD_NOT_SHOWN);

	cl->kpnp.hello = false;
	hud_level (false);
	fake_hello_room_read = true;
	fake_event_count = 1;
	SV_KpnpDatagram ();
	TEST_CHECK (cl->kpnp.hello && cl->kpnp.hudroom.kinds == fake_hello_room.kinds && !cl->kpnp.level.hud);
	TEST_CHECK (!SV_ClientHudSet (0, &status) && status == KP_HUD_NOT_SHOWN);
	ge = NULL;
}

// a client takes what its level declared when the level is sent to it: at a level change, or once a level that waited
// for room goes out. While its level has no HUD classes, or none is sent yet, it draws nothing
static void test_hud_level_declared (void)
{
	int		status;

	hud_setup ();
	hud_level (false);
	TEST_CHECK (!cl->kpnp.level_due && !cl->kpnp.level.hud);
	TEST_CHECK (!SV_ClientHudSet (0, &status) && status == KP_HUD_NOT_SHOWN);
	hud_level (true);
	TEST_CHECK (!cl->kpnp.level_due && cl->kpnp.level.hud);
	TEST_CHECK (SV_ClientHudSet (0, &status) && status == KP_HUD_OK);

	fake_level_result = KPNP_E_BUFFER;
	hud_level (true);
	TEST_CHECK (cl->kpnp.level_due && !SV_ClientHudSet (0, &status) && status == KP_HUD_NOT_SHOWN);
	fake_level_result = KPNP_OK;
	SV_KpnpFrame ();
	TEST_CHECK (!cl->kpnp.level_due && SV_ClientHudSet (0, &status) && status == KP_HUD_OK);
	ge = NULL;
}

// BAD_CLIENT for a client number outside 0 to maxclients - 1 or with no accepted connection; NOT_SHOWN for a
// protocol 32 client, a KPNP client whose offer draws nothing, and one whose level has no HUD classes; else the set,
// with the client's room
static void test_hud_clients (void)
{
	static const hudroom_t	draw_nothing[] =
	{
		{0, 1, 10, 10, 10},				// no room offered
		{0x01, 1, 10, 10, 10},			// a kind bit of no kind
		{0x80, 1, 10, 10, 10},			// a kind past the header's
		{0x7e, 0x6, 10, 10, 10}			// every kind, but not source NUMBER
	};
	client_t	*other = &test_clients[1];
	hudset_t	*set;
	size_t		i;
	int			status;

	hud_setup ();
	TEST_CHECK (!SV_ClientHudSet (-1, &status) && status == KP_HUD_BAD_CLIENT);
	TEST_CHECK (!SV_ClientHudSet (TEST_SLOTS, &status) && status == KP_HUD_BAD_CLIENT);
	TEST_CHECK (!SV_ClientHudSet (1, &status) && status == KP_HUD_BAD_CLIENT);		// a free slot
	other->state = cs_zombie;
	TEST_CHECK (!SV_ClientHudSet (1, &status) && status == KP_HUD_BAD_CLIENT);
	other->state = cs_connected;
	TEST_CHECK (!SV_ClientHudSet (1, &status) && status == KP_HUD_NOT_SHOWN);		// protocol 32
	other->kpnp.id = 2;
	for (i = 0; i < sizeof(draw_nothing) / sizeof(draw_nothing[0]); i++)
	{
		TEST_CASE_ ("offer %d", (int)i);
		other->kpnp.hudroom = draw_nothing[i];
		TEST_CHECK (!SV_ClientHudSet (1, &status) && status == KP_HUD_NOT_SHOWN);
		SV_KpnpHudFlush (NULL, other);
		TEST_CHECK (fake_sent_event_count == 0);
	}
	TEST_CASE_ (NULL);
	other->kpnp.hudroom.kinds = 1u << KP_HUD_KIND_TEXT;
	other->kpnp.hudroom.sources = 1u << KP_HUD_SOURCE_NUMBER;
	other->kpnp.hudroom.text = 99;
	TEST_CHECK (!SV_ClientHudSet (1, &status) && status == KP_HUD_NOT_SHOWN);		// its level has no HUD classes
	other->kpnp.level.hud = true;
	set = SV_ClientHudSet (1, &status);
	TEST_ASSERT (set && status == KP_HUD_OK);
	TEST_CHECK (set->track && set->room.kinds == other->kpnp.hudroom.kinds && set->room.text == 99);
	hud_set (set, 5, KP_HUD_KIND_TEXT, 0);
	TEST_CHECK (SV_ClientHudSet (1, &status) == set && HUD_Find (set, 5));		// made once
}

// a set made for another connection or another level is emptied by the first call that finds it, the flush's
// included, so the new one is never sent what the old one had not sent
static void test_hud_current (void)
{
	hudset_t	*set;
	int			status;

	hud_setup ();
	set = hud_filled ();
	cl->kpnp.id = 9;		// a new connection in the slot
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK (fake_sent_event_count == 0 && set->numelems == 0 && !hud_pending (set));

	hud_filled ();
	cl->kpnp.level.serial = 2;		// a new level
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK (fake_sent_event_count == 0 && set->numelems == 0 && !hud_pending (set));

	hud_filled ();
	cl->kpnp.level.serial = 3;
	TEST_CHECK (SV_ClientHudSet (0, &status) == set && set->numelems == 0 && !hud_pending (set));
}

// the changes go in the set's order, each a reliable event of this frame: a removal as an element of kind 0, an
// element, its slots; each one the library took is counted, and none marks the client overflowed or drops it
static void test_hud_flush (void)
{
	hudset_t	*set;

	hud_setup ();
	set = hud_filled ();
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK (fake_sent_event_count == 4 && cl->kpnp.counts.hud_records == 4 && !hud_pending (set));
	TEST_CHECK (hud_sent (0, MSGK_HUD_ELEMENT, 3, 0, 0, 0));
	TEST_CHECK (hud_sent (1, MSGK_HUD_ELEMENT, 1, KP_HUD_KIND_TEXT, 0, 0));
	TEST_CHECK (hud_sent (2, MSGK_HUD_CONTENT, 1, 0, 0, 3));
	TEST_CHECK (hud_sent (3, MSGK_HUD_CONTENT, 1, 0, 1, 0));
	TEST_CHECK (!cl->kpnp.overflowed && fake_drops == 0 && cl->kpnp.counts.hud_unsent == 0);
}

// a sent element set to another kind: its removal (kind 0) goes first, then the new element
static void test_hud_flush_kind (void)
{
	hudset_t	*set;
	int			status;

	hud_setup ();
	set = SV_ClientHudSet (0, &status);
	TEST_ASSERT (set != NULL);
	hud_set (set, 1, KP_HUD_KIND_TEXT, 0);
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK (fake_sent_event_count == 1 && hud_sent (0, MSGK_HUD_ELEMENT, 1, KP_HUD_KIND_TEXT, 0, 0));
	fake_sent_event_count = 0;
	hud_set (set, 1, KP_HUD_KIND_TABLE, 0);
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK (fake_sent_event_count == 2 && hud_sent (0, MSGK_HUD_ELEMENT, 1, 0, 0, 0)
		&& hud_sent (1, MSGK_HUD_ELEMENT, 1, KP_HUD_KIND_TABLE, 0, 0));
	TEST_CHECK (!hud_pending (set) && cl->kpnp.counts.hud_records == 3);
}

// a change the library cannot take now (a full stream) waits: the next frame goes on from it
static void test_hud_flush_waits (void)
{
	static const kpnp_result	now[] = {KPNP_E_BUFFER, KPNP_E_NOMEM, KPNP_E_STATE};
	hudset_t					*set;
	hudchange_t					c;
	size_t						i;

	for (i = 0; i < sizeof(now) / sizeof(now[0]); i++)
	{
		TEST_CASE (kpnp_result_name (now[i]));
		hud_setup ();
		set = hud_filled ();
		fake_event_result = now[i];
		SV_KpnpHudFlush (NULL, cl);
		TEST_CHECK (fake_sent_event_count == 1 && HUD_NextChange (set, &c) && c.what == HUD_SEND_REMOVE && c.id == 3);
		fake_sent_event_count = 0;		// (the refused record)
		fake_event_result = KPNP_OK;
		SV_KpnpHudFlush (NULL, cl);
		TEST_CHECK (fake_sent_event_count == 4 && hud_sent (0, MSGK_HUD_ELEMENT, 3, 0, 0, 0));
		TEST_CHECK (!cl->kpnp.overflowed && cl->kpnp.counts.hud_unsent == 0);
	}
}

// any other result stops the client's elements for the level with one line: what is left, and what the game sets
// after, counts as unsent; the next level sends again
static void test_hud_flush_stops (void)
{
	hudset_t	*set;

	hud_setup ();
	set = hud_filled ();
	fake_event_result = KPNP_E_INVALID;
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK (strstr (fake_log, "KPNP: hudplayer's HUD elements stop for this level (KPNP_E_INVALID)") != NULL);
	TEST_CHECK (cl->kpnp.counts.hud_unsent == 4 && cl->kpnp.counts.hud_records == 0 && !hud_pending (set));

	fake_log[0] = 0;
	fake_sent_event_count = 0;		// (the refused record)
	fake_event_result = KPNP_OK;
	hud_set (set, 1, KP_HUD_KIND_TEXT, 5);
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK (fake_sent_event_count == 0 && cl->kpnp.counts.hud_unsent == 5 && !fake_log[0] && !hud_pending (set));

	cl->kpnp.level.serial = 7;
	hud_filled ();
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK (fake_sent_event_count == 4 && cl->kpnp.counts.hud_records == 4);
	TEST_CHECK (!cl->kpnp.overflowed && fake_drops == 0);
}

// sets count elements with ids from first up; each is one change with no text, 64 bytes of the budget
static void hud_elements (hudset_t *set, int32_t first, int count)
{
	int		i;

	for (i = 0; i < count; i++)
		hud_set (set, first + i, KP_HUD_KIND_TEXT, 0);
}

// within half the stated rate. At 2500 bytes a second and 25 ms a frame the budget gains 31 bytes a frame and a record
// with no text costs 64, so one goes every other frame. An idle client's budget stops at 1250, enough for 20 records
static void test_hud_flush_rate (void)
{
	hudset_t	*set;
	int			i;

	hud_setup ();
	cl->kpnp.rate_stated = 2500;
	set = SV_ClientHudSet (0, &i);
	TEST_ASSERT (set != NULL);
	hud_elements (set, 0, 4);
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK (fake_sent_event_count == 1);
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK (fake_sent_event_count == 1);
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK (fake_sent_event_count == 2);

	for (i = 0; i < 200; i++)
		SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK (fake_sent_event_count == 4 && !hud_pending (set));
	fake_sent_event_count = 0;
	hud_elements (set, 10, 40);
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK_ (fake_sent_event_count == 20, "%d sent", fake_sent_event_count);
	TEST_CHECK (!cl->kpnp.overflowed && fake_drops == 0);
}

// sv_maxrate caps a remote client's budget as it caps its snapshots: a client stating 25000 bytes a second under a cap
// of 2500 is sent at the capped rate's pace, one record every other frame
static void test_hud_flush_maxrate (void)
{
	hudset_t	*set;
	int			i;

	hud_setup ();
	cl->netchan.remote_address.type = NA_IP;
	SV_KpnpMaxRate (2500);
	set = SV_ClientHudSet (0, &i);
	TEST_ASSERT (set != NULL);
	hud_elements (set, 0, 4);
	SV_KpnpHudFlush (NULL, cl);
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK_ (fake_sent_event_count == 1, "%d sent", fake_sent_event_count);
	SV_KpnpMaxRate (0);
	cl->netchan.remote_address.type = NA_LOOPBACK;
}

// a high rate carries no more than 2048 bytes into a frame: at 1,000,000 bytes a second the budget would gain 12,500 a
// frame, but stops at 2048, so 100 records of 64 bytes go 32 a frame
static void test_hud_flush_burst (void)
{
	hudset_t	*set;
	int			i;

	hud_setup ();
	cl->kpnp.rate_stated = 1000000;
	set = SV_ClientHudSet (0, &i);
	TEST_ASSERT (set != NULL);
	for (i = 0; i < 4; i++)
		SV_KpnpHudFlush (NULL, cl);		// idle frames
	hud_elements (set, 0, 100);
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK_ (fake_sent_event_count == 32, "%d sent", fake_sent_event_count);
	SV_KpnpHudFlush (NULL, cl);
	TEST_CHECK_ (fake_sent_event_count == 64, "%d sent", fake_sent_event_count);
	TEST_CHECK (!cl->kpnp.overflowed && fake_drops == 0);
}

// whether the running level was declared with KP_hud_binding: 0 with no server object, -1 until the level is declared
// (a new sv.lev too), then 1 or 0 as the level declared it
static void test_hud_table_declared (void)
{
	hud_setup ();
	sv.lev = 4;
	TEST_CHECK (SV_KpnpHudTableDeclared () == -1);
	fake_declare_bindings = true;
	hud_level (true);
	TEST_CHECK (SV_KpnpHudTableDeclared () == 1);
	sv.lev = 5;
	TEST_CHECK (SV_KpnpHudTableDeclared () == -1);
	fake_declare_bindings = false;
	hud_level (true);
	TEST_CHECK (SV_KpnpHudTableDeclared () == 0);
	sv.lev = 6;
	TEST_CHECK (SV_KpnpHudTableDeclared () == -1);
	SV_KpnpShutdown (false);
	TEST_CHECK (SV_KpnpHudTableDeclared () == 0);
	ge = NULL;
}

// a changed binding is sent only once the running level is declared with the table: not before, not in a level declared
// without it, not after the next level began
static void test_hud_binding_sent (void)
{
	hud_setup ();
	sv.lev = 4;
	SV_KpnpHudBinding (3);
	TEST_CHECK (fake_binding_calls == 0);
	fake_declare_bindings = true;
	hud_level (true);
	SV_KpnpHudBinding (3);
	TEST_CHECK (fake_binding_calls == 1 && fake_binding_last == 3);
	SV_KpnpHudBinding (1023);
	TEST_CHECK (fake_binding_calls == 2 && fake_binding_last == 1023);
	fake_binding_result = KPNP_E_STATE;		// (a refused entry: the call is made, and nothing else happens)
	SV_KpnpHudBinding (4);
	TEST_CHECK (fake_binding_calls == 3);
	fake_binding_result = KPNP_OK;
	sv.lev = 5;
	SV_KpnpHudBinding (5);
	TEST_CHECK (fake_binding_calls == 3);
	fake_declare_bindings = false;
	hud_level (true);
	SV_KpnpHudBinding (5);
	TEST_CHECK (fake_binding_calls == 3);
	ge = NULL;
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
	{ "hud_hello", test_hud_hello },
	{ "hud_table_declared", test_hud_table_declared },
	{ "hud_binding_sent", test_hud_binding_sent },
	{ "hud_level_declared", test_hud_level_declared },
	{ "hud_clients", test_hud_clients },
	{ "hud_current", test_hud_current },
	{ "hud_flush", test_hud_flush },
	{ "hud_flush_kind", test_hud_flush_kind },
	{ "hud_flush_waits", test_hud_flush_waits },
	{ "hud_flush_stops", test_hud_flush_stops },
	{ "hud_flush_rate", test_hud_flush_rate },
	{ "hud_flush_burst", test_hud_flush_burst },
	{ "hud_flush_maxrate", test_hud_flush_maxrate },
	{ NULL, NULL }
};
