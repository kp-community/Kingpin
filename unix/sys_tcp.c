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
 * sys_tcp.c: the Linux side of win32/sys_tcp.c, the client's background threads and TCP connection (client/cl_sys.h)
 * for the master server query (client/cl_master.c) and the sound loader (client/snd_async.c). Uses no engine state, so
 * it links into a tool beside cl_master.c on its own. A peer that closes the connection does not raise SIGPIPE (MSG_NOSIGNAL).
 */
#include <sys/select.h>
#include <sys/socket.h>
#include <netdb.h>
#include <netinet/in.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "../client/cl_sys.h"

typedef struct
{
	sys_threadfunc_t	func;
	void				*arg;
} threadstart_t;

static void *ThreadMain (void *p)
{
	threadstart_t	ts = *(threadstart_t *)p;

	free (p);
	ts.func (ts.arg);
	return NULL;
}

// the handle is the thread's pthread_t, allocated here and freed by Sys_ThreadRelease
void *Sys_ThreadStart (sys_threadfunc_t func, void *arg)
{
	threadstart_t	*ts;
	pthread_t		*thread;

	ts = malloc (sizeof(*ts));
	thread = malloc (sizeof(*thread));
	if (!ts || !thread)
	{
		free (ts);
		free (thread);
		return NULL;
	}
	ts->func = func;
	ts->arg = arg;
	if (pthread_create (thread, NULL, ThreadMain, ts))
	{
		free (ts);
		free (thread);
		return NULL;
	}
	return thread;
}

void Sys_ThreadRelease (void *thread)
{
	pthread_detach (*(pthread_t *)thread);
	free (thread);
}

void Sys_SleepMs (int ms)
{
	struct timespec	ts;

	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (long)(ms % 1000) * 1000000;
	nanosleep (&ts, NULL);
}

unsigned Sys_TickMs (void)
{
	struct timespec	ts;

	clock_gettime (CLOCK_MONOTONIC, &ts);
	return (unsigned)((uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000);
}

int Sys_TcpConnect (const char *host, int port, int timeout_ms, sys_socket_t *out)
{
	struct addrinfo		hints, *res;
	struct sockaddr_in	sa;
	int					s, flags, r;

	*out = SYS_NO_SOCKET;
	memset (&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if (getaddrinfo (host, NULL, &hints, &res) || !res)
		return SYS_TCP_NOHOST;
	memcpy (&sa, res->ai_addr, sizeof(sa));
	freeaddrinfo (res);
	sa.sin_port = htons ((unsigned short)port);
	s = socket (AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
	if (s < 0)
		return SYS_TCP_NOSOCKET;

	// connect without blocking, to wait at most timeout_ms (whole seconds) for the answer
	flags = fcntl (s, F_GETFL);
	fcntl (s, F_SETFL, flags | O_NONBLOCK);
	if (connect (s, (struct sockaddr *)&sa, sizeof(sa)) < 0)
	{
		fd_set			wr;
		struct timeval	tv;
		int				err = 0;
		socklen_t		len = sizeof(err);

		if (errno != EINPROGRESS || s >= FD_SETSIZE)
		{
			close (s);
			return SYS_TCP_FAILED;
		}
		FD_ZERO (&wr);
		FD_SET (s, &wr);
		tv.tv_sec = timeout_ms / 1000;
		tv.tv_usec = 0;
		r = select (s + 1, NULL, &wr, NULL, &tv);
		if (r <= 0 || getsockopt (s, SOL_SOCKET, SO_ERROR, &err, &len) || err)
		{
			close (s);
			return r == 0 ? SYS_TCP_TIMEOUT : SYS_TCP_FAILED;
		}
	}
	fcntl (s, F_SETFL, flags);
	*out = (sys_socket_t)s;
	return SYS_TCP_OK;
}

int Sys_TcpWaitRead (sys_socket_t s, int ms)
{
	fd_set			rd;
	struct timeval	tv;
	int				r;

	if (s < 0 || s >= FD_SETSIZE)
		return -1;
	FD_ZERO (&rd);
	FD_SET ((int)s, &rd);
	tv.tv_sec = ms / 1000;
	tv.tv_usec = (ms % 1000) * 1000;
	r = select ((int)s + 1, &rd, NULL, NULL, &tv);
	return r > 0 ? 1 : (r == 0 ? 0 : -1);
}

int Sys_TcpSend (sys_socket_t s, const char *data, int len)
{
	return (int)send ((int)s, data, len, MSG_NOSIGNAL);
}

int Sys_TcpRecv (sys_socket_t s, char *buf, int len)
{
	return (int)recv ((int)s, buf, len, 0);
}

void Sys_TcpClose (sys_socket_t s)
{
	close ((int)s);
}
