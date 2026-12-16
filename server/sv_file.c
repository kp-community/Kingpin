/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// sv_file.c: the file service extension for game modules (KP_DRAFT_FILE_1, game/kp_file.h): Load reads a file by name from the search
// path into memory the server allocates, Free releases it, Source says which game directory and pak file supply a file.
// The search itself is qcommon/files.c's (FS_ModuleOpen, FS_ModuleSource), the one the server makes for its own reads.
// Nothing here ends in a long jump out of a function the module calls: failures are return values, memory comes from
// malloc (Z_Malloc ends the server when it fails), and the file functions it calls print nothing and raise no error.
// Called from the server's main thread only.

#include "server.h"
#include "../game/kp_file.h"

// a buffer Load returned: this header, then the file's bytes and a zero byte. The buffers are on a list, which Free
// takes them off and the end of the game empties, so the module's Shutdown (or a drop) leaves none behind.
typedef struct filebuf_s
{
	struct filebuf_s	*next;
} filebuf_t;

#define	FILEBUF_HEADER	16		// the bytes of header: the file's bytes start at a malloc alignment

_Static_assert (sizeof(filebuf_t) <= FILEBUF_HEADER, "filebuf_t header size");

static filebuf_t	*outstanding;
static int			num_outstanding;

/*
===============
SV_FilePathOK

The path rules: 1 to 63 bytes of printable ASCII other than ':' and a backslash, in segments between '/', none
empty, none ending in '.' or a space, no ".." anywhere, and no segment a Windows device name. The server applies the
rules on every platform. Reads no more than 64 bytes of path.
===============
*/
static qboolean SV_FilePathOK (const char *path)
{
	char	segment[KP_FILE_PATH_MAX + 1];
	int		len, start = 0, i;

	for (len = 0; len <= KP_FILE_PATH_MAX && path[len]; len++)
		if (path[len] < ' ' || path[len] > '~' || path[len] == ':' || path[len] == '\\')
			return false;
	if (!len || len > KP_FILE_PATH_MAX || strstr (path, ".."))	// no end within 63 bytes: refused unread beyond the 64th
		return false;

	for (i = 0; i <= len; i++)
	{
		if (i < len && path[i] != '/')
			continue;
		// a segment: path[start] to path[i - 1]
		if (i == start || path[i - 1] == '.' || path[i - 1] == ' ')
			return false;
		memcpy (segment, path + start, i - start);
		segment[i - start] = 0;
		if (FS_ReservedDeviceName (segment))
			return false;
		start = i + 1;
	}
	return true;
}

/*
===============
SV_FileSourceNameOK

A source name has at most 63 bytes, and the game directory's name holds only the characters of a path
(printable ASCII, no ':' or backslash). FS_ModuleSource wrote "root:gamedir/container", so the parts are told apart by
the first ':' and the last '/'.
===============
*/
static qboolean SV_FileSourceNameOK (const char *source)
{
	const char	*colon = strchr (source, ':'), *slash = strrchr (source, '/'), *p;

	if (strlen (source) > KP_FILE_SOURCE_MAX || !colon || !slash || slash < colon)
		return false;
	for (p = colon + 1; p < slash; p++)
		if (*p < ' ' || *p > '~' || *p == ':' || *p == '\\' || *p == '/')
			return false;
	return true;
}

/*
===============
SV_FileLoad

The checks and the read in the order the extension defines, each failure its own code.
===============
*/
static int32_t KP_EXT_CALL SV_FileLoad (const char *path, void **data, uint32_t *size)
{
	FILE		*f;
	filebuf_t	*buf;
	byte		*bytes;
	int			len;

	if (data)
		*data = NULL;
	if (size)
		*size = 0;
	if (!path || !data || !size || !SV_FilePathOK (path))
		return KP_FILE_REFUSED;

	switch (FS_ModuleOpen (path, &f, &len))
	{
	case FS_MODULE_OK:
		break;
	case FS_MODULE_IO_ERROR:
		return KP_FILE_IO_ERROR;
	case FS_MODULE_TOO_LARGE:
		return KP_FILE_TOO_LARGE;
	default:
		return KP_FILE_NOT_FOUND;
	}
	if (len < 0 || (unsigned)len > KP_FILE_MAX_SIZE)		// before anything is read
	{
		fclose (f);
		return KP_FILE_TOO_LARGE;
	}

	buf = malloc (FILEBUF_HEADER + (size_t)len + 1);
	if (!buf)
	{
		fclose (f);
		return KP_FILE_NO_MEMORY;
	}
	bytes = (byte *)buf + FILEBUF_HEADER;
	if (len && fread (bytes, 1, len, f) != (size_t)len)
	{
		free (buf);
		fclose (f);
		return KP_FILE_IO_ERROR;
	}
	fclose (f);
	bytes[len] = 0;

	buf->next = outstanding;
	outstanding = buf;
	num_outstanding++;
	*data = bytes;
	*size = len;
	return KP_FILE_OK;
}

/*
===============
SV_FileFree

A pointer that is not an outstanding buffer is ignored, so a second Free of one does no harm.
===============
*/
static void KP_EXT_CALL SV_FileFree (void *data)
{
	filebuf_t	**link, *buf;

	for (link = &outstanding; (buf = *link) != NULL; link = &buf->next)
		if ((byte *)buf + FILEBUF_HEADER == (byte *)data)
		{
			*link = buf->next;
			num_outstanding--;
			free (buf);
			return;
		}
}

/*
===============
SV_FileSource

The file is found as Load finds it, whatever its size, and none of it is read.
===============
*/
static int32_t KP_EXT_CALL SV_FileSource (const char *path, char *name, uint32_t size)
{
	char	source[FS_MODULE_SOURCE_BYTES];
	size_t	len;

	if (name && size)
		name[0] = 0;
	if (!path || !name || !SV_FilePathOK (path))
		return KP_FILE_REFUSED;
	if (!FS_ModuleSource (path, source))
		return KP_FILE_NOT_FOUND;
	len = strlen (source);
	if (!SV_FileSourceNameOK (source) || len + 1 > size)
		return KP_FILE_NO_FIT;
	memcpy (name, source, len + 1);
	return KP_FILE_OK;
}

static const kp_file_draft1_t	file_service = { SV_FileLoad, SV_FileFree, SV_FileSource };

/*
===============
SV_FileServiceInit

Offers the extension to the game modules that load after this (SV_Init).
===============
*/
void SV_FileServiceInit (void)
{
	SV_RegisterExtension (KP_FILE_EXTENSION, &file_service);
}

/*
===============
SV_FileServiceRelease

Releases every buffer still outstanding: when the module's Shutdown has returned, whatever ended the game. An ERR_DROP calls Shutdown too, so a buffer a dropped module did not free goes here as well.
===============
*/
void SV_FileServiceRelease (void)
{
	filebuf_t	*buf;

	if (num_outstanding)
		Com_DPrintf ("file service: %i buffer%s released\n", num_outstanding, num_outstanding == 1 ? "" : "s");
	while ((buf = outstanding) != NULL)
	{
		outstanding = buf->next;
		free (buf);
	}
	num_outstanding = 0;
}

// what the tests look at: the buffers outstanding
int SV_FileServiceOutstanding (void)
{
	return num_outstanding;
}
