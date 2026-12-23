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
in the order the server lists it: skipped (a type or folder the client does not take, a new model format beside a model
the player or the list has, too much from one server), held (the store has its content, or the installed file is the
same), or fetched into a partial file of the store, from the bytes an earlier fetch left. The library fetches the entries in the order they were
answered, one at a time, so the fetch running is the first entry answered "fetch" that has not ended. A fetch that ends
enters the store when its bytes on disk are the entry's; the level's paths are tied to the store's content just before
the level loads, and untied at the next level and at the end of the connection.
*/
#include "client.h"
#include "cl_files.h"
#include "../qcommon/dlnames.h"

#define	CLF_TOTAL_MAX	((int64_t)1 << 30)	// the bytes one server address may make the client fetch while the program runs

typedef enum
{
	CLF_INSTALLED,		// held: the installed file is the entry's
	CLF_STORED,			// held: the store has the entry's content
	CLF_FETCHING,		// answered "fetch": queued or running
	CLF_FETCHED,		// fetched into the store
	CLF_LOST			// the fetch failed
} clf_state_t;

// an entry the client holds or fetches, in the order answered (by entry number)
typedef struct
{
	fs_tie_t	tie;		// the entry's path, and the content it opens while the store holds it
	unsigned	entry;
	int			from;		// the bytes of its partial file when it was answered (a resume)
	int			held;		// the bytes of its partial file now
	int			given;		// of from, the bytes given back for the resume's check
	qboolean	bad;		// a write failed: the fetch cannot enter the store
	qboolean	needed;		// the level cannot be played without it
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
	int			entries, held_store, held_installed, fetched, resumed, skipped, failed;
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
	memcpy (f->tie.path, e->path, sizeof(f->tie.path));
	f->tie.hash = e->hash;
	f->tie.length = e->length;
	f->entry = e->entry;
	f->needed = e->needed;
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
		if (clf.list[i].state != CLF_LOST && !Q_stricmp (clf.list[i].tie.path, (char *)path))
			return true;
	return false;
}

/*
==============================================================================

THE PARTIAL FILE

==============================================================================
*/

// closes the partial file being written; false: what was written did not reach the disk
static qboolean CLF_Close (void)
{
	qboolean	ok = true;

	if (clf.part)
		ok = fclose (clf.part) == 0;
	clf.part = NULL;
	return ok;
}

// f's partial file, open to append at f->held
static qboolean CLF_Open (clf_entry_t *f)
{
	int		held;

	if (clf.part && &clf.list[clf.open] == f)
		return true;
	CLF_Close ();
	clf.part = FS_StorePartOpen (&f->tie.hash, &held);
	clf.open = (int)(f - clf.list);
	if (clf.part && held == f->held)
		return true;
	CLF_Close ();		// (another game wrote it, or it cannot be written)
	return false;
}

// a write failed: the rest of the fetch's bytes are not written, and it does not enter the store
static void CLF_Bad (clf_entry_t *f, qboolean drop)
{
	CLF_Close ();
	if (drop)
		FS_StorePartDrop (&f->tie.hash);
	f->bad = true;
}

// the fetch of f has ended
static void CLF_End (clf_entry_t *f, qboolean stored, const char *why)
{
	if (clf.part && &clf.list[clf.open] == f)
		CLF_Close ();
	f->state = stored ? CLF_FETCHED : CLF_LOST;
	clf.pending--;
	if (stored)
	{
		clf.fetched++;
		clf.fetched_bytes += f->tie.length - f->from;
		return;
	}
	clf.failed++;
	Com_Printf ("Download of %s failed: %s\n", f->tie.path, why);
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

// the entry's content is held: in the store (*state CLF_STORED), or the installed file the search finds has its length
// and hash (CLF_INSTALLED)
static qboolean CLF_Held (const cl_fileentry_t *e, clf_state_t *state)
{
	fs_hash_t	hash;
	int			length;

	*state = CLF_STORED;
	if (FS_StoreHas (&e->hash, e->length))
		return true;
	*state = CLF_INSTALLED;
	return FS_FileHash (e->path, &length, &hash) && length == e->length && !memcmp (&hash, &e->hash, sizeof(hash));
}

// "have" for an entry held; a skip when there is no memory to keep it
static cl_answer_t CLF_Have (const cl_fileentry_t *e, clf_state_t state)
{
	if (!CLF_Add (e, state))
		return CLF_SKIP;
	if (state == CLF_STORED)
		clf.held_store++;
	else
		clf.held_installed++;
	return CLF_HAVE;
}

// the bytes of the entry's partial file, which is made when there is none; false: it cannot be written. One longer than
// the entry is begun again.
static qboolean CLF_PartHeld (const cl_fileentry_t *e, int *held)
{
	FILE	*f = FS_StorePartOpen (&e->hash, held);

	if (f && *held > e->length)
	{
		fclose (f);
		FS_StorePartDrop (&e->hash);
		f = FS_StorePartOpen (&e->hash, held);
	}
	if (!f)
		return false;
	return fclose (f) == 0;
}

// a fetch from the partial file's bytes, which a whole partial file does not need: it enters the store when its bytes are
// the entry's; at most CLF_TOTAL_MAX from one server
static cl_answer_t CLF_Fetch (const cl_fileentry_t *e, unsigned server, int *from)
{
	clf_entry_t	*f;
	int64_t		*total;
	int			held;

	if (!CLF_PartHeld (e, &held))
		return CLF_SKIP;
	if (held == e->length && FS_StoreCommit (&e->hash, e->length))
		return CLF_Have (e, CLF_STORED);
	if (held == e->length)
		held = 0;		// (the commit removed it)
	if (!held)
		FS_StorePartDrop (&e->hash);	// made again with the fetch's first bytes (CL_FileData): none is left for an entry never fetched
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

/*
In this order: a type or folder never fetched (player models and skins, and PAK files, are not offered over KPNP; an image
the renderer keeps across levels), a new model format that is not a new model, the content held, an entry the server does
not send, a fetch
*/
static cl_answer_t CLF_Answer (const cl_fileentry_t *e, unsigned server, int *from)
{
	clf_state_t	state;

	if (e->length < 0 || !FS_DownloadAllowed (e->path) || !Q_strncasecmp ((char *)e->path, "players/", 8)
		|| DL_HasType (e->path, ".pak") || DL_RendererKeeps (e->path))
		return CLF_SKIP;
	if (DL_NewModelType (e->path) && !CL_NewModelWanted (e->path, true))
		return CLF_SKIP;
	if (CLF_Held (e, &state))
		return CLF_Have (e, state);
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
	qboolean	stored;

	if (!f)
		return true;
	if (clf.part && &clf.list[clf.open] == f && !CLF_Close ())
		CLF_Bad (f, true);
	stored = !f->bad && FS_StoreCommit (&f->tie.hash, f->tie.length);
	CLF_End (f, stored, "it could not be stored");
	return stored || !f->needed;
}

void CL_FileFailed (unsigned entry, const char *why)
{
	clf_entry_t	*f = CLF_Fetching (entry);

	if (!f)
		return;
	CLF_Close ();
	FS_StorePartDrop (&f->tie.hash);
	CLF_End (f, false, why);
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
	if (!FS_StorePartRead (&f->tie.hash, f->given, buf, n))
	{
		FS_StorePartDrop (&f->tie.hash);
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
	FS_UntieLevel ();
	clf.count = clf.next = clf.pending = 0;
	clf.entries = clf.held_store = clf.held_installed = clf.fetched = clf.resumed = clf.skipped = clf.failed = 0;
	clf.fetched_bytes = 0;
}

void CL_FilesLevel (unsigned serial)
{
	CLF_Clear ();
	clf.current = true;
	clf.serial = serial;
	clf.start = Sys_Milliseconds ();
}

// the level's kpnp.files event, when it loads
static void CLF_Log (int answers_waited)
{
	KPLOG (LA_NET, LL_INFO, "kpnp.files", "serial=%u entries=%d held_store=%d held_installed=%d fetched=%d "
		"fetched_bytes=%lld resumed=%d skipped=%d failed=%d answers_waited=%d seconds=%.1f", clf.serial, clf.entries,
		clf.held_store, clf.held_installed, clf.fetched, (long long)clf.fetched_bytes, clf.resumed, clf.skipped,
		clf.failed, answers_waited, (Sys_Milliseconds () - clf.start) / 1000.0);
}

/*
An entry held or fetched opens its content for the level, but a new model format whose original the whole list names (a
list that named the original after it, which the answer could not see): a server's file never stands in for a model
the player gets as an original
*/
static qboolean CLF_Usable (const clf_entry_t *f)
{
	return !DL_NewModelType (f->tie.path) || CL_NewModelWanted (f->tie.path, true);
}

qboolean CL_FilesApply (int answers_waited)
{
	fs_tie_t	*ties;
	qboolean	tied;
	int			i, n = 0;

	CLF_Log (answers_waited);
	ties = clf.count ? malloc (sizeof(*ties) * (size_t)clf.count) : NULL;
	if (clf.count && !ties)
	{
		FS_UntieLevel ();
		return false;
	}
	for (i = 0; i < clf.count; i++)
		if ((clf.list[i].state == CLF_STORED || clf.list[i].state == CLF_FETCHED) && CLF_Usable (&clf.list[i]))
			ties[n++] = clf.list[i].tie;
	tied = FS_TieLevel (ties, n);
	free (ties);
	return tied;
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

NEW MODELS, THE CONSOLE LINE, REDOWNLOAD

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
on. Over protocol 32 a download stays in the game folder for good. Over KPNP, for that level only, and further: no
original in the level's list (the server's list names the original first), and a file beside a model only when the
model itself is in the list or installed. The search finds only the player's own files here: the tie of the level
before was dropped at this level's start.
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
	*path = f->tie.path;
	*have = f->held / 1024;
	*total = f->tie.length / 1024;
	*percent = f->tie.length ? (int)((int64_t)f->held * 100 / f->tie.length) : 100;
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

// the entry's content is the store's, and redownload names it (any entry when name is NULL)
static qboolean CLF_Redownloads (const clf_entry_t *f, const char *name)
{
	return (f->state == CLF_STORED || f->state == CLF_FETCHED) && (!name || !Q_stricmp ((char *)f->tie.path, (char *)name));
}

int CL_FilesRedownload (const char *name)
{
	int		i, n = 0;

	if (!clf.current)
		return -1;
	for (i = 0; i < clf.count; i++)
		n += CLF_Redownloads (&clf.list[i], name);
	if (!n)
	{
		if (name)
			Com_Printf ("redownload: %s was not fetched for this level\n", name);
		else
			Com_Printf ("redownload: no file was fetched for this level\n");
		return 0;
	}
	FS_UntieLevel ();
	for (i = 0; i < clf.count; i++)
		if (CLF_Redownloads (&clf.list[i], name))
			FS_StoreRemove (&clf.list[i].tie.hash);
	Com_Printf ("redownload: %d fetched files removed; they are fetched again\n", n);
	return n;
}
