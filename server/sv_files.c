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
nor is a player model: the game names one when its player begins, after the list was sent.
*/
#include "server.h"
#include "../qcommon/dlnames.h"
#include "../client/cl_skins.h"

#define	SVF_MD3_NAMES	256		// the images an MD3 can name: one for each surface, at the renderer's surface limit
#define	SVF_BESIDE		4		// the files beside a model that a server sends (DL_ReplacementFiles)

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

// the end of name is type, in any letter case
static qboolean SVF_Typed (const char *name, const char *type)
{
	size_t	n = strlen (name), t = strlen (type);

	return n > t && !Q_stricmp ((char *)name + n - t, (char *)type);
}

/*
Adds a file to the list; true when the list holds it, from now or before (its name in any letter case). Only the needed
file, the map, is listed when the server does not send it. A name of 64 bytes or more, one that can leave the game
folders or has a backslash, and a file the list has no room for or that cannot be read, are left out and counted.
*/
static qboolean SVF_Add (svf_list_t *l, const char *name, qboolean needed)
{
	sv_file_t	*f;
	qboolean	in_band;
	int			i;
	size_t		size;

	if (!name[0])
		return false;
	if (strlen (name) >= MAX_QPATH || FS_NameLeavesGame (name) || strchr (name, '\\'))
	{
		l->left_out++;
		return false;
	}
	for (i = 0; i < l->num; i++)
		if (!Q_stricmp ((char *)name, l->out[i].path))
			return true;
	if (!needed && SVF_NameInDir (name, "players/"))
		return false;
	in_band = SV_FileListed (name);
	if (!needed && !in_band)
		return false;

	f = &l->out[l->num];
	if (l->num == l->max || !FS_FileHash (name, &f->length, &f->hash))
	{
		l->left_out++;
		return false;
	}
	strcpy (f->path, name);
	size = SVF_BodySize (f);
	if (size > l->body_max - l->body)
	{
		l->left_out++;
		return false;
	}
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
		l->left_out++;
}

// what snprintf returned: the text was written whole into size bytes
static qboolean SVF_Whole (int n, size_t size)
{
	return n >= 0 && (size_t)n < size;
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
			l->left_out++;
		else
			SVF_Add (l, skin, false);
	}
}

// the images an MD3 names; a name without a type is a .tga, as the renderer reads it
static void SVF_Md3Images (svf_list_t *l, const byte *buf, int len)
{
	static char	names[SVF_MD3_NAMES][MAX_QPATH];
	char		path[MAX_QPATH];
	int			i, n = CL_Md3SkinNames (buf, len, names, SVF_MD3_NAMES);

	for (i = 0; i < n; i++)
	{
		if (strchr (names[i], '.'))
			SVF_Add (l, names[i], false);
		else
			SVF_AddMade (l, SVF_Whole (snprintf (path, sizeof(path), "%s.tga", names[i]), sizeof(path)), path);
	}
}

// the images a model file names: an .md2's or .mdx's skin table, an .md3's shaders
static void SVF_ModelImages (svf_list_t *l, const char *name)
{
	byte		*buf;
	int			len;
	qboolean	md3 = SVF_Typed (name, ".md3");

	if (!md3 && !SVF_Typed (name, ".md2") && !SVF_Typed (name, ".mdx"))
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

// a model a configuration string names, the images it names, and the files the server has beside it (a replacement,
// with its images, and the sidecars)
static void SVF_Model (svf_list_t *l, const char *name)
{
	char	beside[SVF_BESIDE][MAX_QPATH];
	int		i, n;

	SVF_Add (l, name, false);
	SVF_ModelImages (l, name);
	n = DL_ReplacementFiles (name, beside, SVF_BESIDE);
	for (i = 0; i < n; i++)
		if (SVF_Add (l, beside[i], false))
			SVF_ModelImages (l, beside[i]);
}

// the models after the map (not an inline model, "*", nor a player's, "#")
static void SVF_Models (svf_list_t *l, const char (*cs)[MAX_QPATH])
{
	int		i;

	for (i = 2; i < MAX_MODELS && cs[CS_MODELS+i][0]; i++)
		if (cs[CS_MODELS+i][0] != '*' && cs[CS_MODELS+i][0] != '#')
			SVF_Model (l, cs[CS_MODELS+i]);
}

// the sounds (not a player's sound by gender, "*"), and the pictures that are files ("/" names)
static void SVF_SoundsImages (svf_list_t *l, const char (*cs)[MAX_QPATH])
{
	char	path[MAX_QPATH];
	int		i;

	for (i = 1; i < MAX_SOUNDS && cs[CS_SOUNDS+i][0]; i++)
		if (cs[CS_SOUNDS+i][0] != '*')
			SVF_AddMade (l, DL_SoundFile (cs[CS_SOUNDS+i], path, sizeof(path)), path);
	for (i = 1; i < MAX_IMAGES && cs[CS_IMAGES+i][0]; i++)
		if (DL_ImageFile (cs[CS_IMAGES+i], path, sizeof(path)))
			SVF_Add (l, path, false);
}

// the sky's sides and window reflection, and the map's textures, each name once
static void SVF_SkyTextures (svf_list_t *l, const char *sky)
{
	char	path[MAX_QPATH];
	int		i;

	for (i = 0; i < 7 && sky[0]; i++)
		SVF_AddMade (l, SVF_Whole (snprintf (path, sizeof(path), "env/%s%s.tga", sky, dl_sky_sides[i]), sizeof(path)),
			path);
	for (i = 0; i < CM_NumTextures (); i++)
		if (CM_TextureName (i)[0])
			SVF_AddMade (l, DL_TextureFile (CM_TextureName (i), path, sizeof(path)), path);
}

int SV_FilesBuild (const char (*cs)[MAX_QPATH], const char (*dl)[MAX_QPATH], int ndl, sv_file_t *out, int max,
	size_t body_max, int *left_out)
{
	svf_list_t	l;
	int			i;

	memset (&l, 0, sizeof(l));
	l.out = out;
	l.max = max;
	l.body_max = body_max;

	SVF_Add (&l, cs[CS_MODELS+1], true);
	SVF_Models (&l, cs);
	SVF_SoundsImages (&l, cs);
	SVF_SkyTextures (&l, cs[CS_SKY]);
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
