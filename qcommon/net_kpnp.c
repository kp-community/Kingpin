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
net_kpnp.c: libkpnp's ports and value conversions, as the server's and the client's KPNP shells give them (net_kpnp.h).
Compiled only in a build with libkpnp.
*/
#include "qcommon.h"
#include "net_kpnp.h"
#include "kpnp/codec/prim.h"

#define	NETKPNP_STEP_MAX_MS	1000	// the most milliseconds one read of a KPNP clock adds to it (Netkpnp_Now)

_Static_assert (sizeof (NETKPNP_SOFTWARE) - 1 <= KPNP_SOFTWARE_MAX, "the HELLO's software text is too long");

// The loopback must hold at least one full window. More can still be in flight; any datagram that overflows is resent
// like a lost one.
_Static_assert (MAX_LOOPBACK * NETKPNP_MTU >= NETKPNP_WINDOW, "the loopback holds a window of full datagrams");

qboolean Netkpnp_Usable (void)
{
	static int		usable = -1;
	const uint32_t	revision = KPNP_API_REVISION;	// (a variable: at revision 0 the comparison would be with a constant 0)

	if (usable < 0)
	{
		usable = kpnp_api_version () == KPNP_API_VERSION && kpnp_api_revision () >= revision;
		if (!usable)
			Com_Printf ("KPNP off: the KPNP library has interface %u, revision %u; this engine needs interface %u, "
				"revision %u or later\n", (unsigned)kpnp_api_version (), (unsigned)kpnp_api_revision (),
				(unsigned)KPNP_API_VERSION, (unsigned)revision);
	}
	return usable;
}

// malloc, aligned by hand (the library asks for up to 16 bytes); the byte before the block holds its offset
static void *Netkpnp_Allocate (void *ctx, size_t bytes, size_t align)
{
	byte	*block, *p;

	if (bytes > KPNP_ALLOC_MAX - align)
		return NULL;
	block = malloc (bytes + align);
	if (!block)
		return NULL;
	p = block + align - ((uintptr_t)block & (align - 1));
	p[-1] = (byte)(p - block);
	return p;
}

static void Netkpnp_Release (void *ctx, void *p, size_t bytes)
{
	byte	*b = p;

	free (b - b[-1]);
}

static kpnp_result Netkpnp_Fill (void *ctx, kpnp_mspan out)
{
	if (out.n)
		Sys_RandomBytes (out.p, out.n);
	return KPNP_OK;
}

void Netkpnp_Ports (kpnp_allocator *alloc, kpnp_random *rnd)
{
	memset (alloc, 0, sizeof(*alloc));
	alloc->size = sizeof(*alloc);
	alloc->allocate = Netkpnp_Allocate;
	alloc->release = Netkpnp_Release;
	memset (rnd, 0, sizeof(*rnd));
	rnd->size = sizeof(*rnd);
	rnd->fill = Netkpnp_Fill;
}

// The milliseconds an in-process clock counts: real time, or under fixedtime the frames' game time, so that a local
// game's sign-on takes the same frames however busy the machine is. Turning fixedtime on or off makes no jump.
static unsigned Netkpnp_GameMs (void)
{
	static unsigned	ms, cur_last, fixed_last;

	ms += fixedtime->value ? com_fixed_ms - fixed_last : (unsigned)curtime - cur_last;
	cur_last = (unsigned)curtime;
	fixed_last = com_fixed_ms;
	return ms;
}

// the milliseconds a clock counts: an in-process clock's (Netkpnp_GameMs), or real time for a clock with a peer on
// another machine, which KPNP's time-outs and pacing hold to real time
static unsigned Netkpnp_ClockMs (const netkpnp_clock_t *clock)
{
	return clock->in_process ? Netkpnp_GameMs () : (unsigned)curtime;
}

void Netkpnp_ClockStart (netkpnp_clock_t *clock, qboolean in_process)
{
	clock->in_process = in_process;
	clock->last = Netkpnp_ClockMs (clock);
}

// For an in-process clock, one step counts at most NETKPNP_STEP_MAX_MS: a longer step means the process was blocked
// (a long map load, a debugger), which is not silence from the peer and must not time out a local game. The frame
// loop reads the clock every frame, so real silence still counts in full. A clock with a remote peer counts real time
// whole, so KPNP's time-outs and CLOSE repeats hold to real seconds.
kpnp_time_us Netkpnp_Now (netkpnp_clock_t *clock)
{
	const unsigned	ms = Netkpnp_ClockMs (clock), step = ms - clock->last;
	const unsigned	capped = clock->in_process && step > NETKPNP_STEP_MAX_MS ? NETKPNP_STEP_MAX_MS : step;

	clock->now += (uint64_t)capped * 1000u;
	clock->last = ms;
	return kpnp_time_of (clock->now);
}

qboolean Netkpnp_AdvanceTo (netkpnp_clock_t *clock, kpnp_time_us wake)
{
	if (wake.v == KPNP_TIME_NEVER || wake.v <= Netkpnp_Now (clock).v)
		return false;
	clock->now = wake.v;
	return true;
}

int Netkpnp_SleepMs (netkpnp_clock_t *clock, kpnp_time_us wake, int msec)
{
	uint64_t	now, due;

	if (wake.v == KPNP_TIME_NEVER)
		return msec;
	now = Netkpnp_Now (clock).v;
	due = wake.v <= now ? 1 : (wake.v - now - 1) / 1000 + 1;	// at least 1: a wake time in the past must not spin the loop
	return due < (uint64_t)msec ? (int)due : msec;
}

qboolean Netkpnp_Addr (netadr_t a, kpnp_addr *out)
{
	memset (out, 0, sizeof(*out));
	out->size = sizeof(*out);
	if (a.type == NA_IP)
	{
		out->family = KPNP_AF_IPV4;
		memcpy (out->ip, a.ip, 4);
	}
	else if (a.type == NA_LOOPBACK)
		out->family = KPNP_AF_LOCAL;
	else
		return false;
	out->port = a.port;
	return true;
}

void Netkpnp_NetAdr (const kpnp_addr *a, netadr_t *out)
{
	memset (out, 0, sizeof(*out));
	out->type = a->family == KPNP_AF_LOCAL ? NA_LOOPBACK : NA_IP;
	memcpy (out->ip, a->ip, 4);
	out->port = a->port;
}

void Netkpnp_Send (netsrc_t sock, const void *data, size_t len, netadr_t to)
{
	NET_SendPacket (sock, (int)len, (void *)data, to);		// (it only reads data)
}

// a diagnostic code's name without its KPNP_DIAG_ prefix, *n bytes long; NULL for a code the library does not know
static const char *Netkpnp_DiagName (uint32_t diag, int *n)
{
	static const char		prefix[] = "KPNP_DIAG_";
	const kpnp_diag_info	*info = kpnp_diag_info_of (diag);
	const char				*name;

	if (!info)
		return NULL;
	name = (const char *)info->name.p;
	*n = (int)info->name.n;
	if (*n > (int)sizeof(prefix) - 1 && !memcmp (name, prefix, sizeof(prefix) - 1))
	{
		name += sizeof(prefix) - 1;
		*n -= (int)sizeof(prefix) - 1;
	}
	return name;
}

void Netkpnp_DiagText (const kpnp_conn_summary *sum, char *out, int size)
{
	size_t		d;
	int			len = 0, n;
	const char	*name;

	out[0] = 0;
	for (d = 1; d < sum->diag_code_count && len < size - 1; d++)
	{
		if (!sum->diag_counts[d])
			continue;
		name = Netkpnp_DiagName ((uint32_t)d, &n);
		if (!name)
			continue;
		Com_sprintf (out + len, size - len, "%s%.*s=%llu", len ? "," : "", n, name,
			(unsigned long long)sum->diag_counts[d]);
		len = (int)strlen (out);
	}
}

/*
==============================================================================

THE LOG EVENTS BOTH SIDES WRITE

==============================================================================
*/

// the close reasons and causes by name (5.6; kpnp/types.h, kpnp/kpnp.h), each at its number
static const char *const	netkpnp_reasons[] = {"finished", "protocol", "limits", "extension", "removed", "file",
	"restart", "cannot_hold"};
static const char *const	netkpnp_causes[] = {NULL, "peer", "caller", "protocol", "timeout", "cannot_hold", "file",
	"fault"};

// value by its name in names, or its number for one with no name there
static void Netkpnp_Name (const char *const *names, size_t count, uint64_t value, char *out, int size)
{
	if (value < count && names[value])
		Com_sprintf (out, size, "%s", names[value]);
	else
		Com_sprintf (out, size, "%llu", (unsigned long long)value);
}

// the bytes after KP_HUD_DRAFT1 in this engine's client's HELLO: its room as five varints (game/kp_hud.h)
static kpnp_span Netkpnp_HudOffer (void)
{
	static const hudroom_t	room = HUD_CLIENT_ROOM;
	const uint32_t			field[] = {room.kinds, room.sources, room.elements, room.slots, room.text};
	static uint8_t			bytes[sizeof(field) / sizeof(field[0]) * 10];	// (a varint takes at most ten bytes)
	size_t					i, n, at = 0;

	for (i = 0; i < sizeof(field) / sizeof(field[0]); i++)
	{
		if (kpnp_varint_encode (field[i], kpnp_mspan_of (bytes + at, sizeof(bytes) - at), &n) != KPNP_OK)
			return kpnp_span_of (NULL, 0);
		at += n;
	}
	return kpnp_span_of (bytes, at);
}

const kpnp_ext_offer *Netkpnp_Extensions (int offers, size_t *count)
{
	// each row is offered when every flag it needs is set, in the rows' order. No extension needs a block of numbers,
	// and only the client's HUD offer has bytes after its name. The two HUD rows offer the same name, with and without
	// those bytes: a caller sets NETKPNP_OFFER_HUD_CLIENT or NETKPNP_OFFER_HUD_SERVER, never both
	static const struct
	{
		int				needs;
		kpnp_ext_offer	offer;
	} rows[] =
	{
		{ 0, { sizeof(kpnp_ext_offer), 0, NETKPNP_EXT_MOVE_WIDE, { NULL, 0 } } },
		{ NETKPNP_OFFER_MOVECODE, { sizeof(kpnp_ext_offer), 0, NETKPNP_EXT_MOVECODE, { NULL, 0 } } },
		{ NETKPNP_OFFER_MOVECODE | NETKPNP_OFFER_MOVE_MODES,
			{ sizeof(kpnp_ext_offer), 0, NETKPNP_EXT_MOVE_MODES, { NULL, 0 } } },
		{ NETKPNP_OFFER_MOVECODE | NETKPNP_OFFER_MOVE_ORIENTED,
			{ sizeof(kpnp_ext_offer), 0, NETKPNP_EXT_MOVE_ORIENTED, { NULL, 0 } } },
		{ NETKPNP_OFFER_MOVECODE | NETKPNP_OFFER_MOVE_SPHERE,
			{ sizeof(kpnp_ext_offer), 0, NETKPNP_EXT_MOVE_SPHERE, { NULL, 0 } } },
		{ NETKPNP_OFFER_HUD_CLIENT, { sizeof(kpnp_ext_offer), 0, KP_HUD_DRAFT1, { NULL, 0 } } },
		{ NETKPNP_OFFER_HUD_SERVER, { sizeof(kpnp_ext_offer), 0, KP_HUD_DRAFT1, { NULL, 0 } } }
	};
	static kpnp_ext_offer	list[sizeof(rows) / sizeof(rows[0])];
	size_t					i;

	*count = 0;
	for (i = 0; i < sizeof(rows) / sizeof(rows[0]); i++)
		if ((offers & rows[i].needs) == rows[i].needs)
		{
			list[*count] = rows[i].offer;
			if (rows[i].needs == NETKPNP_OFFER_HUD_CLIENT)
				list[*count].bytes = Netkpnp_HudOffer ();
			(*count)++;
		}
	return list;
}

// the peer's HELLO entry for the extension name, or NULL; an extension the HELLO names is active on the connection
static const kpnp_ext_info *Netkpnp_FindExtension (const kpnp_ev_hello *hello, const char *name)
{
	size_t	i;

	for (i = 0; i < hello->ext_count; i++)
	{
		const kpnp_ext_info	*e = kpnp_strided_at (hello->ext, i);

		if (!strcmp (e->name.text, name))
			return e;
	}
	return NULL;
}

qboolean Netkpnp_HasExtension (const kpnp_ev_hello *hello, const char *name)
{
	return Netkpnp_FindExtension (hello, name) != NULL;
}

qboolean Netkpnp_HudRoom (const kpnp_ev_hello *hello, hudroom_t *room)
{
	const kpnp_ext_info	*e = Netkpnp_FindExtension (hello, KP_HUD_DRAFT1);
	hudroom_t			offer;
	uint32_t			*field[] = {&offer.kinds, &offer.sources, &offer.elements, &offer.slots, &offer.text};
	kpnp_span			in;
	uint64_t			v;
	size_t				i, used;

	memset (room, 0, sizeof(*room));
	if (!e)
		return false;
	in = e->bytes;
	for (i = 0; i < sizeof(field) / sizeof(field[0]); i++)
	{
		if (kpnp_varint_decode (in, &v, &used) != KPNP_OK || v > UINT32_MAX)
			return false;
		*field[i] = (uint32_t)v;
		in.p += used;
		in.n -= used;
	}
	*room = offer;		// (bytes after the fifth varint are not read)
	return true;
}

// the names of the extensions, comma-separated; what does not fit is left out
static void Netkpnp_ExtNames (const kpnp_ext_info *ext, size_t count, char *out, int size)
{
	size_t	i;
	int		len = 0;

	out[0] = 0;
	for (i = 0; i < count; i++)
	{
		const kpnp_ext_info	*e = kpnp_strided_at (ext, i);

		if (len + e->name.len + 2 > size)
			break;
		Com_sprintf (out + len, size - len, "%s%s", len ? "," : "", e->name.text);
		len = (int)strlen (out);
	}
}

void Netkpnp_HelloText (const kpnp_ev_hello *hello, const kpnp_limits *client, char *out, int size)
{
	const kpnp_limits	*peer = hello->limits;
	char				software[KPNP_SOFTWARE_MAX + 1], ext[256];
	size_t				n = hello->software.n < sizeof(software) ? hello->software.n : sizeof(software) - 1;

	if (n)
		memcpy (software, hello->software.p, n);
	software[n] = 0;
	Netkpnp_ExtNames (hello->ext, hello->ext_count, ext, sizeof(ext));
	Com_sprintf (out, size, "mtu=%u rate=%llu window=%llu max_message=%llu ack_delay_ms=%llu max_entities=%u "
		"max_classes=%u max_tables=%u max_table_entries=%u max_table_bytes=%llu max_manifest=%llu history=%u max_parts=%u "
		"snap_usec=%llu software=%s ext=%s", peer->mtu, (unsigned long long)peer->rate.v, (unsigned long long)peer->window,
		(unsigned long long)peer->max_message, (unsigned long long)(peer->ack_delay.v / 1000), client->max_entities,
		client->max_classes, client->max_tables, client->max_table_entries, (unsigned long long)client->max_table_bytes,
		(unsigned long long)client->max_manifest, client->history, client->max_parts,
		(unsigned long long)client->snap_interval.v, KPLog_Q (software), KPLog_Q (ext));
}

void Netkpnp_EndText (const kpnp_ev_closed *closed, char *out, int size)
{
	char	reason[24], cause[24];

	if (!closed)
	{
		Com_sprintf (out, size, "reason=- cause=- by_peer=0");
		return;
	}
	Netkpnp_Name (netkpnp_reasons, sizeof(netkpnp_reasons) / sizeof(netkpnp_reasons[0]), closed->reason.v, reason,
		sizeof(reason));
	Netkpnp_Name (netkpnp_causes, sizeof(netkpnp_causes) / sizeof(netkpnp_causes[0]), closed->cause, cause,
		sizeof(cause));
	Com_sprintf (out, size, "reason=%s cause=%s by_peer=%u", reason, cause, closed->by_peer);
}

void Netkpnp_CountsText (const kpnp_conn_summary *sum, const msgk_level_log_t *level, const msgk_counts_t *n, char *out,
	int size)
{
	const kpnp_conn_stats	*st = sum->stats;

	Com_sprintf (out, size, "map=%s seconds=%.1f bytes_sent=%llu bytes_received=%llu commands=%llu applied=%llu "
		"units=%llu sound_events=%llu game_sounds=%llu game_sounds_unsent=%llu table_sets=%llu "
		"paced_ms=%llu window_stalled_ms=%llu signon_ignored=%llu snaps_gone=%llu rows_read=%llu read_us=%llu "
		"hud_records=%llu hud_unsent=%llu stepbacks=%llu gaps=%llu cut_entities=%llu",
		KPLog_Q (level->map[0] ? level->map : "-"), st->age.v / 1000000.0, (unsigned long long)st->bytes_sent,
		(unsigned long long)st->bytes_received, (unsigned long long)n->commands, (unsigned long long)n->applied,
		(unsigned long long)n->units, (unsigned long long)n->sound_events, (unsigned long long)n->game_sounds,
		(unsigned long long)n->game_sounds_unsent, (unsigned long long)n->table_sets,
		(unsigned long long)(st->paced.v / 1000), (unsigned long long)(st->window_stalled.v / 1000),
		(unsigned long long)n->signon_ignored, (unsigned long long)n->snaps_gone, (unsigned long long)n->rows_read,
		(unsigned long long)n->read_us, (unsigned long long)n->hud_records, (unsigned long long)n->hud_unsent,
		(unsigned long long)n->stepbacks, (unsigned long long)n->gaps,
		(unsigned long long)n->cut_entities);
}

int Netkpnp_Ms (double from, double to)
{
	return to ? (int)((to - from) * 1000.0 + 0.5) : -1;
}

// the last step of a sign-on reached
static const char *Netkpnp_Reached (const msgk_level_log_t *level)
{
	if (level->t_snapshot)
		return "snapshot";
	if (level->t_enter)
		return "enter";
	return level->t_ready ? "ready" : "level";
}

void Netkpnp_LogLevel (uint32_t conn, const char *peer_key, const char *peer, msgk_level_log_t *level)
{
	if (!level->t_level || level->logged)
		return;
	level->logged = true;
	KPLOG (LA_NET, LL_INFO, "kpnp.level", "conn=%08x %s=%s serial=%llu map=%s tick_ms=%d classes=%d tables=%d entries=%d "
		"baselines=%d ready_ms=%d enter_ms=%d snapshot_ms=%d reached=%s", conn, peer_key, KPLog_Q (peer),
		(unsigned long long)level->serial, KPLog_Q (level->map), level->tick_ms, level->classes, level->tables,
		level->entries, level->baselines, Netkpnp_Ms (level->t_level, level->t_ready),
		Netkpnp_Ms (level->t_level, level->t_enter), Netkpnp_Ms (level->t_level, level->t_snapshot),
		Netkpnp_Reached (level));
}

void Netkpnp_LogDiag (uint32_t conn, const kpnp_ev_diag *diag)
{
	char		text[256];
	size_t		len;
	const char	*name;
	int			n = 1;

	if (!KPLOG_ON (LA_NET, LL_DEBUG))
		return;
	name = Netkpnp_DiagName (diag->diag, &n);
	len = diag->text.n < sizeof(text) ? diag->text.n : sizeof(text) - 1;
	if (len)
		memcpy (text, diag->text.p, len);
	text[len] = 0;
	KPLOG (LA_NET, LL_DEBUG, "kpnp.diag", "conn=%08x diag=%.*s msg_type=%lld text=%s", conn, name ? n : 1,
		name ? name : "-", diag->has_msg_type ? (long long)diag->msg_type.v : -1LL, KPLog_Q (text));
}
