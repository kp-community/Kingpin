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
// installed files the search finds (name, length, content), and a real game folder for each case in the test's folder
// (clfiles.tmp/<case>), where the partial files and the files fetched are written, so that writes and reads go through a
// FILE; the search finds a file there too. A content's hash is its id in the first byte; its bytes are Content (id,
// offset), which the fake check of a file on disk compares.
//
// Partitions (what, partition, representative input, case):
//
//   answer order  a length below 0                       skipped                                   want_types
//                 a type the game does not download     skipped (.dll, .props, .gltf)             want_types
//                 a file under players/                  skipped, any case                         want_types
//                 a PAK file                             skipped (x.pak)                           want_types
//                 a path the list holds, any case        skipped                                   want_types
//                 no KPNP level's list current           skipped                                   want_types
//   new model     no original listed or installed        fetched (.glb, its .frames and .eject)     want_new_model
//                 a file beside no model                 skipped                                   want_new_model
//                 beside a new model the player has      fetched                                   want_new_model
//                 an original installed                  skipped: never a replacement              want_new_model
//                 an original in the list                skipped: the original only                want_new_model
//                 its format's setting off               skipped                                   want_new_model
//                 listed before its original             fetched, not kept: only the original      new_model_order
//                 beside a model whose fetch failed      fetched, not kept                         new_model_lost
//   held          the installed file is the same         held                                      want_held
//                 a file of that name with other bytes   skipped, kept: no line                    want_held
//                 ... or another length                  skipped, kept                             want_held
//                 ... and the level needs it             skipped, the redownload line, named       want_held
//                 ... needed, the server does not send it skipped, no line, not named              want_held
//                 not sent by the server                 skipped                                   want_held
//   total         over 1 GiB from one address            skipped                                   total
//                 another address                        its own total                             total
//                 a reconnect to the same address        the total kept                            total
//   resume        a partial file of 10 bytes             fetch from 10; given back 4, 4, 2, then 0 resume_from
//                 its bytes cannot be read               dropped, then 0: the fetch starts at 0    resume_from
//                 as long as the entry, right bytes      held, under its name                      whole_partial
//                 as long as the entry, wrong bytes      fetched from 0                            whole_partial
//                 longer than the entry                  removed: fetched from 0                   whole_partial
//                 a length of 0, no partial file         fetched; its DONE: kept                   zero_length
//                 a length of 0, an empty partial        held, under its name                      zero_length
//   data          at the bytes held / elsewhere          written / refused                         data_offset
//                 answered "fetch" from 0                no partial file until the first bytes     data_offset
//                 a DONE                                 under its name, nothing pending           data_offset
//                 the next connection                    held: nothing fetched                     data_offset
//                 what is written                        only the game folder in play              data_offset
//                 a write that fails                     refused, partial file dropped, the line   data_write_fails
//                                                        printed; DONE fails only a needed entry
//   commit        a file of that name appeared           not kept, the partial file removed        commit_refused
//                 other bytes on disk                    not kept; a needed one fails the level    commit_refused
//                 a file there the search does not see   not kept: the rename never replaces it    commit_blind
//   failed        a FAILED                               partial file dropped, the line printed    failed_drops
//   level         a new LEVEL                            answers and fetches end                   level_ends
//   differs       the map the level needs                named for redownload, the line printed    file_differs
//   line          a KPNP fetch running                   "file: Nk / Mk (P%)"                      download_line
//   protocol 32   a new model format, no original        wanted                                    new_model_p32
//                 an .mdx or .md2 original installed     not wanted; nor with the format off       new_model_p32
//   log           the level loads                        one kpnp.files event                      files_event
//   module        its store path, no file there          fetched; kept although the search finds    code_entry
//                                                        a copy outside the game folder
//                 the next level                         held: read from the game folder           code_entry
//                 a file there with other bytes          skipped, kept                             code_entry
//                 a file there over the size limit       skipped, kept: never fetched over it      code_entry
//                 another path, or over the size limit   skipped                                   code_entry
//                 marked needed, its bytes wrong         not kept; never fails the level           code_entry
//                 a .wasm entry not marked (another      skipped: not a type the game downloads    code_entry
//                 hash than the level's)
#include <stdio.h>
#include <sys/types.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

#include "acutest.h"
#include "../../client/client.h"
#include "../../client/cl_files.h"
#include "../../qcommon/movecode.h"
#include "../../qcommon/kpmovecode.h"
#include "fakes.h"

// what cl_files.c reads and writes of the client
client_static_t	cls;
char			cl_redl_map[MAX_QPATH];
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

static installed_t	installed[MAX_FAKE];	// the files the search finds, besides those in the game folder
static int			num_installed;
static char			game[MAX_OSPATH];		// the game folder in play: the case's
static int			num_made;				// the files the unit wrote or renamed to
static qboolean		outside;				// the unit wrote or removed a file outside the game folder
static qboolean		part_read_only;			// a partial file opened to append cannot be written
static qboolean		part_unreadable;		// a partial file cannot be read
static qboolean		search_blind;			// the search does not see the game folder (a link, a file it cannot open)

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

// a file the unit writes or removes: whether it is in the game folder
static void Touched (const char *path)
{
	if (strncmp (path, game, strlen (game)) || path[strlen (game)] != '/')
		outside = true;
}

// a file the unit writes: counted
static void Made (const char *path)
{
	Touched (path);
	num_made++;
}

char *FS_Gamedir (void)
{
	return game;
}

static qboolean IsPart (const char *path)
{
	size_t	n = strlen (path);

	return n > 4 && !strcmp (path + n - 4, ".tmp");
}

FILE *FS_fopen (const char *path, const char *mode)
{
	if (mode[0] != 'r')
		Made (path);
	if (IsPart (path) && mode[0] == 'r' && part_unreadable)
		return NULL;
	return fopen (path, IsPart (path) && mode[0] == 'a' && part_read_only ? "rb" : mode);
}

// as the engine's: never replaces a file
int FS_rename (const char *from, const char *to)
{
	FILE	*f = fopen (to, "rb");

	Made (to);
	if (f)
	{
		fclose (f);
		return -1;
	}
	return rename (from, to);
}

int FS_remove (const char *path)
{
	Touched (path);
	return remove (path);
}

void FS_CreatePath (char *path)
{
	char	*ofs;

	for (ofs = path + 1; *ofs; ofs++)
		if (*ofs == '/')
		{
			*ofs = 0;
#ifdef _WIN32
			_mkdir (path);
#else
			mkdir (path, 0777);
#endif
			*ofs = '/';
		}
}

int FS_filelength (FILE *f)
{
	long	pos = ftell (f), end;

	fseek (f, 0, SEEK_END);
	end = ftell (f);
	fseek (f, pos, SEEK_SET);
	return (int)end;
}

// the length of the file at path and the id its bytes are of (-1: bytes of no content); false: there is none
static qboolean DiskContent (const char *path, int *length, int *id)
{
	FILE	*f = fopen (path, "rb");
	int		c, i;

	if (!f)
		return false;
	*length = 0;
	*id = 0;
	for (i = 0; (c = fgetc (f)) != EOF; i++)
	{
		if (!i)
			*id = (c * 183) & 255;		// (183 * 7 is 1 modulo 256)
		if (*id >= 0 && c != Content (*id, i))
			*id = -1;
	}
	*length = i;
	fclose (f);
	return true;
}

// the file the search finds by name: an installed one, else one in the game folder
static qboolean Found (const char *name, int *length, int *id)
{
	char	path[MAX_OSPATH * 2];
	int		i;

	for (i = 0; i < num_installed; i++)
		if (!Q_stricmp ((char *)installed[i].name, (char *)name))
		{
			*length = installed[i].length;
			*id = installed[i].id;
			return true;
		}
	snprintf (path, sizeof(path), "%s/%s", game, name);
	return !search_blind && DiskContent (path, length, id);
}

static void Install (const char *name, int length, int id)
{
	installed[num_installed].name = name;
	installed[num_installed].length = length;
	installed[num_installed].id = id;
	num_installed++;
}

// the id of the content in the game folder under name; -1: other bytes, -2: no file
static int OnDisk (const char *name)
{
	char	path[MAX_OSPATH * 2];
	int		length, id;

	snprintf (path, sizeof(path), "%s/%s", game, name);
	return DiskContent (path, &length, &id) ? id : -2;
}

// a partial file of name with id's first n bytes, the last one wrong when bad
static void MakePart (const char *name, int id, int n, qboolean bad)
{
	char	path[MAX_OSPATH * 2];
	FILE	*f;
	int		i;

	snprintf (path, sizeof(path), "%s/%s.tmp", game, name);
	FS_CreatePath (path);
	Made (path);
	f = fopen (path, "wb");
	TEST_CHECK (f != NULL);
	if (!f)
		return;
	for (i = 0; i < n; i++)
		fputc (bad && i == n - 1 ? Content (id, i) ^ 0xff : Content (id, i), f);
	fclose (f);
}

// the bytes of name's partial file; -1: there is none
static int PartLength (const char *name)
{
	char	path[MAX_OSPATH * 2];
	int		length, id;

	snprintf (path, sizeof(path), "%s/%s.tmp", game, name);
	return DiskContent (path, &length, &id) ? length : -1;
}

int FS_LoadFile (char *path, void **buffer)
{
	int		length, id;

	if (buffer)
		*buffer = NULL;
	return Found (path, &length, &id) ? length : -1;
}

int FS_FileGamedir (char *filename)
{
	int		length, id;

	return Found (filename, &length, &id) ? 0 : -1;
}

qboolean FS_FileHash (const char *name, int *length, fs_hash_t *hash)
{
	int		id;

	if (!Found (name, length, &id))
		return false;
	*hash = Hash (id < 0 ? 255 : id);
	return true;
}

// the SHA-256 of the file at path; false: there is none
static qboolean DiskSha (const char *path, byte hash[SHA256_BYTES])
{
	FILE		*f = fopen (path, "rb");
	sha256_t	c;
	int			b;

	if (!f)
		return false;
	SHA256_Init (&c);
	while ((b = fgetc (f)) != EOF)
	{
		byte	one = (byte)b;

		SHA256_Update (&c, &one, 1);
	}
	fclose (f);
	SHA256_Final (&c, hash);
	return true;
}

// a content's id in its hash's first byte, or (a movement module's) its SHA-256
qboolean FS_DiskFileIs (const char *path, int length, const fs_hash_t *hash)
{
	byte	sha[SHA256_BYTES];
	int		len, id;

	if (!DiskContent (path, &len, &id) || len != length)
		return false;
	return id == hash->b[0] || (DiskSha (path, sha) && !memcmp (sha, hash->b, SHA256_BYTES));
}

// the loose file in the game folder alone, at most max bytes
int FS_LoadGameFolderFile (const char *path, int max, void **buffer)
{
	char	name[MAX_OSPATH * 2];
	FILE	*f;
	int		length;

	*buffer = NULL;
	snprintf (name, sizeof(name), "%s/%s", game, path);
	f = fopen (name, "rb");
	if (!f)
		return -1;
	length = FS_filelength (f);
	if (length <= max)
		*buffer = malloc (length ? (size_t)length : 1);
	if (*buffer && (int)fread (*buffer, 1, (size_t)length, f) != length)
	{
		free (*buffer);
		*buffer = NULL;
	}
	fclose (f);
	return *buffer ? length : -1;
}

void FS_FreeFile (void *buffer)
{
	free (buffer);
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

// ---- the level ----

static unsigned	next_entry, level_serial;

// the names the cases write, and their partial files: removed from the case's folder before it runs
static const char *const	case_files[] = {
	"maps/a.bsp", "maps/b.bsp", "maps/c.bsp", "maps/d.bsp", "maps/e.bsp", "sound/a.wav", "sound/b.wav", "textures/a.tga",
	"textures/b.tga", "models/a/b.mdx", "models/h/x.glb", "models/h/x.frames", "models/h/x.mdx", "models/n/m.glb",
	"models/n/m.frames", "models/n/m.eject", "models/s/t.frames", "models/c/d.glb"
};

static void Start (const char *name)
{
	char	path[MAX_OSPATH * 2];
	int		i;

	CL_FilesEnd ();
	Fake_Reset ();
	snprintf (game, sizeof(game), "clfiles.tmp/%s", name);
	for (i = 0; i < (int)(sizeof(case_files) / sizeof(case_files[0])); i++)
	{
		snprintf (path, sizeof(path), "%s/%s", game, case_files[i]);
		remove (path);
		snprintf (path, sizeof(path), "%s/%s.tmp", game, case_files[i]);
		remove (path);
	}
	num_installed = num_made = 0;
	outside = part_read_only = part_unreadable = search_blind = false;
	cl_redl_map[0] = 0;
	memset (&cls, 0, sizeof(cls));
	Cvar_Get ("r_gltf", "1", 0)->value = 1;
	Cvar_Get ("r_md3", "1", 0)->value = 1;
	next_entry = 0;
	level_serial = 1;
	CL_FilesLevel (level_serial);
}

// a new level of the connection, or the next connection's first
static void NextLevel (void)
{
	next_entry = 0;
	CL_FilesLevel (++level_serial);
}

// an entry of the level's list: the next number, in-band, with id's content
static cl_fileentry_t Entry (const char *path, int length, int id)
{
	cl_fileentry_t	e;

	memset (&e, 0, sizeof(e));
	e.entry = next_entry++;
	e.serial = level_serial;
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

// the whole of content id's bytes for e, then its DONE
static qboolean FetchContent (const cl_fileentry_t *e, int id)
{
	byte	buf[64];
	int		i;

	for (i = 0; i < e->length && i < (int)sizeof(buf); i++)
		buf[i] = Content (id, i);
	return CL_FileData (e->entry, 0, buf, e->length) && CL_FileDone (e->entry);
}

// the whole of e's content, then its DONE
static qboolean Fetch (const cl_fileentry_t *e)
{
	return FetchContent (e, e->hash.b[0]);
}

// ---- the answers ----

static void test_want_types (void)
{
	cl_fileentry_t	e;
	int				from = 5;

	Start ("want_types");
	e = Entry ("maps/a.bsp", -1, 1);
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_SKIP);
	TEST_CHECK (from == 0);
	TEST_CHECK (Want ("a.dll", 10, 2) == CLF_SKIP);
	TEST_CHECK (Want ("models/a/b.props", 10, 3) == CLF_SKIP);
	TEST_CHECK (Want ("models/a/b.gltf", 10, 4) == CLF_SKIP);
	TEST_CHECK (Want ("players/male/tris.mdx", 10, 5) == CLF_SKIP);
	TEST_CHECK (Want ("Players/male/a.tga", 10, 6) == CLF_SKIP);
	TEST_CHECK (Want ("x.pak", 10, 8) == CLF_SKIP);
	TEST_CHECK (!CL_FilesPending ());
	TEST_CHECK (Want ("sound/a.wav", 10, 9) == CLF_FETCH);
	TEST_CHECK (Want ("SOUND/A.WAV", 10, 10) == CLF_SKIP);		// the list holds the path: one partial file each
	TEST_CHECK (Want ("sound/a.wav", 10, 9) == CLF_SKIP);
	CL_FilesEnd ();
	TEST_CHECK (Want ("maps/a.bsp", 10, 7) == CLF_SKIP);
	TEST_CHECK (PartLength ("maps/a.bsp") == -1);
}

static void test_want_new_model (void)
{
	Start ("want_new_model");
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

// a list that names a new model format before its original: the answer cannot see the original yet, but its fetch is not
// kept
static void test_new_model_order (void)
{
	cl_fileentry_t	glb, frames, mdx;
	int				from;

	Start ("new_model_order");
	glb = Entry ("models/h/x.glb", 4, 1);
	frames = Entry ("models/h/x.frames", 4, 3);
	mdx = Entry ("models/h/x.mdx", 4, 2);
	TEST_CHECK (CL_FileWant (&glb, 1, &from) == CLF_FETCH);		// no original listed yet
	TEST_CHECK (CL_FileWant (&frames, 1, &from) == CLF_FETCH);
	TEST_CHECK (CL_FileWant (&mdx, 1, &from) == CLF_FETCH);
	TEST_CHECK (Fetch (&glb) && Fetch (&frames) && Fetch (&mdx));	// none needed: the level goes on
	TEST_CHECK (OnDisk ("models/h/x.mdx") == 2);						// the original only
	TEST_CHECK (OnDisk ("models/h/x.glb") == -2 && PartLength ("models/h/x.glb") == -1);
	TEST_CHECK (OnDisk ("models/h/x.frames") == -2 && PartLength ("models/h/x.frames") == -1);
	TEST_CHECK (strstr (fake_log, "Download of models/h/x.glb failed: it is not a new model's") != NULL);
	TEST_MSG ("%s", fake_log);
	TEST_CHECK (!outside);
}

// a file beside a new model whose own fetch failed: there is no model for it to be beside
static void test_new_model_lost (void)
{
	cl_fileentry_t	glb, frames;
	int				from;

	Start ("new_model_lost");
	glb = Entry ("models/n/m.glb", 4, 1);
	frames = Entry ("models/n/m.frames", 4, 3);
	TEST_CHECK (CL_FileWant (&glb, 1, &from) == CLF_FETCH);
	TEST_CHECK (CL_FileWant (&frames, 1, &from) == CLF_FETCH);
	CL_FileFailed (glb.entry, "the server cannot send it");
	TEST_CHECK (Fetch (&frames));
	TEST_CHECK (OnDisk ("models/n/m.frames") == -2 && PartLength ("models/n/m.frames") == -1);
	TEST_CHECK (strstr (fake_log, "Download of models/n/m.frames failed: it is not a new model's") != NULL);
	TEST_MSG ("%s", fake_log);
	TEST_CHECK (!outside);
}

static void test_want_held (void)
{
	cl_fileentry_t	e;
	int				from;

	Start ("want_held");
	Install ("sound/a.wav", 20, 2);
	Install ("sound/b.wav", 20, 9);
	Install ("maps/a.bsp", 30, 5);
	TEST_CHECK (Want ("SOUND/A.wav", 20, 2) == CLF_HAVE);		// the installed file
	TEST_CHECK (Want ("sound/b.wav", 20, 3) == CLF_SKIP);		// an installed file that differs: the player's, kept
	TEST_CHECK (Want ("sound/a.wav", 21, 2) == CLF_SKIP);		// ... in its length
	TEST_CHECK (!cl_redl_map[0] && !strstr (fake_log, "differs"));
	e = Entry ("maps/a.bsp", 30, 6);
	e.needed = true;
	e.in_band = false;			// a demo's entry, or one a server with downloads off lists: redownload cannot fetch it
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_SKIP);
	TEST_CHECK (!cl_redl_map[0] && !strstr (fake_log, "differs"));
	e = Entry ("maps/a.bsp", 30, 6);
	e.needed = true;
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_SKIP);		// needed: the library ends the connection
	TEST_CHECK (!strcmp (cl_redl_map, "maps/a.bsp"));
	TEST_CHECK (strstr (fake_log, "Local maps/a.bsp differs from the server's: redownload") != NULL);
	TEST_MSG ("%s", fake_log);
	e = Entry ("textures/b.tga", 10, 4);
	e.in_band = false;
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_SKIP);
	TEST_CHECK (!CL_FilesPending ());
	TEST_CHECK (num_made == 0);								// nothing written
}

static void test_total (void)
{
	cl_fileentry_t	e;
	int				from;
	const int		big = 600 * 1024 * 1024;

	Start ("total");
	e = Entry ("maps/a.bsp", big, 1);
	TEST_CHECK (CL_FileWant (&e, 0x0a000001, &from) == CLF_FETCH);
	e = Entry ("maps/b.bsp", big, 2);
	TEST_CHECK (CL_FileWant (&e, 0x0a000001, &from) == CLF_SKIP);		// over 1 GiB from that address
	e = Entry ("maps/c.bsp", big, 3);
	TEST_CHECK (CL_FileWant (&e, 0x0a000002, &from) == CLF_FETCH);	// another address
	e = Entry ("maps/d.bsp", 424 * 1024 * 1024, 4);
	TEST_CHECK (CL_FileWant (&e, 0x0a000001, &from) == CLF_FETCH);	// up to 1 GiB exactly
	CL_FilesEnd ();
	NextLevel ();		// a reconnect
	e = Entry ("maps/e.bsp", 1024 * 1024, 5);
	TEST_CHECK (CL_FileWant (&e, 0x0a000001, &from) == CLF_SKIP);
	e = Entry ("maps/e.bsp", 1024 * 1024, 5);
	TEST_CHECK (CL_FileWant (&e, 0x0a000003, &from) == CLF_FETCH);
	TEST_CHECK (num_made == 0);										// no partial file before the first bytes
}

// ---- partial files ----

static void test_resume_from (void)
{
	cl_fileentry_t	e;
	byte			buf[4];
	unsigned		entry;
	int				from, offset, i;

	Start ("resume_from");
	MakePart ("maps/a.bsp", 1, 10, false);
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
	TEST_CHECK (OnDisk ("maps/a.bsp") == 1 && PartLength ("maps/a.bsp") == -1);
	TEST_CHECK (!outside);

	Start ("resume_from");
	MakePart ("maps/b.bsp", 2, 10, false);
	e = Entry ("maps/b.bsp", 30, 2);
	TEST_CHECK (CL_FileWant (&e, 2, &from) == CLF_FETCH && from == 10);
	part_unreadable = true;
	TEST_CHECK (CL_FileResumeBytes (&entry, &offset, buf, 4) == 0);
	part_unreadable = false;
	TEST_CHECK (PartLength ("maps/b.bsp") == -1);
	buf[0] = Content (2, 0);
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 1));		// fetched from 0
	TEST_CHECK (!outside);
}

static void test_whole_partial (void)
{
	cl_fileentry_t	e;
	int				from;

	Start ("whole_partial");
	MakePart ("maps/a.bsp", 1, 10, false);
	e = Entry ("maps/a.bsp", 10, 1);
	TEST_CHECK (CL_FileWant (&e, 3, &from) == CLF_HAVE);
	TEST_CHECK (OnDisk ("maps/a.bsp") == 1 && PartLength ("maps/a.bsp") == -1);
	TEST_CHECK (!CL_FilesPending ());
	MakePart ("maps/b.bsp", 2, 10, true);
	e = Entry ("maps/b.bsp", 10, 2);
	TEST_CHECK (CL_FileWant (&e, 3, &from) == CLF_FETCH);
	TEST_CHECK (from == 0 && OnDisk ("maps/b.bsp") == -2 && PartLength ("maps/b.bsp") == -1);
	MakePart ("maps/c.bsp", 3, 12, false);
	e = Entry ("maps/c.bsp", 10, 3);
	TEST_CHECK (CL_FileWant (&e, 3, &from) == CLF_FETCH);
	TEST_CHECK (from == 0 && PartLength ("maps/c.bsp") == -1);	// (made again with the first bytes)
	TEST_CHECK (!outside);
}

static void test_zero_length (void)
{
	cl_fileentry_t	e;
	int				from;

	Start ("zero_length");
	e = Entry ("textures/a.tga", 0, 0);
	TEST_CHECK (CL_FileWant (&e, 3, &from) == CLF_FETCH && from == 0);
	TEST_CHECK (CL_FileDone (e.entry));
	TEST_CHECK (OnDisk ("textures/a.tga") == 0 && PartLength ("textures/a.tga") == -1);
	TEST_CHECK (!CL_FilesPending ());
	MakePart ("textures/b.tga", 0, 0, false);
	e = Entry ("textures/b.tga", 0, 0);
	TEST_CHECK (CL_FileWant (&e, 3, &from) == CLF_HAVE);
	TEST_CHECK (OnDisk ("textures/b.tga") == 0 && PartLength ("textures/b.tga") == -1);
	TEST_CHECK (!outside);
}

// ---- the fetch's bytes ----

static void test_data_offset (void)
{
	cl_fileentry_t	e;
	byte			buf[8];
	int				from, i;

	Start ("data_offset");
	e = Entry ("models/a/b.mdx", 8, 1);
	TEST_CHECK (CL_FileWant (&e, 4, &from) == CLF_FETCH);
	TEST_CHECK (CL_FilesPending ());
	TEST_CHECK (PartLength ("models/a/b.mdx") == -1);		// no partial file until the first bytes
	for (i = 0; i < 8; i++)
		buf[i] = Content (1, i);
	TEST_CHECK (!CL_FileData (e.entry, 2, buf + 2, 2));		// not at the bytes held
	TEST_CHECK (!CL_FileData (e.entry + 1, 0, buf, 2));		// not an entry being fetched
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 4));
	TEST_CHECK (PartLength ("models/a/b.mdx") >= 0);			// (its bytes may wait in the stream)
	TEST_CHECK (!CL_FileData (e.entry, 0, buf, 4));
	TEST_CHECK (CL_FileData (e.entry, 4, buf + 4, 4));
	TEST_CHECK (OnDisk ("models/a/b.mdx") == -2);			// not under its name before its DONE
	TEST_CHECK (CL_FileDone (e.entry));
	TEST_CHECK (!CL_FilesPending ());
	TEST_CHECK (OnDisk ("models/a/b.mdx") == 1 && PartLength ("models/a/b.mdx") == -1);
	TEST_CHECK (CL_FileDone (e.entry));						// ended already: nothing to keep
	TEST_CHECK (!outside);									// only the game folder in play is written

	CL_FilesEnd ();
	NextLevel ();			// the next connection: held, nothing fetched
	TEST_CHECK (Want ("models/a/b.mdx", 8, 1) == CLF_HAVE);
	TEST_CHECK (!CL_FilesPending ());
}

static void test_data_write_fails (void)
{
	cl_fileentry_t	e;
	byte			buf[4] = { 0 };
	int				from;

	Start ("data_write_fails");
	e = Entry ("maps/a.bsp", 4, 1);
	TEST_CHECK (CL_FileWant (&e, 5, &from) == CLF_FETCH);
	part_read_only = true;
	TEST_CHECK (!CL_FileData (e.entry, 0, buf, 4));
	TEST_CHECK (PartLength ("maps/a.bsp") == -1);
	part_read_only = false;
	TEST_CHECK (!CL_FileData (e.entry, 0, buf, 4));		// the rest is not written
	TEST_CHECK (CL_FileDone (e.entry));					// not needed: the level goes on without it
	TEST_CHECK (OnDisk ("maps/a.bsp") == -2);
	TEST_CHECK (!CL_FilesPending ());
	TEST_CHECK (strstr (fake_log, "Download of maps/a.bsp failed: it could not be written") != NULL);
	TEST_MSG ("%s", fake_log);

	e = Entry ("maps/b.bsp", 4, 2);
	e.needed = true;
	TEST_CHECK (CL_FileWant (&e, 5, &from) == CLF_FETCH);
	part_read_only = true;
	TEST_CHECK (!CL_FileData (e.entry, 0, buf, 4));
	part_read_only = false;
	TEST_CHECK (!CL_FileDone (e.entry));					// needed: the level cannot be loaded
	TEST_CHECK (OnDisk ("maps/b.bsp") == -2);
	TEST_CHECK (!outside);
}

// a file of the entry's name the search finds by the fetch's end (in a pak, the base folder or the game folder): the fetch
// never takes its place
static void test_commit_refused (void)
{
	cl_fileentry_t	e;
	byte			buf[4];
	int				from, i;

	Start ("commit_refused");
	e = Entry ("sound/a.wav", 4, 1);
	TEST_CHECK (CL_FileWant (&e, 6, &from) == CLF_FETCH);
	for (i = 0; i < 4; i++)
		buf[i] = Content (1, i);
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 4));
	Install ("sound/a.wav", 9, 7);
	TEST_CHECK (CL_FileDone (e.entry));					// not needed: the level goes on
	TEST_CHECK (PartLength ("sound/a.wav") == -1 && OnDisk ("sound/a.wav") == -2);
	TEST_CHECK (strstr (fake_log, "Download of sound/a.wav failed: a file of that name is there now") != NULL);
	TEST_MSG ("%s", fake_log);

	// bytes on disk that are not the entry's
	e = Entry ("maps/a.bsp", 4, 2);
	e.needed = true;
	TEST_CHECK (CL_FileWant (&e, 6, &from) == CLF_FETCH);
	buf[3] ^= 0xff;
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 4));
	TEST_CHECK (!CL_FileDone (e.entry));					// needed: the level cannot be loaded
	TEST_CHECK (PartLength ("maps/a.bsp") == -1 && OnDisk ("maps/a.bsp") == -2);
	TEST_CHECK (strstr (fake_log, "Download of maps/a.bsp failed: its bytes on disk are not the server's") != NULL);
	TEST_CHECK (!outside);
}

// a file of the entry's name in the game folder that the search does not see: the player's bytes stay
static void test_commit_blind (void)
{
	cl_fileentry_t	e;
	byte			buf[4];
	char			path[MAX_OSPATH * 2];
	FILE			*f;
	int				from, i;

	Start ("commit_blind");
	search_blind = true;
	e = Entry ("sound/b.wav", 4, 1);
	TEST_CHECK (CL_FileWant (&e, 6, &from) == CLF_FETCH);
	for (i = 0; i < 4; i++)
		buf[i] = Content (1, i);
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 4));
	snprintf (path, sizeof(path), "%s/sound/b.wav", game);
	f = fopen (path, "wb");
	TEST_ASSERT (f != NULL);
	for (i = 0; i < 9; i++)
		fputc (Content (7, i), f);
	fclose (f);
	TEST_CHECK (CL_FileDone (e.entry));					// not needed: the level goes on
	search_blind = false;
	TEST_CHECK (OnDisk ("sound/b.wav") == 7 && PartLength ("sound/b.wav") == -1);
	TEST_CHECK (strstr (fake_log, "Download of sound/b.wav failed: it could not be written") != NULL);
	TEST_MSG ("%s", fake_log);
	TEST_CHECK (!outside);
}

static void test_failed_drops (void)
{
	cl_fileentry_t	e;
	byte			buf[2];
	int				from;

	Start ("failed_drops");
	e = Entry ("maps/a.bsp", 4, 1);
	TEST_CHECK (CL_FileWant (&e, 6, &from) == CLF_FETCH);
	buf[0] = Content (1, 0);
	buf[1] = Content (1, 1);
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 2));
	CL_FileFailed (e.entry, "the server cannot send it");
	TEST_CHECK (PartLength ("maps/a.bsp") == -1);
	TEST_CHECK (!CL_FilesPending ());
	TEST_CHECK (strstr (fake_log, "Download of maps/a.bsp failed: the server cannot send it") != NULL);
	TEST_MSG ("%s", fake_log);
	TEST_CHECK (!outside);
}

static void test_level_ends (void)
{
	cl_fileentry_t	e;
	byte			buf[2] = { 0 };
	int				from;

	Start ("level_ends");
	Install ("textures/a.tga", 10, 1);
	TEST_CHECK (Want ("textures/a.tga", 10, 1) == CLF_HAVE);
	e = Entry ("maps/a.bsp", 4, 2);
	TEST_CHECK (CL_FileWant (&e, 7, &from) == CLF_FETCH);
	buf[0] = Content (2, 0);
	TEST_CHECK (CL_FileData (e.entry, 0, buf, 1));
	CL_FilesLevel (2);
	TEST_CHECK (!CL_FilesPending ());
	TEST_CHECK (!CL_FileData (e.entry, 1, buf, 1));		// the fetch of the level before has ended
	TEST_CHECK (PartLength ("maps/a.bsp") == 1);		// and its partial file is kept
	TEST_CHECK (OnDisk ("maps/a.bsp") == -2);
	TEST_CHECK (CL_FileWant (&e, 7, &from) == CLF_SKIP);	// an entry of the level before
	TEST_CHECK (!outside);
}

static void test_file_differs (void)
{
	Start ("file_differs");
	CL_FileDiffers ("maps/kpdm1.bsp");
	TEST_CHECK (!strcmp (cl_redl_map, "maps/kpdm1.bsp"));
	TEST_CHECK (strstr (fake_log, "Local maps/kpdm1.bsp differs from the server's: redownload keeps yours as a backup "
		"and fetches the server's\n") != NULL);
	TEST_MSG ("%s", fake_log);
}

// ---- the rule for new models over protocol 32 ----

static void test_new_model_p32 (void)
{
	Start ("new_model_p32");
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

	Start ("download_line");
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
	cls.download = NULL;
}

// ---- the movement module ----

// a file of id's first length bytes in the game folder under name, the last byte wrong when bad
static void GameFile (const char *name, int id, int length, qboolean bad)
{
	char	path[MAX_OSPATH * 2];
	FILE	*f;
	int		i;

	snprintf (path, sizeof(path), "%s/%s", game, name);
	FS_CreatePath (path);
	f = fopen (path, "wb");
	TEST_CHECK (f != NULL);
	if (!f)
		return;
	for (i = 0; i < length; i++)
		fputc (bad && i == length - 1 ? Content (id, i) ^ 0xff : Content (id, i), f);
	fclose (f);
}

// the level's movement module of id's first length bytes (at most 64): its SHA-256, under the path it names
static cl_fileentry_t CodeEntry (int id, int length)
{
	cl_fileentry_t	e = Entry ("", length, id);
	char			path[MAX_OSPATH * 2];
	byte			data[64];
	sha256_t		c;
	int				i;

	for (i = 0; i < length; i++)
		data[i] = Content (id, i);
	SHA256_Init (&c);
	SHA256_Update (&c, data, (size_t)length);
	SHA256_Final (&c, e.hash.b);
	Movecode_StorePath (e.hash.b, e.path, sizeof(e.path));
	e.code = true;
	snprintf (path, sizeof(path), "%s/%s", game, e.path);		// (the case's folder holds none of it yet)
	remove (path);
	snprintf (path, sizeof(path), "%s/%s.tmp", game, e.path);
	remove (path);
	return e;
}

static void test_code_entry (void)
{
	cl_fileentry_t	e, other;
	int				from;

	Start ("code_entry");
	e = CodeEntry (1, 20);
	Install (e.path, 20, 1);								// a copy outside the game folder: not held
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_FETCH && from == 0);
	TEST_CHECK (FetchContent (&e, 1));
	TEST_CHECK (OnDisk (e.path) == 1 && PartLength (e.path) == -1);	// kept: the search's copy does not stop it
	TEST_CHECK (!CL_FilesPending ());

	NextLevel ();
	e.entry = next_entry++;
	e.serial = level_serial;
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_HAVE);		// read from the game folder
	num_installed = 0;

	e = CodeEntry (2, 20);
	GameFile (e.path, 2, 20, true);
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_SKIP);		// another file of that name: the player's
	TEST_CHECK (OnDisk (e.path) == -1 && PartLength (e.path) == -1);

	e = CodeEntry (3, 20);
	GameFile (e.path, 3, KPM_MAX_FILE + 1, false);
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_SKIP);		// over the limit there: never fetched over it
	TEST_CHECK (PartLength (e.path) == -1);

	e = CodeEntry (4, 20);
	snprintf (e.path, sizeof(e.path), "kpmove/4.wasm");
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_SKIP);		// not its store path
	e = CodeEntry (4, 20);
	e.length = KPM_MAX_FILE + 1;
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_SKIP);		// over the size limit
	TEST_CHECK (strstr (fake_log, "the movement module's entry kpmove/4.wasm is skipped") != NULL);
	TEST_MSG ("%s", fake_log);

	e = CodeEntry (5, 20);
	e.needed = true;
	TEST_CHECK (CL_FileWant (&e, 1, &from) == CLF_FETCH);
	TEST_CHECK (FetchContent (&e, 7));							// bytes that are not the server's: never fail the level
	TEST_CHECK (OnDisk (e.path) == -2 && PartLength (e.path) == -1);
	TEST_CHECK (strstr (fake_log, "its bytes on disk are not the server's") != NULL);

	other = CodeEntry (6, 20);
	other.code = false;											// another hash than the level's: not marked
	TEST_CHECK (CL_FileWant (&other, 1, &from) == CLF_SKIP);
	TEST_CHECK (!CL_FilesPending ());
	TEST_CHECK (!outside);
}

// ---- the log ----

static void test_files_event (void)
{
	Start ("files_event");
	kplog_max[LA_NET] = LL_INFO;
	Install ("textures/a.tga", 10, 1);
	TEST_CHECK (Want ("textures/a.tga", 10, 1) == CLF_HAVE);
	TEST_CHECK (Want ("a.dll", 10, 2) == CLF_SKIP);
	CL_FilesLog (0);
	TEST_CHECK (strstr (fake_log, "kpnp.files serial=1 entries=2 held_installed=1 fetched=0 "
		"fetched_bytes=0 resumed=0 skipped=1 failed=0 answers_waited=0") != NULL);
	TEST_MSG ("%s", fake_log);
	kplog_max[LA_NET] = 0;
}

TEST_LIST = {
	{ "want_types", test_want_types },
	{ "want_new_model", test_want_new_model },
	{ "new_model_order", test_new_model_order },
	{ "new_model_lost", test_new_model_lost },
	{ "want_held", test_want_held },
	{ "total", test_total },
	{ "resume_from", test_resume_from },
	{ "whole_partial", test_whole_partial },
	{ "zero_length", test_zero_length },
	{ "data_offset", test_data_offset },
	{ "data_write_fails", test_data_write_fails },
	{ "commit_refused", test_commit_refused },
	{ "commit_blind", test_commit_blind },
	{ "failed_drops", test_failed_drops },
	{ "level_ends", test_level_ends },
	{ "file_differs", test_file_differs },
	{ "new_model_p32", test_new_model_p32 },
	{ "download_line", test_download_line },
	{ "files_event", test_files_event },
	{ "code_entry", test_code_entry },
	{ NULL, NULL }
};
