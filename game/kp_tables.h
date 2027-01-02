/*
SPDX-License-Identifier: MIT

Copyright (C) 2026 The Community Kingpin contributors

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/
// kp_tables.h: the level's tables for a game library, the extension "KP_DRAFT_TABLES_1" (KP-RFC 0002), provided by the
// server.
//
// The extension's table (a struct of calls) holds every call a game library makes about the level tables beyond
// gi.configstring, gi.modelindex, gi.soundindex and gi.imageindex: their sizes and their entries. It covers the level
// tables whose values the engine passes on to clients as names or plain text, and the limit on a level's entries that
// all of a level's tables share. A table whose values have a layout of their own (entity part layouts, lights, HUD
// stat bindings) is set through the extension for its own area (entities: part layouts and lights; the HUD).
//
// Wide tables. A Kingpin game library numbers its models, sounds and images in protocol 32's configuration strings
// (game/q_shared.h): 256 model entries, the map and its brush models among them, 384 sound entries and 256 image
// entries, index 0 unused in each. Through SizesDeclare a library asks, for the level it spawns, for larger tables:
// gi.modelindex, gi.soundindex and gi.imageindex then return indexes up to the sizes declared, and gi.setmodel and
// gi.skinindex take them. The members that carry them (entity_state_t's modelindex and sound, model_part_t's
// modelindex, player_state_t's gunindex) are int. A level with wide tables is played over KPNP (KP-RFC 0003) only.
//
// The file is written to be copied into a module's sources unchanged, with kp_ext.h beside it. Its comments are the
// extension's rules. Maturity: draft.
//
// Obtaining it: in SetGameExtensions or later, ext = GetExtension (KP_TABLES_DRAFT1), the extension's table. NULL (a
// Kingpin 1.21 server, a server without the extension, a hosted module): the library keeps protocol 32's tables. The
// pointer is valid until the server begins to call the library's Shutdown.
//
// How the table grows (KP-RFC 0002, Section 4.2). The extension's table begins with size, the number of bytes of it the
// server fills. New calls are added at the end, under the same name; a call is never removed, moved or given other
// arguments, statuses or meaning, and a record passed to a call never changes its layout (a call that needs another
// record is a new call). So:
//  - SizesDeclare, SizesGet, EntrySet and EntryGet are in the table of every server that has the extension: when ext
//    is not NULL, a library uses them without a further test;
//  - a call added later is there when KP_TABLES_HAS (ext, Call) is true, and then its pointer is not NULL. It is false
//    when ext is NULL, so the library needs no NULL test of its own for it. Test once, after GetExtension, for each
//    such call the library uses; never read a call that is not there, and never compare size with a fixed number;
//  - a server older than a call gives a shorter table: the library does without that call (each call says how);
//  - a server newer than the library gives a longer table: the library does not see the calls it was not built with;
//  - a call the server does not serve (never did, or no longer) is still in the table and answers UNAVAILABLE: do as
//    without the call.
// Only a change that is not an addition takes a new name (KP_DRAFT_TABLES_2). Until a release carries this name, the
// table may still change in any way. Additions already planned, which this layout leaves room for: one player's own
// value of an entry (PlayerEntrySet, once the server builds on libkpnp 0.5.0), the entries and bytes a level still has
// free (RoomGet), and more kinds of level table, numbered from 5.
//
// Every call is made on the main thread, from within a call the server made into the library (between Init and
// Shutdown), never from SetGameExtensions. None long-jumps, calls the error routine or ends the process: every failure
// is a status, and a failed call changes nothing. A status other than those below is a failure that changed nothing.
// The library registers no callback: the server never calls it for this extension.
//
// Terms. Level table (a call's argument table): KP_TABLES_MODELS, _SOUNDS, _IMAGES (the names gi.modelindex,
// gi.soundindex and gi.imageindex register) or _MODELSKINS (each model's skin list, which gi.skinindex adds to;
// Kingpin's CS_MODELSKINS). Entries: one more than a table's highest index; the model skins have the models' entries.
// Classic sizes: the entries of protocol 32's ranges, KP_TABLES_CLASSIC_MODELS (256), _SOUNDS (384), _IMAGES (256).
// Brush models: the map's inline models, "*1" on, which the server numbers from 2 before the library's SpawnEntities
// (index 1 is the map). Level with wide tables: a level whose library called SizesDeclare with the answer OK during its
// SpawnEntities; any other level is a level without wide tables (the term is this file's own: kp_move.h's "wide level"
// is another thing, and a level can be both).
//
// The reserved model index. Protocol 32 gives model index 255 (KP_TABLES_PLAYER_MODEL) to a player drawn with the
// player's own model, and clients read it so before any table. A level without wide tables gives and sets index 255 as
// protocol 32 always has. From the moment a level has wide tables (SizesDeclare answered OK), index 255 of the model
// table and of the model skins is never an entry: gi.modelindex skips it, the brush models skip it when they do not
// fit a classic table (a map of 255 brush models or more: "*254" is then index 256), it is always empty, and EntrySet
// refuses it. A map of exactly 254 brush models has "*254" at 255 until the declaration, which moves it to 256. A 255
// obtained before the call (the library's 255th name, or "*254") no longer names its model after it, and gi.modelindex
// of that name then gives an index past 255: so declare first. So a model table holds 0 (unused), 1 (the map), 255
// (reserved), the brush models and the library's own names: a library that registers N model names declares
// brush_models + 3 + N entries.
//
// SizesDeclare (models, sounds, images): the level's tables hold that many entries each. Call it at the start of
// SpawnEntities, before the level's first gi.modelindex, gi.soundindex or gi.imageindex: an index those gave before it
// keeps its number.
// Statuses, tested in this order:
//   BAD_TIME     not while the server's call of the library's SpawnEntities runs
//   BAD_VALUE    a count below its classic size; models below brush_models + 3 (the map, index 0, the reserved index
//                and the brush models; on a map of up to 253 brush models the classic size is the larger); tables
//                that, with the level's other tables, would hold more than KP_TABLES_MAX_ENTRIES entries in all,
//                that is, when 2 * models + sounds + images is above KP_TABLES_MAX_ENTRIES - 1952 (the other
//                tables take 1,952 entries, and the model skins as many as the models), less the entries of a table
//                another extension added in the same SpawnEntities (kp_entity.h's part layouts and lights) and, once
//                the library has looked KP_DRAFT_HUD_1 up, kp_hud.h's KP_HUD_BINDINGS binding entries; or, in a
//                second call during the same SpawnEntities, a count below the one the first gave
//   UNAVAILABLE  the server cannot serve a level with wide tables now: a server built without KPNP, a dedicated server
//                whose sv_kpnp is 0 (no one could join), any level that is not a game (a cinematic, a demo, a
//                picture), or the server could not get the memory. A listen server or single player always can: the
//                server plays its own player over KPNP whatever sv_kpnp says
//   OK           the level has wide tables; a second call during the same SpawnEntities grows them
// Every level starts without wide tables: a library declares again in each SpawnEntities, a save game's level included
// (the server calls SpawnEntities before it reads the level). A map whose brush models do not fit a classic model
// table (255 or more) is played only when its library declares: otherwise the level ends at the first gi.modelindex
// that finds the table full, or after SpawnEntities when none is made, with a line that says why ("does not declare
// wide tables", or "this server cannot serve wide tables" after an UNAVAILABLE). The server calls SpawnEntities for
// such a map only when the library has asked GetExtension for this extension (in SetGameExtensions or its Init); the
// library need not have used any of its calls by then. For any other library the level ends before SpawnEntities, as
// without this extension. A classic table that fills before the call ends the level as it does without this extension.
//
// SizesGet (out): the level's tables as they are now. out->models, sounds and images are their entries: the classic
// sizes until a declaration, but models what the brush models take when they do not fit a classic table
// (brush_models + 3); out->brush_models is the map's brush models. Before the server's first level: the classic sizes
// and 0 brush models. Callable at any time the rules above allow, on any level. Statuses: BAD_VALUE (out NULL), OK.
// out is written during the call only.
//
// EntrySet (table, index, value): sets an entry as gi.configstring sets a configuration string, and every client is
// sent it. An index below the table's classic size is that configuration string (CS_MODELS + index and so on); an
// index from there is the wide table's, which gi.configstring cannot reach. value is copied; "" clears the entry.
// Statuses, in this order:
//   NOT_WIDE     the level has no wide tables
//   BAD_VALUE    table not one of the four; index not from 1 below the table's entries, or 255 of the models or the
//                model skins; value NULL or 64 bytes or longer (a configuration string holds 63)
//   OK
//
// EntryGet (table, index, out, size): copies the entry, with its terminating zero, into out (index 255 of the models
// and of the model skins reads ""). Statuses, in this order: NOT_WIDE as above; BAD_VALUE for table and index as above
// but 255 allowed, out NULL, or size below the entry's length + 1 (nothing is written); OK. out is written during the
// call only.
//
// What a level with wide tables changes for clients:
//  - It is a level beyond protocol 32 (KP-RFC 0003, Section 2) and not an open level (Section 7.1). Protocol 32
//    clients are refused, and dropped at the change to it. The server's own player plays over KPNP through the
//    in-memory loopback, whatever sv_kpnp and maxclients say; remote KPNP players may join only when sv_kpnp is 1. The
//    server's own player with cl_kpnp 0 is refused, with a console line that says to set it to 1. If the server cannot
//    set KPNP up for its own player, or KPNP cannot declare the level, the level does not start.
//  - The server's own player is on KPNP from the game's first level, so the change to a level with wide tables does
//    not reconnect it. A level KPNP cannot declare reconnects it over protocol 32 (the library hears ClientConnect and
//    ClientBegin again, as at a server restart). A local protocol 32 player (cl_kpnp 0, KPNP not set up at the game's
//    start, or after a level KPNP could not declare) is disconnected at the change to a level beyond protocol 32 and
//    told to connect again: the library hears ClientDisconnect for it, and ClientConnect and ClientBegin only when it
//    connects again over KPNP.
//  - The tables are declared to KPNP clients at their sizes, and a client whose stated limits cannot hold them is
//    closed with reason 2 before the level is sent to it (KP-RFC 0003, Section 7.6).
//  - A model part's model index travels in the field "parts.wide" when the model table has more than 256 entries.
//  - What the library writes through the write calls of the game interface goes to clients as KPNP GAMEDATA. A message
//    the library composes itself that carries a model, sound or image index must write it in a short or a long: a
//    byte holds 255.
//  - A player state's stats are 16-bit (game/q_shared.h): an image shown through a stat needs an index up to 32,767.
//  - serverrecord is refused (it writes protocol 32).
//  - A save game of the level keeps the wide entries; loading it declares the level again, and a save whose tables
//    the level cannot hold is refused.
//
// KPNP. The name is not listed in KPNP HELLO: KPNP needs no extension for larger tables.
//
// The game host (2.0) does not carry this extension: a hosted module gets NULL.
//
// Depends on: KP-RFC 0002's entry point (kp_ext.h); a server serves a level with wide tables only with KPNP (KP-RFC
// 0003).
// Conformance: the engine's test game (tests/game/game.c, its tablesprobe line) calls every call above with each
// refused value and checks each status in the order given here.

#ifndef KP_TABLES_H
#define KP_TABLES_H

#include <stddef.h>
#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_TABLES_DRAFT1			"KP_DRAFT_TABLES_1"	// the name for GetExtension

// the calls' statuses
#define KP_TABLES_OK				0
#define KP_TABLES_BAD_VALUE			1	// a NULL pointer, or a value outside its range
#define KP_TABLES_BAD_TIME			2	// a call when it is not allowed
#define KP_TABLES_UNAVAILABLE		3	// SizesDeclare: no wide tables now; any call: the server does not serve it
#define KP_TABLES_NOT_WIDE			4	// the level has no wide tables (EntrySet, EntryGet)

// the level tables (a call's table argument)
#define KP_TABLES_MODELS			1
#define KP_TABLES_SOUNDS			2
#define KP_TABLES_IMAGES			3
#define KP_TABLES_MODELSKINS		4

#define KP_TABLES_CLASSIC_MODELS	256		// protocol 32's entries
#define KP_TABLES_CLASSIC_SOUNDS	384
#define KP_TABLES_CLASSIC_IMAGES	256
#define KP_TABLES_PLAYER_MODEL		255		// protocol 32's player-model index: never an entry with wide tables
#define KP_TABLES_MAX_ENTRIES		65536	// a level's entries in all its tables: KPNP's default max_table_entries
#define KP_TABLES_VALUE_BYTES		64		// an entry's longest value and its terminating zero

// what SizesGet answers
typedef struct kp_tables_info_s
{
	int32_t		models;			// entries
	int32_t		sounds;
	int32_t		images;
	int32_t		brush_models;	// the map's inline models, "*1" to "*brush_models"
} kp_tables_info_t;

// the extension's table, which GetExtension (KP_TABLES_DRAFT1) returns. New calls are added at the end only
typedef struct kp_tables_draft1_s
{
	int32_t		size;				// the bytes of this table the server fills: test a call with KP_TABLES_HAS

	int32_t		(KP_EXT_CALL *SizesDeclare) (int32_t models, int32_t sounds, int32_t images);
	int32_t		(KP_EXT_CALL *SizesGet) (kp_tables_info_t *out);

	int32_t		(KP_EXT_CALL *EntrySet) (int32_t table, int32_t index, const char *value);
	int32_t		(KP_EXT_CALL *EntryGet) (int32_t table, int32_t index, char *out, int32_t size);
} kp_tables_draft1_t;

// whether the server's table has the call (a member's name): ext is not NULL and the call's pointer lies within the
// table's size. The macro evaluates ext twice
#define KP_TABLES_HAS(ext, call) \
	(((ext) != NULL) && ((ext)->size >= (int32_t)(offsetof (kp_tables_draft1_t, call) + sizeof ((ext)->call))))

// compile-time checks of the layout, which 32-bit and 64-bit platforms share but for the size of a pointer: in the
// table, size takes the room of one pointer, and each call one more
#define KP_TABLES_CHECK(name, cond)	typedef char kp_tables_check_##name[(cond) ? 1 : -1]

KP_TABLES_CHECK (info_size, sizeof(kp_tables_info_t) == 16);
KP_TABLES_CHECK (info_brush_models, offsetof (kp_tables_info_t, brush_models) == 12);
KP_TABLES_CHECK (table_size, sizeof(kp_tables_draft1_t) == 5 * sizeof(void *));
KP_TABLES_CHECK (table_sizes_declare, offsetof (kp_tables_draft1_t, SizesDeclare) == sizeof(void *));
KP_TABLES_CHECK (table_sizes_get, offsetof (kp_tables_draft1_t, SizesGet) == 2 * sizeof(void *));
KP_TABLES_CHECK (table_entry_set, offsetof (kp_tables_draft1_t, EntrySet) == 3 * sizeof(void *));
KP_TABLES_CHECK (table_entry_get, offsetof (kp_tables_draft1_t, EntryGet) == 4 * sizeof(void *));

#ifdef __cplusplus
}
#endif

#endif
