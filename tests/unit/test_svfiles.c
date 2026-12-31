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
// level's file list share, and that list. The file system is a fake: where the search finds each name, and its bytes.
// The names a configuration string makes are dlnames.c's own; the skins a model file names (cl_skins.c) are fakes, as
// simple as the rule they stand for.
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
//   list order    every kind of name a level has         map, models (skins; a new model's images  build_order
//                                                        and sidecars), sounds, images, sky,
//                                                        textures, fixed files, download list
//   the map       in a pak; loose; switch off            listed, needed, not sent; sent; not sent  build_map
//                 none                                   nothing listed                            build_empty
//   models        a player's model, a model in a pak     not listed                                build_models
//                 an original (loose or in a pak) with   the original's files only: never a        build_models
//                 a .glb, .md3, .frames beside it        replacement
//                 a .glb or .md3 with no original        listed with its .frames and .eject, an    build_models
//                                                        .md3's images (a name without a type
//                                                        as a .tga)
//                 an original's name (X.mdx) the server  X.glb (and X.md3) listed in its place,    build_models
//                 has nowhere, with X.glb beside         with its .frames
//                 players/ in other letter case          not listed                                build_models
//   sounds        a player's sound by gender             not listed                                build_sounds
//   names         the same path in other letter case     listed once                               build_case
//                 a space                                listed (KPNP's path check is sv_kpnp.c's) build_space
//                 64 bytes or more made; a skin name     left out, counted                         build_long
//                 without its end
//                 an MD3 image too long with its .tga    the MD3's images not read (cl_skins.c)    build_long
//                 leaving the game, a backslash          left out, counted                         build_leaves
//   limits        the bodies' bytes; the entries         left out, counted                         build_limits
//                 a file that cannot be hashed           left out, counted                         build_limits
//                 a file of no bytes                     not listed, not counted                   build_limits
//   settings      allow_download 0; each switch          only the map, not sent; that folder's     build_settings
//                                                        files left out
#include "acutest.h"
#include "fakes.h"
#include "../../server/server.h"
#include "../../qcommon/dlnames.h"
#include "../../client/cl_skins.h"

// the server's settings (sv_main.c)
cvar_t	*allow_download, *allow_download_players, *allow_download_models, *allow_download_sounds, *allow_download_maps;

// ---- the file system ----

typedef struct
{
	const char	*name;
	int			kind;		// FS_HIT_*
	const void	*data;		// the file's bytes, NULL for 100 bytes of nothing in particular
	int			length;
	qboolean	unread;		// it cannot be read for its hash
} where_t;

#define	FILES	48
static where_t	files[FILES];

static const where_t *Find (const char *name)
{
	int		i;

	for (i = 0; i < FILES && files[i].name; i++)
		if (!strcmp (files[i].name, name))
			return &files[i];
	return NULL;
}

// a type the game downloads (the real rule is files.c's): a name with a type, other than .cfg
qboolean FS_DownloadAllowed (const char *name)
{
	const char	*type = strrchr (name, '.');

	return name[0] && type && Q_stricmp ((char *)type, ".cfg") && !strstr (name, "..");
}

qboolean FS_NameLeavesGame (const char *name)
{
	return strstr (name, "..") || name[0] == '/' || name[0] == '\\' || strchr (name, ':');
}

int FS_LoadFileFrom (char *path, void **buffer, fsfrom_t *from)
{
	const where_t	*w = Find (path);

	if (from)
	{
		from->kind = w ? w->kind : FS_HIT_NONE;
		from->rank = w ? 1 : -1;
	}
	if (buffer)
		*buffer = w ? (void *)w->data : NULL;
	return w ? w->length : -1;
}

int FS_LoadFile (char *path, void **buffer)
{
	return FS_LoadFileFrom (path, buffer, NULL);
}

void FS_FreeFile (void *buffer)
{
}

// the length the table gives, and a hash whose first byte is the file's place in the table
qboolean FS_FileHash (const char *name, int *length, fs_hash_t *hash)
{
	const where_t	*w = Find (name);

	if (!w || w->unread)
		return false;
	*length = w->length;
	memset (hash, 0, sizeof(*hash));
	hash->b[0] = (byte)(w - files + 1);
	return true;
}

// ---- the map's textures ----

static const char	*textures[4];
static int			num_textures;

int CM_NumTextures (void)
{
	return num_textures;
}

const char *CM_TextureName (int i)
{
	return textures[i];
}

// ---- the names: dlnames.c itself; its originals' types are files.c's ----

const char *const	fs_original_types[2] = { ".mdx", ".md2" };

// ---- the model files: a table of 64-byte names stands for an alias model's skins and an MD3's images ----

int CL_ModelSkinTable (const byte *buf, int len, int *ofs)
{
	*ofs = 0;
	return len / MAX_SKINNAME;
}

// a name without a '.' is a .tga; one that does not fit then refuses the file
int CL_Md3SkinNames (const byte *buf, int len, char names[][MAX_QPATH], int max)
{
	const char	*name;
	int			i, n = len / MAX_QPATH < max ? len / MAX_QPATH : max, made;

	for (i = 0; i < n; i++)
	{
		name = (const char *)buf + i * MAX_QPATH;
		made = snprintf (names[i], MAX_QPATH, "%s%s", name, strchr (name, '.') ? "" : ".tga");
		if (made < 0 || made >= MAX_QPATH)
			return 0;
	}
	return n;
}

// ---- the start of each case ----

static char			cs[MAX_CONFIGSTRINGS][MAX_QPATH];
static char			dl[2][MAX_QPATH];
static sv_file_t	out[32];
static int			left;

static void Start (void)
{
	Fake_Reset ();
	memset (files, 0, sizeof(files));
	memset (cs, 0, sizeof(cs));
	memset (dl, 0, sizeof(dl));
	memset (out, 0, sizeof(out));
	num_textures = 0;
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
	files[i].data = NULL;
	files[i].length = 100;
}

static void PutData (int i, const char *name, const void *data, int length)
{
	Put (i, name, FS_HIT_FOLDER);
	files[i].data = data;
	files[i].length = length;
}

// the level's names as the configuration strings hold them (the tables at protocol 32's sizes)
static int BuildLevel (const char (*dl)[MAX_QPATH], int ndl, int max, size_t body_max)
{
	static const char	*names[MAX_MODELS + MAX_SOUNDS + MAX_IMAGES];
	static const int	first[RT_NUM] = {0, CS_MODELS, CS_SOUNDS, CS_IMAGES}, size[RT_NUM] = {0, MAX_MODELS, MAX_SOUNDS, MAX_IMAGES};
	svf_level_t			level;
	int					t, i, n = 0;

	memset (&level, 0, sizeof(level));
	for (t = 1; t <= 3; t++)
	{
		level.names[t] = &names[n];
		level.size[t] = size[t];
		for (i = 0; i < size[t]; i++)
			names[n++] = cs[first[t] + i];
	}
	level.sky = cs[CS_SKY];
	return SV_FilesBuild (&level, dl, ndl, out, max, body_max, &left);
}

// the list as made with room for every entry and 1 MiB of bodies, and the names left out
static int Build (int ndl)
{
	return BuildLevel ((const char (*)[MAX_QPATH])dl, ndl, 32, 1048576);
}

// the list is these paths, in this order
static void CheckList (int n, const char *const *paths, int count)
{
	int		i;

	TEST_CHECK (n == count);
	TEST_MSG ("%d entries, %d expected", n, count);
	for (i = 0; i < n && i < count; i++)
	{
		TEST_CHECK (!strcmp (out[i].path, paths[i]));
		TEST_MSG ("entry %d: %s, %s expected", i, out[i].path, paths[i]);
	}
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

// the new model formats and the files beside them go only to a client that loads them
static void test_for_version (void)
{
	static const char *const	new_names[] = { "models/a/b.glb", "models/a/b.md3", "models/a/b.frames", "models/a/b.eject" };
	static const char *const	old_names[] = { "models/a/b.mdx", "pics/a.tga", "sound/a/b.wav" };
	static const int			versions[] = { 100, 121, 122, 123 };
	int							i, j;

	for (i = 0; i < 4; i++)
	{
		for (j = 0; j < 4; j++)
		{
			TEST_CHECK (SV_FileForVersion (new_names[j], versions[i]) == (versions[i] >= 122));
			TEST_MSG ("%s for version %d", new_names[j], versions[i]);
		}
		for (j = 0; j < 3; j++)
		{
			TEST_CHECK (SV_FileForVersion (old_names[j], versions[i]));
			TEST_MSG ("%s for version %d", old_names[j], versions[i]);
		}
	}
}

// ---- the level's list ----

static void test_build_empty (void)
{
	Start ();
	TEST_CHECK (Build (0) == 0);
	TEST_CHECK (left == 0);
	TEST_CHECK (SV_FileOf (0) == NULL);
}

static void test_build_order (void)
{
	static const char	skins[1][MAX_SKINNAME] = { "models/m/skin.tga" };
	static const char	images[1][MAX_QPATH] = { "models/n/q3" };
	static const char *const	expect[] = {
		"maps/x.bsp", "models/m/tris.mdx", "models/m/skin.tga", "models/n/q3.md3", "models/n/q3.tga", "models/n/q3.frames",
		"models/n/q3.eject", "sound/s.wav", "pics/p.tga", "env/skyrt.tga", "env/skywinrefl.tga", "textures/w/t.tga",
		"pics/armor.tga", "pics/dl.tga"
	};

	Start ();
	strcpy (cs[CS_MODELS+1], "maps/x.bsp");
	strcpy (cs[CS_MODELS+2], "models/m/tris.mdx");
	strcpy (cs[CS_MODELS+3], "models/n/q3.md3");
	strcpy (cs[CS_SOUNDS+1], "s.wav");
	strcpy (cs[CS_IMAGES+1], "/pics/p.tga");
	strcpy (cs[CS_SKY], "sky");
	strcpy (dl[0], "pics/dl.tga");
	textures[0] = "w/t";
	num_textures = 1;
	// in the table in another order than the list's
	Put (0, "pics/dl.tga", FS_HIT_FOLDER);
	Put (1, "pics/armor.tga", FS_HIT_FOLDER);
	Put (2, "textures/w/t.tga", FS_HIT_FOLDER);
	Put (3, "env/skywinrefl.tga", FS_HIT_FOLDER);
	Put (4, "env/skyrt.tga", FS_HIT_FOLDER);
	Put (5, "pics/p.tga", FS_HIT_FOLDER);
	Put (6, "sound/s.wav", FS_HIT_FOLDER);
	Put (7, "models/n/q3.eject", FS_HIT_FOLDER);
	Put (8, "models/n/q3.frames", FS_HIT_FOLDER);
	Put (9, "models/n/q3.tga", FS_HIT_FOLDER);
	PutData (10, "models/n/q3.md3", images, sizeof(images));
	Put (11, "models/m/tris.glb", FS_HIT_FOLDER);		// beside an original: never listed
	Put (12, "models/m/skin.tga", FS_HIT_FOLDER);
	PutData (13, "models/m/tris.mdx", skins, sizeof(skins));
	Put (14, "maps/x.bsp", FS_HIT_FOLDER);
	Put (15, "models/m/tris.frames", FS_HIT_FOLDER);
	CheckList (Build (1), expect, 14);
	TEST_CHECK (left == 0);
	TEST_CHECK (out[0].needed && out[0].in_band);
	TEST_CHECK (!out[3].needed && out[3].in_band && out[3].length == sizeof(images) && out[3].hash.b[0] == 11);
	TEST_CHECK (SV_FileOf (13) == &out[13] && SV_FileOf (14) == NULL);
	SV_FilesClear ();
	TEST_CHECK (SV_FileOf (0) == NULL);
}

static void test_build_map (void)
{
	Start ();
	strcpy (cs[CS_MODELS+1], "maps/x.bsp");
	Put (0, "maps/x.bsp", FS_HIT_PACK);
	TEST_CHECK (Build (0) == 1);
	TEST_CHECK (!strcmp (out[0].path, "maps/x.bsp") && out[0].needed && !out[0].in_band);
	files[0].kind = FS_HIT_FOLDER;
	TEST_CHECK (Build (0) == 1 && out[0].in_band);
	allow_download_maps->value = 0;
	TEST_CHECK (Build (0) == 1 && out[0].needed && !out[0].in_band);
	// a map the server cannot read cannot be listed
	files[0].unread = true;
	TEST_CHECK (Build (0) == 0 && left == 1);
}

static void test_build_models (void)
{
	static const char *const	expect[] = {
		"models/g/tris.glb", "models/g/tris.frames", "models/g/tris.eject", "models/w/arc.glb", "models/w/arc.frames"
	};

	Start ();
	strcpy (cs[CS_MODELS+2], "players/male/tris.mdx");
	strcpy (cs[CS_MODELS+3], "*1");
	strcpy (cs[CS_MODELS+4], "#w_pistol.mdx");
	strcpy (cs[CS_MODELS+5], "models/pak/tris.mdx");
	strcpy (cs[CS_MODELS+6], "models/g/tris.glb");		// a model of its own: no original
	strcpy (dl[0], "Players/male/skin.tga");
	Put (0, "players/male/tris.mdx", FS_HIT_FOLDER);
	Put (1, "players/male/tris.glb", FS_HIT_FOLDER);
	Put (2, "models/pak/tris.mdx", FS_HIT_PACK);
	Put (3, "models/pak/tris.glb", FS_HIT_FOLDER);
	Put (4, "models/pak/tris.frames", FS_HIT_FOLDER);
	Put (5, "models/pak/tris.md3", FS_HIT_PACK);
	Put (6, "models/g/tris.glb", FS_HIT_FOLDER);
	Put (7, "models/g/tris.frames", FS_HIT_FOLDER);
	Put (8, "models/g/tris.eject", FS_HIT_FOLDER);
	Put (9, "Players/male/skin.tga", FS_HIT_FOLDER);
	strcpy (cs[CS_MODELS+7], "models/pak/tris.glb");		// named directly, beside an original in a pak: a replacement
	strcpy (cs[CS_MODELS+8], "models/w/arc.mdx");		// an original the server has nowhere: its new model in its place
	Put (10, "models/w/arc.glb", FS_HIT_FOLDER);
	Put (11, "models/w/arc.frames", FS_HIT_FOLDER);
	Put (12, "models/w/arc.mdx.props", FS_HIT_FOLDER);
	CheckList (Build (1), expect, 5);
	TEST_CHECK (left == 0);
}

static void test_build_sounds (void)
{
	static const char *const	expect[] = { "sound/a.wav", "sound/full/path.wav" };

	Start ();
	strcpy (cs[CS_SOUNDS+1], "*jump1.wav");
	strcpy (cs[CS_SOUNDS+2], "a.wav");
	strcpy (cs[CS_SOUNDS+3], "#sound/full/path.wav");
	Put (0, "sound/actors/player/male/jump1.wav", FS_HIT_FOLDER);
	Put (1, "sound/a.wav", FS_HIT_FOLDER);
	Put (2, "sound/full/path.wav", FS_HIT_FOLDER);
	CheckList (Build (0), expect, 2);
	TEST_CHECK (left == 0);
}

// a level whose tables hold more than protocol 32's: the models walk on past the empty entry 255, any other empty entry
// ends a walk, and names past the classic sizes are listed
static void test_build_wide (void)
{
	static const char *const	expect[] = { "models/a/tris.glb", "models/z/tris.glb", "sound/a.wav", "sound/z.wav" };
	static const char			*models[300], *sounds[300], *images[300];
	svf_level_t					level;
	int							i;

	Start ();
	for (i = 0; i < 300; i++)
		models[i] = sounds[i] = images[i] = "";
	for (i = 2; i < RT_PLAYER_MODEL; i++)
		models[i] = "models/a/tris.glb";
	models[256] = "models/z/tris.glb";
	models[258] = "models/skipped/tris.glb";	// after an empty entry that is not 255
	for (i = 1; i < 259; i++)
		sounds[i] = "a.wav";
	sounds[259] = "z.wav";
	sounds[261] = "skipped.wav";
	Put (0, "models/a/tris.glb", FS_HIT_FOLDER);
	Put (1, "models/z/tris.glb", FS_HIT_FOLDER);
	Put (2, "sound/a.wav", FS_HIT_FOLDER);
	Put (3, "sound/z.wav", FS_HIT_FOLDER);
	Put (4, "models/skipped/tris.glb", FS_HIT_FOLDER);
	Put (5, "sound/skipped.wav", FS_HIT_FOLDER);
	memset (&level, 0, sizeof(level));
	level.names[RT_MODELS] = models;
	level.names[RT_SOUNDS] = sounds;
	level.names[RT_IMAGES] = images;
	level.size[RT_MODELS] = level.size[RT_SOUNDS] = level.size[RT_IMAGES] = 300;
	level.sky = cs[CS_SKY];
	CheckList (SV_FilesBuild (&level, NULL, 0, out, 32, 1048576, &left), expect, 4);
	TEST_CHECK (left == 0);
}

static void test_build_case (void)
{
	static const char *const	expect[] = { "pics/A.tga" };

	Start ();
	strcpy (cs[CS_IMAGES+1], "/pics/A.tga");
	strcpy (dl[0], "pics/a.tga");
	Put (0, "pics/A.tga", FS_HIT_FOLDER);
	Put (1, "pics/a.tga", FS_HIT_FOLDER);
	CheckList (Build (1), expect, 1);
	TEST_CHECK (left == 0);
}

// the list keeps a name KPNP's path rules refuse: sv_kpnp.c leaves it out of what it declares, and counts it there
static void test_build_space (void)
{
	static const char *const	expect[] = { "sound/actors/player/step water/watr_in.wav" };

	Start ();
	Put (0, "sound/actors/player/step water/watr_in.wav", FS_HIT_FOLDER);
	CheckList (Build (0), expect, 1);
}

static void test_build_long (void)
{
	static char	skins[2][MAX_SKINNAME];
	static char	images[1][MAX_QPATH];
	char		name[MAX_QPATH];

	Start ();
	// a sound of 60 characters makes a path of 66
	memset (cs[CS_SOUNDS+1], 'a', 56);
	strcpy (cs[CS_SOUNDS+1] + 56, ".wav");
	// a texture name that makes a path of 64
	memset (name, 'b', 51);
	name[51] = 0;
	textures[0] = name;
	num_textures = 1;
	// a skin name with no end in its 64 bytes, and one of 63 characters, which fits
	strcpy (cs[CS_MODELS+2], "models/m/tris.mdx");
	memset (skins[0], 'c', MAX_SKINNAME);
	memcpy (skins[1], "models/", 7);
	memset (skins[1] + 7, 'd', MAX_SKINNAME - 12);
	memcpy (skins[1] + MAX_SKINNAME - 5, ".tga", 4);
	PutData (0, "models/m/tris.mdx", skins, sizeof(skins));
	Put (1, skins[1], FS_HIT_FOLDER);
	// an MD3 image of 61 characters, which .tga makes 65: the renderer refuses the model, and its images are not listed
	strcpy (cs[CS_MODELS+3], "models/q/tris.md3");
	memset (images[0], 'e', 61);
	PutData (2, "models/q/tris.md3", images, sizeof(images));
	TEST_CHECK (Build (0) == 3);
	TEST_CHECK (!strcmp (out[1].path, skins[1]));
	TEST_CHECK (left == 3);
	TEST_MSG ("%d left out", left);
}

static void test_build_leaves (void)
{
	Start ();
	strcpy (cs[CS_IMAGES+1], "/../x.tga");
	strcpy (cs[CS_IMAGES+2], "/pics\\x.tga");
	strcpy (dl[0], "c:/x.tga");
	Put (0, "../x.tga", FS_HIT_FOLDER);
	Put (1, "pics\\x.tga", FS_HIT_FOLDER);
	Put (2, "c:/x.tga", FS_HIT_FOLDER);
	TEST_CHECK (Build (1) == 0);
	TEST_CHECK (left == 3);
}

static void test_build_limits (void)
{
	static const char *const	expect[] = { "pics/a.tga" };
	size_t						one;

	Start ();
	strcpy (cs[CS_IMAGES+1], "/pics/a.tga");
	strcpy (cs[CS_IMAGES+2], "/pics/b.tga");
	strcpy (cs[CS_IMAGES+3], "/pics/c.tga");
	Put (0, "pics/a.tga", FS_HIT_FOLDER);
	Put (1, "pics/b.tga", FS_HIT_FOLDER);
	Put (2, "pics/c.tga", FS_HIT_FOLDER);
	files[2].unread = true;

	// a path of 10 bytes, a length of 100: 1 + 10 + 1 + 32 + 1
	one = 45;
	TEST_CHECK (BuildLevel (NULL, 0, 32, 2 * one - 1) == 1);
	CheckList (1, expect, 1);
	TEST_CHECK (left == 2);
	TEST_CHECK (BuildLevel (NULL, 0, 32, 2 * one) == 2);
	TEST_CHECK (left == 1);
	TEST_CHECK (BuildLevel (NULL, 0, 1, 2 * one) == 1);
	TEST_CHECK (left == 2);
	files[1].length = 0;		// nothing to send: not listed, and not counted
	TEST_CHECK (BuildLevel (NULL, 0, 32, 2 * one) == 1);
	TEST_CHECK (left == 1);
}

static void test_build_settings (void)
{
	Start ();
	strcpy (cs[CS_MODELS+1], "maps/x.bsp");
	strcpy (cs[CS_MODELS+2], "models/m/tris.md2");
	strcpy (cs[CS_SOUNDS+1], "s.wav");
	strcpy (cs[CS_IMAGES+1], "/pics/p.tga");
	Put (0, "maps/x.bsp", FS_HIT_FOLDER);
	Put (1, "models/m/tris.md2", FS_HIT_FOLDER);
	Put (2, "sound/s.wav", FS_HIT_FOLDER);
	Put (3, "pics/p.tga", FS_HIT_FOLDER);
	TEST_CHECK (Build (0) == 4);
	allow_download->value = 0;
	TEST_CHECK (Build (0) == 1 && out[0].needed && !out[0].in_band);
	allow_download->value = 1;
	allow_download_models->value = 0;
	TEST_CHECK (Build (0) == 3 && strcmp (out[1].path, "models/m/tris.md2"));
	allow_download_models->value = 1;
	allow_download_sounds->value = 0;
	TEST_CHECK (Build (0) == 3 && strcmp (out[2].path, "sound/s.wav"));
	allow_download_sounds->value = 1;
	allow_download_maps->value = 0;
	TEST_CHECK (Build (0) == 4 && !out[0].in_band && out[1].in_band);
	TEST_CHECK (left == 0);
}

TEST_LIST = {
	{ "sendable_settings", test_sendable_settings },
	{ "sendable_names", test_sendable_names },
	{ "sendable_source", test_sendable_source },
	{ "for_version", test_for_version },
	{ "build_empty", test_build_empty },
	{ "build_order", test_build_order },
	{ "build_map", test_build_map },
	{ "build_models", test_build_models },
	{ "build_sounds", test_build_sounds },
	{ "build_wide", test_build_wide },
	{ "build_case", test_build_case },
	{ "build_space", test_build_space },
	{ "build_long", test_build_long },
	{ "build_leaves", test_build_leaves },
	{ "build_limits", test_build_limits },
	{ "build_settings", test_build_settings },
	{ NULL, NULL }
};
