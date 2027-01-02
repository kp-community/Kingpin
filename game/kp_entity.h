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
//   shape       a collision shape of the entity's own, a box that turns with it, a ball or a capsule, in place of its
//               upright box
//   layout      groups of an entity's parts, each drawn with its own turn, pivot, offset and frame
//   light       lights an entity carries, drawn where the entity is drawn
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
//  - a call is there when KP_ENTITY_HAS (table, Call) is true, and then its pointer is not NULL. It is false for a NULL
//    table. Test once, after GetExtension, for each call the library uses; never read a call that is not there, and
//    never compare size with a fixed number;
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
// Lifetime. A direction, a shape, a layout number or a light number lasts until the library clears it (DirectionClear,
// ShapeClear, LayoutSet (entity, 0), LightSet (entity, 0)), until the entity is no longer in use at the end of a game
// frame (the server checks after the library's RunFrame), or until a level starts or a saved game is loaded. Every
// level starts with none and nothing is saved: after a load the library gives them again. The server checks only after
// the frames it runs as game frames, not after the frames that settle a level as it starts or loads. So a library that
// frees an entity and uses its number again before the next check clears or sets that number's direction, shape,
// layout number and light number itself.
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
// entity's other parts should show. A library that pitches a player's model by a share of its view puts the view in the
// direction, and keeps in the angles' pitch what the parts that do not follow the direction show. For an entity the
// player steers or rides, the direction is the view in the world (the end of the Part layout group of calls below says
// which).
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
// turned. A library can give an entity a shape instead, a box that turns with the entity, a ball or a capsule, and the
// entity is then hit, blocked and touched as that shape wherever the server and its KPNP clients collide.
//
// What a shape is: one of three kinds, in the entity's own frame:
//  - a box: mins to maxs along the entity's axes, about its origin (ShapeSetBox);
//  - a ball: a centre in the entity's frame and a radius (ShapeSetBall);
//  - a capsule: every point within a radius of the segment from a to b, both ends in the entity's frame
//    (ShapeSetCapsule).
// The entity's frame, for its angles (pitch, yaw, roll) in degrees: forward and up are those of AngleVectors (pitch,
// yaw, -roll) (q_shared.h), and left is minus its right; a shape's x runs forward, its y left and its z up. Positive
// pitch turns the forward axis down; positive roll raises the right side. That is the frame a model is drawn in, so a
// shape lies where the entity's model is seen (AngleVectors (angles) itself, by which brush models collide, rolls the
// other way); the numbers above are the rule, the drawing is their explanation.
// Each length (a box's six; a ball's centre's three and its radius; a capsule's two ends' six and its radius) is
// checked to be a finite number within KP_ENTITY_SHAPE_MAX of 0, then rounded to the nearest 1/8 of a unit, halves away
// from zero (roundf (v * 8) / 8), then checked for thickness: after rounding each max of a box lies above its min by
// 1/8 or more, a radius is 1/8 or more, and a ball's centre and each end of a capsule, plus and minus the radius, lie
// within KP_ENTITY_SHAPE_MAX of 0. The shape follows the entity: the server turns it by the entity's angles at each
// trace, and takes its bounds at each gi.linkentity (link the entity after changing its angles, as after moving it). A
// freed entity is never linked, so a shape it keeps until the server's check collides with nothing.
//
// Which entities it applies to. As a target (hit by a trace, the other entity of ShapeTouching, TraceEntity's entity),
// an entity collides as its shape when it has one, its solid is SOLID_BBOX or SOLID_TRIGGER and its angles are finite;
// a trigger's shape replaces its inline model as well as its box. Otherwise it collides as an entity without a shape
// does: as its box, or as its inline model for a SOLID_BSP entity and for a SOLID_TRIGGER entity whose model index
// names one. As a mover (ShapeSweep, the first entity of ShapeTouching) an entity is its shape when it has one and its
// angles are finite, else its box; a SOLID_BSP mover is refused. A shape kept on a SOLID_NOT or SOLID_BSP entity is
// held, unused as a target, and applies again when the solid does; a SOLID_NOT mover is still swept as its shape.
//
// ShapeSetBox (entity, mins, maxs): the entity's shape becomes the box mins to maxs (three floats each) in its frame.
//   BAD_ENTITY   not a good entity
//   BAD_VALUE    mins or maxs NULL, or a length that fails the checks above
//   OK           the entity has the box, rounded; a linked entity is linked again at once, so its bounds follow
// ShapeSetBall (entity, centre, radius): the same for a ball about centre (three floats, in the entity's frame) of
// radius; centre is checked as mins and maxs are.
// ShapeSetCapsule (entity, a, b, radius): the same for a capsule of radius about the segment from a to b (three floats
// each, in the entity's frame); a and b are checked as mins and maxs are. A capsule whose two ends are one point once
// rounded is the ball of that radius about it: the server holds it, sends it and answers for it exactly as after
// ShapeSetBall (entity, a, radius). It is appended after the light calls.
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
// 8.1):
//  - gi.trace and gi.pointcontents meet the shape;
//  - the entity's absmin and absmax are the turned shape's bounds, so gi.BoxEdicts finds it by them;
//  - the lag-compensated shot (sv_antilag) moves each player back with its angles and its shape;
//  - movement modules' traces (qcommon/kpmovecode.h) meet the shape on the server and in a KPNP client's prediction;
//  - KP_DRAFT_COLLISION_1's TraceEntity (kp_collision.h) sweeps an entity with a shape that is SOLID_BBOX or
//    SOLID_TRIGGER with finite angles as that shape, turned in the frame above, with contents CONTENTS_MONSTER and an
//    empty surface name. A trigger's shape replaces its inline model. The result's fields are TraceEntity's, its plane
//    normal the shape's surface where the box met it. Every other entity is as kp_collision.h says.
// What does not change: mins, maxs, size and s.solid (protocol 32's packed box comes from mins and maxs), the shape of
// the library's own movers unless it uses ShapeSweep, and what protocol 32 clients predict. Protocol 32 clients and
// KPNP clients that do not read the fields below predict the entity's upright box, as they predict a turned brush
// model, and the server's answers correct them where the two differ.
// Advice: keep mins and maxs the shape's bounds at rest, for gi.trace's movers and for the clients that predict the
// box.
//
// The fields, in kp.entity:
//  - "KP_shape.kind": an integer: 1 a box, 2 a ball, 3 a capsule; any other value a receiver holds means no shape,
//    and a receiver that knows no capsule takes 3 so. This server declares it as an integer of encoding 0 with no
//    divisor.
//  - "KP_shape.mins.x", "KP_shape.mins.y", "KP_shape.mins.z", "KP_shape.maxs.x", "KP_shape.maxs.y", "KP_shape.maxs.z":
//    the shape's bounds in units, in the entity's frame: a box itself; a ball as the cube about it (its centre the
//    cube's middle, its radius half a side); a capsule as the box about it (the lower of its ends' coordinates less
//    the radius, the higher plus it). This server declares them as signed integers of encoding 1 with divisor 8, so
//    they arrive exact.
//  - "KP_shape.a.x", "KP_shape.a.y", "KP_shape.a.z", "KP_shape.b.x", "KP_shape.b.y", "KP_shape.b.z": a capsule's two
//    ends in units, in the entity's frame; its radius is how far its box lies beyond them. This server sends 0 for
//    the other kinds, and a receiver ignores them there. Declared as the bounds are.
// What this server sends: a shape only for an entity that collides as it and whose s.solid is a packed box (neither 0
// nor 31), and kind 0 for every other; baselines carry none. The shape is turned by the entity's angles as the class
// carries them; this server sends them in 16 bits, at most 0.0055 degrees from its own, which moves a point of the
// shape by about 0.1 unit for each 1000 units it lies from the entity's origin.
// What a receiver holds:
//  - the kind, in a byte: a declaration of the kind, or a value of it, that a byte cannot hold (an angle, a byte run, a
//    value outside 0 to 255) is one a receiver need not hold (KP-RFC 0003, Section 5.6), and this engine's client
//    closes the connection for it with reason 7 (cannot hold), never as a protocol error. Declared as a real, the kind
//    is taken with its fraction dropped (toward zero: 2.0 and 2.9 are a ball, 1.5 a box) while that whole number lies
//    from 0 to 255; one that is not a finite number reads as 0, no shape.
//  - a length: this engine's client takes one declared as an integer (form 0, encoding 0, 1 or 2, any divisor), or as
//    a real not marked exact, as a real; any other declaration of a length (marked exact, an angle, an index or
//    entity, a byte run) is one it cannot hold, and it closes the connection for it with reason 7.
// Every value this engine's client takes that is not a valid shape is "no shape" for that entity in that frame, never
// a protocol error: a kind other than 1, 2 or 3; a length that is not finite or lies outside -4096 to 4096; a max not
// above its min by 1/8 or more; a ball's cube whose three sides differ; a capsule whose two ends lie less than 1/8
// apart along every axis, or whose box does not lie the same distance, 1/8 or more, beyond its ends on all six sides.
// A KPNP client that reads the fields collides its prediction and its other traces with the shape.
//
// Without the calls: the library's entities collide as their boxes, it tests a trigger's box itself, and it moves its
// entities with gi.trace. A server with the other shape calls but not ShapeSetCapsule: the library gives the entity a
// box or a ball that holds the capsule.
//
// ---- Part layout ----
//
// A client draws every model of an entity at the entity's origin and angles, with the entity's frame. A library can
// define, for each level, layouts that split an entity's parts into groups, each drawn with a turn, a pivot, an offset
// and a frame of its own, and give an entity a layout's number; the server sends both to KPNP clients. A group that
// turns by the direction turns by what DirectionSet gives; with no direction set it turns as the entity.
//
// What a layout is: layout L, from 1 to KP_ENTITY_LAYOUT_MAX, is a list of up to KP_ENTITY_LAYOUT_GROUPS groups. A
// group names a set of the entity's parts (its mask: model parts 0 to 7, the entity's own model, the models drawn with
// it by its flags) and says how they are drawn:
//  - a turn: the entity's angles, or the entity's direction as seen from the entity's own frame, times a yaw and a
//    pitch factor, each held within a clamp;
//  - a pivot the group turns about and an offset it is moved by, both in the entity's frame;
//  - a frame rule for its model parts and the entity's own model: the entity's frame, or a fixed frame.
// Each entity carries a layout number, 0 for none.
//
// The contract: a client that draws by layouts draws each group with the pose below, in numbers, given the entity's
// drawn origin, angles, scale and direction. What stays the client's own, described here for information only: how it
// draws an entity without a layout and a model no group holds, the offset and pitch of the model RF2_MONEYBAG draws,
// the frames of attached models, the effects it draws at a part, and the lighting.
//
// The entity's frame is the shape's (above): x forward, y left, z up. Lengths are in the model's units.
//
// The pose of a group, for an entity drawn at origin O, angles A, scale value s (0 to 2, 0 normal) and frame E (its
// axes as above). A model is drawn grown by k = 1 + s and lifted by L = (0, 0, 24 s) in its own frame before it is
// placed: a model point q lies at O + k E (q + L).
//  - The local turn, a yaw y and a pitch p in degrees: (0, 0) for KP_ENTITY_LAYOUT_TURN_ENTITY, and for
//    KP_ENTITY_LAYOUT_TURN_DIRECTION when the entity has no direction. Otherwise the direction's forward vector,
//    AngleVectors (direction pitch, direction yaw, 0), taken along E's axes as (f, l, u):
//    y = atan2 (l, f) and p = -atan2 (u, sqrt (f * f + l * l)), in degrees. When f * f + l * l is below 1e-6 (the
//    direction along E's up axis), y is the yaw of the direction's line (its yaw, turned half a turn when its pitch is
//    beyond 90 either way) less the entity's, taken to -180 to 180. For an entity with pitch and roll 0 this is y = the
//    direction's yaw less the entity's, taken to -180 to 180, and p = the direction's pitch, after a direction pitched
//    beyond 90 either way is taken as the same line (pitch 180 less it, or -180 less it, with the yaw turned half a
//    turn). Then y = clamp (yaw_factor * y, yaw_min, yaw_max) and p = clamp (pitch_factor * p, pitch_min, pitch_max):
//    a product past a clamp is held by it, never wrapped.
//  - The group's frame G: the frame of the model angles (p, y, 0) taken in E (each of its axes' components applied to
//    E's axes). The group's angles are G's model angles, their pitch from -90 to 90.
//  - The group's origin: O + k (E (pivot + offset + L) - G (pivot + L)), so a point q of a model of the group lies at
//    O + k (E (pivot + offset + L) + G (q - pivot)). With no turn (y and p both 0) the origin is O + k E offset and the
//    angles are A exactly.
//  - The frame, for the group's model parts and the entity's own model: KP_ENTITY_LAYOUT_FRAME_ENTITY draws the
//    entity's frame, lerped and animated as the entity's; KP_ENTITY_LAYOUT_FRAME_FIXED draws frame, not lerped and not
//    animated. A fixed frame the model does not have is drawn as the client draws any frame number the model lacks. The
//    attached models take the group's origin and angles and keep the client's own frames. A server model in a part of
//    an entity whose model index is 255 is drawn with no animation request, whatever the rule.
//  - Precision: a client draws the pose to float rounding; it is exact only where this text says so (no turn gives A).
//    A pitch factor other than 1 can turn the group half a turn as the direction crosses E's up axis; the clamps are
//    the remedy. An origin or angle of the pose that is not a finite number gives the entity's pose.
// So a factor of 1 with open clamps points the group's forward axis along the direction for any tilt of the entity, and
// the pivot stays where the entity's frame puts it whatever the turn.
//
// Which parts: a part is in at most one group of a layout. A model whose part no group holds is drawn as the client
// draws it without a layout (the client's own; for an entity whose model index is not 255, at the entity's pose and
// frame). The colour shell is drawn with the pose and frame rule of the model it covers.
//
// LayoutDefine (layout, groups, count): layout number layout holds the count groups at groups.
//   BAD_TIME     the call is not made within the level's SpawnEntities (a loaded game's included)
//   BAD_LAYOUT   layout not from 1 to KP_ENTITY_LAYOUT_MAX
//   BAD_VALUE    count not from 0 to KP_ENTITY_LAYOUT_GROUPS; groups NULL with count above 0; a group's parts 0, with a
//                bit outside KP_ENTITY_LAYOUT_ALL, or naming a part another group of the call names; turn or frame_rule
//                above its largest value; a factor, clamp, pivot or offset value not a finite number; a factor outside
//                -KP_ENTITY_LAYOUT_MAX_FACTOR to KP_ENTITY_LAYOUT_MAX_FACTOR; yaw_min or yaw_max outside -180 to 180,
//                pitch_min or pitch_max outside -90 to 90, or a min above its max; a pivot or offset coordinate outside
//                -KP_ENTITY_LAYOUT_MAX_LENGTH to KP_ENTITY_LAYOUT_MAX_LENGTH; frame above KP_ENTITY_LAYOUT_MAX_FRAME
//                (whatever the frame rule)
//   NO_ROOM      with this layout the level's KPNP tables would hold more than 65536 entries in all, or more than
//                4194304 bytes of values at the time of the call (KP-RFC 0003, Section 4.5's defaults, which this
//                engine's client states). The layouts' table takes one entry more than the highest layout defined and
//                128 bytes a group; the lights' table takes what LightDefine says, and the other tables' entries are
//                as kp_tables.h counts them, the binding table of kp_hud.h included (KP_HUD_BINDINGS entries and
//                their bytes, once the library has looked KP_DRAFT_HUD_1 up). Names registered after the call can
//                still take the level past the bytes bound with the layouts; a layout that is then not sent is drawn
//                by KPNP clients as none
//   OK           the layout holds the groups as given, no value rounded; count 0 empties it, and is never refused for
//                room
// Once a layout is defined, a later SizesDeclare (KP_DRAFT_TABLES_1) in the same SpawnEntities counts the layouts'
// table's entries too, and refuses tables that would take the level past the bound with them.
// LayoutSet (entity, layout): the entity carries the layout number layout, at any time of the level.
//   BAD_ENTITY   not a good entity
//   BAD_LAYOUT   layout not from 0 to KP_ENTITY_LAYOUT_MAX
//   OK           done; 0 removes the number. A number whose layout is not defined, or empty, is drawn as none
//
// The layouts last for the level. Every level, a loaded game's too, starts with none, and they can be defined only
// during its SpawnEntities, so a loaded game's SpawnEntities defines them again; the library sets its entities' numbers
// after it reads the level.
//
// The level table and the field (KP-RFC 0003):
//  - The level table "KP_part_layouts": entries 0 to the highest layout defined, at most 256, each value at most 1280
//    bytes. This server declares it on a level where a layout is defined, with as many entries as the highest needs.
//    Entry L is layout L's text: for each group in order, sixteen words of eight lowercase hexadecimal digits, most
//    significant first: parts, turn, yaw_factor, pitch_factor, yaw_min, yaw_max, pitch_min, pitch_max, pivot x, y, z,
//    offset x, y, z, frame_rule, frame. An integer is the word's value, a real the IEEE 754 binary32 bits of its value.
//    Entry 0 and every layout not defined are empty. A receiver takes an entry only when its length is a whole number
//    of groups from 1 to 10, every byte is 0 to 9 or a to f, and the groups it holds obey LayoutDefine's rules; any
//    other entry is "no layout" for the entities that name it, never a protocol error.
//  - The field "KP_part_layout", in kp.entity: an integer from 0 to 255, the entity's layout number, 0 none; a value
//    above 255 is one a receiver need not hold (KP-RFC 0003, Section 5.6). This server declares it as an unsigned
//    integer of encoding 0 with no divisor, whether or not the level defines a layout. Baselines carry none.
// An entity whose number's entry is empty, refused or not yet arrived is drawn as with no layout: neither side waits
// for a TABLESET (KP-RFC 0003, Section 7.5). A KPNP client whose stated limits cannot hold the level's tables with
// "KP_part_layouts" is closed with reason 2 before the level is sent to it (KP-RFC 0003, Section 7.6), as kp_tables.h
// says of its tables. This engine's client binds a table of that name only when it has 256 entries or fewer, and only
// the first of that name in a level; it leaves any other unbound (no layouts in that level) and closes no connection
// for it. The table's name fixes its text's form and meaning: a change to either takes a new name. Protocol 32 clients
// and KPNP clients that do not read the table and the field draw each entity whole.
//
// The direction of an entity the player steers or rides: the library sets the direction the player looks along in the
// world, so that other clients draw the entity as the player's own client draws it. That is the view's yaw and pitch
// (the player's v_angle): a movement module's mode does not tilt the view. A direction has no roll: what the player
// rides is rolled by the entity's angles, and the view's kick (kick_angles) is in neither. This engine's client turns
// its own player's entity by its predicted view, so a group of factor 1 points where the player looks on every client.
//
// Without the calls: the library's entities are drawn whole, every model at the entity's origin, angles and frame.
//
// ---- Light ----
//
// A client lights what it draws with the map's lighting and its effects' lights. A library can define, for each level,
// lights an entity carries, and give an entity a light number; the server sends both to KPNP clients, which draw each
// light where the entity is drawn, every frame, with no further call. A light follows the entity, its direction, or
// one of the entity's parts as the client draws it (with the part's layout group when a layout holds the part).
//
// What a light is: a point light, which shines every way, or a spot light, which shines in a cone; a colour and a
// range; for a spot, its cone, how bright its cone shows in the air, and a picture shone through it; whether it casts
// shadows; a glow at the light itself (a flare); a light style that animates it. How a client draws a light (how it
// falls off across its range and cone, how soft its shadows are, what it lights besides the map and the models, and
// what the player's own settings allow) is the client's own: the contract is the values below, not a picture.
//
// The text. LightDefine takes a light number's lights as text in the syntax of a map's entities: one or more blocks,
// each "{", then pairs of a key and a value, then "}"; a key or a value is a word, or a string in double quotes, read
// as COM_Parse (q_shared.c) reads a map's entities: "//" starts a comment that runs to the line's end, and a word or
// string has at most 127 characters (a longer one is refused). Each block is one light. Every value given is checked
// against its range whether the light uses it or not. The keys (a number is written as C writes a float, with a '.' as
// its decimal point):
//   kind         "point" or "spot". Default "point"
//   color        three numbers, red, green and blue, each from 0 to 16. Default "1 1 1": a colour of 1 lights a
//                surface as the map's brightest light does
//   intensity    a number from 0 to 16, color is multiplied by it. Default 1. Each product lies within 16
//   range        units, from 1 to 65536: the light reaches no further. Default 300
//   cone         a spot's full angle in degrees, from 1 to 170. Default 60. Used only by a spot
//   cone_inner   the full angle in degrees inside which a spot is at its brightest, from 0 to cone. Default 0. Used
//                only by a spot
//   shadows      0 or 1: what the light shines on casts shadows from it. Default 0
//   nearclip     units, from 0 to range: nothing nearer the light than this casts a shadow from it. Default 4
//   beam         a number from 0 to 16: how bright a spot's cone shows in the air (0, the default, not at all). Used
//                only by a spot
//   flare        a number from 0 to 16: how bright a glow shows at the light itself, as a lamp's lens does when
//                looked at (0, the default, not at all). What a client draws in front of the glow hides it; a
//                spot's fades as the eye leaves its cone
//   flare_size   units, from 1 to 1024: the glow's width. Default 8. Used only with a flare above 0
//   flare_offset three numbers, x forward, y left, z up along the light's own axes (its aim turned by angles), each
//                from -4096 to 4096: where the glow is from the light's origin. Default "0 0 0". It grows with the
//                entity's scale, as offset does. Used only with a flare above 0
//   style        a light style, 0 to 255: the light's colour is multiplied by the style's value as the level's styles
//                animate (the configuration strings gi.configstring sets at CS_LIGHTS). Default: none
//   cookie       a picture's name, relative to the game folder, with its extension, at most 63 printable characters,
//                with no "..", no ':' and no '\' anywhere and no leading '/': shone through a spot's cone, its colours
//                multiplying the light, its middle on the spot's axis and the cone's circle touching its four sides.
//                Default: none, a round spot with a soft edge. Used only by a spot. A client that lacks the file draws
//                the round spot; a library that wants clients to download it names it with gi.imageindex as well
//   attach       where the light's frame is: "entity" (the entity's origin and angles, the default), "direction" (the
//                entity's origin, turned to its direction; as "entity" when it has none) or "part N" (the origin and
//                angles the client draws the entity's part N with, N from 0 to 9 numbered as the bits of a layout
//                group's parts: 0 to 7 the model parts, 8 the entity's own model, 9 the attached models; the pose of
//                the layout group that holds the part, else as the client draws that part without a layout)
//   offset       three numbers, x forward, y left, z up, each from -4096 to 4096: the light's origin in its frame.
//                Default "0 0 0". It grows with the entity's scale, as the entity's model does
//   aim          "attach" (the light points along its frame's forward axis, the default), "direction" (along the
//                entity's direction) or "converge" (at the point the entity looks at: where the line from its
//                origin along its direction first meets the map, held between converge's two distances; on the
//                client whose view is from the entity's eye the line is the view's). Without a direction, both
//                are as "attach"
//   converge     two numbers, units, each from 1 to 65536, the first no greater than the second: the nearest and
//                the furthest that point lies. Default "40 380". Used only with aim "converge"
//   angles       three numbers, pitch, yaw and roll in degrees, each from -360 to 360: the light turned from its aim,
//                as a model's angles turn it (positive pitch down). Default "0 0 0"
//   view_offset  three numbers as offset: on the client whose view is from the entity's eye, the light's origin in the
//                view's frame instead, and its aim the view's turned by angles. A client that draws the player's
//                weapon on the other side (left-handed) takes y negated. Default: none, that client places the light
//                as every other does
// A spot's forward axis is its aim; its up axis, which is the top of the cookie, is its frame's up turned the same way.
// A light is placed by the entity's pose, never by its model's frames: a part's frame is where the part's model is
// placed, not a point that moves as the model animates. A client keeps a light on its entity's side of the map's
// walls: when the map lies between the frame's origin and the light's origin, the light stops there. A client draws an
// entity's lights only while the server sends it the entity: one with no model, effect or sound is sent to no client,
// and one a client is not sent shows no light there, though its range would reach.
// LightDefine refuses a text with a key named twice in one block, a key not listed, a value that is not a number where
// one is wanted or lies outside its range, a block not closed, or anything outside the blocks but space.
//
// LightDefine (light, text): light number light holds the lights text describes.
//   BAD_TIME     the call is not made within the level's SpawnEntities (a loaded game's included)
//   BAD_LIGHT    light not from 1 to KP_ENTITY_LIGHT_MAX
//   BAD_VALUE    text NULL, or a text LightDefine refuses (above). The server prints the block and the key at the
//                developer level
//   NO_ROOM      with these lights the level's KPNP tables would hold more than 65536 entries in all, or more than
//                4194304 bytes of values at the time of the call (KP-RFC 0003, Section 4.5's defaults, which this
//                engine's client states). The lights' table takes one entry more than the highest light number
//                defined, and 256 bytes a light plus two a character of its cookie's name; the layouts' table takes
//                what LayoutDefine says, and the other tables' entries are as kp_tables.h counts them, the binding
//                table of kp_hud.h included (KP_HUD_BINDINGS entries and their bytes, once the library has looked
//                KP_DRAFT_HUD_1 up). Names registered after the call can still take the level past the bytes bound
//                with the lights; a light number whose entry is then not sent draws no lights on KPNP clients. Also
//                NO_ROOM: the number's own entry (below) would be longer than KP_ENTITY_LIGHT_ENTRY_MAX bytes, so that
//                one table entry always fits in one KPNP message of KP-RFC 0003 Section 4.5's default size.
//                LightDefine may also answer NO_ROOM for a shorter entry while the engine's protocol library cannot
//                carry one that long, or when the level's declarations with this entry would pass what that library
//                can queue for a client
//   OK           the number holds the lights, its values as given; a text with no block empties it, and is never
//                refused for room
// Once a light is defined, a later SizesDeclare (KP_DRAFT_TABLES_1) in the same SpawnEntities counts the lights'
// table's entries too, and refuses tables that would take the level past the bound with them.
// LightSet (entity, light): the entity carries light number light, at any time of the level.
//   BAD_ENTITY   not a good entity
//   BAD_LIGHT    light not from 0 to KP_ENTITY_LIGHT_MAX
//   OK           done; 0 removes the number. A number with no lights defined draws none
//
// The light numbers' lights last for the level, as layouts do. Every level, a loaded game's too, starts with none, and
// they can be defined only during its SpawnEntities, so a loaded game's SpawnEntities defines them again; the library
// sets its entities' numbers after it reads the level. A number's lights are the same on every entity that carries it.
// To switch or dim an entity's lights the library gives it another number or 0, or changes a light style.
//
// The level table and the field (KP-RFC 0003):
//  - The level table "KP_lights": entries 0 to the highest light number defined, at most 256. This server declares it
//    on a level where a light is defined, with as many entries as the highest needs, each value at most the length of
//    the level's longest entry. Entry L is light number L's lights, one after another. A light is words of eight
//    lowercase hexadecimal digits, most significant first: w, the number of the light's words, this one counted (32
//    from this server); kind (1 point, 2 spot); flags (bit 0 shadows, bit 1 view_offset given); color red, green,
//    blue (intensity applied); range; cone; cone_inner; nearclip; beam; style (0 none, else the style + 1); attach (0
//    entity, 1 direction, 2 part); part; offset x, y, z; aim (0 attach, 1 direction, 2 converge); angles pitch, yaw,
//    roll; view_offset x, y, z; converge nearest, furthest; flare; flare_size; flare_offset x, y, z; n, the cookie
//    name's length (0 none, at most 63); then w - 32 words that a receiver built before them skips; then the name's
//    n bytes as two hexadecimal digits each. An integer is the word's value, a real the IEEE 754 binary32 bits of its
//    value. Entry 0 and every number not defined are empty. A receiver takes an entry only when it is no longer than
//    KP_ENTITY_LIGHT_ENTRY_MAX bytes, holds one or more whole lights, every byte is 0 to 9 or a to f, every w is 32 or
//    more and no greater than the words left in the entry, and every light obeys LightDefine's rules (its cookie's name
//    among them); any other entry is "no lights" for the entities that name it, never a protocol error. This server
//    sends no entry longer than KP_ENTITY_LIGHT_ENTRY_MAX bytes.
//  - The field "KP_light", in kp.entity: an integer from 0 to 255, the entity's light number, 0 none; a value above 255
//    is one a receiver need not hold (KP-RFC 0003, Section 5.6). This server declares it as an unsigned integer of
//    encoding 0 with no divisor, after KP_part_layout, whether or not the level defines a light. Baselines carry none.
// An entity whose number's entry is empty, refused or not yet arrived draws no lights: neither side waits for a
// TABLESET (KP-RFC 0003, Section 7.5). A KPNP client whose stated limits cannot hold the level's tables with
// "KP_lights" (their entries, their values' bytes, or one entry in one message) is closed with reason 2 before the
// level is sent to it (KP-RFC 0003, Section 7.6), as kp_tables.h says of its tables; a client that states Section 4.5's
// defaults is never closed for the lights this server sends. This engine's client binds a table of that name only when
// it has 256 entries or fewer, and only the first of that name in a level; it leaves any other unbound (no lights in
// that level) and closes no connection for it. The table's name fixes its text's form and meaning: words are added to a
// light only after n, and any other change takes a new name. Protocol 32 clients and KPNP clients that do not read the
// table and the field draw no lights for the entities.
//
// Without the calls: the library's entities carry no lights. A map's own lights (its kp_light entities) are the
// engine's: each client reads them from the map and draws them, whatever the library does. SpawnEntities is given them
// in the map's entity text like any other entity. A library may read them but defines no lights for them, or they
// would be drawn twice; it treats the classname as any other it has no spawn function for, and best frees the entity.
//
// ---- Other rules ----
//
// KPNP. The name "KP_DRAFT_ENTITY_1" is not listed in a KPNP HELLO: it is a game-interface extension that defines field
// and table names under the project's prefix, and KPNP needs no extension for such names (KP-RFC 0003, Section 4.7). A
// server closes no connection for it.
// A game host can carry the extension: the calls take integers, floats and pointers to the library's own floats,
// records (LayoutDefine's groups, at most 640 bytes), text (LightDefine's, a string the host copies whole, to its
// terminating zero) and result, and hand the library no pointer into server memory. The host answers them by
// forwarding each call to the server; a host that forwards some groups' calls and not others' fills the others with
// calls that answer UNAVAILABLE, and a host that forwards none gives NULL for the name.
// Depends on: KP-RFC 0002's entry point (kp_ext.h); kp_collision.h for ShapeSweep's result record.
// Conformance: the engine's unit tests unit.sventity (the table's name, size and every call's presence, and each
// member reaching its call), unit.sventdir, unit.entshape, unit.svpartlayout and unit.sventlight (every status of the
// direction, shape, layout and light calls, in the order given); unit.partlayout (the group rule and a layout's text);
// unit.kplight (a light's rules, its text and its wire text); the engine's test game (tests/game/game.c: its dirprobe,
// shapeprobe, capprobe, layoutprobe and lightprobe lines make each call with each value it refuses), in the server
// scenarios kpnp_entity_direction, entity_shape, entity_shape_capsule, part_layout and entity_light.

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
#define KP_ENTITY_NO_ROOM			5	// LayoutDefine, LightDefine: the level's KPNP tables would pass their bounds
#define KP_ENTITY_BAD_LAYOUT		6	// a layout number out of range
#define KP_ENTITY_BAD_TIME			7	// LayoutDefine, LightDefine: outside the level's SpawnEntities
#define KP_ENTITY_BAD_LIGHT			8	// a light number out of range

#define KP_ENTITY_SHAPE_MAX			4096	// each length of a shape within this of 0, in units

#define KP_ENTITY_LAYOUT_MAX		255		// layouts 1 to 255; 0 is "none"
#define KP_ENTITY_LAYOUT_GROUPS		10		// groups in a layout, at most
#define KP_ENTITY_LAYOUT_MAX_FACTOR	16.0f	// a factor lies from -16 to 16
#define KP_ENTITY_LAYOUT_MAX_LENGTH	4096.0f	// a pivot's or offset's coordinate lies from -4096 to 4096
#define KP_ENTITY_LAYOUT_MAX_FRAME	65535u	// a fixed frame lies from 0 to 65535

#define KP_ENTITY_LIGHT_MAX			255		// light numbers 1 to 255; 0 is "none"
#define KP_ENTITY_LIGHT_ENTRY_MAX	65280	// a light number's KP_lights entry, in bytes, at most

// the parts a group's mask names
#define KP_ENTITY_LAYOUT_PART(n)	(1u << (n))	// model part n, 0 to 7 (for model index 255, part 3 is the weapon)
#define KP_ENTITY_LAYOUT_MODEL		(1u << 8)	// the entity's own model (its model index, when it is not 255)
#define KP_ENTITY_LAYOUT_ATTACHED	(1u << 9)	// the models the engine draws with the entity by its flags
												// (RF2_MONEYBAG, EF_POWERSCREEN)
#define KP_ENTITY_LAYOUT_ALL		0x3ffu		// every part bit

#define KP_ENTITY_LAYOUT_TURN_ENTITY	0u	// the entity's angles
#define KP_ENTITY_LAYOUT_TURN_DIRECTION	1u	// the entity's direction, by factors and clamps
#define KP_ENTITY_LAYOUT_FRAME_ENTITY	0u	// the entity's frame, lerped as the entity's
#define KP_ENTITY_LAYOUT_FRAME_FIXED	1u	// frame, not lerped

// a group of a layout, as LayoutDefine reads it
typedef struct kp_entity_layout_group_s
{
	uint32_t	parts;			// KP_ENTITY_LAYOUT_PART (n), _MODEL, _ATTACHED
	uint32_t	turn;			// KP_ENTITY_LAYOUT_TURN_*
	float		yaw_factor, pitch_factor;
	float		yaw_min, yaw_max;		// degrees, -180 to 180
	float		pitch_min, pitch_max;	// degrees, -90 to 90
	float		pivot[3];		// in the entity's frame: x forward, y left, z up
	float		offset[3];
	uint32_t	frame_rule;		// KP_ENTITY_LAYOUT_FRAME_*
	uint32_t	frame;			// KP_ENTITY_LAYOUT_FRAME_FIXED's frame
} kp_entity_layout_group_t;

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
	int32_t		(KP_EXT_CALL *LayoutDefine) (int32_t layout, const kp_entity_layout_group_t *groups, int32_t count);
	int32_t		(KP_EXT_CALL *LayoutSet) (int32_t entity, int32_t layout);
	int32_t		(KP_EXT_CALL *LightDefine) (int32_t light, const char *text);
	int32_t		(KP_EXT_CALL *LightSet) (int32_t entity, int32_t light);
	int32_t		(KP_EXT_CALL *ShapeSetCapsule) (int32_t entity, const float *a, const float *b, float radius);
} kp_entity_draft1_t;

// whether the server's table has the call (a member's name): the table is not NULL and the call's pointer lies within
// its size. The macro evaluates table twice
#define KP_ENTITY_HAS(table, call) \
	(((table) != NULL) && ((table)->size >= (int32_t)(offsetof (kp_entity_draft1_t, call) + sizeof ((table)->call))))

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
KP_ENTITY_CHECK (table_layout_define, offsetof (kp_entity_draft1_t, LayoutDefine) == 8 * sizeof(void *));
KP_ENTITY_CHECK (table_layout_set, offsetof (kp_entity_draft1_t, LayoutSet) == 9 * sizeof(void *));
KP_ENTITY_CHECK (table_light_define, offsetof (kp_entity_draft1_t, LightDefine) == 10 * sizeof(void *));
KP_ENTITY_CHECK (table_light_set, offsetof (kp_entity_draft1_t, LightSet) == 11 * sizeof(void *));
KP_ENTITY_CHECK (table_shape_set_capsule, offsetof (kp_entity_draft1_t, ShapeSetCapsule) == 12 * sizeof(void *));

// and of where the layout group's members lie: 64 bytes on every platform
KP_ENTITY_CHECK (group_size, sizeof (kp_entity_layout_group_t) == 64);
KP_ENTITY_CHECK (group_parts, offsetof (kp_entity_layout_group_t, parts) == 0);
KP_ENTITY_CHECK (group_turn, offsetof (kp_entity_layout_group_t, turn) == 4);
KP_ENTITY_CHECK (group_yaw_factor, offsetof (kp_entity_layout_group_t, yaw_factor) == 8);
KP_ENTITY_CHECK (group_pitch_factor, offsetof (kp_entity_layout_group_t, pitch_factor) == 12);
KP_ENTITY_CHECK (group_yaw_min, offsetof (kp_entity_layout_group_t, yaw_min) == 16);
KP_ENTITY_CHECK (group_yaw_max, offsetof (kp_entity_layout_group_t, yaw_max) == 20);
KP_ENTITY_CHECK (group_pitch_min, offsetof (kp_entity_layout_group_t, pitch_min) == 24);
KP_ENTITY_CHECK (group_pitch_max, offsetof (kp_entity_layout_group_t, pitch_max) == 28);
KP_ENTITY_CHECK (group_pivot, offsetof (kp_entity_layout_group_t, pivot) == 32);
KP_ENTITY_CHECK (group_offset, offsetof (kp_entity_layout_group_t, offset) == 44);
KP_ENTITY_CHECK (group_frame_rule, offsetof (kp_entity_layout_group_t, frame_rule) == 56);
KP_ENTITY_CHECK (group_frame, offsetof (kp_entity_layout_group_t, frame) == 60);

#ifdef __cplusplus
}
#endif

#endif
