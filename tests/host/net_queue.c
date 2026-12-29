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
// the headless test host's network: the datagrams between the client and the server pass through one queue in place
// of the engine's loopback and its sockets (net_unix.c and net_win.c hold the platform's network file, with the
// functions below renamed out of the way). In server mode the scripted clients
// (tests/server/svclient.c) take the client's place, each at its own address: what they send waits in the queue for
// the server, what the server sends them is handed to them after the server's frame (Host_HoldFrame), and the server
// log records both.
//
// A server scenario's net lines (Host_Impair) drop, repeat, swap or delay the datagrams of one scripted client in one
// direction, by their position from the first (connectionless ones count). They are applied where a datagram is sent;
// one that is held is delivered by Host_Release when it is due, or when the second datagram of its swap is sent. The
// bytes of a datagram are never changed.
#include <limits.h>

#include "../../qcommon/qcommon.h"
// the host's clock is virtual: the server never waits; the scenario's wake schedule decides when it runs
void NET_Sleep (int msec)
{
}

#include "../server/svclient.h"
#include "host.h"

#define HOST_QUEUE	(64 + SVCLIENT_MAX * 3)	// the loopback's, and every scripted client leaving at once

typedef struct
{
	netsrc_t	to;
	netadr_t	from;
	int			len;
	byte		data[MAX_MSGLEN];
} host_packet_t;

static host_packet_t	queue[HOST_QUEUE];
static int				queued;

#define HOST_MAX_DELAY		60000

typedef enum { IMPAIR_DROP, IMPAIR_DUP, IMPAIR_SWAP, IMPAIR_DELAY } impair_kind_t;

typedef struct
{
	impair_kind_t	kind;
	qboolean		s2c;
	int				client;
	int				first, last;	// the positions it covers; a swap: its two datagrams
	int				msec;			// a delay
} impairment_t;

typedef struct
{
	int			due;		// host_time; INT_MAX: the first of a swap, until the second is sent
	qboolean	s2c;
	int			client;
	int			partner;	// a swap: the position of the datagram that releases it
	int			order;
	netadr_t	from;
	int			len;
	byte		data[MAX_MSGLEN];
} held_packet_t;

// what the server sends its scripted clients during a frame, and the server log's lines, in the order they came
// (Host_HoldFrame): a record is the client (0: a line of the log), the length and the bytes
static byte				*frame_out;
static size_t			frame_len, frame_size;
static qboolean			frame_held;

static impairment_t		*impairments;
static int				num_impairments;
static int				sent[2][SVCLIENT_MAX + 1];	// the datagrams sent so far, by direction (1: to a client) and client
static held_packet_t	*held;		// grown as more datagrams are held at once
static int				num_held, held_size, held_order;

static void SkipSpace (const char **s)
{
	while (**s == ' ' || **s == '\t')
		(*s)++;
}

static qboolean ParseWord (const char **s, const char *word)
{
	size_t	n = strlen (word);

	SkipSpace (s);
	if (strncmp (*s, word, n) || (*s)[n] > ' ')
		return false;
	*s += n;
	return true;
}

static qboolean ParseNumber (const char **s, int *value)
{
	int		n = 0, digits = 0;

	SkipSpace (s);
	for (; **s >= '0' && **s <= '9' && digits < 9; (*s)++, digits++)
		n = n * 10 + **s - '0';
	if (!digits || (**s > ' ' && strncmp (*s, "..", 2)))
		return false;
	*value = n;
	return true;
}

// a position, N or N..M
static qboolean ParseRange (const char **s, int *first, int *last)
{
	if (!ParseNumber (s, first))
		return false;
	*last = *first;
	if ((*s)[0] != '.' || (*s)[1] != '.')
		return true;
	*s += 2;
	return ParseNumber (s, last) && *last >= *first;
}

// a net line of the scenario without its first word: drop, dup, swap or delay, c2s or s2c, a client number, the
// positions (N, N..M; a swap: N M) and for a delay by MSEC; false: it is not one
int Host_Impair (const char *line)
{
	impairment_t	imp;
	qboolean		ok;

	memset (&imp, 0, sizeof(imp));
	if (ParseWord (&line, "drop"))
		imp.kind = IMPAIR_DROP;
	else if (ParseWord (&line, "dup"))
		imp.kind = IMPAIR_DUP;
	else if (ParseWord (&line, "swap"))
		imp.kind = IMPAIR_SWAP;
	else if (ParseWord (&line, "delay"))
		imp.kind = IMPAIR_DELAY;
	else
		return false;

	if (ParseWord (&line, "s2c"))
		imp.s2c = true;
	else if (!ParseWord (&line, "c2s"))
		return false;
	if (!ParseNumber (&line, &imp.client) || imp.client < 1 || imp.client > SVCLIENT_MAX)
		return false;

	if (imp.kind == IMPAIR_SWAP)
		ok = ParseNumber (&line, &imp.first) && ParseNumber (&line, &imp.last) && imp.last > imp.first;
	else
		ok = ParseRange (&line, &imp.first, &imp.last);
	if (!ok || imp.first < 1)
		return false;
	if (imp.kind == IMPAIR_DELAY
		&& (!ParseWord (&line, "by") || !ParseNumber (&line, &imp.msec) || imp.msec < 1 || imp.msec > HOST_MAX_DELAY))
		return false;
	SkipSpace (&line);
	if (*line)
		return false;

	impairments = Host_Realloc (impairments, (size_t)num_impairments + 1, sizeof(*impairments));
	impairments[num_impairments++] = imp;
	return true;
}

// the oldest datagram queued for sock, taken out of the queue
qboolean NET_GetPacket (netsrc_t sock, netadr_t *net_from, sizebuf_t *net_message)
{
	int		i, client;

	if (sock == NS_CLIENT)
		Clrec_Parsed ();
	for (i = 0; i < queued; i++)
		if (queue[i].to == sock)
			break;
	if (i == queued)
		return false;

	memcpy (net_message->data, queue[i].data, queue[i].len);
	net_message->cursize = queue[i].len;
	*net_from = queue[i].from;
	if (sock == NS_CLIENT)
		Clrec_Received (queue[i].data, queue[i].len);
	else
	{
		client = Svclient_Find (*net_from);
		if (net_from->type != NA_LOOPBACK || client)
			Svrec_Received (client, queue[i].data, queue[i].len);
	}

	queued--;
	memmove (&queue[i], &queue[i + 1], (queued - i) * sizeof(queue[0]));
	return true;
}

static int	drop_until;		// host_time until which the datagrams to the client are dropped (host_netdrop)

// every datagram to the client is dropped for the next msec of the virtual clock (its link to the server is down; what
// it sends still arrives)
void Host_NetDrop (int msec)
{
	drop_until = host_time + msec;
}

// appends a datagram to the queue for sock
static void Enqueue (netsrc_t to, netadr_t from, const void *data, int length)
{
	if (to == NS_CLIENT && host_time < drop_until)
		return;
	if (queued == HOST_QUEUE || length > MAX_MSGLEN)
	{
		Com_Printf ("kphost: datagram of %d bytes dropped (%d queued)\n", length, queued);
		return;
	}

	queue[queued].from = from;
	queue[queued].to = to;
	queue[queued].len = length;
	memcpy (queue[queued].data, data, length);
	queued++;
}

// a datagram the client reads as if from the address from (host_spoof); false when from is no address
int Host_QueueForClient (char *from, const void *data, int length)
{
	netadr_t	adr;

	if (!NET_StringToAdr (from, &adr))
		return false;
	Enqueue (NS_CLIENT, adr, data, length);
	return true;
}

// a datagram between the server and a scripted client arrives: the client is handed one the server sent, the
// server's queue gets one the client sent
static void Deliver (qboolean s2c, int client, netadr_t from, const void *data, int length)
{
	if (s2c)
		Svclient_Receive (client, data, length, host_time);
	else
		Enqueue (NS_SERVER, from, data, length);
}

static void Hold (int due, qboolean s2c, int client, int partner, netadr_t from, const void *data, int length)
{
	held_packet_t	*h;

	if (length > MAX_MSGLEN)
	{
		Com_Printf ("kphost: datagram of %d bytes dropped\n", length);
		return;
	}
	if (num_held == held_size)
		held = Host_Realloc (held, (size_t)++held_size, sizeof(*held));
	h = &held[num_held];
	h->due = due;
	h->s2c = s2c;
	h->client = client;
	h->partner = partner;
	h->order = held_order++;
	h->from = from;
	h->len = length;
	memcpy (h->data, data, length);
	num_held++;
}

// the held datagram at index i is delivered and taken out
static void Release (int i)
{
	held_packet_t	h = held[i];

	num_held--;
	memmove (&held[i], &held[i + 1], (num_held - i) * sizeof(held[0]));
	Deliver (h.s2c, h.client, h.from, h.data, h.len);
}

// the impairment for the datagram at this position, or NULL
static const impairment_t *Impairment (qboolean s2c, int client, int position)
{
	int		i;

	for (i = 0; i < num_impairments; i++)
	{
		const impairment_t	*imp = &impairments[i];

		if (imp->s2c != s2c || imp->client != client)
			continue;
		if (imp->kind == IMPAIR_SWAP ? position == imp->first || position == imp->last
			: position >= imp->first && position <= imp->last)
			return imp;
	}
	return NULL;
}

// a datagram between the server and a scripted client, with the schedule's change to it
static void Impair (qboolean s2c, int client, netadr_t from, const void *data, int length)
{
	int					position = ++sent[s2c][client], i;
	const impairment_t	*imp = Impairment (s2c, client, position);

	if (!imp)
	{
		Deliver (s2c, client, from, data, length);
		return;
	}

	switch (imp->kind)
	{
	case IMPAIR_DROP:
		break;
	case IMPAIR_DUP:
		Deliver (s2c, client, from, data, length);
		Deliver (s2c, client, from, data, length);
		break;
	case IMPAIR_DELAY:
		Hold (host_time + imp->msec, s2c, client, 0, from, data, length);
		break;
	case IMPAIR_SWAP:
		if (position == imp->first)
		{
			Hold (INT_MAX, s2c, client, imp->last, from, data, length);
			break;
		}
		Deliver (s2c, client, from, data, length);
		for (i = 0; i < num_held; i++)
			if (held[i].due == INT_MAX && held[i].s2c == s2c && held[i].client == client && held[i].partner == position)
			{
				Release (i);
				break;
			}
		break;
	}
}

// when the next held datagram is due (a host_time), or INT_MAX
int Host_NextHeld (void)
{
	int		i, next = INT_MAX;

	for (i = 0; i < num_held; i++)
		if (held[i].due < next)
			next = held[i].due;
	return next;
}

// delivers the held datagrams due by now: the earliest first, those due together in the order they were held
void Host_Release (int now)
{
	int		i, best;

	for (;;)
	{
		for (i = 0, best = -1; i < num_held; i++)
			if (held[i].due <= now && (best < 0 || held[i].due < held[best].due
				|| (held[i].due == held[best].due && held[i].order < held[best].order)))
				best = i;
		if (best < 0)
			return;
		Release (best);
	}
}

// keeps a record for the end of the server's frame
static void FrameKeep (int client, const void *data, int length)
{
	int		head[2] = { client, length };
	size_t	need = frame_len + sizeof(head) + (size_t)length;
	byte	*grown;

	if (need > frame_size)
	{
		frame_size = need > 2 * frame_size ? need : 2 * frame_size;
		grown = realloc (frame_out, frame_size);
		if (!grown)
		{
			fprintf (stderr, "kphost: no memory for the server frame's %zu bytes of datagrams\n", need);
			exit (2);
		}
		frame_out = grown;
	}
	memcpy (frame_out + frame_len, head, sizeof(head));
	memcpy (frame_out + frame_len + sizeof(head), data, (size_t)length);
	frame_len = need;
}

// a datagram the server sends a scripted client: the server log records it, then the client is handed it
static void ServerSent (int client, const void *data, int length)
{
	Svrec_Sent (client, data, length);
	Impair (true, client, Svclient_Address (client), data, length);
}

void Host_HoldFrame (int hold)
{
	size_t	at;
	int		head[2];

	if (!hold && !frame_held)
		return;		// nothing held (an error that comes while the held frame is handed on stops there)
	frame_held = hold;
	if (hold)
		return;
	for (at = 0; at < frame_len; at += sizeof(head) + (size_t)head[1])
	{
		memcpy (head, frame_out + at, sizeof(head));
		if (head[0])
			ServerSent (head[0], frame_out + at + sizeof(head), head[1]);
		else
			Svrec_Text (frame_out + at + sizeof(head), head[1]);
	}
	frame_len = 0;
}

int Host_FrameText (const void *text, int length)
{
	if (!frame_held)
		return false;
	FrameKeep (0, text, length);
	return true;
}

// a datagram to the other side of the loopback, from a scripted client to the server, or from the server to a
// scripted client (kept to the end of the server's frame while it is held); the host has no other address to send to
void NET_SendPacket (netsrc_t sock, int length, void *data, netadr_t to)
{
	int			client = sock == NS_CLIENT ? Svclient_Sending () : Svclient_Find (to);
	netadr_t	from;

	if (sock == NS_SERVER && client)
	{
		if (frame_held)
		{
			Svrec_Mark ();
			FrameKeep (client, data, length);
		}
		else
			ServerSent (client, data, length);
		return;
	}
	if (to.type != NA_LOOPBACK && !client)
		return;
	if (!client && sock == NS_CLIENT)
		Clrec_Sent (data, length);

	memset (&from, 0, sizeof(from));
	from.type = NA_LOOPBACK;
	if (client)
		Impair (false, client, Svclient_Address (client), data, length);
	else
		Enqueue (sock == NS_CLIENT ? NS_SERVER : NS_CLIENT, from, data, length);
}
