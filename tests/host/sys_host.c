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
// the headless test host's system layer, the part every system shares: the virtual clock, the errors and the quit,
// the console, and a random source that repeats. The system's own part is sys_unix.c or sys_win.c.
#include <setjmp.h>
#include <stdlib.h>

#include "../../qcommon/qcommon.h"
#include "../../client/cl_sys.h"
#include "host.h"

int			host_time;
jmp_buf		host_quit;

int Sys_Milliseconds (void)
{
	curtime = host_time;
	return curtime;
}

double Sys_MicroSeconds (void)
{
	return host_time * 1000.0;
}

void Sys_Error (char *error, ...)
{
	va_list	ap;
	char	text[1024];

	va_start (ap, error);
	vsnprintf (text, sizeof(text), error, ap);
	va_end (ap);
	fprintf (stderr, "kphost: Sys_Error: %s\n", text);
	KPLOG (LA_CORE, LL_ERROR, "sys.error", "msg=%s", KPLog_Q (text));
	KPLog_Shutdown ();
	exit (3);
}

// after Com_Quit has shut the client and the server down
void Sys_Quit (void)
{
	longjmp (host_quit, 1);
}

char *Sys_ConsoleInput (void)
{
	return Host_ConsoleInput ();
}

void Sys_ConsoleOutput (char *string)
{
	fputs (string, stdout);
	Clrec_Print (string);
	Svrec_Print (string);
}

void Sys_AllowTaskSwitch (void)
{
}

void Sys_CrashReport (const char *why, void *exception_pointers)
{
}

uint64_t Sys_PhysicalMemory (void)
{
	return (uint64_t)1 << 30;
}

// the system's random source as a fixed sequence, so that plays repeat
void Sys_RandomBytes (void *buffer, size_t size)
{
	static unsigned int	seed = 1;
	unsigned char		*p = buffer;

	while (size--)
		*p++ = (unsigned char)Q_rand_r (&seed);
}

int Sys_ParentalLock (char *password, int size)
{
	return 0;
}
