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
sv_files.c: what the server offers for download, one rule for both protocols' requests, and a level's file list for KPNP
clients (KP-RFC 0003 12.1): the files a level uses that the server holds as loose files of its own, each with its length
and SHA-256. A file in a pak is not listed, but for the map, which is listed for the check without the server sending it;
nor is a player model: the game names one when its player begins, after the list was sent. A new model format (.glb,
.md3) and the files beside one (.frames, .eject) are listed only for a new model, one the server has no original of:
a server never sends a replacement of a model. A game that names an original (X.mdx) the server has nowhere gets the new
model of that name listed (X.glb), as the client loads it in the original's place.
*/
#include "server.h"
#include "../qcommon/dlnames.h"
#include "../client/cl_skins.h"

_Static_assert (MAX_SKINNAME <= MAX_QPATH, "a skin name of a model's table fits a path of the list");

// a level's file list being made
typedef struct
{
	sv_file_t	*out;
	int			max, num;
	size_t		body_max, body;		// the bytes the entries may take in the list's bodies, and take
	int			left_out;			// names of files the list should hold that it does not
} svf_list_t;

static const sv_file_t	*svf_files;		// the list SV_FilesBuild made last (its caller's array), and its entries
static int				svf_num;

// the file name starts with the directory name (the whole of dir, "maps/" for instance)
static qboolean SVF_NameInDir (const char *name, const char *dir)
{
	return strncmp (name, dir, strlen (dir)) == 0;
}

/*
Zoid's rules of Quake II for a name the server sends: a type of file the game downloads (FS_DownloadAllowed), allow_download
and the folder's allow_download_* setting, no leading dot or slash, no trailing slash, in a folder
*/
static qboolean SVF_NameSendable (const char *name)
{
	return FS_DownloadAllowed (name) && allow_download->value
		&& *name != '.'
		&& *name != '/'
		&& name[strlen(name)-1] != '/'
		&& (!SVF_NameInDir (name, "players/") || allow_download_players->value)
		&& (!SVF_NameInDir (name, "models/") || allow_download_models->value)
		&& (!SVF_NameInDir (name, "sound/") || allow_download_sounds->value)
		&& (!SVF_NameInDir (name, "maps/") || allow_download_maps->value)
		&& strchr (name, '/');
}

// where the search finds a file the server sends when asked (FS_HIT_*): never a map in a pak file, never a module's asset;
// FS_HIT_NONE for one it does not send
static int SVF_Source (const char *name)
{
	fsfrom_t	from;

	if (!SVF_NameSendable (name) || FS_LoadFileFrom ((char *)name, NULL, &from) < 0 || from.kind == FS_HIT_MODULE
		|| (SVF_NameInDir (name, "maps/") && from.kind == FS_HIT_PACK))
		return FS_HIT_NONE;
	return from.kind;
}

qboolean SV_FileSendable (const char *name)
{
	return SVF_Source (name) != FS_HIT_NONE;
}

qboolean SV_FileForVersion (const char *name, int version)
{
	return version >= SV_VERSION_NEW_FORMATS || !DL_NewModelType (name);
}

qboolean SV_FileListed (const char *name)
{
	int		kind = SVF_Source (name);

	return kind == FS_HIT_FOLDER || kind == FS_HIT_LINK;
}

/*
==============================================================================

A LEVEL'S FILE LIST

==============================================================================
*/

// the bytes of a varint of v (KP-RFC 0003 6.1: seven bits a byte)
static size_t SVF_VarintSize (uint64_t v)
{
	size_t	n = 1;

	for (; v >= 0x80; v >>= 7)
		n++;
	return n;
}

// the bytes an entry takes in the list's bodies (12.1): its path with its length, its file's length, its hash and its
// flags (two bits: one byte)
static size_t SVF_BodySize (const sv_file_t *f)
{
	size_t	len = strlen (f->path);

	return SVF_VarintSize (len) + len + SVF_VarintSize ((uint64_t)f->length) + FS_HASH_BYTES + 1;
}

// a file the list should hold that it does not: counted, and named on the developer's console with the reason
static qboolean SVF_LeftOut (svf_list_t *l, const char *name, const char *why)
{
	l->left_out++;
	Com_DPrintf ("KPNP: %s is not in the level's file list: %s\n", name, why);
	return false;
}

// a new model format or a file beside one, whose model has an original (.mdx, .md2) on the server: a replacement
static qboolean SVF_Replacement (const char *name)
{
	char	stem[MAX_QPATH];

	return DL_ModelStem (name, stem, sizeof(stem)) && DL_ModelFound (stem, true);
}

// the list holds name already, in any letter case
static qboolean SVF_Listed (const svf_list_t *l, const char *name)
{
	int		i;

	for (i = 0; i < l->num; i++)
		if (!Q_stricmp ((char *)name, l->out[i].path))
			return true;
	return false;
}

/*
Adds a file to the list; true when the list holds it, from now or before (its name in any letter case). Only the needed
file, the map, is listed when the server does not send it. A name of 64 bytes or more, one that can leave the game
folders or has a backslash, and a file the list has no room for or that cannot be read, are left out and counted. A
file of no bytes is not listed: there is nothing to send; nor is a replacement of a model (SVF_Replacement).
*/
static qboolean SVF_Add (svf_list_t *l, const char *name, qboolean needed)
{
	sv_file_t	*f;
	qboolean	in_band;
	size_t		size;

	if (!name[0])
		return false;
	if (strlen (name) >= MAX_QPATH)
		return SVF_LeftOut (l, name, "a path of 64 bytes or more");
	if (FS_NameLeavesGame (name) || strchr (name, '\\'))
		return SVF_LeftOut (l, name, "a path that leaves the game folders");
	if (SVF_Listed (l, name))
		return true;
	if (!needed && (!Q_strncasecmp ((char *)name, "players/", 8) || SVF_Replacement (name)))
		return false;
	in_band = SV_FileListed (name);
	if (!needed && !in_band)
		return false;

	f = &l->out[l->num];
	if (l->num == l->max)
		return SVF_LeftOut (l, name, "the list is full");
	if (!FS_FileHash (name, &f->length, &f->hash))
		return SVF_LeftOut (l, name, "it cannot be read");
	if (!f->length)
		return false;
	strcpy (f->path, name);
	size = SVF_BodySize (f);
	if (size > l->body_max - l->body)
		return SVF_LeftOut (l, name, "the list is full");
	f->needed = needed;
	f->in_band = in_band;
	l->body += size;
	l->num++;
	return true;
}

// adds a file whose name was made from another: a name that could not be made whole is left out and counted
static void SVF_AddMade (svf_list_t *l, qboolean made, const char *name)
{
	if (made)
		SVF_Add (l, name, false);
	else
		SVF_LeftOut (l, name, "its whole name does not fit");
}

// the skins of an alias model's table (.md2, .mdx); a name without its end in its 64 bytes is left out and counted
static void SVF_SkinTable (svf_list_t *l, const byte *buf, int len)
{
	int			ofs, num = CL_ModelSkinTable (buf, len, &ofs), k;
	const char	*skin;

	for (k = 0; k < num; k++)
	{
		skin = (const char *)buf + ofs + k * MAX_SKINNAME;
		if (!memchr (skin, 0, MAX_SKINNAME))
			SVF_LeftOut (l, "a skin of a model", "its name has no end");
		else
			SVF_Add (l, skin, false);
	}
}

// the images an MD3 names
static void SVF_Md3Images (svf_list_t *l, const byte *buf, int len)
{
	char	names[CL_MD3_IMAGES][MAX_QPATH];
	int		i, n = CL_Md3SkinNames (buf, len, names, CL_MD3_IMAGES);

	for (i = 0; i < n; i++)
		SVF_Add (l, names[i], false);
}

// the images a model file names: an .md2's or .mdx's skin table, an .md3's shaders
static void SVF_ModelImages (svf_list_t *l, const char *name)
{
	byte		*buf;
	int			len;
	qboolean	md3 = DL_HasType (name, ".md3");

	if (!md3 && !DL_HasType (name, ".md2") && !DL_HasType (name, ".mdx"))
		return;
	len = FS_LoadFile ((char *)name, (void **)&buf);
	if (!buf)
		return;
	if (md3)
		SVF_Md3Images (l, buf, len);
	else
		SVF_SkinTable (l, buf, len);
	FS_FreeFile (buf);
}

// a model a configuration string names (not a replacement), the images it names, and beside a new model the files the
// server has beside it
static void SVF_ModelFiles (svf_list_t *l, const char *name)
{
	char	beside[DL_SIDECARS][MAX_QPATH];
	int		i, n;

	if (SVF_Replacement (name))
		return;
	SVF_Add (l, name, false);
	SVF_ModelImages (l, name);
	n = DL_SidecarFiles (name, beside);
	for (i = 0; i < n; i++)
		SVF_Add (l, beside[i], false);
}

// the name without its type when it names an original model (X.mdx, X.md2)
static qboolean SVF_OriginalStem (const char *name, char *stem, int size)
{
	int		i, len;

	for (i = 0; i < (int)(sizeof(fs_original_types) / sizeof(fs_original_types[0])); i++)
	{
		if (!DL_HasType (name, fs_original_types[i]))
			continue;
		len = (int)(strlen (name) - strlen (fs_original_types[i]));
		if (len <= 0 || len >= size)
			return false;
		memcpy (stem, name, (size_t)len);
		stem[len] = 0;
		return true;
	}
	return false;
}

// a model a configuration string names; for an original the server has nowhere (X.mdx, X.md2), the new models of its
// name that the client loads in its place (X.glb, X.md3), each with its files
static void SVF_Model (svf_list_t *l, const char *name)
{
	char	stem[MAX_QPATH], names[DL_MODEL_NAMES][MAX_QPATH];
	int		i, n;

	if (!SVF_OriginalStem (name, stem, sizeof(stem)) || DL_ModelFound (stem, true))
	{
		SVF_ModelFiles (l, name);
		return;
	}
	n = DL_ModelNames (stem, false, names);
	for (i = 0; i < n; i++)
		SVF_ModelFiles (l, names[i]);
}

// the models after the map (not an inline model, "*", nor a player's, "#")
static void SVF_Models (svf_list_t *l, const svf_level_t *level)
{
	const char *const	*name = level->names[RT_MODELS];
	int		i;

	for (i = 2; i < level->size[RT_MODELS] && RT_WalkOn (RT_MODELS, i, name[i]); i++)
		if (name[i][0] && name[i][0] != '*' && name[i][0] != '#')
			SVF_Model (l, name[i]);
}

// the sounds (not a player's sound by gender, "*"), and the pictures that are files ("/" names)
static void SVF_SoundsImages (svf_list_t *l, const svf_level_t *level)
{
	const char *const	*sound = level->names[RT_SOUNDS];
	const char *const	*image = level->names[RT_IMAGES];
	char	path[MAX_QPATH];
	int		i;

	for (i = 1; i < level->size[RT_SOUNDS] && RT_WalkOn (RT_SOUNDS, i, sound[i]); i++)
		if (sound[i][0] != '*')
			SVF_AddMade (l, DL_SoundFile (sound[i], path, sizeof(path)), path);
	for (i = 1; i < level->size[RT_IMAGES] && RT_WalkOn (RT_IMAGES, i, image[i]); i++)
		if (DL_ImageFile (image[i], path, sizeof(path)))
			SVF_Add (l, path, false);
}

// the sky's sides and window reflection, and the map's textures, each name once
static void SVF_SkyTextures (svf_list_t *l, const char *sky)
{
	char	path[MAX_QPATH];
	int		i;

	for (i = 0; i < 7 && sky[0]; i++)
		SVF_AddMade (l, DL_SkyFile (sky, i, path, sizeof(path)), path);
	for (i = 0; i < CM_NumTextures (); i++)
		if (CM_TextureName (i)[0])
			SVF_AddMade (l, DL_TextureFile (CM_TextureName (i), path, sizeof(path)), path);
}

int SV_FilesBuild (const svf_level_t *level, const char (*dl)[MAX_QPATH], int ndl, sv_file_t *out, int max,
	size_t body_max, int *left_out)
{
	svf_list_t	l;
	int			i;

	memset (&l, 0, sizeof(l));
	l.out = out;
	l.max = max;
	l.body_max = body_max;

	SVF_Add (&l, level->names[RT_MODELS][1], true);
	SVF_Models (&l, level);
	SVF_SoundsImages (&l, level);
	SVF_SkyTextures (&l, level->sky);
	for (i = 0; i < dl_num_fixed; i++)
		SVF_Add (&l, dl_fixed_files[i], false);
	for (i = 0; i < ndl; i++)
		SVF_Add (&l, dl[i], false);

	svf_files = out;
	svf_num = l.num;
	*left_out = l.left_out;
	return l.num;
}

const sv_file_t *SV_FileOf (unsigned entry)
{
	return entry < (unsigned)svf_num ? &svf_files[entry] : NULL;
}

void SV_FilesClear (void)
{
	svf_files = NULL;
	svf_num = 0;
}
