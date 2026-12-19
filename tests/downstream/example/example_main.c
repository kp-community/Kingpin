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
 * example_main.c: the engine part of the example module. Each call prints a "downstream:" line, which the tests read
 * for the order of the calls. At start-up it registers two console variables and a command; the second variable
 * announces the module to servers in the userinfo.
 */
#include "qcommon/qcommon.h"
#include "qcommon/kpmodule.h"

static void EXAMPLE_Hello_f (void)
{
	// any server can send "example_hello": it only prints
	Com_Printf ("downstream: example hello\n");
}

static void EXAMPLE_Startup (void)
{
	Com_Printf ("downstream: example startup\n");
	Cvar_Get ("example_greeting", "1", CVAR_ARCHIVE);
	Cvar_Get ("example_ver", "0.1", CVAR_USERINFO | CVAR_NOSET);
	Cmd_AddCommand ("example_hello", EXAMPLE_Hello_f);
}

static void EXAMPLE_Shutdown (void)
{
	Com_Printf ("downstream: example shutdown\n");
	Cmd_RemoveCommand ("example_hello");
}

static void EXAMPLE_RendererLoaded (void)
{
	Com_Printf ("downstream: example renderer\n");
}

static void EXAMPLE_GameFolderChanged (void)
{
	Com_Printf ("downstream: example gamefolder\n");
}

static void EXAMPLE_MapRegistering (void)
{
	Com_Printf ("downstream: example mapregistering\n");
}

const kpmodule_t	EXAMPLE_EngineModule = {
	KPMODULE_INIT,
	.Startup = EXAMPLE_Startup,
	.Shutdown = EXAMPLE_Shutdown,
	.RendererLoaded = EXAMPLE_RendererLoaded,
	.GameFolderChanged = EXAMPLE_GameFolderChanged,
	.MapRegistering = EXAMPLE_MapRegistering,
};
