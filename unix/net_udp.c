/*
Copyright (C) 1997-2001 Id Software, Inc.
Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
/*
 * net_udp.c: the network layer of qcommon.h on BSD sockets, the Linux side of win32/net_wins.c: the loopback buffers
 * of the local player, UDP with broadcast, and the same cvars (ip, ip_hostport / hostport / port, ip_clientport /
 * clientport, noudp, net_shownet). There is no IPX. Errors are reported as on Windows, with the system's text.
 */

#define KPLOG_AREA	LA_NET		// this file's prints are in this log area (qcommon.h, kplog.h)
#include <sys/types.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <unistd.h>
#include "../qcommon/qcommon.h"
#include "unix_local.h"

#define	MAX_LOOPBACK	4

typedef struct
{
	byte	data[MAX_MSGLEN];
	int		datalen;
} loopmsg_t;

typedef struct
{
	loopmsg_t	msgs[MAX_LOOPBACK];
	int			get, send;
} loopback_t;


cvar_t		*net_shownet;
static cvar_t	*noudp;

static loopback_t	loopbacks[2];
static int			ip_sockets[2] = { -1, -1 };

static const char *NET_ErrorString (void)
{
	return strerror (errno);
}

//=============================================================================

static void NetadrToSockadr (const netadr_t *a, struct sockaddr_in *s)
{
	memset (s, 0, sizeof(*s));
	s->sin_family = AF_INET;
	s->sin_port = a->port;
	if (a->type == NA_BROADCAST)
		s->sin_addr.s_addr = INADDR_BROADCAST;
	else
		memcpy (&s->sin_addr.s_addr, a->ip, 4);
}

static void SockadrToNetadr (const struct sockaddr_in *s, netadr_t *a)
{
	memset (a, 0, sizeof(*a));
	a->type = NA_IP;
	memcpy (a->ip, &s->sin_addr.s_addr, 4);
	a->port = s->sin_port;
}


qboolean	NET_CompareAdr (netadr_t a, netadr_t b)
{
	if (a.type != b.type)
		return false;

	if (a.type == NA_LOOPBACK)
		return true;

	if (a.type == NA_IP)
		return !memcmp (a.ip, b.ip, 4) && a.port == b.port;

	return false;
}

/*
===================
NET_CompareBaseAdr

Compares without the port
===================
*/
qboolean	NET_CompareBaseAdr (netadr_t a, netadr_t b)
{
	if (a.type != b.type)
		return false;

	if (a.type == NA_LOOPBACK)
		return true;

	if (a.type == NA_IP)
		return !memcmp (a.ip, b.ip, 4);

	return false;
}

char	*NET_AdrToString (netadr_t a)
{
	static	char	s[64];

	if (a.type == NA_LOOPBACK)
		Com_sprintf (s, sizeof(s), "loopback");
	else if (a.type == NA_IP)
		Com_sprintf (s, sizeof(s), "%i.%i.%i.%i:%i", a.ip[0], a.ip[1], a.ip[2], a.ip[3], ntohs(a.port));
	else
		Com_sprintf (s, sizeof(s), "%02x%02x%02x%02x:%02x%02x%02x%02x%02x%02x:%i", a.ipx[0], a.ipx[1], a.ipx[2], a.ipx[3], a.ipx[4], a.ipx[5], a.ipx[6], a.ipx[7], a.ipx[8], a.ipx[9], ntohs(a.port));

	return s;
}


/*
=============
NET_StringToSockaddr

localhost
idnewt
idnewt:28000
192.246.40.70
192.246.40.70:28000

As on Windows: a name that starts with a digit is read as a dotted address, anything else is looked up; the number
after the last colon is the port.
=============
*/
static qboolean	NET_StringToSockaddr (const char *s, struct sockaddr_in *sadr)
{
	char	*colon;
	char	copy[128];

	memset (sadr, 0, sizeof(*sadr));
	sadr->sin_family = AF_INET;
	sadr->sin_port = 0;

	strncpy (copy, s, sizeof(copy) - 1);
	copy[sizeof(copy) - 1] = 0;
	// strip off a trailing :port if present
	for (colon = copy ; *colon ; colon++)
		if (*colon == ':')
		{
			*colon = 0;
			sadr->sin_port = htons((unsigned short)atoi(colon+1));
		}

	if (copy[0] >= '0' && copy[0] <= '9')
	{
		if (inet_pton (AF_INET, copy, &sadr->sin_addr) != 1)
			return false;
	}
	else
	{
		struct addrinfo	hints, *res;

		memset (&hints, 0, sizeof(hints));
		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_DGRAM;
		if (getaddrinfo (copy, NULL, &hints, &res) || !res)
			return false;
		sadr->sin_addr = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
		freeaddrinfo (res);
	}

	return true;
}

/*
=============
NET_StringToAdr

localhost
idnewt
idnewt:28000
192.246.40.70
192.246.40.70:28000
=============
*/
qboolean	NET_StringToAdr (char *s, netadr_t *a)
{
	struct sockaddr_in	sadr;

	if (!strcmp (s, "localhost"))
	{
		memset (a, 0, sizeof(*a));
		a->type = NA_LOOPBACK;
		return true;
	}

	if (!NET_StringToSockaddr (s, &sadr))
		return false;

	SockadrToNetadr (&sadr, a);

	return true;
}


qboolean	NET_IsLocalAddress (netadr_t adr)
{
	return adr.type == NA_LOOPBACK;
}

/*
=============================================================================

LOOPBACK BUFFERS FOR LOCAL PLAYER

=============================================================================
*/

static qboolean	NET_GetLoopPacket (netsrc_t sock, netadr_t *net_from, sizebuf_t *net_message)
{
	int		i;
	loopback_t	*loop;

	loop = &loopbacks[sock];

	if (loop->send - loop->get > MAX_LOOPBACK)
		loop->get = loop->send - MAX_LOOPBACK;

	if (loop->get >= loop->send)
		return false;

	i = loop->get & (MAX_LOOPBACK-1);
	loop->get++;

	memcpy (net_message->data, loop->msgs[i].data, loop->msgs[i].datalen);
	net_message->cursize = loop->msgs[i].datalen;
	memset (net_from, 0, sizeof(*net_from));
	net_from->type = NA_LOOPBACK;
	return true;

}


static void NET_SendLoopPacket (netsrc_t sock, int length, void *data)
{
	int		i;
	loopback_t	*loop;

	loop = &loopbacks[sock^1];

	i = loop->send & (MAX_LOOPBACK-1);
	loop->send++;

	memcpy (loop->msgs[i].data, data, length);
	loop->msgs[i].datalen = length;
}

//=============================================================================

/*
The errors a non-blocking UDP socket gives that are not errors: nothing to read or no room to send, and a port
unreachable report for an earlier packet.
*/
static qboolean NET_QuietError (int err)
{
	return err == EAGAIN || err == EWOULDBLOCK || err == ECONNREFUSED || err == EINTR;
}

qboolean	NET_GetPacket (netsrc_t sock, netadr_t *net_from, sizebuf_t *net_message)
{
	int 	ret;
	struct sockaddr_in	from;
	socklen_t	fromlen;
	int		net_socket;

	if (NET_GetLoopPacket (sock, net_from, net_message))
		return true;

	net_socket = ip_sockets[sock];
	if (net_socket == -1)
		return false;

	fromlen = sizeof(from);
	ret = recvfrom (net_socket, net_message->data, net_message->maxsize, 0, (struct sockaddr *)&from, &fromlen);
	if (ret == -1)
	{
		if (NET_QuietError (errno))
			return false;
		if (dedicated->value)	// let dedicated servers continue after errors
			Com_Printf ("NET_GetPacket: %s\n", NET_ErrorString());
		else
			Com_Error (ERR_DROP, "NET_GetPacket: %s", NET_ErrorString());
		return false;
	}

	SockadrToNetadr (&from, net_from);

	if (ret >= net_message->maxsize)
	{
		Com_Printf ("Oversize packet from %s\n", NET_AdrToString (*net_from));
		return false;
	}

	net_message->cursize = ret;
	return true;
}

//=============================================================================

void NET_SendPacket (netsrc_t sock, int length, void *data, netadr_t to)
{
	int		ret;
	struct sockaddr_in	addr;
	int		net_socket;

	if ( to.type == NA_LOOPBACK )
	{
		NET_SendLoopPacket (sock, length, data);
		return;
	}

	if (to.type == NA_IPX || to.type == NA_BROADCAST_IPX)
		return;		// no IPX
	if (to.type != NA_BROADCAST && to.type != NA_IP)
		Com_Error (ERR_FATAL, "NET_SendPacket: bad address type");

	net_socket = ip_sockets[sock];
	if (net_socket == -1)
		return;

	NetadrToSockadr (&to, &addr);

	ret = sendto (net_socket, data, length, 0, (struct sockaddr *)&addr, sizeof(addr));
	if (ret == -1)
	{
		int err = errno;

		// wouldblock is silent
		if (NET_QuietError (err))
			return;

		// some PPP links dont allow broadcasts
		if (err == EADDRNOTAVAIL && to.type == NA_BROADCAST)
			return;

		// fast-downloads: the client continues after a send error too (said on the console), as dedicated servers do
		Com_Printf ("NET_SendPacket ERROR: %s to %s\n", strerror (err), NET_AdrToString (to));
	}
}


//=============================================================================


/*
====================
NET_IPSocket

A non-blocking UDP socket with broadcast, bound to the address net_interface names ("localhost" or nothing: every
address) and the port; -1 (said on the console) if any step fails.
====================
*/
static int NET_IPSocket (char *net_interface, int port)
{
	int					newsocket;
	struct sockaddr_in	address;
	int					i = 1;

	if ((newsocket = socket (PF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP)) == -1)
	{
		if (errno != EAFNOSUPPORT)
			Com_Printf ("WARNING: UDP_OpenSocket: socket: %s\n", NET_ErrorString());
		return -1;
	}

	// make it broadcast capable
	if (setsockopt (newsocket, SOL_SOCKET, SO_BROADCAST, &i, sizeof(i)) == -1)
	{
		Com_Printf ("WARNING: UDP_OpenSocket: setsockopt SO_BROADCAST: %s\n", NET_ErrorString());
		close (newsocket);
		return -1;
	}

	// a 256 KB receive buffer, so a download at several MB/s survives a slow frame; not fatal if refused
	{
		int		rcvbuf = 256 * 1024;

		setsockopt (newsocket, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
	}

	if (!net_interface || !net_interface[0] || !Q_stricmp(net_interface, "localhost"))
	{
		memset (&address, 0, sizeof(address));
		address.sin_addr.s_addr = INADDR_ANY;
	}
	else
		NET_StringToSockaddr (net_interface, &address);

	if (port == PORT_ANY)
		address.sin_port = 0;
	else
		address.sin_port = htons((unsigned short)port);

	address.sin_family = AF_INET;

	if (bind (newsocket, (struct sockaddr *)&address, sizeof(address)) == -1)
	{
		Com_Printf ("WARNING: UDP_OpenSocket: bind: %s\n", NET_ErrorString());
		close (newsocket);
		return -1;
	}

	return newsocket;
}


/*
====================
NET_OpenIP
====================
*/
static void NET_OpenIP (void)
{
	cvar_t	*ip;
	int		port;
	int		dedicated_server;

	ip = Cvar_Get ("ip", "localhost", CVAR_NOSET);

	dedicated_server = Cvar_VariableValue ("dedicated");

	if (ip_sockets[NS_SERVER] == -1)
	{
		port = Cvar_Get("ip_hostport", "0", CVAR_NOSET)->value;
		if (!port)
		{
			port = Cvar_Get("hostport", "0", CVAR_NOSET)->value;
			if (!port)
			{
				port = Cvar_Get("port", va("%i", PORT_SERVER), CVAR_NOSET)->value;
			}
		}
		ip_sockets[NS_SERVER] = NET_IPSocket (ip->string, port);
		if (ip_sockets[NS_SERVER] == -1 && dedicated_server)
			Com_Error (ERR_FATAL, "Couldn't allocate dedicated server IP port");
	}


	// dedicated servers don't need client ports
	if (dedicated_server)
		return;

	if (ip_sockets[NS_CLIENT] == -1)
	{
		port = Cvar_Get("ip_clientport", "0", CVAR_NOSET)->value;
		if (!port)
		{
			port = Cvar_Get("clientport", va("%i", PORT_CLIENT), CVAR_NOSET)->value;
			if (!port)
				port = PORT_ANY;
		}
		ip_sockets[NS_CLIENT] = NET_IPSocket (ip->string, port);
		if (ip_sockets[NS_CLIENT] == -1)
			ip_sockets[NS_CLIENT] = NET_IPSocket (ip->string, PORT_ANY);
	}
}


/*
====================
NET_Config

A single player game will only use the loopback code
====================
*/
void	NET_Config (qboolean multiplayer)
{
	int		i;
	static	qboolean	old_config;

	if (old_config == multiplayer)
		return;

	old_config = multiplayer;

	if (!multiplayer)
	{	// shut down any existing sockets
		for (i=0 ; i<2 ; i++)
		{
			if (ip_sockets[i] != -1)
			{
				close (ip_sockets[i]);
				ip_sockets[i] = -1;
			}
		}
	}
	else
	{	// open sockets
		if (! noudp->value)
			NET_OpenIP ();
	}
}

//===================================================================


/*
====================
NET_Sleep

A dedicated server sleeps here up to msec, until a packet arrives on its socket (when it has one) or a line is typed
on the console (Sys_ConsoleInputFd). Anything else returns at once.
====================
*/
void NET_Sleep(int msec)
{
	struct timeval timeout;
	fd_set	fdset;
	int		console, highest = -1;

	if (dedicated && !dedicated->value)
		return; // we're not a server, just run full speed

	FD_ZERO(&fdset);
	if (ip_sockets[NS_SERVER] != -1 && ip_sockets[NS_SERVER] < FD_SETSIZE)
	{
		FD_SET(ip_sockets[NS_SERVER], &fdset); // network socket
		highest = ip_sockets[NS_SERVER];
	}
	console = Sys_ConsoleInputFd ();
	if (console >= 0 && console < FD_SETSIZE)
	{
		FD_SET(console, &fdset);
		if (console > highest)
			highest = console;
	}
	timeout.tv_sec = msec/1000;
	timeout.tv_usec = (msec%1000)*1000;
	select(highest+1, &fdset, NULL, NULL, &timeout);
}

/*
====================
NET_Init
====================
*/
void NET_Init (void)
{
	noudp = Cvar_Get ("noudp", "0", CVAR_NOSET);

	net_shownet = Cvar_Get ("net_shownet", "0", 0);
}


/*
====================
NET_Shutdown
====================
*/
void	NET_Shutdown (void)
{
	NET_Config (false);	// close sockets
}
