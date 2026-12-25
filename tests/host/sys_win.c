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
// the headless test host's system layer on Windows (the part every system shares is sys_host.c): the engine's
// win32/q_shwin.c with the virtual clock in place of its own. The host gives it a home folder, from HOME as on Unix,
// which the engine on Windows never has: a play writes its files there, where the scenarios compare them, and the
// game-interface trace writes the folder as ~ (gitrace.c)
#define Sys_Milliseconds	Sys_WinMilliseconds
#define Sys_HomeDir			Sys_WinHomeDir
#define Sys_LogDir			Sys_WinLogDir
#include "../../win32/q_shwin.c"		// NOLINT(bugprone-suspicious-include)
#undef Sys_Milliseconds
#undef Sys_HomeDir
#undef Sys_LogDir

#include <iphlpapi.h>
#include <stdlib.h>

#include "host.h"
#include "../server/gitrace.h"

const char	host_os[] = "windows";

// Sys_HomeDir reads it from HOME
void Host_SetHome (const char *dir)
{
	_putenv_s ("HOME", dir);
}

// the folder .kingpin in HOME, as on Unix
const char *Sys_HomeDir (void)
{
	static char	dir[MAX_OSPATH];
	const char	*home;

	if (!dir[0])
	{
		home = getenv ("HOME");
		if (home && home[0])
			Com_sprintf (dir, sizeof(dir), "%s/.kingpin", home);
	}
	return dir;
}

// the log file and crash/ go in the home folder, as on Unix: not beside the program, which every test shares
const char *Sys_LogDir (void)
{
	return Sys_HomeDir ();
}

// no dialog box when a game library cannot be loaded or crashes: the error ends the play
void Sys_Init (void)
{
	SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
}

static HMODULE	game_library;		// --game-library's, while the server runs its game

void Sys_UnloadGame (void)
{
	if (game_library && !FreeLibrary (game_library))
		Com_Error (ERR_FATAL, "FreeLibrary failed for the game library");
	game_library = NULL;
}

kp_set_game_extensions_t Sys_GetGameExtensionEntry (void)
{
	if (!game_library)
		return Game_SetExtensions;		// the stub game linked in
	return (kp_set_game_extensions_t)GetProcAddress (game_library, KP_SET_GAME_EXTENSIONS_NAME);
}

struct game_export_s *Sys_GetGameAPI (struct game_import_s *parms)
{
	gitrace_getapi_t	get_api = Game_GetAPI;
	const char			*path = Host_GameLibrary ();

	if (game_library)
		Com_Error (ERR_FATAL, "Sys_GetGameAPI without Sys_UnloadGame");

	if (path)
	{
		game_library = LoadLibraryA (path);
		if (!game_library)
			Com_Error (ERR_FATAL, "LoadLibrary (%s) failed: error %lu", path, GetLastError ());
		get_api = (gitrace_getapi_t)GetProcAddress (game_library, "GetGameAPI");
		if (!get_api)
		{
			Sys_UnloadGame ();
			Com_Error (ERR_FATAL, "%s has no GetGameAPI", path);
		}
	}
	return Host_Traced () ? Gitrace_Wrap (parms, get_api, Svrec_Trace) : get_api (parms);
}

void Sys_Setenv (const char *name, const char *value)
{
	_putenv_s (name, value);
}

// one of the system's IPv4 endpoint tables, UDP or TCP, with each row's owning process; NULL when it cannot be read
static void *EndpointTable (qboolean udp)
{
	DWORD	size = 0, status;
	void	*table = NULL, *grown;

	for (;;)
	{
		status = udp ? GetExtendedUdpTable (table, &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0)
			: GetExtendedTcpTable (table, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0);
		if (status != ERROR_INSUFFICIENT_BUFFER)
			break;
		grown = realloc (table, size);
		if (!grown)
			break;
		table = grown;
	}
	if (status != NO_ERROR)
	{
		free (table);
		return NULL;
	}
	return table;
}

// how many sockets the process holds bound to an address: its rows in the system's UDP and TCP tables (a socket that
// was never bound has no row; a server binds the sockets it opens)
int Host_OpenSockets (void)
{
	MIB_UDPTABLE_OWNER_PID	*udp = EndpointTable (true);
	MIB_TCPTABLE_OWNER_PID	*tcp = EndpointTable (false);
	DWORD					pid = GetCurrentProcessId (), i;
	int						sockets = 0;

	for (i = 0; udp && i < udp->dwNumEntries; i++)
		sockets += udp->table[i].dwOwningPid == pid;
	for (i = 0; tcp && i < tcp->dwNumEntries; i++)
		sockets += tcp->table[i].dwOwningPid == pid;
	free (udp);
	free (tcp);
	return sockets;
}

// Windows matches names without regard to case itself (Sys_CasePath does nothing): the test is Unix's
int Host_CasePathThreads (const char *dir)
{
	fprintf (stderr, "kphost: --casepath-test: Windows matches names without regard to case itself\n");
	return 1;
}
