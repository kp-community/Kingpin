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
// kp_entity.h: a game library's entities, the extension "KP_DRAFT_ENTITY_1" (KP-RFC 0002), provided by the server.
//
// One table holds every call a game library makes about one of its entities beyond the game interface:
//   direction   a yaw and a pitch of the entity's own, sent to KPNP clients beside its angles
//
// The file is written to be copied into a game library's sources unchanged, with kp_ext.h beside it. Its comments are
// the extension's rules. Maturity: draft.
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_ENTITY_DRAFT1). NULL (a Kingpin 1.21 server, a
// server without the extension, a game host that does not carry it): the library's entities are drawn by their angles
// alone; each group below says what the library does without its calls. The table pointer is valid until the server
// begins to call the library's Shutdown.
//
// How the table grows (KP-RFC 0002, Section 4.2). The table begins with size, the number of bytes of it the server
// fills. New calls are added at the end, under the same name; a call is never removed, moved or given other arguments,
// statuses or meaning, and a record a call reads or fills never changes its size or where its members lie (a call that
// needs another record is a new call). So:
//  - a call is there when KP_ENTITY_HAS (table, Call) is true (table not NULL), and then its pointer is not NULL. Test
//    once, after GetExtension, for each call the library uses; never read a call that is not there, and never compare
//    size with a fixed number;
//  - a server older than a call gives a shorter table: the library does without that call (each group below says how);
//  - a server newer than the library gives a longer table: the library does not see the calls it was not built with;
//  - a call the server does not serve (never did, or no longer) is still in the table and answers UNAVAILABLE: do as
//    without the call.
// Only a change that is not an addition takes a new name (KP_DRAFT_ENTITY_2). Until a release carries this name, the
// table may still change in any way.
//
// Every call is made on the main thread, from within a call the server made into the library (between Init and
// Shutdown), never from SetGameExtensions. None long-jumps, calls the error routine or ends the process: every failure
// is a status, and a failed call changes nothing. Treat a status a call does not list as a failure that changed
// nothing and wrote nothing; UNAVAILABLE from a call the server does not serve is one such status. Each call's statuses
// are tested in the order listed. The extension has no callbacks: the server calls nothing in the library for it.
//
// Terms. A good entity: a number from 1 to the library's num_edicts - 1, below MAX_EDICTS, whose entity is in use.
//
// Lifetime. A direction lasts until the library clears it (DirectionClear), until the entity is no longer in use at the
// end of a game frame (the server checks after the library's RunFrame), or until a level starts or a saved game is
// loaded. Every level starts with none and nothing is saved: after a load the library gives it again. The server checks
// only after the frames it runs as game frames, not after the frames that settle a level as it starts or loads. So a
// library that frees an entity and uses its number again before the next check clears or sets that number's direction
// itself.
//
// KPNP fields. Each group below names fields the server sends to KPNP clients. The server declares them on a level only
// when the library has looked the extension's name up before the server declares that level's classes: at any time
// since the library was loaded, the level's own SpawnEntities included. So a library that uses the extension asks in
// SetGameExtensions or Init. The calls answer as below on any level; on a level that does not declare a group's fields,
// what its calls give reaches no client. Which groups' fields a server declares, and in what order, is the server's
// choice (KP-RFC 0003, Section 7.2): this server declares every group's, in the order of the groups below, after the
// entity class's other fields (other extensions' fields may follow them). A receiver finds a field by its name, never
// by its place. A field's name fixes what it means (KP-RFC 0003, Section 7.4): a change to a field's meaning takes a
// new name, and a field's declaration says how it is coded. KPNP demos carry the fields; protocol 32 clients (Kingpin
// 1.21's among them) never see them. Using the extension never makes a level one beyond protocol 32 (KP-RFC 0003,
// Sections 2 and 7.1): a level that is open without it is open with it.
//
// ---- Direction ----
//
// An entity's angles say how all of it is drawn. A library whose entity looks or points one way while the rest of it
// faces another gives the entity a direction: a yaw and a pitch in degrees, apart from its angles. The server sends it
// to KPNP clients with the entity and changes nothing else for it: no trace, box or game rule reads it. How a client
// draws by it is the client's own; the contract is the value, not a picture.
//
// DirectionSet (entity, yaw, pitch): the entity's direction becomes yaw, pitch.
//   BAD_ENTITY   not a good entity
//   BAD_VALUE    yaw or pitch not a finite number
//   OK           done: any finite angle is taken, and the server keeps it reduced to -180 to 180 (a whole number of
//                turns changes nothing)
// DirectionClear (entity): the entity has no direction.
//   BAD_ENTITY   not a good entity
//   OK           done
//
// The entity's angles stay the library's: a library that sets a direction keeps in the entity's angles what the
// entity's other parts should show. For a player whose model the library pitched by a share of its view, the direction
// now carries the view, and the angles' pitch what the parts that do not follow the direction show.
//
// The fields, in kp.entity:
//  - "KP_direction.y" and "KP_direction.x": the yaw and the pitch in degrees. This server declares them as angles of
//    encoding 3 at 16 bits; a receiver takes either as a real in degrees, whatever its declaration.
//  - "KP_direction.set": an integer from 0 to 255. Bit 0: the entity has a direction. A sender sends bits 1 to 7 as 0
//    and a receiver ignores them; a value above 255 is one a receiver need not hold (KP-RFC 0003, Section 5.6). With
//    bit 0 clear the angles mean nothing.
// A receiver treats an angle that is not finite or lies outside -360 to 360 as "no direction" for that entity, never as
// a protocol error.
//
// Without the calls: the entity is drawn by its angles alone.
//
// ---- Other rules ----
//
// KPNP. The name "KP_DRAFT_ENTITY_1" is not listed in a KPNP HELLO: it is a game-interface extension that defines field
// names under the project's prefix, and KPNP needs no extension for such names (KP-RFC 0003, Section 4.7). A server
// closes no connection for it.
// A game host can carry the extension: the calls take integers and floats and hand the library no pointer into server
// memory. The host answers them by forwarding each call to the server; a host that forwards some groups' calls and not
// others' fills the others with calls that answer UNAVAILABLE, and a host that forwards none gives NULL for the name.
// Depends on: KP-RFC 0002's entry point (kp_ext.h).
// Conformance: the engine's unit tests unit.sventity (the table's name, size and every call's presence, and each member
// reaching its call) and unit.sventdir (every status of the direction calls, in the order given); the engine's test
// game (tests/game/game.c: its dirprobe line makes each call with each value it refuses), in the server scenario
// kpnp_entity_direction.

#ifndef KP_ENTITY_H
#define KP_ENTITY_H

#include <stddef.h>
#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_ENTITY_DRAFT1			"KP_DRAFT_ENTITY_1"	// the name for GetExtension

// the statuses the calls answer
#define KP_ENTITY_OK				0
#define KP_ENTITY_BAD_ENTITY		1	// not a good entity
#define KP_ENTITY_BAD_VALUE			2	// a value outside its range
#define KP_ENTITY_UNAVAILABLE		4	// the server does not serve the call

// the table GetExtension (KP_ENTITY_DRAFT1) returns. New calls are added at the end only
typedef struct kp_entity_draft1_s
{
	int32_t		size;				// the bytes of this table the server fills: test a call with KP_ENTITY_HAS

	int32_t		(KP_EXT_CALL *DirectionSet) (int32_t entity, float yaw, float pitch);
	int32_t		(KP_EXT_CALL *DirectionClear) (int32_t entity);
} kp_entity_draft1_t;

// whether the server's table (not NULL) has the call (a member's name): its pointer lies within the table's size
#define KP_ENTITY_HAS(table, call) \
	((table)->size >= (int32_t)(offsetof (kp_entity_draft1_t, call) + sizeof ((table)->call)))

// compile-time checks of where the table's members lie, the same on 32-bit and 64-bit platforms but for the size of a
// pointer: size takes the room of one pointer, and each call one more
#define KP_ENTITY_CHECK(name, cond)	typedef char kp_entity_check_##name[(cond) ? 1 : -1]

KP_ENTITY_CHECK (table_direction_set, offsetof (kp_entity_draft1_t, DirectionSet) == sizeof(void *));
KP_ENTITY_CHECK (table_direction_clear, offsetof (kp_entity_draft1_t, DirectionClear) == 2 * sizeof(void *));

#ifdef __cplusplus
}
#endif

#endif
