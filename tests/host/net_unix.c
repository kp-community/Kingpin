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
// the server passing through one queue in place of its loopback and its sockets
#define NET_GetPacket	NET_UdpGetPacket
#define NET_SendPacket	NET_UdpSendPacket
#include "../../unix/net_udp.c"		// NOLINT(bugprone-suspicious-include)
#undef NET_GetPacket
#undef NET_SendPacket

#include "host.h"

#define HOST_QUEUE	64

typedef struct
{
	netsrc_t	to;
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
	memset (net_from, 0, sizeof(*net_from));
	net_from->type = NA_LOOPBACK;
	if (sock == NS_CLIENT)
		Clrec_Received (queue[i].data, queue[i].len);

	queued--;
	memmove (&queue[i], &queue[i + 1], (queued - i) * sizeof(queue[0]));
	return true;
}

// a datagram to the other side of the loopback; the host has no other address to send to
void NET_SendPacket (netsrc_t sock, int length, void *data, netadr_t to)
{
	if (to.type != NA_LOOPBACK)
		return;
	if (sock == NS_CLIENT)
		Clrec_Sent (data, length);
	if (queued == HOST_QUEUE || length > MAX_MSGLEN)
	{
		Com_Printf ("kphost: datagram of %d bytes dropped (%d queued)\n", length, queued);
		return;
	}

	queue[queued].to = sock == NS_CLIENT ? NS_SERVER : NS_CLIENT;
	queue[queued].len = length;
	memcpy (queue[queued].data, data, length);
	queued++;
}
