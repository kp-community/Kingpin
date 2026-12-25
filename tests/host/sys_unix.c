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
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <setjmp.h>

#define Sys_Milliseconds	Sys_HostMilliseconds
#include "../../unix/q_shunix.c"		// NOLINT(bugprone-suspicious-include)
#undef Sys_Milliseconds

#include "host.h"
#include "../server/gitrace.h"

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

void Sys_Init (void)
{
}

char *Sys_ConsoleInput (void)
{
	return Host_ConsoleInput ();
}

int Sys_ConsoleInputFd (void)
{
	return -1;
}

void Sys_ConsoleOutput (char *string)
{
	fputs (string, stdout);
	Clrec_Print (string);
	Svrec_Print (string);
}

static void	*game_library;		// --game-library's, while the server runs its game

void Sys_UnloadGame (void)
{
	if (game_library && dlclose (game_library))
		Com_Error (ERR_FATAL, "dlclose failed for the game library: %s", dlerror ());
	game_library = NULL;
}

kp_set_game_extensions_t Sys_GetGameExtensionEntry (void)
{
	kp_set_game_extensions_t	set;

	if (!game_library)
		return Game_SetExtensions;		// the stub game linked in
	*(void **)&set = dlsym (game_library, KP_SET_GAME_EXTENSIONS_NAME);
	return set;
}

struct game_export_s *Sys_GetGameAPI (struct game_import_s *parms)
{
	gitrace_getapi_t	get_api = Game_GetAPI;
	const char			*path = Host_GameLibrary ();

	if (game_library)
		Com_Error (ERR_FATAL, "Sys_GetGameAPI without Sys_UnloadGame");

	if (path)
	{
		game_library = dlopen (path, RTLD_NOW | RTLD_LOCAL);
		if (!game_library)
			Com_Error (ERR_FATAL, "dlopen (%s) failed: %s", path, dlerror ());
		*(void **)&get_api = dlsym (game_library, "GetGameAPI");
		if (!get_api)
		{
			Sys_UnloadGame ();
			Com_Error (ERR_FATAL, "%s has no GetGameAPI", path);
		}
	}
	return Host_Traced () ? Gitrace_Wrap (parms, get_api, Svrec_Trace) : get_api (parms);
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

void Sys_Setenv (const char *name, const char *value)
{
	setenv (name, value, 1);
}

int Sys_ParentalLock (char *password, int size)
{
	return 0;
}

// how many of the process's open files are sockets (Linux's /proc/self/fd)
int Host_OpenSockets (void)
{
	DIR				*dir = opendir ("/proc/self/fd");
	struct dirent	*e;
	char			path[300], target[64];
	ssize_t			n;
	int				sockets = 0;

	if (!dir)
		return 0;
	while ((e = readdir (dir)))
	{
		snprintf (path, sizeof(path), "/proc/self/fd/%s", e->d_name);
		n = readlink (path, target, sizeof(target) - 1);
		if (n > 0)
		{
			target[n] = 0;
			sockets += !strncmp (target, "socket:", 7);
		}
	}
	closedir (dir);
	return sockets;
}

/*
The lookups of the sound loader thread and the main thread share Sys_CasePath's folder cache (unix/q_shunix.c): threads
look up names in a folder that was created a moment ago, which is read again on every lookup, so any unlocked use of the
cache shows up as a wrong answer or under a sanitizer (tests/README.md, "The headless test host").
*/
#define CASE_THREADS	4
#define CASE_NAMES		16
#define CASE_ROUNDS		3000

static char	case_dir[MAX_OSPATH];
static atomic_int	case_failed;

static void *CaseThread (void *arg)
{
	int		i, k, n = (int)(intptr_t)arg;
	char	path[MAX_OSPATH + 64], want[MAX_OSPATH + 64];

	for (i = 0; i < CASE_ROUNDS; i++)
	{
		k = (i + n) % CASE_NAMES;
		snprintf (path, sizeof(path), "%s/sound/s%d.WAV", case_dir, k);
		snprintf (want, sizeof(want), "%s/Sound/S%d.wav", case_dir, k);
		if (!Sys_CasePath (path, (int)strlen (case_dir)) || strcmp (path, want))
			atomic_store (&case_failed, 1);
	}
	return NULL;
}

// threads look up names in a new folder at once (see above), a new folder under dir; 0 when every answer was right
int Host_CasePathThreads (const char *dir)
{
	pthread_t	threads[CASE_THREADS];
	char		path[MAX_OSPATH + 64];
	FILE		*f;
	int			i;

	Com_sprintf (case_dir, sizeof(case_dir), "%s", dir);
	Sys_Mkdir (case_dir);
	Com_sprintf (case_dir, sizeof(case_dir), "%s/case%d", dir, (int)getpid ());
	Sys_Mkdir (case_dir);
	Com_sprintf (path, sizeof(path), "%s/Sound", case_dir);
	Sys_Mkdir (path);
	for (i = 0; i < CASE_NAMES; i++)
	{
		Com_sprintf (path, sizeof(path), "%s/Sound/S%d.wav", case_dir, i);
		f = fopen (path, "wb");
		if (!f)
			return 1;
		fclose (f);
	}
	for (i = 0; i < CASE_THREADS; i++)
		if (pthread_create (&threads[i], NULL, CaseThread, (void *)(intptr_t)i))
			return 1;
	for (i = 0; i < CASE_THREADS; i++)
		pthread_join (threads[i], NULL);
	return atomic_load (&case_failed);
}
