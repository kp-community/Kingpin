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
// kp_entity_shape.h: an entity's own collision shape, the extension "KP_DRAFT_ENTITY_SHAPE_1" (KP-RFC 0002), provided
// by the server.
//
// The server collides every entity that is not a brush model as an upright box: mins to maxs about its origin, never
// turned. A library that asks for this table can give an entity a shape instead, a box that turns with the entity or a
// ball, and the entity is then hit, blocked and touched as that shape wherever the server and its KPNP clients collide.
//
// The file is written to be copied into a module's sources unchanged, with kp_ext.h and kp_collision.h beside it. Its
// comments are the extension's rules. Provided by the server; depends on KP-RFC 0002's entry point (kp_ext.h), and on
// kp_collision.h for its result type alone, not on that extension. Maturity: draft (the contract can still change; a
// change takes a new draft number). The extension has no callbacks: the server calls nothing in the library for it.
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_ENTITY_SHAPE_DRAFT1). NULL (a Kingpin 1.21
// server, kpded2, a server without the extension, a game host that does not carry it): the library's entities collide
// as their boxes, it tests a trigger's box itself, and it moves its entities with gi.trace. The table pointer is valid
// until the server begins to call the library's Shutdown.
//
// What a shape is: one of two kinds, in the entity's own frame:
// - a box: mins to maxs along the entity's axes, about its origin (SetBox);
// - a ball: a centre in the entity's frame and a radius (SetBall).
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
// after changing its angles, as after moving it).
//
// Which entities it applies to. As a target (hit by a trace, the other entity of Touching, TraceEntity's entity), an
// entity collides as its shape when it has one, its solid is SOLID_BBOX or SOLID_TRIGGER and its angles are finite; a
// trigger's shape replaces its inline model as well as its box. Otherwise it collides as before: as its box, or as its
// inline model for a SOLID_BSP entity and for a SOLID_TRIGGER entity whose model index names one. As a mover (Sweep,
// the first entity of Touching) an entity is its shape when it has one and its angles are finite, else its box; a
// SOLID_BSP mover is refused. A shape kept on a SOLID_NOT or SOLID_BSP entity is held, unused as a target, and
// applies again when the solid does; a SOLID_NOT mover is still swept as its shape.
//
// The calls, each with its statuses in the order they are checked. Every pointer is read (out and touching written)
// during the call only, and the server keeps none of them. A refused call changes nothing.
//
// SetBox (entity, mins, maxs): gives entity number entity the box mins to maxs (three floats each) in its frame:
// - KP_ENTITY_SHAPE_BAD_ENTITY: the number is not from 1 to the library's num_edicts - 1, or not below MAX_EDICTS, or
//   the entity is not in use.
// - KP_ENTITY_SHAPE_BAD_VALUE: mins or maxs is NULL, or a length fails the checks above.
// - KP_ENTITY_SHAPE_OK: the entity has the box, rounded; a linked entity is linked again at once, so its bounds follow.
// SetBall (entity, centre, radius): the same for a ball about centre (three floats, in the entity's frame) of radius,
// centre checked as mins and maxs are.
// Clear (entity): KP_ENTITY_SHAPE_BAD_ENTITY as for SetBox, else KP_ENTITY_SHAPE_OK: the entity has no shape; a linked
// entity is linked again at once.
//
// Touching (entity, other, touching): whether entity's volume and other's overlap now:
// - KP_ENTITY_SHAPE_BAD_ENTITY: either number fails SetBox's check, or other is entity.
// - KP_ENTITY_SHAPE_BAD_VALUE: touching is NULL.
// - KP_ENTITY_SHAPE_BAD_SOLID: entity is SOLID_BSP.
// - KP_ENTITY_SHAPE_OK: *touching is 1 when entity's volume (its shape, or its box, at its origin and angles) and
//   other's volume overlap now, surfaces in contact counting as overlap, whatever their contents bits, with no owner or
//   pass-entity rule; 0 when they do not, or other is SOLID_NOT or not linked. Other's volume is its shape (SOLID_BBOX
//   or SOLID_TRIGGER, finite angles); else a SOLID_TRIGGER entity's inline model when its model index names one, else
//   its box; a SOLID_BSP entity's inline model turned by its angles; a SOLID_BBOX entity's box, upright.
// On a refusal *touching is 0 (when touching is not NULL). Touching is a trigger's second step: the library finds the
// candidates with gi.BoxEdicts (whose bounds follow shapes) and asks Touching before it calls its own touch function.
// The server calls no touch function for a shape: touches are the library's, as they always were.
//
// Sweep (entity, end, contentmask, out): entity's volume swept from its origin to end (three floats) through the map
// and the solid entities, by gi.trace's rules with entity as the pass entity (it, what it owns and its owner are not
// clipped); the entity is not moved and its angles do not change during the sweep. An entity without a shape, or whose
// angles are not finite, is swept exactly as gi.trace (origin, mins, maxs, end, entity, contentmask) sweeps it, the
// lag-compensated shot included (a living player's box of no size swept with MASK_SHOT). A shape's sweep is never
// lag-compensated: the other players are where they are now. end is read before out is written, so out may hold it:
// - KP_ENTITY_SHAPE_BAD_ENTITY: as for SetBox.
// - KP_ENTITY_SHAPE_BAD_VALUE: end or out is NULL, or end is not finite.
// - KP_ENTITY_SHAPE_BAD_SOLID: entity is SOLID_BSP.
// - KP_ENTITY_SHAPE_OK: out holds the result as TraceEntity's (kp_collision.h): endpos where the origin stops, the
//   plane normal of the surface that stopped it, and entity the number of what stopped it (0 the world), else -1.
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
// own movers unless it uses Sweep, and what protocol 32 clients predict. Advice: keep mins and maxs the shape's bounds
// at rest, for gi.trace's movers and for the clients that predict the box.
//
// The level: using the extension does not make a level beyond protocol 32 (KP-RFC 0003, Section 2). The level stays an
// open level (Section 7.1); protocol 32 clients (Kingpin 1.21's among them) and KPNP clients that do not read the
// fields below predict the entity's upright box, as they predict a turned brush model, and the server's answers correct
// them where the two differ.
//
// Lifetime of a shape: it lasts until Clear; until the end of the first server frame in which the entity is not in use
// (the server checks after the library's RunFrame); until a level starts or a game is loaded (every level starts with
// none). It is not saved: after a load the library sets it again. The check runs only after a frame the server runs as
// a game frame, not after the frames that settle a level as it starts or loads (those call RunFrame directly), so a
// library that frees an entity and uses its number again before the next game frame, or within one frame, clears or
// sets the shape itself. A freed entity is never linked, so a shape it keeps collides with nothing meanwhile.
//
// Threads and failure: call the functions on the main thread, from within a call the server made into the library
// between its Init and its Shutdown, never from SetGameExtensions. They do not fail in any other way: they never
// long-jump, call the error routine or end the process.
//
// The fields, for another implementer, client or server. In an entity class (KP-RFC 0003); this server declares them
// in kp.entity, after entity direction's fields (game/kp_entity_direction.h), on each level whose classes it declares
// after the library's first lookup of the name since it was loaded (a lookup in a level's SpawnEntities counts for that
// level):
// - "KP_shape.kind": an integer: 1 a box, 2 a ball; any other value a receiver holds means no shape. This server
//   declares it as an integer of encoding 0 with no divisor.
// - "KP_shape.mins.x", "KP_shape.mins.y", "KP_shape.mins.z", "KP_shape.maxs.x", "KP_shape.maxs.y", "KP_shape.maxs.z":
//   the box in units, in the entity's frame; a ball as the cube about it (its centre the cube's middle, its radius half
//   a side). This server declares them as signed integers of encoding 1 with divisor 8, so they arrive exact.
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
// it lies from the entity's origin. The order is the server's choice (KP-RFC 0003, Section 7.2). The field names are
// the version handle of this wire form: a change to the fields takes new names.
//
// What clients see: a KPNP client that reads the fields collides its prediction and its other traces with the shape;
// KPNP demos carry the fields; protocol 32 clients never see them.
//
// KPNP. The name is not listed in KPNP HELLO: it is a game-interface extension that defines field names under the
// project's prefix, and KPNP needs no extension for such names (KP-RFC 0003, Section 4.7). A server closes no
// connection for it.
//
// A game host can carry the extension: the calls take integers, floats and pointers to the library's own floats and
// result, and hand the module no pointer into server memory. The host answers them by forwarding each call to the
// server; a host that does not gives NULL for the name.
//
// Conformance: the engine's test game (tests/game/game.c, its shapeprobe line) calls each function with each refused
// value and checks each status in the order given here; the headless host's server scenario entity_shape
// (tests/server) and the unit test unit.entshape check the rest.

#ifndef KP_ENTITY_SHAPE_H
#define KP_ENTITY_SHAPE_H

#include <stdint.h>

#include "kp_ext.h"
#include "kp_collision.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_ENTITY_SHAPE_DRAFT1		"KP_DRAFT_ENTITY_SHAPE_1"	// the name for GetExtension
#define KP_ENTITY_SHAPE_MAX			4096	// each length within this of 0, in units

// what the calls return (the values of draft 1)
#define KP_ENTITY_SHAPE_OK			0
#define KP_ENTITY_SHAPE_BAD_ENTITY	1	// not from 1 to num_edicts - 1 and below MAX_EDICTS, or not in use (Touching:
										// other the same as entity too)
#define KP_ENTITY_SHAPE_BAD_VALUE	2	// a pointer NULL, a number not finite or past KP_ENTITY_SHAPE_MAX, a box with a
										// max not above its min by 1/8 after rounding, a radius below 1/8 after rounding
#define KP_ENTITY_SHAPE_BAD_SOLID	3	// Touching, Sweep: entity is SOLID_BSP

// the table GetExtension (KP_ENTITY_SHAPE_DRAFT1) returns
typedef struct kp_entity_shape_draft1_s
{
	int32_t		(KP_EXT_CALL *SetBox) (int32_t entity, const float *mins, const float *maxs);
	int32_t		(KP_EXT_CALL *SetBall) (int32_t entity, const float *centre, float radius);
	int32_t		(KP_EXT_CALL *Clear) (int32_t entity);
	int32_t		(KP_EXT_CALL *Touching) (int32_t entity, int32_t other, int32_t *touching);
	int32_t		(KP_EXT_CALL *Sweep) (int32_t entity, const float *end, int32_t contentmask, kp_trace_draft1_t *out);
} kp_entity_shape_draft1_t;

// the layout: five function pointers in this order (checked by C11 and C++11)
#if defined (__cplusplus) || (defined (__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
#include <assert.h>
#include <stddef.h>
static_assert (sizeof (kp_entity_shape_draft1_t) == 5 * sizeof (void *), "kp_entity_shape_draft1_t size");
static_assert (offsetof (kp_entity_shape_draft1_t, SetBox) == 0, "kp_entity_shape_draft1_t layout");
static_assert (offsetof (kp_entity_shape_draft1_t, SetBall) == sizeof (void *), "kp_entity_shape_draft1_t layout");
static_assert (offsetof (kp_entity_shape_draft1_t, Clear) == 2 * sizeof (void *), "kp_entity_shape_draft1_t layout");
static_assert (offsetof (kp_entity_shape_draft1_t, Touching) == 3 * sizeof (void *), "kp_entity_shape_draft1_t layout");
static_assert (offsetof (kp_entity_shape_draft1_t, Sweep) == 4 * sizeof (void *), "kp_entity_shape_draft1_t layout");
#endif

#ifdef __cplusplus
}
#endif

#endif
