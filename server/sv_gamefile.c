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
// sv_gamefile.c: the file service of game libraries, the extension KP_DRAFT_FILE_1 (game/kp_file.h): Load reads a file
// as the server's own reads find it, Free gives the buffer back, Source says where the file is.
//
// The search and the name rule are the file system's (FS_TryLoadFile, FS_FileSource), which never end in an error. The
// buffers a library holds are on a list, which Free takes them off and SV_GameFileRelease empties once the library's
// Shutdown has returned. Called on the main thread only.

#include "server.h"
#include "../game/kp_file.h"

// a buffer Load gave a library and it has not given back
typedef struct gamefile_s
{
	struct gamefile_s	*next;
	void				*data;		// from FS_TryLoadFile: the bytes and a zero byte
} gamefile_t;

static gamefile_t	*held;

_Static_assert (KP_FILE_PATH_MAX == FS_GAME_NAME_MAX, "the file service's names are the file system's game names");

// the extension's status for a status of the file system's reads
static int32_t SV_GameFileStatus (int status)
{
	switch (status)
	{
	case FS_TRY_OK:
		return KP_FILE_OK;
	case FS_TRY_NOT_FOUND:
		return KP_FILE_NOT_FOUND;
	case FS_TRY_BAD_NAME:
		return KP_FILE_INVALID;
	case FS_TRY_TOO_LARGE:
		return KP_FILE_TOO_LARGE;
	case FS_TRY_NO_MEMORY:
		return KP_FILE_NO_MEMORY;
	case FS_TRY_IO_ERROR:
	default:
		return KP_FILE_IO_ERROR;
	}
}

static int32_t KP_EXT_CALL SV_GameFileLoad (const char *path, void **data, uint32_t *size)
{
	gamefile_t	*file;
	void		*bytes;
	int			length, status;

	if (data)
		*data = NULL;
	if (size)
		*size = 0;
	if (!path || !data || !size)
		return KP_FILE_INVALID;
	status = FS_TryLoadFile (path, &bytes, &length);
	if (status != FS_TRY_OK)
		return SV_GameFileStatus (status);
	file = malloc (sizeof(*file));
	if (!file)
	{
		free (bytes);
		return KP_FILE_NO_MEMORY;
	}
	file->data = bytes;
	file->next = held;
	held = file;
	*data = bytes;
	*size = (uint32_t)length;
	return KP_FILE_OK;
}

static void KP_EXT_CALL SV_GameFileFree (void *data)
{
	gamefile_t	**link, *file;

	for (link = &held; data && (file = *link) != NULL; link = &file->next)
		if (file->data == data)
		{
			*link = file->next;
			free (file->data);
			free (file);
			return;
		}
}

static int32_t KP_EXT_CALL SV_GameFileSource (const char *path, char *name, uint32_t size)
{
	char	source[FS_SOURCE_BYTES];
	size_t	len;
	int		status;

	if (name && size)
		name[0] = 0;
	if (!path || !name)
		return KP_FILE_INVALID;
	status = FS_FileSource (path, source);
	if (status != FS_TRY_OK)
		return SV_GameFileStatus (status);
	len = strlen (source);
	if (len > KP_FILE_SOURCE_MAX || len >= size)
		return KP_FILE_NO_FIT;
	memcpy (name, source, len + 1);
	return KP_FILE_OK;
}

static const kp_file_draft1_t	gamefile_table = { SV_GameFileLoad, SV_GameFileFree, SV_GameFileSource };

void SV_GameFileRegister (void)
{
	SV_RegisterExtension (KP_FILE_DRAFT1, &gamefile_table);
}

/*
===============
SV_GameFileRelease

Releases every buffer a library still holds: after its Shutdown has returned, whatever ended the game (an error that
drops the game calls Shutdown too).
===============
*/
void SV_GameFileRelease (void)
{
	gamefile_t	*file;

	while ((file = held) != NULL)
	{
		held = file->next;
		free (file->data);
		free (file);
	}
}
