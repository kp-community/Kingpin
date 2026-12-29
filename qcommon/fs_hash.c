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
fs_hash.c: the length and SHA-256 of a file on disk, and the cache of the hashes of the files the search finds (see
qcommon.h).
*/
#include <sys/types.h>
#include <sys/stat.h>

#include "qcommon.h"
#include "sha256.h"

#define HASH_BLOCK		0x10000		// bytes hashed at a time
#define HASH_CACHE_SIZE	4096		// files whose hash is kept; the cache is cleared when it is full

_Static_assert (FS_HASH_BYTES == SHA256_BYTES, "a file's hash is a SHA-256 digest");

static byte		fs_hash_block[HASH_BLOCK];	// the main thread's reads for a hash

// the SHA-256 of the next len bytes of f; false when they cannot all be read
static qboolean FS_HashStream (FILE *f, int len, fs_hash_t *hash)
{
	sha256_t	c;
	int			block;

	SHA256_Init (&c);
	while (len > 0)
	{
		block = len < HASH_BLOCK ? len : HASH_BLOCK;
		if ((int)fread (fs_hash_block, 1, block, f) != block)
			return false;
		SHA256_Update (&c, fs_hash_block, block);
		len -= block;
	}
	SHA256_Final (&c, hash->b);
	return true;
}

qboolean FS_DiskFileIs (const char *path, int length, const fs_hash_t *hash)
{
	fs_hash_t	read;
	FILE		*f;
	qboolean	good;

	if (length < 0)
		return false;
	f = FS_fopen (path, "rb");
	if (!f)
		return false;
	good = FS_filelength (f) == length && FS_HashStream (f, length, &read) && !memcmp (read.b, hash->b, sizeof(read.b));
	fclose (f);
	return good;
}

/*
=============================================================================

THE CACHE OF FILE HASHES

A file's hash is kept by the file's identity: the name it was asked by, and of the file the search opened (a loose file, or
the pak file a member is in) its length, time, device and number, where the asked file starts in it and its length. On
Windows the number is always 0, so a file is known by its name, length and time (to the second) there.

=============================================================================
*/

typedef struct
{
	char		name[MAX_QPATH];	// lower-case
	long long	disklength, mtime, device, number;
	long		start;
	int			length;
	fs_hash_t	hash;
} fs_hashed_t;

static fs_hashed_t	fs_hashed[HASH_CACHE_SIZE];
static int			fs_numhashed;

// the identity of the file f the search opened for name, len bytes from where f is; false when it cannot be told (a name too
// long to keep, a file the system cannot describe): the hash is then not kept
static qboolean FS_FileIdentity (const char *name, FILE *f, int len, fs_hashed_t *id)
{
	struct stat	st;

	memset (id, 0, sizeof(*id));
	if (strlen (name) >= sizeof(id->name) || fstat (fileno (f), &st))
		return false;
	strcpy (id->name, name);
	kp_strlwr (id->name);
	id->disklength = st.st_size;
	id->mtime = st.st_mtime;
	id->device = st.st_dev;
	id->number = st.st_ino;
	id->start = ftell (f);
	id->length = len;
	return id->start >= 0;
}

static fs_hashed_t *FS_HashedFind (const fs_hashed_t *id)
{
	fs_hashed_t	*e;

	for (e = fs_hashed ; e < fs_hashed + fs_numhashed ; e++)
		if (e->length == id->length && e->start == id->start && e->disklength == id->disklength && e->mtime == id->mtime
			&& e->device == id->device && e->number == id->number && !strcmp (e->name, id->name))
			return e;
	return NULL;
}

static void FS_HashedAdd (const fs_hashed_t *id)
{
	if (fs_numhashed == HASH_CACHE_SIZE)
		fs_numhashed = 0;
	fs_hashed[fs_numhashed++] = *id;
}

qboolean FS_FileHash (const char *name, int *length, fs_hash_t *hash)
{
	fs_hashed_t	id;
	const fs_hashed_t	*e;
	FILE		*f;
	int			len;
	qboolean	known, ok = true;
	fsfrom_t	from;

	// a module's asset that the full search finds first is not the file the streamed open below reads: not hashed
	if (FS_LoadFileFrom ((char *)name, NULL, &from) < 0 || from.kind == FS_HIT_MODULE)
		return false;
	len = FS_FOpenFile ((char *)name, &f, 0);
	if (len < 0 || !f)
		return false;
	known = FS_FileIdentity (name, f, len, &id);
	e = known ? FS_HashedFind (&id) : NULL;
	if (e)
		id.hash = e->hash;
	else if ((ok = FS_HashStream (f, len, &id.hash)) && known)
		FS_HashedAdd (&id);
	fclose (f);
	if (!ok)
		return false;
	*length = len;
	*hash = id.hash;
	return true;
}
