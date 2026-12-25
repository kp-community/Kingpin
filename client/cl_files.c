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
cl_files.c: the client's side of a level's files (see cl_files.h). Over KPNP each entry of the level's list is answered
in the order the server lists it: skipped (a type or folder the client does not take, a path the list named already, a
new model format beside a model the player or the list has, a file of that name the player has with other content, too
much from one server), held (the file the search finds is the entry's), or fetched into the game folder in play, from
the bytes an earlier fetch left in its partial file (<path>.tmp). The library fetches the entries in the order they were
answered, one at a time, so the fetch running is the first entry answered "fetch" that has not ended. A fetch that ends
takes its name when its bytes on disk are the entry's and no file of that name has appeared since, and stays there as a
file of the player's, as protocol 32's downloads do.
*/
#include "client.h"
#include "cl_files.h"
#include "../qcommon/dlnames.h"
#include "../qcommon/movecode.h"
#include "../qcommon/kpmovecode.h"

#define	CLF_TOTAL_MAX	((int64_t)1 << 30)	// the bytes one server address may make the client fetch while the program runs

typedef enum
{
	CLF_INSTALLED,		// held: the installed file is the entry's
	CLF_FETCHING,		// answered "fetch": queued or running
	CLF_FETCHED,		// fetched into the game folder
	CLF_LOST			// the fetch failed
} clf_state_t;

// an entry the client holds or fetches, in the order answered (by entry number)
typedef struct
{
	char		path[MAX_QPATH];
	fs_hash_t	hash;
	int			length;
	unsigned	entry;
	int			from;		// the bytes of its partial file when it was answered (a resume)
	int			held;		// the bytes of its partial file now
	int			given;		// of from, the bytes given back for the resume's check
	qboolean	bad;		// a write failed: the fetch is not kept
	qboolean	needed;		// the level cannot be played without it
	qboolean	code;		// the level's movement module (CLF_CodeWant)
	clf_state_t	state;
} clf_entry_t;

// what one server address has made the client fetch
typedef struct
{
	unsigned	address;
	int64_t		bytes;
} clf_total_t;

static struct
{
	qboolean	current;	// a KPNP level's list is current: from its LEVEL to the next or to the end of the connection
	unsigned	serial;
	clf_entry_t	*list;
	int			count, size;
	int			next;		// no entry before this one is being fetched
	int			pending;	// fetches queued or running
	FILE		*part;		// the partial file being written, of list[open]
	int			open;
	int			start;		// Sys_Milliseconds at the level's LEVEL

	// the level's kpnp.files event
	int			entries, held_installed, fetched, resumed, skipped, failed;
	int64_t		fetched_bytes;
} clf;

static clf_total_t	*clf_totals;		// kept while the program runs: a reconnect does not start a server's total again
static int			clf_num_totals;

/*
==============================================================================

THE LEVEL'S ENTRIES

==============================================================================
*/

// a new entry at the end of the list; NULL when there is no memory for it
static clf_entry_t *CLF_Add (const cl_fileentry_t *e, clf_state_t state)
{
	clf_entry_t	*f;
	int			size;

	if (clf.count == clf.size)
	{
		size = clf.size ? clf.size * 2 : 64;
		f = realloc (clf.list, sizeof(*f) * (size_t)size);
		if (!f)
			return NULL;
		clf.list = f;
		clf.size = size;
	}
	f = &clf.list[clf.count++];
	memset (f, 0, sizeof(*f));
	memcpy (f->path, e->path, sizeof(f->path));
	f->hash = e->hash;
	f->length = e->length;
	f->entry = e->entry;
	f->needed = e->needed;
	f->code = e->code;
	f->state = state;
	return f;
}

// the entry of this number that is being fetched, or NULL
static clf_entry_t *CLF_Fetching (unsigned entry)
{
	int		lo = 0, hi = clf.count - 1, mid;

	while (lo <= hi)
	{
		mid = lo + (hi - lo) / 2;
		if (clf.list[mid].entry == entry)
			return clf.list[mid].state == CLF_FETCHING ? &clf.list[mid] : NULL;
		if (clf.list[mid].entry < entry)
			lo = mid + 1;
		else
			hi = mid - 1;
	}
	return NULL;
}

// the fetch running (or the next to run), or NULL
static clf_entry_t *CLF_Active (void)
{
	while (clf.next < clf.count && clf.list[clf.next].state != CLF_FETCHING)
		clf.next++;
	return clf.next < clf.count ? &clf.list[clf.next] : NULL;
}

// the level's list holds path, held or being fetched
static qboolean CLF_Listed (const char *path)
{
	int		i;

	for (i = clf.count - 1; i >= 0; i--)
		if (clf.list[i].state != CLF_LOST && !Q_stricmp (clf.list[i].path, (char *)path))
			return true;
	return false;
}

/*
==============================================================================

THE PARTIAL FILE

==============================================================================
*/

// the partial file of a fetch of path, <path>.tmp in the game folder in play; false when it does not fit
static qboolean CLF_PartName (const char *path, char *part, int size)
{
	int		n = snprintf (part, size, "%s/%s.tmp", FS_Gamedir (), path);

	return n >= 0 && n < size;
}

static void CLF_PartDrop (const char *path)
{
	char	part[MAX_OSPATH * 2];

	if (CLF_PartName (path, part, sizeof(part)))
		FS_remove (part);
}

// the bytes of path's partial file a fetch goes on from: 0 when there is none, or when it is longer than length (it is
// removed)
static int CLF_PartHeld (const char *path, int length)
{
	char	part[MAX_OSPATH * 2];
	FILE	*f;
	int		held;

	if (!CLF_PartName (path, part, sizeof(part)) || !(f = FS_fopen (part, "rb")))
		return 0;
	held = FS_filelength (f);
	fclose (f);
	if (held >= 0 && held <= length)
		return held;
	FS_remove (part);
	return 0;
}

// len bytes of path's partial file from offset
static qboolean CLF_PartRead (const char *path, int offset, byte *buf, int len)
{
	char		part[MAX_OSPATH * 2];
	FILE		*f;
	qboolean	ok;

	if (!CLF_PartName (path, part, sizeof(part)) || !(f = FS_fopen (part, "rb")))
		return false;
	ok = !fseek (f, offset, SEEK_SET) && (int)fread (buf, 1, (size_t)len, f) == len;
	fclose (f);
	return ok;
}

// closes the partial file being written; false: what was written did not reach the disk
static qboolean CLF_Close (void)
{
	qboolean	ok = true;

	if (clf.part)
		ok = fclose (clf.part) == 0;
	clf.part = NULL;
	return ok;
}

// f's partial file, open to append at f->held; made, with its folders, when there is none. It is not this program's
// alone: two games in one folder fetching one file both write it, both fail (here or at the commit's check), and the
// file is fetched again, as with protocol 32's partial files
static qboolean CLF_Open (clf_entry_t *f)
{
	char	part[MAX_OSPATH * 2];

	if (clf.part && &clf.list[clf.open] == f)
		return true;
	CLF_Close ();
	if (!CLF_PartName (f->path, part, sizeof(part)))
		return false;
	FS_CreatePath (part);
	clf.part = FS_fopen (part, "ab");
	clf.open = (int)(f - clf.list);
	if (clf.part && FS_filelength (clf.part) == f->held)
		return true;
	CLF_Close ();		// (another game wrote it, or it cannot be written)
	return false;
}

// a write failed: the rest of the fetch's bytes are not written, and it is not kept
static void CLF_Bad (clf_entry_t *f, qboolean drop)
{
	CLF_Close ();
	if (drop)
		CLF_PartDrop (f->path);
	f->bad = true;
}

/*
The partial file of path takes its name when its length and SHA-256 on disk are these, the search finds no file of that
name (one in a pak or in the base folder counts; not asked for a movement module, code, which is read from the game folder
alone), a new model format is still wanted (the list may have named its original after it), and no file of that name is
in the game folder (FS_rename never replaces one); otherwise it is removed. NULL when it took its name, else why not.
*/
static const char *CLF_Commit (const char *path, int length, const fs_hash_t *hash, qboolean code)
{
	char		part[MAX_OSPATH * 2], name[MAX_OSPATH * 2];
	const char	*why = NULL;

	if (!CLF_PartName (path, part, sizeof(part)))
		return "its name is too long";
	snprintf (name, sizeof(name), "%.*s", (int)strlen (part) - 4, part);
	if (!FS_DiskFileIs (part, length, hash))
		why = "its bytes on disk are not the server's";
	else if (!code && FS_FileGamedir ((char *)path) >= 0)
		why = "a file of that name is there now";
	else if (DL_NewModelType (path) && !CL_NewModelWanted (path, true))
		why = "it is not a new model's";
	else if (FS_rename (part, name))
		why = "it could not be written";
	if (why)
		FS_remove (part);
	return why;
}

// the fetch of f has ended: kept, or not for this reason
static void CLF_End (clf_entry_t *f, const char *why)
{
	if (clf.part && &clf.list[clf.open] == f)
		CLF_Close ();
	f->state = why ? CLF_LOST : CLF_FETCHED;
	clf.pending--;
	if (!why)
	{
		clf.fetched++;
		clf.fetched_bytes += f->length - f->from;
		return;
	}
	clf.failed++;
	Com_Printf ("Download of %s failed: %s\n", f->path, why);
}

/*
==============================================================================

THE ANSWERS

==============================================================================
*/

// what server has made the client fetch; NULL when there is no memory to count it
static int64_t *CLF_Total (unsigned address)
{
	clf_total_t	*t;
	int			i;

	for (i = 0; i < clf_num_totals; i++)
		if (clf_totals[i].address == address)
			return &clf_totals[i].bytes;
	t = realloc (clf_totals, sizeof(*t) * (size_t)(clf_num_totals + 1));
	if (!t)
		return NULL;
	clf_totals = t;
	t[clf_num_totals].address = address;
	t[clf_num_totals].bytes = 0;
	return &clf_totals[clf_num_totals++].bytes;
}

/*
The entries the client takes: a length of 0 or more; a type the game downloads, in its folder (FS_DownloadAllowed), but no
file under players/ (player models and skins are not offered over KPNP) and no PAK file; a path the level's list does not
hold already (two entries of one path would share a partial file); of a new model format or a file beside one, only a new
model's (CL_NewModelWanted)
*/
static qboolean CLF_Takes (const cl_fileentry_t *e)
{
	if (e->length < 0 || !FS_DownloadAllowed (e->path) || !Q_strncasecmp ((char *)e->path, "players/", 8)
		|| DL_HasType (e->path, ".pak") || CLF_Listed (e->path))
		return false;
	return !DL_NewModelType (e->path) || CL_NewModelWanted (e->path, true);
}

// the installed file the search finds has the entry's length and SHA-256
static qboolean CLF_Held (const cl_fileentry_t *e)
{
	fs_hash_t	hash;
	int			length;

	return FS_FileHash (e->path, &length, &hash) && length == e->length && !memcmp (&hash, &e->hash, sizeof(hash));
}

// "have" for an entry held; a skip when there is no memory to keep it
static cl_answer_t CLF_Have (const cl_fileentry_t *e)
{
	if (!CLF_Add (e, CLF_INSTALLED))
		return CLF_SKIP;
	clf.held_installed++;
	return CLF_HAVE;
}

void CL_FileDiffers (const char *path)
{
	snprintf (cl_redl_map, MAX_QPATH, "%s", path);
	Com_Printf ("Local %s differs from the server's: redownload keeps yours as a backup and fetches the server's\n", path);
}

// a file of the entry's name with other content is the player's: never written over, and used. One the level needs ends
// the connection (the library closes it when a needed entry is skipped); redownload is offered only for one the server
// sends (not a demo's, nor one a server with downloads off lists)
static cl_answer_t CLF_Kept (const cl_fileentry_t *e)
{
	if (e->needed && e->in_band)
		CL_FileDiffers (e->path);
	return CLF_SKIP;
}

// a fetch from the partial file's bytes, at most CLF_TOTAL_MAX from one server. A whole partial file of the entry's bytes
// takes its name instead, and the entry is held (counted as held_installed)
static cl_answer_t CLF_Fetch (const cl_fileentry_t *e, unsigned server, int *from)
{
	clf_entry_t	*f;
	int64_t		*total;
	int			held = CLF_PartHeld (e->path, e->length);

	if (held == e->length)
	{
		if (!CLF_Commit (e->path, e->length, &e->hash, e->code))
			return CLF_Have (e);
		held = 0;		// (the commit removed it)
	}
	total = CLF_Total (server);
	if (!total || *total + (e->length - held) > CLF_TOTAL_MAX || !(f = CLF_Add (e, CLF_FETCHING)))
		return CLF_SKIP;
	*total += e->length - held;
	f->from = f->held = held;
	clf.pending++;
	if (held)
		clf.resumed++;
	*from = held;
	return CLF_FETCH;
}

// the loose file in the game folder in play has the entry's length and SHA-256 (it is read whole: at most KPM_MAX_FILE)
static qboolean CLF_CodeHeld (const cl_fileentry_t *e)
{
	void		*file;
	byte		hash[SHA256_BYTES];
	sha256_t	c;
	int			length = FS_LoadGameFolderFile (e->path, KPM_MAX_FILE, &file);

	if (length < 0)
		return false;
	SHA256_Init (&c);
	SHA256_Update (&c, file, (size_t)length);
	SHA256_Final (&c, hash);
	FS_FreeFile (file);
	return length == e->length && !memcmp (hash, e->hash.b, sizeof(hash));
}

// the game folder in play has a file of that name, whatever its length (one whose name does not fit counts)
static qboolean CLF_InGameFolder (const char *path)
{
	char	name[MAX_OSPATH * 2];
	FILE	*f;
	int		n = snprintf (name, sizeof(name), "%s/%s", FS_Gamedir (), path);

	if (n < 0 || n >= (int)sizeof(name))
		return true;
	f = FS_fopen (name, "rb");
	if (f)
		fclose (f);
	return f != NULL;
}

/*
The level's movement module (cl_kpnp.c marks its entry), which is taken whatever FS_DownloadAllowed says: only under the
path its SHA-256 names (Movecode_StorePath) and at most KPM_MAX_FILE, else skipped with a developer line. Held when the
loose file in the game folder in play is the entry's, fetched when no file of that name is there, and skipped when one
with other bytes is (the player's: never written over). It never counts as needed: whether the level can be played
without it is cl_kpnp.c's question (CLK_Movement).
*/
static cl_answer_t CLF_CodeWant (const cl_fileentry_t *e, unsigned server, int *from)
{
	cl_fileentry_t	code = *e;
	char			path[MAX_QPATH];

	Movecode_StorePath (e->hash.b, path, sizeof(path));
	if (strcmp (e->path, path) || e->length < 0 || e->length > KPM_MAX_FILE || CLF_Listed (e->path))
	{
		Com_DPrintf ("KPNP: the movement module's entry %s is skipped: not its own store path, listed already, or over "
			"%d bytes\n", e->path, KPM_MAX_FILE);
		return CLF_SKIP;
	}
	code.needed = false;
	if (CLF_CodeHeld (&code))
		return CLF_Have (&code);
	if (CLF_InGameFolder (code.path) || !code.in_band)
		return CLF_SKIP;
	return CLF_Fetch (&code, server, from);
}

// in this order: an entry the client does not take, the installed file the same, a file of that name with other content,
// an entry the server does not send, a fetch. The movement module has rules of its own.
static cl_answer_t CLF_Answer (const cl_fileentry_t *e, unsigned server, int *from)
{
	if (e->code)
		return CLF_CodeWant (e, server, from);
	if (!CLF_Takes (e))
		return CLF_SKIP;
	if (CLF_Held (e))
		return CLF_Have (e);
	if (FS_FileGamedir ((char *)e->path) >= 0)
		return CLF_Kept (e);
	if (!e->in_band)
		return CLF_SKIP;
	return CLF_Fetch (e, server, from);
}

cl_answer_t CL_FileWant (const cl_fileentry_t *e, unsigned server, int *from)
{
	cl_answer_t	a = CLF_SKIP;

	*from = 0;
	if (clf.current && e->serial == clf.serial)
	{
		clf.entries++;
		a = CLF_Answer (e, server, from);
	}
	if (a == CLF_SKIP)
		clf.skipped++;
	return a;
}

/*
==============================================================================

THE FETCHES

==============================================================================
*/

qboolean CL_FileData (unsigned entry, int offset, const byte *data, int len)
{
	clf_entry_t	*f = CLF_Fetching (entry);

	if (!f || f->bad || offset != f->held || len < 0)
		return false;
	if (!CLF_Open (f))
	{
		CLF_Bad (f, false);
		return false;
	}
	if (fwrite (data, 1, (size_t)len, clf.part) != (size_t)len)
	{
		CLF_Bad (f, true);
		return false;
	}
	f->held += len;
	return true;
}

qboolean CL_FileDone (unsigned entry)
{
	clf_entry_t	*f = CLF_Fetching (entry);
	const char	*why = "it could not be written";

	if (!f)
		return true;
	if (!f->bad && (!CLF_Open (f) || !CLF_Close ()))
		CLF_Bad (f, true);
	if (!f->bad)
		why = CLF_Commit (f->path, f->length, &f->hash, f->code);
	CLF_End (f, why);
	return !why || !f->needed;
}

void CL_FileFailed (unsigned entry, const char *why)
{
	clf_entry_t	*f = CLF_Fetching (entry);

	if (!f)
		return;
	CLF_Close ();
	CLF_PartDrop (f->path);
	CLF_End (f, why);
}

/*
A resume's check: the library hashes the bytes held before it asks for the rest, so they are given back from 0. When they
cannot be read the partial file is dropped and 0 is returned before all were given: the fetch then starts at 0.
*/
int CL_FileResumeBytes (unsigned *entry, int *offset, byte *buf, int size)
{
	clf_entry_t	*f = CLF_Active ();
	int			n;

	if (!f || f->given >= f->from || size <= 0)
		return 0;
	n = f->from - f->given < size ? f->from - f->given : size;
	if (!CLF_PartRead (f->path, f->given, buf, n))
	{
		CLF_PartDrop (f->path);
		f->from = f->held = f->given = 0;
		return 0;
	}
	*entry = f->entry;
	*offset = f->given;
	f->given += n;
	return n;
}

qboolean CL_FilesPending (void)
{
	return clf.pending > 0;
}

/*
==============================================================================

THE LEVEL

==============================================================================
*/

// the level's answers end; the partial file being written is kept for a later fetch
static void CLF_Clear (void)
{
	CLF_Close ();
	clf.count = clf.next = clf.pending = 0;
	clf.entries = clf.held_installed = clf.fetched = clf.resumed = clf.skipped = clf.failed = 0;
	clf.fetched_bytes = 0;
}

void CL_FilesLevel (unsigned serial)
{
	CLF_Clear ();
	clf.current = true;
	clf.serial = serial;
	clf.start = Sys_Milliseconds ();
}

void CL_FilesLog (int answers_waited)
{
	KPLOG (LA_NET, LL_INFO, "kpnp.files", "serial=%u entries=%d held_installed=%d fetched=%d fetched_bytes=%lld "
		"resumed=%d skipped=%d failed=%d answers_waited=%d seconds=%.1f", clf.serial, clf.entries, clf.held_installed,
		clf.fetched, (long long)clf.fetched_bytes, clf.resumed, clf.skipped, clf.failed, answers_waited,
		(Sys_Milliseconds () - clf.start) / 1000.0);
}

void CL_FilesEnd (void)
{
	CLF_Clear ();
	clf.current = false;
	free (clf.list);
	clf.list = NULL;
	clf.size = 0;
}

/*
==============================================================================

NEW MODELS, THE CONSOLE LINE

==============================================================================
*/

// a file of the model stem of that kind (DL_ModelNames) in the level's list, held or being fetched
static qboolean CLF_ModelListed (const char *stem, qboolean original)
{
	char	names[DL_MODEL_NAMES][MAX_QPATH];
	int		i, n = DL_ModelNames (stem, original, names);

	for (i = 0; i < n; i++)
		if (CLF_Listed (names[i]))
			return true;
	return false;
}

/*
A server never sends a replacement of a model the player has: a new model format (.glb, .md3) or a file beside one
(.frames, .eject) is downloaded only for a new model, with no original (stem + .mdx or .md2) installed, and its format
on. Over KPNP further: no original in the level's list (the server's list names the original first), and a file beside a
model only when the model itself is in the list or installed.
*/
qboolean CL_NewModelWanted (const char *name, qboolean kpnp)
{
	const dl_newtype_t	*type = DL_NewModelType (name);
	char				stem[MAX_QPATH];

	if (!type || !DL_FormatOn (name) || !DL_ModelStem (name, stem, sizeof(stem)) || DL_ModelFound (stem, true))
		return false;
	if (!kpnp)
		return true;
	if (CLF_ModelListed (stem, true))
		return false;
	return type->model || CLF_ModelListed (stem, false) || DL_ModelFound (stem, false);
}

// the KPNP fetch running: its path, its kilobytes held and in all, the percent held; false: none runs
static qboolean CLF_KpnpProgress (const char **path, int *have, int *total, int *percent)
{
	const clf_entry_t	*f = CLF_Active ();

	if (!f)
		return false;
	*path = f->path;
	*have = f->held / 1024;
	*total = f->length / 1024;
	*percent = f->length ? (int)((int64_t)f->held * 100 / f->length) : 100;
	return true;
}

qboolean CL_DownloadLine (char *text, int size)
{
	const char	*name = cls.downloadname;
	int			have, total, percent = cls.downloadpercent;

	if (cls.download)
		CL_DownloadProgressKB (&have, &total);		// fast-downloads: a kpded2 transfer counts its own way
	else if (!CLF_KpnpProgress (&name, &have, &total, &percent))
		return false;
	Com_sprintf (text, size, "%s: %dk / %dk (%d%%)", name, have, total, percent);
	return true;
}
