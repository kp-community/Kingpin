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
// unit tests of a game library's sounds (server/sv_sound.c, game/kp_sound.h) with the server's own sending
// (server/sv_send.c): the table offered under its name, Start's statuses in the header's order, the sound it hands a
// KPNP client and the bytes a protocol 32 client is sent, which must be gi.sound's. The extension registry, the level's
// sound table, the entities and the KPNP send are fakes; slot 0 is a protocol 32 client, slot 1 a KPNP client.
//
// Partitions (function, partition, representative input, case):
//
//   SV_SoundRegister   one registration                the name, the table                     table
//   the table          its size and its calls          size covers Start; KP_SOUND_HAS true    table
//   SV_SoundUsed       the name looked up or not       true, false                             sound_used
//   Start: size        NULL, below the first size      NULL, 56, 59                            size
//                      the server's size, longer       60, 64 with a tail of ones              size
//                      ending inside a later member    61, 62, 63: read as 60                  size
//   Start: order       size before entity              56 and entity 1000                      order
//                      entity before value             entity 1000 and volume 2                order
//                      value before room               volume 2 with no room                   order
//   Start: entity      outside, not in use, no game    -1, num_edicts, MAX_EDICTS, free        entity
//                      the world, in use               0 (even marked free), 1                 entity
//   Start: values      each member past each end       sound 0, channel 32, volume NaN, ...    values
//                      each member at each end         channel 31, timeofs -3.5, dry 255, ...  values_edges
//   Start: sent        the record a KPNP client gets   every addition, positioned or not       sent
//                      the voice pitch rule            channel 2 of an entity with a pitch     voice_pitch
//                      the flags                       each defined bit                        flags
//                      a bit not defined               8, the top bit: ignored                 flags_unknown
//   Start: room        the frame's multicast           1 byte short, exactly enough            no_room
//                      a recording demo's copy         1 byte short, exactly enough; no demo   no_room_demo
//   Start vs gi.sound  protocol 32 bytes, KPNP record  at the entity, positioned, reliable,      same_as_gi
//                                                      a brush model, the world, a voice pitch
#include <math.h>

#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../game/kp_sound.h"

#define TEST_EDICTS		4		// the world, the entity that makes the sounds, a free one, a brush model
#define TEST_SOUNDS		8		// the level's sound table: index 1 named, index 2 empty, the rest named
#define TEST_ENT		1
#define TEST_FREE		2
#define TEST_BMODEL		3
#define TEST_SOUND		1
#define TEST_NO_NAME	2
#define TEST_MESSAGE_MAX	14		// the longest svc_sound message: 6 bytes, a short and a position of three shorts
#define TEST_PENDING		100		// the bytes of a message the game has written to sv.multicast and not sent yet

// ---- the server the units run in ----

server_static_t	svs;
server_t		sv;
game_export_t	*ge;
cvar_t			*maxclients;
cvar_t			*dedicated;
netadr_t		net_from;
client_t		*sv_client;
int				perf_on, perf_p32_clients, perf_kpnp_clients;
double			perf_send_p32_s, perf_send_kpnp_s, perf_kpnp_tick_s;

static game_export_t	test_ge;
static edict_t			test_edicts[TEST_EDICTS];
static client_t			test_clients[2];		// 0: protocol 32, 1: KPNP

static const char				*registered;	// what SV_RegisterExtension was given last
static const kp_sound_draft1_t	*table;
static qboolean					requested;		// SV_ExtensionRequested's answer for the sound extension
static qboolean					game_loaded;

static msgk_sound_t		kpnp_sound;				// the last sound SV_KpnpUnit was given, and how many
static int				kpnp_sounds;

void SV_RegisterExtension (const char *name, const void *t)
{
	registered = name;
	table = t;
}

qboolean SV_ExtensionRequested (const char *name)
{
	return !strcmp (name, KP_SOUND_DRAFT1) && requested;
}

qboolean SV_GameLoaded (void)
{
	return game_loaded;
}

int SV_TableSize (restable_t t)
{
	return t == RT_SOUNDS ? TEST_SOUNDS : 0;
}

const char *SV_TableName (restable_t t, int index)
{
	if (t != RT_SOUNDS || index < 0 || index >= TEST_SOUNDS || index == 0 || index == TEST_NO_NAME)
		return "";
	return "test/sound.wav";
}

void SV_KpnpUnit (client_t *cl, const sizebuf_t *unit, qboolean reliable, const msgk_sound_t *sound)
{
	if (!sound)
		return;
	kpnp_sound = *sound;
	kpnp_sounds++;
}

// what the rest of sv_send.c calls, which these tests never reach: each does nothing
void Com_DPrintfArea (int area, char *fmt, ...) {}
qboolean CM_AreasConnected (int area1, int area2) { return true; }
byte *CM_ClusterPHS (int cluster) { return NULL; }
byte *CM_ClusterPVS (int cluster) { return NULL; }
int CM_LeafArea (int leafnum) { return 0; }
int CM_LeafCluster (int leafnum) { return 0; }
int CM_PointLeafnum (vec3_t p) { return 0; }
void Movelevel_ServerLocalRecords (const int *values, const int *state) {}
void Movelevel_StateWords (const pmstate_t *state, int pm_type, int *words) {}
qboolean NET_IsLocalAddress (netadr_t adr) { return false; }
qboolean Netchan_CanReliable (netchan_t *chan) { return false; }
void Netchan_OutOfBandPrint (int net_socket, netadr_t adr, char *format, ...) {}
void Netchan_Transmit (netchan_t *chan, int length, byte *data) {}
int Netchan_UnreliableRoom (const netchan_t *chan) { return 0; }
void SV_BuildClientFrame (client_t *client) {}
void SV_DemoCount (void) {}
void SV_DemoEnd (void) {}
qboolean SV_DemoHold (void) { return false; }
qboolean SV_DemoWait (void) { return false; }
void SV_DropClient (client_t *drop) {}
void SV_KpnpConfigstring (int index) {}
void SV_KpnpSend (client_t *cl) {}
void SV_KpnpTick (void) {}
void SV_Nextserver (void) {}
int SV_ResendWait (const client_t *cl) { return 0; }
void SV_WriteFrameToClient (client_t *client, sizebuf_t *msg) {}

// a level with its game loaded, two clients in it, nothing sent yet, and the sound table registered
static void Test_Reset (void)
{
	int		i;

	Fake_Reset ();
	memset (&sv, 0, sizeof(sv));
	memset (&svs, 0, sizeof(svs));
	memset (test_edicts, 0, sizeof(test_edicts));
	memset (test_clients, 0, sizeof(test_clients));
	SZ_Init (&sv.multicast, sv.multicast_buf, sizeof(sv.multicast_buf));
	maxclients = Cvar_Get ("maxclients", "2", 0);
	voice_test = Cvar_Get ("voice_test", "1.0", 0);

	memset (&test_ge, 0, sizeof(test_ge));
	test_ge.edicts = test_edicts;
	test_ge.edict_size = sizeof(edict_t);
	test_ge.num_edicts = test_ge.max_edicts = TEST_EDICTS;
	ge = &test_ge;
	game_loaded = true;
	for (i = 0; i < TEST_EDICTS; i++)
		test_edicts[i].inuse = i != TEST_FREE;
	VectorSet (test_edicts[TEST_ENT].s.origin, 100, 200, 30);
	test_edicts[TEST_BMODEL].solid = SOLID_BSP;
	VectorSet (test_edicts[TEST_BMODEL].mins, -16, -16, 0);
	VectorSet (test_edicts[TEST_BMODEL].maxs, 16, 16, 64);

	svs.clients = test_clients;
	for (i = 0; i < 2; i++)
	{
		test_clients[i].state = cs_spawned;
		test_clients[i].edict = &test_edicts[TEST_ENT];
		SZ_Init (&test_clients[i].datagram, test_clients[i].datagram_buf, sizeof(test_clients[i].datagram_buf));
		SZ_Init (&test_clients[i].netchan.message, test_clients[i].netchan.message_buf,
			sizeof(test_clients[i].netchan.message_buf));
	}
	test_clients[1].kpnp.id = 1;
	memset (&kpnp_sound, 0, sizeof(kpnp_sound));
	kpnp_sounds = 0;

	SV_SoundRegister ();
}

// a record of the library's size that Start accepts: the test entity's sound, heard everywhere
static kp_sound_t Test_Record (void)
{
	kp_sound_t	s;

	memset (&s, 0, sizeof(s));
	s.size = (int32_t)sizeof(s);
	s.entity = TEST_ENT;
	s.channel = 3;
	s.sound = TEST_SOUND;
	s.volume = 1;
	return s;
}

// the bytes the protocol 32 client has been sent: its datagram, then its reliable message
static int Test_P32Bytes (byte *out)
{
	const client_t	*cl = &test_clients[0];

	memcpy (out, cl->datagram.data, cl->datagram.cursize);
	memcpy (out + cl->datagram.cursize, cl->netchan.message.data, cl->netchan.message.cursize);
	return cl->datagram.cursize + cl->netchan.message.cursize;
}

// whether two sounds handed to the KPNP send are the same, member by member
static qboolean Test_SameSound (const msgk_sound_t *a, const msgk_sound_t *b)
{
	return a->index == b->index && a->entity == b->entity && a->channel == b->channel && a->flags == b->flags
		&& a->origin[0] == b->origin[0] && a->origin[1] == b->origin[1] && a->origin[2] == b->origin[2]
		&& a->volume == b->volume && a->attenuation == b->attenuation
		&& a->offset == b->offset && a->start_ms == b->start_ms && a->lowpass_hz == b->lowpass_hz && a->dry == b->dry
		&& a->play_flags == b->play_flags;
}

// Start's answer for a record, and whether it sent nothing when it refused
static int32_t Test_Start (const kp_sound_t *s)
{
	byte	p32[MAX_MSGLEN * 2];
	int		before = kpnp_sounds, bytes = Test_P32Bytes (p32);
	int32_t	status = table->Start (s);

	if (status != KP_SOUND_OK)
		TEST_CHECK_ (kpnp_sounds == before && Test_P32Bytes (p32) == bytes, "a refusal sends nothing");
	return status;
}

// the table is registered under KP_DRAFT_SOUND_1, its size is its own and Start is in it
static void test_table (void)
{
	Test_Reset ();
	TEST_ASSERT (registered && table);
	TEST_CHECK (!strcmp (registered, "KP_DRAFT_SOUND_1"));
	TEST_CHECK (table->size == (int32_t)sizeof(kp_sound_draft1_t));
	TEST_CHECK (KP_SOUND_HAS (table, Start) && table->Start != NULL);
	TEST_CHECK (!KP_SOUND_HAS ((const kp_sound_draft1_t *)NULL, Start));
}

// SV_SoundUsed is whether the loaded library has looked the name up
static void test_sound_used (void)
{
	Fake_Reset ();
	requested = false;
	TEST_CHECK (!SV_SoundUsed ());
	requested = true;
	TEST_CHECK (SV_SoundUsed ());
}

// a record below the first size is refused, a negative size too; the server's size plays; a longer record's tail is not read, nor a part
// of a member past the server's record
static void test_size (void)
{
	struct { kp_sound_t s; uint32_t tail[4]; }	longer;
	kp_sound_t	s;
	msgk_sound_t	plain;
	int32_t		size;

	Test_Reset ();
	TEST_CHECK (Test_Start (NULL) == KP_SOUND_BAD_VALUE);
	s = Test_Record ();
	s.size = KP_SOUND_SIZE_MIN - 4;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_BAD_VALUE);
	s.size = KP_SOUND_SIZE_MIN - 1;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_BAD_VALUE);
	s.size = 0;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_BAD_VALUE);
	s.size = -1;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_BAD_VALUE);
	s.size = INT32_MIN;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_BAD_VALUE);
	TEST_CHECK (kpnp_sounds == 0);

	s = Test_Record ();
	TEST_CHECK (Test_Start (&s) == KP_SOUND_OK);
	TEST_CHECK (kpnp_sounds == 1);
	plain = kpnp_sound;

	memset (&longer, 0xFF, sizeof(longer));
	longer.s = Test_Record ();
	longer.s.size = (int32_t)sizeof(longer);
	TEST_CHECK (Test_Start (&longer.s) == KP_SOUND_OK);
	TEST_CHECK (kpnp_sounds == 2);
	TEST_CHECK (Test_SameSound (&plain, &kpnp_sound));

	for (size = (int32_t)sizeof(kp_sound_t) + 1; size < (int32_t)(sizeof(kp_sound_t) + sizeof(int32_t)); size++)
	{
		longer.s.size = size;
		TEST_CHECK_ (Test_Start (&longer.s) == KP_SOUND_OK, "size %d", (int)size);
		TEST_CHECK_ (Test_SameSound (&plain, &kpnp_sound), "size %d", (int)size);
	}
}

// the statuses come in the header's order: the size before the entity, the entity before any value, a value before
// the room for the sound
static void test_order (void)
{
	kp_sound_t	s;

	Test_Reset ();
	s = Test_Record ();
	s.size = KP_SOUND_SIZE_MIN - 4;
	s.entity = 1000;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_BAD_VALUE);
	s = Test_Record ();
	s.entity = 1000;
	s.volume = 2;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_BAD_ENTITY);
	s = Test_Record ();
	s.entity = TEST_FREE;
	s.sound = 0;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_BAD_ENTITY);
	s = Test_Record ();
	s.volume = 2;
	sv.multicast.cursize = sv.multicast.maxsize;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_BAD_VALUE);
}

// a good entity: from 0 to below num_edicts and MAX_EDICTS, in use (the world always is), while the game is loaded
static void test_entity (void)
{
	static const int32_t	bad[] = {-1, TEST_EDICTS, MAX_EDICTS, TEST_FREE, INT32_MIN, INT32_MAX};
	kp_sound_t	s;
	size_t		i;

	Test_Reset ();
	s = Test_Record ();
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		s.entity = bad[i];
		TEST_CHECK_ (Test_Start (&s) == KP_SOUND_BAD_ENTITY, "entity %d", (int)bad[i]);
	}
	test_edicts[0].inuse = false;
	s.entity = 0;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_OK);
	s.entity = TEST_ENT;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_OK);
	game_loaded = false;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_BAD_ENTITY);
}

// a change to the test record
typedef struct
{
	const char	*what;
	int			member;		// TEST_M_*
	double		value;
} test_change_t;

enum { TEST_M_SOUND, TEST_M_CHANNEL, TEST_M_VOLUME, TEST_M_ATTENUATION, TEST_M_TIMEOFS, TEST_M_POSITIONED,
	TEST_M_ORIGIN_X, TEST_M_ORIGIN_Y, TEST_M_ORIGIN_Z, TEST_M_FLAGS, TEST_M_START, TEST_M_LOWPASS, TEST_M_DRY };

// the test record with one member changed (an origin change sets that coordinate, keeps the others good and positions
// the sound)
static kp_sound_t Test_Changed (const test_change_t *c)
{
	kp_sound_t	s = Test_Record ();

	switch (c->member)
	{
	case TEST_M_SOUND:			s.sound = (int32_t)c->value; break;
	case TEST_M_CHANNEL:		s.channel = (int32_t)c->value; break;
	case TEST_M_VOLUME:			s.volume = (float)c->value; break;
	case TEST_M_ATTENUATION:	s.attenuation = (float)c->value; break;
	case TEST_M_TIMEOFS:		s.timeofs = (float)c->value; break;
	case TEST_M_POSITIONED:		s.positioned = (int32_t)c->value; break;
	case TEST_M_ORIGIN_X:		s.positioned = 1; VectorSet (s.origin, (float)c->value, 1, 2); break;
	case TEST_M_ORIGIN_Y:		s.positioned = 1; VectorSet (s.origin, 1, (float)c->value, 2); break;
	case TEST_M_ORIGIN_Z:		s.positioned = 1; VectorSet (s.origin, 1, 2, (float)c->value); break;
	case TEST_M_FLAGS:			s.flags = (uint32_t)c->value; break;
	case TEST_M_START:			s.start_ms = (int32_t)c->value; break;
	case TEST_M_LOWPASS:		s.lowpass_hz = (int32_t)c->value; break;
	default:					s.dry = (int32_t)c->value; break;
	}
	return s;
}

// every member outside its range, NaN and the infinities among them, is BAD_VALUE, and nothing is sent
static void test_values (void)
{
	const test_change_t	bad[] = {
		{"sound 0", TEST_M_SOUND, 0}, {"sound past the table", TEST_M_SOUND, TEST_SOUNDS},
		{"sound with no name", TEST_M_SOUND, TEST_NO_NAME}, {"sound -1", TEST_M_SOUND, -1},
		{"channel -1", TEST_M_CHANNEL, -1}, {"channel 32", TEST_M_CHANNEL, KP_SOUND_CHANNEL_MAX + 1},
		{"volume -0.01", TEST_M_VOLUME, -0.01}, {"volume 1.01", TEST_M_VOLUME, 1.01}, {"volume NaN", TEST_M_VOLUME, NAN},
		{"attenuation -1", TEST_M_ATTENUATION, -1}, {"attenuation 4.5", TEST_M_ATTENUATION, 4.5},
		{"attenuation NaN", TEST_M_ATTENUATION, NAN},
		{"timeofs 0.3", TEST_M_TIMEOFS, 0.3}, {"timeofs -3.6", TEST_M_TIMEOFS, -3.6},
		{"timeofs NaN", TEST_M_TIMEOFS, NAN}, {"timeofs infinite", TEST_M_TIMEOFS, INFINITY},
		{"positioned 2", TEST_M_POSITIONED, 2}, {"positioned -1", TEST_M_POSITIONED, -1},
		{"origin x NaN", TEST_M_ORIGIN_X, NAN}, {"origin y NaN", TEST_M_ORIGIN_Y, NAN},
		{"origin z NaN", TEST_M_ORIGIN_Z, NAN}, {"origin infinite", TEST_M_ORIGIN_Y, -INFINITY},
		{"origin just past the largest", TEST_M_ORIGIN_Y, nextafterf (KP_SOUND_ORIGIN_MAX, INFINITY)},
		{"origin just past the smallest", TEST_M_ORIGIN_Z, -nextafterf (KP_SOUND_ORIGIN_MAX, INFINITY)},
		{"start -1", TEST_M_START, -1}, {"start past ten minutes", TEST_M_START, KP_SOUND_START_MAX_MS + 1},
		{"lowpass 49", TEST_M_LOWPASS, KP_SOUND_LOWPASS_MIN - 1},
		{"lowpass 20001", TEST_M_LOWPASS, KP_SOUND_LOWPASS_MAX + 1}, {"lowpass -1", TEST_M_LOWPASS, -1},
		{"dry -1", TEST_M_DRY, -1}, {"dry 256", TEST_M_DRY, KP_SOUND_DRY_MAX + 1},
	};
	kp_sound_t	s;
	size_t		i;

	Test_Reset ();
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		s = Test_Changed (&bad[i]);
		TEST_CHECK_ (Test_Start (&s) == KP_SOUND_BAD_VALUE, "%s", bad[i].what);
	}
	TEST_CHECK (kpnp_sounds == 0);
}

// every member at each end of its range plays
static void test_values_edges (void)
{
	const test_change_t	good[] = {
		{"the table's last sound", TEST_M_SOUND, TEST_SOUNDS - 1},
		{"channel 0", TEST_M_CHANNEL, 0}, {"channel 31", TEST_M_CHANNEL, KP_SOUND_CHANNEL_MAX},
		{"volume 0", TEST_M_VOLUME, 0}, {"attenuation 4", TEST_M_ATTENUATION, 4},
		{"timeofs -3.5", TEST_M_TIMEOFS, -3.5}, {"timeofs 0.255", TEST_M_TIMEOFS, 0.255f},
		{"origin at the largest", TEST_M_ORIGIN_X, KP_SOUND_ORIGIN_MAX},
		{"origin at the smallest", TEST_M_ORIGIN_Z, -KP_SOUND_ORIGIN_MAX},
		{"every flag", TEST_M_FLAGS, KP_SOUND_FLAGS_ALL}, {"start ten minutes", TEST_M_START, KP_SOUND_START_MAX_MS},
		{"lowpass 50", TEST_M_LOWPASS, KP_SOUND_LOWPASS_MIN}, {"lowpass 20000", TEST_M_LOWPASS, KP_SOUND_LOWPASS_MAX},
		{"dry 255", TEST_M_DRY, KP_SOUND_DRY_MAX},
	};
	kp_sound_t	s;
	size_t		i;

	Test_Reset ();
	for (i = 0; i < sizeof(good) / sizeof(good[0]); i++)
	{
		s = Test_Changed (&good[i]);
		TEST_CHECK_ (Test_Start (&s) == KP_SOUND_OK, "%s", good[i].what);
	}
	TEST_CHECK (kpnp_sounds == (int)(sizeof(good) / sizeof(good[0])));
}

// the record a KPNP client is sent: gi.sound's members as the server sends them, and the four additions
static void test_sent (void)
{
	kp_sound_t	s;

	Test_Reset ();
	s = Test_Record ();
	s.channel = 4 | CHAN_NO_PHS_ADD;
	s.volume = 0.5f;
	s.attenuation = 2;
	s.timeofs = 0.1f;
	s.flags = KP_SOUND_UNOCCLUDED;
	s.start_ms = 300;
	s.lowpass_hz = 2000;
	s.dry = 128;
	TEST_ASSERT (Test_Start (&s) == KP_SOUND_OK);
	TEST_ASSERT (kpnp_sounds == 1);
	TEST_CHECK (kpnp_sound.entity == TEST_ENT && kpnp_sound.index == TEST_SOUND && kpnp_sound.channel == 4);
	TEST_CHECK (kpnp_sound.volume == 0.5f && kpnp_sound.attenuation == 2 && kpnp_sound.offset == 0.1f);
	TEST_CHECK (kpnp_sound.flags == 0);
	TEST_CHECK (kpnp_sound.origin[0] == 100 && kpnp_sound.origin[1] == 200 && kpnp_sound.origin[2] == 30);
	TEST_CHECK (kpnp_sound.start_ms == 300 && kpnp_sound.lowpass_hz == 2000 && kpnp_sound.dry == 128);
	TEST_CHECK (kpnp_sound.play_flags == KP_SOUND_UNOCCLUDED);

	s.positioned = 1;
	VectorSet (s.origin, -5, 6, 7);
	TEST_ASSERT (Test_Start (&s) == KP_SOUND_OK);
	TEST_CHECK (kpnp_sound.flags == MSGK_SOUND_POSITIONED);
	TEST_CHECK (kpnp_sound.origin[0] == -5 && kpnp_sound.origin[1] == 6 && kpnp_sound.origin[2] == 7);

	VectorSet (s.origin, KP_SOUND_ORIGIN_MAX, -KP_SOUND_ORIGIN_MAX, 0.125f);
	TEST_ASSERT (Test_Start (&s) == KP_SOUND_OK);
	TEST_CHECK (kpnp_sound.origin[0] == KP_SOUND_ORIGIN_MAX && kpnp_sound.origin[1] == -KP_SOUND_ORIGIN_MAX
		&& kpnp_sound.origin[2] == 0.125f);
}

// an entity's voice pitch reaches its sounds on channel 2 through Start as through gi.sound
static void test_voice_pitch (void)
{
	kp_sound_t	s;

	Test_Reset ();
	test_edicts[TEST_ENT].voice_pitch = 1.5f;
	s = Test_Record ();
	s.channel = CHAN_VOICE;
	TEST_ASSERT (Test_Start (&s) == KP_SOUND_OK);
	TEST_CHECK_ (kpnp_sound.offset == -1.5f, "offset %g", kpnp_sound.offset);
	s.channel = 3;
	TEST_ASSERT (Test_Start (&s) == KP_SOUND_OK);
	TEST_CHECK (kpnp_sound.offset == 0);
}

// each defined flag reaches the KPNP client as it was given
static void test_flags (void)
{
	static const uint32_t	flags[] = {KP_SOUND_FIXED_PITCH, KP_SOUND_UNOCCLUDED, KP_SOUND_SKIP_SILENCE,
		KP_SOUND_FIXED_PITCH | KP_SOUND_SKIP_SILENCE};
	kp_sound_t	s;
	size_t		i;

	Test_Reset ();
	s = Test_Record ();
	for (i = 0; i < sizeof(flags) / sizeof(flags[0]); i++)
	{
		s.flags = flags[i];
		TEST_ASSERT (Test_Start (&s) == KP_SOUND_OK);
		TEST_CHECK_ (kpnp_sound.play_flags == flags[i], "flags %u", (unsigned)flags[i]);
	}
}

// a flag bit the header does not define is ignored, as the receiver ignores it: the sound plays with the defined ones
static void test_flags_unknown (void)
{
	static const uint32_t	unknown[] = {8, 0x80000000u, ~KP_SOUND_FLAGS_ALL};
	kp_sound_t	s;
	size_t		i;

	Test_Reset ();
	s = Test_Record ();
	for (i = 0; i < sizeof(unknown) / sizeof(unknown[0]); i++)
	{
		s.flags = unknown[i] | KP_SOUND_UNOCCLUDED;
		TEST_ASSERT (Test_Start (&s) == KP_SOUND_OK);
		TEST_CHECK_ (kpnp_sound.play_flags == KP_SOUND_UNOCCLUDED, "flags %u", (unsigned)s.flags);
	}
}

// a record whose svc_sound message is the longest: volume, attenuation, a delay and a position
static kp_sound_t Test_Longest (void)
{
	kp_sound_t	s = Test_Record ();

	s.volume = 0.5f;
	s.attenuation = 2;
	s.timeofs = 0.1f;
	s.positioned = 1;
	VectorSet (s.origin, 1, 2, 3);
	return s;
}

// a sound that would overflow sv.multicast (or a protocol 32 client's reliable buffer on CHAN_RELIABLE) after what the
// game has written there is NO_ROOM and sends nothing, where gi.sound would end in the server's error; one that just
// fits is sent
static void test_no_room (void)
{
	kp_sound_t	s = Test_Longest ();
	int			reliable_max = (int)sizeof(((netchan_t *)0)->message_buf);

	Test_Reset ();
	sv.multicast.cursize = sv.multicast.maxsize - TEST_MESSAGE_MAX + 1;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_NO_ROOM);
	TEST_CHECK (kpnp_sounds == 0 && sv.multicast.cursize == sv.multicast.maxsize - TEST_MESSAGE_MAX + 1);
	sv.multicast.cursize = sv.multicast.maxsize - TEST_MESSAGE_MAX;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_OK);
	TEST_CHECK (kpnp_sounds == 1 && test_clients[0].datagram.cursize == sv.multicast.maxsize);

	Test_Reset ();
	s.channel = 3 | CHAN_RELIABLE;
	sv.multicast.cursize = reliable_max - TEST_MESSAGE_MAX + 1;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_NO_ROOM);
	TEST_CHECK (kpnp_sounds == 0 && sv.multicast.cursize == reliable_max - TEST_MESSAGE_MAX + 1);
	sv.multicast.cursize = reliable_max - TEST_MESSAGE_MAX;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_OK);
	TEST_CHECK (kpnp_sounds == 1 && test_clients[0].netchan.message.cursize == reliable_max);
}

// while a demo records, the frame's multicasts are copied to the demo's buffer: a sound that would overflow it, with
// the game's message before it, is NO_ROOM; without a demo that buffer is not read
static void test_no_room_demo (void)
{
	kp_sound_t	s = Test_Longest ();
	int			full;

	Test_Reset ();
	SZ_Init (&svs.demo_multicast, svs.demo_multicast_buf, sizeof(svs.demo_multicast_buf));
	full = svs.demo_multicast.maxsize - TEST_PENDING - TEST_MESSAGE_MAX + 1;
	svs.demo_multicast.cursize = full;
	sv.multicast.cursize = TEST_PENDING;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_OK);

	svs.demofile = stdout;		// recording: only whether it is set is read here, nothing is written to it
	svs.demo_multicast.cursize = full;
	sv.multicast.cursize = TEST_PENDING;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_NO_ROOM);
	TEST_CHECK (svs.demo_multicast.cursize == full && kpnp_sounds == 1);
	svs.demo_multicast.cursize = full - 1;
	TEST_CHECK (Test_Start (&s) == KP_SOUND_OK);
	TEST_CHECK (svs.demo_multicast.cursize == svs.demo_multicast.maxsize && kpnp_sounds == 2);
	svs.demofile = NULL;
}

// a sound as gi.sound or gi.positioned_sound (origin set) takes it, and the voice pitch of its entity
typedef struct
{
	int			entity;
	qboolean	positioned;
	vec3_t		origin;
	int			channel;
	float		volume, attenuation, timeofs;
	float		voice_pitch;
} test_gi_t;

// the sound through gi.sound's path, then through Start with every addition: the protocol 32 client is sent the same
// bytes, and the KPNP record differs in the additions only
static void Test_SameAsGi (const test_gi_t *g)
{
	byte			p32[MAX_MSGLEN * 2], again[MAX_MSGLEN * 2];
	int				p32_size;
	msgk_sound_t	gi_sound;
	vec3_t			at;
	kp_sound_t		s;

	Test_Reset ();
	test_edicts[g->entity].voice_pitch = g->voice_pitch;
	VectorCopy (g->origin, at);
	SV_StartSound (g->positioned ? at : NULL, EDICT_NUM (g->entity), g->channel, TEST_SOUND, g->volume,
		g->attenuation, g->timeofs);
	p32_size = Test_P32Bytes (p32);
	TEST_ASSERT (kpnp_sounds == 1 && p32_size > 0);
	gi_sound = kpnp_sound;

	Test_Reset ();
	test_edicts[g->entity].voice_pitch = g->voice_pitch;
	s = Test_Record ();
	s.entity = g->entity;
	s.channel = g->channel;
	s.volume = g->volume;
	s.attenuation = g->attenuation;
	s.timeofs = g->timeofs;
	s.positioned = g->positioned;
	VectorCopy (g->origin, s.origin);
	s.flags = KP_SOUND_FLAGS_ALL;
	s.start_ms = 1234;
	s.lowpass_hz = 800;
	s.dry = 40;
	TEST_ASSERT (Test_Start (&s) == KP_SOUND_OK);
	TEST_CHECK_ (Test_P32Bytes (again) == p32_size && !memcmp (again, p32, p32_size), "the protocol 32 bytes");
	TEST_CHECK (kpnp_sound.start_ms == 1234 && kpnp_sound.lowpass_hz == 800 && kpnp_sound.dry == 40
		&& kpnp_sound.play_flags == KP_SOUND_FLAGS_ALL);
	kpnp_sound.start_ms = kpnp_sound.lowpass_hz = kpnp_sound.dry = kpnp_sound.play_flags = 0;
	TEST_CHECK_ (Test_SameSound (&kpnp_sound, &gi_sound), "the KPNP record but its additions");
}

// at the entity, heard everywhere, positioned, a brush model's, the world's, and a voice with a pitch
static void test_same_as_gi (void)
{
	static const test_gi_t	sounds[] = {
		{TEST_ENT, false, {0, 0, 0}, 3, 1, 1, 0, 0},
		{TEST_ENT, false, {0, 0, 0}, 5 | CHAN_NO_PHS_ADD, 0.25f, 0, 0.1f, 0},
		{TEST_ENT, true, {-300.25f, 12, 64.5f}, 1 | CHAN_RELIABLE, 0.75f, 2.5f, -1.25f, 0},
		{TEST_BMODEL, false, {0, 0, 0}, 0, 1, 3, 0, 0},
		{0, true, {8, -16, 24}, 6, 1, 0, 0.255f, 0},
		{TEST_ENT, false, {0, 0, 0}, CHAN_VOICE, 1, 1, 0, 0.75f},
	};
	size_t	i;

	for (i = 0; i < sizeof(sounds) / sizeof(sounds[0]); i++)
	{
		TEST_CASE_ ("sound %d", (int)i);
		Test_SameAsGi (&sounds[i]);
	}
}

TEST_LIST =
{
	{ "table", test_table },
	{ "sound_used", test_sound_used },
	{ "size", test_size },
	{ "order", test_order },
	{ "entity", test_entity },
	{ "values", test_values },
	{ "values_edges", test_values_edges },
	{ "sent", test_sent },
	{ "voice_pitch", test_voice_pitch },
	{ "flags", test_flags },
	{ "flags_unknown", test_flags_unknown },
	{ "no_room", test_no_room },
	{ "no_room_demo", test_no_room_demo },
	{ "same_as_gi", test_same_as_gi },
	{ NULL, NULL }
};
