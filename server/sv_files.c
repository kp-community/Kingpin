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
clients. A KPNP level has no file list yet: nothing is listed.
*/
#include "server.h"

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

int SV_FilesBuild (const char (*cs)[MAX_QPATH], const char (*dl)[MAX_QPATH], int ndl, sv_file_t *out, int max,
	size_t body_max, int *left_out)
{
	*left_out = 0;
	return 0;
}

const sv_file_t *SV_FileOf (unsigned entry)
{
	return NULL;
}
