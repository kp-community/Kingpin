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
#include "../../game/kp_file.h"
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
static const char				*probe_file;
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

/*
The file service extension on the real search path of a game folder tests/server/fileprobe.py made: the
pak file pak9.pak holds kp_probe/in_pak.txt and kp_probe/dup.txt, the folder kp_probe has loose.txt, empty.txt, dup.txt,
max.bin (64 MiB), big.bin (64 MiB and a byte) and huge.bin (4 GiB and 5 bytes). Returns the first check that failed, NULL when all passed. One buffer
is left outstanding on purpose: kphost checks that the server released it.
*/
#define	FILE_CHECK(cond, text)	do { if (!(cond)) return text; } while (0)

static int Equal (const void *data, uint32_t size, const char *text)
{
	return size == strlen (text) && !memcmp (data, text, size) && ((const char *)data)[size] == 0;
}

static const char *FileProbe (void)
{
	const kp_file_draft1_t	*f = (const kp_file_draft1_t *)engine->GetExtension (KP_FILE_EXTENSION);
	static const char		*refused[] = {"../maps/x.bsp", "/etc/passwd", "c:/x", "a\\b", "defs//x.txt", "defs/x.txt/", "nul.txt", "",
		"a/../b", "COM1", "dir/lpt9.txt", "Aux.dat", "conin$", "nul .txt", "x.", "dir/x ",
		"123456789012345678901234567890123456789012345678901234567890123x"};
	void		*data;
	uint32_t	size, i;
	char		name[64];

	FILE_CHECK (f && f->Load && f->Free && f->Source, "the file service table");
	FILE_CHECK (engine->GetExtension (KP_FILE_EXTENSION) == (const void *)f, "the same file service table twice");

	// checks 2 and 3: the files, in another letter case too; a pak file before a loose file; a folder is not found
	FILE_CHECK (f->Load ("kp_probe/in_pak.txt", &data, &size) == KP_FILE_OK && Equal (data, size, "in the pak\n"), "a file of a pak file");
	f->Free (data);
	FILE_CHECK (f->Load ("KP_Probe/IN_PAK.TXT", &data, &size) == KP_FILE_OK && Equal (data, size, "in the pak\n"), "a pak file's file in another case");
	f->Free (data);
	FILE_CHECK (f->Load ("kp_probe/loose.txt", &data, &size) == KP_FILE_OK && Equal (data, size, "loose\n"), "a loose file");
	f->Free (data);
	FILE_CHECK (f->Load ("KP_PROBE/Loose.Txt", &data, &size) == KP_FILE_OK && Equal (data, size, "loose\n"), "a loose file in another case");
	f->Free (data);
	FILE_CHECK (f->Load ("kp_probe/empty.txt", &data, &size) == KP_FILE_OK && size == 0 && data && ((char *)data)[0] == 0, "an empty file");
	f->Free (data);
	FILE_CHECK (f->Load ("kp_probe/dup.txt", &data, &size) == KP_FILE_OK && Equal (data, size, "pak"), "the pak file before the loose file");
	f->Free (data);
	FILE_CHECK (f->Load ("kp_probe/nothing.txt", &data, &size) == KP_FILE_NOT_FOUND && !data && !size, "a file that is not there");
	FILE_CHECK (f->Load ("kp_probe", &data, &size) == KP_FILE_NOT_FOUND && !data && !size, "a folder");

	// check 4: 64 MiB is read, a byte more is not
	FILE_CHECK (f->Load ("kp_probe/max.bin", &data, &size) == KP_FILE_OK && size == KP_FILE_MAX_SIZE
		&& ((char *)data)[size] == 0 && ((char *)data)[size - 1] == 'm', "a file of 64 MiB");
	f->Free (data);
	FILE_CHECK (f->Load ("kp_probe/big.bin", &data, &size) == KP_FILE_TOO_LARGE && !data && !size, "a file of 64 MiB and a byte");
	FILE_CHECK (f->Load ("kp_probe/huge.bin", &data, &size) == KP_FILE_TOO_LARGE && !data && !size, "a file of 4 GiB and 5 bytes");

	// checks 5 and 6: the refusals, with NULL and 0 after each
	for (i = 0; i < sizeof(refused) / sizeof(refused[0]); i++)
	{
		data = (void *)1;
		size = 9;
		FILE_CHECK (f->Load (refused[i], &data, &size) == KP_FILE_REFUSED && !data && !size, "a refused path");
		FILE_CHECK (f->Source (refused[i], name, sizeof(name)) == KP_FILE_REFUSED && name[0] == 0, "Source of a refused path");
	}
	FILE_CHECK (f->Load (NULL, &data, &size) == KP_FILE_REFUSED, "a NULL path");
	FILE_CHECK (f->Source (NULL, name, sizeof(name)) == KP_FILE_REFUSED, "Source of a NULL path");
	FILE_CHECK (f->Source ("kp_probe/loose.txt", NULL, 64) == KP_FILE_REFUSED, "Source with a NULL name");
	f->Free (NULL);

	// checks 10 to 16: the source names, the size against the name, no change beyond the size
	memset (name, 0x55, sizeof(name));
	FILE_CHECK (f->Source ("kp_probe/in_pak.txt", name, sizeof(name)) == KP_FILE_OK && !strcmp (name, "install:main/pak9.pak"), "the source of a pak file's file");
	FILE_CHECK (f->Source ("kp_probe/dup.txt", name, sizeof(name)) == KP_FILE_OK && !strcmp (name, "install:main/pak9.pak"), "the source of a file in both");
	FILE_CHECK (f->Source ("KP_PROBE/LOOSE.TXT", name, sizeof(name)) == KP_FILE_OK && !strcmp (name, "install:main/-"), "the source of a loose file");
	FILE_CHECK (f->Source ("kp_probe/empty.txt", name, sizeof(name)) == KP_FILE_OK && !strcmp (name, "install:main/-"), "the source of an empty file");
	FILE_CHECK (f->Source ("kp_probe/big.bin", name, sizeof(name)) == KP_FILE_OK && !strcmp (name, "install:main/-"), "Source ignores the size limit");
	FILE_CHECK (f->Source ("kp_probe/nothing.txt", name, sizeof(name)) == KP_FILE_NOT_FOUND && name[0] == 0, "Source of a file that is not there");
	FILE_CHECK (f->Source ("kp_probe", name, sizeof(name)) == KP_FILE_NOT_FOUND, "Source of a folder");
	memset (name, 0x55, sizeof(name));
	FILE_CHECK (f->Source ("kp_probe/in_pak.txt", name, 22) == KP_FILE_OK && name[21] == 0 && name[22] == 0x55, "a size of the name's length and 1");
	memset (name, 0x55, sizeof(name));
	FILE_CHECK (f->Source ("kp_probe/in_pak.txt", name, 21) == KP_FILE_NO_FIT && name[0] == 0 && name[21] == 0x55, "a size of the name's length");
	memset (name, 0x55, sizeof(name));
	FILE_CHECK (f->Source ("kp_probe/in_pak.txt", name, 1) == KP_FILE_NO_FIT && name[0] == 0 && name[1] == 0x55, "a size of 1");
	FILE_CHECK (f->Source ("kp_probe/in_pak.txt", name, 0) == KP_FILE_NO_FIT, "a size of 0");
	// check 8: a buffer is left outstanding for the server to release
	FILE_CHECK (f->Load ("kp_probe/in_pak.txt", &data, &size) == KP_FILE_OK, "the buffer left outstanding");
	return NULL;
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
	else if (engine && getenv ("KP_EXTPROBE") && !strcmp (getenv ("KP_EXTPROBE"), "file"))
	{
		probe_file = FileProbe ();
		Probe (!probe_file, probe_file);
	}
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
