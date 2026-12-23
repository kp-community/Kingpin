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
// unit tests of the names of a level's files (qcommon/dlnames.c), as both protocols' downloads name them.
//
// Partitions (what, partition, representative input, case):
//
//   fixed list    the files every game needs             77 names, each with a folder and a type    fixed_files
//   sky           the seven sides                        rt .. dn, winrefl                         sky_sides
//                 a sky's file; one that does not fit    env/ + sky + side + .tga; none            sky_sides
//   type          the last part's type, any case         yes; not a folder's dot, not another      has_type
//   sound         a name; a "#" path; a "*" sound; ""     sound/ + name; the path; none; none       sound_file
//                 a name that does not fit out           none, never cut                           sound_file
//   image         a "/" path; a bare name                the path; none                            image_file
//   texture       a name                                 textures/ + name + .tga                   texture_file
//   sidecars      a .glb, an .md3                        its .frames and .eject                    sidecar_files
//                 an .mdx, .md2, .gltf, .frames, no type none: never a replacement                 sidecar_files
//                 the table's files beside a model       DL_SIDECARS                               sidecar_files
//                 a name near 64 bytes                   the ones that fit                         sidecar_files
//   types         .glb .md3 (models), .frames .eject     a new model format, any case              new_model_type
//                 .gltf .mdx .props, no type             not                                       new_model_type
//   stem          a new model, a file beside one         its name without the type                 model_stem
//                 an original, no type, out too small    none                                      model_stem
//   model files   an original's, a new model's names     X.mdx X.md2; X.glb X.md3; none too long   model_names
//                 found by the search, any case          found; not the other kind                 model_names
//   format        r_gltf 0, r_md3 0, a sidecar           off, off, on                              format_on
//   kept images   the console fonts, any case; others    kept; not                                 renderer_keeps
#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/dlnames.h"

// ---- the file system ----

static const char	*found[4];		// the names the search finds

const char *const	fs_original_types[2] = { ".mdx", ".md2" };

int FS_LoadFile (char *path, void **buffer)
{
	int		i;

	if (buffer)
		*buffer = NULL;
	for (i = 0; i < 4 && found[i]; i++)
		if (!Q_stricmp ((char *)found[i], path))
			return 100;
	return -1;
}

static void Start (void)
{
	int		i;

	Fake_Reset ();
	for (i = 0; i < 4; i++)
		found[i] = NULL;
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
	char	out[MAX_QPATH], tight[16];

	TEST_CHECK (!strcmp (dl_sky_sides[0], "rt"));
	TEST_CHECK (!strcmp (dl_sky_sides[5], "dn"));
	TEST_CHECK (!strcmp (dl_sky_sides[6], "winrefl"));
	TEST_CHECK (DL_SkyFile ("night", 6, out, sizeof(out)) && !strcmp (out, "env/nightwinrefl.tga"));
	TEST_CHECK (DL_SkyFile ("night", 0, tight, sizeof(tight)) && !strcmp (tight, "env/nightrt.tga"));
	TEST_CHECK (!DL_SkyFile ("nights", 0, tight, sizeof(tight)));
}

static void test_has_type (void)
{
	TEST_CHECK (DL_HasType ("x.pak", ".pak"));
	TEST_CHECK (DL_HasType ("models/a/B.PAK", ".pak"));
	TEST_CHECK (!DL_HasType ("models/a.pak/b", ".pak"));
	TEST_CHECK (!DL_HasType ("models/a/b.pak2", ".pak"));
	TEST_CHECK (!DL_HasType ("pak", ".pak"));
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

// ---- new models ----

static void test_sidecar_files (void)
{
	static const char	model[] = "models/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.glb";
	char				out[DL_SIDECARS][MAX_QPATH];
	int					i, sidecars = 0;

	Start ();
	for (i = 0; i < dl_num_new_types; i++)
		sidecars += !dl_new_types[i].model;
	TEST_CHECK (sidecars == DL_SIDECARS);
	TEST_CHECK (DL_SidecarFiles ("models/props/chair/tris.glb", out) == 2);
	TEST_CHECK (!strcmp (out[0], "models/props/chair/tris.frames") && !strcmp (out[1], "models/props/chair/tris.eject"));
	TEST_CHECK (DL_SidecarFiles ("models/props/chair/tris.MD3", out) == 2);
	TEST_CHECK (DL_SidecarFiles ("models/props/chair/tris.mdx", out) == 0);		// an original: never a replacement beside it
	TEST_CHECK (DL_SidecarFiles ("models/props/chair/tris.md2", out) == 0);
	TEST_CHECK (DL_SidecarFiles ("models/props/chair/tris.gltf", out) == 0);
	TEST_CHECK (DL_SidecarFiles ("models/props/chair/tris.frames", out) == 0);
	TEST_CHECK (DL_SidecarFiles ("models/props/chair/tris", out) == 0);
	TEST_CHECK (DL_SidecarFiles ("models/props.x/chair", out) == 0);

	// 58 characters before the type: X.eject has 64, which does not fit; X.frames 65
	TEST_CHECK (strlen (model) == 62);
	TEST_CHECK (DL_SidecarFiles (model, out) == 0);
}

static void test_new_model_type (void)
{
	Start ();
	TEST_CHECK (DL_NewModelType ("models/a/b.glb") && DL_NewModelType ("models/a/b.glb")->model);
	TEST_CHECK (DL_NewModelType ("models/a/b.GLB") != NULL);
	TEST_CHECK (DL_NewModelType ("models/a/b.md3") && DL_NewModelType ("models/a/b.md3")->model);
	TEST_CHECK (DL_NewModelType ("models/a/b.frames") && !DL_NewModelType ("models/a/b.frames")->model);
	TEST_CHECK (DL_NewModelType ("players/a/b.eject") && !DL_NewModelType ("players/a/b.eject")->model);
	TEST_CHECK (!DL_NewModelType ("models/a/b.gltf"));
	TEST_CHECK (!DL_NewModelType ("models/a/b.mdx"));
	TEST_CHECK (!DL_NewModelType ("models/a/b.mdx.props"));
	TEST_CHECK (!DL_NewModelType ("models/a.b/c"));
}

static void test_model_stem (void)
{
	char	out[MAX_QPATH], tight[10];

	Start ();
	TEST_CHECK (DL_ModelStem ("models/a/b.glb", out, sizeof(out)) && !strcmp (out, "models/a/b"));
	TEST_CHECK (DL_ModelStem ("models/a/b.frames", out, sizeof(out)) && !strcmp (out, "models/a/b"));
	TEST_CHECK (!DL_ModelStem ("models/a/b.mdx", out, sizeof(out)));
	TEST_CHECK (!DL_ModelStem ("models/a/b", out, sizeof(out)));
	TEST_CHECK (!DL_ModelStem ("models/a/b.glb", tight, sizeof(tight)));
}

static void test_model_names (void)
{
	char	out[DL_MODEL_NAMES][MAX_QPATH];
	char	stem[MAX_QPATH];

	Start ();
	TEST_CHECK (DL_ModelNames ("models/a/b", true, out) == 2);
	TEST_CHECK (!strcmp (out[0], "models/a/b.mdx") && !strcmp (out[1], "models/a/b.md2"));
	TEST_CHECK (DL_ModelNames ("models/a/b", false, out) == 2);
	TEST_CHECK (!strcmp (out[0], "models/a/b.glb") && !strcmp (out[1], "models/a/b.md3"));
	memset (stem, 'a', 60);		// 60 characters: X.mdx would be 64, no room for its end
	stem[60] = 0;
	TEST_CHECK (DL_ModelNames (stem, true, out) == 0);
	TEST_CHECK (!DL_ModelFound ("models/a/b", true));
	found[0] = "models/a/B.MD2";
	TEST_CHECK (DL_ModelFound ("models/a/b", true));
	TEST_CHECK (!DL_ModelFound ("models/a/b", false));
	found[1] = "models/a/b.md3";
	TEST_CHECK (DL_ModelFound ("models/a/b", false));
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

static void test_renderer_keeps (void)
{
	TEST_CHECK (DL_RendererKeeps ("pics/conchars.tga"));
	TEST_CHECK (DL_RendererKeeps ("PICS/CONCHARS2.TGA"));
	TEST_CHECK (DL_RendererKeeps ("pics/conchars3.tga"));
	TEST_CHECK (DL_RendererKeeps ("pics/conchars_high_11x11.tga"));
	TEST_CHECK (!DL_RendererKeeps ("pics/conchars4.tga"));
	TEST_CHECK (!DL_RendererKeeps ("pics/h_hmg.tga"));
}

TEST_LIST = {
	{ "fixed_files", test_fixed_files },
	{ "sky_sides", test_sky_sides },
	{ "has_type", test_has_type },
	{ "sound_file", test_sound_file },
	{ "image_file", test_image_file },
	{ "texture_file", test_texture_file },
	{ "sidecar_files", test_sidecar_files },
	{ "new_model_type", test_new_model_type },
	{ "model_stem", test_model_stem },
	{ "model_names", test_model_names },
	{ "format_on", test_format_on },
	{ "renderer_keeps", test_renderer_keeps },
	{ NULL, NULL }
};
