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
// unit tests of the client's side of a level's files (client/cl_files.c). The file system is a fake: a list of the
// names the search finds.
//
// Partitions (what, partition, representative input, case):
//
//   answers       any entry of a KPNP level's list       skipped, from 0; nothing pending          want_skip
//   protocol 32   a replacement or sidecar, no original  wanted                                    replacement_p32
//   replacement   an .mdx or .md2 original installed    not wanted                                replacement_p32
//                 download_replacements 0                not wanted                                replacement_p32
//                 its format's setting off               not wanted                                replacement_p32
//                 not a type sent beside a model         not wanted                                replacement_p32
//   line          no download; a download running        none; "file: Nk / Mk (P%)"                download_line
#include "acutest.h"
#include "../../client/client.h"
#include "../../client/cl_files.h"
#include "fakes.h"

// what cl_files.c reads of the client
client_static_t	cls;
static int		have_kb, total_kb;

void CL_DownloadProgressKB (int *have, int *total)
{
	*have = have_kb;
	*total = total_kb;
}

// ---- the file system ----

static const char	*found[8];		// the names the search finds

static qboolean Found (const char *name)
{
	int		i;

	for (i = 0; i < 8 && found[i]; i++)
		if (!Q_stricmp ((char *)found[i], (char *)name))
			return true;
	return false;
}

int FS_LoadFile (char *path, void **buffer)
{
	if (buffer)
		*buffer = NULL;
	return Found (path) ? 100 : -1;
}

qboolean FS_FileTied (const char *name)
{
	return false;
}

static void Start (void)
{
	int		i;

	Fake_Reset ();
	for (i = 0; i < 8; i++)
		found[i] = NULL;
	memset (&cls, 0, sizeof(cls));
	CL_FilesInit ();
	Cvar_Get ("download_replacements", "1", 0)->value = 1;
	Cvar_Get ("r_gltf", "1", 0)->value = 1;
	Cvar_Get ("r_md3", "1", 0)->value = 1;
}

// ---- the answers ----

static void test_want_skip (void)
{
	cl_fileentry_t	e;
	int				from = 5;

	Start ();
	memset (&e, 0, sizeof(e));
	strcpy (e.path, "maps/kpdm1.bsp");
	e.length = 1000;
	e.needed = true;
	e.in_band = true;
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_SKIP);
	TEST_CHECK (from == 0);
	TEST_CHECK (!CL_FilesPending ());
}

// ---- the rule for replacements ----

static void test_replacement_p32 (void)
{
	Start ();
	TEST_CHECK (CL_ReplacementWanted ("models/a/b.glb", false));		// a complete new model
	TEST_CHECK (CL_ReplacementWanted ("models/a/b.md3", false));
	TEST_CHECK (CL_ReplacementWanted ("models/a/b.frames", false));
	TEST_CHECK (CL_ReplacementWanted ("models/a/b.eject", false));
	found[0] = "models/a/b.mdx";
	TEST_CHECK (!CL_ReplacementWanted ("models/a/b.glb", false));
	TEST_CHECK (!CL_ReplacementWanted ("models/a/b.frames", false));
	found[0] = "models/a/b.md2";
	TEST_CHECK (!CL_ReplacementWanted ("models/a/b.md3", false));
	found[0] = NULL;
	Cvar_Get ("download_replacements", "1", 0)->value = 0;
	TEST_CHECK (!CL_ReplacementWanted ("models/a/b.glb", false));
	TEST_CHECK (!CL_ReplacementWanted ("models/a/b.frames", false));
	Cvar_Get ("download_replacements", "1", 0)->value = 1;
	Cvar_Get ("r_gltf", "1", 0)->value = 0;
	TEST_CHECK (!CL_ReplacementWanted ("models/a/b.glb", false));
	TEST_CHECK (CL_ReplacementWanted ("models/a/b.md3", false));
	Cvar_Get ("r_md3", "1", 0)->value = 0;
	TEST_CHECK (!CL_ReplacementWanted ("models/a/b.md3", false));
	TEST_CHECK (!CL_ReplacementWanted ("models/a/b.mdx", false));
	TEST_CHECK (!CL_ReplacementWanted ("models/a/b.tga", false));
}

// ---- the console's line ----

static void test_download_line (void)
{
	char	text[MAX_QPATH + 64];

	Start ();
	TEST_CHECK (!CL_DownloadLine (text, sizeof(text)));
	cls.download = stdout;		// (only looked at for NULL)
	strcpy (cls.downloadname, "maps/kpdm1.bsp");
	cls.downloadpercent = 30;
	have_kb = 3;
	total_kb = 10;
	TEST_CHECK (CL_DownloadLine (text, sizeof(text)));
	TEST_CHECK (!strcmp (text, "maps/kpdm1.bsp: 3k / 10k (30%)"));
	TEST_MSG ("%s", text);
}

TEST_LIST = {
	{ "want_skip", test_want_skip },
	{ "replacement_p32", test_replacement_p32 },
	{ "download_line", test_download_line },
	{ NULL, NULL }
};
