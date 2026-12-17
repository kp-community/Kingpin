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
// the platform's TCP and thread services for a unit test (fake_tcp.h): the eight functions client/cl_master.c calls. The clock
// moves only in Sys_TcpWaitRead: to the time the peer's next step is due, or by the time asked for. A use the engine must not make
// (a socket used after it was closed, closed twice, a handle that was not given out, a buffer that is too small) is a bug in the
// unit under test and ends the program.
#include <stdlib.h>
#include <string.h>
#include "../../client/cl_sys.h"
#include "fake_tcp.h"

#define FAKE_SOCKET		((sys_socket_t)77)
#define FAKE_THREAD		((void *)&fake_thread_handle)

unsigned	fake_tick;
char		fake_tcp_sent[1024];
int			fake_tcp_sentlen;
char		fake_tcp_host[96];
int			fake_tcp_port, fake_tcp_connect_ms;
int			fake_tcp_connects, fake_tcp_closes, fake_tcp_recvs, fake_thread_releases;
int			fake_tcp_waits[300];
int			fake_tcp_numwaits;

static int					fake_thread_handle;
static int					connect_result, connect_delay;
static int					socket_open;
static const fake_tcp_step_t	*steps;
static int					nsteps, step, offset;
static unsigned				step_due;		// when the current step is readable
static int					send_per_call, send_fail_after;
static int					thread_mode;
static sys_threadfunc_t		kept_func;
static void					*kept_arg;

static void fake_die (const char *what)
{
	fprintf (stderr, "fake_tcp: %s\n", what);
	abort ();
}

void Fake_TcpReset (unsigned clock_start)
{
	fake_tick = clock_start;
	fake_tcp_sentlen = 0;
	memset (fake_tcp_sent, 0, sizeof(fake_tcp_sent));
	fake_tcp_host[0] = 0;
	fake_tcp_port = fake_tcp_connect_ms = 0;
	fake_tcp_connects = fake_tcp_closes = fake_tcp_recvs = fake_thread_releases = 0;
	fake_tcp_numwaits = 0;
	connect_result = SYS_TCP_OK;
	connect_delay = 0;
	socket_open = 0;
	steps = NULL;
	nsteps = step = offset = 0;
	step_due = 0;
	send_per_call = 0;
	send_fail_after = -1;
	thread_mode = FAKE_THREAD_INLINE;
	kept_func = NULL;
	kept_arg = NULL;
}

void Fake_TcpConnect (int result, int delay_ms)
{
	connect_result = result;
	connect_delay = delay_ms;
}

void Fake_TcpPeer (const fake_tcp_step_t *s, int count)
{
	steps = s;
	nsteps = count;
	step = offset = 0;
}

void Fake_TcpSendLimit (int per_call, int fail_after)
{
	send_per_call = per_call;
	send_fail_after = fail_after;
}

void Fake_Threads (int mode)
{
	thread_mode = mode;
}

void Fake_RunThread (void)
{
	sys_threadfunc_t	f = kept_func;

	if (!f)
		fake_die ("no thread to run");
	kept_func = NULL;
	f (kept_arg);
}

// when the step after the current one is readable: its delay after this one
static void next_step (void)
{
	step++;
	offset = 0;
	if (step < nsteps)
		step_due += (unsigned)steps[step].delay_ms;
}

int Sys_TcpConnect (const char *host, int port, int timeout_ms, sys_socket_t *s)
{
	fake_tcp_connects++;
	snprintf (fake_tcp_host, sizeof(fake_tcp_host), "%s", host);
	fake_tcp_port = port;
	fake_tcp_connect_ms = timeout_ms;
	fake_tick += (unsigned)connect_delay;
	if (connect_result != SYS_TCP_OK)
		return connect_result;
	*s = FAKE_SOCKET;
	socket_open = 1;
	step = offset = 0;
	step_due = fake_tick;
	if (nsteps > 0)
		step_due += (unsigned)steps[0].delay_ms;
	return SYS_TCP_OK;
}

int Sys_TcpWaitRead (sys_socket_t s, int ms)
{
	if (s != FAKE_SOCKET || !socket_open)
		fake_die ("Sys_TcpWaitRead on a socket that is not open");
	if (fake_tcp_numwaits < (int)(sizeof(fake_tcp_waits) / sizeof(fake_tcp_waits[0])))
		fake_tcp_waits[fake_tcp_numwaits] = ms;
	fake_tcp_numwaits++;

	if (step < nsteps && steps[step].kind == FAKE_TCP_DATA && offset > 0)
		return 1;		// bytes left of the current step
	if (step < nsteps && (int)(step_due - fake_tick) <= ms)
	{
		if ((int)(step_due - fake_tick) > 0)
			fake_tick = step_due;
		return steps[step].kind == FAKE_TCP_ERROR ? -1 : 1;
	}
	fake_tick += (unsigned)(ms > 0 ? ms : 0);
	return 0;
}

int Sys_TcpSend (sys_socket_t s, const char *data, int len)
{
	int		n = len;

	if (s != FAKE_SOCKET || !socket_open)
		fake_die ("Sys_TcpSend on a socket that is not open");
	if (send_fail_after >= 0 && fake_tcp_sentlen >= send_fail_after)
		return -1;
	if (send_per_call > 0 && n > send_per_call)
		n = send_per_call;
	if (send_fail_after >= 0 && n > send_fail_after - fake_tcp_sentlen)
		n = send_fail_after - fake_tcp_sentlen;
	if (fake_tcp_sentlen + n > (int)sizeof(fake_tcp_sent))
		fake_die ("more bytes sent than the test keeps");
	memcpy (fake_tcp_sent + fake_tcp_sentlen, data, n);
	fake_tcp_sentlen += n;
	return n;
}

int Sys_TcpRecv (sys_socket_t s, char *buf, int len)
{
	const fake_tcp_step_t	*st;
	int						n;

	if (s != FAKE_SOCKET || !socket_open)
		fake_die ("Sys_TcpRecv on a socket that is not open");
	if (len < 1)
		fake_die ("Sys_TcpRecv with no room");
	fake_tcp_recvs++;
	if (step >= nsteps || (int)(step_due - fake_tick) > 0)
		fake_die ("Sys_TcpRecv with nothing to read");
	st = &steps[step];
	if (st->kind == FAKE_TCP_CLOSE)
		return 0;
	if (st->kind == FAKE_TCP_ERROR)
		return -1;
	n = st->len - offset;
	if (n > len)
		n = len;
	memcpy (buf, st->data + offset, n);
	offset += n;
	if (offset >= st->len)
		next_step ();
	return n;
}

void Sys_TcpClose (sys_socket_t s)
{
	if (s != FAKE_SOCKET || !socket_open)
		fake_die ("Sys_TcpClose on a socket that is not open");
	socket_open = 0;
	fake_tcp_closes++;
}

void *Sys_ThreadStart (sys_threadfunc_t func, void *arg)
{
	if (thread_mode == FAKE_THREAD_FAIL)
		return NULL;
	if (thread_mode == FAKE_THREAD_DEFER)
	{
		kept_func = func;
		kept_arg = arg;
		return FAKE_THREAD;
	}
	func (arg);
	return FAKE_THREAD;
}

void Sys_ThreadRelease (void *thread)
{
	if (thread != FAKE_THREAD)
		fake_die ("Sys_ThreadRelease of a handle that was not given out");
	fake_thread_releases++;
}

unsigned Sys_TickMs (void)
{
	return fake_tick;
}
