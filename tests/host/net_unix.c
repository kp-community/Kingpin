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
// the headless test host's network on Unix: the engine's unix/net_udp.c, with the datagrams between the client and
// the server passing through one queue in place of its loopback and its sockets. In server mode the scripted clients
// (tests/server/svclient.c) take the client's place, each at its own address: what they send waits in the queue for
// the server, what the server sends them is handed to them at once, and the server log records both.
#define NET_GetPacket	NET_UdpGetPacket
#define NET_SendPacket	NET_UdpSendPacket
#define NET_Sleep		NET_UdpSleep
#include "../../unix/net_udp.c"		// NOLINT(bugprone-suspicious-include)
#undef NET_GetPacket
#undef NET_SendPacket
#undef NET_Sleep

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

// the oldest datagram queued for sock, taken out of the queue
qboolean NET_GetPacket (netsrc_t sock, netadr_t *net_from, sizebuf_t *net_message)
{
	int		i;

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
	else if (net_from->type != NA_LOOPBACK)
		Svrec_Received (Svclient_Find (*net_from), queue[i].data, queue[i].len);

	queued--;
	memmove (&queue[i], &queue[i + 1], (queued - i) * sizeof(queue[0]));
	return true;
}

// a datagram to the other side of the loopback, from a scripted client to the server, or from the server to a
// scripted client; the host has no other address to send to
void NET_SendPacket (netsrc_t sock, int length, void *data, netadr_t to)
{
	int		client = sock == NS_CLIENT ? Svclient_Sending () : Svclient_Find (to);

	if (sock == NS_SERVER && client)
	{
		Svrec_Sent (client, data, length);
		Svclient_Receive (client, data, length, host_time);
		return;
	}
	if (to.type != NA_LOOPBACK && !client)
		return;
	if (!client && sock == NS_CLIENT)
		Clrec_Sent (data, length);
	if (queued == HOST_QUEUE || length > MAX_MSGLEN)
	{
		Com_Printf ("kphost: datagram of %d bytes dropped (%d queued)\n", length, queued);
		return;
	}

	memset (&queue[queued].from, 0, sizeof(queue[queued].from));
	queue[queued].from.type = NA_LOOPBACK;
	if (client)
		queue[queued].from = Svclient_Address (client);
	queue[queued].to = sock == NS_CLIENT ? NS_SERVER : NS_CLIENT;
	queue[queued].len = length;
	memcpy (queue[queued].data, data, length);
	queued++;
}
