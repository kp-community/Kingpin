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
// the asset sources (kpassets.h): the registrations, the assembled list of upstream's entries and the modules' sources, its
// ranks, and the reads a source makes of the sources after it. It does no file I/O and calls no client code: upstream's
// folders and packs are reached through the fsupstream_t that files.c sets
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "qcommon.h"
#include "kpmodule.h"
#include "kpassets.h"
#include "kpassets_fs.h"

#define KPLOG_AREA	LA_FS		// this file's prints are in this log area (qcommon.h, kplog.h)

#define MAX_REGISTRATIONS	8
#define MAX_ENTRIES			512
#define MAX_MODULE_SOURCES	32
#define MAX_READS			(MAX_MODULE_SOURCES + 1)	// a chain of reads holds each module source once, plus the lookup's own
#define MAX_LABEL			31
#define MAX_PREFIX			(sizeof(((kpassetsourceinfo_t *)0)->prefix) - 1)	// the longest name prefix a module source may ask for

// the end of a member in a struct: a struct of at least this size has the member
#define MEMBER_END(type, m)	(offsetof (type, m) + sizeof (((type *)0)->m))

typedef struct
{
	int		handle;			// 0: removed
	int		module;			// the module whose call registered it (KP_ModuleCalling), -1 for none
	void	(*Assembling) (void *user);
	void	*user;
} registration_t;

typedef struct
{
	int		kind;			// KP_ASSETSOURCE_*
	int		owner;			// the handle of the registration that inserted it, 0 for upstream's own
	int		key;			// the group: upstream's own entries have their game folder's (0 or more), inserted ones a negative
	int		joins;			// inserted folder or pack: takes the group of its neighbours when both are of one group
	int		rank;
	int		origin;			// as KP_AssetSourceInfo says
	int		all_server;		// inserted as a server's: every asset of it is
	void	*entry;			// upstream's own record; an inserted folder or pack's, which the list owns (Unmount)
	kpassetsource_t	source;	// a module source
	char	label[MAX_LABEL + 1];
	char	prefix[sizeof(((kpassetsourceinfo_t *)0)->prefix)];	// a module source: the names it is asked for ("" all)
	void	*user;
	char	folder[sizeof(((kpassetsourceinfo_t *)0)->folder)];
	char	name[sizeof(((kpassetsourceinfo_t *)0)->name)];
} entry_t;

// what a read is: the sources from index start on. The pointer a source holds is the serial, never dereferenced
typedef struct
{
	int		start;
	uintptr_t	serial;
} readframe_t;

static registration_t		regs[MAX_REGISTRATIONS];
static int					num_regs;
static int					last_handle;		// handles are never reused
static int					detach_added;		// KP_ModulesAddDetach has been called

static entry_t				entries[MAX_ENTRIES];
static int					num_entries;
static int					num_module_sources;
static int					assembled;			// there is an assembled list
static int					assembling;			// AssetSourcesAssembling calls are running
static int					assembling_handle;	// the registration being called, 0 when none
static int					last_group;			// the negative keys of inserted entries count down from here
static fssourcesstats_t		last_stats;			// the last assembly's counts (FS_SourcesStats)

static readframe_t			reads[MAX_READS];
static int					read_depth;
static uintptr_t			last_serial;
static int					calls;				// module calls running (assembly, Has, Load, Release)
static int					notifying;			// the modules are being told of a change of the sources (a reassembly is refused)
enum open_state_e { SRC_STARTING, SRC_OPEN, SRC_QUIT };	// start-up has not finished, open, the quit has begun
static enum open_state_e	open_state;
static const char			*calling_label;		// the source being asked, for the line a refused lookup prints

static const fsupstream_t	*upstream;
static void					(*before_change) (void);

// ---- the guard ----

int FS_SourcesBusy (void)
{
	return calls > 0 || notifying > 0;
}

int FS_SourcesRefuse (const char *name)
{
	if (calls == 0)
		return 0;
	Com_DPrintf ("asset sources: a lookup of %s during a call of %s finds nothing; read through the read the call was given\n",
		name ? name : "(null)", calling_label ? calling_label : "an assembly");
	return 1;
}

void FS_SourcesReset (void)
{
	read_depth = 0;
	notifying = 0;
	calls = 0;
	assembling = 0;
	assembling_handle = 0;
	calling_label = NULL;
}

int FS_SourcesActive (void)
{
	return assembled;
}

void FS_SourcesNotifying (int on)
{
	if (on)
		notifying++;
	else if (notifying > 0)
		notifying--;
}

void FS_SourcesOpen (int open)
{
	open_state = open ? SRC_OPEN : SRC_QUIT;
}

void FS_SourcesSetChangeHook (void (*hook) (void))
{
	before_change = hook;
}

void FS_SourcesSetUpstream (const fsupstream_t *up)
{
	upstream = up;
}

// the list is about to change, or stop existing: the thread that reads it is waited for
static void Changing (void)
{
	if (before_change)
		before_change ();
}

// ---- the table of registrations ----

// drops the removed registrations, keeping the order
static void CompactRegs (void)
{
	int		i, n;

	for (i = n = 0; i < num_regs; i++)
	{
		if (regs[i].handle)
			regs[n++] = regs[i];
	}
	num_regs = n;
}

// no registration is left and no list is standing: the list is upstream's own and there is nothing to assemble
static int NothingToAssemble (void)
{
	CompactRegs ();
	return !num_regs && !assembled;
}

// the tests of a reassembly, in order: a call running, start-up not finished, the quit, a change being told, the client's
// answer, and nothing registered with no list standing
int FS_SourcesReassembly (const char *client, const char **problem)
{
	*problem = NULL;
	if (calls)
		*problem = "during an assembly or a source's call";
	else if (open_state == SRC_STARTING)
	{
		*problem = "taken in by the start-up assembly";
		return FS_RA_LATER;
	}
	else if (open_state == SRC_QUIT)
		*problem = "once the quit has begun";
	else if (notifying)
		*problem = "while the modules are told of a change of the sources";
	else if (client)
		*problem = client;
	else if (NothingToAssemble ())
		*problem = "with no registration: the list is upstream's own";
	return *problem ? FS_RA_REFUSED : FS_RA_GO;
}

// a folder or pack a module inserted is the list's: it is closed and freed when it leaves the list
static void Unmount (const entry_t *e)
{
	if (e->kind != KP_ASSETSOURCE_MODULE && e->owner && e->entry && upstream && upstream->Unmount)
		upstream->Unmount (e->entry);
}

// takes the entries out of the list that the registration inserted; the rest of the order stands
static void DropEntries (int handle)
{
	int		i, n;

	for (i = n = 0; i < num_entries; i++)
	{
		if (entries[i].owner == handle)
		{
			if (entries[i].kind == KP_ASSETSOURCE_MODULE)
				num_module_sources--;
			Unmount (&entries[i]);
			continue;
		}
		entries[n++] = entries[i];
	}
	num_entries = n;
}

// empties the list: what modules mounted is unmounted
static void ClearEntries (void)
{
	int		i;

	for (i = 0; i < num_entries; i++)
		Unmount (&entries[i]);
	num_entries = 0;
	num_module_sources = 0;
}

// the effective group of the entry at i: an inserted folder or pack between two entries of one group joins it (so an
// insert does not split a group); the nearest entries of upstream's own, not the modules' sources or other inserts, count
static int GroupKey (int i)
{
	int		before, after;

	if (!entries[i].joins)
		return entries[i].key;
	for (before = i - 1; before >= 0; before--)
	{
		if (entries[before].kind != KP_ASSETSOURCE_MODULE && !entries[before].joins)
			break;
	}
	for (after = i + 1; after < num_entries; after++)
	{
		if (entries[after].kind != KP_ASSETSOURCE_MODULE && !entries[after].joins)
			break;
	}
	if (before >= 0 && after < num_entries && entries[before].key == entries[after].key)
		return entries[before].key;
	return entries[i].key;
}

// numbers the ranks again: a group is a run of entries of one key, the last gets 1 and each group before it one more; a
// module source has the rank of the group after it, the group before it at the end of the list
static void Renumber (void)
{
	int		i, rank = 0, key = 0, have = 0, last_rank = 1;

	for (i = num_entries - 1; i >= 0; i--)
	{
		if (entries[i].kind == KP_ASSETSOURCE_MODULE)
		{
			entries[i].rank = have ? rank : 0;
			continue;
		}
		if (!have || GroupKey (i) != key)
		{
			rank++;
			key = GroupKey (i);
			have = 1;
		}
		entries[i].rank = rank;
	}
	for (i = 0; i < num_entries; i++)	// a module source at the end of the list, and a list of module sources only
	{
		if (entries[i].kind != KP_ASSETSOURCE_MODULE)
			last_rank = entries[i].rank;
		else if (entries[i].rank == 0)
			entries[i].rank = last_rank;
	}
}

// removes a registration: it is not called again and its entries are out of the list; a game-folder change cannot be
// running, the sound thread is waited for first
static void RemoveRegistration (registration_t *r)
{
	if (assembled)
	{
		Changing ();
		DropEntries (r->handle);
		Renumber ();
	}
	r->handle = 0;
}

// a module's Shutdown has ended: its registrations and their entries are removed (KP_ModulesAddDetach)
static void RemoveModule (int module)
{
	int		i, n = 0;

	for (i = 0; i < num_regs; i++)
	{
		if (regs[i].handle && regs[i].module == module)
		{
			RemoveRegistration (&regs[i]);
			n++;
		}
	}
	if (!calls)
		CompactRegs ();
	if (n > 0)
		Com_DPrintf ("asset sources: %d registrations of module %d removed\n", n, module);
}

int KP_AssetSourcesAdd (const kpassetsources_t *reg, void *user)
{
	registration_t	*r;

	if (!reg)
	{
		Com_Printf ("asset sources: a registration of no call is refused\n");
		return 0;
	}
	if (reg->size < (int)MEMBER_END (kpassetsources_t, AssetSourcesAssembling) || reg->size > (int)sizeof (*reg))
	{
		Com_Printf ("asset sources: a registration of size %i is refused (%i to %i)\n", reg->size,
			(int)MEMBER_END (kpassetsources_t, AssetSourcesAssembling), (int)sizeof (*reg));
		return 0;
	}
	if (!reg->AssetSourcesAssembling)
	{
		Com_Printf ("asset sources: a registration with no AssetSourcesAssembling is refused\n");
		return 0;
	}
	if (!calls)		// an assembly or a call counts on the indexes staying put
		CompactRegs ();
	if (num_regs == MAX_REGISTRATIONS)
	{
		Com_Printf ("asset sources: the table holds %i registrations, one more is not added\n", MAX_REGISTRATIONS);
		return 0;
	}
	if (!detach_added)
	{
		KP_ModulesAddDetach (RemoveModule);
		detach_added = 1;
	}
	r = &regs[num_regs++];
	r->Assembling = reg->AssetSourcesAssembling;
	r->user = user;
	r->module = KP_ModuleCalling ();
	r->handle = ++last_handle;
	return r->handle;
}

void KP_AssetSourcesRemove (int handle)
{
	int		i;

	if (calls)
	{
		Com_Printf ("asset sources: a registration is not removed during an assembly or a source's call\n");
		return;
	}
	for (i = 0; i < num_regs; i++)
	{
		if (handle && regs[i].handle == handle)
		{
			RemoveRegistration (&regs[i]);
			CompactRegs ();
			return;
		}
	}
}

// ---- the assembled list ----

// the list, as upstream has laid it down; 0 when it does not fit
static int LoadUpstream (void)
{
	kpupstreamentry_t	u;
	entry_t				*e;
	int		i, n = upstream ? upstream->Count () : 0;

	if (n > MAX_ENTRIES)
	{
		Com_Printf ("asset sources: upstream has %d entries, more than the list's %d: no list is made\n", n, MAX_ENTRIES);
		return 0;
	}
	for (i = 0; i < n; i++)
	{
		memset (&u, 0, sizeof(u));
		upstream->Get (i, &u);
		e = &entries[i];
		memset (e, 0, sizeof(*e));
		e->kind = u.kind;
		e->key = u.group;
		e->origin = u.origin;
		e->entry = u.entry;
		memcpy (e->folder, u.folder, sizeof(e->folder));
		memcpy (e->name, u.name, sizeof(e->name));
		e->folder[sizeof(e->folder) - 1] = 0;
		e->name[sizeof(e->name) - 1] = 0;
	}
	num_entries = n;
	num_module_sources = 0;
	return 1;
}

// calls one registration's AssetSourcesAssembling
static void CallAssembling (const registration_t *r)
{
	assembling_handle = r->handle;
	calling_label = NULL;
	calls++;
	r->Assembling (r->user);
	calls--;
	assembling_handle = 0;
}

// a refusal of an insert or a move during an assembly: counted for the assembly's event, answers 0
static int Refused (void)
{
	last_stats.refused++;
	return 0;
}

// the counts of the assembly that has just been laid down
static void CountList (void)
{
	int		i;

	last_stats.entries = num_entries;
	last_stats.modules = num_module_sources;
	for (i = 0; i < num_entries; i++)
	{
		if (!entries[i].owner)
			continue;
		if (entries[i].kind == KP_ASSETSOURCE_FOLDER)
			last_stats.folders++;
		else if (entries[i].kind == KP_ASSETSOURCE_PACK)
			last_stats.packs++;
	}
	for (i = 0; i < num_regs; i++)
	{
		if (regs[i].handle)
			last_stats.registrations++;
	}
}

void FS_SourcesStats (fssourcesstats_t *stats)
{
	*stats = last_stats;
}

void FS_AssembleSources (void)
{
	int		i, n;
	double	t0;

	if (calls)
	{
		Com_Printf ("asset sources: an assembly is not started during an assembly or a source's call\n");
		return;
	}
	memset (&last_stats, 0, sizeof(last_stats));
	if (NothingToAssemble ())
		return;
	t0 = KPLog_Time ();
	last_stats.ran = 1;
	Changing ();
	assembled = 0;
	ClearEntries ();
	if (!num_regs || !LoadUpstream ())
	{
		last_stats.ms = KPLog_Time () - t0;
		return;
	}
	Renumber ();
	assembled = 1;
	// a registration made during the calls takes part at the next assembly; none is removed during them
	n = num_regs;
	assembling = 1;
	for (i = 0; i < n; i++)
		CallAssembling (&regs[i]);
	assembling = 0;
	CountList ();
	last_stats.ms = KPLog_Time () - t0;
}

void FS_SourcesDrop (void)
{
	if (!assembled)
		return;
	Changing ();
	assembled = 0;
	ClearEntries ();
}

// ---- the operations of AssetSourcesAssembling ----

static int OriginOK (int origin)
{
	return origin == KP_ORIGIN_SERVER || origin == KP_ORIGIN_LOCAL;
}

// 1 when the call is made inside AssetSourcesAssembling; else a developer line
static int InAssembly (const char *what)
{
	if (assembling && assembling_handle)
		return 1;
	Com_DPrintf ("asset sources: %s is refused outside AssetSourcesAssembling\n", what);
	return 0;
}

// 1 when an entry may go in at index
static int RoomAt (int index)
{
	if (index < 0 || index > num_entries)
	{
		Com_Printf ("asset sources: index %d is outside the list (0 to %d)\n", index, num_entries);
		return 0;
	}
	if (num_entries == MAX_ENTRIES)
	{
		Com_Printf ("asset sources: the list holds %d entries, one more is not added\n", MAX_ENTRIES);
		return 0;
	}
	return 1;
}

// puts the entry in at index
static void PutIn (int index, const entry_t *e)
{
	Changing ();	// a source may have started a sound whose thread walks the list
	memmove (&entries[index + 1], &entries[index], (size_t)(num_entries - index) * sizeof(entries[0]));
	entries[index] = *e;
	entries[index].owner = assembling_handle;
	if (e->kind == KP_ASSETSOURCE_MODULE)
		num_module_sources++;
	num_entries++;
	Renumber ();
}

int KP_AssetSourceCount (void)
{
	return assembling && assembling_handle ? num_entries : 0;
}

// the member of info, when its size reaches it
#define INFO_FILL(info, m, value)	do { if ((info)->size >= (int)MEMBER_END (kpassetsourceinfo_t, m)) (info)->m = (value); } while (0)

int KP_AssetSourceInfo (int index, kpassetsourceinfo_t *info)
{
	const entry_t	*e;

	if (!InAssembly ("KP_AssetSourceInfo") || !info || index < 0 || index >= num_entries)
		return 0;
	if (info->size < (int)MEMBER_END (kpassetsourceinfo_t, kind))
		return 0;
	e = &entries[index];
	INFO_FILL (info, kind, e->kind);
	INFO_FILL (info, rank, e->rank);
	INFO_FILL (info, origin, e->kind == KP_ASSETSOURCE_MODULE ? 0 : e->origin);
	INFO_FILL (info, owner, e->owner);
	if (info->size >= (int)MEMBER_END (kpassetsourceinfo_t, folder))
	{
		memset (info->folder, 0, sizeof(info->folder));		// the text, then zero to the end
		snprintf (info->folder, sizeof(info->folder), "%s", e->folder);
	}
	if (info->size >= (int)MEMBER_END (kpassetsourceinfo_t, name))
	{
		memset (info->name, 0, sizeof(info->name));
		snprintf (info->name, sizeof(info->name), "%s", e->kind == KP_ASSETSOURCE_MODULE ? e->label : e->name);
	}
	if (info->size >= (int)MEMBER_END (kpassetsourceinfo_t, prefix))
	{
		memset (info->prefix, 0, sizeof(info->prefix));
		snprintf (info->prefix, sizeof(info->prefix), "%s", e->prefix);
	}
	return 1;
}

// 1 when label is 1 to MAX_LABEL printable characters without spaces
static int LabelOK (const char *label)
{
	size_t	i, n;

	if (!label)
		return 0;
	n = strlen (label);
	if (n == 0 || n > MAX_LABEL)
		return 0;
	for (i = 0; i < n; i++)
	{
		if ((unsigned char)label[i] <= ' ' || (unsigned char)label[i] >= 127)
			return 0;
	}
	return 1;
}

// 1 when prefix is a name filter: up to MAX_PREFIX printable characters, none of backslash or ':', no "..", no leading '/'
static int PrefixOK (const char *prefix)
{
	size_t	i, n = strlen (prefix);

	if (n > MAX_PREFIX || prefix[0] == '/' || strstr (prefix, ".."))
		return 0;
	for (i = 0; i < n; i++)
	{
		if ((unsigned char)prefix[i] < ' ' || (unsigned char)prefix[i] >= 127 || prefix[i] == '\\' || prefix[i] == ':')
			return 0;
	}
	return 1;
}

// the source struct as the module built it: members past its size read as NULL; 0 when refused
static int CopySource (entry_t *e, const kpassetsource_t *source)
{
	if (!source)
	{
		Com_Printf ("asset sources: a source of no struct is refused\n");
		return 0;
	}
	if (source->size < (int)MEMBER_END (kpassetsource_t, Load) || source->size > (int)sizeof (*source))
	{
		Com_Printf ("asset sources: a source of size %i is refused (%i to %i)\n", source->size,
			(int)MEMBER_END (kpassetsource_t, Load), (int)sizeof (*source));
		return 0;
	}
	memcpy (&e->source, source, (size_t)source->size);
	if (source->size < (int)MEMBER_END (kpassetsource_t, Release))
		e->source.Release = NULL;
	if (source->size < (int)MEMBER_END (kpassetsource_t, prefix))
		e->source.prefix = NULL;
	if (!e->source.Has || !e->source.Load)
	{
		Com_Printf ("asset sources: a source with no Has or no Load is refused\n");
		return 0;
	}
	if (!LabelOK (e->source.label))
	{
		Com_Printf ("asset sources: a source's label must be 1 to %d printable characters without spaces\n", MAX_LABEL);
		return 0;
	}
	if (e->source.prefix && !PrefixOK (e->source.prefix))
	{
		Com_Printf ("asset sources: a source's prefix must be at most %d printable characters, with no backslash, ':', \"..\" or leading '/'\n", (int)MAX_PREFIX);
		return 0;
	}
	e->source.size = (int)sizeof (e->source);
	if (e->source.prefix)
		snprintf (e->prefix, sizeof(e->prefix), "%s", e->source.prefix);
	e->source.prefix = NULL;		// the entry's own copy is the prefix
	snprintf (e->label, sizeof(e->label), "%s", e->source.label);
	e->source.label = NULL;		// the entry's own copy is the label
	return 1;
}

static int InsertModuleSource (int index, const kpassetsource_t *source, void *user)
{
	entry_t	e;

	if (!RoomAt (index))
		return 0;
	memset (&e, 0, sizeof(e));
	e.kind = KP_ASSETSOURCE_MODULE;
	if (!CopySource (&e, source))
		return 0;
	if (num_module_sources == MAX_MODULE_SOURCES)
	{
		Com_Printf ("asset sources: the list holds %d modules' sources, one more is not added\n", MAX_MODULE_SOURCES);
		return 0;
	}
	e.user = user;
	PutIn (index, &e);
	return 1;
}

int KP_AssetSourceInsert (int index, const kpassetsource_t *source, void *user)
{
	if (!InAssembly ("KP_AssetSourceInsert"))
		return 0;
	return InsertModuleSource (index, source, user) || Refused ();
}

// a folder or a pack file, opened by upstream's own code with its own checks (the path's too), and put in at index. The entry
// joins the group of its neighbours when both are of one group, else it is a group of its own. It is the list's from then on:
// the list hands it to Unmount when it leaves the list (the next assembly, the drop of the list, its registration's removal)
static int InsertPath (int kind, int index, const char *path, int origin)
{
	kpupstreamentry_t	u;
	entry_t				e;
	const char			*what = kind == KP_ASSETSOURCE_PACK ? "KP_AssetSourceInsertPack" : "KP_AssetSourceInsertFolder";

	if (!RoomAt (index))
		return 0;
	if (!OriginOK (origin))
	{
		Com_Printf ("asset sources: origin %d is refused (%d server, %d local)\n", origin, KP_ORIGIN_SERVER, KP_ORIGIN_LOCAL);
		return 0;
	}
	if (!path || !upstream || !upstream->Mount)
	{
		Com_Printf ("asset sources: %s has no path to open\n", what);
		return 0;
	}
	memset (&u, 0, sizeof(u));
	if (!upstream->Mount (kind, path, origin == KP_ORIGIN_SERVER, &u))
		return 0;
	memset (&e, 0, sizeof(e));
	e.kind = kind;
	e.key = --last_group;
	e.joins = 1;
	e.entry = u.entry;
	e.all_server = origin == KP_ORIGIN_SERVER;
	e.origin = e.all_server ? KP_ORIGIN_SERVER : u.origin;
	// the precision is for gcc: u.folder is longer than e.name, and -Wformat-truncation does not accept a bare "%s"
	snprintf (e.name, sizeof(e.name), "%.*s", (int)sizeof(e.name) - 1, kind == KP_ASSETSOURCE_PACK ? u.name : u.folder);
	PutIn (index, &e);
	return 1;
}

int KP_AssetSourceInsertFolder (int index, const char *path, int origin)
{
	if (!InAssembly ("KP_AssetSourceInsertFolder"))
		return 0;
	return InsertPath (KP_ASSETSOURCE_FOLDER, index, path, origin) || Refused ();
}

int KP_AssetSourceInsertPack (int index, const char *path, int origin)
{
	if (!InAssembly ("KP_AssetSourceInsertPack"))
		return 0;
	return InsertPath (KP_ASSETSOURCE_PACK, index, path, origin) || Refused ();
}

static int MoveEntry (int from, int to)
{
	entry_t	e;

	if (from < 0 || from >= num_entries || to < 0 || to >= num_entries)
	{
		Com_Printf ("asset sources: a move from %d to %d is outside the list (0 to %d)\n", from, to, num_entries - 1);
		return 0;
	}
	if (from == to)
		return 1;
	Changing ();	// a source may have started a sound whose thread walks the list
	e = entries[from];
	if (from < to)
		memmove (&entries[from], &entries[from + 1], (size_t)(to - from) * sizeof(entries[0]));
	else
		memmove (&entries[to + 1], &entries[to], (size_t)(from - to) * sizeof(entries[0]));
	entries[to] = e;
	Renumber ();
	return 1;
}

int KP_AssetSourceMove (int from, int to)
{
	if (!InAssembly ("KP_AssetSourceMove"))
		return 0;
	return MoveEntry (from, to) || Refused ();
}

// 1 when the entry at index may join the group of the entry at with
static int CanJoin (int index, int with)
{
	if (index < 0 || index >= num_entries || with < 0 || with >= num_entries)
		Com_Printf ("asset sources: a join of %d with %d is outside the list (0 to %d)\n", index, with, num_entries - 1);
	else if (index == with)
		Com_Printf ("asset sources: entry %d cannot join its own group\n", index);
	else if (entries[index].kind == KP_ASSETSOURCE_MODULE || !entries[index].owner)
		Com_Printf ("asset sources: entry %d is not a folder or pack a module inserted, its group is not changed\n", index);
	else if (entries[with].kind == KP_ASSETSOURCE_MODULE)
		Com_Printf ("asset sources: entry %d is a module source, it has no group to join\n", with);
	else
		return 1;
	return 0;
}

// the entry at index takes the group of the entry at with; it then anchors an insert between two of its group
static int JoinEntry (int index, int with)
{
	if (!CanJoin (index, with))
		return 0;
	Changing ();	// a source may have started a sound whose thread walks the list
	entries[index].key = GroupKey (with);
	entries[index].joins = 0;
	Renumber ();
	return 1;
}

int KP_AssetSourceJoin (int index, int with)
{
	if (!InAssembly ("KP_AssetSourceJoin"))
		return 0;
	return JoinEntry (index, with) || Refused ();
}

// ---- lookups ----

// the read a call is given: the sources from start on. The pointer is the serial, which only the top of the stack matches
static const kpassetread_t *PushRead (int start)
{
	readframe_t	*f;

	if (read_depth == MAX_READS)
	{
		Com_Printf ("asset sources: a chain of reads of %d is refused\n", MAX_READS);
		return NULL;
	}
	f = &reads[read_depth++];
	f->start = start;
	if (++last_serial == 0)
		last_serial = 1;
	f->serial = last_serial;
	return (const kpassetread_t *)f->serial;
}

static void PopRead (void)
{
	read_depth--;
}

// the entry's Has, with the read of the sources after it
static int CallHas (int index, const char *name, int *length)
{
	const entry_t	*e = &entries[index];
	const kpassetread_t	*read = PushRead (index + 1);
	const char		*was = calling_label;
	int		origin;

	if (!read)
		return -1;
	calling_label = e->label;
	calls++;
	origin = e->source.Has (e->user, name, read, length);
	calls--;
	calling_label = was;
	PopRead ();
	return origin;
}

// the answer of a module source's Has: 1 it has the name, 0 it has not (or it is a server's asset of a name that is not seen),
// -1 the answer is refused
static int HasModule (int index, const char *name, int flags, fssourcehit_t *hit)
{
	int		length = 0;
	int		origin = CallHas (index, name, &length);

	if (origin == 0)
		return 0;
	if (origin < 0 || !OriginOK (origin) || length < 0 || length > KP_ASSET_MAX_LENGTH)
	{
		Com_Printf ("asset sources: %s answered origin %d and length %d for %s: refused\n", entries[index].label, origin,
			length, name);
		return -1;
	}
	if (origin == KP_ORIGIN_SERVER && !upstream->ServerSeen (name, (flags & FS_SRC_CONFIG) != 0))
		return 0;
	hit->length = length;
	hit->origin = origin;
	return 1;
}

// the answer of one of upstream's entries
static int HasUpstream (int index, const char *name, int flags, fssourcehit_t *hit)
{
	const entry_t	*e = &entries[index];
	int		config = (flags & FS_SRC_CONFIG) != 0;
	int		length = 0;
	int		origin;

	// a folder inserted as a server's has the names a download writes, as a pack of the kind is filtered to them
	if (e->all_server && e->kind == KP_ASSETSOURCE_FOLDER && !upstream->ServerSeen (name, config))
		return 0;
	origin = upstream->Has (e->entry, name, config, &length);
	if (origin == 0)
		return 0;
	hit->length = length;
	hit->origin = e->all_server ? KP_ORIGIN_SERVER : origin;
	return 1;
}

// 1 when name is one a module source may be asked
static int NameOK (const char *name)
{
	return upstream && upstream->NameOK && upstream->NameOK (name);
}

// 1 when the module entry is asked for name: it has no prefix, or name begins with it (case aside)
static int PrefixMatches (const entry_t *e, const char *name)
{
	return !e->prefix[0] || !Q_strncasecmp ((char *)name, (char *)e->prefix, (int)strlen (e->prefix));
}

// the first source from start on that has name (FS_SRC_*): 1 found, 0 not, FS_SRC_ONMAIN: the thread meets a module source first
static int LookupFrom (int start, const char *name, int flags, fssourcehit_t *hit)
{
	int		i, r;
	int		ok = !(flags & FS_SRC_NOMODULE) && NameOK (name);

	for (i = start; i < num_entries; i++)
	{
		if (entries[i].kind == KP_ASSETSOURCE_MODULE)
		{
			if (ok && !PrefixMatches (&entries[i], name))	// before any stop or call: the thread passes it
				continue;
			if (ok && (flags & FS_SRC_THREAD))
				return FS_SRC_ONMAIN;
			r = ok && upstream ? HasModule (i, name, flags, hit) : 0;
		}
		else
			r = upstream ? HasUpstream (i, name, flags, hit) : 0;
		if (r < 0)
			return 0;
		if (r > 0)
		{
			hit->index = i;
			hit->kind = entries[i].kind;
			hit->rank = entries[i].rank;
			hit->entry = entries[i].kind == KP_ASSETSOURCE_MODULE ? NULL : entries[i].entry;
			return 1;
		}
	}
	return 0;
}

/*
The first source with name. With FS_SRC_THREAD (the sound loader thread) the walk calls no module code and reads or sets neither
the guard, the read stack nor the debug line: it prints nothing. It reads assembled, num_entries, upstream and each entry's kind,
record and prefix. The main thread changes those only after Changing () has waited for the thread (assembly, a registration's removal,
the drop of the list), and upstream's list is set once; upstream->Has is silent and writes nothing.
*/
int FS_SourcesLookup (const char *name, int flags, fssourcehit_t *hit)
{
	if (!assembled)
		return 0;
	if (!(flags & FS_SRC_THREAD) && FS_SourcesRefuse (name))
		return 0;
	return LookupFrom (0, name, flags, hit);
}

int FS_SourcesOrigin (const fssourcehit_t *hit, const char *name)
{
	if (hit->kind != KP_ASSETSOURCE_FOLDER || hit->origin == KP_ORIGIN_SERVER || !upstream || !upstream->Origin)
		return hit->origin;
	return upstream->Origin (hit->entry, name);
}

int FS_SourcesAt (int index, fssourcehit_t *at, const char **label, const char **prefix)
{
	const entry_t	*e;

	if (!assembled || index < 0 || index >= num_entries)
		return 0;
	e = &entries[index];
	memset (at, 0, sizeof(*at));
	at->index = index;
	at->kind = e->kind;
	at->rank = e->rank;
	at->origin = e->kind == KP_ASSETSOURCE_MODULE ? 0 : e->origin;
	at->entry = e->kind == KP_ASSETSOURCE_MODULE ? NULL : e->entry;
	*label = e->kind == KP_ASSETSOURCE_MODULE ? e->label : NULL;
	*prefix = e->kind == KP_ASSETSOURCE_MODULE ? e->prefix : NULL;
	return 1;
}

static void *AllocMalloc (int length)
{
	char	*p = malloc ((size_t)length + 1);

	if (p)
		p[length] = 0;
	else
		Com_Printf ("asset sources: no memory for %d bytes\n", length);
	return p;
}

// the bytes of a module's asset, as Load gives them: checked against what Has said, copied once into Alloc's block, released
int FS_SourcesLoadModule (const fssourcehit_t *hit, const char *name, void *(*Alloc) (int length), kpasset_t *asset)
{
	const entry_t	*e;
	const kpassetread_t	*read;
	const char		*was = calling_label;
	kpasset_t		given;
	void	*copy = NULL;
	int		ok;

	memset (asset, 0, sizeof(*asset));
	if (hit->index < 0 || hit->index >= num_entries || entries[hit->index].kind != KP_ASSETSOURCE_MODULE)
		return 0;
	e = &entries[hit->index];
	read = PushRead (hit->index + 1);
	if (!read)
		return 0;
	memset (&given, 0, sizeof(given));
	calling_label = e->label;
	calls++;
	ok = e->source.Load (e->user, name, read, &given);
	calls--;
	PopRead ();
	if (!ok)
	{
		calling_label = was;
		Com_Printf ("asset sources: %s has %s but cannot load it\n", e->label, name);
		return 0;
	}
	if (given.length != hit->length || given.origin != hit->origin || !OriginOK (given.origin)
		|| (given.length > 0 && !given.data))
	{
		Com_Printf ("asset sources: %s loaded %s as length %d origin %d, not the length %d origin %d it had: refused\n",
			e->label, name, given.length, given.origin, hit->length, hit->origin);
		ok = 0;
	}
	else
	{
		copy = Alloc (given.length);
		if (copy && given.length > 0)
			memcpy (copy, given.data, (size_t)given.length);
		ok = copy != NULL;
	}
	if (e->source.Release)
	{
		calls++;
		e->source.Release (e->user, &given);
		calls--;
	}
	calling_label = was;
	if (!ok)
		return 0;
	asset->data = copy;
	asset->length = hit->length;
	asset->origin = hit->origin;
	return 1;
}

int FS_SourcesLoad (const fssourcehit_t *hit, const char *name, kpasset_t *asset)
{
	kpasset_t	got;

	memset (asset, 0, sizeof(*asset));
	if (hit->index < 0 || hit->index >= num_entries)
		return 0;
	if (hit->kind == KP_ASSETSOURCE_MODULE)
		return FS_SourcesLoadModule (hit, name, AllocMalloc, asset);
	memset (&got, 0, sizeof(got));
	if (!upstream || !upstream->Read (hit->entry, name, &got))
		return 0;
	got.origin = FS_SourcesOrigin (hit, name);
	*asset = got;
	return 1;
}

// ---- the read of the sources after the one asked ----

// the frame of the read when it is the one given to the call now running, else NULL
static const readframe_t *TopRead (const kpassetread_t *read, const char *what)
{
	if (read_depth > 0 && (uintptr_t)read == reads[read_depth - 1].serial)
		return &reads[read_depth - 1];
	Com_DPrintf ("asset sources: %s with a read that is not the one given to the call now running finds nothing\n", what);
	return NULL;
}

int KP_AssetHas (const kpassetread_t *read, const char *name, int *length)
{
	const readframe_t	*f = TopRead (read, "KP_AssetHas");
	fssourcehit_t		hit;

	if (!f || !name || !length || !LookupFrom (f->start, name, 0, &hit) || hit.length < 0)
		return 0;
	*length = hit.length;
	return FS_SourcesOrigin (&hit, name);
}

int KP_AssetRank (const kpassetread_t *read, const char *name)
{
	const readframe_t	*f = TopRead (read, "KP_AssetRank");
	fssourcehit_t		hit;

	if (!f || !name || !LookupFrom (f->start, name, 0, &hit) || hit.length < 0)
		return 0;
	return hit.rank;
}

int KP_AssetRead (const kpassetread_t *read, const char *name, kpasset_t *asset)
{
	const readframe_t	*f = TopRead (read, "KP_AssetRead");
	fssourcehit_t		hit;

	if (!asset)
		return 0;
	memset (asset, 0, sizeof(*asset));
	if (!f || !name || LookupFrom (f->start, name, 0, &hit) != 1)
		return 0;
	return FS_SourcesLoad (&hit, name, asset);
}

void KP_AssetFree (kpasset_t *asset)
{
	if (!asset)
		return;
	free ((void *)asset->data);
	memset (asset, 0, sizeof(*asset));
}
