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
// the platform's TCP and thread services as a unit test controls them (fake_tcp.c): a scripted peer on a clock that only the
// waits move, so a test of the master server query needs no socket, thread or real time
#ifndef KP_UNIT_FAKE_TCP_H
#define KP_UNIT_FAKE_TCP_H

// one thing the peer does: it sends len bytes of data, closes the connection, or fails the read, delay_ms after the step before
enum { FAKE_TCP_DATA, FAKE_TCP_CLOSE, FAKE_TCP_ERROR };

typedef struct
{
	int			kind;
	int			delay_ms;	// after the previous step became readable (the first: after the connect)
	const char	*data;		// FAKE_TCP_DATA only
	int			len;
} fake_tcp_step_t;

// what Sys_ThreadStart does
enum { FAKE_THREAD_INLINE, FAKE_THREAD_DEFER, FAKE_THREAD_FAIL };

void Fake_TcpReset (unsigned clock_start);					// no peer, a new script, the clock at clock_start, the counters at 0
void Fake_TcpConnect (int result, int delay_ms);			// what the next Sys_TcpConnect returns (a SYS_TCP_ value) and the time it takes
void Fake_TcpPeer (const fake_tcp_step_t *steps, int count);	// the script; after its last step the peer is silent
void Fake_TcpSendLimit (int per_call, int fail_after);		// Sys_TcpSend takes at most per_call bytes (0: all) and fails once fail_after bytes went (-1: never)
void Fake_Threads (int mode);								// FAKE_THREAD_*
void Fake_RunThread (void);									// runs the function a FAKE_THREAD_DEFER start kept

extern unsigned	fake_tick;									// what Sys_TickMs returns
extern char		fake_tcp_sent[1024];						// every byte Sys_TcpSend took
extern int		fake_tcp_sentlen;
extern char		fake_tcp_host[96];							// what the last Sys_TcpConnect was asked for
extern int		fake_tcp_port, fake_tcp_connect_ms;
extern int		fake_tcp_connects, fake_tcp_closes, fake_tcp_recvs, fake_thread_releases;
extern int		fake_tcp_waits[300];						// the ms of each Sys_TcpWaitRead
extern int		fake_tcp_numwaits;

#endif
