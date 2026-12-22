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
server feeds with what arrives and polls for what to send. The slot's netchan is set up but never sent. With sv_kpnp 0
(the default) there is no server object and nothing here calls the library, and with it 1 a protocol 32 client gets the
same bytes as before; the server information gains the key "kpnp".
A client that enters the level is spawned as a protocol 32 client is; its input rows and console commands run as
protocol 32's do, and what the game sends it goes to the library as events and game bytes (SV_ClientUnit). Each frame
the server stores the world as a tick and sends every client its snapshot (sv_kpnpsnap.c).
sv_kpnp_null.c stands in for this file in a build without libkpnp.
*/
#include "sv_kpnp.h"

#define	SVK_HELLO_MS		10000				// an accepted client whose HELLO has not arrived by then is closed
#define	SVK_CLOSING_MAX	(MAX_CLIENTS * 2)	// connections the server closed that still have CLOSE datagrams to send

static cvar_t		*sv_kpnp;
static kpnp_server	*svk;						// NULL: KPNP off
static qboolean		svk_level;					// the object holds a declared level
static netkpnp_clock_t	svk_clock;

typedef struct
{
	kpnp_conn_id	id;
	char			name[32];		// its client's, for the connection's log event
} svk_closing_t;
static svk_closing_t	closing[SVK_CLOSING_MAX];	// closed by the server, polled until their ending event
static int			num_closing;

/*
==============================================================================

PORTS: the random bytes; the rest are net_kpnp.c's

==============================================================================
*/

static kpnp_result SVK_Fill (void *ctx, kpnp_mspan out)
{
	if (out.n)
		Sys_RandomBytes (out.p, out.n);
	return KPNP_OK;
}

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

// sends a connection's datagrams; a slot follows its client's address and port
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
			return;
		Netkpnp_NetAdr (&to, &adr);
		if (cl)
			cl->netchan.remote_address = adr;
		Netkpnp_Send (NS_SERVER, buf, out.len, adr);
	}
}

static void SVK_Closing (kpnp_conn_id c, const char *name)
{
	if (num_closing >= SVK_CLOSING_MAX)
		return;		// (a full list only stops the CLOSE copies of that connection)
	closing[num_closing].id = c;
	Com_sprintf (closing[num_closing].name, sizeof(closing[num_closing].name), "%s", name);
	num_closing++;
}

// the name of the client a closing connection had, or "-"
static const char *SVK_ClosingName (kpnp_conn_id c)
{
	int		i;

	for (i = 0; i < num_closing; i++)
		if (closing[i].id.v == c.v)
			return closing[i].name;
	return "-";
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
		SVK_Closing (SVK_Id (cl), cl->name);
}

// sends the level to a client that has said hello; one that cannot be sent it is dropped
static void SVK_SendLevel (client_t *cl)
{
	kpnp_result	r;

	r = kpnp_server_level (svk, SVK_Id (cl), kpnp_entity_of ((uint32_t)(cl - svs.clients) + 1));
	cl->kpnp.level_due = r == KPNP_E_BUFFER;
	if (r == KPNP_OK || r == KPNP_E_BUFFER || r == KPNP_E_CLOSED)
		return;		// (closed: its CLOSED event follows)
	Com_DPrintf ("KPNP: the level cannot be sent to %s (%d)\n", cl->name, r);
	SV_DropClient (cl);
}

/*
==============================================================================

EVENTS

==============================================================================
*/

static void SVK_Connected (kpnp_conn_id c, const kpnp_limits *limits)
{
	client_t	*cl = SVK_Slot (c);

	if (!cl)
		return;
	cl->kpnp.hello = true;
	cl->kpnp.max_entities = limits->max_entities;
	if (sv.state == ss_game)
		SV_ClientEdict (cl);
	SVK_SendLevel (cl);
}

// the client is in the level: spawned as protocol 32's "begin" does
static void SVK_Enter (kpnp_conn_id c)
{
	client_t	*cl = SVK_Slot (c);

	if (!cl || cl->state != cs_connected || sv.state != ss_game)
		return;
	cl->kpnp.entered = true;
	SV_ClientBegin (cl);
}

// one input row; the newest number is taken whether or not the row runs, as the library has refused the numbers below
static void SVK_Input (kpnp_conn_id c, kpnp_cmd_num num, kpnp_span row)
{
	client_t	*cl = SVK_Slot (c);
	usercmd_t	cmd;

	if (!cl)
		return;
	cl->kpnp.input_applied = num.v;
	if (cl->state != cs_spawned || row.n != sizeof(cmd))
		return;

	memcpy (&cmd, row.p, sizeof(cmd));		// (a row is not aligned)
	sv_client = cl;
	sv_player = cl->edict;
	if (!sv_paused->value)
		SV_ClientThink (cl, &cmd);
	cl->lastcmd = cmd;
}

// a console command of the client's, run as protocol 32's string command is
static void SVK_Command (kpnp_conn_id c, kpnp_span text)
{
	client_t	*cl = SVK_Slot (c);
	char		s[KPNP_COMMAND_TEXT_MAX + 1];

	if (!cl)
		return;
	memcpy (s, text.p, text.n);
	s[text.n] = 0;
	sv_client = cl;
	SV_ExecuteUserCommand (s);
}

// the diagnostics a connection met, "NAME=count" each, the names without their KPNP_DIAG_ prefix; what does not fit
// is left out
static void SVK_DiagText (const kpnp_conn_summary *sum, char *out, int size)
{
	size_t	d;
	int		len = 0;

	out[0] = 0;
	for (d = 1; d < sum->diag_code_count && len < size - 1; d++)
	{
		const kpnp_diag_info	*info = kpnp_diag_info_of ((uint32_t)d);
		const char				*name;
		size_t					n;

		if (!sum->diag_counts[d] || !info)
			continue;
		name = (const char *)info->name.p;
		n = info->name.n;
		if (n > 10 && !memcmp (name, "KPNP_DIAG_", 10))
		{
			name += 10;
			n -= 10;
		}
		Com_sprintf (out + len, size - len, "%s%.*s=%llu", len ? "," : "", (int)n, name,
			(unsigned long long)sum->diag_counts[d]);
		len = (int)strlen (out);
	}
}

// one line for every connection that ended, as the client's: how it ended (a replaced one has no reason, cause or
// text), and what the connection did
static void SVK_LogEnded (kpnp_conn_id c, const char *name, const kpnp_ev_closed *closed, const kpnp_conn_summary *sum)
{
	char	text[KPNP_CLOSE_TEXT_MAX + 1] = "";
	char	diag[1024];

	if (!KPLOG_ON (LA_NET, LL_INFO))
		return;
	if (closed && closed->text.n && closed->text.n < sizeof(text))
	{
		memcpy (text, closed->text.p, closed->text.n);
		text[closed->text.n] = 0;
	}
	SVK_DiagText (sum, diag, sizeof(diag));
	KPLOG (LA_NET, LL_INFO, "kpnp.closed", "conn=%08x client=%s reason=%llu cause=%u by_peer=%u replaced=%d text=%s "
		"snaps_sent=%llu snaps_dropped=%llu events_dropped=%llu direct_dropped=%llu datagrams_sent=%llu "
		"datagrams_received=%llu rtt_smoothed_us=%llu close_diag=%u diag=%s",
		c.v, KPLog_Q (name), closed ? (unsigned long long)closed->reason.v : 0ull, closed ? closed->cause : 0,
		closed ? closed->by_peer : 0, !closed, KPLog_Q (text), (unsigned long long)sum->stats->snaps_sent,
		(unsigned long long)sum->stats->snaps_dropped, (unsigned long long)sum->stats->events_dropped,
		(unsigned long long)sum->stats->direct_dropped, (unsigned long long)sum->stats->datagrams_sent,
		(unsigned long long)sum->stats->datagrams_received, (unsigned long long)sum->stats->rtt_smoothed.v,
		sum->close_diag, KPLog_Q (diag));
}

// the library ended a connection (CLOSED, or REPLACED by a new request from its address: closed is NULL)
static void SVK_Ended (kpnp_conn_id c, const kpnp_ev_closed *closed, const kpnp_conn_summary *sum)
{
	client_t	*cl = SVK_Slot (c);
	qboolean	timed_out = closed && closed->cause == KPNP_CAUSE_TIMEOUT;

	// (before the drop: its close ends the summary's pointers)
	SVK_LogEnded (c, cl ? cl->name : SVK_ClosingName (c), closed, sum);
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
		SV_SetUserinfo (cl, (const char *)text.p, text.n);
}

// takes every event the library has: a library that is not drained holds its connections back
static void SVK_Events (void)
{
	kpnp_server_event	ev;

	for (;;)
	{
		memset (&ev, 0, sizeof(ev));
		ev.size = sizeof(ev);
		if (kpnp_server_next_event (svk, &ev) != KPNP_OK)
			return;
		switch (ev.kind)
		{
		case KPNP_SEV_CONNECTED:
			SVK_Connected (ev.conn, ev.u.connected.limits);
			break;
		case KPNP_SEV_ENTER:
			SVK_Enter (ev.conn);
			break;
		case KPNP_SEV_INPUT:
			SVK_Input (ev.conn, ev.u.input.cmd, ev.u.input.row);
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
		case KPNP_SEV_DIAGNOSTIC:
			Com_DPrintf ("KPNP: connection %08x: %.*s\n", ev.conn.v, (int)ev.u.diagnostic.text.n,
				(const char *)ev.u.diagnostic.text.p);
			break;
		default:
			break;		// the client's own events, files and parameters are not used yet
		}
	}
}

/*
==============================================================================

THE SERVER

==============================================================================
*/

void SV_KpnpInit (void)
{
	sv_kpnp = Cvar_Get ("sv_kpnp", "0", CVAR_LATCH);
}

void SV_KpnpStart (void)
{
	kpnp_limits			limits;
	kpnp_allocator		alloc;
	kpnp_random			rnd;
	kpnp_server_config	cfg;
	kpnp_result			r;

	if (!sv_kpnp->value || maxclients->value <= 1)
		return;

	// the values the server states in its HELLO (4.5, their defaults), and what one level may declare
	memset (&limits, 0, sizeof(limits));
	limits.size = sizeof(limits);
	limits.mtu = 1200;
	limits.rate = kpnp_rate_of (25000);
	limits.window = 65536;
	limits.max_message = 65536;
	limits.ack_delay = kpnp_dur_of_ms (25);
	limits.max_table_bytes = 4194304;
	limits.max_manifest = 1048576;

	Netkpnp_Ports (&alloc, &rnd, SVK_Fill);

	memset (&cfg, 0, sizeof(cfg));
	cfg.size = sizeof(cfg);
	cfg.limits = &limits;
	cfg.alloc = &alloc;
	cfg.random = &rnd;
	cfg.max_connections = (size_t)maxclients->value;
	cfg.max_pending = (size_t)maxclients->value;
	cfg.software = NETKPNP_SOFTWARE;

	svk_clock.last = curtime;
	r = kpnp_server_create (&cfg, &svk);
	if (r != KPNP_OK)
		Com_Printf ("KPNP off: the server could not be set up (%d)\n", r);
}

void SV_KpnpShutdown (qboolean reconnect)
{
	int					i, step;
	kpnp_server_event	ev;

	if (!svk)
		return;
	for (i = 0; svs.clients && i < maxclients->value; i++)
	{
		client_t	*cl = &svs.clients[i];

		if (!cl->kpnp.id)
			continue;
		SVK_Close (cl, reconnect ? KPNP_CLOSE_RESTART : KPNP_CLOSE_FINISHED, "");
		memset (&cl->kpnp, 0, sizeof(cl->kpnp));
	}
	// the CLOSE copies, the library's clock moved on by the time between them rather than waited for; the events are
	// not handed on, as protocol 32 tells the game of no client at a shutdown
	for (step = 0; step < 3; step++)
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
				SVK_LogEnded (ev.conn, SVK_ClosingName (ev.conn), &ev.u.closed, ev.u.closed.summary);
		}
		Netkpnp_Advance (&svk_clock, NETKPNP_COPY_MS);
	}
	kpnp_server_destroy (svk);
	svk = NULL;
	svk_level = false;
	num_closing = 0;
}

// the library holds one level for the object's life: a new level of the game closes every KPNP connection as a restart
// (the clients connect again) and makes the object again
static void SVK_Restart (void)
{
	int		i;

	for (i = 0; i < maxclients->value; i++)
		if (svs.clients[i].kpnp.id)
		{
			SVK_Close (&svs.clients[i], KPNP_CLOSE_RESTART, "");
			SV_DropClient (&svs.clients[i]);	// (its own close is refused: the connection is closing)
		}
	SV_KpnpShutdown (true);
	SV_KpnpStart ();
}

void SV_KpnpLevel (const char *game, const char *map, const char *title, int frame_msec)
{
	kpnp_level_desc	level;
	kpnp_result		r;
	int				i;

	if (!svk)
		return;
	if (svk_level)
	{
		SVK_Restart ();
		if (!svk)
			return;
	}

	memset (&level, 0, sizeof(level));
	level.size = sizeof(level);
	level.flags = KPNP_LEVEL_OPEN;
	level.tick_len = kpnp_dur_of_ms ((uint32_t)frame_msec);
	level.game = game[0] ? game : BASEDIRNAME;
	level.map = map;
	level.title = title;
	level.movement = "kp.pmove";

	r = kpnp_server_level_begin (svk, &level);
	if (r == KPNP_OK)
		r = SV_KpnpDeclare (svk);
	if (r != KPNP_OK)
	{
		// (a game folder of other characters than letters, digits, _ and -, or a map name over 63 bytes, cannot be
		// sent; KPNP_E_LIMIT: the level declares more than the library takes; KPNP_E_NOMEM: its level budget is too
		// small)
		Com_Printf ("KPNP off: the level (game folder \"%s\", map \"%s\") could not be declared (%d)\n", level.game, map,
			r);
		for (i = 0; i < maxclients->value; i++)
			if (svs.clients[i].kpnp.id)
				SV_DropClient (&svs.clients[i]);
		SV_KpnpShutdown (false);
		return;
	}
	svk_level = true;
	for (i = 0; i < maxclients->value; i++)
		if (svs.clients[i].kpnp.hello)
			SVK_SendLevel (&svs.clients[i]);
	SVK_Events ();
}

void SV_KpnpInfo (char *info)
{
	if (svk)
		Info_SetValueForKey (info, "kpnp", "1");	// the versions accepted, as in the connect word (14.6)
}

/*
==============================================================================

THE FRONT DOOR AND THE SOCKET

==============================================================================
*/

const char *SV_KpnpConnect (client_t *cl, const client_kpnp_t *old)
{
	static kpnp_connect_ans	ans;
	kpnp_connect_req		req;
	kpnp_addr				from;
	const char				*text;
	kpnp_result				r;

	if (!svk || !Netkpnp_Addr (net_from, &from))
		return "";

	memset (&req, 0, sizeof(req));
	req.size = sizeof(req);
	req.request.p = net_message.data;
	req.request.n = (size_t)net_message.cursize;
	req.from = &from;
	memset (&ans, 0, sizeof(ans));
	ans.size = sizeof(ans);
	r = kpnp_server_connect (svk, &req, Netkpnp_Now (&svk_clock), &ans);

	text = "";		// protocol 32: no level yet (E_STATE), the random source failed, or the client did not ask
	if (r == KPNP_E_LIMIT)
	{
		Netchan_OutOfBandPrint (NS_SERVER, net_from, "print\nServer is full.\n");
		text = NULL;
	}
	else if (r == KPNP_OK && ans.kind == KPNP_ANS_ACCEPT)
	{
		// the same identifier again: the answer was lost (4.4), and the HELLO is due by the first answer's time
		if (ans.conn.v == old->id)
			cl->kpnp = *old;
		else
		{
			cl->kpnp.id = ans.conn.v;
			cl->kpnp.answered = curtime;
		}
		text = ans.text;	// " kpnp=1 cid=...", its space included
	}
	else if (r == KPNP_OK && ans.kind == KPNP_ANS_REFUSE)
	{
		Netchan_OutOfBandPrint (NS_SERVER, net_from, "print\n%s", ans.text);
		text = NULL;
	}
	else if (r == KPNP_OK && ans.kind == KPNP_ANS_SILENT)
		text = NULL;

	// the slot's connection before this request, when the request did not end it already
	if (old->id && old->id != cl->kpnp.id && kpnp_server_close (svk, kpnp_conn_id_of (old->id),
		kpnp_close_reason_of (KPNP_CLOSE_FINISHED), "") == KPNP_OK)
		SVK_Closing (kpnp_conn_id_of (old->id), "-");
	return text;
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

	if (!svk || !Netkpnp_Addr (net_from, &from))
		return false;
	d.p = net_message.data;
	d.n = (size_t)net_message.cursize;
	r = kpnp_server_datagram (svk, &from, d, Netkpnp_Now (&svk_clock));
	if (r != KPNP_OK && r != KPNP_DISCARDED && r != KPNP_E_NOMEM)
		return false;	// protocol 32's (5.2 test 5)
	SVK_Events ();
	return true;
}

void SV_KpnpFrame (void)
{
	kpnp_time_us	now;
	client_t		*cl;
	int				i;

	if (!svk)
		return;
	now = Netkpnp_Now (&svk_clock);

	// the library keeps a connection that sends anything but its HELLO
	for (i = 0, cl = svs.clients; i < maxclients->value; i++, cl++)
		if (cl->kpnp.id && !cl->kpnp.hello && curtime - cl->kpnp.answered > SVK_HELLO_MS)
			SV_DropClient (cl);

	if (now.v >= kpnp_server_wake (svk).v)
	{
		for (i = 0, cl = svs.clients; i < maxclients->value; i++, cl++)
			if (cl->kpnp.id)
				SVK_Poll (SVK_Id (cl), cl, now);
		for (i = 0; i < num_closing; i++)
			SVK_Poll (closing[i].id, NULL, now);
	}
	// every frame, at the top level: the events of a connect request (SV_KpnpConnect leaves them) and of any call that
	// took the time
	SVK_Events ();

	for (i = 0, cl = svs.clients; i < maxclients->value; i++, cl++)
		if (cl->kpnp.level_due)
			SVK_SendLevel (cl);
}

qboolean SV_KpnpDrop (client_t *cl)
{
	if (!cl->kpnp.id)
		return false;
	SVK_Close (cl, KPNP_CLOSE_FINISHED, "");
	memset (&cl->kpnp, 0, sizeof(cl->kpnp));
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

// the client's snapshot, sent at once; a client whose reliable unit did not fit is dropped. The slot's protocol 32
// buffers, which a command of protocol 32's (download2 to download4) can still write and nothing sends, are emptied.
void SV_KpnpSend (client_t *cl)
{
	if (sv.state != ss_game)
		return;
	SZ_Clear (&cl->netchan.message);
	SZ_Clear (&cl->datagram);
	if (cl->kpnp.overflowed)
	{
		SV_BroadcastPrintf (PRINT_HIGH, "%s overflowed\n", cl->name);
		SV_DropClient (cl);
		return;
	}
	if (!cl->kpnp.entered)
		return;

	SV_KpnpWriteSnapshot (svk, cl);
	SVK_Poll (SVK_Id (cl), cl, Netkpnp_Now (&svk_clock));
	SVK_Events ();		// (it can free the slot: nothing touches cl after it)
}

void SV_KpnpUnit (client_t *cl, const sizebuf_t *unit, qboolean reliable, const msgk_sound_t *sound)
{
	kpnp_result		r;

	if (!unit->cursize || unit->data[0] == svc_configstring)	// (the tables carry configuration strings)
		return;

	if (sound)
	{
		kpnp_event_out	ev;

		memset (&ev, 0, sizeof(ev));
		ev.size = sizeof(ev);
		ev.cls = kpnp_class_id_of (MSGK_SOUND);
		ev.tick = kpnp_tick_of ((uint64_t)sv.framenum);
		ev.row = sound;
		ev.reliable = reliable;
		r = kpnp_server_send_event (svk, SVK_Id (cl), &ev);
	}
	else
	{
		kpnp_game_bytes	g;

		memset (&g, 0, sizeof(g));
		g.size = sizeof(g);
		g.kind = KPNP_GB_LEGACY;
		g.unit.p = unit->data;
		g.unit.n = (size_t)unit->cursize;
		g.reliable = reliable;
		r = kpnp_server_game_bytes (svk, SVK_Id (cl), &g);
	}

	// a unit the library did not take is dropped, but a reliable one that did not fit costs the client its place, as an
	// overflowed reliable message does in protocol 32 (the drop waits for SV_KpnpSend: this runs inside game calls)
	if (reliable && (r == KPNP_E_BUFFER || r == KPNP_E_LIMIT))
		cl->kpnp.overflowed = true;
}

// a configuration string set during the game: the tables take it for the server, not a unit for each client
void SV_KpnpConfigstring (int index)
{
	if (svk && svk_level)
		SV_KpnpSetConfigstring (svk, index);
}
