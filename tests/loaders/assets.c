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
//   src~INDEX[~PREFIX]            inserts the memory source at INDEX (a number, "end": the count, "last": the count less
//                                 one, or "pak:NAME", the first pack of that name), asked only for the names that begin
//                                 with PREFIX
//   folder~INDEX~PATH~O           inserts the folder PATH (below the folder Assets_Setup got) with origin O
//   pack~INDEX~PATH~O             the same for a pack file
//   rawfolder~INDEX~PATH~O        inserts the folder PATH as it is (a text written as the memory bytes are), as a module
//                                 writes it: relative to the base folder, or absolute
//   rawpack~INDEX~PATH~O          the same for a pack file
//   homepack~INDEX~FILE~O         copies the file FILE (below the folder Assets_Setup got) into the home folder, and
//                                 inserts that pack by its absolute path (a short one: the case's folder may be too deep)
//   homefolder~INDEX~NAME~O~FILE~LENGTH
//                                 makes a folder of exactly LENGTH characters below the home folder (nested folders of
//                                 'd's), copies the file FILE (below the folder Assets_Setup got) into it as NAME, and
//                                 inserts that folder by its absolute path with origin O
//   base~PATH                     the base folder is PATH below the folder Assets_Setup got until Assets_Teardown (give
//                                 it first)
//   name~INDEX~NAME               the entry at INDEX has the name NAME in KP_AssetSourceInfo (else the word is a failure)
//   move~FROM~TO                  moves the entry at FROM (an INDEX) to TO
//   join~INDEX~WITH               puts the entry at INDEX in the group of the entry at WITH (KP_AssetSourceJoin)
//   lookup~NAME                   asks FS_LoadFile for NAME, during the assembly (it must find nothing)
//   set~NAME~VALUE                sets a variable (a run whose command line has no room for one more)
//
// FLAGS (joined by '+'): bad=len (Load gives one byte too many), bad=origin (the other origin), bad=zero (Load fails), bad=none
// (Load declares no origin), reenter=NAME (Has and Load ask FS_LoadFile for NAME, which must find nothing). The memory entries
// of the spec come before its other words, whatever their place, and are made again at each assembly.
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "../../client/client.h"
#include "../../client/snd_loc.h"
#include "../../qcommon/kpassets_fs.h"
#include "../../qcommon/sha256.h"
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
	kpassetsource_t	source = { KPASSETSOURCE_INIT, .label = LABEL, .Has = Mem_Has, .Load = Mem_Load,
		.Release = Mem_Release };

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

// the entry at the index of the word has the name given
static int NameIs (const char *index, const char *name)
{
	kpassetsourceinfo_t	info = { KPASSETSOURCEINFO_INIT };

	return KP_AssetSourceInfo (IndexOf (index), &info) && !strcmp (info.name, name);
}

static void Failed (void)
{
	atomic_fetch_add (&n_failed, 1);
}

// the folder or pack at path, at the index of the word with the origin of the word
static void InsertPath (char **w, qboolean pack, const char *path)
{
	int		index = IndexOf (w[1]), ok = 0;

	if (index >= 0)
		ok = pack ? KP_AssetSourceInsertPack (index, path, OriginOf (w[3]))
			: KP_AssetSourceInsertFolder (index, path, OriginOf (w[3]));
	if (!ok)
	{
		Com_DPrintf ("host assets: %s %s at %s was not inserted\n", pack ? "pack" : "folder", path, w[1]);
		Failed ();
	}
}

static void InsertBelow (char **w, qboolean pack)
{
	char	path[MAX_OSPATH];

	Com_sprintf (path, sizeof(path), "%s/%s", base_dir, w[2]);
	InsertPath (w, pack, path);
}

// the path as written (a text with its %XX made the bytes): a word that is too long fails
static void InsertRaw (char **w, qboolean pack)
{
	char	path[MAX_OSPATH * 4];

	if (strlen (w[2]) >= sizeof(path))
	{
		Failed ();
		return;
	}
	path[Unescape ((byte *)path, w[2])] = 0;
	InsertPath (w, pack, path);
}

// the file below the base folder copied into the home folder (a short path), and inserted as a pack by that absolute path
static void InsertHomePack (char **w)
{
	char	path[MAX_OSPATH];
	byte	*data;
	FILE	*f;
	int		length, ok = 0;

	data = ReadFile (w[2], &length);
	Com_sprintf (path, sizeof(path), "%s/%s", Sys_HomeDir (), w[2]);
	f = data ? fopen (path, "wb") : NULL;
	if (f)
	{
		ok = fwrite (data, 1, (size_t)length, f) == (size_t)length;
		fclose (f);
	}
	free (data);
	if (ok)
		InsertPath (w, true, path);
	else
		Failed ();
}

// the path of LENGTH characters below the home folder, made of nested folders of 'd's (40 at most); false: it cannot be that long
static qboolean LongHomePath (char *path, size_t size, int length)
{
	int		have, room;

	snprintf (path, size, "%s", Sys_HomeDir ());
	for (have = (int)strlen (path); have < length; have = (int)strlen (path))
	{
		room = length - have - 1;
		if (room < 1 || (size_t)length >= size)
			return false;
		snprintf (path + have, size - have, "/%.*s", room < 40 ? room : 40, "dddddddddddddddddddddddddddddddddddddddd");
	}
	return have == length;
}

static void InsertHomeFolder (char **w)
{
	char	path[MAX_OSPATH * 2], file[MAX_OSPATH * 2 + MAX_QPATH];
	byte	*data;
	FILE	*f;
	int		length, ok = 0;

	data = ReadFile (w[4], &length);
	if (data && LongHomePath (path, sizeof(path), atoi (w[5])) && snprintf (file, sizeof(file), "%s/%s", path, w[2]) < (int)sizeof(file))
	{
		FS_CreatePath (file);
		f = fopen (file, "wb");
		if (f)
		{
			ok = fwrite (data, 1, (size_t)length, f) == (size_t)length;
			fclose (f);
		}
	}
	free (data);
	if (ok)
		InsertPath (w, false, path);
	else
		Failed ();
}

static void OpHomeFolder (char **w, int n)
{
	(void)n;
	InsertHomeFolder (w);
}

static void OpSrc (char **w, int n)
{
	InsertMem (IndexOf (w[1]), n > 2 ? w[2] : NULL);
}

static void OpFolder (char **w, int n)
{
	(void)n;
	InsertBelow (w, false);
}

static void OpPack (char **w, int n)
{
	(void)n;
	InsertBelow (w, true);
}

static void OpRawFolder (char **w, int n)
{
	(void)n;
	InsertRaw (w, false);
}

static void OpRawPack (char **w, int n)
{
	(void)n;
	InsertRaw (w, true);
}

static void OpHomePack (char **w, int n)
{
	(void)n;
	InsertHomePack (w);
}

static void OpBase (char **w, int n)
{
	(void)n;
	SetBase (w[1]);
}

static void OpName (char **w, int n)
{
	(void)n;
	if (!NameIs (w[1], w[2]))
		Failed ();
}

static void OpMove (char **w, int n)
{
	(void)n;
	if (IndexOf (w[1]) < 0 || !KP_AssetSourceMove (IndexOf (w[1]), IndexOf (w[2])))
		Failed ();
}

static void OpJoin (char **w, int n)
{
	(void)n;
	if (IndexOf (w[1]) < 0 || IndexOf (w[2]) < 0 || !KP_AssetSourceJoin (IndexOf (w[1]), IndexOf (w[2])))
		Failed ();
}

static void OpSet (char **w, int n)
{
	(void)n;
	Cvar_Set (w[1], w[2]);
}

static void OpLookup (char **w, int n)
{
	void	*buf = NULL;

	(void)n;
	atomic_store (&reentry, FS_LoadFile (w[1], &buf));
	if (buf)
		FS_FreeFile (buf);
}

// the spec's words that do something to the list: the word, how many words it needs (itself included), what it does
static const struct
{
	const char	*word;
	int			words;
	void		(*run) (char **w, int n);
}	operations[] = {
	{ "src", 2, OpSrc }, { "folder", 4, OpFolder }, { "pack", 4, OpPack }, { "rawfolder", 4, OpRawFolder },
	{ "rawpack", 4, OpRawPack }, { "homepack", 4, OpHomePack }, { "homefolder", 6, OpHomeFolder }, { "base", 2, OpBase }, { "name", 3, OpName },
	{ "move", 3, OpMove }, { "join", 3, OpJoin }, { "set", 3, OpSet }, { "lookup", 2, OpLookup },
};

static void Operate (char **w, int n)
{
	size_t	i;

	for (i = 0; i < sizeof(operations) / sizeof(operations[0]); i++)
	{
		if (n >= operations[i].words && !strcmp (w[0], operations[i].word))
		{
			operations[i].run (w, n);
			return;
		}
	}
	Failed ();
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
	KPLOG (LA_FS, LL_DEBUG, "host.assets.assembling", "n=%d", atomic_load (&n_asm));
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

// host_assets SPEC: the spec the host's registration follows from the next assembly (a client scene has no registration until
// it says so)
static void Host_Assets_f (void)
{
	if (Cmd_Argc () != 2)
	{
		Com_Printf ("usage: host_assets SPEC\n");
		return;
	}
	Assets_SetSpec (Cmd_Argv (1));
	Assets_Register ();
}

// host_reassemble: the registration asks for the list to be assembled again; prints what the call returned
static void Host_Reassemble_f (void)
{
	Com_Printf ("host_reassemble %d\n", KP_AssetSourcesReassemble ());
}

// host_look NAME...: FS_LoadFile of each name, as name=length:sha8 (-1: not there)
static void Host_Look_f (void)
{
	int		i;

	for (i = 1; i < Cmd_Argc (); i++)
	{
		void	*buf = NULL;
		char	hex[SHA256_HEX];
		int		len = FS_LoadFile (Cmd_Argv (i), &buf);

		if (len < 0 || !buf)
		{
			Com_Printf ("host_look %s=-1\n", Cmd_Argv (i));
			continue;
		}
		SHA256_Of (buf, len, hex);
		Com_Printf ("host_look %s=%d:%.8s\n", Cmd_Argv (i), len, hex);
		FS_FreeFile (buf);
	}
}

void Assets_AddCommands (void)
{
	Cmd_AddCommand ("host_assets", Host_Assets_f);
	Cmd_AddCommand ("host_reassemble", Host_Reassemble_f);
	Cmd_AddCommand ("host_look", Host_Look_f);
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
