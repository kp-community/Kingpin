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
sv_kpnp.c: the server's side of KPNP, the Kingpin Network Protocol (KP-RFC 0003), through libkpnp. A KPNP client takes a
client slot as a protocol 32 client does and passes the same tests to get it; its datagrams go to the library, which the
server feeds with what arrives and polls for what to send. The slot's netchan is set up but never sent. Every game with
a local client has a server object, and its player plays over KPNP through the in-memory loopback (KP-RFC 0003 4.8)
unless the library refuses a level (SVK_LevelRefused). sv_kpnp decides only for other machines: with it 0 (the
default) their datagrams never reach the library, and a dedicated server has no object; with it 1 a protocol 32 client
gets the same bytes as before, and the server information gains the key "kpnp".
A client that enters the level is spawned as a protocol 32 client is; its input rows and console commands run as
protocol 32's do, and what the game sends it goes to the library as events and game bytes (SV_ClientUnit). Each frame
the server stores the world as a tick and sends every client its snapshot (sv_kpnpsnap.c). A new level is sent on the
same connections. A map protocol 32 clients can't play is played over KPNP only (and by the local client): a connect
request without a connect word the library can accept is refused by the library before it takes a slot.
sv_kpnp_null.c stands in for this file in a build without libkpnp.
*/
#include "sv_kpnp.h"
#include "sv_lagcore.h"
#include "../qcommon/msg_tent.h"
#include "../qcommon/movecode.h"
#include "../qcommon/movelevel.h"
#include "../qcommon/kpmovecode.h"
#include "../qcommon/sha256.h"
#include "kpnp/codec/negotiate.h"

#define	SVK_HELLO_MS		10000				// an accepted client whose HELLO has not arrived by then is closed
#define	SVK_FILE_ROUNDS		8					// polls in one pass of the main loop while each gets bytes of a file asked for
#define	SVK_CLOSING_MAX	(MAX_CLIENTS * 2)	// connections the server closed that still have CLOSE datagrams to send
#define	SVK_DUE_MAX		(MAX_CLIENTS * 2)	// connections the library holds: max_connections + max_pending (SV_KpnpStart)
#define	SVK_MANIFEST_MAX	1048576				// the bytes of a level's file list in its bodies (max_manifest, 4.5)
#define	SVK_FILES_MAX		4096				// the entries of a level's file list
#define	SVK_RATE_MIN		2500				// the least rate a peer reads (KP-RFC 0003 4.5): a lower one is read as this
#define	SVK_CAP_MS			1000				// sv_maxrate judges a second of sends, and gives an interval of at most that
#define	SVK_HELD_HEAD		3					// a held unit's kind and its length (two bytes, low first) before its bytes
// what the counts of the list's bodies take (12.1): a body but the last holds more than KPNP_MAX_MESSAGE_MIN / 2 bytes of
// entries, and fewer than 2^21 of them (a count of 3 bytes)
#define	SVK_COUNTS_MAX		(3 * (SVK_MANIFEST_MAX / (KPNP_MAX_MESSAGE_MIN / 2) + 1))
#define	SVK_ITEMS_MAX		(4 * MAX_MSGLEN)	// a unit's GAMEDATA items: an item takes at most three times its bytes

_Static_assert (MAX_QPATH <= KPNP_PATH_MAX, "a path of the file list fits a manifest path");
_Static_assert (sizeof(kpnp_sha256) == sizeof(fs_hash_t), "a manifest entry's hash is the file's SHA-256");

static cvar_t		*sv_kpnp;
static kpnp_server	*svk;						// NULL: KPNP off
static qboolean		svk_remote;					// other machines may join over KPNP: sv_kpnp 1 on a multiplayer server
												// (else svk serves only the local client)
static qboolean		svk_level;					// the object holds a declared level
static int			svk_declared_lev;			// sv.lev of the level last declared: 0 before the first
static msgk_level_log_t	svk_decl;				// the level and what it has declared: each connection's kpnp.level copies it
static netkpnp_clock_t	svk_clock;
static unsigned		svk_levels;					// the levels begun since the server was set up (the library's serial)
static int			svk_drain_max;				// the most events one drain of the library's ring took since the last kpnp.server line
static uint64_t		svk_ended_dropped;			// events_dropped of the connections that ended since the server was set up
static uint64_t		svk_maxrate;				// sv_maxrate: above 0, the cap on what a remote client is sent (SV_KpnpMaxRate)

typedef struct
{
	kpnp_conn_id	id;
	char			name[32];		// its client's, for the connection's log events
	client_kpnp_t	kpnp;			// its slot's state when it was closed, for the same
	movewatch_totals_t	move;		// its player's stuck totals when it was closed
} svk_closing_t;
static svk_closing_t	closing[SVK_CLOSING_MAX];	// closed by the server, polled until their ending event
static int			num_closing;

static sv_file_t			svk_files[SVK_FILES_MAX];		// the level's file list (SV_FilesBuild)
static kpnp_manifest_entry	svk_entries[SVK_FILES_MAX];		// what of it the level declares, in the library's numbering
static int					svk_entry_file[SVK_FILES_MAX];	// the index in svk_files of each
static int					svk_num_entries;
static int					svk_code_entry = -1;	// the entry of the server's movement module after them; -1: none
static qboolean				svk_file_given;		// a need of a file's bytes was answered with bytes since this was cleared

/*
==============================================================================

CONNECTIONS

==============================================================================
*/

static kpnp_conn_id SVK_Id (const client_t *cl)
{
	return kpnp_conn_id_of (cl->kpnp.id);
}

// the slot that holds a connection, or NULL
static client_t *SVK_Slot (kpnp_conn_id c)
{
	int		i;

	if (!c.v)
		return NULL;
	for (i = 0; i < maxclients->value; i++)
		if (svs.clients[i].kpnp.id == c.v)
			return &svs.clients[i];
	return NULL;
}

static void SVK_FileRetry (client_t *cl);

// sends a connection's datagrams, and then a failure of a file that did not fit before; a slot follows its client's
// address and port
static void SVK_Poll (kpnp_conn_id c, client_t *cl, kpnp_time_us now)
{
	static byte		buf[KPNP_MTU_MAX];
	kpnp_outgoing	out;
	kpnp_addr		to;
	netadr_t		adr;

	for (;;)
	{
		memset (&out, 0, sizeof(out));
		out.size = sizeof(out);
		out.buf.p = buf;
		out.buf.n = sizeof(buf);
		memset (&to, 0, sizeof(to));
		to.size = sizeof(to);
		if (kpnp_server_poll (svk, c, now, &out, &to) != KPNP_OK)
			break;
		Netkpnp_NetAdr (&to, &adr);
		if (cl)
			cl->netchan.remote_address = adr;
		Netkpnp_Send (NS_SERVER, buf, out.len, adr);
	}
	SVK_FileRetry (cl);
}

// remembers a connection the server closed, with its client's name, state and stuck totals (move; NULL: none)
static void SVK_Closing (kpnp_conn_id c, const char *name, const client_kpnp_t *k, const movewatch_totals_t *move)
{
	if (num_closing >= SVK_CLOSING_MAX)
		return;		// (a full list only stops the CLOSE copies of that connection, and leaves its events without its state)
	closing[num_closing].id = c;
	Com_sprintf (closing[num_closing].name, sizeof(closing[num_closing].name), "%s", name);
	closing[num_closing].kpnp = *k;
	memset (&closing[num_closing].move, 0, sizeof(closing[num_closing].move));
	if (move)
		closing[num_closing].move = *move;
	num_closing++;
}

// a connection's state, client name and stuck totals, from its slot or the closing list; NULL, "-" and NULL when it
// is in neither
static client_kpnp_t *SVK_State (kpnp_conn_id c, const char **name, const movewatch_totals_t **move)
{
	client_t	*cl = SVK_Slot (c);
	int			i;

	*name = "-";
	*move = NULL;
	if (cl)
	{
		*name = cl->name;
		*move = &cl->movewatch.total;
		return &cl->kpnp;
	}
	for (i = 0; i < num_closing; i++)
		if (closing[i].id.v == c.v)
		{
			*name = closing[i].name;
			*move = &closing[i].move;
			return &closing[i].kpnp;
		}
	return NULL;
}

static void SVK_Closed (kpnp_conn_id c)
{
	int		i;

	for (i = 0; i < num_closing; i++)
		if (closing[i].id.v == c.v)
		{
			closing[i] = closing[--num_closing];
			return;
		}
}

// closes a slot's connection; it is polled until its CLOSE datagrams are out. A connection the library has ended (or
// one closed already) refuses the close (KPNP_E_CLOSED), and nothing is left to send.
static void SVK_Close (client_t *cl, uint64_t reason, const char *text)
{
	if (kpnp_server_close (svk, SVK_Id (cl), kpnp_close_reason_of (reason), text) == KPNP_OK)
		SVK_Closing (SVK_Id (cl), cl->name, &cl->kpnp, &cl->movewatch.total);
}

// closes the client's connection with reason and clears the slot's KPNP state
static void SVK_CloseSlot (client_t *cl, uint64_t reason)
{
	SVK_Close (cl, reason, "");
	memset (&cl->kpnp, 0, sizeof(cl->kpnp));
}

// the level a client was sent, for its kpnp.level event: queued whole, with READY
static void SVK_LevelSent (client_t *cl)
{
	kpnp_conn_stats	st;

	memset (&st, 0, sizeof(st));
	st.size = sizeof(st);
	kpnp_server_conn_stats (svk, SVK_Id (cl), &st);
	cl->kpnp.level = svk_decl;
	cl->kpnp.level.serial = st.level.v;
	cl->kpnp.level.t_level = cl->kpnp.level.t_ready = KPLog_Time ();
}

// a unit to the library as game bytes of a kind (KPNP_GB_*): protocol 32 messages, or their GAMEDATA items; a reliable
// one that did not fit costs the client its place, as an overflowed reliable message does in protocol 32 (the drop
// waits for SV_KpnpSend: this runs inside game calls), and any other the library did not take is dropped
static void SVK_GameBytes (client_t *cl, uint32_t kind, const byte *data, int size, qboolean reliable)
{
	kpnp_game_bytes	g;
	kpnp_result		r;

	memset (&g, 0, sizeof(g));
	g.size = sizeof(g);
	g.kind = kind;
	g.unit = kpnp_span_of (data, (size_t)size);
	g.reliable = reliable;
	r = kpnp_server_game_bytes (svk, SVK_Id (cl), &g);
	if (r == KPNP_OK)
		cl->kpnp.counts.units++;
	else if (reliable && (r == KPNP_E_BUFFER || r == KPNP_E_LIMIT))
		cl->kpnp.overflowed = true;
}

// sends a sound event; true when the library took it. A reliable one it cannot take costs the client its place, as
// game bytes do
static qboolean SVK_Sound (client_t *cl, const msgk_sound_t *sound, qboolean reliable)
{
	kpnp_event_out	ev;

	memset (&ev, 0, sizeof(ev));
	ev.size = sizeof(ev);
	ev.cls = kpnp_class_id_of (MSGK_SOUND);
	ev.tick = kpnp_tick_of ((uint64_t)sv.framenum);
	ev.row = sound;
	ev.reliable = reliable;
	switch (kpnp_server_send_event (svk, SVK_Id (cl), &ev))
	{
	case KPNP_OK:
		cl->kpnp.counts.sound_events++;
		return true;
	case KPNP_E_BUFFER:
	case KPNP_E_LIMIT:
		if (reliable)
			cl->kpnp.overflowed = true;
		return false;
	default:
		return false;
	}
}

// sets msg up to read a unit as a client reads it: from its bytes, or, for a GAMEDATA unit, from its items
static void SVK_UnitReader (sizebuf_t *msg, uint32_t kind, const byte *data, int size)
{
	SZ_Init (msg, (byte *)data, size);		// read, never written
	msg->cursize = size;
	msg->item = kind == KPNP_GB_GAMEDATA ? MSG_KpnpGameDataItem : NULL;
}

// a game's own sound message, its number already read, sent as a sound event like the engine's own sounds. KPNP
// carries no svc_sound unit, so a unit that is not exactly one sound message, names an entity of MAX_EDICTS or
// more, or is refused by the library is counted and not sent
static void SVK_SoundUnit (client_t *cl, sizebuf_t *msg, qboolean reliable)
{
	msgk_sound_t	s;

	if (MSG_ReadSound (msg, &s) && msg->readcount == msg->cursize && s.entity < MAX_EDICTS
		&& SVK_Sound (cl, &s, reliable))
		cl->kpnp.counts.game_sounds++;
	else
		cl->kpnp.counts.game_sounds_unsent++;
}

// a game unit for a client whose level is sent, by its first message: a sound as an event, any other as game bytes
static void SVK_Unit (client_t *cl, uint32_t kind, const byte *data, int size, qboolean reliable)
{
	sizebuf_t	msg;

	SVK_UnitReader (&msg, kind, data, size);
	if (MSG_ReadByte (&msg) == svc_sound)
		SVK_SoundUnit (cl, &msg, reliable);
	else
		SVK_GameBytes (cl, kind, data, size, reliable);
}

// a unit for a client whose level is due: the library takes nothing for it until the level is sent, so a reliable unit
// of game bytes waits in the slot's protocol 32 buffer, which KPNP does not use, and follows the level's READY as a
// unit of its own (the library judges each unit by its first byte), as it reaches a protocol 32 client that is still
// loading; an unreliable unit is dropped, as for such a client. It is held as a record: its kind, its length (two
// bytes, low first), then its bytes (GAMEDATA items made when it was written, as its log is emptied after the call). A
// unit that does not fit beside what is held (a GAMEDATA unit can be larger than the whole buffer) is not written: the
// client loses its place, as an overflowed reliable message costs it in protocol 32, so the buffer only ever holds
// whole records
static void SVK_Hold (client_t *cl, uint32_t kind, const byte *data, int size, qboolean reliable)
{
	sizebuf_t	*held = &cl->netchan.message;
	byte		head[SVK_HELD_HEAD] = { (byte)kind, (byte)(size & 0xff), (byte)(size >> 8) };

	if (!reliable || cl->kpnp.overflowed)
		return;
	if (held->cursize + SVK_HELD_HEAD + size > held->maxsize)
	{
		cl->kpnp.overflowed = true;
		return;
	}
	SZ_Write (held, head, sizeof(head));
	SZ_Write (held, (void *)data, size);
}

// the units SVK_Hold kept, each sent as SVK_Unit sends it; none for a client that has lost its place (it is dropped
// at its next send)
static void SVK_SendHeld (client_t *cl)
{
	const sizebuf_t	*held = &cl->netchan.message;
	int				at, size;

	for (at = 0; !cl->kpnp.overflowed && at + SVK_HELD_HEAD <= held->cursize; at += SVK_HELD_HEAD + size)
	{
		size = held->data[at + 1] | held->data[at + 2] << 8;
		if (at + SVK_HELD_HEAD + size > held->cursize)
			break;		// (never: SVK_Hold writes whole records)
		SVK_Unit (cl, held->data[at], held->data + at + SVK_HELD_HEAD, size, true);
	}
	SZ_Clear (&cl->netchan.message);
}

// on a wide level a connection whose HELLO did not offer the extension is closed before its LEVEL is sent (KP-RFC 0003
// 4.7) and its slot let go; true when it was
static qboolean SVK_CloseWithoutWide (client_t *cl)
{
	if (!SV_LevelWide () || cl->kpnp.wide)
		return false;
	SVK_Close (cl, KPNP_CLOSE_EXTENSION, "this level needs " NETKPNP_EXT_MOVE_WIDE);
	SV_DropClient (cl);
	return true;
}

// sends the level to a client that has said hello, then what was held while it was due; one that cannot be sent the
// level is dropped
static void SVK_SendLevel (client_t *cl)
{
	kpnp_result	r;

	if (SVK_CloseWithoutWide (cl))
		return;
	r = kpnp_server_level (svk, SVK_Id (cl), kpnp_entity_of ((uint32_t)(cl - svs.clients) + 1));
	cl->kpnp.level_due = r == KPNP_E_BUFFER;
	if (r == KPNP_OK)
	{
		SVK_SendHeld (cl);
		SVK_LevelSent (cl);
	}
	if (r == KPNP_OK || r == KPNP_E_BUFFER || r == KPNP_E_CLOSED)
		return;		// (closed: its CLOSED event follows)
	Com_DPrintf ("KPNP: the level cannot be sent to %s (%d)\n", cl->name, r);
	SV_DropClient (cl);
}

/*
==============================================================================

THE RATE

The library paces what it sends a client to the rate the client states (KP-RFC 0003 5.5). sv_maxrate caps a remote
client through the interval the server sends it snapshots at (4.6), as protocol 32's cap drops frames: each second of
server frames the bytes the library sent the client are judged against the cap. Over it, the interval grows at once
in proportion; one tick shorter would have kept within it, the interval shrinks by a tick. It stays between the
client's own interval (at least SV_BASE_MSEC while its rate or the cap is below SV_FAST_RATE, as for protocol 32) and
a second. Reliable units and files are never held back. A client over the loopback is not capped, as the library does
not pace it either (4.8). A client sv_maxrate never held keeps the interval it asks for: the server sets none.

==============================================================================
*/

// microseconds in whole ticks of the server's frame, rounded up, one at least
static uint32_t SVK_Ticks (uint64_t usec)
{
	const uint64_t	tick = (uint64_t)svs.frame_msec * 1000;
	const uint64_t	n = (usec + tick - 1) / tick;

	return n ? (uint32_t)n : 1;
}

// ticks of the server's frame in microseconds
static uint64_t SVK_Usec (uint32_t ticks)
{
	return (uint64_t)ticks * svs.frame_msec * 1000;
}

// the cap that holds a client: 0 for none, and for a client over the loopback
static uint64_t SVK_Cap (const client_t *cl)
{
	return cl->netchan.remote_address.type == NA_LOOPBACK ? 0 : svk_maxrate;
}

uint64_t SV_KpnpRate (const client_t *cl)
{
	const uint64_t	cap = SVK_Cap (cl);

	return cap && cap < cl->kpnp.rate_stated ? cap : cl->kpnp.rate_stated;
}

// the interval a client is sent its snapshots at now, in ticks
static uint32_t SVK_Interval (const client_t *cl)
{
	return cl->kpnp.snap_want ? cl->kpnp.snap_want : SVK_Ticks (cl->kpnp.snap_own);
}

// gives the library the interval sv_maxrate wants for a client when it was not given yet; one it cannot take now (no
// level sent yet, or no room for its PARAM) is given from SV_KpnpFrame, and one it refuses otherwise is not given again
static void SVK_SendInterval (client_t *cl)
{
	kpnp_param_change	p;
	kpnp_result			r;

	if (cl->kpnp.snap_want == cl->kpnp.snap_set || cl->kpnp.level_due)
		return;
	memset (&p, 0, sizeof(p));
	p.size = sizeof(p);
	p.has_snap_interval = 1;
	p.snap_interval = kpnp_dur_of (SVK_Usec (cl->kpnp.snap_want));
	r = kpnp_server_param (svk, SVK_Id (cl), &p);
	if (r == KPNP_E_STATE || r == KPNP_E_BUFFER)
		return;
	if (r != KPNP_OK)
		Com_DPrintf ("KPNP: the snapshot interval of %s was refused (%d)\n", cl->name, r);
	cl->kpnp.snap_set = cl->kpnp.snap_want;
}

// sets a client's interval to ticks, kept between the bounds the cap gives (THE RATE above); with no cap, its own
// interval once the server has set one, as the library then no longer follows the client's. Its kpnp.snap_cap event
// when that changes, with the bytes of the second that changed it (0 for a change of the cap or of the client's PARAM)
static void SVK_CapInterval (client_t *cl, uint64_t ticks, uint64_t sent)
{
	const uint64_t	cap = SVK_Cap (cl);
	const uint64_t	rate = SV_KpnpRate (cl);
	const uint32_t	base = SVK_Ticks (SV_BASE_MSEC * 1000);		// 10 snapshots a second
	uint32_t		lo = SVK_Ticks (cl->kpnp.snap_own), hi;

	if (!cap)
	{
		if (!cl->kpnp.snap_want)
			return;
		ticks = lo;
	}
	else
	{
		if (rate < SV_FAST_RATE && lo < base)
			lo = base;
		hi = SVK_Ticks (SVK_CAP_MS * 1000);		// (at least lo: a client asks for a second at most, 4.5)
		ticks = ticks < lo ? lo : ticks > hi ? hi : ticks;
	}
	if (ticks == SVK_Interval (cl))
		return;
	cl->kpnp.snap_want = (uint32_t)ticks;
	if (cap && cl->kpnp.snap_most < cl->kpnp.snap_want)
		cl->kpnp.snap_most = cl->kpnp.snap_want;
	KPLOG (LA_NET, LL_INFO, "kpnp.snap_cap", "conn=%08x client=%s stated=%llu cap=%llu sent=%llu interval_us=%llu "
		"own_us=%llu", cl->kpnp.id, KPLog_Q (cl->name), (unsigned long long)cl->kpnp.rate_stated,
		(unsigned long long)cap, (unsigned long long)sent, (unsigned long long)SVK_Usec (cl->kpnp.snap_want),
		(unsigned long long)cl->kpnp.snap_own);
	SVK_SendInterval (cl);
}

// a second of a client's sends begins now: what it was sent before is not judged
static void SVK_WindowStart (client_t *cl)
{
	kpnp_conn_stats	st;

	memset (&st, 0, sizeof(st));
	st.size = sizeof(st);
	if (kpnp_server_conn_stats (svk, SVK_Id (cl), &st) != KPNP_OK)
		return;
	cl->kpnp.window_frame = sv.framenum;
	cl->kpnp.window_bytes = st.bytes_sent;
	cl->kpnp.window_snaps = st.snaps_sent;
}

// at the end of each second of server frames of a client in the level: under a cap, the bytes the library sent it in
// that second set its interval (THE RATE above). A second with no snapshot, or sent while the library has not yet
// taken a new interval, is not judged
static void SVK_CapWindow (client_t *cl)
{
	kpnp_conn_stats	st;
	uint64_t		sent, ticks, cap;

	if (sv.framenum - cl->kpnp.window_frame < (int)SVK_Ticks (SVK_CAP_MS * 1000))
		return;
	memset (&st, 0, sizeof(st));
	st.size = sizeof(st);
	if (kpnp_server_conn_stats (svk, SVK_Id (cl), &st) != KPNP_OK)
		return;
	sent = st.bytes_sent - cl->kpnp.window_bytes;
	cap = SVK_Cap (cl);
	ticks = SVK_Interval (cl);
	if (cap && st.snaps_sent != cl->kpnp.window_snaps && cl->kpnp.snap_set == cl->kpnp.snap_want)
	{
		if (sent > cap)
			ticks = (ticks * sent + cap - 1) / cap;
		else if (ticks > 1 && sent * ticks <= cap * (ticks - 1))
			ticks--;
		SVK_CapInterval (cl, ticks, sent);
	}
	SVK_WindowStart (cl);
}

// the client stated a new rate or interval
static void SVK_Param (kpnp_conn_id c, const kpnp_ev_param *param)
{
	client_t	*cl = SVK_Slot (c);

	if (!cl)
		return;
	if (param->has_rate)
		cl->kpnp.rate_stated = param->rate.v;
	if (param->has_snap_interval)
		cl->kpnp.snap_own = param->snap_interval.v;
	SVK_CapInterval (cl, SVK_Interval (cl), 0);
	if (cl->kpnp.entered)
		SVK_WindowStart (cl);
}

// a new cap applies to each client at once, from the shortest interval it gives, and to its sends from now on
void SV_KpnpMaxRate (float max)
{
	client_t	*cl;
	int			i;

	// read as 4.5 reads a rate: at least 2500, at most 4294967295
	svk_maxrate = max <= 0 ? 0 : max < SVK_RATE_MIN ? SVK_RATE_MIN : max < 4294967295.0 ? (uint64_t)max : 4294967295u;
	for (i = 0, cl = svs.clients; cl && i < maxclients->value; i++, cl++)
	{
		if (!cl->kpnp.hello)
			continue;
		SVK_CapInterval (cl, 0, 0);
		if (cl->kpnp.entered)
			SVK_WindowStart (cl);
	}
}

/*
==============================================================================

EVENTS

==============================================================================
*/

// the connection's kpnp.open event, at its client's HELLO
static void SVK_LogOpen (const client_t *cl, const kpnp_ev_hello *hello)
{
	char	text[1024];

	if (!KPLOG_ON (LA_NET, LL_INFO))
		return;
	Netkpnp_HelloText (hello, hello->limits, text, sizeof(text));
	KPLOG (LA_NET, LL_INFO, "kpnp.open", "conn=%08x slot=%d client=%s address=%s hello_ms=%d %s", cl->kpnp.id,
		(int)(cl - svs.clients), KPLog_Q (cl->name), KPLog_Q (NET_AdrToString (cl->netchan.remote_address)),
		curtime - cl->kpnp.answered, text);
}

// whether the client's HELLO lacks an extension the game's movement module needs. text gets what the client is closed
// with (4.7): the sentence of the first gate it fails, then the names of all it fails; with all four names it is 208 of
// KPNP_CLOSE_TEXT_MAX's 255 bytes. The local client runs the server's own module and needs none
static qboolean SVK_MissingExtension (const client_t *cl, const kpnp_ev_hello *hello, char *text, int size)
{
	const struct
	{
		qboolean	needed;
		const char	*name;
	} gates[] =
	{
		{ true, NETKPNP_EXT_MOVECODE },
		{ Movelevel_ServerDeclares (), NETKPNP_EXT_MOVE_MODES },
		{ Movelevel_ServerImports (KPM_IMPORT_TRACE_ORIENTED), NETKPNP_EXT_MOVE_ORIENTED },
		{ Movelevel_ServerImports (KPM_IMPORT_TRACE_SPHERE), NETKPNP_EXT_MOVE_SPHERE }
	};
	char	names[KPNP_CLOSE_TEXT_MAX + 1] = "";
	int		i, count = 0;
	size_t	n;

	if (!SV_MovementModule () || NET_IsLocalAddress (cl->netchan.remote_address))
		return false;
	for (i = 0; i < (int)(sizeof(gates) / sizeof(gates[0])); i++)
	{
		if (!gates[i].needed || Netkpnp_HasExtension (hello, gates[i].name))
			continue;
		if (!count && i == 0)
			SV_ClosedLevelText (text, size);
		else if (!count)
			snprintf (text, size, "This server's movement module needs a newer Community Kingpin client.");
		n = strlen (names);
		snprintf (names + n, sizeof(names) - n, "%s%s", count ? ", " : "", gates[i].name);
		count++;
	}
	if (count)
	{
		n = strlen (text);
		snprintf (text + n, (size_t)size - n, " (extension%s %s)", count > 1 ? "s" : "", names);
	}
	return count != 0;
}

// a client that cannot run the game's module: closed (reason 3) with the text that names what it lacks (4.7), and
// dropped
static qboolean SVK_Admitted (client_t *cl, const kpnp_ev_hello *hello)
{
	char	text[KPNP_CLOSE_TEXT_MAX + 1];

	if (!SVK_MissingExtension (cl, hello, text, sizeof(text)))
		return true;
	SVK_Close (cl, KPNP_CLOSE_EXTENSION, text);
	SV_DropClient (cl);
	return false;
}

// reads what the client's HELLO offers: wide movement and the HUD room. A malformed HUD offer counts as no offer,
// with a developer line
static void SVK_HelloExtensions (client_t *cl, const kpnp_ev_hello *hello)
{
	cl->kpnp.wide = Netkpnp_HasExtension (hello, NETKPNP_EXT_MOVE_WIDE);
	if (!Netkpnp_HudRoom (hello, &cl->kpnp.hudroom) && Netkpnp_HasExtension (hello, KP_HUD_DRAFT1))
		Com_DPrintf ("KPNP: %s's %s offer is malformed; it draws no elements\n", cl->name, KP_HUD_DRAFT1);
}

static void SVK_Connected (kpnp_conn_id c, const kpnp_ev_hello *hello)
{
	client_t	*cl = SVK_Slot (c);

	if (!cl)
		return;
	SVK_LogOpen (cl, hello);
	if (!SVK_Admitted (cl, hello))
		return;
	cl->kpnp.hello = true;
	SVK_HelloExtensions (cl, hello);
	cl->kpnp.max_entities = hello->limits->max_entities < MAX_EDICTS ? hello->limits->max_entities : MAX_EDICTS;
	cl->kpnp.rate_stated = hello->limits->rate.v;
	cl->kpnp.snap_own = hello->limits->snap_interval.v;
	if (sv.state == ss_game)
		SV_ClientEdict (cl);
	SVK_SendLevel (cl);
	if (cl->kpnp.hello)		// (not dropped)
		SVK_CapInterval (cl, SVK_Interval (cl), 0);
}

// the client is in the level: spawned as protocol 32's "begin" does. While the level is due, the connection's level is
// still the one before, and an ENTER is for that one
static void SVK_Enter (kpnp_conn_id c)
{
	client_t	*cl = SVK_Slot (c);

	if (!cl || cl->kpnp.level_due)
		return;
	if (!cl->kpnp.level.t_enter)
		cl->kpnp.level.t_enter = KPLog_Time ();
	if (cl->state != cs_connected || sv.state != ss_game)
		return;
	cl->kpnp.entered = true;
	SVK_WindowStart (cl);		// (what its level and its files took is not judged)
	SV_ClientBegin (cl);
}

// the server time in milliseconds of the snapshot the client held when it sent this INPUT, for lag compensation, or
// -1 when that snapshot is unknown, in the future, or UPDATE_BACKUP snapshot intervals old or more. A tick is one
// server frame; interval_ticks is the client's snapshot interval
static int SVK_AckedTime (const kpnp_server_event *ev, uint32_t interval_ticks)
{
	if (!ev->acked_known)
		return -1;
	return SV_LagAckedTime (ev->acked_tick.v, (uint64_t)sv.framenum, (uint64_t)UPDATE_BACKUP * interval_ticks,
		svs.frame_msec);
}

// runs one INPUT's command for its client, after telling lag compensation which snapshot the client held when it sent
// it. The library gives each command once and in order, so one that is not run is dropped for good. Its number is still
// recorded, so the next snapshot tells the client the server is past it
static void SVK_Input (const kpnp_server_event *ev)
{
	client_t	*cl = SVK_Slot (ev->conn);
	kpnp_span	row = ev->u.input.row;
	usercmd_t	cmd;

	if (!cl)
		return;
	cl->kpnp.input_applied = ev->u.input.cmd.v;
	cl->kpnp.counts.commands++;
	if (cl->state != cs_spawned || row.n != sizeof(cmd))
		return;

	memcpy (&cmd, row.p, sizeof(cmd));		// (a row is not aligned)
	sv_client = cl;
	sv_player = cl->edict;
	if (!sv_paused->value)
	{
		const uint32_t	interval_ticks = SVK_Interval (cl);
		const int		interval_msec = (int)interval_ticks * svs.frame_msec;

		SV_AntilagAck (cl->edict, SVK_AckedTime (ev, interval_ticks), interval_msec);
		SV_ClientThink (cl, &cmd);
		cl->kpnp.counts.applied++;
	}
	cl->lastcmd = cmd;
}

// the length of text up to its first byte 0xFF: the text is cut where protocol 32's reader ends a string, so no KPNP
// client gets a byte to the game that a protocol 32 client could not send
static size_t SVK_P32Length (kpnp_span text)
{
	const uint8_t	*end = text.n ? memchr (text.p, 0xff, text.n) : NULL;

	return end ? (size_t)(end - text.p) : text.n;
}

// a console command of the client's, run as protocol 32's string command is
static void SVK_Command (kpnp_conn_id c, kpnp_span text)
{
	client_t	*cl = SVK_Slot (c);
	char		s[KPNP_COMMAND_TEXT_MAX + 1];
	size_t		n = SVK_P32Length (text);

	if (!cl)
		return;
	memcpy (s, text.p, n);
	s[n] = 0;
	sv_client = cl;
	SV_ExecuteUserCommand (s);
}

// one line for every connection that ended, as the client's: how it ended (a replaced one has no reason, cause or
// text), and what the connection did; the level's line first when its sign-on did not finish
static void SVK_LogEnded (kpnp_conn_id c, const kpnp_ev_closed *closed, const kpnp_conn_summary *sum)
{
	static client_kpnp_t		none;
	static movewatch_totals_t	no_move;
	char						text[KPNP_CLOSE_TEXT_MAX + 1] = "";
	char						diag[1024], end[64], counts[512];
	const char					*name;
	const movewatch_totals_t	*move;
	client_kpnp_t				*k = SVK_State (c, &name, &move);
	msgk_counts_t				n;

	svk_ended_dropped += sum->stats->events_dropped;	// (for the kpnp.server line, whether or not this line is written)
	if (!KPLOG_ON (LA_NET, LL_INFO))
		return;
	if (!k)
		k = &none;
	if (!move)
		move = &no_move;
	Netkpnp_LogLevel (c.v, "client", name, &k->level);
	if (closed && closed->text.n && closed->text.n < sizeof(text))
	{
		memcpy (text, closed->text.p, closed->text.n);
		text[closed->text.n] = 0;
	}
	n = k->counts;
	if (k->level.t_level)
		n.table_sets = (uint64_t)(svk_decl.entries - k->level.entries);
	Netkpnp_DiagText (sum, diag, sizeof(diag));
	Netkpnp_EndText (closed, end, sizeof(end));
	Netkpnp_CountsText (sum, &k->level, &n, counts, sizeof(counts));
	KPLOG (LA_NET, LL_INFO, "kpnp.closed", "conn=%08x client=%s %s replaced=%d text=%s snaps_sent=%llu snaps_dropped=%llu "
		"cap_interval_us=%llu events_dropped=%llu direct_dropped=%llu datagrams_sent=%llu datagrams_received=%llu "
		"rtt_smoothed_us=%llu close_diag=%u diag=%s %s send_ms=%.2f move_stuck=%d move_stuck_ms=%d move_held=%d", c.v,
		KPLog_Q (name), end, !closed, KPLog_Q (text),
		(unsigned long long)sum->stats->snaps_sent, (unsigned long long)sum->stats->snaps_dropped,
		(unsigned long long)SVK_Usec (k->snap_most),
		(unsigned long long)sum->stats->events_dropped, (unsigned long long)sum->stats->direct_dropped,
		(unsigned long long)sum->stats->datagrams_sent, (unsigned long long)sum->stats->datagrams_received,
		(unsigned long long)sum->stats->rtt_smoothed.v, sum->close_diag, KPLog_Q (diag), counts, k->send_s * 1000.0,
		move->episodes, move->msec, move->held);
}

// the library ended a connection (CLOSED, or REPLACED by a new request from its address: closed is NULL)
static void SVK_Ended (kpnp_conn_id c, const kpnp_ev_closed *closed, const kpnp_conn_summary *sum)
{
	client_t	*cl = SVK_Slot (c);
	qboolean	timed_out = closed && closed->cause == KPNP_CAUSE_TIMEOUT;

	// (before the drop: its close ends the summary's pointers)
	SVK_LogEnded (c, closed, sum);
	if (!cl)
	{
		SVK_Closed (c);
		return;
	}
	if (timed_out)
		SV_BroadcastPrintf (PRINT_HIGH, "%s timed out\n", cl->name);
	SV_DropClient (cl);		// (its close of the identifier is refused: the connection has ended)
}

static void SVK_Userinfo (kpnp_conn_id c, kpnp_span text)
{
	client_t	*cl = SVK_Slot (c);

	if (cl)
		SV_SetUserinfo (cl, (const char *)text.p, SVK_P32Length (text));
}

/*
==============================================================================

THE LEVEL'S FILES (12.1, 12.3)

==============================================================================
*/

// the file a slot's download buffer held for an entry is freed
static void SVK_FileFree (client_t *cl)
{
	SV_FreeDownload (cl);
	cl->kpnp.file_loaded = false;
}

// tells the client the entry's file cannot be sent; when that does not fit now, again after the next poll
static void SVK_FileFail (client_t *cl, unsigned entry)
{
	kpnp_file_ref	ref;

	memset (&ref, 0, sizeof(ref));
	ref.size = sizeof(ref);
	ref.entry = kpnp_entry_ix_of (entry);
	ref.serial = kpnp_level_serial_of (cl->kpnp.level.serial);
	cl->kpnp.file_entry = entry;
	cl->kpnp.fail_due = kpnp_server_file_fail (svk, SVK_Id (cl), &ref) == KPNP_E_BUFFER;
}

static void SVK_FileRetry (client_t *cl)
{
	if (cl && cl->kpnp.fail_due)
		SVK_FileFail (cl, cl->kpnp.file_entry);
}

// the movement module's entry in the slot's download buffer: a copy of the bytes the server runs, which are never read
// from the disk again
static qboolean SVK_CodeLoad (client_t *cl, unsigned entry)
{
	const byte	*hash, *data = Movelevel_ServerFile (&cl->downloadsize, &hash);

	if (!data)
		return false;
	cl->download = Z_Malloc (cl->downloadsize);
	memcpy (cl->download, data, (size_t)cl->downloadsize);
	cl->kpnp.file_entry = entry;
	cl->kpnp.file_loaded = true;
	return true;
}

// the entry's file in the slot's download buffer, loaded at the entry's first need when the server still sends it and
// its length is still the list's (a file changed since the level began fails at once); false when it is not there
static qboolean SVK_FileLoad (client_t *cl, unsigned entry)
{
	const sv_file_t	*f = entry < (unsigned)svk_num_entries ? SV_FileOf ((unsigned)svk_entry_file[entry]) : NULL;

	if (cl->kpnp.file_loaded && cl->download && cl->kpnp.file_entry == entry)
		return true;
	SVK_FileFree (cl);
	if (svk_code_entry >= 0 && entry == (unsigned)svk_code_entry)
		return SVK_CodeLoad (cl, entry);
	if (!f || !f->in_band || !SV_FileSendable (f->path))
		return false;
	cl->downloadsize = FS_LoadFile ((char *)f->path, (void **)&cl->download);
	if (!cl->download || cl->downloadsize != f->length)
	{
		SVK_FileFree (cl);
		return false;
	}
	cl->kpnp.file_entry = entry;
	cl->kpnp.file_loaded = true;
	return true;
}

// the bytes a need asks for, from the slot's download buffer: at most max_bytes from offset; false when they cannot be
// sent (a need the library replaced meanwhile is no failure)
static qboolean SVK_FileBytes (client_t *cl, const kpnp_server_event *ev)
{
	uint64_t		offset = ev->u.file_need.offset.v, left;
	kpnp_file_chunk	b;
	kpnp_result		r;

	if (offset >= (uint64_t)cl->downloadsize)
		return false;
	left = (uint64_t)cl->downloadsize - offset;
	memset (&b, 0, sizeof(b));
	b.size = sizeof(b);
	b.entry = ev->u.file_need.entry;
	b.serial = ev->u.file_need.serial;
	b.offset = ev->u.file_need.offset;
	b.data = kpnp_span_of (cl->download + offset, left < ev->u.file_need.max_bytes ? (size_t)left
		: ev->u.file_need.max_bytes);
	r = kpnp_server_file_bytes (svk, ev->conn, &b);
	svk_file_given |= r == KPNP_OK;
	if (r == KPNP_OK && b.data.n == left)
		SVK_FileFree (cl);		// the last bytes: the library keeps what it must send again, and a later need loads the file again
	return r != KPNP_E_INVALID && r != KPNP_E_BUFFER;
}

// a client's need of bytes of an entry of the level's file list, which names the server's own list: no path from a
// client is opened. A need of a level before this one was replaced by the new level and is not answered.
static void SVK_FileNeed (const kpnp_server_event *ev)
{
	client_t	*cl = SVK_Slot (ev->conn);
	unsigned	entry = ev->u.file_need.entry.v;

	if (!cl || ev->u.file_need.serial.v != cl->kpnp.level.serial)
		return;
	if (cl->kpnp.fail_due && cl->kpnp.file_entry != entry)
		cl->kpnp.fail_due = false;		// a need of another entry replaced the one whose failure waited
	if (!SVK_FileLoad (cl, entry) || !SVK_FileBytes (cl, ev))
		SVK_FileFail (cl, entry);
}

// the events one drain took: the library's ring held that many at the drain's start (so long as no event was dropped)
static void SVK_DrainNote (int taken)
{
	if (taken > svk_drain_max)
		svk_drain_max = taken;
}

// takes every event the library has: a library that is not drained holds its connections back
static void SVK_Events (void)
{
	kpnp_server_event	ev;
	int					taken;

	for (taken = 0;; taken++)
	{
		memset (&ev, 0, sizeof(ev));
		ev.size = sizeof(ev);
		if (kpnp_server_next_event (svk, &ev) != KPNP_OK)
			break;
		switch (ev.kind)
		{
		case KPNP_SEV_CONNECTED:
			SVK_Connected (ev.conn, &ev.u.connected);
			break;
		case KPNP_SEV_ENTER:
			SVK_Enter (ev.conn);
			break;
		case KPNP_SEV_INPUT:
			SVK_Input (&ev);
			break;
		case KPNP_SEV_COMMAND:
			SVK_Command (ev.conn, ev.u.command.text);
			break;
		case KPNP_SEV_USERINFO:
			SVK_Userinfo (ev.conn, ev.u.userinfo.text);
			break;
		case KPNP_SEV_CLOSED:
			SVK_Ended (ev.conn, &ev.u.closed, ev.u.closed.summary);
			break;
		case KPNP_SEV_REPLACED:
			SVK_Ended (ev.u.replaced.old_conn, NULL, ev.u.replaced.summary);
			break;
		case KPNP_SEV_FILE_NEED:
			SVK_FileNeed (&ev);
			break;
		case KPNP_SEV_PARAM:
			SVK_Param (ev.conn, &ev.u.param);
			break;
		case KPNP_SEV_DIAGNOSTIC:
			Netkpnp_LogDiag (ev.conn.v, &ev.u.diagnostic);
			break;
		default:
			break;		// the client's own events are not used yet
		}
	}
	SVK_DrainNote (taken);
}

// one kpnp.server event: what the library's event ring held at the most in a drain, and the events it dropped, since the
// last one; for the level that is ending, and at the server's end
static void SVK_LogServer (void)
{
	kpnp_conn_stats	st;
	uint64_t		dropped = svk_ended_dropped;
	int				i;

	if (!svk_levels || !KPLOG_ON (LA_NET, LL_INFO))
		return;
	for (i = 0; svs.clients && i < maxclients->value; i++)
	{
		if (!svs.clients[i].kpnp.id)
			continue;
		memset (&st, 0, sizeof(st));
		st.size = sizeof(st);
		if (kpnp_server_conn_stats (svk, SVK_Id (&svs.clients[i]), &st) == KPNP_OK)
			dropped += st.events_dropped;
	}
	KPLOG (LA_NET, LL_INFO, "kpnp.server", "level=%u events_drain_max=%d events_dropped=%llu", svk_levels, svk_drain_max,
		(unsigned long long)dropped);
	svk_drain_max = 0;
}

/*
==============================================================================

THE SERVER

==============================================================================
*/

void SV_KpnpInit (void)
{
	sv_kpnp = Cvar_Get ("sv_kpnp", "0", CVAR_LATCH);
	Netkpnp_Usable ();		// at start-up
}

// the values the server states in its HELLO (4.5, their defaults), and what one level may declare
static void SVK_Limits (kpnp_limits *l)
{
	memset (l, 0, sizeof(*l));
	l->size = sizeof(*l);
	l->mtu = NETKPNP_MTU;
	l->rate = kpnp_rate_of (25000);
	l->window = NETKPNP_WINDOW;
	l->max_message = 65536;
	l->ack_delay = kpnp_dur_of_ms (NETKPNP_ACK_DELAY_MS);
	l->max_table_bytes = KPNP_TABLE_BYTES;
	l->max_manifest = SVK_MANIFEST_MAX;
}

// the server object, offering wide movement, and the movement modules' extension when the game runs a module; remote:
// other machines may join. False when it could not be made, with a console line
static qboolean SVK_Create (qboolean remote)
{
	kpnp_limits			limits;
	kpnp_allocator		alloc;
	kpnp_random			rnd;
	kpnp_server_config	cfg;
	kpnp_result			r;

	SVK_Limits (&limits);
	Netkpnp_Ports (&alloc, &rnd);

	memset (&cfg, 0, sizeof(cfg));
	cfg.size = sizeof(cfg);
	cfg.limits = &limits;
	cfg.alloc = &alloc;
	cfg.random = &rnd;
	cfg.max_connections = (size_t)maxclients->value;
	cfg.max_pending = (size_t)maxclients->value;
	cfg.software = NETKPNP_SOFTWARE;
	cfg.ext = Netkpnp_Extensions ((sv_movement->string[0] ? NETKPNP_OFFER_MOVE_ALL : 0) | NETKPNP_OFFER_HUD_SERVER,
		&cfg.ext_count);

	Netkpnp_ClockStart (&svk_clock, !remote);
	svk_levels = 0;
	svk_drain_max = 0;
	svk_ended_dropped = 0;
	r = kpnp_server_create (&cfg, &svk);
	if (r != KPNP_OK)
		Com_Printf ("KPNP off: the server could not be set up (%d)\n", r);
	return r == KPNP_OK;
}

void SV_KpnpStart (qboolean local)
{
	const qboolean	remote = sv_kpnp->value && maxclients->value > 1;

	svk_remote = false;
	if ((remote || local) && Netkpnp_Usable () && SVK_Create (remote))
		svk_remote = remote;
}

void SV_KpnpShutdown (qboolean reconnect)
{
	int					i;
	kpnp_server_event	ev;

	if (!svk)
		return;
	for (i = 0; svs.clients && i < maxclients->value; i++)
	{
		client_t	*cl = &svs.clients[i];

		if (!cl->kpnp.id)
			continue;
		SVK_CloseSlot (cl, reconnect ? KPNP_CLOSE_RESTART : KPNP_CLOSE_FINISHED);
	}
	// the CLOSE copies: the closing connections are polled at each time the library wakes for, its clock moved on to it
	// rather than waited for, until each has ended; the events are not handed on, as protocol 32 tells the game of no
	// client at a shutdown
	do
	{
		kpnp_time_us	now = Netkpnp_Now (&svk_clock);

		for (i = 0; i < num_closing; i++)
			SVK_Poll (closing[i].id, NULL, now);
		for (;;)
		{
			memset (&ev, 0, sizeof(ev));
			ev.size = sizeof(ev);
			if (kpnp_server_next_event (svk, &ev) != KPNP_OK)
				break;
			if (ev.kind == KPNP_SEV_CLOSED)		// logged; the game is told of no client at a shutdown
			{
				SVK_LogEnded (ev.conn, &ev.u.closed, ev.u.closed.summary);
				SVK_Closed (ev.conn);
			}
		}
	} while (num_closing && Netkpnp_AdvanceTo (&svk_clock, kpnp_server_wake (svk)));
	SVK_LogServer ();
	kpnp_server_destroy (svk);
	SV_KpnpHudShutdown ();
	svk = NULL;
	svk_level = false;
	svk_declared_lev = 0;
	svk_remote = false;
	svk_num_entries = 0;
	svk_code_entry = -1;
	num_closing = 0;
	SV_FilesClear ();
}

// the level just declared becomes the running one: every client that has said hello is sent it and enters it again
// with the library's ENTER. The line of a level whose sign-on did not finish is logged first
static void SVK_NewLevel (void)
{
	client_t	*cl;
	int			i;

	svk_declared_lev = sv.lev;
	for (i = 0, cl = svs.clients; i < maxclients->value; i++, cl++)
	{
		if (!cl->kpnp.hello)
			continue;
		Netkpnp_LogLevel (cl->kpnp.id, "client", cl->name, &cl->kpnp.level);
		memset (&cl->kpnp.level, 0, sizeof(cl->kpnp.level));
		cl->kpnp.entered = false;
		SV_ClientEdict (cl);
		SVK_SendLevel (cl);
	}
}

// the path passes the checks a client makes of a path of the list (12.5): its characters and its parts
static qboolean SVK_PathChecked (const char *path)
{
	kpnp_manifest_path	m;
	kpnp_path			checked;
	size_t				n = strlen (path);

	memset (&m, 0, sizeof(m));
	m.len = (uint8_t)n;
	memcpy (m.text, path, n);
	return kpnp_path_check (&m, &checked) == KPNP_OK;
}

// the entries of the level's file list as the library takes them, but those whose path a client refuses (a space, which
// Kingpin's own files have): how many were left out
static int SVK_ManifestEntries (int n)
{
	kpnp_manifest_entry	*e;
	int					i, left_out = 0;

	svk_num_entries = 0;
	for (i = 0; i < n; i++)
	{
		if (!SVK_PathChecked (svk_files[i].path))
		{
			left_out++;
			Com_DPrintf ("KPNP: %s is not in the level's file list: a path a client refuses\n", svk_files[i].path);
			if (svk_files[i].needed)
				Com_Printf ("KPNP players need the map installed: its name cannot be listed\n");
			continue;
		}
		e = &svk_entries[svk_num_entries];
		memset (e, 0, sizeof(*e));
		e->size = sizeof(*e);
		e->flags = (svk_files[i].needed ? KPNP_MANIFEST_NEEDED : 0) | (svk_files[i].in_band ? KPNP_MANIFEST_IN_BAND : 0);
		e->file_size = (uint64_t)svk_files[i].length;
		e->path = svk_files[i].path;
		memcpy (e->hash.b, svk_files[i].hash.b, sizeof(e->hash.b));
		svk_entry_file[svk_num_entries++] = i;
	}
	return left_out;
}

// the level's kpnp.manifest event: what the list declares and leaves out, the time it took to make (its files' hashes
// included), the method this CPU hashes with, and whether other machines may join (remote=0: no list is made)
static void SVK_LogManifest (int left_path, int left_out, double seconds)
{
	uint64_t	bytes = 0;
	int			i, in_band = 0;

	if (!KPLOG_ON (LA_NET, LL_INFO))
		return;
	for (i = 0; i < svk_num_entries; i++)
	{
		bytes += svk_entries[i].file_size;
		in_band += (svk_entries[i].flags & KPNP_MANIFEST_IN_BAND) != 0;
	}
	KPLOG (LA_NET, LL_INFO, "kpnp.manifest", "map=%s entries=%d bytes=%llu in_band=%d left_out_path=%d left_out=%d "
		"hash_ms=%d hash_method=%s remote=%d", KPLog_Q (svk_decl.map), svk_num_entries, (unsigned long long)bytes, in_band,
		left_path, left_out, (int)(seconds * 1000.0 + 0.5), SHA256_MethodName (SHA256_BestMethod ()), svk_remote ? 1 : 0);
}

// the server's movement module as an entry of its own, declared after the level's list and numbered on from it: under the
// path its SHA-256 names, in-band and not needed, so that a client without the extension skips it as a file of a type it
// does not take. A refusal costs only this entry.
static void SVK_CodeEntry (void)
{
	kpnp_manifest_entry	e;
	const byte			*hash;
	char				path[MAX_QPATH];
	int					length;
	kpnp_result			r;

	svk_code_entry = -1;
	if (!Movelevel_ServerFile (&length, &hash))
		return;
	Movecode_StorePath (hash, path, sizeof(path));
	memset (&e, 0, sizeof(e));
	e.size = sizeof(e);
	e.flags = KPNP_MANIFEST_IN_BAND;
	e.file_size = (uint64_t)length;
	e.path = path;
	memcpy (e.hash.b, hash, sizeof(e.hash.b));
	r = kpnp_server_manifest (svk, &e, 1);
	if (r == KPNP_OK)
		svk_code_entry = svk_num_entries;
	else
		Com_Printf ("KPNP: the movement module could not be listed with the level's files (%d): clients that do not "
			"hold it cannot join\n", r);
}

// the level's names for its file list: the tables' entries and the sky. The pointers are one block, which the caller
// frees; NULL when it cannot be had
static const char **SVK_LevelNames (svf_level_t *level)
{
	const char	**block, **at;
	int			t, i, total = 0;

	memset (level, 0, sizeof(*level));
	for (t = RT_MODELS; t <= RT_IMAGES; t++)
		total += SV_TableSize ((restable_t)t);
	block = at = malloc ((size_t)total * sizeof(*block));
	if (!block)
		return NULL;
	for (t = RT_MODELS; t <= RT_IMAGES; t++)
	{
		level->size[t] = SV_TableSize ((restable_t)t);
		level->names[t] = at;
		for (i = 0; i < level->size[t]; i++)
			*at++ = SV_TableName ((restable_t)t, i);
	}
	level->sky = sv.configstrings[CS_SKY];
	return block;
}

// a level without its tables' names: SV_FilesBuild still lists the map file, the download list's files, the map's
// textures and the fixed files (and lets go of the list it made before)
static void SVK_NoNames (svf_level_t *level)
{
	static const char *const	none[2] = { "", "" };
	static const char			*models[2];

	memset (level, 0, sizeof(*level));
	models[0] = "";
	models[1] = sv.configstrings[CS_MODELS + 1];
	level->names[RT_MODELS] = models;
	level->names[RT_SOUNDS] = none;
	level->names[RT_IMAGES] = none;
	level->sky = "";
}

// the level's file list (12.1), with its files' hashes; a list the library refuses is a console line, and the level
// has none
static void SVK_FileList (void)
{
	double		t = KPLog_Time ();
	int			n, left_out, left_path;
	kpnp_result	r;
	svf_level_t	level;
	const char	**names;

	names = SVK_LevelNames (&level);
	if (!names)
	{
		Com_Printf ("KPNP: the list of the level's files could not be made: no memory\n");
		SVK_NoNames (&level);
	}
	n = SV_FilesBuild (&level, (const char (*)[MAX_QPATH])sv.dlnames, sv.num_dlnames, svk_files, SVK_FILES_MAX,
		SVK_MANIFEST_MAX - SVK_COUNTS_MAX, &left_out);
	free (names);
	t = KPLog_Time () - t;
	left_path = SVK_ManifestEntries (n);
	r = kpnp_server_manifest (svk, svk_entries, (size_t)svk_num_entries);
	if (r != KPNP_OK)
	{
		Com_Printf ("KPNP: the list of the level's files could not be declared (%d)\n", r);
		svk_num_entries = 0;
	}
	else if (left_path + left_out)
		Com_Printf ("KPNP: %d of the level's files are not in its list (developer 1 names them)\n", left_path + left_out);
	SVK_LogManifest (left_path, left_out, t);
}

// the level's files for KPNP, before the level is sent to any connection: what a slot held of the level before is let
// go, then the file list and the movement module's entry. A server only its own player can join (svk_remote, fixed for
// the game) lists nothing: that player reads the server's own files, so their hashes would prove nothing (KP-RFC 0003
// 4.8), and it runs the server's module itself.
static void SVK_Manifest (void)
{
	int		i;

	for (i = 0; i < maxclients->value; i++)
		if (svs.clients[i].kpnp.id)
		{
			SVK_FileFree (&svs.clients[i]);
			svs.clients[i].kpnp.fail_due = false;
		}
	svk_num_entries = 0;
	svk_code_entry = -1;
	if (!svk_remote)
	{
		SV_FilesClear ();
		SVK_LogManifest (0, 0, 0);
		return;
	}
	SVK_FileList ();
	SVK_CodeEntry ();
}

// the movement the level names (7.1): the engine's own, or the server's module by its SHA-256. On a wide level the
// engine's own is kp.pmove.wide with the extension's name as its identity, and the module is kp.movecode.wide
static void SVK_Movement (kpnp_level_desc *level)
{
	const byte	*id;
	int			idlen;

	level->movement = Movelevel_ServerMovement (&id, &idlen);
	level->move_id = kpnp_span_of (id, (size_t)idlen);
	if (!SV_LevelWide ())
		return;
	if (idlen)
		level->movement = MOVELEVEL_MODULE_WIDE;
	else
	{
		level->movement = MOVELEVEL_PMOVE_WIDE;
		level->move_id = kpnp_span_of (NETKPNP_EXT_MOVE_WIDE, sizeof(NETKPNP_EXT_MOVE_WIDE) - 1);
	}
}

// whether the client can go on over protocol 32: never on a level beyond protocol 32; on any other level when the
// level is open or the client is local
static qboolean SVK_CanPlayP32 (const client_t *cl)
{
	return !SV_LevelBeyondP32 () && (SV_LevelOpen () || NET_IsLocalAddress (cl->netchan.remote_address));
}

// closes the client's connection as a restart, so that it connects again; its slot is kept for that connect request
// and times out if none comes
static void SVK_Restart (client_t *cl)
{
	SVK_CloseSlot (cl, KPNP_CLOSE_RESTART);
	cl->awaiting_reconnect = true;
	cl->lastmessage = svs.realtime;
}

// the library refused the level: the server object is freed (a later wide level makes it again for the local client).
// Each KPNP client that can go on over protocol 32 is restarted to connect again; the others are dropped. A level
// beyond protocol 32 then cannot start.
static void SVK_LevelRefused (const char *game, const char *map, kpnp_result r)
{
	client_t	*cl;
	int			i;

	// (a game folder of other characters than letters, digits, _ and -, or a map name over 63 bytes, cannot be sent;
	// KPNP_E_LIMIT: the level declares more than the library takes, or the game's entity limit is above the engine's;
	// KPNP_E_NOMEM: its level budget is too small)
	Com_Printf ("KPNP off: the level (game folder \"%s\", map \"%s\") could not be declared (%d)\n", game, map, r);
	for (i = 0, cl = svs.clients; i < maxclients->value; i++, cl++)
	{
		if (!cl->kpnp.id)
			continue;
		if (SVK_CanPlayP32 (cl))
			SVK_Restart (cl);
		else
			SV_DropClient (cl);
	}
	SV_KpnpShutdown (false);
	if (SV_LevelBeyondP32 ())
		Com_Error (ERR_DROP, "This level %s, and KPNP could not declare it", SV_BeyondWhy ());
}

// Every level after the first is sent on the same connections (11.2). A restart and a change of the game folder go
// through SV_InitGame, whose shutdown closes every connection as a restart (11.3): the game folder can change nowhere
// else while the server runs, as the game cvar is latched.
void SV_KpnpLevel (const char *game, const char *map, const char *title, int frame_msec)
{
	kpnp_level_desc	level;
	kpnp_result		r;

	if (!svk)
		return;

	SVK_LogServer ();
	svk_levels++;
	memset (&svk_decl, 0, sizeof(svk_decl));
	Com_sprintf (svk_decl.map, sizeof(svk_decl.map), "%s", map);
	svk_decl.tick_ms = frame_msec;

	memset (&level, 0, sizeof(level));
	level.size = sizeof(level);
	level.flags = SV_LevelOpen () ? KPNP_LEVEL_OPEN : 0;
	level.tick_len = kpnp_dur_of_ms ((uint32_t)frame_msec);
	level.game = game[0] ? game : BASEDIRNAME;
	level.map = map;
	level.title = title;
	SVK_Movement (&level);
	level.entity_capacity = (size_t)ge->max_edicts;			// the most rows a tick has (SV_KpnpStoreTick)
	level.vis_bytes = (size_t)((CM_NumAreas () + 7) >> 3);	// every view's area bits (CM_WriteAreaBits)

	r = kpnp_server_level_begin (svk, &level);
	if (r == KPNP_OK)
		r = SV_KpnpDeclare (svk, &svk_decl);
	if (r != KPNP_OK)
	{
		SVK_LevelRefused (level.game, map, r);
		return;
	}
	SVK_Manifest ();
	svk_level = true;
	SVK_NewLevel ();
	SVK_Events ();
}

void SV_KpnpInfo (char *info)
{
	if (svk_remote)
		Info_SetValueForKey (info, "kpnp", "1");	// the versions accepted, as in the connect word (14.6)
}

qboolean SV_KpnpOn (void)
{
	return svk_remote;
}

qboolean SV_KpnpServesWide (void)
{
	return Netkpnp_Usable () && (!dedicated->value || svk_remote);
}

void SV_KpnpWideLevel (void)
{
	if (!svk && !SVK_Create (false))
		Com_Error (ERR_DROP, "This level %s, and KPNP could not be set up for the local client", SV_BeyondWhy ());
	if (!dedicated->value && !svk_remote && maxclients->value > 1)
		Com_Printf ("This level %s: only the host can join (KPNP is off for other machines).\n", SV_BeyondWhy ());
}

int SV_KpnpPing (const client_t *cl)
{
	kpnp_conn_stats	st;

	memset (&st, 0, sizeof(st));
	st.size = sizeof(st);
	if (!svk || kpnp_server_conn_stats (svk, SVK_Id (cl), &st) != KPNP_OK)
		return 0;
	return (int)((st.rtt_smoothed.v + 500) / 1000);
}

/*
==============================================================================

THE FRONT DOOR AND THE SOCKET

==============================================================================
*/

// the slot's connection before a connect request, when the request did not end it already. An open one is kept for its
// log events either way: the request that ended it is followed by its REPLACED event.
static void SVK_CloseOld (const client_kpnp_t *old, uint32_t now_id)
{
	kpnp_conn_id	c = kpnp_conn_id_of (old->id);

	if (!old->id || old->id == now_id)
		return;
	if (kpnp_server_close (svk, c, kpnp_close_reason_of (KPNP_CLOSE_FINISHED), "") == KPNP_OK || old->hello)
		SVK_Closing (c, "-", old, NULL);
}

// whether the connect request in net_message carries a connect word the library can accept: well formed, and listing
// version 1, the one it implements (a request with any other is refused by the library before it takes a slot)
static qboolean SVK_HasConnectWord (void)
{
	kpnp_span		word;
	kpnp_versions	v;
	uint32_t		i;

	if (kpnp_connect_word_find (kpnp_span_of (net_message.data, (size_t)net_message.cursize), &word) != KPNP_OK)
		return false;
	memset (&v, 0, sizeof(v));
	v.size = sizeof(v);
	if (kpnp_connect_word_parse (word, &v) != KPNP_OK)
		return false;
	for (i = 0; i < v.count; i++)
		if (v.v[i].v == 1)
			return true;
	return false;
}

// puts the connect request in net_message to the library; text is the sentence of a refusal
static kpnp_result SVK_Ask (const kpnp_addr *from, const char *text, kpnp_connect_ans *ans)
{
	kpnp_connect_req	req;

	memset (&req, 0, sizeof(req));
	req.size = sizeof(req);
	req.request = kpnp_span_of (net_message.data, (size_t)net_message.cursize);
	req.from = from;
	req.refusal_text = text;
	memset (ans, 0, sizeof(*ans));
	ans->size = sizeof(*ans);
	return kpnp_server_connect (svk, &req, Netkpnp_Now (&svk_clock), ans);
}

// sends the library's refusal of the request (nothing when no refusal fits in the request's length), and says whether
// it refused
static qboolean SVK_SendRefusal (const kpnp_connect_ans *ans)
{
	if (ans->kind == KPNP_ANS_REFUSE)
		Netchan_OutOfBandPrint (NS_SERVER, net_from, "print\n%s", ans->text);
	return ans->kind == KPNP_ANS_REFUSE || ans->kind == KPNP_ANS_SILENT;
}

// a request from net_from is put to the library: sv_kpnp decides for other machines, the local client's always is
static qboolean SVK_Admits (void)
{
	return svk && (svk_remote || NET_IsLocalAddress (net_from));
}

sv_door_t SV_KpnpClosedDoor (const char *text)
{
	kpnp_connect_ans	ans;
	kpnp_addr			from;

	if (!SVK_Admits () || !svk_level || !Netkpnp_Addr (net_from, &from))
		return SV_DOOR_P32;
	if (SVK_HasConnectWord ())
		return SV_DOOR_KPNP;
	if (SVK_Ask (&from, text, &ans) == KPNP_OK && SVK_SendRefusal (&ans))
		return SV_DOOR_ANSWERED;
	return SV_DOOR_P32;
}

// the library's answer for slot cl, which held old: the text after "client_connect" ("" for protocol 32), or NULL
// when the request is answered already
static const char *SVK_Answered (client_t *cl, const client_kpnp_t *old, kpnp_result r, const kpnp_connect_ans *ans)
{
	if (r == KPNP_E_LIMIT)
	{
		Netchan_OutOfBandPrint (NS_SERVER, net_from, "print\nServer is full.\n");
		return NULL;
	}
	if (r != KPNP_OK)
		return "";		// protocol 32: the library could not answer (no level yet, the random source failed)
	if (SVK_SendRefusal (ans))
		return NULL;
	if (ans->kind != KPNP_ANS_ACCEPT)
		return "";		// protocol 32: the client did not ask

	// the same identifier again: the answer was lost (4.4), and the HELLO is due by the first answer's time
	if (ans->conn.v == old->id)
		cl->kpnp = *old;
	else
	{
		cl->kpnp.id = ans->conn.v;
		cl->kpnp.answered = curtime;
	}
	return ans->text;	// " kpnp=1 cid=...", its space included
}

// a request the library did not accept, on a level that is not open: refused unless it is the local client's on a level
// that is not beyond protocol 32 (on such a level the local client is told to try again; any other was answered already)
static qboolean SVK_Refused (const client_t *cl, qboolean open, qboolean local)
{
	if (open || cl->kpnp.id || (local && !SV_LevelBeyondP32 ()))
		return false;
	if (local)
		Netchan_OutOfBandPrint (NS_SERVER, net_from, "print\nKPNP could not answer: connect again.\n");
	return true;
}

// Every request the object admits (SVK_Admits) is put to the library. On a level that is not open, the local client's
// request without the connect word is answered as protocol 32's (but on a level beyond protocol 32, which the local
// client plays over KPNP), and nothing else gets in unless the library accepts it as KPNP. The library refuses with the
// sentence only on such a level, so only there is it given one.
const char *SV_KpnpConnect (client_t *cl, const client_kpnp_t *old)
{
	static kpnp_connect_ans	ans;
	char					refusal[MAX_STRING_CHARS];
	kpnp_addr				from;
	const char				*text = "";
	qboolean				open = SV_LevelOpen (), local = NET_IsLocalAddress (net_from);

	if (SVK_Admits () && Netkpnp_Addr (net_from, &from))
	{
		if (!open)
			SV_ClosedLevelText (refusal, sizeof(refusal));
		text = SVK_Answered (cl, old, SVK_Ask (&from, open ? NULL : refusal, &ans), &ans);
		SVK_CloseOld (old, cl->kpnp.id);
	}
	return SVK_Refused (cl, open, local) ? NULL : text;
}

void SV_KpnpCancel (client_t *cl)
{
	if (cl->kpnp.id)
		kpnp_server_cancel (svk, SVK_Id (cl));
	memset (&cl->kpnp, 0, sizeof(cl->kpnp));
}

qboolean SV_KpnpDatagram (void)
{
	kpnp_addr	from;
	kpnp_span	d;
	kpnp_result	r;

	if (!SVK_Admits () || !Netkpnp_Addr (net_from, &from))
		return false;
	d.p = net_message.data;
	d.n = (size_t)net_message.cursize;
	r = kpnp_server_datagram (svk, &from, d, Netkpnp_Now (&svk_clock));
	if (r != KPNP_OK && r != KPNP_DISCARDED && r != KPNP_E_NOMEM)
		return false;	// protocol 32's (5.2 test 5)
	SVK_Events ();
	return true;
}

// a connection has work the library's due list does not count: a file in its transfer, a file's failure or its level
// waiting
static qboolean SVK_HasWork (const client_t *cl)
{
	return cl->kpnp.file_loaded || cl->kpnp.fail_due || cl->kpnp.level_due;
}

// the connections the library lists as due (a datagram received, a time-out, pacing, a held event, a pending or a
// closing connection), each with its slot if it has one
static void SVK_PollDue (kpnp_time_us now)
{
	static kpnp_conn_id	due[SVK_DUE_MAX];
	size_t				i, n;
	kpnp_result			r;

	r = kpnp_server_due (svk, now, due, SVK_DUE_MAX, &n);
	if (r == KPNP_E_INVALID)
		return;
	if (r == KPNP_E_BUFFER)
		n = SVK_DUE_MAX;
	for (i = 0; i < n; i++)
		SVK_Poll (due[i], SVK_Slot (due[i]), now);
}

void SV_KpnpFrame (void)
{
	kpnp_time_us	now;
	client_t		*cl;
	int				i, round;

	if (!svk)
		return;
	now = Netkpnp_Now (&svk_clock);

	// the library ends a pending connection five seconds after its last answer, but answers a repeated request again;
	// a client that keeps asking without its HELLO is dropped here (its slot keeps the first answer's time)
	for (i = 0, cl = svs.clients; i < maxclients->value; i++, cl++)
		if (cl->kpnp.id && !cl->kpnp.hello && curtime - cl->kpnp.answered > SVK_HELLO_MS)
			SV_DropClient (cl);

	// Every pass, at the top level: the connections the library lists as due are polled, then those with work it does
	// not count, then the events taken (those of a connect request, which SV_KpnpConnect leaves, and of any call that
	// took the time). The library asks for a file's next bytes at a poll, when its stream has room, and its due list
	// does not count that: room comes with an acknowledgement, which makes the connection due, and is acted on in the
	// pass that read it. While each round gets bytes, another poll of every connection sends them and asks for more,
	// so a fetch runs at the client's rate, not at one piece per wake or per frame.
	for (round = 0; round < SVK_FILE_ROUNDS; round++)
	{
		svk_file_given = false;
		if (!round)
			SVK_PollDue (now);
		for (i = 0, cl = svs.clients; i < maxclients->value; i++, cl++)
			if (cl->kpnp.id && (round || SVK_HasWork (cl)))
				SVK_Poll (SVK_Id (cl), cl, now);
		SVK_Events ();
		if (!svk_file_given)
			break;
		now = Netkpnp_Now (&svk_clock);
	}

	for (i = 0, cl = svs.clients; i < maxclients->value; i++, cl++)
	{
		if (cl->kpnp.level_due)
			SVK_SendLevel (cl);
		SVK_SendInterval (cl);
	}
}

qboolean SV_KpnpDrop (client_t *cl)
{
	if (cl->awaiting_reconnect)		// (its connection was closed at the restart)
	{
		cl->awaiting_reconnect = false;
		return true;
	}
	if (!cl->kpnp.id)
		return false;
	SVK_CloseSlot (cl, KPNP_CLOSE_FINISHED);
	return true;
}

void SV_KpnpKicked (client_t *cl)
{
	if (cl->kpnp.id)
		SVK_Close (cl, KPNP_CLOSE_REMOVED, "You were kicked from the game");
}

int SV_KpnpSleep (int msec)
{
	if (!svk)
		return msec;
	return Netkpnp_SleepMs (&svk_clock, kpnp_server_wake (svk), msec);
}

/*
==============================================================================

THE FRAME'S MESSAGES

==============================================================================
*/

static qboolean SVK_AnyEntered (void)
{
	int		i;

	for (i = 0; i < maxclients->value; i++)
		if (svs.clients[i].kpnp.entered)
			return true;
	return false;
}

// the world as a tick, once a frame, while a client of KPNP is in the level (SV_KpnpStoreTick prints what it cannot
// store)
void SV_KpnpTick (void)
{
	if (!svk || !svk_level || sv.state != ss_game || !SVK_AnyEntered ())
		return;
	SV_KpnpStoreTick (svk);
}

// the client's snapshot, sent at once in each frame it is due (every frame: a KPNP client is sent each declared tick);
// a client whose reliable unit did not fit is dropped. The events the send gives (a command the library stopped waiting
// for, a close) are taken at the next frame's start, so no command runs while the frames are sent.
void SV_KpnpSend (client_t *cl)
{
	qboolean	first = false;

	if (sv.state != ss_game)
		return;
	if (cl->kpnp.overflowed)
	{
		SV_BroadcastPrintf (PRINT_HIGH, "%s overflowed\n", cl->name);
		SV_DropClient (cl);
		return;
	}
	if (!cl->kpnp.entered)
		return;

	if (SV_CLIENT_DUE (cl) && SV_KpnpWriteSnapshot (svk, cl) == KPNP_OK && !cl->kpnp.level.t_snapshot)
	{
		cl->kpnp.level.t_snapshot = KPLog_Time ();
		Netkpnp_LogLevel (cl->kpnp.id, "client", cl->name, &cl->kpnp.level);
		first = true;
	}
	SV_KpnpHudFlush (svk, cl);
	SVK_Poll (SVK_Id (cl), cl, Netkpnp_Now (&svk_clock));
	if (first)
		SVK_WindowStart (cl);		// (the level's first snapshot, with no base, is not judged)
	else
		SVK_CapWindow (cl);
}

// a unit as its level sends it: on a level beyond protocol 32 what the game wrote (a buffer with a log) goes as GAMEDATA
// items (9.3), and one whose log no longer matches its bytes (a raw write) is dropped, as protocol 32's bytes cannot hold
// it; any other is protocol 32's bytes. Gives the kind and the bytes; *size is -1 for a unit dropped
static uint32_t SVK_GameDataUnit (const sizebuf_t *unit, byte **data, int *size)
{
	static byte	items[SVK_ITEMS_MAX];

	*data = unit->data;
	*size = unit->cursize;
	if (!SV_LevelBeyondP32 () || !unit->log)
		return KPNP_GB_LEGACY;
	*data = items;
	*size = MSG_KpnpGameData (unit->log, items, sizeof(items));
	if (*size < 0)
		Com_DPrintf ("KPNP: a unit of %d bytes (message %d) is not sent: it cannot be written as GAMEDATA%s\n",
			unit->cursize, unit->data[0], unit->log->unusable ? " (a raw write)" : "");
	return KPNP_GB_GAMEDATA;
}

void SV_KpnpUnit (client_t *cl, const sizebuf_t *unit, qboolean reliable, const msgk_sound_t *sound)
{
	byte		*data;
	int			size;
	uint32_t	kind;

	// the engine's configuration strings reach KPNP clients through the tables; a game's own message of one is not sent
	if (!unit->cursize || unit->data[0] == svc_configstring)
		return;
	if (sound)
	{
		if (!cl->kpnp.level_due)	// (a sound is not held)
			SVK_Sound (cl, sound, reliable);
		return;
	}
	if (cl->kpnp.level_due && !reliable)
		return;		// (not held)
	kind = SVK_GameDataUnit (unit, &data, &size);
	if (size < 0)
		return;
	if (cl->kpnp.level_due)
		SVK_Hold (cl, kind, data, size, reliable);
	else
		SVK_Unit (cl, kind, data, size, reliable);
}

// a configuration string set during the game: the tables take it for the server, not a unit for each client
void SV_KpnpConfigstring (int index)
{
	if (svk && svk_level && SV_KpnpSetConfigstring (svk, index) == KPNP_OK)
		svk_decl.entries++;
}

// an entry of a table set during the game, past the configuration strings
void SV_KpnpTableEntry (restable_t t, int index)
{
	if (svk && svk_level && SV_KpnpSetEntry (svk, t, index) == KPNP_OK)
		svk_decl.entries++;
}

void SV_KpnpHudBinding (int binding)
{
	if (SV_KpnpHudTableDeclared () > 0 && SV_KpnpSetHudBinding (svk, binding) == KPNP_OK)
		svk_decl.entries++;
}

int SV_KpnpHudTableDeclared (void)
{
	if (!svk)
		return 0;
	return svk_declared_lev != sv.lev ? -1 : svk_level && svk_decl.bindings;
}
