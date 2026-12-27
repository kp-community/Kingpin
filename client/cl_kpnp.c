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
(1, the default: the connect request offers KPNP; 0: protocol 32 only). One object serves one connection attempt, from
its connect word to the end of the connection, or one demo's play (a demo player, whose events take the same handlers as
a connection's). This file holds the object, sends what the library polls out and takes its events; cl_kpnpstate.c
makes the client's state of what an event gives, and a state call that refuses closes the connection here (ends a demo's
play). The connection's channel is set up as protocol 32's is, for its address and its counters, and never
sent. cl_kpnp_null.c stands in for this file in a build without libkpnp.
*/
#include <limits.h>

#include "cl_kpnp.h"
#include "cl_files.h"
#include "../qcommon/movecode.h"
#include "../qcommon/movelevel.h"
#include "kpnp/codec/negotiate.h"

#define	CLK_MAX_TABLE_BYTES	(4 * 1024 * 1024)	// the table values a level may hold (KP-RFC 0003 4.5's default)
#define	CLK_MAX_MANIFEST	(1024 * 1024)		// a level's manifest
#define	CLK_VERSION			1					// the KPNP version the connect word offers
#define	CLK_RESUME_PIECE	(16 * 1024)			// a resumed fetch's held bytes are given back in pieces of this size,
#define	CLK_RESUME_FRAME	(1024 * 1024)		// and at most this many a frame
#define	CLK_FETCH_RATE		2000000				// the rate stated while fetching a level's files when max_download_rate is 0 (B/s)
#define	CLK_RATE			40000				// the rate stated in play while rate is at its default (B/s): a crowded fight needs
												// more than protocol 32's 25000
#define	CLK_RATE_MIN		2500				// the least rate stated: a peer reads a lower one as this (KP-RFC 0003 4.5)
#define	CLK_ACK_DELAY_MS	5					// the most the client holds back an acknowledgement: the server keeps one
												// piece of a file unacknowledged, so a fetch runs at a piece per round trip

static struct
{
	kpnp_client		*client;		// NULL: no attempt
	kpnp_demo_player	*player;	// NULL: no demo plays (and a demo's play has no client of its own: never both)
	qboolean		open;			// the server accepted a KPNP connection
	qboolean		closing;		// closed from here: the CLOSED event is awaited
	qboolean		cleared;		// "not sent over KPNP" has been said this level
	qboolean		entered;		// the level's map is loaded and its ENTER sent: its snapshots can be read
	uint64_t		rate;			// the rate the library was given last: the HELLO's, then each PARAM's (CLK_Rate)
	kpnp_level_serial	held;		// the READY of a level that waits for its fetches; 0: none
	kpnp_file_answer	*answers;	// the level's file answers, in order; from answered on the library has not taken them
	int				num_answers, answered, max_answers;
	int				answers_waited;	// the times an answer waited for the library's room this level (the kpnp.files event)
	struct
	{
		qboolean			on;		// a FILE_RESUME's held bytes are being given back
		kpnp_level_serial	serial;
		kpnp_entry_ix		entry;
		int					from, given;
		int					piece;	// the bytes in clk_piece the library has not taken yet
	} resume;
	netkpnp_clock_t	clock;
	char			userinfo[KPNP_USERINFO_MAX + 1];	// the user information the library has not yet taken
	char			console[KPNP_COMMAND_TEXT_MAX + 1];	// the console command it has not yet taken
	uint32_t		conn;			// the connection's identifier, as the server's accepting answer gives it
	double			accepted;		// KPLog_Time of that answer
	uint64_t		last_snap;		// the number of the newest snapshot read
	msgk_level_log_t	level;		// the current level's sign-on, for its kpnp.level event
	msgk_counts_t	counts;			// what the connection carried, for its kpnp.closed event
	qboolean		movecode;		// the movement modules' extension is active on the connection
	struct
	{
		char		name[KPNP_NAME_MAX + 1];	// the current level's movement (7.1)
		byte		id[KPNP_MOVE_ID_MAX];		// and its identity, idlen bytes
		int			idlen;
	} move;
} clk;

static cvar_t			*cl_kpnp;
static byte				clk_legacy[CLK_MAX_MESSAGE];	// the game's unit being parsed, copied out of the library's span
static byte				clk_piece[CLK_RESUME_PIECE];	// a piece of a resumed fetch's held bytes

// a connection is open: the library calls on clk.client are made. While a demo plays there is no client, and none are.
static qboolean CLK_Live (void)
{
	return clk.client && clk.open;
}

/*
==============================================================================

THE OBJECT

==============================================================================
*/

/*
The rate stated in play (KP-RFC 0003 4.5): the player's rate, from CLK_RATE_MIN to the most 4.5 allows. While rate is at
its default, which protocol 32 servers are asked for, CLK_RATE: a player can still set a lower one.
*/
static uint64_t CLK_PlayRate (void)
{
	if (!strcmp (rate->string, CL_RATE_DEFAULT))
		return CLK_RATE;
	if (!(rate->value > CLK_RATE_MIN))		// (a value that is not a number too)
		return CLK_RATE_MIN;
	return rate->value < (float)UINT32_MAX ? (uint64_t)rate->value : UINT32_MAX;	// (2^32 as a float)
}

static void CLK_Limits (kpnp_limits *l)
{
	memset (l, 0, sizeof(*l));
	l->size = sizeof(*l);
	l->mtu = NETKPNP_MTU;
	l->rate = kpnp_rate_of (CLK_PlayRate ());
	l->window = NETKPNP_WINDOW;
	l->max_message = CLK_MAX_MESSAGE;
	l->max_table_bytes = CLK_MAX_TABLE_BYTES;
	l->max_manifest = CLK_MAX_MANIFEST;
	l->ack_delay = kpnp_dur_of_ms (CLK_ACK_DELAY_MS);
	l->max_entities = MAX_EDICTS;
	l->max_classes = 64;
	l->max_tables = CLK_MAX_TABLES;
	l->max_table_entries = KPNP_TABLE_ENTRIES;
	l->history = 32;
	l->max_parts = 32;
}

static void CLK_Destroy (void)
{
	CLD_RecordEnd (clk.client);
	CLD_PlayEnd ("disconnect");		// (already ended on a disconnect: a guard's destroy ends it too)
	kpnp_client_destroy (clk.client);
	kpnp_demo_player_destroy (clk.player);
	free (clk.answers);
	memset (&clk, 0, sizeof(clk));
	Movelevel_ClientClear ();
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

	if (!Netkpnp_Usable ())
		return false;
	CLK_Limits (&limits);
	Netkpnp_Ports (&alloc, &rnd);

	memset (&cfg, 0, sizeof(cfg));
	cfg.size = sizeof(cfg);
	cfg.limits = &limits;
	cfg.alloc = &alloc;
	cfg.random = &rnd;
	cfg.level_arena_budget = 0;		// the library's default, sized from the limits: a ceiling, memory is taken as a level needs it
	cfg.keep_table_values = 1;		// so that a recording can start in a level
	cfg.software = NETKPNP_SOFTWARE;
	cfg.versions = &version;
	cfg.version_count = 1;
	cfg.ext = Netkpnp_Extensions (cl_movecode->value != 0 ? NETKPNP_OFFER_MOVEMENT : 0, &cfg.ext_count);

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
	clk.rate = limits.rate.v;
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
	if (!clk.client)
		return;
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

// the end of a demo's play, by the player's own end or the client's refusal: its line, its demo.play event, the
// connection ended, and then the text of nextserver run (the player's own setting, taken first) as a protocol 32 demo's
// end runs it. A client that leaves play by its own path (CL_Disconnect) neither runs nor clears it.
static void CLK_PlayEnd (const char *line, const char *cause)
{
	char	*next = Cvar_VariableString ("nextserver");

	if (line[0])
		Com_Printf ("%s\n", line);
	if (next[0])
	{
		Cbuf_AddText (next);
		Cbuf_AddText ("\n");
	}
	Cvar_Set ("nextserver", "");
	CLD_PlayEnd (cause);
	CL_Drop ();
}

// closes the connection and sends its CLOSE; the CLOSED event ends it. A demo's play ends with the refusal's line.
static void CLK_Close (const clk_close_t *why)
{
	kpnp_result	r;

	if (clk.player)
	{
		CLK_PlayEnd (why->text, "state");
		return;
	}
	r = kpnp_client_close (clk.client, why->reason, why->text);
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

// the close text, cut to KPNP_CLOSE_TEXT_MAX, into text (KPNP_CLOSE_TEXT_MAX + 1 bytes)
static void CLK_CloseText (const kpnp_ev_closed *c, char *text)
{
	size_t	n = c->text.n < KPNP_CLOSE_TEXT_MAX ? c->text.n : KPNP_CLOSE_TEXT_MAX;

	if (n)
		memcpy (text, c->text.p, n);
	text[n] = 0;
}

// copies the close text into text (KPNP_CLOSE_TEXT_MAX + 1 bytes), and writes the wide event of a connection's end before
// anything destroys the object: the summary's pointers end with it. A datagram that closes with KPNP_E_NOMEM (a snapshot
// with no base that does not fit the level's memory) arrives here as a close for a failure of the client's own.
static void CLK_LogClosed (const kpnp_ev_closed *c, char *text)
{
	char					diag[1024], end[64], counts[512];
	const kpnp_conn_stats	*st;

	CLK_CloseText (c, text);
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
		CL_FilesEnd ();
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

#define	CLK_ANY	0xffffffffu

// how a demo's play ended, by the CLOSED event's cause and the diagnostic: the line for the player (the text of the
// recorded CLOSE, or of the refusal, follows it) and the demo.play event's word
static const struct
{
	uint32_t	cause, diag;
	const char	*tag, *words;
} clk_ends[] =
{
	{ KPNP_CAUSE_DEMO, 0, "end", "The demo ended." },
	{ KPNP_CAUSE_DEMO, KPNP_DIAG_DEMO_CUT, "cut", "The demo file is cut short: play ended at its last whole record." },
	{ KPNP_CAUSE_DEMO, KPNP_DIAG_DEMO_BROKEN, "broken", "The demo file has a malformed record: play ended before it." },
	{ KPNP_CAUSE_DEMO, KPNP_DIAG_DEMO_EXT, "extension", "The demo uses an extension this client lacks." },
	{ KPNP_CAUSE_DEMO, KPNP_DIAG_DEMO_LIMIT, "limit", "The demo goes beyond a limit of this client's: play ended there." },
	{ KPNP_CAUSE_PEER, CLK_ANY, "peer_close", "The recorded connection was closed" },
	{ KPNP_CAUSE_PROTOCOL, KPNP_DIAG_DEMO_REFUSED, "refused", "The file is not a KPNP demo" },
	{ KPNP_CAUSE_PROTOCOL, KPNP_DIAG_DEMO_ORDER, "refused", "The file is not a KPNP demo" },
	{ KPNP_CAUSE_PROTOCOL, CLK_ANY, "protocol", "The demo breaks the protocol" },
	{ CLK_ANY, CLK_ANY, "fault", "The demo could not be played" }
};

// the demo player's CLOSED event
static void CLK_PlayEnded (const kpnp_ev_closed *c)
{
	char	text[KPNP_CLOSE_TEXT_MAX + 1], line[KPNP_CLOSE_TEXT_MAX + 128];
	int		i = 0;

	CLK_CloseText (c, text);
	while ((clk_ends[i].cause != c->cause && clk_ends[i].cause != CLK_ANY)
		|| (clk_ends[i].diag != c->summary->close_diag && clk_ends[i].diag != CLK_ANY))
		i++;
	if (text[0])
		Com_sprintf (line, sizeof(line), "%s: %s", clk_ends[i].words, text);
	else
		Com_sprintf (line, sizeof(line), "%s", clk_ends[i].words);
	CLK_PlayEnd (line, clk_ends[i].tag);
}

// a closed connection's or a demo's end
static void CLK_Ended (const kpnp_ev_closed *c)
{
	if (clk.player)
		CLK_PlayEnded (c);
	else
		CLK_Closed (c);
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

// ENTER: tells the server a live connection's level is loaded. A demo's level counts as entered.
static kpnp_result CLK_Enter (kpnp_level_serial serial)
{
	return clk.player ? KPNP_OK : kpnp_client_enter (clk.client, serial);
}

// the LEVEL names a movement module, on a classic level or a wide one
static qboolean CLK_NamesModule (void)
{
	return !strcmp (clk.move.name, MOVELEVEL_MODULE) || !strcmp (clk.move.name, MOVELEVEL_MODULE_WIDE);
}

/*
The movement the level names is selected for prediction (movelevel.h); on a wide level (cl.movement) the prediction runs
it wide, the engine's own or a module. Where the movement modules' extension is active and the level names a module, a
client that does not end up running it cannot play the level, as it cannot without its map: the connection closes,
naming the module and why. A demo's play predicts as it always has: its positions are the recording's.
*/
static qboolean CLK_Movement (clk_close_t *why)
{
	char		path[MAX_QPATH], reason[KPNP_CLOSE_TEXT_MAX + 1];
	qboolean	module = CLK_NamesModule ();

	if (clk.player)
		return true;
	if (cl.movement == CL_MOVE_WIDE && !module)		// the engine's own move, run wide
		return Movelevel_ClientSelect (MOVELEVEL_PMOVE, NULL, 0, clk.movecode, reason, sizeof(reason));
	if (Movelevel_ClientSelect (module ? MOVELEVEL_MODULE : clk.move.name, clk.move.id, clk.move.idlen, clk.movecode,
		reason, sizeof(reason)) || !clk.movecode || !module)
		return true;
	if (clk.move.idlen != SHA256_BYTES)
		return CL_KpnpRefuse (why, KPNP_CLOSE_FILE, "this client cannot run the level's movement module: %s", reason);
	Movecode_StorePath (clk.move.id, path, sizeof(path));
	return CL_KpnpRefuse (why, KPNP_CLOSE_FILE, "this client cannot run the level's movement module %s: %s", path, reason);
}

// the first brush model the level's table names that the map does not have, or NULL (CM_InlineModel ends the level on a
// number the map does not have, and the refresh looks the models up)
static const char *CLK_MissingBrushModel (void)
{
	const char	*name;
	int			i;

	for (i = 1; i < cl.num_models && RT_WalkOn (RT_MODELS, i, CL_TableName (RT_MODELS, i)); i++)
	{
		name = CL_TableName (RT_MODELS, i);
		if (name[0] == '*' && (atoi (name + 1) < 1 || atoi (name + 1) >= CM_NumInlineModels ()))
			return name;
	}
	return NULL;
}

// the level is loaded here, once its files are held or fetched: its map must be found, installed or fetched, and be the
// same as the server's, and the movement it names must be one the client can run
static qboolean CLK_Load (kpnp_level_serial serial, clk_close_t *why)
{
	char		*map = cl.configstrings[CS_MODELS+1];
	const char	*missing;
	unsigned	checksum;
	kpnp_result	r;

	CL_FilesLog (clk.answers_waited);
	if (!map[0] || FS_LoadFile (map, NULL) < 0)
		return CL_KpnpRefuse (why, KPNP_CLOSE_FILE, "the map %s is not installed", map);
	if (!CL_LoadLevel (&checksum))
	{
		if (!clk.player)
			CL_FileDiffers (map);
		return CL_KpnpRefuse (why, KPNP_CLOSE_FILE, "the map %s differs from the server's", map);
	}
	missing = CLK_MissingBrushModel ();
	if (missing)
		return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "the map has no brush model %s", missing);
	if (!CLK_Movement (why))
		return false;
	cl_redl_map[0] = 0;
	CL_RegisterSounds ();
	CL_PrepRefresh ();
	r = CLK_Enter (serial);
	clk.entered = r == KPNP_OK;
	if (clk.entered)
		clk.level.t_enter = KPLog_Time ();
	// KPNP_E_STATE: a later LEVEL, read already, replaced this one before its ENTER; its events follow
	if (r != KPNP_OK && r != KPNP_E_CLOSED && r != KPNP_E_STATE)
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "the level could not be entered (%d)", (int)r);
	return true;
}

// the level's files are not all held yet: an answer waits for the library, or a fetch is queued or running
static qboolean CLK_FilesWaiting (void)
{
	return clk.answered < clk.num_answers || CL_FilesPending ();
}

// READY: the level loads now, or once its fetches have ended (CLK_FilesWork)
static qboolean CLK_Ready (const kpnp_client_event *ev, clk_close_t *why)
{
	if (!CLK_FilesWaiting ())
		return CLK_Load (ev->u.ready.serial, why);
	clk.held = ev->u.ready.serial;
	return true;
}

// gives the library the answers it has not taken, in order: the order of the answers is the order of the fetches.
// false: one was refused
static qboolean CLK_Answers (clk_close_t *why)
{
	kpnp_file_answer	*a;
	kpnp_result			r;

	for (; clk.answered < clk.num_answers; clk.answered++)
	{
		a = &clk.answers[clk.answered];
		r = kpnp_client_file_answer (clk.client, a);
		if (r == KPNP_E_BUFFER)
		{
			clk.answers_waited++;
			return true;		// (the next frame, after its events are taken)
		}
		if (r == KPNP_E_INVALID)
			return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "the file entry %u could not be answered", (unsigned)a->entry.v);
		if (r != KPNP_OK && a->answer == KPNP_FILE_FETCH)
			CL_FileFailed (a->entry.v, "it could not be asked for");
	}
	clk.num_answers = clk.answered = 0;
	return true;
}

// an answer for the library, after those it has not taken yet
static qboolean CLK_Answer (const kpnp_file_answer *a, clk_close_t *why)
{
	kpnp_file_answer	*grown;
	int					max;

	if (clk.num_answers == clk.max_answers)
	{
		max = clk.max_answers ? clk.max_answers * 2 : 64;
		grown = realloc (clk.answers, sizeof(*grown) * (size_t)max);
		if (!grown)
			return CL_KpnpRefuse (why, KPNP_CLOSE_CANNOT_HOLD, "the client has no memory for the level's file list");
		clk.answers = grown;
		clk.max_answers = max;
	}
	clk.answers[clk.num_answers++] = *a;
	return CLK_Answers (why);
}

// the server's address, which the total of what it makes the client fetch counts against
static unsigned CLK_Address (void)
{
	const byte	*ip = cls.netchan.remote_address.ip;

	return (unsigned)ip[0] << 24 | (unsigned)ip[1] << 16 | (unsigned)ip[2] << 8 | ip[3];
}

// a FILE_WANT's entry is the movement module the LEVEL names: on a live connection to another machine (a local one runs the
// server's own module) where the extension is active, its hash is the level's move_id
static qboolean CLK_CodeEntry (const kpnp_client_event *ev)
{
	return !clk.player && clk.movecode && !NET_IsLocalAddress (cls.netchan.remote_address)
		&& CLK_NamesModule () && clk.move.idlen == SHA256_BYTES
		&& !memcmp (ev->u.file_want.hash.b, clk.move.id, SHA256_BYTES);
}

// a FILE_WANT's entry in the engine's types; false: it is skipped before anything is looked up (a path the library refuses
// or the engine cannot hold, a size the engine cannot count)
static qboolean CLK_FileEntry (const kpnp_client_event *ev, cl_fileentry_t *e)
{
	kpnp_path	path;

	memset (e, 0, sizeof(*e));
	if (ev->u.file_want.path.len >= MAX_QPATH || ev->u.file_want.file_size > INT_MAX
		|| kpnp_path_check (&ev->u.file_want.path, &path) != KPNP_OK)
	{
		Com_DPrintf ("KPNP: the file entry %u is skipped: its path or size cannot be used\n",
			(unsigned)ev->u.file_want.entry.v);
		return false;
	}
	memcpy (e->path, path.text, path.len);
	e->entry = ev->u.file_want.entry.v;
	e->serial = (unsigned)ev->u.file_want.serial.v;
	e->length = (int)ev->u.file_want.file_size;
	memcpy (e->hash.b, ev->u.file_want.hash.b, sizeof(e->hash.b));
	e->needed = (ev->u.file_want.flags & KPNP_MANIFEST_NEEDED) != 0;
	e->in_band = !clk.player && (ev->u.file_want.flags & KPNP_MANIFEST_IN_BAND) != 0;	// (a demo's file is never fetched)
	e->code = CLK_CodeEntry (ev);
	return true;
}

// FILE_WANT: held, fetched or skipped (cl_files.c)
static qboolean CLK_FileWant (const kpnp_client_event *ev, clk_close_t *why)
{
	cl_fileentry_t		e;
	kpnp_file_answer	a;
	cl_answer_t			answer = CLF_SKIP;
	int					from = 0;

	if (CLK_FileEntry (ev, &e))
		answer = CL_FileWant (&e, CLK_Address (), &from);
	// a recording's manifest takes no answer: nothing is fetched or written, and a file the level needs that is not held
	// with its hash ends play, as the server would close a connection that cannot hold it
	if (clk.player)
		return answer == CLF_HAVE || !(ev->u.file_want.flags & KPNP_MANIFEST_NEEDED)
			|| CL_KpnpRefuse (why, KPNP_CLOSE_FILE, "the demo needs %s, which is not held here",
				e.path[0] ? e.path : "a file whose name this client cannot use");
	memset (&a, 0, sizeof(a));
	a.size = sizeof(a);
	a.entry = ev->u.file_want.entry;
	a.serial = ev->u.file_want.serial;
	a.answer = answer == CLF_HAVE ? KPNP_FILE_HAVE : answer == CLF_FETCH ? KPNP_FILE_FETCH : KPNP_FILE_SKIP;
	a.from = kpnp_file_off_of ((uint64_t)from);
	return CLK_Answer (&a, why);
}

// FILE_FAILED: the fetch's partial file is dropped, and the player told why
static void CLK_FileFailed (const kpnp_client_event *ev)
{
	char	why[128];
	size_t	n = ev->u.file_failed.why.n < sizeof(why) ? ev->u.file_failed.why.n : sizeof(why) - 1;

	if (n)
		memcpy (why, ev->u.file_failed.why.p, n);
	why[n] = 0;
	CL_FileFailed (ev->u.file_failed.entry.v, why);
}

// FILE_RESUME: the bytes held of the entry are given back from the next frame (CLK_Resume)
static void CLK_ResumeBegin (const kpnp_client_event *ev)
{
	memset (&clk.resume, 0, sizeof(clk.resume));
	clk.resume.on = true;
	clk.resume.serial = ev->u.file_resume.serial;
	clk.resume.entry = ev->u.file_resume.entry;
	clk.resume.from = (int)ev->u.file_resume.from.v;	// (at most the size the entry was answered with)
}

// the bytes held cannot be given back: the library fetches the entry from 0
static void CLK_ResumeFail (void)
{
	kpnp_file_ref	f;

	memset (&f, 0, sizeof(f));
	f.size = sizeof(f);
	f.entry = clk.resume.entry;
	f.serial = clk.resume.serial;
	kpnp_client_file_fail (clk.client, &f);
	clk.resume.on = false;
}

// gives back the bytes held of a resumed fetch, from 0, for the library's check of the whole file before it asks for the
// rest; at most CLK_RESUME_FRAME a frame
static void CLK_Resume (void)
{
	kpnp_file_chunk	c;
	unsigned		entry = 0;
	int				offset = 0, sent = 0;
	kpnp_result		r;

	while (clk.resume.on && clk.resume.given < clk.resume.from && sent < CLK_RESUME_FRAME)
	{
		if (!clk.resume.piece)
		{
			clk.resume.piece = CL_FileResumeBytes (&entry, &offset, clk_piece, sizeof(clk_piece));
			if (clk.resume.piece <= 0 || entry != clk.resume.entry.v || offset != clk.resume.given)
			{
				CLK_ResumeFail ();
				return;
			}
		}
		memset (&c, 0, sizeof(c));
		c.size = sizeof(c);
		c.entry = clk.resume.entry;
		c.serial = clk.resume.serial;
		c.offset = kpnp_file_off_of ((uint64_t)clk.resume.given);
		c.data = kpnp_span_of (clk_piece, (size_t)clk.resume.piece);
		r = kpnp_client_file_bytes (clk.client, &c);
		if (r == KPNP_E_BUFFER)
			return;		// (the next frame, after its events are taken)
		clk.resume.on = r == KPNP_OK;		// (otherwise the fetch is over: a new level, or the connection's end)
		clk.resume.given += clk.resume.piece;
		sent += clk.resume.piece;
		clk.resume.piece = 0;
	}
	if (clk.resume.given >= clk.resume.from)
		clk.resume.on = false;
}

// the level's file events; any other kind passes
static qboolean CLK_File (const kpnp_client_event *ev, clk_close_t *why)
{
	if (clk.player && ev->kind != KPNP_CEV_FILE_WANT)
		return true;		// a demo's file bytes are not written
	switch (ev->kind)
	{
	case KPNP_CEV_FILE_WANT:
		return CLK_FileWant (ev, why);
	case KPNP_CEV_FILE_DATA:
		CL_FileData (ev->u.file_data.entry.v, (int)ev->u.file_data.offset.v, ev->u.file_data.data.p,
			(int)ev->u.file_data.data.n);
		return true;
	case KPNP_CEV_FILE_DONE:
		if (!CL_FileDone (ev->u.file_done.entry.v))
			return CL_KpnpRefuse (why, KPNP_CLOSE_FILE, "a file the level needs could not be written");
		return true;
	case KPNP_CEV_FILE_FAILED:
		CLK_FileFailed (ev);
		return true;
	case KPNP_CEV_FILE_RESUME:
		CLK_ResumeBegin (ev);
		return true;
	case KPNP_CEV_FILE_HTTP:
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "a file to fetch over HTTP, which this client did not offer");
	default:
		return true;
	}
}

/*
The rate to state: while a fetch of the level's files is queued or running a higher one, max_download_rate when it is set
(from CLK_RATE_MIN), else CLK_FETCH_RATE, as protocol 32's downloads are held to max_download_rate alone; otherwise the
rate of play.
*/
static uint64_t CLK_WantedRate (qboolean fetching)
{
	if (!fetching)
		return CLK_PlayRate ();
	if (max_download_rate->value > 0 && max_download_rate->value < (float)UINT32_MAX)	// (2^32 as a float)
		return max_download_rate->value > CLK_RATE_MIN ? (uint64_t)max_download_rate->value : CLK_RATE_MIN;
	return CLK_FETCH_RATE;
}

// each frame: a rate other than the one stated last is stated (PARAM, 4.6), so a change of the player's rate reaches the
// server during play, and a fetch's end goes back to the rate of play; its kpnp.rate event
static void CLK_Rate (void)
{
	const qboolean		fetching = CL_FilesPending ();
	const uint64_t		want = CLK_WantedRate (fetching);
	kpnp_param_change	p;

	if (want == clk.rate)
		return;
	memset (&p, 0, sizeof(p));
	p.size = sizeof(p);
	p.has_rate = 1;
	p.rate = kpnp_rate_of (want);
	if (kpnp_client_param (clk.client, &p) != KPNP_OK)
		return;		// (again next frame)
	clk.rate = want;
	KPLOG (LA_NET, LL_INFO, "kpnp.rate", "conn=%08x rate=%llu fetching=%d", clk.conn, (unsigned long long)want, fetching);
}

// each frame: the answers the library could not take, a resume's held bytes, and the load of a level that waited for its
// fetches once none is queued or running
static void CLK_FilesWork (void)
{
	kpnp_level_serial	serial = clk.held;
	clk_close_t			why;

	if (!clk.client || clk.closing)
		return;
	memset (&why, 0, sizeof(why));
	if (!CLK_Answers (&why))
	{
		CLK_Close (&why);
		return;
	}
	CLK_Resume ();
	CLK_Rate ();
	if (!serial.v || CLK_FilesWaiting ())
		return;
	clk.held.v = 0;
	if (!CLK_Load (serial, &why))
		CLK_Close (&why);
}

/*
A LEVEL: the client's state starts again for it, and the answers and fetches of the level before end. A later one on the
connection (serials count from 1) is a level change, which shows the loading plaque as protocol 32's does.
*/
static qboolean CLK_Level (const kpnp_client_event *ev, clk_close_t *why)
{
	if (ev->u.level.serial.v > 1)
		SCR_BeginLoadingPlaque ();
	clk.cleared = false;
	clk.entered = false;
	clk.held.v = 0;
	clk.num_answers = clk.answered = clk.answers_waited = 0;
	memset (&clk.resume, 0, sizeof(clk.resume));
	CL_FilesLevel ((unsigned)ev->u.level.serial.v);
	if (!CL_KpnpLevel (ev, why))
		return false;
	cl.attractloop = clk.player != NULL;	// as a protocol 32 demo's serverdata sets it
	return true;
}

// a snapshot of a level that is entered: until then the map that sizes its area bits may not be loaded. Its rows are read
// from the connection's client, or from the one inside the demo's player.
static qboolean CLK_Snapshot (const kpnp_client_event *ev, clk_close_t *why)
{
	if (!clk.entered)
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "a snapshot before the level was entered");
	return CL_KpnpSnapshot (clk.player ? kpnp_demo_player_client (clk.player) : clk.client, ev, &clk.counts, why);
}

// the commands a demo's stuffed text asks the server for are dropped: there is no server
static void CLK_NoServer (const char *command)
{
}

// a command a server's stuffed text asks for goes through the command buffer as the "cmd" line a protocol 32 client
// runs, so that cvar macros are filled in (and the player's private cvars refused) before it is sent
static void CLK_ServerCommand (const char *command)
{
	char	line[KPNP_COMMAND_TEXT_MAX + 8];

	Com_sprintf (line, sizeof(line), "cmd %s\n", command);
	Cbuf_AddServerText (line);
}

// the game's bytes: protocol 32 messages (LEGACY), or the items of the game's write calls (GAMEDATA, 9.3), parsed from a
// copy (an error that drops the connection destroys the object)
static qboolean CLK_GameBytes (const kpnp_client_event *ev, clk_close_t *why)
{
	kpnp_span	unit = ev->u.game_bytes.unit;
	qboolean	gamedata = ev->u.game_bytes.kind == KPNP_GB_GAMEDATA;

	if (!gamedata && ev->u.game_bytes.kind != KPNP_GB_LEGACY)
		return true;
	if (unit.n > sizeof(clk_legacy))
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "game bytes longer than the client takes");
	if (unit.n)
		memcpy (clk_legacy, unit.p, unit.n);
	switch (CL_ParseLegacy (clk_legacy, (int)unit.n, gamedata ? MSG_KpnpGameDataItem : NULL,
		clk.player ? CLK_NoServer : CLK_ServerCommand))
	{
	case LEGACY_BAD:
		return CL_KpnpRefuse (why, KPNP_CLOSE_PROTOCOL, "game bytes that are not protocol 32 messages");
	case LEGACY_DISCONNECT:
		return CL_KpnpRefuse (why, KPNP_CLOSE_FINISHED, clk.player ? "The recorded server disconnected." : "");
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

// the movement a LEVEL names, kept for CLK_Movement (the library gives at most KPNP_MOVE_ID_MAX bytes of identity)
static void CLK_LevelMovement (const kpnp_client_event *ev)
{
	size_t	n = ev->u.level.move_id.n < sizeof(clk.move.id) ? ev->u.level.move_id.n : sizeof(clk.move.id);

	Com_sprintf (clk.move.name, sizeof(clk.move.name), "%s", ev->u.level.movement.text);
	if (n)
		memcpy (clk.move.id, ev->u.level.move_id.p, n);
	clk.move.idlen = (int)n;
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
	CLK_LevelMovement (ev);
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
		if (!clk.player)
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
		CLD_RecordSnapshot ();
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
		clk.movecode = Netkpnp_HasExtension (&ev->u.connected, NETKPNP_EXT_MOVECODE);
		CLK_Retry ();
		break;
	case KPNP_CEV_CLOSED:
		CLK_Ended (&ev->u.closed);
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

// the next event of the connection's client or of the demo's player (when its time has come); false: none now
static qboolean CLK_Next (kpnp_client_event *ev)
{
	memset (ev, 0, sizeof(*ev));
	ev->size = sizeof(*ev);
	if (clk.player)
		return CLD_PlayNext (clk.player, ev);
	return kpnp_client_next_event (clk.client, ev) == KPNP_OK;
}

// takes every event the library has: a library that is not drained holds its connection back. A handler can end the
// connection and with it the object.
static void CLK_Events (void (*handle) (const kpnp_client_event *ev))
{
	kpnp_client_event	ev;

	while (clk.client || clk.player)
	{
		if (!CLK_Next (&ev))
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
	cl_kpnp = Cvar_Get ("cl_kpnp", "1", 0);
	Netkpnp_Usable ();		// at start-up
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
	if (!CLK_Live ())
		return true;		// (a demo's play takes no datagram)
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
	CLD_RecordTake (clk.client);
	return true;
}

// a demo's play: its clock moves on and the events whose time has come are taken. False: no demo plays.
static qboolean CLK_PlayFrame (void)
{
	if (!clk.player)
		return false;
	CLD_PlayFrame ();
	CLK_Events (CLK_Event);
	return true;
}

void CL_KpnpFrame (void)
{
	if (!CL_KpnpActive () || CLK_PlayFrame ())
		return;
	CLK_ClearChannel ();
	CLK_Retry ();				// (it polls)
	CLK_Events (CLK_Event);		// every frame: an event queued by any poll since the last one is taken here
	CLK_FilesWork ();
	CLD_RecordTake (clk.client);
}

qboolean CL_KpnpActive (void)
{
	return CLK_Live () || clk.player;
}

qboolean CL_KpnpWakeDue (void)
{
	return CLK_Live () && Netkpnp_Now (&clk.clock).v >= kpnp_client_wake (clk.client).v;
}

uint32_t CL_KpnpConn (void)
{
	return CLK_Live () ? clk.conn : 0;
}

void CL_KpnpCommand (const usercmd_t *cmd)
{
	kpnp_cmd_num	num;
	kpnp_result		r;

	if (!CLK_Live () || clk.closing)
		return;
	r = kpnp_client_command (clk.client, cmd, Netkpnp_Now (&clk.clock), &num);
	if (r == KPNP_OK)
		cls.netchan.outgoing_sequence = (int)num.v + 1;
	else if (r != KPNP_E_CLOSED && r != KPNP_E_STATE)
		Com_DPrintf ("KPNP: the command was not sent (%d)\n", (int)r);
	CLK_Poll ();
}

void CL_KpnpConsole (const char *text)
{
	if (!CLK_Live () || clk.closing)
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
	if (!CLK_Live () || clk.closing)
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
	if (!clk.client && !clk.player)
		return;
	CLD_PlayEnd ("disconnect");		// (the one event of a demo's play, whoever ends it first)
	if (clk.open)
	{
		// the CLOSE copies: the connection is polled at each time the library wakes for, its clock moved on to it rather
		// than waited for, until it has ended
		kpnp_client_close (clk.client, kpnp_close_reason_of (KPNP_CLOSE_FINISHED), "");
		do
		{
			CLK_Poll ();
			CLK_Events (CLK_EventQuiet);
		} while (Netkpnp_AdvanceTo (&clk.clock, kpnp_client_wake (clk.client)));
	}
	CLK_Destroy ();
}

qboolean CL_KpnpRecord (const char *path)
{
	return CLK_Live () && CLD_RecordStart (clk.client, path, Netkpnp_Now (&clk.clock));
}

void CL_KpnpStopRecord (void)
{
	if (clk.client)
		CLD_RecordStop (clk.client);
}

qboolean CL_KpnpRecording (void)
{
	return CLD_Recording ();
}

// makes the demo's player and binds the engine's rows to the classes; false for a failure (the caller destroys what was made)
static qboolean CLK_PlayCreate (void)
{
	const kpnp_class_bind		*binds;
	size_t						nbinds;
	kpnp_demo_player_config		cfg;
	kpnp_limits					limits;
	kpnp_allocator				alloc;
	kpnp_random					rnd;
	kpnp_result					r;

	CLK_Limits (&limits);
	limits.mtu = limits.window = limits.max_message = 0;		// a player states only what it can hold, no connection's figures
	limits.rate = kpnp_rate_of (0);
	limits.ack_delay = kpnp_dur_of_ms (0);
	Netkpnp_Ports (&alloc, &rnd);
	memset (&cfg, 0, sizeof(cfg));
	cfg.size = sizeof(cfg);
	cfg.limits = &limits;
	cfg.alloc = &alloc;
	cfg.level_arena_budget = 0;		// the library's default, sized from the limits: a ceiling, memory is taken as a level needs it
	cfg.max_message = CLK_MAX_MESSAGE;
	r = kpnp_demo_player_create (&cfg, &clk.player);
	if (r == KPNP_OK)
	{
		binds = MSG_KpnpBinds (&nbinds);
		r = kpnp_demo_player_bind (clk.player, binds, nbinds);
	}
	if (r != KPNP_OK)
		Com_Printf ("KPNP: the demo could not be played: the client could not be set up (%d)\n", (int)r);
	return r == KPNP_OK;
}

qboolean CL_KpnpPlay (const char *path)
{
	if (!Netkpnp_Usable ())
		return false;
	CL_Disconnect ();
	CLK_Destroy ();		// an attempt that ended without CL_Disconnect (a bad address on a resend) leaves its client
	if (!CLK_PlayCreate () || !CLD_PlayStart (path))
	{
		CLK_Destroy ();
		return false;
	}
	cls.state = ca_connected;
	Com_sprintf (cls.servername, sizeof(cls.servername), "%s", CLD_PlayName ());
	SCR_BeginLoadingPlaque ();
	return true;
}

void CL_KpnpPlayState (cl_kpnpplay_t *out)
{
	CLD_PlayState (out);
}

void CL_KpnpPlaySetSpeed (float speed)
{
	CLD_PlaySetSpeed (speed);
}

void CL_KpnpPlayStep (void)
{
	CLD_PlayStep ();
}

void CL_KpnpPlayBack (void)
{
	Com_Printf ("Going back is not available for KPNP demos.\n");
}
