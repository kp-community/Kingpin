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
// kp_move_wide.h: wide movement, the extension "KP_DRAFT_MOVE_WIDE_1" (KP-RFC 0002), provided by the server.
//
// A Kingpin game library keeps a player's position and velocity in pmove_state_t's 16-bit integers of eighths of a
// unit (game/q_shared.h), so its players stay within 4,096 units of the map's centre and below 4,096 units a second;
// protocol 32 carries the same 16 bits. Through this extension a library moves its players with 32-bit positions and
// velocities instead, on the levels it declares wide. A wide level is played over KPNP (KP-RFC 0003) only.
//
// The file is written to be copied into a module's sources unchanged, with kp_ext.h beside it. Its comments are the
// extension's rules. Maturity: draft (the contract can still change; a change takes a new draft number).
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_MOVE_WIDE_DRAFT1). NULL (a Kingpin 1.21 server,
// a server without the extension, a hosted module): the library keeps its players within the classic range with
// gi.Pmove, and its levels are classic. The table pointer is valid until the server begins to call the library's
// Shutdown. Every function is called on the main thread, from within a call the server made into the library (between
// Init and Shutdown), never from SetGameExtensions. None of them long-jumps, calls the error routine or ends the
// process: every failure is a status, and a failed call changes nothing (but Pmove's BAD_VALUE for a callback's entity,
// below). A status other than those below is a failure that changed nothing.
//
// Terms. Client number: the slot number from 0 (the player's entity number minus 1). Wide level: a level whose library
// called DeclareLevel with the answer OK during its SpawnEntities. Wide position: a kp_move_wide_pos_t, the origin in
// eighths of a unit and the velocity in eighths of a unit per second, each a signed 32-bit integer.
//
// DeclareLevel (level): the level uses wide movement, and its players are expected within level's bounds (units).
// Statuses, tested in this order:
//   BAD_TIME     not while the server's call of the library's SpawnEntities runs
//   BAD_VALUE    level NULL; or for an axis mins not below maxs, or either outside -268,435,455 to 268,435,455
//   UNAVAILABLE  the server cannot serve a wide level now: a server built without KPNP, a dedicated server whose sv_kpnp
//                is 0 (no one could join), any level that is not a game (a cinematic, a demo, a picture), and a game
//                whose KPNP is off (it could not be set up, or it could not declare an earlier level of this game).
//                Otherwise a listen server or single player can: the server plays its own player over KPNP whatever
//                sv_kpnp says
//   OK           the level is wide; a second call during the same SpawnEntities replaces the first
// The server checks the bounds' range, keeps them and prints them in one developer line; nothing else reads them, and
// neither SetPos nor Pmove tests a position against them. Every level starts classic: a library declares again in each
// SpawnEntities, a save game's level included (the server calls SpawnEntities before it reads the level). level is
// read during the call only.
//
// SetPos (client, pos): the slot's wide position becomes pos, after the library changed the player's position or
// velocity outside Pmove (spawn, teleport, knockback). Statuses, in this order:
//   NOT_WIDE     the level is not wide
//   BAD_CLIENT   client not from 0 below the server's maxclients, or the slot holds no connection the server has accepted
//                (from the return of the library's ClientConnect with true until its ClientDisconnect)
//   BAD_VALUE    pos NULL (the position is not tested against the declared bounds)
//   OK           kept for that connection: when the slot is given to another connection it reads as none again
// pos is read during the call only.
//
// Pmove (client, pm, move_world): the server's movement step, the rules of gi.Pmove, on pm->s with the position and
// velocity in 32 bits. client is the slot whose player moves (checked as for SetPos), or -1 for a move that belongs to
// no slot (a bot, a test). The step is the engine's own, or, while the server runs a movement module (its operator's
// sv_movement; the interface is qcommon/kpmovecode.h), the module's, as gi.Pmove's is on a classic level: the module
// moves the 32-bit position and velocity (its input's wide is 1), and a step it fails holds the player in place (the
// position and velocity unchanged, the status OK). With client at or above 0 the step is given the slot's movement
// state record (game/kp_move_state.h), which is kept only when the call answers OK; with -1 it reads zeros and keeps
// nothing. Statuses, in this order:
//   NOT_WIDE     the level is not wide
//   BAD_TIME     called from inside one of move_world's callbacks
//   BAD_CLIENT   as for SetPos, client -1 allowed
//   BAD_VALUE    pm, move_world, Trace or PointContents NULL, or pm->s.pm_type not 0 to 9 (PM_NORMAL to PM_FREEZE) or
//                16 to 255 (a movement module's own modes, qcommon/kpmovecode.h)
//   OK           pm holds the moved state and the outputs (touchents and groundentity as entity numbers); with client
//                at or above 0, the result's position and velocity are the slot's wide position
//   BAD_VALUE    after the move: a Trace gave an entity outside -1 to the number of entities minus one, which the move
//                read as none; pm is written all the same, and the slot's position and record are not changed
// With any other status the slot's position and record are unchanged. The engine's move keeps every rule, constant,
// float operation and order of the classic move; where the classic move stores a value in 16 bits, the wide move stores
// it in 32, a float position or velocity outside the 32-bit range is held at the range's end, and one that is not a
// number (a Trace can give one) keeps the value it had before the move. Where every stored value lies within 16 bits it
// gives the classic move's result bit for bit. runscale is carried through Pmove unchanged; the client is sent
// ps.pmove's. Rounding to the nearest eighth (kpded2's "snp") is the named client's own setting; with client -1 it is
// off.
// Positions are exact to an eighth up to 2,097,152 units from the centre and coarser beyond (the world is float);
// server and client compute the same, so prediction agrees anywhere.
// pm is read and written during the call only; move_world and what it points to are used only during the call.
//
// The world's callbacks. Pmove calls move_world->Trace and move_world->PointContents as the classic move calls pm.trace
// and pm.pointcontents, in the same order, with move_world->user. They run on the main thread, inside the Pmove call,
// and may call gi.trace and gi.pointcontents (game.h): no other import of the game interface and no function of this
// table. Pmove is not called from inside a callback of gi.Pmove either. To give the classic move's outputs, a Trace
// reports what gi.trace reports: entity 0 (the world) when nothing is hit. A callback reports no failure: a Trace that
// cannot answer fills its record with fraction 1, endpos = end and entity -1 (no entity). A Trace fills every member of
// its record; the server reads the plane through normal and dist and the surface through surface_flags only, and the
// move keeps the ground's flags by value, so the record may be reused. While the server runs a movement module that
// imports kp_trace_oriented or kp_trace_sphere (qcommon/kpmovecode.h), those calls' sweeps go to the engine's own world
// (the map and the entities as gi.trace sees them), not to move_world->Trace.
//
// The player state a wide library keeps. The library keeps its own copy of each player's wide state (it saves it in
// its saves) and keeps gclient_t.ps.pmove's other fields as on a classic level: the server reads pm_type, pm_flags,
// pm_time, gravity and delta_angles from ps.pmove on every level. After each Pmove the library copies pm_type,
// pm_flags, pm_time, gravity and delta_angles from the result into ps.pmove, as a classic library copies pm.s whole:
// the client predicts from them. ps.pmove's origin and velocity are not read on a wide level once the library has given
// the slot a wide position; until it has, the server widens the 16-bit ones. A library calls SetPos in ClientBegin and
// after every change it makes outside Pmove. A slot's wide position is cleared when the slot is given to a new
// connection and at the start of every level.
//
// What a wide level changes for clients:
//  - It is not an open level (KP-RFC 0003, Section 7.1). Protocol 32 clients are refused, and dropped at the change to
//    it. The server's own player plays over KPNP through the in-memory loopback, whatever sv_kpnp and maxclients say;
//    remote KPNP players may join only when sv_kpnp is 1 (a listen server with sv_kpnp 0 prints that only the host can
//    join). An own player with cl_kpnp 0 is refused, with a line that says to set it to 1. If KPNP cannot declare the
//    level, the level does not start.
//  - The server's own player is on KPNP from the game's first level, so the change to a wide level does not reconnect
//    it, and neither does any other change of level. A local protocol 32 player (cl_kpnp 0) is sent away at the change
//    to a level beyond protocol 32: the library hears ClientDisconnect for it, and ClientConnect and ClientBegin only
//    when it connects again over KPNP. A library that carries a player's state from level to level (inventory, health)
//    keeps it itself across that disconnect.
//  - The level's movement (LEVEL's movement and move_id) is "kp.pmove.wide" with the identity "KP_DRAFT_MOVE_WIDE_1";
//    while the server runs a movement module, "kp.movecode.wide" with the module's SHA-256, and the client predicts
//    with the module, wide. The player record's pm.origin and pm.velocity come from the slot's wide position.
//  - What the library writes through the write calls of the game interface goes to clients as KPNP GAMEDATA, so a
//    position written with gi.WritePosition arrives whole.
//  - serverrecord is refused (it writes protocol 32).
//
// KPNP. The same name is a KPNP extension (KP-RFC 0003, Section 4.7), with a base of zero and no block: a client that
// can play a wide level lists it in its HELLO, and it is active on a connection when both sides list it. Rules for the
// library: DeclareLevel, SetPos, Pmove and the player state above. Rules for the connection: on a wide level the server
// closes a connection on which the extension is not active with reason 3, before that level's LEVEL is sent to it.
// Rules for both: the movement name and its identity.
//
// The game host (2.0) does not carry this extension: a hosted module gets NULL.
//
// Depends on: KP-RFC 0002's entry point (kp_ext.h); a server serves a wide level only with KPNP (KP-RFC 0003).
// Conformance: the engine's test game (tests/game/game.c, its wideprobe line) calls every function above with each
// refused value and checks each status in the order given here.

#ifndef KP_MOVE_WIDE_H
#define KP_MOVE_WIDE_H

#include <stddef.h>
#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_MOVE_WIDE_DRAFT1			"KP_DRAFT_MOVE_WIDE_1"	// the name for GetExtension, and the KPNP extension

// statuses
#define KP_MOVE_WIDE_OK				0
#define KP_MOVE_WIDE_BAD_CLIENT		1	// not a slot the server has given to a connection
#define KP_MOVE_WIDE_BAD_VALUE		2	// a NULL pointer, or a value outside its range
#define KP_MOVE_WIDE_BAD_TIME		3	// a call when it is not allowed
#define KP_MOVE_WIDE_UNAVAILABLE	4	// the server cannot serve a wide level now (DeclareLevel)
#define KP_MOVE_WIDE_NOT_WIDE		5	// the level is not wide (SetPos, Pmove)

#define KP_MOVE_WIDE_MAXTOUCH		32
#define KP_MOVE_WIDE_NO_ENTITY		(-1)
#define KP_MOVE_WIDE_BOUND			268435455	// the largest magnitude of a declared bound, in units

// a level's bounds, in units
typedef struct kp_move_wide_level_s
{
	int32_t		mins[3];
	int32_t		maxs[3];
} kp_move_wide_level_t;

// a wide position: in eighths of a unit, and eighths of a unit per second
typedef struct kp_move_wide_pos_s
{
	int32_t		origin[3];
	int32_t		velocity[3];
} kp_move_wide_pos_t;

// pmove_state_t with a wide position
typedef struct kp_move_wide_state_s
{
	kp_move_wide_pos_t	pos;
	int32_t		pm_type;			// 0 to 9 (PM_NORMAL to PM_FREEZE) or 16 to 255 (a movement module's own modes,
									// qcommon/kpmovecode.h)
	int16_t		gravity;
	int16_t		delta_angles[3];
	uint8_t		pm_flags;
	uint8_t		pm_time;
	uint8_t		runscale;
	uint8_t		pad;				// 0
} kp_move_wide_state_t;

// usercmd_t
typedef struct kp_move_wide_cmd_s
{
	int16_t		angles[3];
	int16_t		forwardmove, sidemove, upmove;
	uint8_t		msec;
	uint8_t		buttons;
	uint8_t		impulse;
	uint8_t		lightlevel;
} kp_move_wide_cmd_t;

// what a Trace answers: the members of trace_t the move reads
typedef struct kp_move_wide_trace_s
{
	int32_t		allsolid;			// 0 or 1
	int32_t		startsolid;			// 0 or 1
	float		fraction;
	float		endpos[3];
	float		normal[3];			// the plane hit
	float		dist;
	int32_t		surface_flags;		// the surface hit's flags (SURF_*), 0 for none
	int32_t		contents;
	int32_t		entity;				// the entity hit (0 the world), KP_MOVE_WIDE_NO_ENTITY for none
} kp_move_wide_trace_t;

// the library's world, as Pmove asks it
typedef struct kp_move_wide_world_s
{
	void		*user;				// given back to both callbacks unchanged
	void		(KP_EXT_CALL *Trace) (void *user, const float start[3], const float mins[3], const float maxs[3],
					const float end[3], kp_move_wide_trace_t *out);
	int32_t		(KP_EXT_CALL *PointContents) (void *user, const float point[3]);
} kp_move_wide_world_t;

// pmove_t with a wide state, entity numbers and no callbacks
typedef struct kp_pmove_wide_s
{
	kp_move_wide_state_t	s;		// in and out
	kp_move_wide_cmd_t		cmd;	// in
	int32_t		snapinitial;		// in: 1 if s was changed outside Pmove
	int32_t		numtouch;			// the rest out
	int32_t		touchents[KP_MOVE_WIDE_MAXTOUCH];
	float		viewangles[3];
	float		viewheight;
	float		mins[3], maxs[3];
	int32_t		groundentity;		// KP_MOVE_WIDE_NO_ENTITY for none
	int32_t		watertype, waterlevel;
	int32_t		footsteptype;
	int32_t		wall_collision;
} kp_pmove_wide_t;

// the table GetExtension (KP_MOVE_WIDE_DRAFT1) returns
typedef struct kp_move_wide_draft1_s
{
	int32_t		(KP_EXT_CALL *DeclareLevel) (const kp_move_wide_level_t *level);
	int32_t		(KP_EXT_CALL *SetPos) (int32_t client, const kp_move_wide_pos_t *pos);
	int32_t		(KP_EXT_CALL *Pmove) (int32_t client, kp_pmove_wide_t *pm, const kp_move_wide_world_t *move_world);
} kp_move_wide_draft1_t;

// the layout on 32-bit and 64-bit platforms alike (a pointer and a function pointer the same size)
#define KP_MOVE_WIDE_CHECK(name, cond)	typedef char kp_move_wide_check_##name[(cond) ? 1 : -1]

KP_MOVE_WIDE_CHECK (level_size, sizeof(kp_move_wide_level_t) == 24);
KP_MOVE_WIDE_CHECK (level_maxs, offsetof (kp_move_wide_level_t, maxs) == 12);
KP_MOVE_WIDE_CHECK (pos_size, sizeof(kp_move_wide_pos_t) == 24);
KP_MOVE_WIDE_CHECK (pos_velocity, offsetof (kp_move_wide_pos_t, velocity) == 12);
KP_MOVE_WIDE_CHECK (state_size, sizeof(kp_move_wide_state_t) == 40);
KP_MOVE_WIDE_CHECK (state_pm_type, offsetof (kp_move_wide_state_t, pm_type) == 24);
KP_MOVE_WIDE_CHECK (state_gravity, offsetof (kp_move_wide_state_t, gravity) == 28);
KP_MOVE_WIDE_CHECK (state_delta_angles, offsetof (kp_move_wide_state_t, delta_angles) == 30);
KP_MOVE_WIDE_CHECK (state_pm_flags, offsetof (kp_move_wide_state_t, pm_flags) == 36);
KP_MOVE_WIDE_CHECK (state_pm_time, offsetof (kp_move_wide_state_t, pm_time) == 37);
KP_MOVE_WIDE_CHECK (state_runscale, offsetof (kp_move_wide_state_t, runscale) == 38);
KP_MOVE_WIDE_CHECK (state_pad, offsetof (kp_move_wide_state_t, pad) == 39);
KP_MOVE_WIDE_CHECK (cmd_size, sizeof(kp_move_wide_cmd_t) == 16);
KP_MOVE_WIDE_CHECK (cmd_forwardmove, offsetof (kp_move_wide_cmd_t, forwardmove) == 6);
KP_MOVE_WIDE_CHECK (cmd_sidemove, offsetof (kp_move_wide_cmd_t, sidemove) == 8);
KP_MOVE_WIDE_CHECK (cmd_upmove, offsetof (kp_move_wide_cmd_t, upmove) == 10);
KP_MOVE_WIDE_CHECK (cmd_msec, offsetof (kp_move_wide_cmd_t, msec) == 12);
KP_MOVE_WIDE_CHECK (cmd_buttons, offsetof (kp_move_wide_cmd_t, buttons) == 13);
KP_MOVE_WIDE_CHECK (cmd_impulse, offsetof (kp_move_wide_cmd_t, impulse) == 14);
KP_MOVE_WIDE_CHECK (cmd_lightlevel, offsetof (kp_move_wide_cmd_t, lightlevel) == 15);
KP_MOVE_WIDE_CHECK (trace_size, sizeof(kp_move_wide_trace_t) == 52);
KP_MOVE_WIDE_CHECK (trace_startsolid, offsetof (kp_move_wide_trace_t, startsolid) == 4);
KP_MOVE_WIDE_CHECK (trace_fraction, offsetof (kp_move_wide_trace_t, fraction) == 8);
KP_MOVE_WIDE_CHECK (trace_endpos, offsetof (kp_move_wide_trace_t, endpos) == 12);
KP_MOVE_WIDE_CHECK (trace_normal, offsetof (kp_move_wide_trace_t, normal) == 24);
KP_MOVE_WIDE_CHECK (trace_dist, offsetof (kp_move_wide_trace_t, dist) == 36);
KP_MOVE_WIDE_CHECK (trace_surface_flags, offsetof (kp_move_wide_trace_t, surface_flags) == 40);
KP_MOVE_WIDE_CHECK (trace_contents, offsetof (kp_move_wide_trace_t, contents) == 44);
KP_MOVE_WIDE_CHECK (trace_entity, offsetof (kp_move_wide_trace_t, entity) == 48);
KP_MOVE_WIDE_CHECK (world_size, sizeof(kp_move_wide_world_t) == 3 * sizeof(void *));
KP_MOVE_WIDE_CHECK (world_trace, offsetof (kp_move_wide_world_t, Trace) == sizeof(void *));
KP_MOVE_WIDE_CHECK (world_contents, offsetof (kp_move_wide_world_t, PointContents) == 2 * sizeof(void *));
KP_MOVE_WIDE_CHECK (pmove_size, sizeof(kp_pmove_wide_t) == 252);
KP_MOVE_WIDE_CHECK (pmove_cmd, offsetof (kp_pmove_wide_t, cmd) == 40);
KP_MOVE_WIDE_CHECK (pmove_snapinitial, offsetof (kp_pmove_wide_t, snapinitial) == 56);
KP_MOVE_WIDE_CHECK (pmove_numtouch, offsetof (kp_pmove_wide_t, numtouch) == 60);
KP_MOVE_WIDE_CHECK (pmove_touchents, offsetof (kp_pmove_wide_t, touchents) == 64);
KP_MOVE_WIDE_CHECK (pmove_viewangles, offsetof (kp_pmove_wide_t, viewangles) == 192);
KP_MOVE_WIDE_CHECK (pmove_viewheight, offsetof (kp_pmove_wide_t, viewheight) == 204);
KP_MOVE_WIDE_CHECK (pmove_mins, offsetof (kp_pmove_wide_t, mins) == 208);
KP_MOVE_WIDE_CHECK (pmove_maxs, offsetof (kp_pmove_wide_t, maxs) == 220);
KP_MOVE_WIDE_CHECK (pmove_groundentity, offsetof (kp_pmove_wide_t, groundentity) == 232);
KP_MOVE_WIDE_CHECK (pmove_watertype, offsetof (kp_pmove_wide_t, watertype) == 236);
KP_MOVE_WIDE_CHECK (pmove_waterlevel, offsetof (kp_pmove_wide_t, waterlevel) == 240);
KP_MOVE_WIDE_CHECK (pmove_footsteptype, offsetof (kp_pmove_wide_t, footsteptype) == 244);
KP_MOVE_WIDE_CHECK (pmove_wall_collision, offsetof (kp_pmove_wide_t, wall_collision) == 248);
KP_MOVE_WIDE_CHECK (table_size, sizeof(kp_move_wide_draft1_t) == 3 * sizeof(void *));
KP_MOVE_WIDE_CHECK (table_setpos, offsetof (kp_move_wide_draft1_t, SetPos) == sizeof(void *));
KP_MOVE_WIDE_CHECK (table_pmove, offsetof (kp_move_wide_draft1_t, Pmove) == 2 * sizeof(void *));

#ifdef __cplusplus
}
#endif

#endif
