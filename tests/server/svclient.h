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
 * svclient.h: the scripted clients (kpsvclient; tests/README.md, "The server scenarios"). A front end adds the clients,
 * steps them on its clock (SVC_Frame), hands each the datagrams that arrive for it (SVC_Receive) and carries what they
 * send: they send through the engine's NET_SendPacket, which the front end supplies, and SVC_Sending names the client
 * whose datagram it is handed. Include it after qcommon.h.
 */
#ifndef SVCLIENT_H
#define SVCLIENT_H

#define SVC_MAX_CLIENTS	32		// clients are numbered 1 to SVC_MAX_CLIENTS
#define SVC_LATENCY		1		// milliseconds from a datagram's arrival to the answer

typedef enum
{
	SVC_IDLE,			// before it joins
	SVC_CHALLENGING,	// it asked for a challenge
	SVC_CONNECTING,		// it has the challenge and asks to connect
	SVC_CONNECTED,		// it follows the handshake (or a map change)
	SVC_SPAWNED,		// it plays its input file
	SVC_LEFT			// it left, or was refused or sent away
} svc_state_t;

// a client at a numeric address ("10.0.0.1:27901") with its qport and input file, joining at join and leaving at leave
// (milliseconds of the front end's clock; leave 0: it stays); false: error says why
qboolean	SVC_Add (int number, const char *address, int qport, const char *input, int join, int leave, char *error,
	int size);
void		SVC_SetServer (netadr_t server);	// where the clients send
void		SVC_Frame (int now);				// each client sends what is due by now
void		SVC_Receive (int number, const byte *data, int len, int now);
int			SVC_NextDue (void);					// when a client next sends something; INT_MAX: none waits to
int			SVC_Find (netadr_t adr);			// the client at the address, or 0
int			SVC_Sending (void);					// the client whose datagram NET_SendPacket is handed, or 0
netadr_t	SVC_Address (int number);
void		SVC_Shutdown (void);

#endif
