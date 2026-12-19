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
 * kpassets.h: the asset sources (provisional).
 *
 * The engine resolves an asset (a map, model, image, sound, script or any other file it reads by name through its
 * file system) by asking a list of sources in order; the first that has the name supplies it. Upstream's sources are
 * the folders and pack files of the search path. A module inserts sources of its own into the list and reorders it,
 * upstream's sources and its own alike. A source supplies assets of any type, and may build an asset in memory that
 * exists in no file. A source placed before another overrides the files of the other.
 *
 * Assembly: the list is built again at each assembly: twice at start-up (after the modules' Startup calls, before
 * default.cfg and the modules' defaults files run; and after config.cfg and the command line's early commands have
 * run, before the server and the client start), and at every change of the game folder, after upstream has laid down
 * the new game folder's folders and packs and before anything is loaded from them (so before the renderer parts'
 * AssetSourcesChanged and the engine parts' GameFolderChanged). Upstream lays down its own sources in its own order,
 * then calls each registration's AssetSourcesAssembling. A module inserts and moves sources only there. What modules
 * inserted does not carry over: a module inserts it again at each assembly. A registration made after the first
 * assembly takes part from the next. Assembly does not nest: a change of the game folder asked for during an assembly
 * or during a source's call is refused, with one line.
 *
 * In AssetSourcesAssembling: KP_AssetSourceCount and KP_AssetSourceInfo give the list as it stands, index 0 first
 * (asked first). KP_AssetSourceInsert puts a module's source at index (0 to the count: 0 first, the count last), and the
 * entries from index on move down one. KP_AssetSourceInsertFolder and KP_AssetSourceInsertPack do the same with a
 * folder or a pack file, read by upstream as its own (a pack is checked as upstream's are; a folder is not searched
 * for packs; neither is listed, nor searched for the game library). Their origin is KP_ORIGIN_LOCAL, for upstream's
 * own rules (a loose file of a name a download writes, and a pack with a download marker, are a server's), or
 * KP_ORIGIN_SERVER, for an entry that holds what a server sent: every asset of it is then KP_ORIGIN_SERVER, and a pack
 * is filtered as a pack that arrived by download. KP_AssetSourceMove takes the entry at from out and puts it at to
 * (both counted before the move). Nothing removes an upstream source. The list holds at most 512 entries, of which at
 * most 32 are modules' sources; an insert past either is refused. Outside AssetSourcesAssembling these calls do nothing
 * and return 0 (KP_AssetSourceCount 0).
 *
 * Lookups: a source is asked Has (name, read, &length) first. 0: it has no asset of that name, and the next source is
 * asked. Otherwise the return value is the origin Load will declare and *length the asset's length, and the lookup has
 * found the asset here: no later source is asked for this lookup. Has answers existence and length tests (whether a
 * file is there, how long it is, its rank, whether to download it), often and with names from a server, so it is
 * cheap: a table lookup; a source that builds an asset in memory builds it once and keeps it. When the bytes are
 * needed, Load (name, read, asset) is called once, fills asset (data, length, origin) and returns 1; 0 when it cannot
 * after all. Has and Load agree: Load gives the same length and the same origin as Has gave. A Load that returns 0, or
 * a length or an origin other than the ones Has gave, leaves the asset missing for that lookup, with one line, and no
 * later source is asked. Upstream copies the bytes into its own buffer before Load's caller gets them, then calls
 * Release (asset) once, if the source has one; with no Release the bytes are the source's for as long as the source is
 * in a list.
 *
 * Origin: KP_ORIGIN_SERVER, what a server could have sent; KP_ORIGIN_LOCAL, the installation and the player's own
 * files; 0 is no origin. A source declares, for each asset, an origin no more trusted than the least trusted data the
 * asset was made from (KP-RFC 0001 section 11). An asset built from, or copied out of, what a server sent, or out of an
 * asset a read returned with KP_ORIGIN_SERVER, is KP_ORIGIN_SERVER. The origin is the one Has declares; Load must
 * declare the same. The engine acts on the declared origin as on a file's: exec runs a KP_ORIGIN_SERVER asset as server
 * text; a module source's KP_ORIGIN_SERVER asset of a type the game does not download (a script, a config) is found
 * only by exec, as the files of a pack that arrived by download are. Moving a source changes no asset's origin.
 *
 * Reading other sources: a source that makes an asset from another reads it with KP_AssetRead (read, name, asset),
 * or tests it with KP_AssetHas (read, name, &length), through the read its Has or Load was given. The read asks only the
 * sources after the one being asked, never that source or any before it, and does not consult links; it is an ordinary
 * lookup, so it does not see the config files of a pack that arrived by download, and it applies the rule above. It
 * gives the bytes in upstream's memory with their origin (free them with KP_AssetFree); the source declares for what it
 * makes the lesser of that origin and its own data's. A source that passes a read's bytes on as its own Load's gives
 * them back in its Release with KP_AssetFree. KP_AssetRead returns 1 and fills asset, or 0 (not found, or read is not
 * the one given to the call now running). While a source's Has or Load runs, the engine's own lookups (FS_LoadFile and
 * the rest) find nothing and print a developer line: a source reads other sources only through its read, so that no
 * source is asked again by its own lookup and every origin it reads is known to it. Lookups during
 * AssetSourcesAssembling are refused the same way.
 *
 * Registration: KP_AssetSourcesAdd, with the struct begun by KPASSETSOURCES_INIT; the table keeps a copy. A module makes
 * its registrations in its start-up-list calls (KP-RFC 0001 section 8.2) and uses what it registered later through the
 * handle; a registration made outside the modules' calls is upstream's own: it belongs to no module and is not removed
 * at a module's Shutdown call. A member that does not lie within size reads as NULL. Refused, with one line printed and
 * 0 returned: a size below the end of AssetSourcesAssembling or above sizeof (kpassetsources_t), a NULL
 * AssetSourcesAssembling, and a registration while the table (8) is full. KP_AssetSourceInsert keeps a copy of
 * source; it is refused, with one line and 0, for a size below the end of Release or above sizeof (kpassetsource_t),
 * a NULL Has or Load, and a label that is not 1 to 31 printable characters without spaces. KP_AssetSourceInsertFolder
 * and KP_AssetSourceInsertPack take a path on this computer (with '/', at most MAX_OSPATH - 11 characters, no control
 * characters) and a KP_ORIGIN_* value; the pack is refused when it is not a pack file upstream accepts (the line says
 * why), the folder when it does not exist.
 *
 * Order: the registrations' AssetSourcesAssembling calls in the order they registered (the order of the outside
 * folders in the build input), each seeing the list as the calls before it left it; the last writer wins. Lookups ask
 * the sources in list order. No source can stop a lookup but by having the name. Where upstream does work of its own:
 * its sources are laid down before the first call, and its lookups of links come before every source.
 * What upstream keeps for itself: links (the link command), tried before every source; every write (config, saves,
 * screenshots, demos, downloads) goes to the game folder as before, never through a source; the game library is found
 * only in upstream's own game folders; listings (FS_ListFiles, the dir command, the menus' lists, the music check) and
 * the autoexec.cfg probe see only upstream's folders on disk, so a module source's assets are not listed, as a pack's
 * are not; streamed opens (a cinematic, a server's demo playback) do not ask module sources in this version; upstream's
 * sources can be moved but not removed; a server never offers a module source's asset as a download. A module asset
 * that overrides a file of a type the game downloads makes that name one this server does not offer and this client
 * does not fetch: keeping KP-RFC 0001 section 14.1 for that name is then the module's.
 * Ranks: replacements (a .png for a .pcx, an .ogg for a .wav) go by rank. Upstream numbers the ranks again at each
 * assembly so that a game folder with its packs, a folder or pack a module inserted, and an upstream entry moved so
 * that it is adjacent to no entry of its game folder are each a group ranked by its place. A folder or pack inserted
 * between two entries of one group joins that group (an insert does not split a group). A module source has the rank
 * of the group after it (the group before it when it is last).
 * Names: AssetSourcesAssembling is called during the assembly of the list, the asset sources being the subject.
 * The name a source is asked for is a game name: relative, '/' between folders, no "..", ':', '\' or leading '/', at
 * most 63 characters; a lookup of any other name does not ask module sources. Compare names without regard to case,
 * as pack files are searched. An asset under a name upstream's build does not use has a base name that begins with
 * the module's prefix and '_' or '.' (KP-RFC 0001 section 9); overriding one of upstream's or the game's names is
 * allowed. A label begins with the prefix too.
 * Threads: the main thread only. The sound loader thread never asks a module source: a sound whose lookup (its file or
 * its rank) reaches a module source before a hit is loaded on the main thread instead, whole, with the same result.
 * Folders and packs a module inserted are read by upstream's code and the thread reads them. The renderer's image
 * thread reads only files the main thread read for it.
 * Errors: no call (AssetSourcesAssembling, Has, Load, Release) ends by Com_Error, its own or one raised by an upstream
 * function it calls; a source prints its problem once and answers 0.
 * Arguments: user is the registrant's (or the source's), handed back unchanged. name is upstream's, valid during the
 * call only, and often a server's choice (a model, sound or image name it sent, a download, a file a server's text
 * execs): a source treats it as untrusted, checks it against its own table, and never builds a path on this computer
 * from it. In AssetSourcesAssembling the game folder (the game variable, KP_AssetSourceInfo's folder) may be a
 * server's choice too: it has passed upstream's game-folder check, and a module that builds a path from it checks it
 * again. read is valid during the call it was given to only, and only while no call it made is running. length (Has's)
 * is 0 to KP_ASSET_MAX_LENGTH. asset is the source's to fill in Load: data stays valid until Release (or for as long
 * as the source is in a list), length is the length Has gave, data is not NULL when length is above 0, origin is a
 * KP_ORIGIN_* value; anything else (a zero origin included) is refused with one line and the asset is missing. A
 * KP_AssetRead asset is upstream's memory, the module's to free with KP_AssetFree; its bytes may be a server's.
 * Changes during a lookup: KP_AssetSourcesAdd during a lookup takes effect at the next assembly; KP_AssetSourcesRemove
 * during a lookup or an assembly is refused, with one line.
 * Detach: KP_AssetSourcesRemove with the handle KP_AssetSourcesAdd returned: the registration is not called again, and
 * the entries it inserted (sources, folders, packs) are taken out of the list at once; the rest of the order, the moves
 * it made included, stands until the next assembly, and nothing already loaded from its entries is freed or loaded
 * again. When the last registration goes, the order stands until the next assembly, which then leaves upstream's list
 * alone and in its own order. After a module's Shutdown call upstream removes the module's registrations that are left
 * and their entries, so that a module need not remove them there; with the log at debug level it prints one line for
 * each module that had any. A registration that belongs to no module is removed only by KP_AssetSourcesRemove.
 * Cost when unused: with no assembled list (none before the first assembly that has a registration, and none after an
 * assembly that has none), one test for each lookup and at each game-folder change; the search runs as it did. With an
 * assembled list, a lookup walks it and calls Has on the module sources it reaches, and a sound loaded on the loader
 * thread whose lookup meets a module source first is loaded on the main thread instead: with a module's source at
 * index 0, every such sound is.
 * Absence: KP_HAVE_ASSET_SOURCES is defined while these calls exist.
 *
 * Provisional: the declarations above the block marked internal can change with an entry in the change section of
 * DOWNSTREAM.md and no transition period.
 */
#ifndef KPASSETS_H
#define KPASSETS_H

#define KP_HAVE_ASSET_SOURCES	1

#define KP_ORIGIN_SERVER		1			// what a server could have sent; 0 is no origin
#define KP_ORIGIN_LOCAL			2			// the installation and the player's own files; the lesser value is the less trusted
#define KP_ASSET_MAX_LENGTH		0x40000000	// the longest asset a source can supply, in bytes

typedef struct
{
	const void	*data;
	int			length;
	int			origin;			// KP_ORIGIN_*
} kpasset_t;

typedef struct kpassetread_s	kpassetread_t;	// upstream's: the read of the sources after the one asked

// a module's source: copied by KP_AssetSourceInsert
typedef struct
{
	int		size;				// sizeof as the module was built: KPASSETSOURCE_INIT sets it
	const char	*label;			// shown by the path command and in lines about the source: the module's prefix first
	int		(*Has) (void *user, const char *name, const kpassetread_t *read, int *length);	// 0, or the origin (*length set)
	int		(*Load) (void *user, const char *name, const kpassetread_t *read, kpasset_t *asset);	// 1 filled, 0 not
	void	(*Release) (void *user, kpasset_t *asset);	// may be NULL: the bytes are the source's own
} kpassetsource_t;

// begins a kpassetsource_t: { KPASSETSOURCE_INIT, .label = "x_mem", .Has = H, .Load = L }
#define KPASSETSOURCE_INIT	.size = (int)sizeof (kpassetsource_t)

// a module's registration
typedef struct
{
	int		size;				// sizeof as the module was built: KPASSETSOURCES_INIT sets it
	void	(*AssetSourcesAssembling) (void *user);
} kpassetsources_t;

// begins a kpassetsources_t: { KPASSETSOURCES_INIT, .AssetSourcesAssembling = F }
#define KPASSETSOURCES_INIT	.size = (int)sizeof (kpassetsources_t)

int		KP_AssetSourcesAdd (const kpassetsources_t *reg, void *user);	// a handle above 0; 0 when refused (a line is printed)
void	KP_AssetSourcesRemove (int handle);	// not called again, its entries gone; a handle that is not registered is ignored

// what KP_AssetSourceInfo says of an entry
#define KP_ASSETSOURCE_FOLDER	1
#define KP_ASSETSOURCE_PACK		2
#define KP_ASSETSOURCE_MODULE	3

typedef struct
{
	int		size;				// sizeof as the module was built: KPASSETSOURCEINFO_INIT sets it; members past it are left
	int		kind;				// KP_ASSETSOURCE_*
	int		rank;				// the group's rank: higher wins replacements
	int		origin;				// a folder or pack: KP_ORIGIN_SERVER when all of it is a server's (a pack that arrived by
								// download, an entry inserted so); else KP_ORIGIN_LOCAL. A module source: 0
	int		owner;				// what a module inserted: the registration's handle; else 0
	char	folder[128];		// the game folder's name ("main", a mod's); "" for what a module inserted
	char	name[64];			// a pack's file name ("pak0.pak"); a module source's label; "" for a folder
} kpassetsourceinfo_t;

// begins a kpassetsourceinfo_t: { KPASSETSOURCEINFO_INIT }
#define KPASSETSOURCEINFO_INIT	.size = (int)sizeof (kpassetsourceinfo_t)

// AssetSourcesAssembling only; 0 (and nothing done) elsewhere or when refused
int		KP_AssetSourceCount (void);
int		KP_AssetSourceInfo (int index, kpassetsourceinfo_t *info);	// 1 filled; 0 for an index outside the list
int		KP_AssetSourceInsert (int index, const kpassetsource_t *source, void *user);	// 1 inserted at index
int		KP_AssetSourceInsertFolder (int index, const char *path, int origin);	// 1 inserted at index
int		KP_AssetSourceInsertPack (int index, const char *path, int origin);		// 1 inserted at index
int		KP_AssetSourceMove (int from, int to);									// 1 moved

// a source's Has or Load only, with the read it was given
int		KP_AssetHas (const kpassetread_t *read, const char *name, int *length);	// 0, or the origin (*length set)
int		KP_AssetRead (const kpassetread_t *read, const char *name, kpasset_t *asset);	// 1 filled (free it), 0 not found
void	KP_AssetFree (kpasset_t *asset);	// frees what KP_AssetRead gave and clears asset; any time, main thread

// ---- internal: not part of the extension point; may change at any time without an entry in DOWNSTREAM.md ----

// one entry of upstream's own list (a folder or a pack of the search path), as the file system describes it
typedef struct
{
	int		kind;				// KP_ASSETSOURCE_FOLDER or KP_ASSETSOURCE_PACK
	int		group;				// 0 or more: the entries of one game folder (its packs and its folders) share it
	int		origin;				// KP_ORIGIN_SERVER when all of the entry is a server's, else KP_ORIGIN_LOCAL
	char	folder[128];		// the game folder's name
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
void	FS_SourcesDrop (void);		// files.c: there is no assembled list (before upstream's entries are freed); what modules mounted is unmounted
int		FS_SourcesActive (void);	// 1 while there is an assembled list
int		FS_SourcesBusy (void);		// 1 during an assembly or a source's call: a game-folder change is refused
int		FS_SourcesRefuse (const char *name);	// 1 (and a developer line) when busy: a lookup of name finds nothing
void	FS_SourcesSetChangeHook (void (*before_change) (void));	// files.c: S_AsyncWait, before any change to the list; NULL: no call
void	FS_SourcesReset (void);		// no lookup or assembly is running (after an error's jump)

// the first source with name, from the front of the list (flags: FS_SRC_*): 1 and hit, or 0 (not found, busy, or a source's
// answer refused); with FS_SRC_THREAD FS_SRC_ONMAIN too
int		FS_SourcesLookup (const char *name, int flags, fssourcehit_t *hit);
// the origin of the file a hit found: what the lookup said, and for a loose file of upstream's the download rule. Main thread
int		FS_SourcesOrigin (const fssourcehit_t *hit, const char *name);
// the bytes of a hit: asset holds a malloc block, the caller's to free (KP_AssetFree); 0 when the source cannot give them
// as it said (a line is printed)
int		FS_SourcesLoad (const fssourcehit_t *hit, const char *name, kpasset_t *asset);
// the entry at index of the assembled list, for the path command: 1 and at filled (origin: the entry's, KP_ORIGIN_SERVER when all
// of it is a server's), label a module source's label (else NULL); 0 past the end
int		FS_SourcesAt (int index, fssourcehit_t *at, const char **label);
// puts a folder or pack the file system has opened for a module at index, in AssetSourcesAssembling; 1 inserted. The entry
// joins the group of its neighbours when both are of one group, else it is a group of its own. It is the list's from then on:
// the list hands it to Unmount when it leaves the list (the next assembly, the drop of the list, its registration's removal)
int		FS_SourcesInsertMounted (int index, const kpupstreamentry_t *mounted, int origin);

#endif	// KPASSETS_H
