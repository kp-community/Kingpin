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
cl_files.c: the client's side of a level's files (see cl_files.h). Nothing is fetched over KPNP yet: every entry of a
level's list is skipped, and the client uses what it has, as without the list.
*/
#include "client.h"
#include "cl_files.h"
#include "../qcommon/dlnames.h"

static cvar_t	*download_replacements;

void CL_FilesInit (void)
{
	download_replacements = Cvar_Get ("download_replacements", "1", CVAR_ARCHIVE);
}

cl_answer_t CL_FileWant (const cl_fileentry_t *e, unsigned server, int *from)
{
	*from = 0;
	return CLF_SKIP;
}

qboolean CL_FileData (unsigned entry, int offset, const byte *data, int len)
{
	return false;
}

qboolean CL_FileDone (unsigned entry)
{
	return false;
}

void CL_FileFailed (unsigned entry, const char *why)
{
}

int CL_FileResumeBytes (unsigned *entry, int *offset, byte *buf, int size)
{
	return 0;
}

qboolean CL_FilesPending (void)
{
	return false;
}

void CL_FilesLevel (unsigned serial)
{
}

void CL_FilesApply (void)
{
}

void CL_FilesEnd (void)
{
}

// a KPNP level's replacement or sidecar, whose original's name without its type is stem
static qboolean CLF_KpnpReplacement (const char *name, const char *stem)
{
	return false;
}

// an original model (stem with .mdx or .md2) is installed
static qboolean CLF_OriginalInstalled (const char *stem)
{
	char	name[MAX_QPATH];
	int		i;

	for (i = 0; i < (int)(sizeof(dl_original_types) / sizeof(dl_original_types[0])); i++)
		if (snprintf (name, sizeof(name), "%s%s", stem, dl_original_types[i]) < (int)sizeof(name)
			&& FS_LoadFile (name, NULL) != -1)
			return true;
	return false;
}

/*
Over protocol 32 a download stays in the game folder for good, so a replacement or sidecar is downloaded only for a
model the player has no original of (a complete new model), never beside an installed one. Over KPNP a server's
replacement is used for that level only. Either way only with download_replacements and the format's setting on.
*/
qboolean CL_ReplacementWanted (const char *name, qboolean kpnp)
{
	char	stem[MAX_QPATH];

	if (!download_replacements->value || !DL_FormatOn (name) || !DL_OriginalOf (name, stem, sizeof(stem)))
		return false;
	if (kpnp)
		return CLF_KpnpReplacement (name, stem);
	return !CLF_OriginalInstalled (stem);
}

// the line of a KPNP fetch
static qboolean CLF_KpnpLine (char *text, int size)
{
	return false;
}

qboolean CL_DownloadLine (char *text, int size)
{
	int		have, total;

	if (!cls.download)
		return CLF_KpnpLine (text, size);
	CL_DownloadProgressKB (&have, &total);		// fast-downloads: a kpded2 transfer counts its own way
	Com_sprintf (text, size, "%s: %dk / %dk (%d%%)", cls.downloadname, have, total, cls.downloadpercent);
	return true;
}

qboolean CL_FilesRedownload (const char *name)
{
	return false;
}
