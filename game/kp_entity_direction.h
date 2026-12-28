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
// kp_entity_direction.h: a direction of an entity's own, the extension "KP_DRAFT_ENTITY_DIRECTION_1" (KP-RFC 0002),
// provided by the server.
//
// An entity's angles say how all of it is drawn. A library whose entity looks or points one way while the rest of it
// faces another gives the entity a direction: a yaw and a pitch apart from its angles, which the server sends to KPNP
// clients with the entity.
//
// The file is written to be copied into a module's sources unchanged, with kp_ext.h beside it. Its comments are the
// extension's rules. Provided by the server; depends on KP-RFC 0002's entry point (kp_ext.h) alone. Maturity: draft
// (the contract can still change; a change takes a new draft number).
//
// What a direction is: a yaw and a pitch in degrees, the way the entity looks or points, apart from its angles. The
// server sends it to KPNP clients and changes nothing else for it: no trace, box or game rule reads it. How a client
// draws by it is the client's own; the contract is the value, not a picture.
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_ENTITY_DIRECTION_DRAFT1). NULL (a Kingpin 1.21
// server, kpded2, a server without the extension, a game host that does not carry it): the library draws the entity by
// its angles alone. The server declares the fields below on each level whose classes it declares after the library's
// first lookup of the name since it was loaded (a lookup in a level's SpawnEntities counts for that level), so a
// library that uses the extension asks in SetGameExtensions or Init. Set and
// Clear answer as below on any level; on a level that does not declare the fields the value reaches no client. The
// table pointer is valid until the server begins to call the library's Shutdown.
//
// Set (entity, yaw, pitch): gives entity number entity the direction yaw, pitch. It returns, in this order:
// - KP_ENTITY_DIRECTION_BAD_ENTITY: the number is not from 1 to the library's num_edicts - 1, or not below MAX_EDICTS,
//   or the entity is not in use.
// - KP_ENTITY_DIRECTION_BAD_VALUE: yaw or pitch is not a finite number.
// - KP_ENTITY_DIRECTION_OK: the entity has the direction. Any finite angle is taken; the server keeps it reduced to
//   -180 to 180 (a whole number of turns changes nothing).
// A refused call changes nothing.
//
// Clear (entity): KP_ENTITY_DIRECTION_BAD_ENTITY as for Set, else KP_ENTITY_DIRECTION_OK: the entity has no direction.
//
// Lifetime of a direction: it lasts until Clear; until the end of the first server frame in which the entity is not in
// use (the server checks every entity that has one after the library's RunFrame); until the next level starts (every
// level, a loaded game's too, starts with none). It is not saved: after a load the library sets it again. A library
// that frees an entity and uses its number again within one frame clears the direction itself.
//
// The entity's angles stay the library's: a library that sets a direction keeps in the entity's angles what the
// entity's other parts should show. For a player whose model the library pitched by a share of its view, the direction
// now carries the view, and the angles' pitch what the parts that do not follow the direction show. For an entity the
// player steers or rides, the direction is the view in the world, the tilt of what the player rides included
// (kp_part_layout.h says which tilt).
//
// Threads and failure: call Set and Clear on the main thread, from within a call the server made into the library
// between its Init and its Shutdown, never from SetGameExtensions. They do not fail in any other way: they never
// long-jump, call the error routine or end the process. The extension has no callbacks, and the server keeps no pointer
// it was given and hands none to the library.
//
// The fields, for another implementer, client or server. In an entity class (KP-RFC 0003); this server declares them
// in kp.entity:
// - "KP_direction.y" and "KP_direction.x": the yaw and the pitch in degrees. This server declares them as angles of
//   encoding 3 at 16 bits; a receiver takes either as a real in degrees, whatever its declaration.
// - "KP_direction.set": an integer from 0 to 255. Bit 0: the entity has a direction. A sender sends bits 1 to 7 as 0
//   and a receiver ignores them; a value above 255 is one a receiver need not hold (KP-RFC 0003, Section 5.6). With
//   bit 0 clear the angles mean nothing.
// A receiver treats an angle that is not finite or lies outside -360 to 360 as "no direction" for that entity, never as
// a protocol error. This server declares the three after the class's other fields (other extensions' fields may follow
// them), on a level whose library asked for the table (the order is the server's choice, KP-RFC 0003, Section 7.2). The
// field names are the version handle of this wire form: a change to the fields takes new names.
//
// What clients see: KPNP clients get the fields; protocol 32 clients (Kingpin 1.21's among them) never see them. The
// extension adds nothing a client must have to play: the level stays an open level (KP-RFC 0003, Section 7.1).
//
// KPNP. The name is not listed in KPNP HELLO: it is a game-interface extension that defines field names under the
// project's prefix, and KPNP needs no extension for such names (KP-RFC 0003, Section 4.7). A server closes no
// connection for it.
//
// A game host can carry the extension: the calls take an integer and two floats, return an integer and hand the
// module no pointer. The host answers them by forwarding each call to the server; a host that does not gives NULL for
// the name.
//
// Conformance: the engine's test game (tests/game/game.c, its dirprobe line) calls Set and Clear with each refused
// value and checks each status in the order given here; the headless host's server scenario kpnp_entity_direction
// (tests/server) and the unit test unit.sventdir check the rest.

#ifndef KP_ENTITY_DIRECTION_H
#define KP_ENTITY_DIRECTION_H

#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_ENTITY_DIRECTION_DRAFT1		"KP_DRAFT_ENTITY_DIRECTION_1"	// the name for GetExtension

// what Set and Clear return (the values of draft 1)
#define KP_ENTITY_DIRECTION_OK			0
#define KP_ENTITY_DIRECTION_BAD_ENTITY	1	// not from 1 to num_edicts - 1 and below MAX_EDICTS, or not in use
#define KP_ENTITY_DIRECTION_BAD_VALUE	2	// Set: yaw or pitch not a finite number

// the table GetExtension (KP_ENTITY_DIRECTION_DRAFT1) returns
typedef struct kp_entity_direction_draft1_s
{
	int32_t		(KP_EXT_CALL *Set) (int32_t entity, float yaw, float pitch);
	int32_t		(KP_EXT_CALL *Clear) (int32_t entity);
} kp_entity_direction_draft1_t;

// the layout: two function pointers, Set first (checked by C11 and C++11)
#if defined (__cplusplus) || (defined (__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
#include <assert.h>
#include <stddef.h>
static_assert (sizeof (kp_entity_direction_draft1_t) == 2 * sizeof (void *), "kp_entity_direction_draft1_t size");
static_assert (offsetof (kp_entity_direction_draft1_t, Set) == 0, "kp_entity_direction_draft1_t layout");
static_assert (offsetof (kp_entity_direction_draft1_t, Clear) == sizeof (void *), "kp_entity_direction_draft1_t layout");
#endif

#ifdef __cplusplus
}
#endif

#endif
