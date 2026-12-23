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
// unit tests of the client's side of a level's files (client/cl_files.c). The file system is a fake: a list of the
// installed files the search finds (name, length, content), the store's content as a list of hashes, and each partial
// file a real file in the test's folder (clfiles_part_<id>.tmp), so that writes and reads go through a FILE. A content's
// hash is its id in the first byte; its bytes are Content (id, offset), which the fake commit checks.
//
// Partitions (what, partition, representative input, case):
//
//   answer order  a length below 0                       skipped                                   want_types
//                 a type the game does not download     skipped (.dll, .props, .gltf)             want_types
//                 a file under players/                  skipped, any case                         want_types
//                 a PAK file, an image the renderer keeps   skipped (x.pak, pics/conchars.tga)        want_types
//                 no KPNP level's list current           skipped                                   want_types
//   new model     no original listed or installed        fetched (.glb, its .frames and .eject)     want_new_model
//                 a file beside no model                 skipped                                   want_new_model
//                 beside a new model the player has      fetched                                   want_new_model
//                 an original installed                  skipped: never a replacement              want_new_model
//                 an original in the list                skipped: the original only                want_new_model
//                 its format's setting off               skipped                                   want_new_model
//                 listed before its original             held or fetched, but not opened: only the new_model_order
//                                                        original is tied
//   held          the store has it                       held, tied at the level's load            want_held
//                 the installed file is the same         held, not tied                            want_held
//                 the installed file differs             fetched                                   want_held
//                 not sent by the server                 skipped                                   want_held
//   total         over 1 GiB from one address            skipped                                   total
//                 another address                        its own total                             total
//                 a reconnect to the same address        the total kept                            total
//   resume        a partial file of 10 bytes             fetch from 10; given back 4, 4, 2, then 0 resume_from
//                 its bytes cannot be read               dropped, then 0: the fetch starts at 0    resume_from
//                 as long as the entry, right bytes      held, in the store                        whole_partial
//                 as long as the entry, wrong bytes      fetched from 0                            whole_partial
//                 longer than the entry                  begun again: fetched from 0               whole_partial
//   data          at the bytes held / elsewhere          written / refused                         data_offset
//                 answered "fetch" from 0                no partial file until the first bytes     data_offset
//                 a DONE                                 in the store, tied, nothing pending       data_offset
//                 a write that fails                     refused, partial file dropped, the line   data_write_fails
//                                                        printed; DONE fails only a needed entry
//   ties          no memory for the level's ties         false, nothing tied                       level_ends
//   failed        a FAILED                               partial file dropped, the line printed    failed_drops
//   level         a new LEVEL                            untied, answers and fetches end           level_ends
//   redownload    no list / a name not fetched / a name  -1 / 0, still tied / one removed, untied  redownload
//                 the list                               the store's copies removed
//   line          a KPNP fetch running                   "file: Nk / Mk (P%)"                      download_line
//   protocol 32   a new model format, no original        wanted                                    new_model_p32
//                 an .mdx or .md2 original installed     not wanted; nor with the format off       new_model_p32
//   log           the level loads                        one kpnp.files event                      files_event
#include <stdio.h>

#include "acutest.h"
#include "../../client/client.h"
#include "../../client/cl_files.h"
#include "fakes.h"

// what cl_files.c reads of the client
client_static_t	cls;
static int		have_kb, total_kb;

void CL_DownloadProgressKB (int *have, int *total)
{
	*have = have_kb;
	*total = total_kb;
}

// ---- the file system ----

#define	MAX_FAKE	16

typedef struct
{
	const char	*name;
	int			length;
	int			id;			// the content's id
} installed_t;

static installed_t	installed[MAX_FAKE];	// the files the search finds
static int			num_installed;
static int			stored[MAX_FAKE];		// the ids of the store's content
static int			num_stored;
static fs_tie_t		tied[MAX_FAKE];			// what FS_TieLevel was given last
static int			num_tied, untied;		// untied: the calls of FS_UntieLevel
static qboolean		part_read_only;			// FS_StorePartOpen gives a stream that cannot be written
static qboolean		part_unreadable;		// FS_StorePartRead fails
static qboolean		tie_fails;				// FS_TieLevel has no memory

const char *const	fs_original_types[2] = { ".mdx", ".md2" };

static byte Content (int id, int offset)
{
	return (byte)(id * 7 + offset);
}

static fs_hash_t Hash (int id)
{
	fs_hash_t	h;

	memset (&h, 0, sizeof(h));
	h.b[0] = (byte)id;
	return h;
}

static void PartName (const fs_hash_t *hash, char *out, size_t size)
{
	snprintf (out, size, "clfiles_part_%d.tmp", hash->b[0]);
}

// a partial file of id with its first n bytes, the last one wrong when bad
static void MakePart (int id, int n, qboolean bad)
{
	fs_hash_t	h = Hash (id);
	char		name[64];
	FILE		*f;
	int			i;

	PartName (&h, name, sizeof(name));
	f = fopen (name, "wb");
	TEST_CHECK (f != NULL);
	if (!f)
		return;
	for (i = 0; i < n; i++)
		fputc (bad && i == n - 1 ? Content (id, i) ^ 0xff : Content (id, i), f);
	fclose (f);
}

// the bytes of id's partial file; -1: there is none
static int PartLength (int id)
{
	fs_hash_t	h = Hash (id);
	char		name[64];
	FILE		*f;
	long		n;

	PartName (&h, name, sizeof(name));
	f = fopen (name, "rb");
	if (!f)
		return -1;
	fseek (f, 0, SEEK_END);
	n = ftell (f);
	fclose (f);
	return (int)n;
}

static const installed_t *Installed (const char *name)
{
	int		i;

	for (i = 0; i < num_installed; i++)
		if (!Q_stricmp ((char *)installed[i].name, (char *)name))
			return &installed[i];
	return NULL;
}

static void Install (const char *name, int length, int id)
{
	installed[num_installed].name = name;
	installed[num_installed].length = length;
	installed[num_installed].id = id;
	num_installed++;
}

int FS_LoadFile (char *path, void **buffer)
{
	const installed_t	*i = Installed (path);

	if (buffer)
		*buffer = NULL;
	return i ? i->length : -1;
}

qboolean FS_FileHash (const char *name, int *length, fs_hash_t *hash)
{
	const installed_t	*i = Installed (name);

	if (!i)
		return false;
	*length = i->length;
	*hash = Hash (i->id);
	return true;
}

qboolean FS_DownloadAllowed (const char *name)
{
	static const char	*types[] = { ".bsp", ".tga", ".wav", ".mdx", ".md2", ".glb", ".md3", ".frames", ".eject", ".pak" };
	const char			*type = strrchr (name, '.');
	int					i;

	for (i = 0; type && i < (int)(sizeof(types) / sizeof(types[0])); i++)
		if (!Q_stricmp ((char *)type, (char *)types[i]))
			return true;
	return false;
}

static qboolean Stored (int id)
{
	int		i;

	for (i = 0; i < num_stored; i++)
		if (stored[i] == id)
			return true;
	return false;
}

qboolean FS_StoreHas (const fs_hash_t *hash, int length)
{
	return Stored (hash->b[0]);
}

FILE *FS_StorePartOpen (const fs_hash_t *hash, int *held)
{
	char	name[64];
	FILE	*f;

	PartName (hash, name, sizeof(name));
	*held = PartLength (hash->b[0]);
	if (*held < 0)
	{
		f = fopen (name, "wb");
		if (f)
			fclose (f);
		*held = 0;
	}
	return fopen (name, part_read_only ? "rb" : "ab");
}

qboolean FS_StorePartRead (const fs_hash_t *hash, int offset, byte *buf, int len)
{
	char		name[64];
	FILE		*f;
	qboolean	ok;

	PartName (hash, name, sizeof(name));
	f = fopen (name, "rb");
	if (!f || part_unreadable)
	{
		if (f)
			fclose (f);
		return false;
	}
	ok = fseek (f, offset, SEEK_SET) == 0 && fread (buf, 1, (size_t)len, f) == (size_t)len;
	fclose (f);
	return ok;
}

void FS_StorePartDrop (const fs_hash_t *hash)
{
	char	name[64];

	PartName (hash, name, sizeof(name));
	remove (name);
}

// the partial file enters the store when it holds the content's bytes
qboolean FS_StoreCommit (const fs_hash_t *hash, int length)
{
	char		name[64];
	FILE		*f;
	int			i, c;
	qboolean	ok;

	PartName (hash, name, sizeof(name));
	f = fopen (name, "rb");
	ok = f != NULL;
	for (i = 0; ok && i < length; i++)
		ok = (c = fgetc (f)) != EOF && c == Content (hash->b[0], i);
	ok = ok && fgetc (f) == EOF;
	if (f)
		fclose (f);
	remove (name);
	if (ok)
		stored[num_stored++] = hash->b[0];
	return ok;
}

void FS_StoreRemove (const fs_hash_t *hash)
{
	int		i;

	for (i = 0; i < num_stored; i++)
		if (stored[i] == hash->b[0])
			stored[i] = stored[--num_stored];
}

qboolean FS_TieLevel (const fs_tie_t *ties, int count)
{
	num_tied = count < MAX_FAKE ? count : MAX_FAKE;
	if (tie_fails)
		num_tied = 0;
	if (num_tied)
		memcpy (tied, ties, sizeof(tied[0]) * (size_t)num_tied);
	return !tie_fails;
}

void FS_UntieLevel (void)
{
	num_tied = 0;
	untied++;
}

// ---- the level ----

static unsigned	next_entry;

static void Start (void)
{
	int		i;

	CL_FilesEnd ();
	Fake_Reset ();
	for (i = 0; i < 64; i++)
	{
		fs_hash_t	h = Hash (i);

		FS_StorePartDrop (&h);
	}
	num_installed = num_stored = num_tied = untied = 0;
	part_read_only = part_unreadable = tie_fails = false;
	memset (&cls, 0, sizeof(cls));
	Cvar_Get ("r_gltf", "1", 0)->value = 1;
	Cvar_Get ("r_md3", "1", 0)->value = 1;
	next_entry = 0;
	CL_FilesLevel (1);
}

// an entry of the level's list: the next number, in-band, with id's content
static cl_fileentry_t Entry (const char *path, int length, int id)
{
	cl_fileentry_t	e;

	memset (&e, 0, sizeof(e));
	e.entry = next_entry++;
	e.serial = 1;
	snprintf (e.path, sizeof(e.path), "%s", path);
	e.length = length;
	e.hash = Hash (id);
	e.in_band = true;
	return e;
}

// the answer to an entry from server 1
static cl_answer_t Want (const char *path, int length, int id)
{
	cl_fileentry_t	e = Entry (path, length, id);
	int				from;

	return CL_FileWant (&e, 1, &from);
}

// ---- the answers ----

static void test_want_types (void)
{
	cl_fileentry_t	e;
	int				from = 5;

	Start ();
	e = Entry ("maps/a.bsp", -1, 1);
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_SKIP);
	TEST_CHECK (from == 0);
	TEST_CHECK (Want ("a.dll", 10, 2) == CLF_SKIP);
	TEST_CHECK (Want ("models/a/b.props", 10, 3) == CLF_SKIP);
	TEST_CHECK (Want ("models/a/b.gltf", 10, 4) == CLF_SKIP);
	TEST_CHECK (Want ("players/male/tris.mdx", 10, 5) == CLF_SKIP);
	TEST_CHECK (Want ("Players/male/a.tga", 10, 6) == CLF_SKIP);
	TEST_CHECK (Want ("x.pak", 10, 8) == CLF_SKIP);
	TEST_CHECK (Want ("pics/Conchars.tga", 10, 9) == CLF_SKIP);
	TEST_CHECK (!CL_FilesPending ());
	CL_FilesEnd ();
	TEST_CHECK (Want ("maps/a.bsp", 10, 7) == CLF_SKIP);
	TEST_CHECK (PartLength (7) == -1);
}

static void test_want_new_model (void)
{
	Start ();
	TEST_CHECK (Want ("models/n/m.glb", 10, 16) == CLF_FETCH);	// no original listed or installed: a new model
	TEST_CHECK (Want ("models/n/m.frames", 10, 17) == CLF_FETCH);	// beside a new model in the list
	TEST_CHECK (Want ("models/n/m.eject", 10, 18) == CLF_FETCH);
	TEST_CHECK (Want ("models/s/t.frames", 10, 19) == CLF_SKIP);	// beside no model
	Install ("models/s/t.md3", 10, 20);
	TEST_CHECK (Want ("models/s/t.frames", 10, 21) == CLF_FETCH);	// beside a new model the player has
	Install ("models/e/f.md2", 10, 22);
	TEST_CHECK (Want ("models/e/f.glb", 10, 23) == CLF_SKIP);	// an original installed: never a replacement
	TEST_CHECK (Want ("models/e/f.eject", 10, 24) == CLF_SKIP);
	TEST_CHECK (Want ("models/a/b.mdx", 10, 2) == CLF_FETCH);		// an original in the list
	TEST_CHECK (Want ("models/a/b.glb", 10, 3) == CLF_SKIP);		// ... takes the original only
	TEST_CHECK (Want ("models/a/b.md3", 10, 4) == CLF_SKIP);
	TEST_CHECK (Want ("models/a/b.frames", 10, 5) == CLF_SKIP);
	Cvar_Get ("r_md3", "1", 0)->value = 0;
	TEST_CHECK (Want ("models/c/d.md3", 10, 13) == CLF_SKIP);	// the format's setting off
	TEST_CHECK (Want ("models/c/d.glb", 10, 14) == CLF_FETCH);
}

// a list that names a new model format before its original: the answer cannot see the original yet, but the level never
// opens the server's file for it
static void test_new_model_order (void)
{
	cl_fileentry_t	e;
	byte			buf[4];
	int				from, i;

	Start ();
	stored[num_stored++] = 1;
	stored[num_stored++] = 3;
	TEST_CHECK (Want ("models/h/x.glb", 4, 1) == CLF_HAVE);		// no original listed yet
	TEST_CHECK (Want ("models/h/x.frames", 4, 3) == CLF_HAVE);
	e = Entry ("models/h/x.mdx", 4, 2);
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_FETCH);
	for (i = 0; i < 4; i++)
		buf[i] = Content (2, i);
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 4) && CL_FileDone (e.entry));
	TEST_CHECK (CL_FilesApply (0));
	TEST_CHECK (num_tied == 1 && !strcmp (tied[0].path, "models/h/x.mdx"));	// the original only
}

static void test_want_held (void)
{
	int		i;

	Start ();
	stored[num_stored++] = 1;
	Install ("sound/a.wav", 20, 2);
	Install ("sound/b.wav", 20, 9);
	TEST_CHECK (Want ("textures/a.tga", 10, 1) == CLF_HAVE);	// the store's
	TEST_CHECK (Want ("SOUND/A.wav", 20, 2) == CLF_HAVE);		// the installed file
	TEST_CHECK (Want ("sound/b.wav", 20, 3) == CLF_FETCH);		// an installed file that differs
	TEST_CHECK (Want ("sound/a.wav", 21, 2) == CLF_FETCH);		// ... in its length
	{
		cl_fileentry_t	e = Entry ("textures/b.tga", 10, 4);
		int				from;

		e.in_band = false;
		TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_SKIP);
	}
	TEST_CHECK (CL_FilesPending ());
	CL_FilesApply (0);
	TEST_CHECK (num_tied == 1);
	TEST_CHECK (!strcmp (tied[0].path, "textures/a.tga"));
	for (i = 0; i < num_tied; i++)
		TEST_CHECK (Q_stricmp (tied[i].path, "sound/a.wav"));
}

static void test_total (void)
{
	cl_fileentry_t	e;
	int				from;
	const int		big = 600 * 1024 * 1024;

	Start ();
	e = Entry ("maps/a.bsp", big, 1);
	TEST_CHECK (CL_FileWant (&e, 0x0a000001, &from) == CLF_FETCH);
	e = Entry ("maps/b.bsp", big, 2);
	TEST_CHECK (CL_FileWant (&e, 0x0a000001, &from) == CLF_SKIP);		// over 1 GiB from that address
	TEST_CHECK (PartLength (2) == -1);
	e = Entry ("maps/c.bsp", big, 3);
	TEST_CHECK (CL_FileWant (&e, 0x0a000002, &from) == CLF_FETCH);	// another address
	e = Entry ("maps/d.bsp", 424 * 1024 * 1024, 4);
	TEST_CHECK (CL_FileWant (&e, 0x0a000001, &from) == CLF_FETCH);	// up to 1 GiB exactly
	CL_FilesEnd ();
	CL_FilesLevel (1);		// a reconnect
	next_entry = 0;
	e = Entry ("maps/e.bsp", 1024 * 1024, 5);
	TEST_CHECK (CL_FileWant (&e, 0x0a000001, &from) == CLF_SKIP);
	e = Entry ("maps/e.bsp", 1024 * 1024, 5);
	TEST_CHECK (CL_FileWant (&e, 0x0a000003, &from) == CLF_FETCH);
}

// ---- partial files ----

static void test_resume_from (void)
{
	cl_fileentry_t	e;
	byte			buf[4];
	unsigned		entry;
	int				from, offset, i;

	Start ();
	MakePart (1, 10, false);
	e = Entry ("maps/a.bsp", 30, 1);
	TEST_CHECK (CL_FileWant (&e, 2, &from) == CLF_FETCH);
	TEST_CHECK (from == 10);
	TEST_CHECK (CL_FileResumeBytes (&entry, &offset, buf, 4) == 4 && entry == e.entry && offset == 0);
	TEST_CHECK (buf[0] == Content (1, 0) && buf[3] == Content (1, 3));
	TEST_CHECK (CL_FileResumeBytes (&entry, &offset, buf, 4) == 4 && offset == 4);
	TEST_CHECK (CL_FileResumeBytes (&entry, &offset, buf, 4) == 2 && offset == 8);
	TEST_CHECK (buf[1] == Content (1, 9));
	TEST_CHECK (CL_FileResumeBytes (&entry, &offset, buf, 4) == 0);
	TEST_CHECK (!CL_FileData (e.entry, 0, buf, 4));		// the data goes on from the bytes held
	for (i = 10; i < 30; i++)
	{
		buf[0] = Content (1, i);
		TEST_CHECK (CL_FileData (e.entry, i, buf, 1));
	}
	TEST_CHECK (CL_FileDone (e.entry));
	TEST_CHECK (Stored (1));

	Start ();
	MakePart (2, 10, false);
	e = Entry ("maps/b.bsp", 30, 2);
	TEST_CHECK (CL_FileWant (&e, 2, &from) == CLF_FETCH && from == 10);
	part_unreadable = true;
	TEST_CHECK (CL_FileResumeBytes (&entry, &offset, buf, 4) == 0);
	TEST_CHECK (PartLength (2) == -1);
	part_unreadable = false;
	buf[0] = Content (2, 0);
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 1));		// fetched from 0
}

static void test_whole_partial (void)
{
	cl_fileentry_t	e;
	int				from;

	Start ();
	MakePart (1, 10, false);
	e = Entry ("maps/a.bsp", 10, 1);
	TEST_CHECK (CL_FileWant (&e, 3, &from) == CLF_HAVE);
	TEST_CHECK (Stored (1));
	TEST_CHECK (!CL_FilesPending ());
	MakePart (2, 10, true);
	e = Entry ("maps/b.bsp", 10, 2);
	TEST_CHECK (CL_FileWant (&e, 3, &from) == CLF_FETCH);
	TEST_CHECK (from == 0 && !Stored (2));
	MakePart (3, 12, false);
	e = Entry ("maps/c.bsp", 10, 3);
	TEST_CHECK (CL_FileWant (&e, 3, &from) == CLF_FETCH);
	TEST_CHECK (from == 0 && PartLength (3) == -1);		// (made again with the first bytes)
}

// ---- the fetch's bytes ----

static void test_data_offset (void)
{
	cl_fileentry_t	e;
	byte			buf[8];
	int				from, i;

	Start ();
	e = Entry ("models/a/b.mdx", 8, 1);
	TEST_CHECK (CL_FileWant (&e, 4, &from) == CLF_FETCH);
	TEST_CHECK (CL_FilesPending ());
	TEST_CHECK (PartLength (1) == -1);					// no partial file until the first bytes
	for (i = 0; i < 8; i++)
		buf[i] = Content (1, i);
	TEST_CHECK (!CL_FileData (e.entry, 2, buf + 2, 2));	// not at the bytes held
	TEST_CHECK (!CL_FileData (e.entry + 1, 0, buf, 2));	// not an entry being fetched
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 4));
	TEST_CHECK (PartLength (1) >= 0);
	TEST_CHECK (!CL_FileData (e.entry, 0, buf, 4));
	TEST_CHECK (CL_FileData (e.entry, 4, buf + 4, 4));
	TEST_CHECK (CL_FileDone (e.entry));
	TEST_CHECK (!CL_FilesPending ());
	TEST_CHECK (Stored (1));
	TEST_CHECK (CL_FileDone (e.entry));					// ended already: nothing to store
	CL_FilesApply (0);
	TEST_CHECK (num_tied == 1 && !strcmp (tied[0].path, "models/a/b.mdx") && tied[0].length == 8);
}

static void test_data_write_fails (void)
{
	cl_fileentry_t	e;
	byte			buf[4] = { 0 };
	int				from;

	Start ();
	e = Entry ("maps/a.bsp", 4, 1);
	TEST_CHECK (CL_FileWant (&e, 5, &from) == CLF_FETCH);
	part_read_only = true;
	TEST_CHECK (!CL_FileData (e.entry, 0, buf, 4));
	TEST_CHECK (PartLength (1) == -1);
	part_read_only = false;
	TEST_CHECK (!CL_FileData (e.entry, 0, buf, 4));		// the rest is not written
	TEST_CHECK (CL_FileDone (e.entry));					// not needed: the level goes on without it
	TEST_CHECK (!Stored (1));
	TEST_CHECK (!CL_FilesPending ());
	TEST_CHECK (strstr (fake_log, "Download of maps/a.bsp failed") != NULL);

	e = Entry ("maps/b.bsp", 4, 2);
	e.needed = true;
	TEST_CHECK (CL_FileWant (&e, 5, &from) == CLF_FETCH);
	part_read_only = true;
	TEST_CHECK (!CL_FileData (e.entry, 0, buf, 4));
	part_read_only = false;
	TEST_CHECK (!CL_FileDone (e.entry));					// needed: the level cannot be loaded
	TEST_CHECK (!Stored (2));
}

static void test_failed_drops (void)
{
	cl_fileentry_t	e;
	byte			buf[2];
	int				from;

	Start ();
	e = Entry ("maps/a.bsp", 4, 1);
	TEST_CHECK (CL_FileWant (&e, 6, &from) == CLF_FETCH);
	buf[0] = Content (1, 0);
	buf[1] = Content (1, 1);
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 2));
	CL_FileFailed (e.entry, "the server cannot send it");
	TEST_CHECK (PartLength (1) == -1);
	TEST_CHECK (!CL_FilesPending ());
	TEST_CHECK (strstr (fake_log, "Download of maps/a.bsp failed: the server cannot send it") != NULL);
	TEST_MSG ("%s", fake_log);
}

static void test_level_ends (void)
{
	cl_fileentry_t	e;
	byte			buf[2] = { 0 };
	int				from;

	Start ();
	stored[num_stored++] = 1;
	TEST_CHECK (Want ("textures/a.tga", 10, 1) == CLF_HAVE);
	e = Entry ("maps/a.bsp", 4, 2);
	TEST_CHECK (CL_FileWant (&e, 7, &from) == CLF_FETCH);
	buf[0] = Content (2, 0);
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 1));
	CL_FilesApply (0);
	TEST_CHECK (num_tied == 1);
	untied = 0;
	CL_FilesLevel (2);
	TEST_CHECK (untied == 1 && num_tied == 0);
	TEST_CHECK (!CL_FilesPending ());
	TEST_CHECK (!CL_FileData (e.entry, 1, buf, 1));		// the fetch of the level before has ended
	TEST_CHECK (PartLength (2) == 1);					// and its partial file is kept
	e.serial = 1;
	TEST_CHECK (CL_FileWant (&e, 7, &from) == CLF_SKIP);	// an entry of the level before

	Start ();
	stored[num_stored++] = 1;
	TEST_CHECK (Want ("textures/a.tga", 10, 1) == CLF_HAVE);
	tie_fails = true;
	TEST_CHECK (!CL_FilesApply (0));						// no memory for the ties: nothing is tied
	TEST_CHECK (num_tied == 0);
}

static void test_redownload (void)
{
	cl_fileentry_t	e;
	byte			buf[2];
	int				from;

	Start ();
	CL_FilesEnd ();
	TEST_CHECK (CL_FilesRedownload (NULL) == -1);			// protocol 32's redownload
	CL_FilesLevel (1);
	stored[num_stored++] = 1;
	Install ("sound/a.wav", 10, 3);
	TEST_CHECK (Want ("textures/a.tga", 10, 1) == CLF_HAVE);
	TEST_CHECK (Want ("sound/a.wav", 10, 3) == CLF_HAVE);
	e = Entry ("maps/a.bsp", 2, 2);
	TEST_CHECK (CL_FileWant (&e, 8, &from) == CLF_FETCH);
	buf[0] = Content (2, 0);
	buf[1] = Content (2, 1);
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 2) && CL_FileDone (e.entry));
	CL_FilesApply (0);
	TEST_CHECK (num_tied == 2);
	TEST_CHECK (CL_FilesRedownload ("sound/a.wav") == 0);	// installed: nothing is removed, and the connection stays
	TEST_CHECK (Installed ("sound/a.wav") != NULL);
	TEST_CHECK (num_tied == 2);
	TEST_CHECK (CL_FilesRedownload ("MAPS/A.BSP") == 1);
	TEST_CHECK (num_tied == 0);							// untied first
	TEST_CHECK (!Stored (2) && Stored (1));
	TEST_CHECK (CL_FilesRedownload (NULL) == 2);			// (the map's copy is gone already)
	TEST_CHECK (!Stored (1));
}

// ---- the rule for new models over protocol 32 ----

static void test_new_model_p32 (void)
{
	Start ();
	TEST_CHECK (CL_NewModelWanted ("models/a/b.glb", false));		// a new model
	TEST_CHECK (CL_NewModelWanted ("models/a/b.md3", false));
	TEST_CHECK (CL_NewModelWanted ("models/a/b.frames", false));
	TEST_CHECK (CL_NewModelWanted ("models/a/b.eject", false));
	Install ("models/a/b.mdx", 100, 1);
	TEST_CHECK (!CL_NewModelWanted ("models/a/b.glb", false));
	TEST_CHECK (!CL_NewModelWanted ("models/a/b.frames", false));
	num_installed = 0;
	Install ("models/a/b.md2", 100, 1);
	TEST_CHECK (!CL_NewModelWanted ("models/a/b.md3", false));
	num_installed = 0;
	Cvar_Get ("r_gltf", "1", 0)->value = 0;
	TEST_CHECK (!CL_NewModelWanted ("models/a/b.glb", false));
	TEST_CHECK (CL_NewModelWanted ("models/a/b.md3", false));
	Cvar_Get ("r_md3", "1", 0)->value = 0;
	TEST_CHECK (!CL_NewModelWanted ("models/a/b.md3", false));
	TEST_CHECK (!CL_NewModelWanted ("models/a/b.mdx", false));
	TEST_CHECK (!CL_NewModelWanted ("models/a/b.tga", false));
}

// ---- the console's line ----

static void test_download_line (void)
{
	cl_fileentry_t	e;
	char			text[MAX_QPATH + 64];
	byte			buf[1024] = { 0 };
	int				from, i;

	Start ();
	TEST_CHECK (!CL_DownloadLine (text, sizeof(text)));
	e = Entry ("maps/a.bsp", 4096, 1);
	TEST_CHECK (CL_FileWant (&e, 9, &from) == CLF_FETCH);
	for (i = 0; i < 1024; i++)
		buf[i] = Content (1, i);
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 1024));
	TEST_CHECK (CL_DownloadLine (text, sizeof(text)));
	TEST_CHECK (!strcmp (text, "maps/a.bsp: 1k / 4k (25%)"));
	TEST_MSG ("%s", text);
	cls.download = stdout;		// (only looked at for NULL)
	strcpy (cls.downloadname, "maps/kpdm1.bsp");
	cls.downloadpercent = 30;
	have_kb = 3;
	total_kb = 10;
	TEST_CHECK (CL_DownloadLine (text, sizeof(text)));
	TEST_CHECK (!strcmp (text, "maps/kpdm1.bsp: 3k / 10k (30%)"));
	TEST_MSG ("%s", text);
}

// ---- the log ----

static void test_files_event (void)
{
	Start ();
	kplog_max[LA_NET] = LL_INFO;
	stored[num_stored++] = 1;
	TEST_CHECK (Want ("textures/a.tga", 10, 1) == CLF_HAVE);
	TEST_CHECK (Want ("a.dll", 10, 2) == CLF_SKIP);
	CL_FilesApply (0);
	TEST_CHECK (strstr (fake_log, "kpnp.files serial=1 entries=2 held_store=1 held_installed=0 fetched=0 "
		"fetched_bytes=0 resumed=0 skipped=1 failed=0 answers_waited=0") != NULL);
	TEST_MSG ("%s", fake_log);
	kplog_max[LA_NET] = 0;
}

TEST_LIST = {
	{ "want_types", test_want_types },
	{ "want_new_model", test_want_new_model },
	{ "new_model_order", test_new_model_order },
	{ "want_held", test_want_held },
	{ "total", test_total },
	{ "resume_from", test_resume_from },
	{ "whole_partial", test_whole_partial },
	{ "data_offset", test_data_offset },
	{ "data_write_fails", test_data_write_fails },
	{ "failed_drops", test_failed_drops },
	{ "level_ends", test_level_ends },
	{ "redownload", test_redownload },
	{ "new_model_p32", test_new_model_p32 },
	{ "download_line", test_download_line },
	{ "files_event", test_files_event },
	{ NULL, NULL }
};
