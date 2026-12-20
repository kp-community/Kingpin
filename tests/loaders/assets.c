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
// the test host's asset sources (qcommon/kpassets.h) as the loader cases and the server scenarios use them: one registration of
// the host's own (upstream's, so no module's Shutdown removes it) whose AssetSourcesAssembling does what the cvar host_assets
// says, and one memory source of named assets. The spec is a list of words separated by '|', each a name and its arguments
// separated by '~' (a text is written with %XX where a byte is not a letter, a digit or one of _ . / -):
//
//   mem~NAME~O~TEXT[~FLAGS]       the memory source has NAME, with the bytes TEXT and origin O (S: a server's, L: local)
//   memfile~NAME~O~FILE[~FLAGS]   the same, the bytes the file FILE (below the folder Assets_Setup got) holds
//   read~NAME~O~FROM[~FLAGS]      the same, made from the asset FROM that the sources after the memory source have (KP_AssetRead):
//                                 its origin is the lesser of O and FROM's
//   src~INDEX[~PREFIX]            inserts the memory source at INDEX (a number, "end": the count, "last": the count less one, or
//                                 "pak:NAME", the first pack of that name), asked only for the names that begin with PREFIX
//   folder~INDEX~PATH~O           inserts the folder PATH (below the folder Assets_Setup got) with origin O
//   pack~INDEX~PATH~O             the same for a pack file
//   rawfolder~INDEX~PATH~O        inserts the folder PATH as it is (a text written as the memory bytes are), as a module writes it:
//                                 relative to the base folder, or absolute
//   rawpack~INDEX~PATH~O          the same for a pack file
//   cwdfolder~INDEX~PATH~O        inserts the folder PATH below the folder Assets_Setup got, as the absolute path of the program's
//   cwdpack~INDEX~PATH~O          folder (the same for a pack file)
//   base~PATH                     the base folder is PATH below the folder Assets_Setup got until Assets_Teardown (give it first)
//   move~FROM~TO                  moves the entry at FROM (an INDEX) to TO
//   lookup~NAME                   asks FS_LoadFile for NAME, during the assembly (it must find nothing)
//   set~NAME~VALUE                sets a variable (a run whose command line has no room for one more)
//
// FLAGS (joined by '+'): bad=len (Load gives one byte too many), bad=origin (the other origin), bad=zero (Load fails), bad=none
// (Load declares no origin), reenter=NAME (Has and Load ask FS_LoadFile for NAME, which must find nothing). The memory entries
// of the spec come before its other words, whatever their place, and are made again at each assembly.
#include <stdatomic.h>
#include <stdlib.h>
#ifdef _WIN32
#include <direct.h>
#define getcwd	_getcwd
#else
#include <unistd.h>
#endif
#include <stdio.h>
#include <string.h>
#include "../../client/client.h"
#include "../../client/snd_loc.h"
#include "../../qcommon/kpassets_fs.h"
#include "assets.h"

#define MEM_MAX		24
#define SPEC_MAX	4096
#define LABEL		"host_mem"

enum { BAD_NONE, BAD_LEN, BAD_ORIGIN, BAD_ZERO, BAD_NOORIGIN };

typedef struct
{
	char	name[MAX_QPATH];
	int		origin;
	byte	*data;			// length + 1 bytes, so that a length one too long still reads memory that is there
	int		length;
	int		bad;
	char	reenter[MAX_QPATH];
	char	from[MAX_QPATH];	// not empty: made from this asset of the sources after
} mem_t;

static mem_t	mem[MEM_MAX];
static int		num_mem;
static int		handle;
static char		base_dir[MAX_OSPATH];
static char		fixed_spec[SPEC_MAX];	// not empty: the spec in place of the variable
static char		last_game[MAX_QPATH];
static char		saved_base[MAX_OSPATH];	// not empty: the base folder as it was before the spec's base word
static _Thread_local int	not_main;		// set on a thread of the test's own (Assets_ThisIsAThread)

static atomic_int	n_asm, n_has, n_load, n_release, n_thread;
static atomic_int	reentry = -2;		// the last FS_LoadFile of a source or an assembly: -2 none yet
static atomic_int	n_failed;

static void FreeMem (void)
{
	int		i;

	for (i = 0; i < num_mem; i++)
		free (mem[i].data);
	num_mem = 0;
}

// a text with its %XX made the bytes
static int Unescape (byte *out, const char *in)
{
	int		n = 0;
	unsigned	c;

	for (; *in; in++, n++)
	{
		if (in[0] == '%' && in[1] && in[2] && sscanf (in + 1, "%2x", &c) == 1)
		{
			out[n] = (byte)c;
			in += 2;
		}
		else
			out[n] = (byte)*in;
	}
	return n;
}

static mem_t *Find (const char *name)
{
	int		i;

	for (i = 0; i < num_mem; i++)
		if (!Q_stricmp (mem[i].name, (char *)name))
			return &mem[i];
	return NULL;
}

void Assets_ThisIsAThread (void)
{
	not_main = 1;
}

// the calls from a thread that is not the main thread are counted: the sound loader thread never asks a source
static void Called (atomic_int *counter)
{
	atomic_fetch_add (counter, 1);
	if (not_main || S_AsyncIsLoader ())
		atomic_fetch_add (&n_thread, 1);
}

static void Reenter (const mem_t *m)
{
	void	*buf = NULL;
	int		len = FS_LoadFile ((char *)m->reenter, &buf);

	if (buf)
		FS_FreeFile (buf);
	atomic_store (&reentry, len);
}

static int Mem_Has (void *user, const char *name, const kpassetread_t *read, int *length)
{
	const mem_t	*m = Find (name);
	int		origin;

	(void)user;
	Called (&n_has);
	if (!m)
		return 0;
	if (m->reenter[0])
		Reenter (m);
	if (m->from[0])
	{
		origin = KP_AssetHas (read, m->from, length);
		return origin && origin > m->origin ? m->origin : origin;
	}
	*length = m->length;
	return m->origin;
}

static int Mem_Load (void *user, const char *name, const kpassetread_t *read, kpasset_t *asset)
{
	const mem_t	*m = Find (name);
	kpasset_t	got;

	(void)user;
	Called (&n_load);
	if (!m || m->bad == BAD_ZERO)
		return 0;
	if (m->reenter[0])
		Reenter (m);
	if (m->from[0])
	{
		if (!KP_AssetRead (read, m->from, &got))
			return 0;
		*asset = got;
		if (m->origin < asset->origin)
			asset->origin = m->origin;
		return 1;
	}
	asset->data = m->data;
	asset->length = m->length + (m->bad == BAD_LEN);
	asset->origin = m->origin;
	if (m->bad == BAD_ORIGIN)
		asset->origin = m->origin == KP_ORIGIN_SERVER ? KP_ORIGIN_LOCAL : KP_ORIGIN_SERVER;
	else if (m->bad == BAD_NOORIGIN)
		asset->origin = 0;
	return 1;
}

// the bytes of an entry are the source's own; what a read gave is upstream's, and goes back
static void Mem_Release (void *user, kpasset_t *asset)
{
	int		i;

	(void)user;
	atomic_fetch_add (&n_release, 1);
	for (i = 0; i < num_mem; i++)
		if (mem[i].data == asset->data)
			return;
	KP_AssetFree (asset);
}

static int OriginOf (const char *word)
{
	return !strcmp (word, "S") ? KP_ORIGIN_SERVER : KP_ORIGIN_LOCAL;
}

// the next piece of *text up to the separator, cut there (the empty pieces are skipped); NULL at the end
static char *Split (char **text, char separator)
{
	char	*piece = *text, *end;

	while (piece && *piece == separator)
		piece++;
	if (!piece || !*piece)
	{
		*text = NULL;
		return NULL;
	}
	end = strchr (piece, separator);
	if (end)
		*end++ = 0;
	*text = end;
	return piece;
}

// the words of a '~' separated string, cut in place; the number of them
static int Words (char *text, char **word, int max)
{
	int		n = 0;

	while (n < max && (word[n] = Split (&text, '~')) != NULL)
		n++;
	return n;
}

static void Flags (mem_t *m, const char *flags)
{
	char	text[MAX_QPATH * 2], *w, *rest = text;

	snprintf (text, sizeof(text), "%s", flags);
	while ((w = Split (&rest, '+')) != NULL)
	{
		if (!strcmp (w, "bad=len"))
			m->bad = BAD_LEN;
		else if (!strcmp (w, "bad=origin"))
			m->bad = BAD_ORIGIN;
		else if (!strcmp (w, "bad=zero"))
			m->bad = BAD_ZERO;
		else if (!strcmp (w, "bad=none"))
			m->bad = BAD_NOORIGIN;
		else if (!strncmp (w, "reenter=", 8))
			snprintf (m->reenter, sizeof(m->reenter), "%s", w + 8);
	}
}

// the bytes of a file below dir, in a block one byte longer than they are
static byte *ReadFile (const char *file, int *length)
{
	char	path[MAX_OSPATH];
	FILE	*f;
	byte	*data;
	long	size;

	Com_sprintf (path, sizeof(path), "%s/%s", base_dir, file);
	f = fopen (path, "rb");
	if (!f)
		return NULL;
	fseek (f, 0, SEEK_END);
	size = ftell (f);
	fseek (f, 0, SEEK_SET);
	if (size < 0)
	{
		fclose (f);
		return NULL;
	}
	data = calloc (1, (size_t)size + 1);
	if (data && fread (data, 1, (size_t)size, f) != (size_t)size)
	{
		free (data);
		data = NULL;
	}
	fclose (f);
	*length = (int)size;
	return data;
}

// a memory entry of the spec's word (w: its arguments)
static void AddMem (const char *kind, char **w, int n)
{
	mem_t	*m;

	if (n < 4 || num_mem == MEM_MAX)
	{
		atomic_fetch_add (&n_failed, 1);
		return;
	}
	m = &mem[num_mem];
	memset (m, 0, sizeof(*m));
	snprintf (m->name, sizeof(m->name), "%s", w[1]);
	m->origin = OriginOf (w[2]);
	if (!strcmp (kind, "mem"))
	{
		m->data = calloc (1, strlen (w[3]) + 1);
		m->length = m->data ? Unescape (m->data, w[3]) : 0;
	}
	else if (!strcmp (kind, "memfile"))
		m->data = ReadFile (w[3], &m->length);
	else
	{
		snprintf (m->from, sizeof(m->from), "%s", w[3]);
		m->data = calloc (1, 1);
	}
	if (!m->data)
	{
		atomic_fetch_add (&n_failed, 1);
		return;
	}
	if (n > 4)
		Flags (m, w[4]);
	num_mem++;
}

// the index a word names, or -1
static int IndexOf (const char *word)
{
	kpassetsourceinfo_t	info = { KPASSETSOURCEINFO_INIT };
	int		i, n = KP_AssetSourceCount ();

	if (!strcmp (word, "end"))
		return n;
	if (!strcmp (word, "last"))
		return n - 1;
	if (!strncmp (word, "pak:", 4))
	{
		for (i = 0; i < n; i++)
			if (KP_AssetSourceInfo (i, &info) && info.kind == KP_ASSETSOURCE_PACK && !Q_stricmp (info.name, (char *)word + 4))
				return i;
		return -1;
	}
	return atoi (word);
}

static void InsertMem (int index, const char *prefix)
{
	kpassetsource_t	source = { KPASSETSOURCE_INIT, .label = LABEL, .Has = Mem_Has, .Load = Mem_Load, .Release = Mem_Release };

	source.prefix = prefix;
	if (index < 0 || !KP_AssetSourceInsert (index, &source, NULL))
		atomic_fetch_add (&n_failed, 1);
}

// the base folder is dir below the folder of the case, until the registration goes
static void SetBase (const char *dir)
{
	char	path[MAX_OSPATH];

	if (!saved_base[0])
		snprintf (saved_base, sizeof(saved_base), "%s", Cvar_VariableString ("basedir"));
	Com_sprintf (path, sizeof(path), "%s/%s", base_dir, dir);
	Cvar_FullSet ("basedir", path, CVAR_NOSET);
}

static void RestoreBase (void)
{
	if (saved_base[0])
		Cvar_FullSet ("basedir", saved_base, CVAR_NOSET);
	saved_base[0] = 0;
}

// rawfolder, rawpack, cwdfolder and cwdpack: the path as written (or below the program's folder), the index and origin of the word
static void InsertRaw (char **w)
{
	byte	text[MAX_OSPATH * 4];
	char	path[MAX_OSPATH * 8], cwd[MAX_OSPATH * 2];
	int		index = IndexOf (w[1]), ok = 0;

	text[Unescape (text, w[2])] = 0;
	if (!strncmp (w[0], "cwd", 3))
	{
		if (!getcwd (cwd, sizeof(cwd)))
			cwd[0] = 0;
		snprintf (path, sizeof(path), "%s/%s/%s", cwd, base_dir, (char *)text);
	}
	else
		snprintf (path, sizeof(path), "%s", (char *)text);
	if (index >= 0)
		ok = !strcmp (w[0] + 3, "folder") ? KP_AssetSourceInsertFolder (index, path, OriginOf (w[3]))
			: KP_AssetSourceInsertPack (index, path, OriginOf (w[3]));
	if (!ok)
		atomic_fetch_add (&n_failed, 1);
}

// the spec's word that does something to the list
static void Operate (char **w, int n)
{
	char	path[MAX_OSPATH];
	int		index, ok = 0;

	if (!strcmp (w[0], "src") && n > 1)
		InsertMem (IndexOf (w[1]), n > 2 ? w[2] : NULL);
	else if (n > 3 && (!strcmp (w[0], "rawfolder") || !strcmp (w[0], "rawpack") || !strcmp (w[0], "cwdfolder") || !strcmp (w[0], "cwdpack")))
		InsertRaw (w);
	else if (!strcmp (w[0], "base") && n > 1)
		SetBase (w[1]);
	else if ((!strcmp (w[0], "folder") || !strcmp (w[0], "pack")) && n > 3)
	{
		index = IndexOf (w[1]);
		Com_sprintf (path, sizeof(path), "%s/%s", base_dir, w[2]);
		if (index >= 0)
			ok = w[0][0] == 'f' ? KP_AssetSourceInsertFolder (index, path, OriginOf (w[3]))
				: KP_AssetSourceInsertPack (index, path, OriginOf (w[3]));
		if (!ok)
			atomic_fetch_add (&n_failed, 1);
	}
	else if (!strcmp (w[0], "move") && n > 2)
	{
		if (IndexOf (w[1]) < 0 || !KP_AssetSourceMove (IndexOf (w[1]), IndexOf (w[2])))
			atomic_fetch_add (&n_failed, 1);
	}
	else if (!strcmp (w[0], "set") && n > 2)
		Cvar_Set (w[1], w[2]);
	else if (!strcmp (w[0], "lookup") && n > 1)
	{
		void	*buf = NULL;

		atomic_store (&reentry, FS_LoadFile (w[1], &buf));
		if (buf)
			FS_FreeFile (buf);
	}
	else
		atomic_fetch_add (&n_failed, 1);
}

// the words of the spec, the memory entries (memory) or the other operations
static void Walk (qboolean memory)
{
	char	spec[SPEC_MAX], word[SPEC_MAX], *w[8], *item, *rest;
	int		n;

	snprintf (spec, sizeof(spec), "%s", fixed_spec[0] ? fixed_spec : Cvar_VariableString ("host_assets"));
	rest = spec;
	while ((item = Split (&rest, '|')) != NULL)
	{
		snprintf (word, sizeof(word), "%s", item);
		n = Words (word, w, 8);
		if (!n || (!strcmp (w[0], "mem") || !strcmp (w[0], "memfile") || !strcmp (w[0], "read")) != memory)
			continue;
		if (memory)
			AddMem (w[0], w, n);
		else
			Operate (w, n);
	}
}

static void Assembling (void *user)
{
	(void)user;
	atomic_fetch_add (&n_asm, 1);
	snprintf (last_game, sizeof(last_game), "%s", Cvar_VariableString ("gamedir"));
	FreeMem ();
	Walk (true);
	Walk (false);
}

void Assets_SetSpec (const char *spec)
{
	snprintf (fixed_spec, sizeof(fixed_spec), "%s", spec);
}

void Assets_Register (void)
{
	static const kpassetsources_t	registration = { KPASSETSOURCES_INIT, .AssetSourcesAssembling = Assembling };

	if (handle)
		return;
	handle = KP_AssetSourcesAdd (&registration, NULL);
}

void Assets_Setup (const char *spec, const char *dir)
{
	atomic_store (&n_asm, 0);
	atomic_store (&n_has, 0);
	atomic_store (&n_load, 0);
	atomic_store (&n_release, 0);
	atomic_store (&n_thread, 0);
	atomic_store (&reentry, -2);
	atomic_store (&n_failed, 0);
	snprintf (base_dir, sizeof(base_dir), "%s", dir);
	Cvar_Get ("host_assets", "", 0);
	Cvar_Set ("host_assets", (char *)spec);
	Assets_Register ();
	FS_AssembleSources ();
}

void Assets_Teardown (void)
{
	if (handle)
		KP_AssetSourcesRemove (handle);
	handle = 0;
	RestoreBase ();
	Cvar_Set ("host_assets", "");
	FreeMem ();
}

void Assets_Stats (char *out, size_t size)
{
	snprintf (out, size, " asm=%d has=%d load=%d release=%d thread=%d reentry=%d failed=%d", atomic_load (&n_asm),
		atomic_load (&n_has), atomic_load (&n_load), atomic_load (&n_release), atomic_load (&n_thread),
		atomic_load (&reentry), atomic_load (&n_failed));
}

const char *Assets_LastGame (void)
{
	return last_game;
}

int Assets_ThreadCalls (void)
{
	return atomic_load (&n_thread);
}
