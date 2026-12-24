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
// zone memory and the files of a unit test (fakes_fs.h): Z_Malloc and Z_Free on the C library, and FS_LoadFile,
// FS_LoadGameFolderFile and FS_FreeFile on the files the test added
#include "../../qcommon/qcommon.h"
#include "fakes_fs.h"

typedef struct
{
	char		path[MAX_QPATH];
	byte		*data;
	int			length;
	qboolean	gamefolder;
} fake_file_t;

int					fake_zone_blocks;

static fake_file_t	fake_files[FAKE_MAX_FILES];
static int			fake_file_count;

// ---- zone memory ----

void *Z_Malloc (int size)
{
	void	*p = calloc (1, size > 0 ? size : 1);

	if (!p)
		abort ();
	fake_zone_blocks++;
	return p;
}

void Z_Free (void *ptr)
{
	if (!ptr)
		abort ();	// the engine's Z_Free does not take NULL either
	fake_zone_blocks--;
	free (ptr);
}

// ---- files ----

void FakeFS_Reset (void)
{
	int		i;

	for (i = 0; i < fake_file_count; i++)
		free (fake_files[i].data);
	memset (fake_files, 0, sizeof(fake_files));
	fake_file_count = 0;
}

void FakeFS_Add (const char *path, const void *data, int length, qboolean gamefolder)
{
	fake_file_t	*f;

	if (fake_file_count == FAKE_MAX_FILES || strlen (path) >= sizeof(f->path))
		abort ();
	f = &fake_files[fake_file_count++];
	snprintf (f->path, sizeof(f->path), "%s", path);
	f->data = malloc (length > 0 ? length : 1);
	if (!f->data)
		abort ();
	memcpy (f->data, data, length);
	f->length = length;
	f->gamefolder = gamefolder;
}

static const fake_file_t *FakeFS_Find (const char *path, qboolean gamefolder)
{
	int		i;

	for (i = 0; i < fake_file_count; i++)
		if (!strcmp (fake_files[i].path, path) && (!gamefolder || fake_files[i].gamefolder))
			return &fake_files[i];
	return NULL;
}

static int FakeFS_Load (const fake_file_t *f, void **buffer)
{
	if (!f)
	{
		if (buffer)
			*buffer = NULL;
		return -1;
	}
	if (!buffer)
		return f->length;
	*buffer = Z_Malloc (f->length);
	memcpy (*buffer, f->data, f->length);
	return f->length;
}

int FS_LoadFile (char *path, void **buffer)
{
	return FakeFS_Load (FakeFS_Find (path, false), buffer);
}

int FS_LoadGameFolderFile (const char *path, int max, void **buffer)
{
	const fake_file_t	*f = FakeFS_Find (path, true);

	if (f && f->length > max)
		f = NULL;
	return FakeFS_Load (f, buffer);
}

void FS_FreeFile (void *buffer)
{
	Z_Free (buffer);
}
