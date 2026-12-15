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

const char *Host_Scene (void)
{
	return "";
}

void Com_Printf (char *msg, ...)
{
	va_list	ap;

	va_start (ap, msg);
	vprintf (msg, ap);
	va_end (ap);
}

/*
===============
The probe of KP-RFC 0001, the module's side. GetGameExtensions checks what the server's table gives and may not call
the game's imports, so it records the first check that failed; the game's Init then reports it with the import error,
which ends the scenario. The environment variable KP_EXTPROBE chooses what the module answers: nothing (a valid table),
"large" (a valid table larger than the revision's) or "decline" (NULL).
===============
*/
static const kp_engine_base_t	*engine;
static const char				*probe_failed;
static int						probe_declined;
static void						(*probe_error) (char *fmt, ...);
static void						(*game_init) (void);
static void						(*game_shutdown) (void);

static const kp_game_base_t	valid_base = { sizeof(kp_game_base_t), KP_EXT_SPEC_VERSION };
static const struct
{
	kp_game_base_t	base;
	uint32_t		member_of_a_later_revision;
} large_base = { { sizeof(large_base), KP_EXT_SPEC_VERSION }, 7 };

static void Probe (int ok, const char *what)
{
	if (!ok && !probe_failed)
		probe_failed = what;
}

static const host_test_extension_t *TestExtension (void)
{
	return engine ? (const host_test_extension_t *)engine->GetExtension (HOST_TEST_EXTENSION) : NULL;
}

const kp_game_base_t *KP_EXT_CALL GetGameExtensions (const kp_engine_base_t *e)
{
	const char	*mode = getenv ("KP_EXTPROBE");
	char		unterminated[KP_EXT_NAME_BYTES];
	const host_test_extension_t	*table;

	engine = e;
	Probe (e && e->struct_size >= sizeof(kp_engine_base_t) && e->spec_version == KP_EXT_SPEC_VERSION && e->GetExtension,
		"the server's base table");
	if (!e || !e->GetExtension)
		return NULL;

	table = TestExtension ();
	Probe (table && table->magic == HOST_TEST_MAGIC, "the registered extension");
	Probe (TestExtension () == table, "the same pointer for the same name");
	Probe (!e->GetExtension ("KP_DRAFT_TEST_2"), "NULL for an unknown name");
	Probe (!e->GetExtension ("KP_COLLISION__V1"), "NULL for an invalid name");
	Probe (!e->GetExtension (""), "NULL for an empty name");
	memset (unterminated, 'A', sizeof(unterminated));
	Probe (!e->GetExtension (unterminated), "NULL for a name with no end within 64 bytes");

	if (mode && !strcmp (mode, "decline"))
	{
		probe_declined = 1;
		return NULL;
	}
	return mode && !strcmp (mode, "large") ? &large_base.base : &valid_base;
}

static void ProbeInit (void)
{
	if (probe_declined)
		Probe (!TestExtension (), "no table after the module declined");
	else if (engine)
		Probe (TestExtension () != NULL, "the table in Init");
	if (probe_failed)
		probe_error ("extension probe failed: %s", probe_failed);
	game_init ();
}

// the server's table is gone when it calls Shutdown (KP-RFC 0001, Section 5)
static void ProbeShutdown (void)
{
	if (engine && engine->GetExtension (HOST_TEST_EXTENSION))
		probe_error ("extension probe failed: the table is still there in Shutdown");
	game_shutdown ();
}

game_export_t *GetGameAPI (game_import_t *import)
{
	game_export_t	*game = Game_GetAPI (import);

	probe_error = import->error;
	game_init = game->Init;
	game->Init = ProbeInit;
	game_shutdown = game->Shutdown;
	game->Shutdown = ProbeShutdown;
	return game;
}
