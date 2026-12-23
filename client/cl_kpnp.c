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
cl_kpnp.c: the client's side of KPNP, the Kingpin Network Protocol (KP-RFC 0003), through libkpnp: the setting cl_kpnp
(0, the default: protocol 32 only; 1: the connect request offers KPNP). One object serves one connection attempt, from
its connect word to the end of the connection. This file holds the object, sends what the library polls out and takes
its events; cl_kpnpstate.c makes the client's state of what an event gives, and a state call that refuses closes the
connection here. The connection's channel is set up as protocol 32's is, for its address and its counters, and never
sent. cl_kpnp_null.c stands in for this file in a build without libkpnp.
*/
#include "cl_kpnp.h"
#include "cl_files.h"
#include "kpnp/codec/negotiate.h"

#define	CLK_MAX_BYTES		(1024 * 1024)		// the tables' and the manifest's share of the level's memory
#define	CLK_ARENA_BUDGET	(16 * 1024 * 1024)	// the level's memory: tables, classes and the snapshots kept
#define	CLK_VERSION			1					// the KPNP version the connect word offers

static struct
{
	kpnp_client		*client;		// NULL: no attempt
	qboolean		open;			// the server accepted a KPNP connection
	qboolean		closing;		// closed from here: the CLOSED event is awaited
	qboolean		cleared;		// "not sent over KPNP" has been said this level
	qboolean		entered;		// the level's map is loaded and its ENTER sent: its snapshots can be read
	kpnp_level_serial	held;		// the READY of a level that waits for its fetches; 0: none
	netkpnp_clock_t	clock;
	char			userinfo[KPNP_USERINFO_MAX + 1];	// the user information the library has not yet taken
	char			console[KPNP_COMMAND_TEXT_MAX + 1];	// the console command it has not yet taken
	uint32_t		conn;			// the connection's identifier, as the server's accepting answer gives it
	double			accepted;		// KPLog_Time of that answer
	uint64_t		last_snap;		// the number of the newest snapshot read
	msgk_level_log_t	level;		// the current level's sign-on, for its kpnp.level event
	msgk_counts_t	counts;			// what the connection carried, for its kpnp.closed event
} clk;

static cvar_t			*cl_kpnp;
static byte				clk_legacy[CLK_MAX_MESSAGE];	// the LEGACY unit being parsed, copied out of the library's span

/*
==============================================================================

THE OBJECT

==============================================================================
*/

static kpnp_result CLK_Fill (void *ctx, kpnp_mspan out)
{
	if (out.n)
		Sys_RandomBytes (out.p, out.n);
	return KPNP_OK;
}

static void CLK_Limits (kpnp_limits *l)
{
	memset (l, 0, sizeof(*l));
	l->size = sizeof(*l);
	l->mtu = NETKPNP_MTU;
	l->rate = kpnp_rate_of (KPNP_PRE_HELLO_RATE);
	l->window = NETKPNP_WINDOW;
	l->max_message = CLK_MAX_MESSAGE;
	l->max_table_bytes = CLK_MAX_BYTES;
	l->max_manifest = CLK_MAX_BYTES;
	l->ack_delay = kpnp_dur_of_ms (NETKPNP_ACK_DELAY_MS);
	l->max_entities = MAX_EDICTS;
	l->max_classes = 64;
	l->max_tables = CLK_MAX_TABLES;
	l->max_table_entries = 8192;
	l->history = 32;
	l->max_parts = 32;
}

static void CLK_Destroy (void)
{
	kpnp_client_destroy (clk.client);
	memset (&clk, 0, sizeof(clk));
}

// makes the attempt's object and binds the engine's rows to the classes; false (and nothing held) for a failure
static qboolean CLK_Create (void)
{
	const kpnp_class_bind	*binds;
	size_t					nbinds;
	kpnp_client_config		cfg;
	kpnp_limits				limits;
	kpnp_allocator			alloc;
	kpnp_random				rnd;
	kpnp_proto_ver			version = kpnp_proto_ver_of (CLK_VERSION);
	kpnp_result				r;

	CLK_Limits (&limits);
	Netkpnp_Ports (&alloc, &rnd, CLK_Fill);

	memset (&cfg, 0, sizeof(cfg));
	cfg.size = sizeof(cfg);
	cfg.limits = &limits;
	cfg.alloc = &alloc;
	cfg.random = &rnd;
	cfg.level_arena_budget = CLK_ARENA_BUDGET;
	cfg.software = NETKPNP_SOFTWARE;
	cfg.versions = &version;
	cfg.version_count = 1;

	r = kpnp_client_create (&cfg, &clk.client);
	if (r == KPNP_OK)
	{
		binds = MSG_KpnpBinds (&nbinds);
		r = kpnp_client_bind (clk.client, binds, nbinds);
	}
	if (r != KPNP_OK)
	{
		Com_Printf ("KPNP is off for this connection: the client could not be set up (%d)\n", (int)r);
		CLK_Destroy ();
		return false;
	}
	clk.clock.last = curtime;
	return true;
}

/*
==============================================================================

SENDING

==============================================================================
*/

// sends the datagrams the library has for the server
static void CLK_Poll (void)
{
	static byte		buf[KPNP_MTU_MAX];
	kpnp_outgoing	out;
	kpnp_time_us	now = Netkpnp_Now (&clk.clock);

	for (;;)
	{
		memset (&out, 0, sizeof(out));
		out.size = sizeof(out);
		out.buf.p = buf;
		out.buf.n = sizeof(buf);
		if (kpnp_client_poll (clk.client, now, &out) != KPNP_OK)
			return;
		Netkpnp_Send (NS_CLIENT, buf, out.len, cls.netchan.remote_address);
	}
}

// false when the library did not take a line for a reason that passes: it is kept for the next frame
static qboolean CLK_Taken (kpnp_result r, const char *what)
{
	if (r == KPNP_E_BUFFER || r == KPNP_E_STATE)
		return false;
	if (r != KPNP_OK && r != KPNP_E_CLOSED)
		Com_Printf ("The %s was not sent to the server.\n", what);
	return true;
}

// sends the user information and the console command the library could not take when they were given
static void CLK_Retry (void)
{
	if (clk.userinfo[0] && CLK_Taken (kpnp_client_userinfo (clk.client, clk.userinfo), "user information"))
		clk.userinfo[0] = 0;
	if (clk.console[0] && CLK_Taken (kpnp_client_console (clk.client, clk.console), "command"))
		clk.console[0] = 0;
	CLK_Poll ();
}

// protocol 32's channel is never sent: what a protocol 32 request (a download, say) wrote into it is dropped
static void CLK_ClearChannel (void)
{
	if (!cls.netchan.message.cursize)
		return;
	Com_DPrintf ("KPNP: %d bytes of protocol 32 requests were not sent\n", cls.netchan.message.cursize);
	if (!clk.cleared)
	{
		clk.cleared = true;
		Com_Printf ("Not sent over KPNP: downloads and other protocol 32 requests\n");
	}
	SZ_Clear (&cls.netchan.message);
}

/*
==============================================================================

CLOSING

==============================================================================
*/

// closes the connection and sends its CLOSE; the CLOSED event ends it
static void CLK_Close (const clk_close_t *why)
{
	kpnp_result	r = kpnp_client_close (clk.client, why->reason, why->text);

	if (r == KPNP_OK)
	{
		clk.closing = true;
		CLK_Poll ();
	}
	else if (r != KPNP_E_CLOSED)
	{
		Com_Printf ("%s\n", why->text);
		CL_Drop ();
	}
}

// the current level's kpnp.level event, once
static void CLK_LogLevel (void)
{
	Netkpnp_LogLevel (clk.conn, "server", cls.servername, &clk.level);
}

// copies the close text into text (KPNP_CLOSE_TEXT_MAX + 1 bytes), and writes the wide event of a connection's end before
// anything destroys the object: the summary's pointers end with it. A datagram that closes with KPNP_E_NOMEM (a snapshot
// with no base that does not fit the level's memory) arrives here as a close for a failure of the client's own.
static void CLK_LogClosed (const kpnp_ev_closed *c, char *text)
{
	char					diag[1024], end[64], counts[512];
	const kpnp_conn_stats	*st;
	size_t					n = c->text.n < KPNP_CLOSE_TEXT_MAX ? c->text.n : KPNP_CLOSE_TEXT_MAX;

	if (n)
		memcpy (text, c->text.p, n);
	text[n] = 0;
	if (!KPLOG_ON (LA_NET, LL_INFO))
		return;
	CLK_LogLevel ();
	st = c->summary->stats;
	clk.counts.commands = (uint64_t)(cls.netchan.outgoing_sequence - 1);	// (numbered from 1, one by one)
	clk.counts.applied = (uint64_t)cls.netchan.incoming_acknowledged;
	Netkpnp_DiagText (c->summary, diag, sizeof(diag));
	Netkpnp_EndText (c, end, sizeof(end));
	Netkpnp_CountsText (c->summary, &clk.level, &clk.counts, counts, sizeof(counts));
	KPLOG (LA_NET, LL_INFO, "kpnp.closed", "server=%s %s text=%s snaps_received=%llu snaps_incomplete=%llu "
		"events_dropped=%llu direct_dropped=%llu datagrams_sent=%llu datagrams_received=%llu rtt_smoothed_us=%llu "
		"close_diag=%u diag=%s conn=%08x %s snaps_missed=%llu",
		KPLog_Q (cls.servername), end, KPLog_Q (text), (unsigned long long)st->snaps_received,
		(unsigned long long)st->snaps_incomplete, (unsigned long long)st->events_dropped,
		(unsigned long long)st->direct_dropped, (unsigned long long)st->datagrams_sent,
		(unsigned long long)st->datagrams_received, (unsigned long long)st->rtt_smoothed.v, c->summary->close_diag,
		KPLog_Q (diag), clk.conn, counts, (unsigned long long)clk.counts.snaps_missed);
}

// a closed connection: the server asked to be connected to again (a restart), or the player is told why and the
// connection ends as protocol 32's does
static void CLK_Closed (const kpnp_ev_closed *c)
{
	char		text[KPNP_CLOSE_TEXT_MAX + 1];
	qboolean	again = c->cause == KPNP_CAUSE_PEER && c->reason.v == KPNP_CLOSE_RESTART;
	qboolean	timeout = c->cause == KPNP_CAUSE_TIMEOUT;

	CLK_LogClosed (c, text);

	if (again)
	{
		SCR_BeginLoadingPlaque ();
		Com_DPrintf ("Server disconnected, reconnecting\n");
		cl_log_reconnect = 1;
		CLK_Destroy ();
		cls.state = ca_connecting;
		cls.connect_time = -99999;	// CL_CheckForResend() will fire immediately
		return;
	}
	if (timeout)
		Com_Printf ("\nServer connection timed out.\n");
	else
	{
		Com_Printf ("%s\n", text[0] ? text : "Server disconnected");
		com_drop_reason = c->by_peer ? "server" : "error";
		Com_sprintf (com_drop_msg, sizeof(com_drop_msg), "%s", text);
	}
	CL_Drop ();
	com_drop_reason = NULL;
}

/*
==============================================================================

EVENTS

==============================================================================
*/

// whether a binding of the engine's holds a class of this kind and name
static qboolean CLK_Binds (uint64_t kind, const char *name)
{
	const kpnp_class_bind	*b;
	size_t					n;

	for (b = MSG_KpnpBinds (&n); n--; b++)
		if (b->kind == kind && (!b->class_name || !strcmp (b->class_name, name)))
			return true;
	return false;
}

// a class the engine bound for that the library says it cannot hold
static qboolean CLK_Class (const kpnp_client_event *ev, clk_close_t *why)
{
	if (ev->u.cls.bound || !CLK_Binds (ev->u.cls.kind, ev->u.cls.name.text))
		return true;
	return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "this client cannot hold the class %s", ev->u.cls.name.text);
}

// the level is loaded here, whatever the protocol: its map must be installed (nothing is downloaded over KPNP), and the
// same as the server's
static qboolean CLK_Load (kpnp_level_serial serial, clk_close_t *why)
{
	char		*map = cl.configstrings[CS_MODELS+1];
	unsigned	checksum;
	kpnp_result	r;

	int			i;

	if (!map[0] || FS_LoadFile (map, NULL) < 0)
		return CL_KpnpRefuse (why, KPNP_CLOSE_FILE, "the map %s is not installed", map);
	if (!CL_LoadLevel (&checksum))
		return CL_KpnpRefuse (why, KPNP_CLOSE_FILE, "the map %s differs from the server's", map);
	// the brush models the refresh looks up (CM_InlineModel ends the level on a number the map does not have)
	for (i = 1; i < MAX_MODELS && cl.configstrings[CS_MODELS+i][0]; i++)
		if (cl.configstrings[CS_MODELS+i][0] == '*' && (atoi (cl.configstrings[CS_MODELS+i] + 1) < 1
			|| atoi (cl.configstrings[CS_MODELS+i] + 1) >= CM_NumInlineModels ()))
			return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "the map has no brush model %s",
				cl.configstrings[CS_MODELS+i]);
	CL_RegisterSounds ();
	CL_PrepRefresh ();
	r = kpnp_client_enter (clk.client, serial);
	clk.entered = r == KPNP_OK;
	if (clk.entered)
		clk.level.t_enter = KPLog_Time ();
	// KPNP_E_STATE: a later LEVEL, read already, replaced this one before its ENTER; its events follow
	if (r != KPNP_OK && r != KPNP_E_CLOSED && r != KPNP_E_STATE)
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "the level could not be entered (%d)", (int)r);
	return true;
}

// READY: the level loads now, or once its fetches have ended (CLK_FilesWork)
static qboolean CLK_Ready (const kpnp_client_event *ev, clk_close_t *why)
{
	if (!CL_FilesPending ())
		return CLK_Load (ev->u.ready.serial, why);
	clk.held = ev->u.ready.serial;
	return true;
}

// the level's file events; any other kind passes. Nothing is fetched yet: every entry is skipped, and the client uses what
// it has
static qboolean CLK_File (const kpnp_client_event *ev, clk_close_t *why)
{
	kpnp_file_answer	a;

	if (ev->kind != KPNP_CEV_FILE_WANT)
		return true;
	memset (&a, 0, sizeof(a));
	a.size = sizeof(a);
	a.entry = ev->u.file_want.entry;
	a.serial = ev->u.file_want.serial;
	a.answer = KPNP_FILE_SKIP;
	if (kpnp_client_file_answer (clk.client, &a) == KPNP_E_INVALID)
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "the file entry %u could not be answered", (unsigned)a.entry.v);
	return true;
}

// a level that waits for its fetches loads once none is queued or running
static void CLK_FilesWork (void)
{
	kpnp_level_serial	serial = clk.held;
	clk_close_t			why;

	if (!serial.v || CL_FilesPending ())
		return;
	clk.held.v = 0;
	memset (&why, 0, sizeof(why));
	if (!CLK_Load (serial, &why))
		CLK_Close (&why);
}

/*
A LEVEL: the client's state starts again for it. A later one on the connection (serials count from 1) is a level
change, which shows the loading plaque as protocol 32's does.
*/
static qboolean CLK_Level (const kpnp_client_event *ev, clk_close_t *why)
{
	if (ev->u.level.serial.v > 1)
		SCR_BeginLoadingPlaque ();
	clk.cleared = false;
	clk.entered = false;
	clk.held.v = 0;
	return CL_KpnpLevel (ev, why);
}

// a snapshot of a level that is entered: until then the map that sizes its area bits may not be loaded
static qboolean CLK_Snapshot (const kpnp_client_event *ev, clk_close_t *why)
{
	if (!clk.entered)
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "a snapshot before the level was entered");
	return CL_KpnpSnapshot (clk.client, ev, &clk.counts, why);
}

// the game's bytes: protocol 32 messages, parsed from a copy (a stuffed command calls into the library, which ends its
// span, and an error that drops the connection destroys the object); game data is not read yet
static qboolean CLK_GameBytes (const kpnp_client_event *ev, clk_close_t *why)
{
	kpnp_span	unit = ev->u.game_bytes.unit;

	if (ev->u.game_bytes.kind == KPNP_GB_GAMEDATA)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "game data is not read by this client yet");
	if (ev->u.game_bytes.kind != KPNP_GB_LEGACY)
		return true;
	if (unit.n > sizeof(clk_legacy))
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "game bytes longer than the client takes");
	if (unit.n)
		memcpy (clk_legacy, unit.p, unit.n);
	switch (CL_ParseLegacy (clk_legacy, (int)unit.n, CL_KpnpConsole))
	{
	case LEGACY_BAD:
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "game bytes that are not protocol 32 messages");
	case LEGACY_DISCONNECT:
		return CL_KpnpRefuse (why, KPNP_CLOSE_FINISHED, "");
	default:
		return true;
	}
}

// the connection's kpnp.open event, at the server's HELLO
static void CLK_LogOpen (const kpnp_ev_hello *hello)
{
	char		text[1024];
	kpnp_limits	own;

	if (!KPLOG_ON (LA_NET, LL_INFO))
		return;
	CLK_Limits (&own);
	Netkpnp_HelloText (hello, &own, text, sizeof(text));
	KPLOG (LA_NET, LL_INFO, "kpnp.open", "conn=%08x server=%s address=%s hello_ms=%d %s", clk.conn,
		KPLog_Q (cls.servername), KPLog_Q (NET_AdrToString (cls.netchan.remote_address)),
		Netkpnp_Ms (clk.accepted, KPLog_Time ()), text);
}

// a LEVEL: the level before it is written if its sign-on did not finish, and this one's begins
static void CLK_LevelBegin (const kpnp_client_event *ev)
{
	size_t	n = ev->u.level.map.n < sizeof(clk.level.map) ? ev->u.level.map.n : sizeof(clk.level.map) - 1;

	CLK_LogLevel ();
	memset (&clk.level, 0, sizeof(clk.level));
	clk.level.serial = ev->u.level.serial.v;
	if (n)
		memcpy (clk.level.map, ev->u.level.map.p, n);
	clk.level.tick_ms = (int)(ev->u.level.tick_len.v / 1000);
	clk.level.t_level = KPLog_Time ();
}

// a snapshot: the first after ENTER ends the level's sign-on; a number skipped (they run from 1, one by one) is a
// snapshot made and never read
static void CLK_SnapshotSeen (const kpnp_client_event *ev)
{
	uint64_t	number = ev->u.snapshot.number.v;

	if (number > clk.last_snap + 1)
	{
		clk.counts.snaps_missed += number - clk.last_snap - 1;
		KPLOG (LA_NET, LL_DEBUG, "kpnp.snaps_missed", "conn=%08x after=%llu number=%llu tick=%llu", clk.conn,
			(unsigned long long)clk.last_snap, (unsigned long long)number, (unsigned long long)ev->u.snapshot.tick.v);
	}
	if (number > clk.last_snap)
		clk.last_snap = number;
	if (clk.level.t_enter && !clk.level.t_snapshot)
	{
		clk.level.t_snapshot = KPLog_Time ();
		CLK_LogLevel ();
	}
}

// what the log events keep of an event: the connection's opening, the level's sign-on and what the connection carried
static void CLK_Note (const kpnp_client_event *ev)
{
	switch (ev->kind)
	{
	case KPNP_CEV_CONNECTED:
		CLK_LogOpen (&ev->u.connected);
		break;
	case KPNP_CEV_LEVEL:
		CLK_LevelBegin (ev);
		break;
	case KPNP_CEV_CLASS:
		clk.level.classes++;
		break;
	case KPNP_CEV_TABLE:
		clk.level.tables++;
		break;
	case KPNP_CEV_TABLE_SET:
		if (clk.level.t_ready)
			clk.counts.table_sets++;
		else
			clk.level.entries++;
		break;
	case KPNP_CEV_BASELINE:
		clk.level.baselines++;
		break;
	case KPNP_CEV_READY:
		clk.level.t_ready = KPLog_Time ();
		break;
	case KPNP_CEV_SNAPSHOT:
		CLK_SnapshotSeen (ev);
		break;
	case KPNP_CEV_EVENT:
		clk.counts.sound_events++;
		break;
	case KPNP_CEV_GAME_BYTES:
		clk.counts.units++;
		break;
	default:
		break;
	}
}

static void CLK_Event (const kpnp_client_event *ev)
{
	clk_close_t	why;
	qboolean	ok = true;

	memset (&why, 0, sizeof(why));
	if (clk.closing && ev->kind != KPNP_CEV_CLOSED)
		return;
	CLK_Note (ev);
	switch (ev->kind)
	{
	case KPNP_CEV_CONNECTED:
		CLK_Retry ();
		break;
	case KPNP_CEV_CLOSED:
		CLK_Closed (&ev->u.closed);
		return;
	case KPNP_CEV_LEVEL:
		ok = CLK_Level (ev, &why);
		break;
	case KPNP_CEV_CLASS:
		ok = CLK_Class (ev, &why);
		break;
	case KPNP_CEV_TABLE:
		ok = CL_KpnpTable (ev, &why);
		break;
	case KPNP_CEV_TABLE_SET:
		ok = CL_KpnpTableSet (ev, &why);
		break;
	case KPNP_CEV_READY:
		ok = CLK_Ready (ev, &why);
		break;
	case KPNP_CEV_SNAPSHOT:
		ok = CLK_Snapshot (ev, &why);
		break;
	case KPNP_CEV_EVENT:
		ok = CL_KpnpEvent (ev, &why);
		break;
	case KPNP_CEV_GAME_BYTES:
		ok = CLK_GameBytes (ev, &why);
		break;
	case KPNP_CEV_DIAGNOSTIC:
		Netkpnp_LogDiag (clk.conn, &ev->u.diagnostic);
		break;
	default:
		ok = CLK_File (ev, &why);	// the level's files; baselines (the library keeps them) and parameters pass
	}
	if (!ok)
		CLK_Close (&why);
}

// the events at a disconnect: only the end of the connection is written down
static void CLK_EventQuiet (const kpnp_client_event *ev)
{
	char	text[KPNP_CLOSE_TEXT_MAX + 1];

	if (ev->kind == KPNP_CEV_CLOSED)
		CLK_LogClosed (&ev->u.closed, text);
}

// takes every event the library has: a library that is not drained holds its connection back. A handler can end the
// connection and with it the object.
static void CLK_Events (void (*handle) (const kpnp_client_event *ev))
{
	kpnp_client_event	ev;

	while (clk.client)
	{
		memset (&ev, 0, sizeof(ev));
		ev.size = sizeof(ev);
		if (kpnp_client_next_event (clk.client, &ev) != KPNP_OK)
			return;
		handle (&ev);
	}
}

/*
==============================================================================

THE CLIENT

==============================================================================
*/

void CL_KpnpInit (void)
{
	cl_kpnp = Cvar_Get ("cl_kpnp", "0", 0);
}

void CL_KpnpWord (int request_len, char *word, int size)
{
	kpnp_word	w;

	if (size > 0)
		word[0] = 0;
	if (clk.open || !cl_kpnp->value)
		CLK_Destroy ();		// (a guard: an object of an earlier attempt or one whose resend failed, or of a setting since turned off)
	if (!cl_kpnp->value || size <= 0 || (!clk.client && !CLK_Create ()))
		return;

	memset (&w, 0, sizeof(w));
	w.size = sizeof(w);
	if (kpnp_client_connect_word (clk.client, (size_t)request_len, &w) != KPNP_OK)
	{
		CLK_Destroy ();
		return;
	}
	if (w.len)
		Com_sprintf (word, size, " %s", w.text);
}

// the connection's identifier, which the accepting answer carries as the server gave it (4.2: "cid=")
static void CLK_Accepted (const char *line)
{
	kpnp_versions		sent;
	kpnp_answer_read	read;

	memset (&sent, 0, sizeof(sent));
	sent.size = sizeof(sent);
	sent.count = 1;
	sent.v[0] = kpnp_proto_ver_of (CLK_VERSION);
	memset (&read, 0, sizeof(read));
	read.size = sizeof(read);
	if (kpnp_answer_classify (kpnp_span_of (line, strlen (line)), &sent, &read) == KPNP_OK)
		clk.conn = read.conn.v;
	clk.accepted = KPLog_Time ();
}

clk_answer_t CL_KpnpAnswer (const char *line, qboolean print)
{
	kpnp_answer_in	in;
	kpnp_answer_out	out;

	if (!clk.client || clk.open)
		return CLK_P32;
	memset (&in, 0, sizeof(in));
	in.size = sizeof(in);
	in.kind = print ? KPNP_AIN_PRINT : KPNP_AIN_CLIENT_CONNECT;
	in.line = line;
	memset (&out, 0, sizeof(out));
	out.size = sizeof(out);
	if (kpnp_client_answer (clk.client, &in, Netkpnp_Now (&clk.clock), &out) != KPNP_OK)
		out.kind = KPNP_AOUT_P32;

	switch (out.kind)
	{
	case KPNP_AOUT_KPNP:
		clk.open = true;
		CLK_Accepted (line);
		return CLK_KPNP;
	case KPNP_AOUT_ABANDON:
	case KPNP_AOUT_STOP:
		CLK_Destroy ();
		Com_Printf (out.kind == KPNP_AOUT_STOP ? "The server refused the connection.\n" :
			"The server's answer cannot be used with KPNP; not connecting.\n");
		CL_Disconnect ();		// (no more connect requests)
		return CLK_ENDED;
	case KPNP_AOUT_IGNORED:
		return CLK_ENDED;
	default:
		CLK_Destroy ();
		return CLK_P32;
	}
}

qboolean CL_KpnpDatagram (void)
{
	kpnp_span	d;

	if (!CL_KpnpActive ())
		return false;
	if (!NET_CompareAdr (net_from, cls.netchan.remote_address))
	{
		Com_DPrintf ("%s: KPNP datagram ignored, not from the server\n", NET_AdrToString (net_from));
		return true;
	}
	d.p = net_message.data;
	d.n = (size_t)net_message.cursize;
	// (a datagram the library refuses ends the connection, and its CLOSED event follows)
	kpnp_client_datagram (clk.client, d, Netkpnp_Now (&clk.clock));
	CLK_Events (CLK_Event);
	return true;
}

void CL_KpnpFrame (void)
{
	if (!CL_KpnpActive ())
		return;
	CLK_ClearChannel ();
	CLK_Retry ();				// (it polls)
	CLK_Events (CLK_Event);		// every frame: an event queued by any poll since the last one is taken here
	CLK_FilesWork ();
}

qboolean CL_KpnpActive (void)
{
	return clk.client && clk.open;
}

uint32_t CL_KpnpConn (void)
{
	return CL_KpnpActive () ? clk.conn : 0;
}

void CL_KpnpCommand (const usercmd_t *cmd)
{
	kpnp_cmd_num	num;
	kpnp_result		r;

	if (!CL_KpnpActive () || clk.closing)
		return;
	r = kpnp_client_command (clk.client, cmd, Netkpnp_Now (&clk.clock), &num);
	if (r == KPNP_OK)
		cls.netchan.outgoing_sequence = (int)num.v + 1;
	else if (r != KPNP_E_CLOSED && r != KPNP_E_STATE)
		Com_DPrintf ("KPNP: the command was not sent (%d)\n", (int)r);
	CLK_Poll ();
}

// (called from inside a handler, by CL_ParseLegacy: it must not drain the events)
void CL_KpnpConsole (const char *text)
{
	if (!CL_KpnpActive () || clk.closing)
		return;
	if (strlen (text) > KPNP_COMMAND_TEXT_MAX || clk.console[0])
	{
		Com_Printf ("The command was not sent to the server.\n");
		return;
	}
	strcpy (clk.console, text);
	CLK_Retry ();
}

void CL_KpnpUserinfo (const char *info)
{
	if (!CL_KpnpActive () || clk.closing)
		return;
	if (strlen (info) > KPNP_USERINFO_MAX)
	{
		Com_Printf ("The user information was not sent to the server.\n");
		return;
	}
	strcpy (clk.userinfo, info);
	CLK_Retry ();
}

void CL_KpnpDisconnect (void)
{
	int		step;

	if (!clk.client)
		return;
	if (clk.open)
	{
		// the CLOSE copies, the library's clock moved on by the time between them rather than waited for
		kpnp_client_close (clk.client, kpnp_close_reason_of (KPNP_CLOSE_FINISHED), "");
		for (step = 0; step < NETKPNP_CLOSE_COPIES; step++)
		{
			CLK_Poll ();
			CLK_Events (CLK_EventQuiet);
			Netkpnp_Advance (&clk.clock, NETKPNP_COPY_MS);
		}
	}
	CLK_Destroy ();
}
