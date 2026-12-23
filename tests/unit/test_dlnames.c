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
// unit tests of the names of a level's files (qcommon/dlnames.c), as both protocols' downloads name them. The file
// system is a fake: a list of the names it finds and of the names tied to a level.
//
// Partitions (what, partition, representative input, case):
//
//   fixed list    the files every game needs             77 names, each with a folder and a type    fixed_files
//   sky           the seven sides                        rt .. dn, winrefl                         sky_sides
//   sound         a name; a "#" path; a "*" sound; ""     sound/ + name; the path; none; none       sound_file
//                 a name that does not fit out           none, never cut                           sound_file
//   image         a "/" path; a bare name                the path; none                            image_file
//   texture       a name                                 textures/ + name + .tga                   texture_file
//   beside        an .mdx, an .md2, another type         the four a server may send; none          replacement_files
//                 max below four; a name near 64 bytes   the first max; the ones that fit          replacement_files
//   types         .glb .md3 .frames .eject, any case     a type sent beside a model                replacement_type
//                 .gltf .mdx .props, no type             not                                       replacement_type
//   original      a replacement, a sidecar               its name without the type                 original_of
//                 an original, no type, out too small    none                                      original_of
//   format        r_gltf 0, r_md3 0, a sidecar           off, off, on                              format_on
//   own copy      a .gltf found; a tied .glb; .glb off   the player's own; not; not                player_replacement
#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/dlnames.h"

// ---- the file system ----

static const char	*found[8];		// the names the search finds
static const char	*tied[8];		// the names tied to the level

static qboolean Listed (const char *const *list, const char *name)
{
	int		i;

	for (i = 0; i < 8 && list[i]; i++)
		if (!Q_stricmp ((char *)list[i], (char *)name))
			return true;
	return false;
}

int FS_LoadFile (char *path, void **buffer)
{
	if (buffer)
		*buffer = NULL;
	return Listed (found, path) ? 100 : -1;
}

qboolean FS_FileTied (const char *name)
{
	return Listed (tied, name);
}

static void Start (void)
{
	int		i;

	Fake_Reset ();
	for (i = 0; i < 8; i++)
		found[i] = tied[i] = NULL;
	Cvar_Get ("r_gltf", "1", 0)->value = 1;
	Cvar_Get ("r_md3", "1", 0)->value = 1;
}

// ---- the lists ----

static void test_fixed_files (void)
{
	int		i;

	TEST_CHECK (dl_num_fixed == 77);
	for (i = 0; i < dl_num_fixed; i++)
	{
		TEST_CHECK (strchr (dl_fixed_files[i], '/') && strrchr (dl_fixed_files[i], '.')
			&& strlen (dl_fixed_files[i]) < MAX_QPATH);
		TEST_MSG ("%s", dl_fixed_files[i]);
	}
	TEST_CHECK (!strcmp (dl_fixed_files[0], "pics/armor.tga"));
	TEST_CHECK (!strcmp (dl_fixed_files[dl_num_fixed - 1], "models/weapons/v_tomgun/rhand.mdx"));
}

static void test_sky_sides (void)
{
	TEST_CHECK (!strcmp (dl_sky_sides[0], "rt"));
	TEST_CHECK (!strcmp (dl_sky_sides[5], "dn"));
	TEST_CHECK (!strcmp (dl_sky_sides[6], "winrefl"));
}

// ---- the names of configuration strings ----

static void test_sound_file (void)
{
	char	out[MAX_QPATH], tight[17];

	Start ();
	TEST_CHECK (DL_SoundFile ("weapons/hmg/hmg.wav", out, sizeof(out)) && !strcmp (out, "sound/weapons/hmg/hmg.wav"));
	TEST_CHECK (DL_SoundFile ("#music/track.ogg", out, sizeof(out)) && !strcmp (out, "music/track.ogg"));
	TEST_CHECK (!DL_SoundFile ("*pain100_1.wav", out, sizeof(out)));
	TEST_CHECK (!DL_SoundFile ("", out, sizeof(out)));
	TEST_CHECK (DL_SoundFile ("misc/a.wav", tight, sizeof(tight)) && !strcmp (tight, "sound/misc/a.wav"));
	TEST_CHECK (!DL_SoundFile ("misc/ab.wav", tight, sizeof(tight)));
}

static void test_image_file (void)
{
	char	out[MAX_QPATH];

	Start ();
	TEST_CHECK (DL_ImageFile ("/pics/h_hmg.tga", out, sizeof(out)) && !strcmp (out, "pics/h_hmg.tga"));
	TEST_CHECK (!DL_ImageFile ("i_health", out, sizeof(out)));
	TEST_CHECK (!DL_ImageFile ("", out, sizeof(out)));
}

static void test_texture_file (void)
{
	char	out[MAX_QPATH], tight[24];

	Start ();
	TEST_CHECK (DL_TextureFile ("bar/wall1", out, sizeof(out)) && !strcmp (out, "textures/bar/wall1.tga"));
	TEST_CHECK (DL_TextureFile ("bar/wall12", tight, sizeof(tight)) && !strcmp (tight, "textures/bar/wall12.tga"));
	TEST_CHECK (!DL_TextureFile ("bar/wall123", tight, sizeof(tight)));
}

// ---- the files beside a model ----

static void test_replacement_files (void)
{
	static const char	model[] = "models/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.mdx";
	char				out[8][MAX_QPATH];

	Start ();
	TEST_CHECK (DL_ReplacementFiles ("models/props/chair/tris.mdx", out, 8) == 4);
	TEST_CHECK (!strcmp (out[0], "models/props/chair/tris.glb"));
	TEST_CHECK (!strcmp (out[1], "models/props/chair/tris.md3"));
	TEST_CHECK (!strcmp (out[2], "models/props/chair/tris.frames"));
	TEST_CHECK (!strcmp (out[3], "models/props/chair/tris.eject"));
	TEST_CHECK (DL_ReplacementFiles ("models/weapons/grenade/tris.md2", out, 8) == 4);
	TEST_CHECK (!strcmp (out[0], "models/weapons/grenade/tris.glb"));
	TEST_CHECK (DL_ReplacementFiles ("models/props/chair/tris.glb", out, 8) == 0);
	TEST_CHECK (DL_ReplacementFiles ("models/props/chair/tris", out, 8) == 0);
	TEST_CHECK (DL_ReplacementFiles ("models/props/chair/tris.mdx", out, 2) == 2);
	TEST_CHECK (!strcmp (out[1], "models/props/chair/tris.md3"));

	// 57 characters before the type: X.glb and X.md3 have 61, X.eject 63, X.frames 64, which does not fit
	TEST_CHECK (strlen (model) == 61);
	TEST_CHECK (DL_ReplacementFiles (model, out, 8) == 3);
	TEST_CHECK (strlen (out[2]) == 63 && !strcmp (out[2] + 57, ".eject"));
}

static void test_replacement_type (void)
{
	Start ();
	TEST_CHECK (DL_ReplacementType ("models/a/b.glb"));
	TEST_CHECK (DL_ReplacementType ("models/a/b.GLB"));
	TEST_CHECK (DL_ReplacementType ("models/a/b.md3"));
	TEST_CHECK (DL_ReplacementType ("models/a/b.frames"));
	TEST_CHECK (DL_ReplacementType ("players/a/b.eject"));
	TEST_CHECK (!DL_ReplacementType ("models/a/b.gltf"));
	TEST_CHECK (!DL_ReplacementType ("models/a/b.mdx"));
	TEST_CHECK (!DL_ReplacementType ("models/a/b.mdx.props"));
	TEST_CHECK (!DL_ReplacementType ("models/a.b/c"));
}

static void test_original_of (void)
{
	char	out[MAX_QPATH], tight[10];

	Start ();
	TEST_CHECK (DL_OriginalOf ("models/a/b.glb", out, sizeof(out)) && !strcmp (out, "models/a/b"));
	TEST_CHECK (DL_OriginalOf ("models/a/b.frames", out, sizeof(out)) && !strcmp (out, "models/a/b"));
	TEST_CHECK (!DL_OriginalOf ("models/a/b.mdx", out, sizeof(out)));
	TEST_CHECK (!DL_OriginalOf ("models/a/b", out, sizeof(out)));
	TEST_CHECK (!DL_OriginalOf ("models/a/b.glb", tight, sizeof(tight)));
}

static void test_format_on (void)
{
	Start ();
	TEST_CHECK (DL_FormatOn ("models/a/b.glb"));
	Cvar_Get ("r_gltf", "1", 0)->value = 0;
	TEST_CHECK (!DL_FormatOn ("models/a/b.glb"));
	TEST_CHECK (DL_FormatOn ("models/a/b.md3"));
	Cvar_Get ("r_md3", "1", 0)->value = 0;
	TEST_CHECK (!DL_FormatOn ("models/a/b.md3"));
	TEST_CHECK (DL_FormatOn ("models/a/b.frames"));
	TEST_CHECK (DL_FormatOn ("models/a/b.tga"));
}

static void test_player_replacement (void)
{
	Start ();
	TEST_CHECK (!DL_PlayerReplacement ("models/a/b.mdx"));
	found[0] = "models/a/b.gltf";
	TEST_CHECK (DL_PlayerReplacement ("models/a/b.mdx"));
	TEST_CHECK (!DL_PlayerReplacement ("models/a/b.glb"));		// not an original's name
	found[0] = "models/a/b.glb";
	tied[0] = "models/a/b.glb";
	TEST_CHECK (!DL_PlayerReplacement ("models/a/b.mdx"));		// the server's, for this level
	tied[0] = NULL;
	TEST_CHECK (DL_PlayerReplacement ("models/a/b.md2"));
	Cvar_Get ("r_gltf", "1", 0)->value = 0;
	TEST_CHECK (!DL_PlayerReplacement ("models/a/b.mdx"));		// the renderer would not draw it
	found[0] = "models/a/b.frames";
	Cvar_Get ("r_gltf", "1", 0)->value = 1;
	TEST_CHECK (!DL_PlayerReplacement ("models/a/b.mdx"));		// a sidecar is not a replacement
}

TEST_LIST = {
	{ "fixed_files", test_fixed_files },
	{ "sky_sides", test_sky_sides },
	{ "sound_file", test_sound_file },
	{ "image_file", test_image_file },
	{ "texture_file", test_texture_file },
	{ "replacement_files", test_replacement_files },
	{ "replacement_type", test_replacement_type },
	{ "original_of", test_original_of },
	{ "format_on", test_format_on },
	{ "player_replacement", test_player_replacement },
	{ NULL, NULL }
};
