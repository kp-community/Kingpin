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
So far a KPNP client reaches the level (ENTER) and no further: it is not spawned, and its commands are not run.
sv_kpnp_null.c stands in for this file in a build without libkpnp.
*/
#include "server.h"
#include "../qcommon/kpidentity.h"
#include "kpnp/kpnp.h"

#define	SVK_HELLO_MS		10000				// an accepted client whose HELLO has not arrived by then is closed
#define	SVK_CLOSING_MAX	(MAX_CLIENTS * 2)	// connections the server closed that still have CLOSE datagrams to send
#define	SVK_COPY_MS		50					// the three CLOSE copies go this far apart (5.6)
#define	SVK_SOFTWARE		KP_ID_NAME_PREFIX "Kingpin " KP_RELEASE KP_ID_RELEASE_TAIL	// the HELLO's software text: the
												// release as players see it (Com_ReleaseText)
_Static_assert (sizeof (SVK_SOFTWARE) - 1 <= KPNP_SOFTWARE_MAX, "svk_software");

static cvar_t		*sv_kpnp;
static kpnp_server	*svk;						// NULL: KPNP off
static uint64_t		svk_now;					// the library's clock, in microseconds: moved on from curtime, never back
static int			svk_last;					// curtime when svk_now was last moved
static kpnp_conn_id	closing[SVK_CLOSING_MAX];	// closed by the server, polled until their ending event
static int			num_closing;

/*
==============================================================================

PORTS: memory, random bytes, time and addresses as the library takes them

==============================================================================
*/

// malloc, aligned by hand (the library asks for up to 16 bytes); the byte before the block holds its offset
static void *SVK_Allocate (void *ctx, size_t bytes, size_t align)
{
	byte	*block, *p;

	(void)ctx;
	if (bytes > KPNP_ALLOC_MAX - align)
		return NULL;
	block = malloc (bytes + align);
	if (!block)
		return NULL;
	p = block + align - ((uintptr_t)block & (align - 1));
	p[-1] = (byte)(p - block);
	return p;
}

static void SVK_Release (void *ctx, void *p, size_t bytes)
{
	byte	*b = p;

	(void)ctx;
	(void)bytes;
	free (b - b[-1]);
}

static kpnp_result SVK_Fill (void *ctx, kpnp_mspan out)
{
	(void)ctx;
	if (out.n)
		Sys_RandomBytes (out.p, out.n);
	return KPNP_OK;
}

// the variable curtime, which the frame loop sets: reading the clock here would move protocol 32's clock in mid-frame
static kpnp_time_us SVK_Now (void)
{
	svk_now += (uint64_t)((unsigned)curtime - (unsigned)svk_last) * 1000u;
	svk_last = curtime;
	return kpnp_time_of (svk_now);
}

// false for an address the library does not take (a broadcast)
static qboolean SVK_Addr (netadr_t a, kpnp_addr *out)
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

static void SVK_NetAdr (const kpnp_addr *a, netadr_t *out)
{
	memset (out, 0, sizeof(*out));
	out->type = a->family == KPNP_AF_LOCAL ? NA_LOOPBACK : NA_IP;
	memcpy (out->ip, a->ip, 4);
	out->port = a->port;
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
		SVK_NetAdr (&to, &adr);
		if (cl)
			cl->netchan.remote_address = adr;
		NET_SendPacket (NS_SERVER, (int)out.len, buf, adr);
	}
}

static void SVK_Closing (kpnp_conn_id c)
{
	if (num_closing < SVK_CLOSING_MAX)
		closing[num_closing++] = c;		// (a full list only stops the CLOSE copies of that connection)
}

static void SVK_Closed (kpnp_conn_id c)
{
	int		i;

	for (i = 0; i < num_closing; i++)
		if (closing[i].v == c.v)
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
		SVK_Closing (SVK_Id (cl));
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

static void SVK_Connected (kpnp_conn_id c)
{
	client_t	*cl = SVK_Slot (c);

	if (!cl)
		return;
	cl->kpnp.hello = true;
	SVK_SendLevel (cl);
}

// the library ended a connection (CLOSED, or REPLACED by a new request from its address)
static void SVK_Ended (kpnp_conn_id c, qboolean silent)
{
	client_t	*cl = SVK_Slot (c);

	if (!cl)
	{
		SVK_Closed (c);
		return;
	}
	if (silent)
		SV_BroadcastPrintf (PRINT_HIGH, "%s timed out\n", cl->name);
	SV_DropClient (cl);		// (its close of the identifier is refused: the connection has ended)
}

static void SVK_Userinfo (kpnp_conn_id c, kpnp_span text)
{
	client_t	*cl = SVK_Slot (c);
	size_t		len;

	if (!cl)
		return;
	len = text.n < sizeof(cl->userinfo) - 1 ? text.n : sizeof(cl->userinfo) - 1;
	memcpy (cl->userinfo, text.p, len);
	cl->userinfo[len] = 0;
	SV_UserinfoChanged (cl);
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
			SVK_Connected (ev.conn);
			break;
		case KPNP_SEV_ENTER:
			Com_DPrintf ("KPNP: connection %08x entered the level\n", ev.conn.v);
			break;
		case KPNP_SEV_USERINFO:
			SVK_Userinfo (ev.conn, ev.u.userinfo.text);
			break;
		case KPNP_SEV_CLOSED:
			SVK_Ended (ev.conn, ev.u.closed.cause == KPNP_CAUSE_TIMEOUT);
			break;
		case KPNP_SEV_REPLACED:
			SVK_Ended (ev.u.replaced.old_conn, false);
			break;
		case KPNP_SEV_DIAGNOSTIC:
			Com_DPrintf ("KPNP: connection %08x: %.*s\n", ev.conn.v, (int)ev.u.diagnostic.text.n,
				(const char *)ev.u.diagnostic.text.p);
			break;
		default:
			break;		// commands, input and the rest wait for the client to be spawned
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

	memset (&alloc, 0, sizeof(alloc));
	alloc.size = sizeof(alloc);
	alloc.allocate = SVK_Allocate;
	alloc.release = SVK_Release;
	memset (&rnd, 0, sizeof(rnd));
	rnd.size = sizeof(rnd);
	rnd.fill = SVK_Fill;

	memset (&cfg, 0, sizeof(cfg));
	cfg.size = sizeof(cfg);
	cfg.limits = &limits;
	cfg.alloc = &alloc;
	cfg.random = &rnd;
	cfg.max_connections = (size_t)maxclients->value;
	cfg.max_pending = (size_t)maxclients->value;
	cfg.software = SVK_SOFTWARE;

	svk_last = curtime;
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
		kpnp_time_us	now = SVK_Now ();

		for (i = 0; i < num_closing; i++)
			SVK_Poll (closing[i], NULL, now);
		do
		{
			memset (&ev, 0, sizeof(ev));
			ev.size = sizeof(ev);
		} while (kpnp_server_next_event (svk, &ev) == KPNP_OK);
		svk_now += SVK_COPY_MS * 1000u;
	}
	kpnp_server_destroy (svk);
	svk = NULL;
	num_closing = 0;
}

void SV_KpnpLevel (const char *game, const char *map, const char *title, int frame_msec)
{
	kpnp_level_desc	level;
	kpnp_class_desc	cls[2];
	kpnp_result		r;
	int				i;

	if (!svk)
		return;

	memset (&level, 0, sizeof(level));
	level.size = sizeof(level);
	level.flags = KPNP_LEVEL_OPEN;
	level.tick_len = kpnp_dur_of_ms ((uint32_t)frame_msec);
	level.game = game[0] ? game : BASEDIRNAME;
	level.map = map;
	level.title = title;
	level.movement = "kp.pmove";

	// the input class and a player class, which a level needs before it is sent (7.2, 11.1). Their fields come with the
	// snapshots: none is sent yet.
	memset (cls, 0, sizeof(cls));
	cls[0].size = cls[1].size = sizeof(cls[0]);
	cls[0].id = kpnp_class_id_of (1);
	cls[0].kind = KPNP_KIND_INPUT;
	cls[0].name = "kp.usercmd";
	cls[1].id = kpnp_class_id_of (2);
	cls[1].kind = KPNP_KIND_PLAYER;
	cls[1].name = "kp.player";

	r = kpnp_server_level_begin (svk, &level);
	if (r == KPNP_OK)
		r = kpnp_server_classes (svk, cls, 2);
	if (r != KPNP_OK)
	{
		// (a game folder of other characters than letters, digits, _ and -, or a map name over 63 bytes, cannot be sent)
		Com_Printf ("KPNP off: the level (game folder \"%s\", map \"%s\") could not be declared (%d)\n", level.game, map,
			r);
		for (i = 0; i < maxclients->value; i++)
			if (svs.clients[i].kpnp.id)
				SV_DropClient (&svs.clients[i]);
		SV_KpnpShutdown (false);
		return;
	}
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

	if (!svk || !SVK_Addr (net_from, &from))
		return "";

	memset (&req, 0, sizeof(req));
	req.size = sizeof(req);
	req.request.p = net_message.data;
	req.request.n = (size_t)net_message.cursize;
	req.from = &from;
	memset (&ans, 0, sizeof(ans));
	ans.size = sizeof(ans);
	r = kpnp_server_connect (svk, &req, SVK_Now (), &ans);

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
		SVK_Closing (kpnp_conn_id_of (old->id));
	SVK_Events ();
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

	if (!svk || !SVK_Addr (net_from, &from))
		return false;
	d.p = net_message.data;
	d.n = (size_t)net_message.cursize;
	r = kpnp_server_datagram (svk, &from, d, SVK_Now ());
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
	now = SVK_Now ();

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
			SVK_Poll (closing[i], NULL, now);
		SVK_Events ();
	}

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
	uint64_t	wake, now, due;

	if (!svk)
		return msec;
	wake = kpnp_server_wake (svk).v;
	now = SVK_Now ().v;
	due = wake <= now ? 1 : (wake - now + 999) / 1000;	// at least 1: a wake time in the past must not spin the loop
	return due < (uint64_t)msec ? (int)due : msec;
}
