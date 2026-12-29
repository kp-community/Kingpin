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
 * steps them on its clock (Svclient_Frame), hands each the datagrams that arrive for it (Svclient_Receive) and carries
 * what they send: they send through the engine's NET_SendPacket, which the front end supplies, and Svclient_Sending
 * names the client whose datagram it is handed. Include it after qcommon.h.
 */
#ifndef SVCLIENT_H
#define SVCLIENT_H

#define SVCLIENT_MAX		32	// clients are numbered 1 to SVCLIENT_MAX
#define SVCLIENT_LATENCY	1	// milliseconds from a datagram's arrival to the answer
#define SVCLIENT_RESEND		3000	// milliseconds before a client asks again for a challenge or a connection that got no
								// answer

// a client at a numeric address ("10.0.0.1:27901") with its qport and input file, joining at join and leaving at leave
// (milliseconds of the front end's clock; leave 0: it stays); false: error says why
qboolean	Svclient_Add (int number, const char *address, int qport, const char *input, int join, int leave, char *error,
	int size);
qboolean	Svclient_Option (int number, const char *option);	// challenge=wrong, rejoin=T, silent, handshake, cmp, fps,
																// fps=N; false: not one
void		Svclient_SetServer (netadr_t server);	// where the clients send
void		Svclient_Frame (int now);				// each client sends what is due by now
void		Svclient_Receive (int number, const byte *data, int len, int now);
int			Svclient_NextDue (void);				// when a client next sends something; INT_MAX: none waits to
int			Svclient_Find (netadr_t adr);			// the client at the address, or 0
int			Svclient_Sending (void);				// the client whose datagram NET_SendPacket is handed, or 0
netadr_t	Svclient_Address (int number);
qboolean	Svclient_Kpnp (int number);				// the client's datagrams are KPNP's: accepted as a KPNP client, and
												// not started again since
void		Svclient_Send (int number, int len, const void *data);	// a datagram from the client to the server
void		Svclient_Shutdown (void);

// svkpnp.c: the KPNP side of a client with the option kpnp, through libkpnp's client (svkpnp_null.c without libkpnp).
// A client sends its input file's moves, console commands and user info once it has entered its level.
typedef enum { SVKPNP_P32, SVKPNP_KPNP, SVKPNP_STOP, SVKPNP_IGNORED } svkpnp_answer_t;
typedef enum { SVKPNP_LIVE, SVKPNP_ENDED, SVKPNP_AGAIN } svkpnp_state_t;	// AGAIN: the server restarts, connect again
qboolean		Svkpnp_Available (void);		// false: the option kpnp is refused
qboolean		Svkpnp_Option (int number, const char *option);	// view=N, idle, garble, forbid (svkpnp.c); false: not one
void			Svkpnp_Word (int number, size_t request_len, char *word, size_t size);	// a new attempt: " kpnp=1" or ""
svkpnp_answer_t	Svkpnp_Answer (int number, const char *line, qboolean print, int now);	// a client_connect or print line
void			Svkpnp_Receive (int number, const byte *data, int len, int now);
svkpnp_state_t	Svkpnp_Frame (int number, int now);	// sends what is due, takes the library's events
int				Svkpnp_NextDue (int number);		// INT_MAX: nothing
qboolean		Svkpnp_Plays (int number);		// it has entered its level, is not leaving and is not idle: it sends its input file
qboolean		Svkpnp_Command (int number, const usercmd_t *cmd, int now);	// false: not sent, ask again
qboolean		Svkpnp_Console (int number, const char *text);	// a console command for the server; false: ask again
qboolean		Svkpnp_Userinfo (int number, const char *text);	// a new userinfo; false: ask again
void			Svkpnp_Close (int number);			// the client leaves; the connection ends at a later Svkpnp_Frame
void			Svkpnp_Shutdown (void);

#endif
