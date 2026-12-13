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
// the headless test host's system layer on Unix: the engine's unix/q_shunix.c with the virtual clock in place of its
// own
#include <stdlib.h>
#include <setjmp.h>

#define Sys_Milliseconds	Sys_HostMilliseconds
#include "../../unix/q_shunix.c"		// NOLINT(bugprone-suspicious-include)
#undef Sys_Milliseconds

#include "host.h"

const char	host_os[] = "linux";
int			host_time;
jmp_buf		host_quit;

int Sys_Milliseconds (void)
{
	curtime = host_time;
	return curtime;
}

// Sys_HomeDir reads it from HOME
void Host_SetHome (const char *dir)
{
	setenv ("HOME", dir, 1);
}

double Sys_MicroSeconds (void)
{
	return host_time * 1000.0;
}

unsigned Sys_TickMs (void)
{
	return (unsigned)host_time;
}

void Sys_Error (char *error, ...)
{
	va_list	ap;
	char	text[1024];

	va_start (ap, error);
	vsnprintf (text, sizeof(text), error, ap);
	va_end (ap);
	fprintf (stderr, "kphost: Sys_Error: %s\n", text);
	exit (3);
}

// after Com_Quit has shut the client and the server down
void Sys_Quit (void)
{
	longjmp (host_quit, 1);
}

void Sys_Init (void)
{
}

char *Sys_ConsoleInput (void)
{
	return NULL;
}

int Sys_ConsoleInputFd (void)
{
	return -1;
}

void Sys_ConsoleOutput (char *string)
{
	fputs (string, stdout);
	Clrec_Print (string);
}

struct game_export_s *Sys_GetGameAPI (struct game_import_s *parms)
{
	return Game_GetAPI (parms);
}

void Sys_UnloadGame (void)
{
}

void Sys_CopyProtect (void)
{
}

void Sys_CrashReport (const char *why, void *exception_pointers)
{
}

uint64_t Sys_PhysicalMemory (void)
{
	return (uint64_t)1 << 30;
}

void Sys_Setenv (const char *name, const char *value)
{
	setenv (name, value, 1);
}

int Sys_ParentalLock (char *password, int size)
{
	return 0;
}

int Sys_DefaultLanguageId (void)
{
	return 0x09;
}

void Sys_LaunchHeat (void)
{
}

void Sys_OpenURL (const char *url)
{
}

// the master server query and the sound loader: no thread starts (the sound loader loads in the frame) and no connection
// is made
void *Sys_ThreadStart (sys_threadfunc_t func, void *arg)
{
	return NULL;
}

void Sys_ThreadRelease (void *thread)
{
}

void Sys_SleepMs (int ms)
{
	struct timespec	ts;

	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (long)(ms % 1000) * 1000000;
	nanosleep (&ts, NULL);
}

int Sys_TcpConnect (const char *host, int port, int timeout_ms, sys_socket_t *s)
{
	return SYS_TCP_NOSOCKET;
}

int Sys_TcpWaitRead (sys_socket_t s, int ms)
{
	return -1;
}

int Sys_TcpSend (sys_socket_t s, const char *data, int len)
{
	return -1;
}

int Sys_TcpRecv (sys_socket_t s, char *buf, int len)
{
	return -1;
}

void Sys_TcpClose (sys_socket_t s)
{
}
