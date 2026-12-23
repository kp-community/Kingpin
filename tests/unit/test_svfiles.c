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
// unit tests of what the server offers for download (server/sv_files.c): the rule both protocols' requests and a KPNP
// level's file list share. The file system is a fake: where the search finds each name.
//
// Partitions (what, partition, representative input, case):
//
//   settings      allow_download 0; a folder's switch 0  nothing sent; nothing of that folder      sendable_settings
//                 every switch on                        sent
//   names         a leading dot or slash, a trailing     not sent                                  sendable_names
//                 slash, no folder, a type the game
//                 does not download
//   source        missing; a module's asset              not sent                                  sendable_source
//                 a map in a pak; a model in a pak       not sent; sent, not listed                sendable_source
//                 a loose file; a link's file            sent and listed                           sendable_source
//   list          a level                                no entry yet                              build_empty
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"

// the server's settings (sv_main.c)
cvar_t	*allow_download, *allow_download_players, *allow_download_models, *allow_download_sounds, *allow_download_maps;

// ---- the file system ----

typedef struct
{
	const char	*name;
	int			kind;		// FS_HIT_*
} where_t;

static where_t	files[8];

// a type the game downloads (the real rule is files.c's): a name with a type, other than .cfg
qboolean FS_DownloadAllowed (const char *name)
{
	const char	*type = strrchr (name, '.');

	return name[0] && type && Q_stricmp ((char *)type, ".cfg") && !strstr (name, "..");
}

int FS_LoadFileFrom (char *path, void **buffer, fsfrom_t *from)
{
	int		i;

	for (i = 0; i < 8 && files[i].name; i++)
		if (!strcmp (files[i].name, path))
		{
			if (from)
			{
				from->kind = files[i].kind;
				from->rank = 1;
			}
			return 100;
		}
	if (from)
	{
		from->kind = FS_HIT_NONE;
		from->rank = -1;
	}
	return -1;
}

static void Start (void)
{
	Fake_Reset ();
	memset (files, 0, sizeof(files));
	allow_download = Cvar_Get ("allow_download", "1", 0);
	allow_download_players = Cvar_Get ("allow_download_players", "1", 0);
	allow_download_models = Cvar_Get ("allow_download_models", "1", 0);
	allow_download_sounds = Cvar_Get ("allow_download_sounds", "1", 0);
	allow_download_maps = Cvar_Get ("allow_download_maps", "1", 0);
	allow_download->value = allow_download_players->value = allow_download_models->value = 1;
	allow_download_sounds->value = allow_download_maps->value = 1;
}

static void Put (int i, const char *name, int kind)
{
	files[i].name = name;
	files[i].kind = kind;
}

// ---- the offer ----

static void test_sendable_settings (void)
{
	static const char *const	names[] = { "maps/x.bsp", "models/a/b.mdx", "sound/a/b.wav", "players/a/head.mdx" };
	cvar_t						**switches[] = { &allow_download_maps, &allow_download_models, &allow_download_sounds,
		&allow_download_players };
	int							i, j;

	Start ();
	for (i = 0; i < 4; i++)
		Put (i, names[i], FS_HIT_FOLDER);
	Put (4, "pics/a.tga", FS_HIT_FOLDER);
	for (i = 0; i < 4; i++)
		TEST_CHECK (SV_FileSendable (names[i]));
	allow_download->value = 0;
	for (i = 0; i < 4; i++)
		TEST_CHECK (!SV_FileSendable (names[i]));
	TEST_CHECK (!SV_FileSendable ("pics/a.tga"));
	allow_download->value = 1;
	for (i = 0; i < 4; i++)
	{
		(*switches[i])->value = 0;
		for (j = 0; j < 4; j++)
		{
			TEST_CHECK (SV_FileSendable (names[j]) == (i != j));
			TEST_MSG ("%s with the switch of %s off", names[j], names[i]);
		}
		TEST_CHECK (SV_FileSendable ("pics/a.tga"));
		(*switches[i])->value = 1;
	}
}

static void test_sendable_names (void)
{
	Start ();
	Put (0, ".hidden/a.tga", FS_HIT_FOLDER);
	Put (1, "a.tga", FS_HIT_FOLDER);
	Put (2, "pics/", FS_HIT_FOLDER);
	Put (3, "pics/autoexec.cfg", FS_HIT_FOLDER);
	TEST_CHECK (!SV_FileSendable (".hidden/a.tga"));
	TEST_CHECK (!SV_FileSendable ("/pics/a.tga"));
	TEST_CHECK (!SV_FileSendable ("a.tga"));
	TEST_CHECK (!SV_FileSendable ("pics/"));
	TEST_CHECK (!SV_FileSendable ("pics/autoexec.cfg"));
}

static void test_sendable_source (void)
{
	Start ();
	Put (0, "maps/pak.bsp", FS_HIT_PACK);
	Put (1, "models/pak/tris.mdx", FS_HIT_PACK);
	Put (2, "models/mod/tris.mdx", FS_HIT_MODULE);
	Put (3, "maps/loose.bsp", FS_HIT_FOLDER);
	Put (4, "models/link/tris.mdx", FS_HIT_LINK);
	TEST_CHECK (!SV_FileSendable ("maps/missing.bsp") && !SV_FileListed ("maps/missing.bsp"));
	TEST_CHECK (!SV_FileSendable ("models/mod/tris.mdx") && !SV_FileListed ("models/mod/tris.mdx"));
	TEST_CHECK (!SV_FileSendable ("maps/pak.bsp") && !SV_FileListed ("maps/pak.bsp"));
	TEST_CHECK (SV_FileSendable ("models/pak/tris.mdx") && !SV_FileListed ("models/pak/tris.mdx"));
	TEST_CHECK (SV_FileSendable ("maps/loose.bsp") && SV_FileListed ("maps/loose.bsp"));
	TEST_CHECK (SV_FileSendable ("models/link/tris.mdx") && SV_FileListed ("models/link/tris.mdx"));
	allow_download_maps->value = 0;
	TEST_CHECK (!SV_FileListed ("maps/loose.bsp"));
}

// ---- the level's list ----

static void test_build_empty (void)
{
	static char	cs[MAX_CONFIGSTRINGS][MAX_QPATH];
	sv_file_t	out[4];
	int			left = 9;

	Start ();
	TEST_CHECK (SV_FilesBuild ((const char (*)[MAX_QPATH])cs, NULL, 0, out, 4, 1048576, &left) == 0);
	TEST_CHECK (left == 0);
	TEST_CHECK (SV_FileOf (0) == NULL);
}

TEST_LIST = {
	{ "sendable_settings", test_sendable_settings },
	{ "sendable_names", test_sendable_names },
	{ "sendable_source", test_sendable_source },
	{ "build_empty", test_build_empty },
	{ NULL, NULL }
};
