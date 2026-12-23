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
fs_store.c: the store of the files a client fetches over KPNP, the tie of a level's listed paths to its content, and the
cache of file hashes (see qcommon.h).

The store is the folder .downloads in the writable root (the home folder where there is one, else the base folder): no game
folder can have that name. Content is .downloads/<the first two hex digits>/<the 64 hex digits of its SHA-256>, a fetch in
progress .downloads/part/<64 hex digits>. No name a server sends becomes a file name. Partial files not written for 30 days
are removed when the store is first used.

The tie is read by the search (files.c), the sound loader thread's included; it changes only after S_AsyncWait.
*/
#include <sys/types.h>
#include <sys/stat.h>
#include <time.h>

#define KPLOG_AREA	LA_FS		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "qcommon.h"
#include "sha256.h"

#define STORE_FOLDER		".downloads"
#define STORE_PART_AGE		(30 * 24 * 60 * 60)	// seconds a partial file is kept without being written
#define STORE_BLOCK			0x10000				// bytes hashed at a time
#define HASH_CACHE_SIZE		4096				// files whose hash is kept; the cache is cleared when it is full

static byte		fs_store_block[STORE_BLOCK];	// the main thread's reads for a hash

/*
=============================================================================

THE STORE

=============================================================================
*/

// the folder the store is in: the home folder where there is one, else the base folder (as FS_BaseGamedir writes)
static const char *FS_StoreRoot (void)
{
	const char	*home = Sys_HomeDir ();

	return home[0] ? home : fs_basedir->string;
}

// hash as 64 lower-case hex digits
static void FS_HashHex (const fs_hash_t *hash, char *hex)
{
	int		i;

	for (i = 0 ; i < FS_HASH_BYTES ; i++)
		snprintf (hex + i * 2, 3, "%02x", hash->b[i]);
}

// the store's file of hash (part: the partial file of its fetch) in path; false when it does not fit. Writes no global: the
// sound loader thread's search names tied files with it
static qboolean FS_StoreName (char *path, int size, const fs_hash_t *hash, qboolean part)
{
	char	hex[SHA256_HEX];
	int		n;

	FS_HashHex (hash, hex);
	if (part)
		n = snprintf (path, size, "%s/" STORE_FOLDER "/part/%s", FS_StoreRoot (), hex);
	else
		n = snprintf (path, size, "%s/" STORE_FOLDER "/%.2s/%s", FS_StoreRoot (), hex, hex);
	return n >= 0 && n < size;
}

// removes the partial files of the store not written for STORE_PART_AGE, once for each store folder
static void FS_StoreSweep (void)
{
	static char	swept[MAX_OSPATH * 2];
	char		pattern[MAX_OSPATH * 2], *found;
	struct stat	st;
	time_t		now = time (NULL);
	int			removed = 0;

	if (snprintf (pattern, sizeof(pattern), "%s/" STORE_FOLDER "/part/*", FS_StoreRoot ()) >= (int)sizeof(pattern)
		|| !strcmp (swept, pattern))
		return;
	strcpy (swept, pattern);
	for (found = Sys_FindFirst (pattern, 0, SFF_SUBDIR) ; found ; found = Sys_FindNext (0, SFF_SUBDIR))
		if (!stat (found, &st) && now - st.st_mtime > STORE_PART_AGE && !FS_remove (found))
			removed++;
	Sys_FindClose ();
	if (removed)
		KPLOG (LA_FS, LL_INFO, "fs.store_sweep", "removed=%d", removed);
}

// FS_StoreName for the main thread's use of the store, which sweeps it first
static qboolean FS_StoreFile (char *path, int size, const fs_hash_t *hash, qboolean part)
{
	FS_StoreSweep ();
	return FS_StoreName (path, size, hash, part);
}

qboolean FS_StoreHas (const fs_hash_t *hash, int length)
{
	char	path[MAX_OSPATH * 2];
	FILE	*f;
	int		len;

	if (!FS_StoreFile (path, sizeof(path), hash, false))
		return false;
	f = FS_fopen (path, "rb");
	if (!f)
		return false;
	len = FS_filelength (f);
	fclose (f);
	return len == length;
}

FILE *FS_StorePartOpen (const fs_hash_t *hash, int *held)
{
	char	path[MAX_OSPATH * 2];
	FILE	*f;

	*held = 0;
	if (!FS_StoreFile (path, sizeof(path), hash, true))
		return NULL;
	FS_CreatePath (path);
	f = FS_fopen (path, "ab");
	if (!f)
		return NULL;
	*held = FS_filelength (f);
	if (*held < 0)
	{
		fclose (f);
		*held = 0;
		return NULL;
	}
	return f;
}

qboolean FS_StorePartRead (const fs_hash_t *hash, int offset, byte *buf, int len)
{
	char		path[MAX_OSPATH * 2];
	FILE		*f;
	qboolean	ok;

	if (offset < 0 || len < 0 || !FS_StoreFile (path, sizeof(path), hash, true))
		return false;
	f = FS_fopen (path, "rb");
	if (!f)
		return false;
	ok = !fseek (f, offset, SEEK_SET) && (int)fread (buf, 1, len, f) == len;
	fclose (f);
	return ok;
}

void FS_StorePartDrop (const fs_hash_t *hash)
{
	char	path[MAX_OSPATH * 2];

	if (FS_StoreFile (path, sizeof(path), hash, true))
		FS_remove (path);
}

void FS_StoreRemove (const fs_hash_t *hash)
{
	char	path[MAX_OSPATH * 2];

	if (FS_StoreFile (path, sizeof(path), hash, false))
		FS_remove (path);
}

// the SHA-256 of the next len bytes of f, as hex; false when they cannot all be read
static qboolean FS_HashStream (FILE *f, int len, char *hex)
{
	sha256_t	c;
	int			block;

	SHA256_Init (&c);
	while (len > 0)
	{
		block = len < STORE_BLOCK ? len : STORE_BLOCK;
		if ((int)fread (fs_store_block, 1, block, f) != block)
			return false;
		SHA256_Update (&c, fs_store_block, block);
		len -= block;
	}
	SHA256_Hex (&c, hex);
	return true;
}

// whether the partial file of hash holds length bytes whose SHA-256 is hash
static qboolean FS_StorePartGood (const char *part, const fs_hash_t *hash, int length)
{
	char		hex[SHA256_HEX], want[SHA256_HEX];
	FILE		*f;
	qboolean	good;

	f = FS_fopen (part, "rb");
	if (!f)
		return false;
	FS_HashHex (hash, want);
	good = FS_filelength (f) == length && FS_HashStream (f, length, hex) && !strcmp (hex, want);
	fclose (f);
	return good;
}

qboolean FS_StoreCommit (const fs_hash_t *hash, int length)
{
	char		part[MAX_OSPATH * 2], path[MAX_OSPATH * 2];
	qboolean	stored = false;

	if (!FS_StoreFile (part, sizeof(part), hash, true) || !FS_StoreName (path, sizeof(path), hash, false))
		return false;
	if (length >= 0 && FS_StorePartGood (part, hash, length))
	{
		FS_CreatePath (path);
		if (!FS_rename (part, path))
			return true;
		stored = FS_StoreHas (hash, length);	// a rename onto content already there fails on Windows
	}
	FS_remove (part);
	return stored;
}

/*
=============================================================================

THE CACHE OF FILE HASHES

A file's hash is kept by the file's identity: the name it was asked by, and of the file the search opened (a loose file, or
the pak file a member is in) its length, time, device and number, where the asked file starts in it and its length.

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

// the value of a lower-case hex digit
static int FS_HexDigit (char c)
{
	return c >= 'a' ? c - 'a' + 10 : c - '0';
}

// the hash SHA256_Hex gave as hex digits
static void FS_HashFromHex (const char *hex, fs_hash_t *hash)
{
	int		i;

	for (i = 0 ; i < FS_HASH_BYTES ; i++)
		hash->b[i] = (byte)(FS_HexDigit (hex[i * 2]) << 4 | FS_HexDigit (hex[i * 2 + 1]));
}

qboolean FS_FileHash (const char *name, int *length, fs_hash_t *hash)
{
	fs_hashed_t	id;
	const fs_hashed_t	*e;
	char		hex[SHA256_HEX];
	FILE		*f;
	int			len;
	qboolean	known, ok = true;

	len = FS_FOpenFile ((char *)name, &f, 0);
	if (len < 0 || !f)
		return false;
	known = FS_FileIdentity (name, f, len, &id);
	e = known ? FS_HashedFind (&id) : NULL;
	if (e)
		id.hash = e->hash;
	else if ((ok = FS_HashStream (f, len, hex)))
	{
		FS_HashFromHex (hex, &id.hash);
		if (known)
			FS_HashedAdd (&id);
	}
	fclose (f);
	if (!ok)
		return false;
	*length = len;
	*hash = id.hash;
	return true;
}

/*
=============================================================================

THE TIE

The tied paths, lower-case and sorted, each once. The search compares a name with them as a pak's member names are compared:
without regard to the case of A to Z, '/' only.

=============================================================================
*/

static fs_tie_t	*fs_ties;		// malloc'ed
static int		fs_numties;

static int FS_TieCompare (const void *a, const void *b)
{
	return strcmp (((const fs_tie_t *)a)->path, ((const fs_tie_t *)b)->path);
}

// the order of the set: by path, then by the whole entry, so that of a path given twice the same one is kept whatever the
// order they were given in
static int FS_TieOrder (const void *a, const void *b)
{
	int		c = FS_TieCompare (a, b);

	return c ? c : memcmp (a, b, sizeof(fs_tie_t));
}

// the tie of name; NULL when it is not tied. Writes no global: the sound loader thread's search asks it
static const fs_tie_t *FS_TieOf (const char *name)
{
	fs_tie_t	key;

	if (!fs_numties || strlen (name) >= sizeof(key.path))
		return NULL;
	strcpy (key.path, name);
	kp_strlwr (key.path);
	return bsearch (&key, fs_ties, fs_numties, sizeof(*fs_ties), FS_TieCompare);
}

// a tie that can be made: a path that ends within its array and stays in the game folders, with '/' only
static qboolean FS_TieUsable (const fs_tie_t *t)
{
	return memchr (t->path, 0, sizeof(t->path)) && t->path[0] && !FS_NameLeavesGame (t->path) && !strchr (t->path, '\\')
		&& t->length >= 0;
}

// makes set (malloc'ed, count ties, sorted, each once) the tie, when it differs from the tie in place: the sound loader thread
// is waited for, the sounds stop and are freed, and the users of the asset sources are told (FS_SourcesChanged)
static void FS_TieSet (fs_tie_t *set, int count)
{
	fs_tie_t	*old = fs_ties;

	// the entries are zero after their path's end (FS_TieLevel), so equal sets have equal bytes
	if (count == fs_numties && (!count || !memcmp (set, fs_ties, count * sizeof(*set))))
	{
		free (set);
		return;
	}
	S_AsyncWait ();		// the loader thread's search reads the tie
	CL_SourcesChange ();
	fs_ties = set;
	fs_numties = count;
	free (old);
	FS_SourcesChanged ();
	KPLOG (LA_FS, LL_INFO, "fs.tie", "paths=%d", count);
}

// the usable ties of ties into set, lower-case, sorted, each path once, zero after each path's end; their count
static int FS_TieSort (const fs_tie_t *ties, int count, fs_tie_t *set)
{
	int		i, n = 0;

	for (i = 0 ; i < count ; i++)
	{
		if (!FS_TieUsable (&ties[i]))
			continue;
		memset (&set[n], 0, sizeof(set[n]));
		strcpy (set[n].path, ties[i].path);
		kp_strlwr (set[n].path);
		set[n].hash = ties[i].hash;
		set[n].length = ties[i].length;
		n++;
	}
	if (!n)
		return 0;
	qsort (set, n, sizeof(*set), FS_TieOrder);
	count = n;
	for (i = 1, n = 1 ; i < count ; i++)
		if (FS_TieCompare (&set[n - 1], &set[i]))
			set[n++] = set[i];
	return n;
}

void FS_TieLevel (const fs_tie_t *ties, int count)
{
	fs_tie_t	*set = NULL;
	int			n = 0;

	if (count > 0 && (size_t)count <= SIZE_MAX / sizeof(*set))
		set = malloc (count * sizeof(*set));
	if (count > 0 && !set)
		Com_Printf ("The files of the server's level cannot be used: out of memory\n");
	if (set)
		n = FS_TieSort (ties, count, set);
	if (!n)
	{
		free (set);
		set = NULL;
	}
	FS_TieSet (set, n);
}

void FS_UntieLevel (void)
{
	FS_TieSet (NULL, 0);
}

qboolean FS_FileTied (const char *name)
{
	return FS_TieOf (name) != NULL;
}

qboolean FS_TieFind (const char *name, char *path, int size)
{
	const fs_tie_t	*t = FS_TieOf (name);

	if (!t)
		return false;
	if (!FS_StoreName (path, size, &t->hash, false))
		path[0] = 0;	// tied, but its file cannot be named: the name is not found
	return true;
}
