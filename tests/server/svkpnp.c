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
/*
 * svkpnp.c: the KPNP side of a scripted client with the option kpnp (svclient.c; tests/README.md, "The server
 * scenarios"), through libkpnp's client: the connect word, the answer, then the connection's datagrams both ways. It
 * binds the engine's four classes (MSG_KpnpBinds), enters each level it is sent, and once in the game it sends its
 * input file's moves as commands and its console and user info lines. It reads every snapshot, event and unit of game
 * bytes and writes a server log line (Svrec_Kpnp) for each, so that a scenario can say what the server sent:
 *
 *   accepted, connected, level serial= map=, class, table, tableset TABLE INDEX VALUE, ready serial=
 *   snap n= tick= input= ents= ps= list         a snapshot: its number, the tick, the newest command the server had
 *                                               applied, how many entities it holds, the player's origin and the first
 *                                               of them (number:model, frame and origin)
 *   stats INDEX=VALUE ...                       the player's stats that changed since the last snapshot
 *   seen e= m= f= o=, gone e=                   an entity that appears in a snapshot, or leaves it
 *   event sound entity= index= ...              a kp.sound event; event class= for any other
 *   legacy msgs= print= center= stuff= layout=  a unit of protocol 32 messages: their numbers and their texts
 *   diag NAME                                   a diagnostic of the library
 *   kpnp_stats snaps_received= ... NAME=n       the connection's statistics and every diagnostic it counted
 *   closed reason= cause= by_peer= text=
 *   fault ...                                   something the server sent that it should not have
 *
 * The options view=N (it states max_entities N), idle (it sends no command), garble (the first INPUT it sends carries
 * a count of commands the protocol does not allow) and forbid (the console commands "score 7" and "invuse 7" leave as
 * "begin 7" and as "begin 7" with a byte above 0x7e before it, which libkpnp's client will not send itself) show what
 * the server does with a client that asks for little, says nothing or sends what it must not. svkpnp_null.c stands in
 * for this file without libkpnp.
 */
#include <limits.h>
#include <stdarg.h>
#include "../../qcommon/qcommon.h"
#include "../../qcommon/msg_kpnp.h"
#include "../host/host.h"
#include "svclient.h"
#include "kpnp/kpnp.h"
#include "kpnp/diag.h"
#include "kpnp/codec.h"

#define	SK_TABLES		32			// the table numbers a client keeps names for
#define	SK_LINE			2048		// the longest log line
#define	SK_ENTITIES		MAX_EDICTS
#define	SK_SHOWN		12			// the entities of a snapshot a log line names

// the options of a client: what it asks for and what it does to what it sends
typedef struct
{
	int			view;			// max_entities it states (0: the default)
	qboolean	garble;
	qboolean	forbid;
	qboolean	idle;			// it sends no command
} skopt_t;

// what a client keeps of its connection
typedef struct
{
	kpnp_client		*client;
	int				number;
	skopt_t			opt;
	qboolean		entered, closing, garbled;
	unsigned		forbidden;			// the edits of the option forbid it has made (a bit each)
	unsigned long long	sent, applied;		// the newest command given and the newest the server applied
	short			stats[MAX_STATS];
	char			table_name[SK_TABLES][KPNP_NAME_MAX + 1];
	byte			models[MAX_MODELS], sounds[MAX_SOUNDS];	// the entries of kp.models and kp.sounds it was sent
	byte			seen[SK_ENTITIES];
	msgk_player_t	player;
	msgk_entity_t	*rows;
	kpnp_entity		*ents;
	kpnp_class_id	*class_of;
	size_t			capacity;
} skc_t;

_Static_assert (sizeof(msgk_player_t) <= sizeof(msgk_entity_t), "the player's row is read into an entity's");

static skc_t	sk[SVCLIENT_MAX + 1];
static skopt_t	options[SVCLIENT_MAX + 1];		// kept when a client starts again

static void *Allocate (void *ctx, size_t bytes, size_t align)
{
	(void)ctx;
	return aligned_alloc (align, (bytes + align - 1) / align * align);
}

static void Release (void *ctx, void *p, size_t bytes)
{
	(void)ctx;
	(void)bytes;
	free (p);
}

static kpnp_result Fill (void *ctx, kpnp_mspan out)
{
	(void)ctx;
	if (out.n)
		Sys_RandomBytes (out.p, out.n);
	return KPNP_OK;
}

static kpnp_time_us Time (int now)
{
	return kpnp_time_of ((uint64_t)now * 1000u);
}

static void Logf (const skc_t *k, const char *fmt, ...) KP_PRINTF (2, 3);

static void Logf (const skc_t *k, const char *fmt, ...)
{
	char	text[SK_LINE];
	va_list	args;

	va_start (args, fmt);
	vsnprintf (text, sizeof(text), fmt, args);
	va_end (args);
	Svrec_Kpnp (k->number, text);
}

// appends text to buf, which holds size bytes, after the n it holds; what does not fit is left out
static void Append (char *buf, size_t size, size_t *n, const char *fmt, ...) KP_PRINTF (4, 5);

static void Append (char *buf, size_t size, size_t *n, const char *fmt, ...)
{
	va_list	args;
	int		w;

	va_start (args, fmt);
	w = vsnprintf (buf + *n, size - *n, fmt, args);
	va_end (args);
	if (w > 0)
		*n = (size_t)w < size - *n ? *n + (size_t)w : size - 1;
}

// a text of the server's as a log shows it: printable, at most size - 1 characters, without its final line feed
static void Show (char *out, size_t size, const void *text, size_t len)
{
	const byte	*s = text;
	size_t		i, n = 0;

	if (len && s[len - 1] == '\n')
		len--;
	for (i = 0; i < len && n + 1 < size; i++)
		out[n++] = s[i] >= 0x20 && s[i] < 0x7f && s[i] != '"' && s[i] != '\\' ? (char)s[i] : '?';
	out[n] = 0;
}

static void FreeRows (skc_t *k)
{
	free (k->rows);
	free (k->ents);
	free (k->class_of);
	k->rows = NULL;
	k->ents = NULL;
	k->class_of = NULL;
	k->capacity = 0;
}

static void Destroy (skc_t *k)
{
	kpnp_client_destroy (k->client);
	FreeRows (k);
	memset (k, 0, sizeof(*k));
}

qboolean Svkpnp_Available (void)
{
	return true;
}

qboolean Svkpnp_Option (int number, const char *option)
{
	skopt_t	*o = &options[number];
	char	*end;
	long	v;

	if (!strcmp (option, "garble"))
		o->garble = true;
	else if (!strcmp (option, "forbid"))
		o->forbid = true;
	else if (!strcmp (option, "idle"))
		o->idle = true;
	else if (!strncmp (option, "view=", 5))
	{
		v = strtol (option + 5, &end, 10);
		if (*end || v <= 0 || v >= INT_MAX)
			return false;
		o->view = (int)v;
	}
	else
		return false;
	return true;
}

// a new attempt: a new library client (the library serves one attempt each)
static qboolean Create (int number)
{
	skc_t				*k = &sk[number];
	kpnp_limits			limits;
	kpnp_allocator		alloc;
	kpnp_random			rnd;
	kpnp_client_config	cfg;
	kpnp_proto_ver		version = kpnp_proto_ver_of (1);
	const kpnp_class_bind	*binds;
	size_t				count;

	Destroy (k);
	k->number = number;
	k->opt = options[number];
	// the RFC's defaults (4.5), but what the client's option view says
	memset (&limits, 0, sizeof(limits));
	limits.size = sizeof(limits);
	limits.mtu = 1200;
	limits.rate = kpnp_rate_of (25000);
	limits.window = 65536;
	limits.max_message = 65536;
	limits.max_table_bytes = 4194304;
	limits.max_manifest = 1048576;
	limits.ack_delay = kpnp_dur_of_ms (25);
	limits.max_entities = k->opt.view ? (uint32_t)k->opt.view : 2048;
	limits.max_classes = 256;
	limits.max_tables = 64;
	limits.max_table_entries = 65536;
	limits.history = 32;
	limits.max_parts = 32;
	memset (&alloc, 0, sizeof(alloc));
	alloc.size = sizeof(alloc);
	alloc.allocate = Allocate;
	alloc.release = Release;
	memset (&rnd, 0, sizeof(rnd));
	rnd.size = sizeof(rnd);
	rnd.fill = Fill;
	memset (&cfg, 0, sizeof(cfg));
	cfg.size = sizeof(cfg);
	cfg.limits = &limits;
	cfg.alloc = &alloc;
	cfg.random = &rnd;
	cfg.software = "kpsvclient";
	cfg.versions = &version;
	cfg.version_count = 1;
	if (kpnp_client_create (&cfg, &k->client) != KPNP_OK)
		return false;
	binds = MSG_KpnpBinds (&count);
	if (kpnp_client_bind (k->client, binds, count) != KPNP_OK)
	{
		Destroy (k);
		return false;
	}
	return true;
}

void Svkpnp_Word (int number, size_t request_len, char *word, size_t size)
{
	kpnp_word	w;

	word[0] = 0;
	if (!Create (number))
		return;
	memset (&w, 0, sizeof(w));
	w.size = sizeof(w);
	if (kpnp_client_connect_word (sk[number].client, request_len, &w) == KPNP_OK && w.len)
		snprintf (word, size, " %s", w.text);
}

svkpnp_answer_t Svkpnp_Answer (int number, const char *line, qboolean print, int now)
{
	skc_t			*k = &sk[number];
	kpnp_answer_in	in;
	kpnp_answer_out	out;

	if (!k->client)
		return SVKPNP_P32;
	memset (&in, 0, sizeof(in));
	in.size = sizeof(in);
	in.kind = print ? KPNP_AIN_PRINT : KPNP_AIN_CLIENT_CONNECT;
	in.line = line;
	memset (&out, 0, sizeof(out));
	out.size = sizeof(out);
	if (kpnp_client_answer (k->client, &in, Time (now), &out) != KPNP_OK)
		return SVKPNP_STOP;
	switch (out.kind)
	{
	case KPNP_AOUT_KPNP:
		Logf (k, "accepted");
		return SVKPNP_KPNP;
	case KPNP_AOUT_P32:
		return SVKPNP_P32;
	case KPNP_AOUT_IGNORED:
		return SVKPNP_IGNORED;
	default:
		Logf (k, "%s", out.kind == KPNP_AOUT_STOP ? "refused" : "abandoned");
		return SVKPNP_STOP;
	}
}

// ---- what the server sends ----

static void Fault (skc_t *k, const char *what)
{
	Logf (k, "fault %s", what);
}

// the client closes the connection for a fault of what it was sent
static void CloseWith (skc_t *k, unsigned reason, const char *text)
{
	kpnp_client_close (k->client, kpnp_close_reason_of (reason), text);
	k->closing = true;
}

static void TableEvent (skc_t *k, const kpnp_client_event *ev)
{
	char	name[KPNP_NAME_MAX + 1];
	size_t	n = ev->u.table.name.len;

	memcpy (name, ev->u.table.name.text, n);
	name[n] = 0;
	if (ev->u.table.id.v < SK_TABLES)
		memcpy (k->table_name[ev->u.table.id.v], name, n + 1);
	Logf (k, "table id=%u name=%s entries=%llu", ev->u.table.id.v, name, (unsigned long long)ev->u.table.entries);
}

static void TableSetEvent (skc_t *k, const kpnp_client_event *ev)
{
	const char	*name = ev->u.table_set.table.v < SK_TABLES ? k->table_name[ev->u.table_set.table.v] : "";
	unsigned	index = ev->u.table_set.index.v;
	const msgk_table_t	*table = MSG_KpnpTableNamed (name);
	char		value[56];

	Show (value, sizeof(value), ev->u.table_set.value.p, ev->u.table_set.value.n);
	if (table && table->first == CS_MODELS && index < MAX_MODELS)
		k->models[index] = 1;
	else if (table && table->first == CS_SOUNDS && index < MAX_SOUNDS)
		k->sounds[index] = 1;
	Logf (k, "tableset %s %u len=%u %s", name[0] ? name : "unknown", index, (unsigned)ev->u.table_set.value.n, value);
}

static void ClassEvent (skc_t *k, const kpnp_client_event *ev)
{
	char	name[KPNP_NAME_MAX + 1];

	memcpy (name, ev->u.cls.name.text, ev->u.cls.name.len);
	name[ev->u.cls.name.len] = 0;
	Logf (k, "class id=%u name=%s kind=%llu fields=%u bound=%u", ev->u.cls.id.v, name,
		(unsigned long long)ev->u.cls.kind, (unsigned)ev->u.cls.field_count, ev->u.cls.bound);
	if (!ev->u.cls.bound && ev->u.cls.kind >= 1 && ev->u.cls.kind <= 4)
	{
		Fault (k, "class not held");
		CloseWith (k, KPNP_CLOSE_CANNOT_HOLD, "class not held");
	}
}

// the entities a snapshot holds, against the ones the last held: the line for each that came and went, and one for the
// snapshot
static void SnapshotLine (skc_t *k, const kpnp_client_event *ev, const kpnp_rows_out *out)
{
	static byte		now_seen[SK_ENTITIES];
	msgk_entity_t	row;
	char			shown[SK_SHOWN * 40 + 16], stats[256];
	size_t			i, n = 0, s = 0;
	unsigned		number;
	int				j;

	memset (now_seen, 0, sizeof(now_seen));
	shown[0] = stats[0] = 0;
	for (i = 0; i < out->count; i++)
	{
		number = k->ents[i].v;
		if (number == 0 || number >= SK_ENTITIES || k->class_of[i].v != MSGK_ENTITY)
		{
			Fault (k, "entity number or class");
			continue;
		}
		memcpy (&row, (const byte *)k->rows + i * sizeof(msgk_entity_t), sizeof(row));
		now_seen[number] = 1;
		if (row.s.modelindex > 0 && row.s.modelindex < MAX_MODELS && row.s.modelindex != 255 && !k->models[row.s.modelindex])
			Logf (k, "fault model e=%u m=%d has no entry of kp.models", number, row.s.modelindex);
		if (!k->seen[number])
			Logf (k, "seen e=%u m=%d f=%d o=%.3f,%.3f,%.3f", number, row.s.modelindex, row.s.frame, row.s.origin[0],
				row.s.origin[1], row.s.origin[2]);
		if (i < SK_SHOWN)
			Append (shown, sizeof(shown), &n, " %u:m%df%d@%.3f,%.3f,%.3f", number, row.s.modelindex, row.s.frame,
				row.s.origin[0], row.s.origin[1], row.s.origin[2]);
	}
	for (number = 1; number < SK_ENTITIES; number++)
	{
		if (k->seen[number] && !now_seen[number])
			Logf (k, "gone e=%u", number);
		k->seen[number] = now_seen[number];
	}
	for (j = 0; j < MAX_STATS; j++)
	{
		if (k->player.ps.stats[j] != k->stats[j])
			Append (stats, sizeof(stats), &s, " %d=%d", j, k->player.ps.stats[j]);
		k->stats[j] = k->player.ps.stats[j];
	}
	if (stats[0])
		Logf (k, "stats%s", stats);
	Logf (k, "snap n=%llu tick=%llu input=%llu ents=%u ps=%.3f,%.3f,%.3f list%s",
		(unsigned long long)ev->u.snapshot.number.v, (unsigned long long)ev->u.snapshot.tick.v,
		(unsigned long long)ev->u.snapshot.input_applied.v, (unsigned)out->count,
		k->player.ps.pmove.origin[0] * 0.125, k->player.ps.pmove.origin[1] * 0.125, k->player.ps.pmove.origin[2] * 0.125,
		shown[0] ? shown : " none");
}

static void SnapshotEvent (skc_t *k, const kpnp_client_event *ev)
{
	kpnp_rows_out	out;
	kpnp_result		r;
	size_t			n = ev->u.snapshot.entities;
	unsigned long long	input = ev->u.snapshot.input_applied.v;

	if (n > SK_ENTITIES)
	{
		Fault (k, "snapshot holds more entities than the engine can");
		CloseWith (k, KPNP_CLOSE_CANNOT_HOLD, "too many entities");
		return;
	}
	if (n > k->capacity)
	{
		FreeRows (k);
		k->capacity = n;
		k->rows = calloc (n ? n : 1, sizeof(msgk_entity_t));
		k->ents = calloc (n ? n : 1, sizeof(kpnp_entity));
		k->class_of = calloc (n ? n : 1, sizeof(kpnp_class_id));
		if (!k->rows || !k->ents || !k->class_of)
			Sys_Error ("svkpnp: out of memory");
	}
	else
		memset (k->rows, 0, n * sizeof(msgk_entity_t));
	memset (&k->player, 0, sizeof(k->player));
	memset (&out, 0, sizeof(out));
	out.size = sizeof(out);
	out.player_row = &k->player;
	out.entities = k->ents;
	out.class_of = k->class_of;
	out.rows = k->rows;
	out.row_stride = sizeof(msgk_entity_t);
	out.capacity = n;
	r = kpnp_client_snapshot_read (k->client, ev->u.snapshot.number, &out);
	if (r != KPNP_OK)
	{
		Logf (k, "fault snapshot %llu not read result=%d", (unsigned long long)ev->u.snapshot.number.v, (int)r);
		if (r == KPNP_E_CANNOT_HOLD)
		{
			Fault (k, "snapshot cannot be held");
			CloseWith (k, KPNP_CLOSE_CANNOT_HOLD, "snapshot");
		}
		return;
	}
	if (input > k->sent || input < k->applied)
		Logf (k, "fault input_applied %llu after %llu with %llu sent", input, k->applied, k->sent);
	k->applied = input;
	SnapshotLine (k, ev, &out);
}

static void SoundEvent (skc_t *k, const kpnp_client_event *ev)
{
	msgk_sound_t	row;

	if (ev->u.event.row.n < sizeof(row))
	{
		Fault (k, "kp.sound row too short");
		return;
	}
	memcpy (&row, ev->u.event.row.p, sizeof(row));
	if (row.index >= MAX_SOUNDS || !k->sounds[row.index])
		Logf (k, "fault sound index=%u has no entry of kp.sounds", row.index);
	Logf (k, "event sound entity=%u index=%u channel=%u flags=%u tick=%llu predicted=%llu origin=%.3f,%.3f,%.3f "
		"volume=%.3f attenuation=%.3f offset=%.3f", row.entity, row.index, row.channel, row.flags,
		(unsigned long long)ev->u.event.tick.v, (unsigned long long)ev->u.event.predicted.v, row.origin[0],
		row.origin[1], row.origin[2], row.volume, row.attenuation, row.offset);
}

static void EventEvent (skc_t *k, const kpnp_client_event *ev)
{
	if (ev->u.event.cls.v == MSGK_SOUND)
		SoundEvent (k, ev);
	else
		Logf (k, "event class=%u len=%u", ev->u.event.cls.v, (unsigned)ev->u.event.row.n);
}

// a unit of protocol 32's messages: their numbers and the texts of those that have one
static void LegacyEvent (skc_t *k, const kpnp_span unit)
{
	static byte		copy[65536];
	sizebuf_t		saved = net_message, in;
	char			msgs[160], text[SK_LINE - 400], part[300];
	size_t			len = unit.n < sizeof(copy) ? unit.n : sizeof(copy), m = 0, t = 0;
	const char		*s, *what;
	int				cmd, i;

	memcpy (copy, unit.p, len);
	SZ_Init (&in, copy, sizeof(copy));
	in.cursize = (int)len;
	net_message = in;
	msgs[0] = text[0] = 0;
	while (net_message.readcount < (int)len)
	{
		cmd = MSG_ReadByte (&net_message);
		Append (msgs, sizeof(msgs), &m, "%s%d", m ? "," : "", cmd);
		what = NULL;
		if (cmd == svc_print)
		{
			MSG_ReadByte (&net_message);
			what = "print";
		}
		else if (cmd == svc_centerprint)
			what = "center";
		else if (cmd == svc_stufftext)
			what = "stuff";
		else if (cmd == svc_layout)
			what = "layout";
		else if (cmd == svc_inventory)
		{
			for (i = 0; i < MAX_ITEMS; i++)
				MSG_ReadShort (&net_message);
		}
		else if (cmd == svc_muzzleflash || cmd == svc_muzzleflash2 || cmd == svc_muzzleflash3)
		{
			MSG_ReadShort (&net_message);
			MSG_ReadByte (&net_message);
		}
		else if (cmd != svc_nop)
		{
			Append (msgs, sizeof(msgs), &m, "?");
			break;
		}
		if (what)
		{
			s = MSG_ReadString (&net_message);
			Show (part, sizeof(part), s, strlen (s));
			Append (text, sizeof(text), &t, "%s%s=%s", t ? " " : "", what, part);
		}
	}
	net_message = saved;
	Logf (k, "legacy msgs=%s%s%s", msgs, t ? " " : "", text);
}

// the connection ended: its statistics, then how
static void ClosedEvent (skc_t *k, const kpnp_client_event *ev)
{
	const kpnp_conn_summary	*sum = ev->u.closed.summary;
	const kpnp_diag_info	*info;
	char					text[SK_LINE], name[64];
	size_t					n = 0, d;

	text[0] = 0;
	if (sum && sum->stats)
	{
		Append (text, sizeof(text), &n, "kpnp_stats snaps_received=%llu events_dropped=%llu commands=%llu applied=%llu",
			(unsigned long long)sum->stats->snaps_received, (unsigned long long)sum->stats->events_dropped, k->sent,
			k->applied);
		for (d = 1; sum->diag_counts && d < sum->diag_code_count; d++)
		{
			info = kpnp_diag_info_of ((uint32_t)d);
			if (!sum->diag_counts[d] || !info)
				continue;
			snprintf (name, sizeof(name), "%.*s", (int)info->name.n, (const char *)info->name.p);
			Append (text, sizeof(text), &n, " %s=%llu", !strncmp (name, "KPNP_DIAG_", 10) ? name + 10 : name,
				(unsigned long long)sum->diag_counts[d]);
		}
		Svrec_Kpnp (k->number, text);
	}
	Show (text, sizeof(text), ev->u.closed.text.p, ev->u.closed.text.n);
	Logf (k, "closed reason=%llu cause=%u by_peer=%u text=%s", (unsigned long long)ev->u.closed.reason.v,
		ev->u.closed.cause, ev->u.closed.by_peer, text);
}

// takes the library's events: enters each level, and says when the connection is over
static svkpnp_state_t Events (skc_t *k)
{
	kpnp_client_event	ev;
	char				map[160], text[56];
	const kpnp_diag_info	*info;
	svkpnp_state_t		state = SVKPNP_LIVE;

	for (;;)
	{
		memset (&ev, 0, sizeof(ev));
		ev.size = sizeof(ev);
		if (kpnp_client_next_event (k->client, &ev) != KPNP_OK)
			return state;
		switch (ev.kind)
		{
		case KPNP_CEV_CONNECTED:
			Logf (k, "connected");
			break;
		case KPNP_CEV_LEVEL:
			Show (map, sizeof(map), ev.u.level.map.p, ev.u.level.map.n);
			Logf (k, "level serial=%llu map=%s", (unsigned long long)ev.u.level.serial.v, map);
			memset (k->models, 0, sizeof(k->models));
			memset (k->sounds, 0, sizeof(k->sounds));
			memset (k->seen, 0, sizeof(k->seen));
			k->entered = false;
			break;
		case KPNP_CEV_CLASS:
			ClassEvent (k, &ev);
			break;
		case KPNP_CEV_TABLE:
			TableEvent (k, &ev);
			break;
		case KPNP_CEV_TABLE_SET:
			TableSetEvent (k, &ev);
			break;
		case KPNP_CEV_READY:
			Logf (k, "ready serial=%llu", (unsigned long long)ev.u.ready.serial.v);
			if (kpnp_client_enter (k->client, ev.u.ready.serial) == KPNP_OK)
				k->entered = true;
			else
				Fault (k, "enter refused");
			break;
		case KPNP_CEV_SNAPSHOT:
			SnapshotEvent (k, &ev);
			break;
		case KPNP_CEV_EVENT:
			EventEvent (k, &ev);
			break;
		case KPNP_CEV_GAME_BYTES:
			if (ev.u.game_bytes.kind == KPNP_GB_LEGACY)
				LegacyEvent (k, ev.u.game_bytes.unit);
			else
				Logf (k, "gamedata len=%u", (unsigned)ev.u.game_bytes.unit.n);
			break;
		case KPNP_CEV_DIAGNOSTIC:
			info = kpnp_diag_info_of (ev.u.diagnostic.diag);
			Show (text, sizeof(text), info ? info->name.p : (const byte *)"?", info ? info->name.n : 1);
			Logf (k, "diag %s", !strncmp (text, "KPNP_DIAG_", 10) ? text + 10 : text);
			break;
		case KPNP_CEV_CLOSED:
			ClosedEvent (k, &ev);
			state = ev.u.closed.reason.v == KPNP_CLOSE_RESTART ? SVKPNP_AGAIN : SVKPNP_ENDED;
			break;
		default:
			break;
		}
	}
}

void Svkpnp_Receive (int number, const byte *data, int len, int now)
{
	kpnp_span	d;

	if (!sk[number].client)
		return;
	d.p = data;
	d.n = (size_t)len;
	kpnp_client_datagram (sk[number].client, d, Time (now));
}

// ---- what it does to what it sends ----

// the first INPUT with a command gets a count above 32 (the protocol's limit): its body is the level, the newest
// snapshot, the newest command and the count, each a varint; the count is changed where it lies when it takes one byte
static qboolean Garble (skc_t *k, byte *body, size_t len)
{
	uint64_t	v;
	size_t		at = 0, used;
	int			i;

	for (i = 0; i < 4; i++)
	{
		if (kpnp_varint_decode (kpnp_span_of (body + at, len - at), &v, &used) != KPNP_OK)
			return false;
		if (i < 3)
			at += used;
	}
	if (used != 1 || !v)
		return false;
	body[at] = 33;
	k->garbled = true;
	Logf (k, "garbled");
	return true;
}

// the text of a console command in a datagram that the option forbid changes, the first bytes of it that are changed
// (the length stays): "begin" is a command that libkpnp's client refuses and the server's library drops, and the same
// behind a byte above 0x7e, which no input file can hold
static const struct
{
	const char	*text, *to;
}	forbidden[] =
{
	{ "score 7", "begin" },
	{ "invuse 7", "\xff" "begin" }
};

static void Forbid (skc_t *k, byte *d, size_t len)
{
	size_t	pos, size, to;
	int		i;

	for (i = 0; i < (int)(sizeof(forbidden) / sizeof(forbidden[0])); i++)
	{
		size = strlen (forbidden[i].text);
		to = strlen (forbidden[i].to);
		for (pos = 0; pos + size <= len; pos++)
			if (!memcmp (d + pos, forbidden[i].text, size))
			{
				memcpy (d + pos, forbidden[i].to, to);
				if (!(k->forbidden & 1u << i))
					Logf (k, "forbidden command sent");
				k->forbidden |= 1u << i;
				break;
			}
	}
}

// a datagram about to leave: damaged as the client's options say
static void Tamper (skc_t *k, byte *d, size_t len)
{
	kpnp_frame_iter	it;
	kpnp_msg_view	m;
	size_t			head = d[0] & KPNP_HEADER_ACK ? KPNP_HEADER_WITH_ACK : KPNP_HEADER_MIN;

	if (len < head)
		return;
	if (k->opt.forbid)
		Forbid (k, d, len);
	if (!k->opt.garble || k->garbled)
		return;
	memset (&it, 0, sizeof(it));
	it.size = sizeof(it);
	if (kpnp_frame_begin (&it, kpnp_span_of (d + head, len - head)) != KPNP_OK)
		return;
	for (;;)
	{
		memset (&m, 0, sizeof(m));
		m.size = sizeof(m);
		if (kpnp_frame_next (&it, &m) != KPNP_OK)
			return;
		if (m.type.v == KPNP_MSG_INPUT && Garble (k, d + (m.body.p - d), m.body.n))
			return;
	}
}

svkpnp_state_t Svkpnp_Frame (int number, int now)
{
	static byte		buf[KPNP_MTU_MAX];
	skc_t			*k = &sk[number];
	kpnp_outgoing	out;
	svkpnp_state_t	state;

	if (!k->client)
		return SVKPNP_ENDED;
	for (;;)
	{
		memset (&out, 0, sizeof(out));
		out.size = sizeof(out);
		out.buf.p = buf;
		out.buf.n = sizeof(buf);
		if (kpnp_client_poll (k->client, Time (now), &out) != KPNP_OK)
			break;
		Tamper (k, buf, out.len);
		Svclient_Send (number, (int)out.len, buf);
	}
	state = Events (k);
	if (state != SVKPNP_LIVE)
		Destroy (k);
	return state;
}

int Svkpnp_NextDue (int number)
{
	uint64_t	wake;

	if (!sk[number].client)
		return INT_MAX;
	wake = kpnp_client_wake (sk[number].client).v;
	return wake == KPNP_TIME_NEVER || wake / 1000 >= INT_MAX ? INT_MAX : (int)((wake + 999) / 1000);
}

// ---- what the input file asks it to send ----

qboolean Svkpnp_Plays (int number)
{
	return sk[number].client && sk[number].entered && !sk[number].closing && !sk[number].opt.idle;
}

// false: the library has no room now, ask again; any other refusal is said and the item passed over
static qboolean Sent (skc_t *k, const char *what, kpnp_result r)
{
	if (r == KPNP_E_BUFFER)
		return false;
	if (r != KPNP_OK)
		Logf (k, "fault %s refused result=%d", what, (int)r);
	return true;
}

qboolean Svkpnp_Command (int number, const usercmd_t *cmd, int now)
{
	skc_t		*k = &sk[number];
	kpnp_cmd_num	num;
	kpnp_result	r;

	if (!Svkpnp_Plays (number))
		return false;
	r = kpnp_client_command (k->client, cmd, Time (now), &num);
	if (r == KPNP_OK)
		k->sent = num.v;
	return Sent (k, "command", r);
}

qboolean Svkpnp_Console (int number, const char *text)
{
	return Svkpnp_Plays (number) && Sent (&sk[number], "console command", kpnp_client_console (sk[number].client, text));
}

qboolean Svkpnp_Userinfo (int number, const char *text)
{
	return Svkpnp_Plays (number) && Sent (&sk[number], "user info", kpnp_client_userinfo (sk[number].client, text));
}

void Svkpnp_Close (int number)
{
	if (!sk[number].client)
		return;
	kpnp_client_close (sk[number].client, kpnp_close_reason_of (KPNP_CLOSE_FINISHED), "");
	sk[number].closing = true;
}

void Svkpnp_Shutdown (void)
{
	int		n;

	for (n = 0; n <= SVCLIENT_MAX; n++)
		Destroy (&sk[n]);
	memset (options, 0, sizeof(options));
}
