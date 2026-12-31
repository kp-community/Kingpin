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
// unit tests of the check of a file on disk and of the cache of file hashes (qcommon/fs_hash.c). Each case works in a
// folder of its own below the test's working folder (fshash.tmp/<case>), whose game/ stands for the game folder. The
// search (FS_FOpenFileFrom) is a fake that opens game/<name>.
//
// Partitions (what, partition, representative input, case):
//
//   disk file     the bytes of the entry                 the file as it is                         disk_file_good
//                 other bytes, a short or longer file    same length other bytes, half, one more   disk_file_bad
//                 no file, a length below 0              false                                     disk_file_bad
//   cache         a file hashed again                    unchanged; other bytes, same identity     hash_cache_hit
//                 its length or time changed             hashed again                              hash_cache_invalid
//                 no file                                false                                     hash_missing
//                 a module's asset of that name          false, though a file is on disk           hash_missing
#include <limits.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#include <sys/utime.h>
#else
#include <utime.h>
#endif

#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/sha256.c"		// NOLINT(bugprone-suspicious-include): the unit's hash, not one of the fakes

// ---- the file system around the unit, as it sees it ----

static char		test_root[MAX_OSPATH];
static int		searches;	// calls of the search (FS_FOpenFileFrom)

FILE *FS_fopen (const char *path, const char *mode)
{
	return fopen (path, mode);
}

int FS_filelength (FILE *f)
{
	long	pos = ftell (f), end;

	fseek (f, 0, SEEK_END);
	end = ftell (f);
	fseek (f, pos, SEEK_SET);
	return end < 0 || end > INT_MAX ? -1 : (int)end;
}

static const char	*module_asset;		// a name the search finds as a module's asset

int FS_FOpenFileFrom (char *filename, FILE **file, fsfrom_t *from)
{
	char	path[MAX_OSPATH * 2];
	int		len;

	searches++;
	*file = NULL;
	if (module_asset && !strcmp (filename, module_asset))
	{
		from->kind = FS_HIT_MODULE;
		from->rank = 1;
		return 10;		// the asset's length
	}
	snprintf (path, sizeof(path), "%s/game/%s", test_root, filename);
	kp_strlwr (path + strlen (test_root));		// the search finds a name in any letter case; the test's files are lower-case
	*file = fopen (path, "rb");
	len = *file ? FS_filelength (*file) : -1;
	from->kind = len < 0 ? FS_HIT_NONE : FS_HIT_FOLDER;
	from->rank = len < 0 ? -1 : 1;
	return len;
}

// ---- the case's folder, its files and contents ----

static const char	content_a[] = "the bytes of the first file\n";
static const char	content_b[] = "another file, of other bytes and of another length";

// the SHA-256 of text
static fs_hash_t HashOf (const char *text)
{
	sha256_t	c;
	fs_hash_t	h;

	SHA256_Init (&c);
	SHA256_Update (&c, text, strlen (text));
	SHA256_Final (&c, h.b);
	return h;
}

// makes the folders of path
static void CreatePath (const char *path)
{
	char	dirs[MAX_OSPATH * 2], *ofs;

	snprintf (dirs, sizeof(dirs), "%s", path);
	for (ofs = dirs + 1 ; *ofs ; ofs++)
		if (*ofs == '/')
		{
			*ofs = 0;
#ifdef _WIN32
			_mkdir (dirs);
#else
			mkdir (dirs, 0777);
#endif
			*ofs = '/';
		}
}

static void WriteWhole (const char *path, const char *text, int len)
{
	FILE	*f;

	CreatePath (path);
	f = fopen (path, "wb");
	TEST_CHECK (f != NULL);
	if (!f)
		return;
	fwrite (text, 1, len, f);
	fclose (f);
}

#define TEST_TIME	((time_t)1700000000)	// a time files are given (a fixed one: one taken from the clock moves between two calls)

static void SetTime (const char *path, time_t when)
{
	struct utimbuf	t;

	t.actime = t.modtime = when;
	TEST_ASSERT (utime (path, &t) == 0);
}

// a case's own folder, with its game folder, and the fakes reset
static void Begin (const char *name)
{
	char	path[MAX_OSPATH * 2];

	Fake_Reset ();
	snprintf (test_root, sizeof(test_root), "fshash.tmp/%s", name);
	snprintf (path, sizeof(path), "%s/game/", test_root);
	CreatePath (path);
	searches = 0;
}

// ---- a file on disk ----

static void test_disk_file_good (void)
{
	fs_hash_t	hash;
	char		path[MAX_OSPATH * 2];
	int			len = (int)strlen (content_a);

	Begin ("disk_file_good");
	snprintf (path, sizeof(path), "%s/game/maps/x.bsp.tmp", test_root);
	WriteWhole (path, content_a, len);
	hash = HashOf (content_a);
	TEST_CHECK (FS_DiskFileIs (path, len, &hash));
	TEST_CHECK (FS_DiskFileIs (path, len, &hash));		// read again: the file is unchanged
	TEST_CHECK (searches == 0);							// not through the search
}

static void test_disk_file_bad (void)
{
	fs_hash_t	hash;
	char		path[MAX_OSPATH * 2], other[sizeof(content_a)];
	int			len = (int)strlen (content_a);

	Begin ("disk_file_bad");
	snprintf (path, sizeof(path), "%s/game/maps/x.bsp.tmp", test_root);
	hash = HashOf (content_a);
	remove (path);
	TEST_CHECK (!FS_DiskFileIs (path, len, &hash));		// no file

	// as long as the entry, other bytes
	memcpy (other, content_a, sizeof(other));
	other[0] ^= 1;
	WriteWhole (path, other, len);
	TEST_CHECK (!FS_DiskFileIs (path, len, &hash));

	// half of the right bytes
	WriteWhole (path, content_a, len / 2);
	TEST_CHECK (!FS_DiskFileIs (path, len, &hash));

	// the right bytes and one more
	WriteWhole (path, content_a, len);
	TEST_CHECK (FS_DiskFileIs (path, len, &hash));
	WriteWhole (path, content_a, len + 1);
	TEST_CHECK (!FS_DiskFileIs (path, len, &hash));

	// a length below 0
	TEST_CHECK (!FS_DiskFileIs (path, -1, &hash));
}

// ---- the cache of file hashes ----

static void test_hash_cache_hit (void)
{
	fs_hash_t	hash, want;
	char		path[MAX_OSPATH * 2], other[sizeof(content_a)];
	int			length, len = (int)strlen (content_a);

	Begin ("hash_cache_hit");
	snprintf (path, sizeof(path), "%s/game/models/x.mdx", test_root);
	WriteWhole (path, content_a, len);
	SetTime (path, TEST_TIME);
	want = HashOf (content_a);
	TEST_CHECK (FS_FileHash ("models/x.mdx", &length, &hash));
	TEST_CHECK (length == len && !memcmp (&hash, &want, sizeof(hash)));

	// other bytes of the same length and time: the kept hash answers
	memcpy (other, content_a, sizeof(other));
	other[0] ^= 1;
	WriteWhole (path, other, len);
	SetTime (path, TEST_TIME);
	TEST_CHECK (FS_FileHash ("Models/X.mdx", &length, &hash));
	TEST_CHECK (length == len && !memcmp (&hash, &want, sizeof(hash)));
	TEST_CHECK (searches == 2);
}

static void test_hash_cache_invalid (void)
{
	fs_hash_t	hash, want;
	char		path[MAX_OSPATH * 2], other[sizeof(content_a)];
	int			length, len = (int)strlen (content_a);

	Begin ("hash_cache_invalid");
	snprintf (path, sizeof(path), "%s/game/models/y.mdx", test_root);
	WriteWhole (path, content_a, len);
	SetTime (path, TEST_TIME);
	TEST_CHECK (FS_FileHash ("models/y.mdx", &length, &hash));

	// another length
	WriteWhole (path, content_b, (int)strlen (content_b));
	SetTime (path, TEST_TIME);
	want = HashOf (content_b);
	TEST_CHECK (FS_FileHash ("models/y.mdx", &length, &hash));
	TEST_CHECK (length == (int)strlen (content_b) && !memcmp (&hash, &want, sizeof(hash)));

	// the same length, another time
	memcpy (other, content_a, sizeof(other));
	other[0] ^= 1;
	WriteWhole (path, content_a, len);
	SetTime (path, TEST_TIME);
	TEST_CHECK (FS_FileHash ("models/y.mdx", &length, &hash));
	WriteWhole (path, other, len);
	SetTime (path, TEST_TIME + 1);
	want = HashOf (other);
	TEST_CHECK (FS_FileHash ("models/y.mdx", &length, &hash));
	TEST_CHECK (length == len && !memcmp (&hash, &want, sizeof(hash)));
}

static void test_hash_missing (void)
{
	fs_hash_t	hash;
	char		path[MAX_OSPATH * 2];
	int			length = 7;

	Begin ("hash_missing");
	TEST_CHECK (!FS_FileHash ("models/none.mdx", &length, &hash));
	TEST_CHECK (length == 7);

	// a module's asset that the search finds first: not hashed, though a file of that name is on disk
	snprintf (path, sizeof(path), "%s/game/models/mod.mdx", test_root);
	WriteWhole (path, content_a, (int)strlen (content_a));
	module_asset = "models/mod.mdx";
	TEST_CHECK (!FS_FileHash ("models/mod.mdx", &length, &hash));
	module_asset = NULL;
	TEST_CHECK (FS_FileHash ("models/mod.mdx", &length, &hash) && length == (int)strlen (content_a));
}

TEST_LIST = {
	{ "disk_file_good", test_disk_file_good },
	{ "disk_file_bad", test_disk_file_bad },
	{ "hash_cache_hit", test_hash_cache_hit },
	{ "hash_cache_invalid", test_hash_cache_invalid },
	{ "hash_missing", test_hash_missing },
	{ NULL, NULL }
};
