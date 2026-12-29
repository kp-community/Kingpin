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
 * kpassets_fs.h: the engine's own side of the asset sources (qcommon/kpassets.h): the list the file system hands over, the
 * reads of its entries, and the walk of the assembled list. Only files.c, kpassets.c, common.c and the tests include it; it is
 * no part of the extension point and may change at any time without an entry in DOWNSTREAM.md.
 */
#ifndef KPASSETS_FS_H
#define KPASSETS_FS_H

#include "kpassets.h"

// one entry of upstream's own list (a folder or a pack of the search path), as the file system describes it
typedef struct
{
	int		kind;				// KP_ASSETSOURCE_FOLDER or KP_ASSETSOURCE_PACK
	int		group;				// 0 or more: the entries of one game folder (its packs and its folders) share it
	int		origin;				// KP_ORIGIN_SERVER when all of the entry is a server's, else KP_ORIGIN_LOCAL
	char	folder[128];		// the game folder's name; for a folder a module named, its last path component
	char	name[64];			// a pack's file name; "" for a folder
	void	*entry;				// the file system's own record, handed back to Has and Read
} kpupstreamentry_t;

// the file system's side of the list (files.c sets it): the list it has laid down, the reads of one entry, its name rule and the
// opening of the folders and packs a module names
typedef struct
{
	int		(*Count) (void);										// the entries, in the order they are searched
	void	(*Get) (int index, kpupstreamentry_t *entry);			// entry 0 to Count () - 1
	// 0, or the origin of the file in entry (KP_ORIGIN_SERVER for a pack that arrived by download, else KP_ORIGIN_LOCAL); *length
	// set (-1: it cannot be told). config: the config files of a downloaded pack count too. The sound loader thread calls it
	// too, so it prints nothing, writes no global and is safe to run beside the main thread's own lookups
	int		(*Has) (void *entry, const char *name, int config, int *length);
	int		(*Origin) (void *entry, const char *name);				// main thread: the origin of the loose file Has found (the download rule)
	int		(*Read) (void *entry, const char *name, kpasset_t *asset);	// 1: asset holds a malloc block, the caller's to free
	int		(*NameOK) (const char *name);							// 1 when a module source may be asked for name (a game name)
	int		(*ServerSeen) (const char *name, int config);			// 1 when a server-origin module asset of this name is found: a type the game
																	// downloads, and with config a config file too
	// opens a folder or a pack file a module named, with its own checks (a line says why not); 1 and *entry filled, the
	// caller's until it hands it back to Unmount. server: every file of it is a server's (a pack is filtered as one that
	// arrived by download)
	int		(*Mount) (int kind, const char *path, int server, kpupstreamentry_t *entry);
	void	(*Unmount) (void *entry);								// closes and frees what Mount opened
} fsupstream_t;

// where a lookup found a name
typedef struct
{
	int		index;				// in the assembled list
	int		kind;				// KP_ASSETSOURCE_*
	int		rank;
	int		length;				// -1: an upstream file whose length cannot be told
	int		origin;				// KP_ORIGIN_*; of a loose file, KP_ORIGIN_LOCAL until FS_SourcesOrigin works it out
	void	*entry;				// an upstream entry's own record (kpupstreamentry_t.entry); NULL for a module source
} fssourcehit_t;

#define FS_SRC_CONFIG		1	// FS_SourcesLookup: the config files of a downloaded pack, and of a server's module asset, are found too
#define FS_SRC_NOMODULE		2	// module sources are not asked (the streamed opens)
#define FS_SRC_THREAD		4	// the sound loader thread: no module code, no guard, no line; the walk stops at a module source
#define FS_SRC_ONMAIN		(-1)	// FS_SourcesLookup with FS_SRC_THREAD: a module source comes before a hit: the main thread loads

void	FS_SourcesSetUpstream (const fsupstream_t *upstream);	// files.c: the list and its reads; NULL: no upstream entries
void	FS_AssembleSources (void);	// files.c and common.c: lay down upstream's list and call the registrations
// what the last FS_AssembleSources did, for the fs.sources event (files.c): ran is 0 when it built nothing (no registration, none
// standing, or a call inside an assembly), so there is nothing to tell
typedef struct
{
	int		ran;			// 1 when the assembly ran
	int		entries;		// the list's size
	int		modules;		// module sources in it
	int		folders;		// folders and packs the registrations inserted
	int		packs;
	int		registrations;	// registrations called
	int		refused;		// inserts and moves refused during it
	double	ms;				// seconds the assembly took: upstream's list and the registrations' calls
} fssourcesstats_t;
void	FS_SourcesStats (fssourcesstats_t *stats);
void	FS_SourcesDrop (void);		// files.c: there is no assembled list (before upstream's entries are freed); what modules mounted is unmounted
int		FS_SourcesActive (void);	// 1 while there is an assembled list
int		FS_SourcesBusy (void);		// 1 during an assembly, a source's call or the modules' notification: a game-folder change is refused
int		FS_SourcesRefuse (const char *name);	// 1 (and a developer line) when busy: a lookup of name finds nothing
void	FS_SourcesSetChangeHook (void (*before_change) (void));	// files.c: S_AsyncWait, before any change to the list; NULL: no call
void	FS_SourcesReset (void);		// no lookup or assembly is running (after an error's jump)

#define FS_RA_GO		1	// FS_SourcesReassembly: assemble
#define FS_RA_LATER		2	// not yet open: the start-up assembly takes it in
#define FS_RA_REFUSED	0	// *problem says why
// the tests of a reassembly, in order (busy, not yet open, quit, notifying, client, nothing registered); client is the
// client's answer (CL_SourcesProblem, NULL: none), which files.c passes in so the core makes no client call. *problem is
// the reason, set for FS_RA_LATER too; it prints nothing
int	FS_SourcesReassembly (const char *client, const char **problem);
void	FS_SourcesNotifying (int on);	// files.c: 1 while the modules are told of a change (a reassembly is refused), 0 after; counts
void	FS_SourcesOpen (int open);		// common.c: 1 after start-up's second assembly; 0 before the modules' Shutdown calls

// the first source with name, from the front of the list (flags: FS_SRC_*): 1 and hit, or 0 (not found, busy, or a source's
// answer refused); with FS_SRC_THREAD FS_SRC_ONMAIN too
int		FS_SourcesLookup (const char *name, int flags, fssourcehit_t *hit);
// the origin of the file a hit found: what the lookup said, and for a loose file of upstream's the download rule. Main thread
int		FS_SourcesOrigin (const fssourcehit_t *hit, const char *name);
// the bytes of a hit: asset holds a malloc block, the caller's to free (KP_AssetFree); 0 when the source cannot give them
// as it said (a line is printed)
int		FS_SourcesLoad (const fssourcehit_t *hit, const char *name, kpasset_t *asset);
// FS_SourcesLoad for a module source's hit, the bytes copied once, straight into the block Alloc (length) gives (not NULL), the
// caller's to free; the file system's loads use it with the zone
int		FS_SourcesLoadModule (const fssourcehit_t *hit, const char *name, void *(*Alloc) (int length), kpasset_t *asset);
// the entry at index of the assembled list, for the path command: 1 and at filled (origin: the entry's, KP_ORIGIN_SERVER when all
// of it is a server's), label a module source's label (else NULL), prefix its name prefix (""
// for all names; NULL for the rest, as label is); 0 past the end
int		FS_SourcesAt (int index, fssourcehit_t *at, const char **label, const char **prefix);

#endif	// KPASSETS_FS_H
