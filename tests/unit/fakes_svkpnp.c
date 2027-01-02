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
// a fake libkpnp and the server services server/sv_kpnp.c and server/sv_kpnphud.c call. test_svkpnp.c sets what the
// library answers and reads what the fakes were given through the variables of fakes_svkpnp.h; every other service does
// nothing
#include <stdlib.h>
#include "fakes.h"
#include "fakes_svkpnp.h"
#include "../../qcommon/movecode.h"
#include "../../qcommon/movelevel.h"
#include "kpnp/codec/negotiate.h"

cvar_t			*maxclients;
cvar_t			*dedicated;
cvar_t			*sv_paused;
cvar_t			*sv_movement;
edict_t			*sv_player;
server_static_t	svs;
server_t		sv;
client_t		*sv_client;
game_export_t	*ge;
netadr_t		net_from;
sizebuf_t		net_message;

fake_unit_t		fake_units[FAKE_MAX_UNITS];
int				fake_unit_count;
kpnp_result		fake_level_result;
qboolean		fake_level_wide;
qboolean		fake_level_closed;
int				fake_gamedata_size;
msgitem_t		fake_items[FAKE_MAX_ITEMS];
int				fake_item_count;
fake_event_t	fake_sent_events[FAKE_MAX_SENT_EVENTS];
int				fake_sent_event_count;
kpnp_result		fake_event_result;
int				fake_drops;
int				fake_requests;
kpnp_server_event	fake_events[FAKE_MAX_EVENTS];
int				fake_event_count;
fake_ack_t		fake_ack;
const char		*fake_software;
int				fake_close_count;
uint64_t		fake_close_reason;
char			fake_close_text[MAX_STRING_CHARS];
kpnp_result		fake_begin_result = KPNP_E_STATE;
int				fake_manifest_calls;
int				fake_files_builds;
int				fake_files_clears;
hudroom_t		fake_hello_room;
qboolean		fake_hello_room_read;
qboolean		fake_hello_hud;
qboolean		fake_declare_hud;
qboolean		fake_declare_bindings;
int				fake_binding_calls;
int				fake_binding_last;
kpnp_result		fake_binding_result;

static int		fake_event_next;	// the index in fake_events of the next event to hand out
qboolean		fake_module;
qboolean		fake_declares;
const char		*fake_imports;
const char		*const *fake_hello_ext;

static int		fake_server;		// what the server object points at
static kpnp_limits	fake_limits;	// what a queued HELLO states: 256 entities, 25000 bytes a second, 10 snapshots a second

void FakeSv_Reset (void)
{
	fake_module = false;
	fake_declares = false;
	fake_declare_bindings = false;
	fake_binding_calls = 0;
	fake_binding_last = -1;
	fake_binding_result = KPNP_OK;
	fake_imports = NULL;
	fake_hello_ext = NULL;
	fake_close_count = 0;
	fake_close_reason = 0;
	fake_close_text[0] = 0;
	fake_event_count = 0;
	fake_event_next = 0;
}

void Fake_Connected (uint32_t id)
{
	kpnp_server_event	*ev;

	if (fake_event_count == FAKE_MAX_EVENTS)
		abort ();
	ev = &fake_events[fake_event_count++];
	memset (ev, 0, sizeof(*ev));
	ev->size = sizeof(*ev);
	ev->kind = KPNP_SEV_CONNECTED;
	ev->conn = kpnp_conn_id_of (id);
	fake_limits.max_entities = 256;
	fake_limits.rate.v = 25000;
	fake_limits.snap_interval.v = 100000;
	ev->u.connected.limits = &fake_limits;
}

// ---- the library ----

kpnp_result kpnp_server_create (const kpnp_server_config *cfg, kpnp_server **out)
{
	fake_software = cfg->software;
	*out = (kpnp_server *)&fake_server;
	return KPNP_OK;
}

void kpnp_server_destroy (kpnp_server *s)
{
	(void)s;
}

kpnp_result kpnp_server_game_bytes (kpnp_server *s, kpnp_conn_id c, const kpnp_game_bytes *g)
{
	fake_unit_t	*u;

	(void)s;
	(void)c;
	if (fake_unit_count == FAKE_MAX_UNITS || g->unit.n > sizeof(u->data))
		return KPNP_E_LIMIT;
	u = &fake_units[fake_unit_count++];
	u->kind = g->kind;
	u->reliable = g->reliable;
	u->size = (int)g->unit.n;
	memcpy (u->data, g->unit.p, g->unit.n);
	return KPNP_OK;
}

kpnp_result kpnp_server_level (kpnp_server *s, kpnp_conn_id c, kpnp_entity player)
{
	(void)s;
	(void)c;
	(void)player;
	return fake_level_result;
}

kpnp_result kpnp_server_conn_stats (const kpnp_server *s, kpnp_conn_id c, kpnp_conn_stats *out)
{
	(void)s;
	(void)c;
	(void)out;
	return KPNP_E_STATE;
}

kpnp_result kpnp_server_next_event (kpnp_server *s, kpnp_server_event *ev)
{
	(void)s;
	if (fake_event_next >= fake_event_count)
	{
		fake_event_next = fake_event_count = 0;
		return KPNP_EMPTY;
	}
	*ev = fake_events[fake_event_next++];
	return KPNP_OK;
}

kpnp_result kpnp_server_poll (kpnp_server *s, kpnp_conn_id c, kpnp_time_us now, kpnp_outgoing *out, kpnp_addr *to)
{
	(void)s;
	(void)c;
	(void)now;
	(void)out;
	(void)to;
	return KPNP_EMPTY;
}

kpnp_time_us kpnp_server_wake (const kpnp_server *s)
{
	kpnp_time_us	never;

	(void)s;
	memset (&never, 0xff, sizeof(never));
	return never;
}

kpnp_result kpnp_server_due (const kpnp_server *s, kpnp_time_us now, kpnp_conn_id *ids, size_t cap, size_t *n)
{
	(void)s;
	(void)now;
	(void)ids;
	(void)cap;
	*n = 0;
	return KPNP_OK;
}

kpnp_result kpnp_server_cancel (kpnp_server *s, kpnp_conn_id c)
{
	(void)s;
	(void)c;
	return KPNP_OK;
}

kpnp_result kpnp_server_close (kpnp_server *s, kpnp_conn_id c, kpnp_close_reason r, const char *text)
{
	(void)s;
	(void)c;
	fake_close_count++;
	fake_close_reason = r.v;
	Com_sprintf (fake_close_text, sizeof(fake_close_text), "%s", text ? text : "");
	return KPNP_OK;
}

kpnp_result kpnp_server_connect (kpnp_server *s, const kpnp_connect_req *req, kpnp_time_us now, kpnp_connect_ans *out)
{
	fake_requests++;
	(void)s;
	(void)req;
	(void)now;
	(void)out;
	return KPNP_E_STATE;
}

kpnp_result kpnp_server_datagram (kpnp_server *s, const kpnp_addr *from, kpnp_span d, kpnp_time_us now)
{
	fake_requests++;
	(void)s;
	(void)from;
	(void)d;
	(void)now;
	return fake_event_count ? KPNP_OK : KPNP_E_STATE;		// a datagram is accepted only when the test has events waiting
}

kpnp_result kpnp_server_file_bytes (kpnp_server *s, kpnp_conn_id c, const kpnp_file_chunk *b)
{
	(void)s;
	(void)c;
	(void)b;
	return KPNP_E_STATE;
}

kpnp_result kpnp_server_file_fail (kpnp_server *s, kpnp_conn_id c, const kpnp_file_ref *f)
{
	(void)s;
	(void)c;
	(void)f;
	return KPNP_E_STATE;
}

kpnp_result kpnp_server_level_begin (kpnp_server *s, const kpnp_level_desc *d)
{
	(void)s;
	(void)d;
	return fake_begin_result;
}

kpnp_result kpnp_server_manifest (kpnp_server *s, const kpnp_manifest_entry *e, size_t n)
{
	(void)s;
	(void)e;
	(void)n;
	fake_manifest_calls++;
	return KPNP_OK;
}

kpnp_result kpnp_server_send_event (kpnp_server *s, kpnp_conn_id c, const kpnp_event_out *e)
{
	fake_event_t	*f;

	(void)s;
	(void)c;
	if (fake_sent_event_count == FAKE_MAX_SENT_EVENTS)
		abort ();
	f = &fake_sent_events[fake_sent_event_count++];
	memset (f, 0, sizeof(*f));
	f->cls = e->cls.v;
	f->tick = e->tick.v;
	f->reliable = e->reliable;
	if (e->cls.v == MSGK_SOUND)
		f->sound = *(const msgk_sound_t *)e->row;
	else if (e->cls.v == MSGK_HUD_ELEMENT)
	{
		f->id = ((const msgk_hudelem_t *)e->row)->id;
		f->kind = ((const msgk_hudelem_t *)e->row)->kind;
	}
	else if (e->cls.v == MSGK_HUD_CONTENT)
	{
		f->id = ((const msgk_hudcontent_t *)e->row)->id;
		f->slot = ((const msgk_hudcontent_t *)e->row)->slot;
		f->len = ((const msgk_hudcontent_t *)e->row)->text.len;
	}
	return fake_event_result;
}

const char *kpnp_result_name (kpnp_result r)
{
	return r == KPNP_E_INVALID ? "KPNP_E_INVALID" : "KPNP_UNKNOWN";
}

kpnp_result kpnp_server_param (kpnp_server *s, kpnp_conn_id c, const kpnp_param_change *p)
{
	(void)s;
	(void)c;
	(void)p;
	return KPNP_E_STATE;
}

kpnp_result kpnp_connect_word_find (kpnp_span request, kpnp_span *word)
{
	(void)request;
	(void)word;
	return KPNP_EMPTY;
}

kpnp_result kpnp_connect_word_parse (kpnp_span word, kpnp_versions *out)
{
	(void)word;
	(void)out;
	return KPNP_E_MALFORMED;
}

kpnp_result kpnp_path_check (const kpnp_manifest_path *m, kpnp_path *out)
{
	(void)m;
	(void)out;
	return KPNP_E_MALFORMED;
}

// ---- the engine's KPNP ports ----

qboolean Netkpnp_Usable (void)
{
	return true;
}

void Netkpnp_Ports (kpnp_allocator *alloc, kpnp_random *rnd)
{
	memset (alloc, 0, sizeof(*alloc));
	memset (rnd, 0, sizeof(*rnd));
}

void Netkpnp_ClockStart (netkpnp_clock_t *clock, qboolean in_process)
{
	clock->in_process = in_process;
	clock->last = 0;
}

kpnp_time_us Netkpnp_Now (netkpnp_clock_t *clock)
{
	kpnp_time_us	t;

	(void)clock;
	memset (&t, 0, sizeof(t));
	return t;
}

qboolean Netkpnp_AdvanceTo (netkpnp_clock_t *clock, kpnp_time_us wake)
{
	(void)clock;
	(void)wake;
	return false;
}

int Netkpnp_SleepMs (netkpnp_clock_t *clock, kpnp_time_us wake, int msec)
{
	(void)clock;
	(void)wake;
	return msec;
}

qboolean Netkpnp_Addr (netadr_t a, kpnp_addr *out)
{
	(void)a;
	memset (out, 0, sizeof(*out));
	return true;
}

void Netkpnp_NetAdr (const kpnp_addr *a, netadr_t *out)
{
	(void)a;
	memset (out, 0, sizeof(*out));
}

void Netkpnp_Send (netsrc_t sock, const void *data, size_t len, netadr_t to)
{
	(void)sock;
	(void)data;
	(void)len;
	(void)to;
}

const kpnp_ext_offer *Netkpnp_Extensions (int offers, size_t *count)
{
	(void)offers;
	*count = 0;
	return NULL;
}

qboolean Netkpnp_HasExtension (const kpnp_ev_hello *hello, const char *name)
{
	const char *const	*e;

	(void)hello;
	if (fake_hello_hud && !strcmp (name, KP_HUD_DRAFT1))
		return true;
	for (e = fake_hello_ext; e && *e; e++)
		if (!strcmp (*e, name))
			return true;
	return false;
}

qboolean Netkpnp_HudRoom (const kpnp_ev_hello *hello, hudroom_t *room)
{
	(void)hello;
	memset (room, 0, sizeof(*room));
	if (!fake_hello_room_read)
		return false;
	*room = fake_hello_room;
	return true;
}

// ---- the HUD rows: the id, the kind, the slot and the text's length only ----

void MSG_KpnpHudElementRow (msgk_hudelem_t *row, int32_t id, const kp_hud_element_t *e)
{
	memset (row, 0, sizeof(*row));
	row->id = (uint32_t)id;
	row->kind = (uint8_t)e->kind;
}

void MSG_KpnpHudContentRow (msgk_hudcontent_t *row, int32_t id, int slot, const hudslot_t *s)
{
	row->id = (uint32_t)id;
	row->slot = (uint32_t)slot;
	row->text.len = s->len;
}

void Netkpnp_CountsText (const kpnp_conn_summary *sum, const msgk_level_log_t *level, const msgk_counts_t *n, char *out,
	int size)
{
	(void)sum;
	(void)level;
	(void)n;
	if (size > 0)
		out[0] = 0;
}

void Netkpnp_DiagText (const kpnp_conn_summary *sum, char *out, int size)
{
	(void)sum;
	if (size > 0)
		out[0] = 0;
}

void Netkpnp_EndText (const kpnp_ev_closed *closed, char *out, int size)
{
	(void)closed;
	if (size > 0)
		out[0] = 0;
}

void Netkpnp_HelloText (const kpnp_ev_hello *hello, const kpnp_limits *client, char *out, int size)
{
	(void)hello;
	(void)client;
	if (size > 0)
		out[0] = 0;
}

void Netkpnp_LogDiag (uint32_t conn, const kpnp_ev_diag *diag)
{
	(void)conn;
	(void)diag;
}

void Netkpnp_LogLevel (uint32_t conn, const char *peer_key, const char *peer, msgk_level_log_t *level)
{
	(void)conn;
	(void)peer_key;
	(void)peer;
	(void)level;
}

// ---- GAMEDATA: fake_gamedata_size bytes of 'G' for a usable log, -1 when they do not fit; a unit is read as the
// items of fake_items, one for each byte ----

int MSG_KpnpGameData (const msglog_t *log, byte *out, int size)
{
	if (log->unusable || fake_gamedata_size > size)
		return -1;
	memset (out, 'G', fake_gamedata_size);
	return fake_gamedata_size;
}

qboolean MSG_KpnpGameDataItem (sizebuf_t *msg, msgitem_t *out)
{
	if (msg->readcount >= fake_item_count)
		return false;
	*out = fake_items[msg->readcount++];
	return true;
}

// ---- the server's other KPNP file ----

kpnp_result SV_KpnpDeclare (kpnp_server *svk, msgk_level_log_t *decl)
{
	(void)svk;
	decl->hud = fake_declare_hud;
	decl->bindings = fake_declare_bindings;
	return fake_begin_result;
}

kpnp_result SV_KpnpSetHudBinding (kpnp_server *svk, int binding)
{
	(void)svk;
	fake_binding_calls++;
	fake_binding_last = binding;
	return fake_binding_result;
}

kpnp_result SV_KpnpSetConfigstring (kpnp_server *svk, int index)
{
	(void)svk;
	(void)index;
	return KPNP_E_STATE;
}

kpnp_result SV_KpnpSetEntry (kpnp_server *svk, restable_t t, int index)
{
	(void)svk;
	(void)t;
	(void)index;
	return KPNP_E_STATE;
}

kpnp_result SV_KpnpStoreTick (kpnp_server *svk)
{
	(void)svk;
	return KPNP_E_STATE;
}

kpnp_result SV_KpnpWriteSnapshot (kpnp_server *svk, client_t *cl)
{
	(void)svk;
	(void)cl;
	return KPNP_EMPTY;
}

// ---- the movement modules: none ----

const char *Movelevel_ServerMovement (const byte **id, int *idlen)
{
	*id = NULL;
	*idlen = 0;
	return NULL;
}

const byte *Movelevel_ServerFile (int *length, const byte **hash)
{
	*length = 0;
	*hash = NULL;
	return NULL;
}

qboolean Movelevel_ServerDeclares (void)
{
	return fake_declares;
}

qboolean Movelevel_ServerImports (const char *name)
{
	const char	*at = fake_imports;
	size_t		n = strlen (name);

	while (at && (at = strstr (at, name)) != NULL)
	{
		if ((at == fake_imports || at[-1] == ' ') && (at[n] == ' ' || !at[n]))
			return true;
		at += n;
	}
	return false;
}

void Movecode_StorePath (const byte hash[SHA256_BYTES], char *path, int size)
{
	(void)hash;
	if (size > 0)
		path[0] = 0;
}

// ---- the server ----

qboolean SV_MovementModule (void)
{
	return fake_module;
}

qboolean SV_LevelWide (void)
{
	return fake_level_wide;
}

qboolean SV_LevelBeyondP32 (void)
{
	return fake_level_wide;
}

const char *SV_BeyondWhy (void)
{
	return "uses wide movement";
}

qboolean SV_LevelOpen (void)
{
	return !fake_level_wide && !fake_level_closed;
}

void SV_DropClient (client_t *drop)
{
	fake_drops++;
	drop->state = cs_zombie;
}

void SV_ClosedLevelText (char *text, int size)
{
	Com_sprintf (text, size, "%s", FAKE_CLOSED);
}

void SV_BroadcastPrintf (int level, char *fmt, ...)
{
	(void)level;
	(void)fmt;
}

void SV_ClientBegin (client_t *cl)
{
	(void)cl;
}

void SV_ClientEdict (client_t *cl)
{
	(void)cl;
}

void SV_ClientThink (client_t *cl, usercmd_t *cmd)
{
	(void)cl;
	(void)cmd;
}

void SV_AntilagAck (edict_t *player, int acked, int interval)
{
	fake_ack.calls++;
	fake_ack.player = player;
	fake_ack.acked = acked;
	fake_ack.interval = interval;
}

void SV_ExecuteUserCommand (char *s)
{
	(void)s;
}

void SV_SetUserinfo (client_t *cl, const char *s, size_t len)
{
	(void)cl;
	(void)s;
	(void)len;
}

void SV_FreeDownload (client_t *cl)
{
	(void)cl;
}

int SV_FilesBuild (const svf_level_t *level, const char (*dl)[MAX_QPATH], int ndl, sv_file_t *out, int max,
	size_t body_max, int *left_out)
{
	(void)level;
	(void)dl;
	(void)ndl;
	(void)out;
	(void)max;
	(void)body_max;
	fake_files_builds++;
	*left_out = 0;
	return 0;
}

int SV_TableSize (restable_t t)
{
	return t == RT_SOUNDS ? MAX_SOUNDS : t == RT_IMAGES ? MAX_IMAGES : MAX_MODELS;
}

const char *SV_TableName (restable_t t, int index)
{
	(void)t;
	(void)index;
	return "";
}

const sv_file_t *SV_FileOf (unsigned entry)
{
	(void)entry;
	return NULL;
}

void SV_FilesClear (void)
{
	fake_files_clears++;
}

qboolean SV_FileSendable (const char *name)
{
	(void)name;
	return false;
}

void *Z_Malloc (int size)
{
	void	*p = calloc (1, (size_t)size);

	if (!p)
		abort ();
	return p;
}

int CM_NumAreas (void)
{
	return 1;
}

int FS_LoadFile (char *path, void **buffer)
{
	(void)path;
	if (buffer)
		*buffer = NULL;
	return -1;
}

qboolean NET_CompareAdr (netadr_t a, netadr_t b)
{
	return a.type == b.type && a.port == b.port && !memcmp (a.ip, b.ip, sizeof(a.ip));
}

qboolean NET_IsLocalAddress (netadr_t adr)
{
	return adr.type == NA_LOOPBACK;
}

void Netchan_OutOfBandPrint (int net_socket, netadr_t adr, char *format, ...)
{
	(void)net_socket;
	(void)adr;
	(void)format;
}

