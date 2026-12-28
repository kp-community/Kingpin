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
// kp_part_layout.h: how an entity's parts are laid out where it is drawn, the extension "KP_DRAFT_PART_LAYOUT_1"
// (KP-RFC 0002), provided by the server.
//
// A client draws every model of an entity at the entity's origin and angles, with the entity's frame. A library that
// asks for this table declares, for each level, layouts that split an entity's parts into groups, each drawn with a
// turn, a pivot, an offset and a frame of its own, and gives an entity a layout's number; the server sends both to KPNP
// clients.
//
// The file is written to be copied into a module's sources unchanged, with kp_ext.h beside it. Its comments are the
// extension's rules. Provided by the server; depends on KP-RFC 0002's entry point (kp_ext.h) alone. A group that turns
// by the direction uses what KP_DRAFT_ENTITY_DIRECTION_1 (kp_entity_direction.h) sets; without that table, or with no
// direction set, it turns as the entity. Maturity: draft (the contract can still change; a change takes a new draft
// number). The extension has no callbacks: the server calls nothing in the library for it.
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_PART_LAYOUT_DRAFT1). NULL (a Kingpin 1.21
// server, kpded2, a server without the extension, a game host that does not carry it): the library's entities are drawn
// whole, as they always were. The server declares the field below (and the table, when a layout is set) on each level
// whose classes it declares after the library's first lookup of the name since it was loaded (a lookup in a level's
// SpawnEntities counts for that level), so a library that uses the extension asks in SetGameExtensions or Init. The
// table pointer is valid until the server begins to call the library's Shutdown.
//
// What a layout is: layout L, from 1 to KP_PART_LAYOUT_MAX, is a list of up to KP_PART_LAYOUT_GROUPS groups. A group
// names a set of the entity's parts (its mask: model parts 0 to 7, the entity's own model, the models drawn with it by
// its flags) and says how they are drawn:
// - a turn: the entity's angles, or the entity's direction as seen from the entity's own frame, times a yaw and a pitch
//   factor, each held within a clamp;
// - a pivot the group turns about and an offset it is moved by, both in the entity's frame;
// - a frame rule for its model parts and the entity's own model: the entity's frame, or a fixed frame.
// Each entity carries a layout number, 0 for none, which the library sets as it sets a direction.
//
// The contract: a client that draws by layouts draws each group with the pose below, in numbers, given the entity's
// drawn origin, angles, scale and direction. What stays the client's own, described here for information only: how it
// draws an entity without a layout and a model no group holds, the offset and pitch of the model RF2_MONEYBAG draws,
// the frames of attached models, the effects it draws at a part, and the lighting.
//
// The entity's frame, for its angles (pitch, yaw, roll) in degrees: forward and up are those of AngleVectors (pitch,
// yaw, -roll) (q_shared.h), and left is minus its right: x forward, y left, z up. Positive pitch turns the forward axis
// down; positive roll raises the right side. Lengths are in the model's units.
//
// The pose of a group, for an entity drawn at origin O, angles A, scale value s (0 to 2, 0 normal) and frame E (its
// axes as above). A model is drawn grown by k = 1 + s and lifted by L = (0, 0, 24 s) in its own frame before it is
// placed: a model point q lies at O + k E (q + L).
// - The local turn, a yaw y and a pitch p in degrees: (0, 0) for KP_PART_LAYOUT_TURN_ENTITY, and for
//   KP_PART_LAYOUT_TURN_DIRECTION when the entity has no direction. Otherwise the direction's forward vector,
//   AngleVectors (direction pitch, direction yaw, 0), taken along E's axes as (f, l, u):
//   y = atan2 (l, f) and p = -atan2 (u, sqrt (f * f + l * l)), in degrees. When f * f + l * l is below 1e-6 (the
//   direction along E's up axis), y is the yaw of the direction's line (its yaw, turned half a turn when its pitch is
//   beyond 90 either way) less the entity's, taken to -180 to 180. For an entity with pitch and roll 0 this is y = the
//   direction's yaw less the entity's, taken to -180 to 180, and p = the direction's pitch, after a direction pitched
//   beyond 90 either way is taken as the same line (pitch 180 less it, or -180 less it, with the yaw turned half a
//   turn). Then y = clamp (yaw_factor * y, yaw_min, yaw_max) and p = clamp (pitch_factor * p, pitch_min, pitch_max): a
//   product past a clamp is held by it, never wrapped.
// - The group's frame G: the frame of the model angles (p, y, 0) taken in E (each of its axes' components applied to
//   E's axes). The group's angles are G's model angles, their pitch from -90 to 90.
// - The group's origin: O + k (E (pivot + offset + L) - G (pivot + L)), so a point q of a model of the group lies at
//   O + k (E (pivot + offset + L) + G (q - pivot)). With no turn (y and p both 0) the origin is O + k E offset and the
//   angles are A exactly.
// - The frame, for the group's model parts and the entity's own model: KP_PART_LAYOUT_FRAME_ENTITY draws the entity's
//   frame, lerped and animated as the entity's; KP_PART_LAYOUT_FRAME_FIXED draws frame, not lerped and not animated. A
//   fixed frame the model does not have is drawn as such a frame sent by the server is. The attached models take the
//   group's origin and angles and keep the client's own frames. A server model in a part of an entity whose model
//   index is 255 is drawn with no animation request, whatever the rule.
// - Precision: a client draws the pose to float rounding; it is exact only where this text says so (no turn gives A). A
//   pitch factor other than 1 can turn the group half a turn as the direction crosses E's up axis; the clamps are the
//   remedy. An origin or angle of the pose that is not a finite number gives the entity's pose.
// So a factor of 1 with open clamps points the group's forward axis along the direction for any tilt of the entity, and
// the pivot stays where the entity's frame puts it whatever the turn.
//
// Which parts: a part is in at most one group of a layout. A model whose part no group holds is drawn as the client
// draws it without a layout (the client's own; for an entity whose model index is not 255, at the entity's pose and
// frame). The colour shell is drawn with the pose and frame rule of the model it covers.
//
// The calls, each with its statuses in the order they are checked. A refused call changes nothing.
//
// SetLayout (layout, groups, count): layout number layout holds the count groups at groups:
// - KP_PART_LAYOUT_NOT_NOW: the call is not made within the level's SpawnEntities (a loaded game's included).
// - KP_PART_LAYOUT_BAD_LAYOUT: layout is not from 1 to KP_PART_LAYOUT_MAX.
// - KP_PART_LAYOUT_BAD_VALUE: count is not from 0 to KP_PART_LAYOUT_GROUPS; groups is NULL with count above 0; a
//   group's parts is 0, has a bit outside KP_PART_LAYOUT_ALL, or names a part another group of the call names; turn or
//   frame_rule is above its largest value; a factor, clamp, pivot or offset value is not a finite number; a factor lies
//   outside -KP_PART_LAYOUT_MAX_FACTOR to KP_PART_LAYOUT_MAX_FACTOR; yaw_min or yaw_max lies outside -180 to 180,
//   pitch_min or pitch_max outside -90 to 90, or a min lies above its max; a pivot or offset coordinate lies outside
//   -KP_PART_LAYOUT_MAX_LENGTH to KP_PART_LAYOUT_MAX_LENGTH; frame is above KP_PART_LAYOUT_MAX_FRAME (whatever the
//   frame rule).
// - KP_PART_LAYOUT_NO_ROOM: with this layout the level's KPNP tables would hold more than 65536 entries in all, or more
//   than 4194304 bytes of values at the time of the call (KP-RFC 0003, Section 4.5's defaults, which this engine's
//   client states). The layouts' table takes one entry more than the highest layout set and 128 bytes a group; the
//   other tables' entries are as kp_wide_tables.h counts them. Names registered after the call can still take the
//   level past the bytes bound with the layouts; a layout that is then not sent is drawn by KPNP clients as none.
// - KP_PART_LAYOUT_OK: the layout holds the groups as given, no value rounded; count 0 empties it, and is never
//   refused for room.
// Once a layout is set, a later DeclareTables (KP_DRAFT_WIDE_TABLES_1) in the same SpawnEntities counts the layouts'
// table's entries too, and refuses tables that would take the level past the bound with them.
//
// SetEntity (entity, layout): entity number entity carries the layout number layout:
// - KP_PART_LAYOUT_BAD_ENTITY: the number is not from 1 to the library's num_edicts - 1, or not below MAX_EDICTS, or
//   the entity is not in use.
// - KP_PART_LAYOUT_BAD_LAYOUT: layout is not from 0 to KP_PART_LAYOUT_MAX.
// - KP_PART_LAYOUT_OK: the entity carries the number; 0 removes it. A number whose layout is not set, or empty, is
//   drawn as none. SetEntity may be called at any time of the level.
//
// Lifetime: layouts last for the level. Every level, a loaded game's too, starts with none, and they can be set only
// during its SpawnEntities. An entity's number lasts until SetEntity (entity, 0); until the end of the first server
// frame in which the entity is not in use (the server checks after the library's RunFrame); until the next level
// starts. Neither is saved: a loaded game's SpawnEntities sets the layouts again, and the library sets its entities'
// numbers after it reads the level.
//
// Threads and failure: call the functions on the main thread, from within a call the server made into the library
// between its Init and its Shutdown, never from SetGameExtensions. They do not fail in any other way: they never
// long-jump, call the error routine or end the process. The server reads groups during the call only, and keeps no
// pointer it was given.
//
// The level: using the extension does not make a level beyond protocol 32 (KP-RFC 0003, Section 2). The level stays an
// open level (Section 7.1); protocol 32 clients (Kingpin 1.21's among them) and KPNP clients that do not read the table
// and the field below draw each entity whole, as before.
//
// The wire, for another implementer, client or server (KP-RFC 0003):
// - The level table "KP_part_layouts": entries 0 to the highest layout set, at most 256, each value at most 1280 bytes.
//   This server declares it on a level where a layout is set, with as many entries as the highest needs. Entry L is
//   layout L's text: for each group in order, sixteen words of eight lowercase hexadecimal digits, most significant
//   first: parts, turn, yaw_factor, pitch_factor, yaw_min, yaw_max, pitch_min, pitch_max, pivot x, y, z, offset x, y,
//   z, frame_rule, frame. An integer is the word's value, a real the IEEE 754 binary32 bits of its value. Entry 0 and
//   every layout not set are empty. A receiver takes an entry only when its length is a whole number of groups from 1
//   to 10, every byte is 0 to 9 or a to f, and the groups it holds obey SetLayout's rules; any other entry is "no
//   layout" for the entities that name it, never a protocol error.
// - The entity field "KP_part_layout": an integer from 0 to 255, the entity's layout number, 0 none; a value above 255
//   is one a receiver need not hold (KP-RFC 0003, Section 5.6). In an entity class; this server declares it in
//   kp.entity as an unsigned integer of encoding 0 with no divisor, after the class's other fields (other extensions'
//   fields may follow it), on each level whose classes it declares after the library's first lookup of the name, set or
//   not. The order is the server's choice (KP-RFC 0003, Section 7.2). Baselines carry none.
// An entity whose number's entry is empty, refused or not yet arrived is drawn as with no layout: neither side waits
// for a TABLESET (KP-RFC 0003, Section 7.5). This engine's client binds a table of that name only when it has 256
// entries or fewer, and only the first of that name in a level; it leaves any other unbound (no layouts in that level)
// and closes no connection for it. The table's and the field's names are the version handle of this wire form: a change
// to the text or the field takes new names.
//
// What clients see: KPNP clients that read the table and the field draw by them; KPNP demos carry them; protocol 32
// clients never see them.
//
// KPNP. The name is not listed in KPNP HELLO: it is a game-interface extension that defines table and field names under
// the project's prefix, and KPNP needs no extension for such names (KP-RFC 0003, Section 4.7). A server closes no
// connection for it.
//
// A game host can carry the extension: SetLayout's groups are the library's own records, at most KP_PART_LAYOUT_GROUPS
// of 64 bytes (640 bytes), which the host copies and forwards with the call; SetEntity takes two integers. The calls
// hand the module no pointer. A host that does not forward them gives NULL for the name.
//
// The direction of an entity the player steers or rides: the library sets the direction the player looks along in the
// world, the tilt of what the player rides included, so that other clients draw the entity as the player's own client
// draws it. That is the view's yaw (the player's v_angle) and its pitch plus the pitch the view is tilted by: in a
// movement module's mode whose view rules carry KPM_VIEW_PITCH (qcommon/kpmovecode.h), the step's vehicle_vec[0],
// positive the nose down. The server does not hand the library vehicle_vec: the library reads the pitch where the
// module keeps it (its state record, KP_DRAFT_MOVE_STATE_1) or works it out as the module does. A direction has no
// roll: what the player rides is rolled by the entity's angles, and the view's kick (kick_angles) is in neither. This
// engine's client turns its own player's entity by its predicted view so tilted, so a group of factor 1 points where
// the player looks on every client.
//
// Conformance: the engine's test game (tests/game/game.c, its layoutprobe line) calls SetLayout and SetEntity with each
// refused value and checks each status in the order given here; the headless host's server scenario part_layout
// (tests/server) and the unit tests unit.partlayout and unit.svpartlayout check the rest.

#ifndef KP_PART_LAYOUT_H
#define KP_PART_LAYOUT_H

#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_PART_LAYOUT_DRAFT1		"KP_DRAFT_PART_LAYOUT_1"	// the name for GetExtension

// what the calls return (the values of draft 1)
#define KP_PART_LAYOUT_OK			0
#define KP_PART_LAYOUT_BAD_ENTITY	1	// SetEntity: not from 1 to num_edicts - 1 and below MAX_EDICTS, or not in use
#define KP_PART_LAYOUT_BAD_LAYOUT	2	// a layout number out of range
#define KP_PART_LAYOUT_BAD_VALUE	3	// SetLayout: the groups break a rule above
#define KP_PART_LAYOUT_NOT_NOW		4	// SetLayout outside the level's SpawnEntities
#define KP_PART_LAYOUT_NO_ROOM		5	// SetLayout: the level's tables would pass KPNP's entries or bytes

#define KP_PART_LAYOUT_MAX			255		// layouts 1 to 255; 0 is "none"
#define KP_PART_LAYOUT_GROUPS		10		// groups in a layout, at most
#define KP_PART_LAYOUT_MAX_FACTOR	16.0f	// a factor lies from -16 to 16
#define KP_PART_LAYOUT_MAX_LENGTH	4096.0f	// a pivot's or offset's coordinate lies from -4096 to 4096
#define KP_PART_LAYOUT_MAX_FRAME	65535u	// a fixed frame lies from 0 to 65535

// the parts a group's mask names
#define KP_PART_LAYOUT_PART(n)		(1u << (n))	// model part n, 0 to 7 (for model index 255, part 3 is the weapon)
#define KP_PART_LAYOUT_MODEL		(1u << 8)	// the entity's own model (its model index, when it is not 255)
#define KP_PART_LAYOUT_ATTACHED		(1u << 9)	// the models the engine draws with the entity by its flags
												// (RF2_MONEYBAG, EF_POWERSCREEN)
#define KP_PART_LAYOUT_ALL			0x3ffu

#define KP_PART_LAYOUT_TURN_ENTITY		0u	// the entity's angles
#define KP_PART_LAYOUT_TURN_DIRECTION	1u	// the entity's direction, by factors and clamps
#define KP_PART_LAYOUT_FRAME_ENTITY		0u	// the entity's frame, lerped as the entity's
#define KP_PART_LAYOUT_FRAME_FIXED		1u	// frame, not lerped

// a group of a layout
typedef struct kp_part_group_draft1_s
{
	uint32_t	parts;			// KP_PART_LAYOUT_PART (n), _MODEL, _ATTACHED
	uint32_t	turn;			// KP_PART_LAYOUT_TURN_*
	float		yaw_factor, pitch_factor;
	float		yaw_min, yaw_max;		// degrees, -180 to 180
	float		pitch_min, pitch_max;	// degrees, -90 to 90
	float		pivot[3];		// in the entity's frame: x forward, y left, z up
	float		offset[3];
	uint32_t	frame_rule;		// KP_PART_LAYOUT_FRAME_*
	uint32_t	frame;			// KP_PART_LAYOUT_FRAME_FIXED's frame
} kp_part_group_draft1_t;

// the table GetExtension (KP_PART_LAYOUT_DRAFT1) returns
typedef struct kp_part_layout_draft1_s
{
	int32_t		(KP_EXT_CALL *SetLayout) (int32_t layout, const kp_part_group_draft1_t *groups, int32_t count);
	int32_t		(KP_EXT_CALL *SetEntity) (int32_t entity, int32_t layout);
} kp_part_layout_draft1_t;

// the layouts: a group of 64 bytes, the table two function pointers in this order (checked by C11 and C++11)
#if defined (__cplusplus) || (defined (__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
#include <assert.h>
#include <stddef.h>
static_assert (sizeof (kp_part_group_draft1_t) == 64, "kp_part_group_draft1_t size");
static_assert (offsetof (kp_part_group_draft1_t, parts) == 0, "kp_part_group_draft1_t layout");
static_assert (offsetof (kp_part_group_draft1_t, turn) == 4, "kp_part_group_draft1_t layout");
static_assert (offsetof (kp_part_group_draft1_t, yaw_factor) == 8, "kp_part_group_draft1_t layout");
static_assert (offsetof (kp_part_group_draft1_t, pitch_factor) == 12, "kp_part_group_draft1_t layout");
static_assert (offsetof (kp_part_group_draft1_t, yaw_min) == 16, "kp_part_group_draft1_t layout");
static_assert (offsetof (kp_part_group_draft1_t, yaw_max) == 20, "kp_part_group_draft1_t layout");
static_assert (offsetof (kp_part_group_draft1_t, pitch_min) == 24, "kp_part_group_draft1_t layout");
static_assert (offsetof (kp_part_group_draft1_t, pitch_max) == 28, "kp_part_group_draft1_t layout");
static_assert (offsetof (kp_part_group_draft1_t, pivot) == 32, "kp_part_group_draft1_t layout");
static_assert (offsetof (kp_part_group_draft1_t, offset) == 44, "kp_part_group_draft1_t layout");
static_assert (offsetof (kp_part_group_draft1_t, frame_rule) == 56, "kp_part_group_draft1_t layout");
static_assert (offsetof (kp_part_group_draft1_t, frame) == 60, "kp_part_group_draft1_t layout");
static_assert (sizeof (kp_part_layout_draft1_t) == 2 * sizeof (void *), "kp_part_layout_draft1_t size");
static_assert (offsetof (kp_part_layout_draft1_t, SetLayout) == 0, "kp_part_layout_draft1_t layout");
static_assert (offsetof (kp_part_layout_draft1_t, SetEntity) == sizeof (void *), "kp_part_layout_draft1_t layout");
#endif

#ifdef __cplusplus
}
#endif

#endif
