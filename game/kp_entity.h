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
//   shape       a collision shape of the entity's own, a box that turns with it or a ball, in place of its upright box
//
// The file is written to be copied into a game library's sources unchanged, with kp_ext.h and kp_collision.h beside
// it (kp_collision.h only for the record ShapeSweep fills: a library need not use KP_DRAFT_COLLISION_1). Its comments
// are the extension's rules. Maturity: draft.
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_ENTITY_DRAFT1). NULL (a Kingpin 1.21 server, a
// server without the extension, a game host that does not carry it): the library's entities are drawn by their angles
// and collide as their boxes; each group below says what the library does without its calls. The table pointer is
// valid until the server begins to call the library's Shutdown.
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
// is a status, and a failed call changes nothing. ShapeTouching and ShapeSweep still write their result when they
// refuse with a status they list (below). Treat a status a call does not list as a failure that changed nothing and
// wrote nothing; UNAVAILABLE from a call the server does not serve is one such status. Each call's statuses are tested
// in the order listed. A pointer given to a call is used during the call only. The extension has no callbacks: the
// server calls nothing in the library for it.
//
// Terms. A good entity: a number from 1 to the library's num_edicts - 1, below MAX_EDICTS, whose entity is in use.
//
// Lifetime. A direction or a shape lasts until the library clears it (DirectionClear, ShapeClear), until the entity is
// no longer in use at the end of a game frame (the server checks after the library's RunFrame), or until a level starts
// or a saved game is loaded. Every level starts with none and nothing is saved: after a load the library gives them
// again. The server checks only after the frames it runs as game frames, not after the frames that settle a level as it
// starts or loads. So a library that frees an entity and uses its number again before the next check clears or sets
// that number's direction and shape itself.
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
// ---- Shape ----
//
// The server collides every entity that is not a brush model as an upright box: mins to maxs about its origin, never
// turned. A library can give an entity a shape instead, a box that turns with the entity or a ball, and the entity is
// then hit, blocked and touched as that shape wherever the server and its KPNP clients collide.
//
// What a shape is: one of two kinds, in the entity's own frame:
//  - a box: mins to maxs along the entity's axes, about its origin (ShapeSetBox);
//  - a ball: a centre in the entity's frame and a radius (ShapeSetBall).
// The entity's frame, for its angles (pitch, yaw, roll) in degrees: forward and up are those of AngleVectors (pitch,
// yaw, -roll) (q_shared.h), and left is minus its right; a shape's x runs forward, its y left and its z up. Positive
// pitch turns the forward axis down; positive roll raises the right side. That is the frame a model is drawn in, so a
// shape lies where the entity's model is seen (AngleVectors (angles) itself, by which brush models collide, rolls the
// other way); the numbers above are the rule, the drawing is their explanation.
// Each length (a box's six, a ball's centre's three and its radius) is checked to be a finite number within
// KP_ENTITY_SHAPE_MAX of 0, then rounded to the nearest 1/8 of a unit, halves away from zero (roundf (v * 8) / 8), then
// checked for thickness: after rounding each max of a box lies above its min by 1/8 or more, a radius is 1/8 or more,
// and a ball's centre plus and minus its radius lie within KP_ENTITY_SHAPE_MAX of 0. The shape follows the entity: the
// server turns it by the entity's angles at each trace, and takes its bounds at each gi.linkentity (link the entity
// after changing its angles, as after moving it). A freed entity is never linked, so a shape it keeps until the
// server's check collides with nothing.
//
// Which entities it applies to. As a target (hit by a trace, the other entity of ShapeTouching, TraceEntity's
// entity), an entity collides as its shape when it has one, its solid is SOLID_BBOX or SOLID_TRIGGER and its angles
// are finite; a trigger's shape replaces its inline model as well as its box. Otherwise it collides as before: as its
// box, or as its inline model for a SOLID_BSP entity and for a SOLID_TRIGGER entity whose model index names one. As a
// mover (ShapeSweep, the first entity of ShapeTouching) an entity is its shape when it has one and its angles are
// finite, else its box; a SOLID_BSP mover is refused. A shape kept on a SOLID_NOT or SOLID_BSP entity is held, unused
// as a target, and applies again when the solid does; a SOLID_NOT mover is still swept as its shape.
//
// ShapeSetBox (entity, mins, maxs): the entity's shape becomes the box mins to maxs (three floats each) in its frame.
//   BAD_ENTITY   not a good entity
//   BAD_VALUE    mins or maxs NULL, or a length that fails the checks above
//   OK           the entity has the box, rounded; a linked entity is linked again at once, so its bounds follow
// ShapeSetBall (entity, centre, radius): the same for a ball about centre (three floats, in the entity's frame) of
// radius; centre is checked as mins and maxs are.
// ShapeClear (entity): the entity has no shape.
//   BAD_ENTITY   not a good entity
//   OK           done; a linked entity is linked again at once
//
// ShapeTouching (entity, other, touching): whether the entity's volume and other's overlap now.
//   BAD_ENTITY   either is not a good entity, or other is entity
//   BAD_VALUE    touching NULL
//   BAD_SOLID    entity is SOLID_BSP
//   OK           *touching is 1 when the entity's volume (its shape, or its box, at its origin and angles) and
//                other's overlap now, surfaces in contact counting as overlap, whatever their contents bits, with no
//                owner or pass-entity rule; 0 when they do not, or other is SOLID_NOT or not linked
// Other's volume is its shape (SOLID_BBOX or SOLID_TRIGGER, finite angles); else a SOLID_TRIGGER entity's inline model
// when its model index names one, else its box; a SOLID_BSP entity's inline model turned by its angles; a SOLID_BBOX
// entity's box, upright. On a refusal *touching is 0 (when touching is not NULL). ShapeTouching is a trigger's second
// step: the library finds the candidates with gi.BoxEdicts (whose bounds follow shapes) and asks ShapeTouching before
// it calls its own touch function. The server calls no touch function for a shape: touches are the library's.
//
// ShapeSweep (entity, end, contentmask, out): the entity's volume swept from its origin to end (three floats) through
// the map and the solid entities, by gi.trace's rules with entity as the pass entity (it, what it owns and its owner
// are not clipped); the entity is not moved and its angles do not change during the sweep. An entity without a shape,
// or whose angles are not finite, is swept exactly as gi.trace (origin, mins, maxs, end, entity, contentmask) sweeps
// it, the lag-compensated shot included (a living player's box of no size swept with MASK_SHOT). A shape's sweep is
// never lag-compensated: the other players are where they are now. end is read before out is written, so out may hold
// it.
//   BAD_ENTITY   not a good entity
//   BAD_VALUE    end or out NULL, or end not finite
//   BAD_SOLID    entity is SOLID_BSP
//   OK           out holds the result as TraceEntity's (kp_collision.h): endpos where the origin stops, the plane
//                normal of the surface that stopped it, and entity the number of what stopped it (0 the world), else -1
// On a refusal out (when not NULL) is a clear trace: allsolid 0, startsolid 0, fraction 1, endpos end (zeros when end
// is NULL or not finite), plane_normal zeros, contents 0, entity -1, surface_name empty, surface_flags and
// surface_value 0.
//
// What changes for the library that asked, and only for the entities it gave a shape (KP-RFC 0002, Sections 7 and
// 8.1): gi.trace and gi.pointcontents meet the shape; the entity's absmin and absmax are the turned shape's bounds, so
// gi.BoxEdicts finds it by them; the lag-compensated shot (sv_antilag) moves each player back with its angles and its
// shape; movement modules' traces (qcommon/kpmovecode.h) meet the shape on the server and in a KPNP client's
// prediction; and KP_DRAFT_COLLISION_1's TraceEntity (kp_collision.h): an entity with a shape that is SOLID_BBOX or
// SOLID_TRIGGER with finite angles is swept as that shape, turned in the frame above, with contents CONTENTS_MONSTER
// and an empty surface name; a trigger's shape replaces its inline model; the result's fields are TraceEntity's, its
// plane normal the shape's surface where the box met it. Every other entity is as kp_collision.h says. What does not
// change: mins, maxs, size and s.solid (protocol 32's packed box comes from mins and maxs), the shape of the library's
// own movers unless it uses ShapeSweep, and what protocol 32 clients predict. Protocol 32 clients and KPNP clients that
// do not read the fields below predict the entity's upright box, as they predict a turned brush model, and the server's
// answers correct them where the two differ. Advice: keep mins and maxs the shape's bounds at rest, for gi.trace's
// movers and for the clients that predict the box.
//
// The fields, in kp.entity:
//  - "KP_shape.kind": an integer: 1 a box, 2 a ball; any other value a receiver holds means no shape. This server
//    declares it as an integer of encoding 0 with no divisor.
//  - "KP_shape.mins.x", "KP_shape.mins.y", "KP_shape.mins.z", "KP_shape.maxs.x", "KP_shape.maxs.y", "KP_shape.maxs.z":
//    the box in units, in the entity's frame; a ball as the cube about it (its centre the cube's middle, its radius
//    half a side). This server declares them as signed integers of encoding 1 with divisor 8, so they arrive exact.
// This server sends a shape only for an entity that collides as it and whose s.solid is a packed box (neither 0 nor
// 31), and kind 0 for every other; baselines carry none. A receiver holds the kind in a byte: a declaration of the
// kind, or a value of it, that a byte cannot hold (an angle, a byte run, a value outside 0 to 255) is one a receiver
// need not hold (KP-RFC 0003, Section 5.6), and this engine's client closes the connection for it with reason 7 (cannot
// hold), never as a protocol error. Declared as a real, the kind is taken with its fraction dropped (toward zero: 2.0
// and 2.9 are a ball, 1.5 a box) while that whole number lies from 0 to 255; one that is not a finite number reads as
// 0, no shape. This engine's client takes a length declared as an integer (form 0, encoding 0, 1 or 2, any divisor) or
// as a real not marked exact, as a real; any other declaration of a length (marked exact, an angle, an index or entity,
// a byte run) is one it cannot hold, and it closes the connection for it with reason 7. Every value it takes that is
// not a valid shape is "no shape" for that entity in that frame, never a protocol error: a kind other than 1 or 2, a
// length that is not finite or lies outside -4096 to 4096, a max not above its min by 1/8 or more, a ball's cube whose
// three sides differ. The shape is turned by the entity's angles as the class carries them; this server sends them in
// 16 bits, at most 0.0055 degrees from its own, which moves a point of the shape by about 0.1 unit for each 1000 units
// it lies from the entity's origin. A KPNP client that reads the fields collides its prediction and its other traces
// with the shape.
//
// Without the calls: the library's entities collide as their boxes, it tests a trigger's box itself, and it moves its
// entities with gi.trace.
//
// ---- Other rules ----
//
// KPNP. The name "KP_DRAFT_ENTITY_1" is not listed in a KPNP HELLO: it is a game-interface extension that defines field
// names under the project's prefix, and KPNP needs no extension for such names (KP-RFC 0003, Section 4.7). A server
// closes no connection for it.
// A game host can carry the extension: the calls take integers, floats and pointers to the library's own floats and
// result, and hand the library no pointer into server memory. The host answers them by forwarding each call to the
// server; a host that forwards some groups' calls and not others' fills the others with calls that answer UNAVAILABLE,
// and a host that forwards none gives NULL for the name.
// Depends on: KP-RFC 0002's entry point (kp_ext.h); kp_collision.h for ShapeSweep's result record.
// Conformance: the engine's unit tests unit.sventity (the table's name, size and every call's presence, and each member
// reaching its call), unit.sventdir (every status of the direction calls, in the order given) and unit.entshape (every
// status of the shape calls, in the order given); the engine's test game (tests/game/game.c: its dirprobe and
// shapeprobe lines make each call with each value it refuses), in the server scenarios kpnp_entity_direction and
// entity_shape.

#ifndef KP_ENTITY_H
#define KP_ENTITY_H

#include <stddef.h>
#include <stdint.h>

#include "kp_ext.h"
#include "kp_collision.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_ENTITY_DRAFT1			"KP_DRAFT_ENTITY_1"	// the name for GetExtension

// the statuses the calls answer
#define KP_ENTITY_OK				0
#define KP_ENTITY_BAD_ENTITY		1	// not a good entity (ShapeTouching: also when other is entity)
#define KP_ENTITY_BAD_VALUE			2	// a NULL pointer, or a value outside its range
#define KP_ENTITY_BAD_SOLID			3	// ShapeTouching, ShapeSweep: the entity is SOLID_BSP
#define KP_ENTITY_UNAVAILABLE		4	// the server does not serve the call

#define KP_ENTITY_SHAPE_MAX			4096	// each length of a shape within this of 0, in units

// the table GetExtension (KP_ENTITY_DRAFT1) returns. New calls are added at the end only
typedef struct kp_entity_draft1_s
{
	int32_t		size;				// the bytes of this table the server fills: test a call with KP_ENTITY_HAS

	int32_t		(KP_EXT_CALL *DirectionSet) (int32_t entity, float yaw, float pitch);
	int32_t		(KP_EXT_CALL *DirectionClear) (int32_t entity);

	int32_t		(KP_EXT_CALL *ShapeSetBox) (int32_t entity, const float *mins, const float *maxs);
	int32_t		(KP_EXT_CALL *ShapeSetBall) (int32_t entity, const float *centre, float radius);
	int32_t		(KP_EXT_CALL *ShapeClear) (int32_t entity);
	int32_t		(KP_EXT_CALL *ShapeTouching) (int32_t entity, int32_t other, int32_t *touching);
	int32_t		(KP_EXT_CALL *ShapeSweep) (int32_t entity, const float *end, int32_t contentmask,
					kp_trace_draft1_t *out);
} kp_entity_draft1_t;

// whether the server's table (not NULL) has the call (a member's name): its pointer lies within the table's size
#define KP_ENTITY_HAS(table, call) \
	((table)->size >= (int32_t)(offsetof (kp_entity_draft1_t, call) + sizeof ((table)->call)))

// compile-time checks of where the table's members lie, the same on 32-bit and 64-bit platforms but for the size of a
// pointer: size takes the room of one pointer, and each call one more
#define KP_ENTITY_CHECK(name, cond)	typedef char kp_entity_check_##name[(cond) ? 1 : -1]

KP_ENTITY_CHECK (table_direction_set, offsetof (kp_entity_draft1_t, DirectionSet) == sizeof(void *));
KP_ENTITY_CHECK (table_direction_clear, offsetof (kp_entity_draft1_t, DirectionClear) == 2 * sizeof(void *));
KP_ENTITY_CHECK (table_shape_set_box, offsetof (kp_entity_draft1_t, ShapeSetBox) == 3 * sizeof(void *));
KP_ENTITY_CHECK (table_shape_set_ball, offsetof (kp_entity_draft1_t, ShapeSetBall) == 4 * sizeof(void *));
KP_ENTITY_CHECK (table_shape_clear, offsetof (kp_entity_draft1_t, ShapeClear) == 5 * sizeof(void *));
KP_ENTITY_CHECK (table_shape_touching, offsetof (kp_entity_draft1_t, ShapeTouching) == 6 * sizeof(void *));
KP_ENTITY_CHECK (table_shape_sweep, offsetof (kp_entity_draft1_t, ShapeSweep) == 7 * sizeof(void *));

#ifdef __cplusplus
}
#endif

#endif
