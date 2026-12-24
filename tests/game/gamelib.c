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
// the stub game as a game library of its own, for kphost --game-library: its export, and what the stub game and
// game/q_shared.c take from the host when it is linked in. It plays a scene without sv lines, as kphost plays a
// scenario with a game library.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../game/q_shared.h"
#include "../../game/game.h"
#include "../../game/kp_ext.h"
#include "../host/host.h"

// KP_GAME_SCENE: a scene's text whose sv lines the game plays (frame 0's while the level loads); unset, none
const char *Host_Scene (void)
{
	const char	*scene = getenv ("KP_GAME_SCENE");

	return scene ? scene : "";
}

void Com_Printf (char *msg, ...)
{
	va_list	ap;

	va_start (ap, msg);
	vprintf (msg, ap);
	va_end (ap);
}

// The probe of KP-RFC 0002, the module's side. SetGameExtensions checks what the server's GetExtension gives and may
// not call the game's imports, so it records the first check that failed; the game's Init then reports it with the
// import error, which ends the scenario, as does an Init that no call of SetGameExtensions came before. With the
// environment variable KP_EXTPROBE set to "none" the module expects no table for the test extension, as in the
// engine's own program, which does not register it (host.dedicated_console).
static kp_get_extension_t	get_extension;
static const char			*probe_failed;
static int					probe_calls;
static int					probe_unregistered;	// KP_EXTPROBE=none
static void					(*probe_error) (char *fmt, ...);
static void					(*game_init) (void);
static void					(*game_shutdown) (void);

static void Probe (int ok, const char *what)
{
	if (!ok && !probe_failed)
		probe_failed = what;
}

static const host_test_extension_t *TestExtension (void)
{
	return get_extension ? get_extension (HOST_TEST_EXTENSION) : NULL;
}

void KP_EXT_CALL SetGameExtensions (kp_get_extension_t GetExtension)
{
	const char	*mode = getenv ("KP_EXTPROBE");
	char		unterminated[KP_EXT_NAME_BYTES];
	const host_test_extension_t	*table;

	get_extension = GetExtension;
	Game_SetExtensions (GetExtension);
	probe_calls++;
	Probe (GetExtension != NULL, "the server's GetExtension");
	if (!GetExtension)
		return;

	probe_unregistered = mode && !strcmp (mode, "none");
	table = TestExtension ();
	if (probe_unregistered)
		Probe (!table, "NULL for a name the server did not register");
	else
		Probe (table && table->magic == HOST_TEST_MAGIC, "the registered extension");
	Probe (TestExtension () == table, "the same pointer for the same name");
	Probe (!GetExtension ("KPTEST_DRAFT_PROBE_2"), "NULL for an unknown name");
	Probe (!GetExtension ("KP_COLLISION__V1"), "NULL for an invalid name");
	Probe (!GetExtension (""), "NULL for an empty name");
	memset (unterminated, 'A', sizeof(unterminated));
	Probe (!GetExtension (unterminated), "NULL for a name with no end within 64 bytes");
	Game_SetExtensions (GetExtension);		// the stub game's own lookups
}

static void ProbeInit (void)
{
	Probe (probe_calls == 1, "one call of SetGameExtensions, before Init");
	if (probe_unregistered)
		Probe (!TestExtension (), "no table in Init for a name the server did not register");
	else
		Probe (TestExtension () != NULL, "the table in Init");
	if (probe_failed)
		probe_error ("extension probe failed: %s", probe_failed);
	game_init ();
}

// once the server begins to call Shutdown its lookups give NULL (KP-RFC 0002, Section 5: a server should; ours does)
static void ProbeShutdown (void)
{
	if (!get_extension || get_extension (HOST_TEST_EXTENSION))
		probe_error ("extension probe failed: no call of SetGameExtensions, or the table is still there in Shutdown");
	game_shutdown ();
}

game_export_t *GetGameAPI (game_import_t *import)
{
	game_export_t	*game = Game_GetAPI (import);

	get_extension = NULL;	// each load starts the probe again, whether or not the library stayed mapped
	probe_failed = NULL;
	probe_calls = probe_unregistered = 0;
	probe_error = import->error;
	game_init = game->Init;
	game->Init = ProbeInit;
	game_shutdown = game->Shutdown;
	game->Shutdown = ProbeShutdown;
	return game;
}
