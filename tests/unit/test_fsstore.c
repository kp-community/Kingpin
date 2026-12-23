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
// unit tests of the store of fetched files, the cache of file hashes and the tie of a level's paths (qcommon/fs_store.c).
// Each case works in a folder of its own below the test's working folder (fsstore.tmp/<case>), which stands for the base
// folder: the game folder is its game/, the store its .downloads/. The search (FS_FOpenFile) is a fake that opens
// game/<name>; how files.c's search asks the tie is not tested here.
//
// Partitions (what, partition, representative input, case):
//
//   store         any hash                               not held                                  store_empty
//   commit        the bytes of the entry                 a whole partial file                      commit_good
//                 other bytes, a short file              same length other bytes, half             commit_bad
//   part          half fetched, then opened again        held = the bytes written                  part_resume
//                 as long as the entry                   committed as it is                        part_whole
//   housekeeping  partial files old and new              31 days, now                              sweep_by_age
//   layout        what the store writes                  names of hash digits under .downloads/    store_by_hash
//   tie           a tied path, then untied               the store's bytes, then not tied          tie_opens_store
//                 a name in other case, a backslash      tied; not tied                            tie_case
//                 the same set again, another, none      told once per change                      tie_change_only
//                 paths that leave the game, unended     not tied, nothing told                    tie_refused_paths
//                 an installed file under a tied name    never written, renamed or removed         user_files_kept
//   cache         a file hashed again                    unchanged; other bytes, same identity     hash_cache_hit
//                 its length or time changed             hashed again                              hash_cache_invalid
//                 no file                                false                                     hash_missing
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

// ---- the file system around the store, as the unit sees it ----

static cvar_t	test_basedir;
cvar_t			*fs_basedir = &test_basedir;
static char		test_root[MAX_OSPATH];

static int		told_wait, told_change, told_changed;	// S_AsyncWait, CL_SourcesChange, FS_SourcesChanged
static int		opens;									// the search's opens (FS_FOpenFile)

#define TEST_MAX_TOUCHED	64
static char		touched[TEST_MAX_TOUCHED][MAX_OSPATH * 2];	// every path the unit wrote, renamed (both names) or removed
static int		touched_count;

#define TEST_MAX_FOUND		8
static char		found_names[TEST_MAX_FOUND][MAX_OSPATH * 2];	// what Sys_FindFirst and Sys_FindNext give, in turn
static int		found_count, found_next;

static void Touch (const char *path)
{
	if (touched_count < TEST_MAX_TOUCHED)
		snprintf (touched[touched_count++], sizeof(touched[0]), "%s", path);
}

const char *Sys_HomeDir (void)
{
	return "";
}

FILE *FS_fopen (const char *path, const char *mode)
{
	if (mode[0] != 'r')
		Touch (path);
	return fopen (path, mode);
}

int FS_rename (const char *from, const char *to)
{
	Touch (from);
	Touch (to);
	return rename (from, to);
}

int FS_remove (const char *path)
{
	Touch (path);
	return remove (path);
}

static void Test_Mkdir (const char *path)
{
#ifdef _WIN32
	_mkdir (path);
#else
	mkdir (path, 0777);
#endif
}

void FS_CreatePath (char *path)
{
	char	*ofs;

	for (ofs = path + 1 ; *ofs ; ofs++)
		if (*ofs == '/')
		{
			*ofs = 0;
			Test_Mkdir (path);
			*ofs = '/';
		}
}

int FS_filelength (FILE *f)
{
	long	pos = ftell (f), end;

	fseek (f, 0, SEEK_END);
	end = ftell (f);
	fseek (f, pos, SEEK_SET);
	return end < 0 || end > INT_MAX ? -1 : (int)end;
}

static const char	*module_asset;		// a name the full search finds as a module's asset

int FS_LoadFileFrom (char *path, void **buffer, fsfrom_t *from)
{
	FILE	*f;
	int		len = FS_FOpenFile (path, &f, 0);

	opens--;		// (only FS_FileHash's own open is counted)
	if (f)
		fclose (f);
	from->kind = module_asset && !strcmp (path, module_asset) ? FS_HIT_MODULE : len < 0 ? FS_HIT_NONE : FS_HIT_FOLDER;
	from->rank = len < 0 ? -1 : 1;
	return from->kind == FS_HIT_MODULE ? 10 : len;
}

int FS_FOpenFile (char *filename, FILE **file, int warn)
{
	char	path[MAX_OSPATH * 2];

	opens++;
	snprintf (path, sizeof(path), "%s/game/%s", test_root, filename);
	kp_strlwr (path + strlen (test_root));		// the search finds a name in any letter case; the test's files are lower-case
	*file = fopen (path, "rb");
	return *file ? FS_filelength (*file) : -1;
}

qboolean FS_NameLeavesGame (const char *name)
{
	return strstr (name, "..") || name[0] == '/' || name[0] == '\\' || strchr (name, ':');
}

void S_AsyncWait (void)
{
	told_wait++;
}

void CL_SourcesChange (void)
{
	told_change++;
}

void FS_SourcesChanged (void)
{
	told_changed++;
}

char *Sys_FindFirst (char *path, unsigned musthave, unsigned canthave)
{
	found_next = 0;
	return Sys_FindNext (musthave, canthave);
}

char *Sys_FindNext (unsigned musthave, unsigned canthave)
{
	return found_next < found_count ? found_names[found_next++] : NULL;
}

void Sys_FindClose (void)
{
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

// where the store keeps hash (part: its partial file), built here from the layout the store promises
static void StorePath (char *path, int size, const fs_hash_t *hash, qboolean part)
{
	char	hex[SHA256_HEX];
	int		i;

	for (i = 0 ; i < FS_HASH_BYTES ; i++)
		snprintf (hex + i * 2, 3, "%02x", hash->b[i]);
	if (part)
		snprintf (path, size, "%s/.downloads/part/%s", test_root, hex);
	else
		snprintf (path, size, "%s/.downloads/%.2s/%s", test_root, hex, hex);
}

static void WriteWhole (const char *path, const char *text, int len)
{
	char	dirs[MAX_OSPATH * 2];
	FILE	*f;

	snprintf (dirs, sizeof(dirs), "%s", path);
	FS_CreatePath (dirs);
	f = fopen (path, "wb");
	TEST_CHECK (f != NULL);
	if (!f)
		return;
	fwrite (text, 1, len, f);
	fclose (f);
}

// the whole file at path in text (size bytes at most); its length, -1 when it is not there
static int ReadWhole (const char *path, char *text, int size)
{
	FILE	*f = fopen (path, "rb");
	int		len;

	if (!f)
		return -1;
	len = (int)fread (text, 1, size - 1, f);
	text[len] = 0;
	fclose (f);
	return len;
}

#define TEST_TIME	((time_t)1700000000)	// a time files are given (a fixed one: one taken from the clock moves between two calls)

static void SetTime (const char *path, time_t when)
{
	struct utimbuf	t;

	t.actime = t.modtime = when;
	TEST_ASSERT (utime (path, &t) == 0);
}

// a case's own folder, with no store file or partial file of the two contents from an earlier run, and the fakes reset
static void Begin (const char *name)
{
	const char	*texts[2] = {content_a, content_b};
	char		path[MAX_OSPATH * 2];
	fs_hash_t	h;
	int			i;

	Fake_Reset ();
	snprintf (test_root, sizeof(test_root), "fsstore.tmp/%s", name);
	test_basedir.string = test_root;
	for (i = 0 ; i < 2 ; i++)
	{
		h = HashOf (texts[i]);
		StorePath (path, sizeof(path), &h, false);
		remove (path);
		StorePath (path, sizeof(path), &h, true);
		remove (path);
	}
	snprintf (path, sizeof(path), "%s/game/", test_root);
	FS_CreatePath (path);
	told_wait = told_change = told_changed = opens = 0;
	touched_count = found_count = 0;
}

// a partial file of hash with text in it, through the unit
static void WritePart (const fs_hash_t *hash, const char *text, int len)
{
	int		held;
	FILE	*f = FS_StorePartOpen (hash, &held);

	TEST_ASSERT (f != NULL);
	fwrite (text, 1, len, f);
	fclose (f);
}

static fs_tie_t Tie (const char *path, const char *content)
{
	fs_tie_t	t;

	memset (&t, 0, sizeof(t));
	snprintf (t.path, sizeof(t.path), "%s", path);
	t.hash = HashOf (content);
	t.length = (int)strlen (content);
	return t;
}

// ---- the store ----

static void test_store_empty (void)
{
	fs_hash_t	hash;
	int			held = 7;
	FILE		*f;

	Begin ("store_empty");
	hash = HashOf (content_a);
	TEST_CHECK (!FS_StoreHas (&hash, (int)strlen (content_a)));
	TEST_CHECK (!FS_StoreCommit (&hash, (int)strlen (content_a)));
	f = FS_StorePartOpen (&hash, &held);
	TEST_ASSERT (f != NULL);
	TEST_CHECK (held == 0);
	fclose (f);
}

static void test_commit_good (void)
{
	fs_hash_t	hash;
	char		path[MAX_OSPATH * 2], text[256];
	int			len = (int)strlen (content_a);

	Begin ("commit_good");
	hash = HashOf (content_a);
	WritePart (&hash, content_a, len);
	TEST_CHECK (FS_StoreCommit (&hash, len));
	TEST_CHECK (FS_StoreHas (&hash, len));
	TEST_CHECK (!FS_StoreHas (&hash, len + 1));
	StorePath (path, sizeof(path), &hash, false);
	TEST_CHECK (ReadWhole (path, text, sizeof(text)) == len && !strcmp (text, content_a));
	StorePath (path, sizeof(path), &hash, true);
	TEST_CHECK (ReadWhole (path, text, sizeof(text)) == -1);

	// content already in the store: committed again, the partial file goes
	WritePart (&hash, content_a, len);
	TEST_CHECK (FS_StoreCommit (&hash, len));
	TEST_CHECK (ReadWhole (path, text, sizeof(text)) == -1);

	FS_StoreRemove (&hash);
	TEST_CHECK (!FS_StoreHas (&hash, len));
}

static void test_commit_bad (void)
{
	fs_hash_t	hash;
	char		path[MAX_OSPATH * 2], text[256], other[sizeof(content_a)];
	int			len = (int)strlen (content_a);

	Begin ("commit_bad");
	hash = HashOf (content_a);
	StorePath (path, sizeof(path), &hash, true);

	// as long as the entry, other bytes
	memcpy (other, content_a, sizeof(other));
	other[0] ^= 1;
	WritePart (&hash, other, len);
	TEST_CHECK (!FS_StoreCommit (&hash, len));
	TEST_CHECK (!FS_StoreHas (&hash, len));
	TEST_CHECK (ReadWhole (path, text, sizeof(text)) == -1);

	// half of the right bytes
	WritePart (&hash, content_a, len / 2);
	TEST_CHECK (!FS_StoreCommit (&hash, len));
	TEST_CHECK (ReadWhole (path, text, sizeof(text)) == -1);

	// the right bytes and more
	WritePart (&hash, content_a, len);
	WritePart (&hash, "x", 1);
	TEST_CHECK (!FS_StoreCommit (&hash, len));
	TEST_CHECK (!FS_StoreHas (&hash, len));
}

static void test_part_resume (void)
{
	fs_hash_t	hash;
	char		buf[64];
	int			held, len = (int)strlen (content_a), half = len / 2;
	FILE		*f;

	Begin ("part_resume");
	hash = HashOf (content_a);
	WritePart (&hash, content_a, half);
	f = FS_StorePartOpen (&hash, &held);
	TEST_ASSERT (f != NULL);
	TEST_CHECK (held == half);
	TEST_CHECK (FS_StorePartRead (&hash, 0, (byte *)buf, half) && !memcmp (buf, content_a, half));
	TEST_CHECK (FS_StorePartRead (&hash, 2, (byte *)buf, half - 2) && !memcmp (buf, content_a + 2, half - 2));
	TEST_CHECK (!FS_StorePartRead (&hash, 0, (byte *)buf, half + 1));
	TEST_CHECK (!FS_StorePartRead (&hash, -1, (byte *)buf, 1));

	// the rest appended to what is held
	fwrite (content_a + half, 1, len - half, f);
	fclose (f);
	TEST_CHECK (FS_StoreCommit (&hash, len));

	// a dropped partial file starts again from nothing
	WritePart (&hash, content_a, half);
	FS_StorePartDrop (&hash);
	f = FS_StorePartOpen (&hash, &held);
	TEST_ASSERT (f != NULL);
	TEST_CHECK (held == 0);
	fclose (f);
	TEST_CHECK (!FS_StorePartRead (&hash, 0, (byte *)buf, 1));
}

static void test_part_whole (void)
{
	fs_hash_t	hash;
	int			held, len = (int)strlen (content_a);
	FILE		*f;

	Begin ("part_whole");
	hash = HashOf (content_a);
	WritePart (&hash, content_a, len);
	f = FS_StorePartOpen (&hash, &held);
	TEST_ASSERT (f != NULL);
	fclose (f);
	TEST_CHECK (held == len);
	TEST_CHECK (FS_StoreCommit (&hash, held));
	TEST_CHECK (FS_StoreHas (&hash, len));
}

static void test_sweep_by_age (void)
{
	fs_hash_t	old, recent;
	char		text[256];

	Begin ("sweep_by_age");
	old = HashOf (content_a);
	recent = HashOf (content_b);
	StorePath (found_names[0], sizeof(found_names[0]), &old, true);
	StorePath (found_names[1], sizeof(found_names[1]), &recent, true);
	found_count = 2;
	WriteWhole (found_names[0], content_a, 4);
	WriteWhole (found_names[1], content_b, 4);
	SetTime (found_names[0], time (NULL) - 31 * 24 * 60 * 60);
	SetTime (found_names[1], time (NULL) - 29 * 24 * 60 * 60);

	TEST_CHECK (!FS_StoreHas (&old, 4));		// the store's first use in this folder
	TEST_CHECK (ReadWhole (found_names[0], text, sizeof(text)) == -1);
	TEST_CHECK (ReadWhole (found_names[1], text, sizeof(text)) == 4);

	// once a session: a partial file that grew old since is kept until the next
	SetTime (found_names[1], time (NULL) - 31 * 24 * 60 * 60);
	TEST_CHECK (!FS_StoreHas (&recent, 4));
	TEST_CHECK (ReadWhole (found_names[1], text, sizeof(text)) == 4);
}

static void test_store_by_hash (void)
{
	fs_hash_t	hash;
	fs_tie_t	tie;
	char		store[MAX_OSPATH * 2];
	int			i, len = (int)strlen (content_a);

	Begin ("store_by_hash");
	hash = HashOf (content_a);
	WritePart (&hash, content_a, len);
	TEST_CHECK (FS_StoreCommit (&hash, len));
	tie = Tie ("maps/x.bsp", content_a);
	FS_TieLevel (&tie, 1);
	FS_UntieLevel ();
	FS_StoreRemove (&hash);

	// every path written, renamed or removed is the store's, named by the hash's digits
	snprintf (store, sizeof(store), "%s/.downloads/", test_root);
	TEST_CHECK (touched_count > 0);
	for (i = 0 ; i < touched_count ; i++)
	{
		const char	*name = strrchr (touched[i], '/') + 1;

		TEST_CHECK (!strncmp (touched[i], store, strlen (store)));
		TEST_CHECK (strlen (name) == 64 && strspn (name, "0123456789abcdef") == 64);
		TEST_MSG ("%s", touched[i]);
	}
}

// ---- the tie ----

static void test_tie_opens_store (void)
{
	fs_hash_t	hash;
	fs_tie_t	tie;
	char		path[MAX_OSPATH * 2], store[MAX_OSPATH * 2], text[256];
	int			len = (int)strlen (content_a);

	Begin ("tie_opens_store");
	hash = HashOf (content_a);
	WritePart (&hash, content_a, len);
	TEST_ASSERT (FS_StoreCommit (&hash, len));

	tie = Tie ("maps/x.bsp", content_a);
	FS_TieLevel (&tie, 1);
	TEST_CHECK (FS_FileTied ("maps/x.bsp"));
	TEST_CHECK (!FS_FileTied ("maps/y.bsp"));
	TEST_CHECK (FS_TieFind ("maps/x.bsp", path, sizeof(path)));
	StorePath (store, sizeof(store), &hash, false);
	TEST_CHECK (!strcmp (path, store));
	TEST_CHECK (ReadWhole (path, text, sizeof(text)) == len && !strcmp (text, content_a));
	TEST_CHECK (!FS_TieFind ("maps/y.bsp", path, sizeof(path)));
	TEST_CHECK (told_wait == 1 && told_change == 1 && told_changed == 1);

	FS_UntieLevel ();
	TEST_CHECK (!FS_FileTied ("maps/x.bsp"));
	TEST_CHECK (!FS_TieFind ("maps/x.bsp", path, sizeof(path)));
	TEST_CHECK (told_wait == 2 && told_change == 2 && told_changed == 2);
}

static void test_tie_case (void)
{
	fs_tie_t	ties[3];
	char		path[MAX_OSPATH * 2], first[MAX_OSPATH * 2], a[MAX_OSPATH * 2], b[MAX_OSPATH * 2];
	fs_hash_t	hash;

	Begin ("tie_case");
	hash = HashOf (content_a);
	StorePath (a, sizeof(a), &hash, false);
	hash = HashOf (content_b);
	StorePath (b, sizeof(b), &hash, false);
	ties[0] = Tie ("Maps/X.bsp", content_a);
	ties[1] = Tie ("sound/a.wav", content_b);
	ties[2] = Tie ("SOUND/A.WAV", content_a);	// the same path again: one of the two, whatever their order
	FS_TieLevel (ties, 3);
	TEST_CHECK (FS_FileTied ("maps/x.BSP"));
	TEST_CHECK (FS_FileTied ("MAPS/X.BSP"));
	TEST_CHECK (!FS_FileTied ("maps\\x.bsp"));
	TEST_CHECK (!FS_FileTied ("maps/x.bsp "));
	TEST_CHECK (FS_TieFind ("Sound/A.wav", first, sizeof(first)));
	TEST_CHECK (!strcmp (first, a) || !strcmp (first, b));

	ties[1] = Tie ("SOUND/A.WAV", content_a);
	ties[2] = Tie ("sound/a.wav", content_b);
	FS_TieLevel (ties, 3);
	TEST_CHECK (FS_TieFind ("sound/a.wav", path, sizeof(path)));
	TEST_CHECK (!strcmp (path, first));
	TEST_CHECK (told_changed == 1);
	FS_UntieLevel ();
}

static void test_tie_change_only (void)
{
	fs_tie_t	ties[2];

	Begin ("tie_change_only");
	FS_UntieLevel ();
	TEST_CHECK (told_changed == 0);
	FS_TieLevel (NULL, 0);
	TEST_CHECK (told_changed == 0);

	ties[0] = Tie ("maps/x.bsp", content_a);
	ties[1] = Tie ("sound/a.wav", content_b);
	FS_TieLevel (ties, 2);
	TEST_CHECK (told_changed == 1);
	FS_TieLevel (ties, 2);
	TEST_CHECK (told_changed == 1);

	// the same paths in another order and case: the same set
	ties[0] = Tie ("SOUND/A.wav", content_b);
	ties[1] = Tie ("maps/x.bsp", content_a);
	FS_TieLevel (ties, 2);
	TEST_CHECK (told_changed == 1);

	// other content behind a path
	ties[1] = Tie ("maps/x.bsp", content_b);
	FS_TieLevel (ties, 2);
	TEST_CHECK (told_changed == 2);

	FS_UntieLevel ();
	FS_UntieLevel ();
	TEST_CHECK (told_changed == 3);
	TEST_CHECK (told_wait == 3 && told_change == 3);
}

static void test_tie_refused_paths (void)
{
	static const char *const	refused[] = {"../x.bsp", "maps/../../x.bsp", "maps\\x.bsp", "/maps/x.bsp", "\\x.bsp",
		"c:x.bsp", ""};
	fs_tie_t	ties[8];
	int			i, n = (int)(sizeof(refused) / sizeof(refused[0]));

	Begin ("tie_refused_paths");
	for (i = 0 ; i < n ; i++)
		ties[i] = Tie (refused[i], content_a);
	memset (ties[n].path, 'a', sizeof(ties[n].path));	// no end within the path
	ties[n].length = 4;
	FS_TieLevel (ties, n + 1);
	for (i = 0 ; i < n ; i++)
	{
		TEST_CHECK (!FS_FileTied (refused[i]));
		TEST_MSG ("%s", refused[i]);
	}
	TEST_CHECK (told_changed == 0);

	// a negative length
	ties[0] = Tie ("maps/x.bsp", content_a);
	ties[0].length = -1;
	FS_TieLevel (ties, 1);
	TEST_CHECK (!FS_FileTied ("maps/x.bsp"));
	TEST_CHECK (told_changed == 0);
}

static void test_user_files_kept (void)
{
	fs_hash_t	hash;
	fs_tie_t	tie;
	char		installed[MAX_OSPATH * 2], text[256];
	int			i, len = (int)strlen (content_a);

	Begin ("user_files_kept");
	snprintf (installed, sizeof(installed), "%s/game/maps/x.bsp", test_root);
	WriteWhole (installed, content_b, (int)strlen (content_b));
	SetTime (installed, TEST_TIME);
	hash = HashOf (content_a);
	WritePart (&hash, content_a, len);
	TEST_ASSERT (FS_StoreCommit (&hash, len));

	tie = Tie ("maps/x.bsp", content_a);
	FS_TieLevel (&tie, 1);
	FS_UntieLevel ();
	FS_StoreRemove (&hash);

	TEST_CHECK (ReadWhole (installed, text, sizeof(text)) == (int)strlen (content_b) && !strcmp (text, content_b));
	for (i = 0 ; i < touched_count ; i++)
	{
		TEST_CHECK (!strstr (touched[i], "/game/"));
		TEST_MSG ("%s", touched[i]);
	}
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
	TEST_CHECK (opens == 2);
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

	// a module's asset found first by the full search: not hashed, though the streamed open would find a file
	snprintf (path, sizeof(path), "%s/game/models/mod.mdx", test_root);
	WriteWhole (path, content_a, (int)strlen (content_a));
	module_asset = "models/mod.mdx";
	TEST_CHECK (!FS_FileHash ("models/mod.mdx", &length, &hash));
	module_asset = NULL;
	TEST_CHECK (FS_FileHash ("models/mod.mdx", &length, &hash) && length == (int)strlen (content_a));
}

TEST_LIST = {
	{ "store_empty", test_store_empty },
	{ "commit_good", test_commit_good },
	{ "commit_bad", test_commit_bad },
	{ "part_resume", test_part_resume },
	{ "part_whole", test_part_whole },
	{ "sweep_by_age", test_sweep_by_age },
	{ "store_by_hash", test_store_by_hash },
	{ "tie_opens_store", test_tie_opens_store },
	{ "tie_case", test_tie_case },
	{ "tie_change_only", test_tie_change_only },
	{ "tie_refused_paths", test_tie_refused_paths },
	{ "user_files_kept", test_user_files_kept },
	{ "hash_cache_hit", test_hash_cache_hit },
	{ "hash_cache_invalid", test_hash_cache_invalid },
	{ "hash_missing", test_hash_missing },
	{ NULL, NULL }
};
