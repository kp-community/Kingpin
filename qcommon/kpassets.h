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
 * the new game folder's folders and packs and before anything is loaded from them (so before both parts'
 * AssetSourcesChanged and the engine parts' GameFolderChanged); and when a module asks for it with
 * KP_AssetSourcesReassemble (Reassembly, below). Upstream lays down its own sources in its own order,
 * then calls each registration's AssetSourcesAssembling. A module inserts and moves sources only there. What modules
 * inserted does not carry over: a module inserts it again at each assembly. A registration made after the first
 * assembly takes part from the next. Assembly does not nest: a change of the game folder, or a reassembly, asked for
 * during an assembly or during a source's call is refused, with one line.
 *
 * In AssetSourcesAssembling: KP_AssetSourceCount and KP_AssetSourceInfo give the list as it stands, index 0 first
 * (asked first). KP_AssetSourceInsert puts a module's source at index (0 to the count: 0 first, the count last), and the
 * entries from index on move down one. KP_AssetSourceInsertFolder and KP_AssetSourceInsertPack do the same with a
 * folder or a pack file, read by upstream as its own (a pack is checked as upstream's are; a folder is not searched
 * for packs; neither is listed, nor searched for the game library). Their origin is KP_ORIGIN_LOCAL, for upstream's
 * own rules (a loose file of a name a download writes, and a pack with a download marker, are a server's), or
 * KP_ORIGIN_SERVER, for an entry that holds what a server sent: every asset of it is then KP_ORIGIN_SERVER, and a pack
 * is filtered as a pack that arrived by download; a folder has only the names a download writes (a type the game downloads,
 * and a config file only for exec). KP_AssetSourceMove takes the entry at from out and puts it at to
 * (both counted before the move). Nothing removes an upstream source. The list holds at most 512 entries, of which at
 * most 32 are modules' sources; an insert past either is refused. Outside AssetSourcesAssembling these calls, and
 * KP_AssetSourceJoin (Ranks, below), do nothing and return 0 (KP_AssetSourceCount 0).
 *
 * Lookups: a source is asked Has (name, read, &length) first. 0: it has no asset of that name, and the next source is
 * asked. Otherwise the return value is the origin Load will declare and *length the asset's length, and the lookup has
 * found the asset here: no later source is asked for this lookup. Has answers existence and length tests (whether a
 * file is there, how long it is, its rank, whether to download it), often and with names from a server, so it is
 * cheap: a table lookup; a source that builds an asset in memory builds it once and keeps it. When the bytes are
 * needed, Load (name, read, asset) is called once, fills asset (data, length, origin) and returns 1; 0 when it cannot
 * after all. Has and Load agree: Load gives the same length and the same origin as Has gave. A Load that returns 0, or
 * a length or an origin other than the ones Has gave, leaves the asset missing for that lookup, with one line, and no
 * later source is asked. A Has answer of an origin that is no KP_ORIGIN_* value, or of a length outside 0 to
 * KP_ASSET_MAX_LENGTH, ends the lookup the same way: one line, the asset missing, no later source asked. Upstream copies the
 * bytes into its own buffer before Load's caller gets them, then calls Release (asset) once, if the source has one: not
 * when Load returned 0, and also when Load's answer was refused. With no Release the bytes are the source's for as long as
 * the source is in a list.
 *
 * Origin: KP_ORIGIN_SERVER, what a server could have sent; KP_ORIGIN_LOCAL, the installation and the player's own
 * files; 0 is no origin. A source declares, for each asset, an origin no more trusted than the least trusted data the
 * asset was made from (KP-RFC 0001 section 11). An asset built from, or copied out of, what a server sent, or out of an
 * asset a read returned with KP_ORIGIN_SERVER, is KP_ORIGIN_SERVER. The origin is the one Has declares; Load must
 * declare the same. The engine acts on the declared origin as on a file's: exec runs a KP_ORIGIN_SERVER asset as server
 * text; a module source's KP_ORIGIN_SERVER asset of a type the game does not download (a script, a config) is found
 * only by exec, as the files of a pack that arrived by download are. Moving a source changes no asset's origin.
 *
 * Reassembly: KP_AssetSourcesReassemble () has the list assembled again now, for a change on the module's side (a setting of
 * its own, a pack it has finished downloading, a server's word it has chosen to act on). The game folder does not change:
 * upstream's own folders and packs stay the same entries in the same order; the folders and packs modules inserted at the
 * last assembly are closed, and each registration's AssetSourcesAssembling is called as at any assembly. Before the
 * assembly every sound stops and its data is freed (its handle stays valid), as at a change of the game folder. After it,
 * with a map in play every named sound is loaded again at once, on the main thread (after a change of the game folder each
 * sound loads when it is first played); then, as at a change of the game folder: every image is freed (the fonts and the
 * renderer's own aside), two-dimensional pictures included, and the renderer parts' AssetSourcesChanged is called; the
 * engine parts' AssetSourcesChanged is called (qcommon/kpmodule.h), but not GameFolderChanged; the call returns 1. With a map
 * in play its world, models, skins and pictures are registered again
 * before the next frame is drawn, with both parts' MapRegistering: the player sees the map's loading lines and the game
 * waits for as long as the client's half of a map load; when this program runs the server, its frames and its other
 * clients wait too. What stays loaded from the old list: the music track in play, the fonts and the renderer's own
 * images, the collision map (until the map is next loaded) and a cinematic in play. The configuration strings and what
 * the server and the game library hold do not change. That registration first checks the map's file in the new list
 * against the server's checksum, as the connection's precache does (a missing file fails it; a demo is not checked): a
 * map whose file now differs ends the connection with the precache's message and, when this program runs the server,
 * the server stops too, as after any error. A change of the game folder with a map in play registers the map again the
 * same way, with the same check. A module that changes the file of the map in play does it between maps.
 * Each call pays all of this: make one call for a set of changes.
 * Refused, with one line and 0 returned: during an assembly or a source's call (AssetSourcesAssembling, Has, Load,
 * Release); once the quit has begun; while the modules are told of a change of the sources (AssetSourcesChanged,
 * GameFolderChanged); while a frame is being drawn (SceneAssembling, SceneAssembled, HudDrawing, a screen layer's
 * drawing); during a map registration (MapRegistering); while the client is starting (RendererLoaded during start-up);
 * and when there is no registration and no assembled list. With no registration and the list the last one left, it gives
 * upstream's own order back (KP_AssetSourcesRemove, then KP_AssetSourcesReassemble, unloads what a module supplied at
 * once). Before start-up's second assembly it does nothing and returns 1: that assembly comes after the configuration
 * files. It may be called from a console command (one a server's text runs included, below), from FrameDrawn, and from
 * RendererLoaded after start-up.
 * The origin rules, the server-origin filter, the download refusals and the rest of what upstream keeps for itself apply at
 * every lookup and every mount, whichever assembly made the list: a reassembly changes none of them. A module that
 * reassembles on a server's word (its command run by a server's text, KP-RFC 0001 section 10) makes that server's choice of
 * which files win its own: it checks each folder or pack name a server gave with the game-folder rule before it builds a
 * path from it, inserts what a server sent with KP_ORIGIN_SERVER, accepts the word only before the map's precache or
 * limits how often a server can make it reassemble while a map is in play, and drops the server's choice, with a
 * reassembly, at the first FrameDrawn whose epoch has changed and whose flags lack KPF_ACTIVE (the connection has ended).
 *
 * Reading other sources: a source that makes an asset from another reads it with KP_AssetRead (read, name, asset),
 * or tests it with KP_AssetHas (read, name, &length), through the read its Has or Load was given. The read asks only the
 * sources after the one being asked, never that source or any before it, and does not consult links; it is an ordinary
 * lookup, so it does not see the config files of a pack that arrived by download, and it applies the rule above. It
 * gives the bytes in upstream's memory with their origin (free them with KP_AssetFree); the source declares for what it
 * makes the lesser of that origin and its own data's. A source that passes a read's bytes on as its own Load's gives
 * them back in its Release with KP_AssetFree. KP_AssetRead returns 1 and fills asset, or 0 (not found, or read is not
 * the one given to the call now running).
 * KP_AssetRank (read, name) gives the rank of the source that lookup finds name in (Ranks, below), or 0 where
 * KP_AssetHas would give 0. A source compares the ranks of two names it asked through one read in one call (whether a
 * file beside another comes from a lower group, as upstream's replacement rule asks); ranks are numbered again at each
 * assembly, so a rank is not kept. A rank says nothing of origin.
 * While a source's Has or Load runs, the engine's own lookups (FS_LoadFile and the rest) find nothing and print a
 * developer line: a source reads other sources only through its read, so that no source is asked again by its own
 * lookup and every origin it reads is known to it. Lookups during AssetSourcesAssembling are refused the same way.
 *
 * Registration: KP_AssetSourcesAdd, with the struct begun by KPASSETSOURCES_INIT; the table keeps a copy. A module makes
 * its registrations in its start-up-list calls (KP-RFC 0001 section 8.2) and uses what it registered later through the
 * handle; a registration made outside the modules' calls is upstream's own: it belongs to no module and is not removed
 * at a module's Shutdown call. A member that does not lie within size reads as NULL. Refused, with one line printed and
 * 0 returned: a size below the end of AssetSourcesAssembling or above sizeof (kpassetsources_t), a NULL
 * AssetSourcesAssembling, and a registration while the table (8) is full. KP_AssetSourceInsert keeps a copy of
 * source; it is refused, with one line and 0, for a size below the end of Load or above sizeof (kpassetsource_t),
 * a NULL Has or Load, a label that is not 1 to 31 printable characters without spaces, and a prefix that breaks the rule
 * of its member. A module built with this header is refused by an engine whose header is older, because the size of its
 * struct is larger than that engine's. KP_AssetSourceInsertFolder and KP_AssetSourceInsertPack take a path on this
 * computer (with '/', no control characters) and a KP_ORIGIN_* value. The supported form is a path relative to the base
 * folder, such as "crash/x_extra.pak": the engine puts the base folder in front of it, so a module must not. A path
 * that starts with '/' or a backslash, or has ':' as its second character, is absolute and is accepted as it is. A pack
 * the module has just downloaded is in FS_Gamedir () (qcommon/qcommon.h), which is the home folder's game folder where a
 * home folder is in use, not a folder below the base folder: name it by FS_Gamedir () and '/' and the file's name, an
 * absolute path. Trailing '/' and backslashes are dropped. A path that is empty, one of separators only, or a bare drive
 * ("C:", "C:/") is refused with a line of its own. The path as the engine opens it (the base folder, '/' and the path, or the
 * absolute path) is at most 117 characters (MAX_OSPATH - 11) for a folder, as the game's own folders are, and at most 127
 * (MAX_OSPATH - 1) for a pack; a longer one is refused with one line that gives it, its length and the limit. A file of an
 * inserted folder is found by any name the game allows (63 characters), whatever the folder's length. The pack is refused when it is
 * not a pack file upstream accepts (the line says why), the folder when it does not exist or is not a folder.
 *
 * Order: the registrations' AssetSourcesAssembling calls in the order they registered (the order of the outside
 * folders in the build input), each seeing the list as the calls before it left it; the last writer wins. Lookups ask
 * the sources in list order. No source can stop a lookup but by having the name, and for the names a server's level ties
 * to its files (a KPNP level's files, kept apart from the game folders) no source is asked at all. Where upstream does
 * work of its own: its sources are laid down before the first call, and its lookups of a tied name and of links come
 * before every source.
 * What upstream keeps for itself: the names a server's level ties to its files, found before every source and a link,
 * as a server's files ranked as the game folder in play (KP_AssetRead, KP_AssetHas and KP_AssetRank, which read the
 * sources, do not see them); links (the link command), tried before every source; every write (config, saves,
 * screenshots, demos, downloads) goes to the game folder as before, never through a source; the game library is found
 * only in upstream's own game folders; listings (FS_ListFiles, the dir command, the menus' lists, the music check) and
 * the autoexec.cfg probe see only upstream's folders on disk, so a module source's assets are not listed, as a pack's
 * are not; streamed opens (a cinematic, a server's demo playback) do not ask module sources in this version; upstream's
 * sources can be moved but not removed; a server never offers a module source's asset as a download. The files of a folder
 * or pack a module inserted are offered and sent under upstream's download rules, as the files of its own folders and packs
 * are, and keeping KP-RFC 0001 section 14.1 for them is the module's. A module asset that overrides a file of a type the
 * game downloads makes that name one this server does not offer and this client does not take as its copy of a
 * server's file; over KPNP the client may still fetch the server's file for a level, and that file, not the module's
 * asset, then opens the name for that level. Keeping KP-RFC 0001 section 14.1 for that name is then the module's.
 * Ranks: replacements (a .png for a .pcx, an .ogg for a .wav) go by rank. Upstream numbers the ranks again at each
 * assembly so that a game folder with its packs, a folder or pack a module inserted, and an upstream entry moved so
 * that it is adjacent to no entry of its game folder are each a group ranked by its place. A folder or pack inserted
 * between two entries of one group joins that group (an insert does not split a group); any other insert is a group of
 * its own until KP_AssetSourceJoin (index, with) puts the folder or pack at index, one a module inserted, in the group of
 * the folder or pack at with (upstream's or a module's): a pack and the loose folder beside it then share a rank, as a
 * game folder and its packs do, so a replacement in the one is used for an original in the other. A group is a run: the
 * join holds while no entry of another group lies between them (modules' sources aside). Refused, with one line: an
 * index outside the list, the same index twice, an upstream entry or a module source at index, a module source at with.
 * A module source has the rank of the group after it (the group before it when it is last).
 * Names: AssetSourcesAssembling is called during the assembly of the list, the asset sources being the subject. A source's
 * Has, Load and Release answer requests, so they are named for what they answer, as plain verbs; the rule of one moment
 * is for notifications.
 * The name a source is asked for is a game name: relative, '/' between folders, no "..", ':', '\' or leading '/', at
 * most 63 characters; a lookup of any other name does not ask module sources. Compare names without regard to case,
 * as pack files are searched. An asset under a name upstream's build does not use has a base name that begins with
 * the module's prefix and '_' or '.' (KP-RFC 0001 section 9); overriding one of upstream's or the game's names is
 * allowed. A label begins with the prefix too.
 * KP_AssetSourcesReassemble asks for an assembly. Both parts' AssetSourcesChanged (qcommon/kpmodule.h) are called after
 * every change of the sources once they are in place, the renderer parts' first; at a change of the game folder the
 * engine parts' GameFolderChanged follows.
 * Threads: the main thread only. The sound loader thread never asks a module source: a sound whose lookup (its file or
 * its rank) reaches a module source before a hit is loaded on the main thread instead, whole, with the same result. A
 * source with a prefix that the name does not match is skipped without a call, by every lookup, and the thread passes it.
 * Folders and packs a module inserted are read by upstream's code and the thread reads them. An insert or a move waits for
 * the thread to be idle first, as the assembly does, so that a sound a module started during the assembly never finds the
 * list changing. The renderer's image thread reads only files the main thread read for it. KP_AssetSourcesReassemble:
 * the main thread; it waits for the sound loader thread before the list changes.
 * Errors: no call (AssetSourcesAssembling, Has, Load, Release) ends by Com_Error, its own or one raised by an upstream
 * function it calls; a source prints its problem once and answers 0. KP_AssetSourcesReassemble does not end by Com_Error;
 * the map check it arms ends a connection later, in the client's frame.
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
 * during a lookup or an assembly is refused, with one line; so is KP_AssetSourcesReassemble.
 * Detach: KP_AssetSourcesRemove with the handle KP_AssetSourcesAdd returned: the registration is not called again, and
 * the entries it inserted (sources, folders, packs) are taken out of the list at once; the rest of the order, the moves
 * it made included, stands until the next assembly, and nothing already loaded from its entries is freed or loaded
 * again (a KP_AssetSourcesReassemble after the removal does both). When the last registration goes, the order stands until
 * the next assembly or KP_AssetSourcesReassemble, which then leaves upstream's list
 * alone and in its own order. After a module's Shutdown call upstream removes the module's registrations that are left
 * and their entries, so that a module need not remove them there; at quit the list is dropped after the modules'
 * Shutdown calls, and the folders and packs modules inserted are closed then; with the log at debug level it prints one line for
 * each module that had any. A registration that belongs to no module is removed only by KP_AssetSourcesRemove.
 * Cost when unused: with no assembled list (none before the first assembly that has a registration, and none after an
 * assembly that has none), one test for each lookup and at each game-folder change; the search runs as it did. With an
 * assembled list, a lookup walks it and calls Has on the module sources it reaches, and a sound loaded on the loader
 * thread whose lookup meets a module source first is loaded on the main thread instead: with a module's source at
 * index 0 and no prefix, or a prefix the sound's name matches, every such sound is. KP_AssetSourcesReassemble with no
 * registration is refused and costs nothing; used, it costs what Reassembly says.
 * Log: each assembly that built a list is one structured event, fs.sources, when it and what it set going are done: why
 * (startup, config, gamedir or reassemble), result (done; for a reassembly also later, taken in by the start-up assembly, and
 * refused, with problem, at warn level), ms and assemble_ms (the whole, and the registrations' calls), the list's counts
 * (entries, modules, folders, packs, registrations), the inserts and moves refused (refused), the sounds a reassembly loaded
 * again with a map in play (sounds, sounds_ms), and the warnings and errors it caused. With no registration there is no event.
 * Absence: KP_HAVE_ASSET_SOURCES is defined while these calls exist.
 *
 * Provisional: the declarations below can change with an entry in the change section of DOWNSTREAM.md and no transition
 * period.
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
	const char	*prefix;		// may be NULL or "": asked for every name; else only for names that begin with it, case aside.
								// Up to 63 printable characters, none of backslash or ':', no "..", no leading '/'; end it
								// with '/' for a folder ("pics/")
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
int		KP_AssetSourcesReassemble (void);	// 1: done, or taken in by the start-up assembly; 0: refused (a line is printed)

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
	char	name[64];			// a pack's file name ("pak0.pak"); a module source's label; an inserted folder's last path
								// component (cut at 63); "" for upstream's folders
	char	prefix[64];			// a module source's prefix ("" for none); "" for the rest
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
int		KP_AssetSourceJoin (int index, int with);								// 1: the entry at index is of with's group

// a source's Has or Load only, with the read it was given
int		KP_AssetHas (const kpassetread_t *read, const char *name, int *length);	// 0, or the origin (*length set)
int		KP_AssetRank (const kpassetread_t *read, const char *name);	// 0, or the rank (above 0) of the source the read finds name in
int		KP_AssetRead (const kpassetread_t *read, const char *name, kpasset_t *asset);	// 1 filled (free it), 0 not found
void	KP_AssetFree (kpasset_t *asset);	// frees what KP_AssetRead gave and clears asset; any time, main thread

#endif	// KPASSETS_H
