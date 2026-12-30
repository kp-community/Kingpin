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
// kp_move.h: player movement for a game library, the extension "KP_DRAFT_MOVE_1" (KP-RFC 0002), provided by the server.
//
// One table holds every call a game library makes about its players' movement beyond gi.Pmove:
//   the module   which movement types (pm_type) the server's movement module runs
//   values       16 integers per player that the library gives the module
//   state        the module's state record of a player, which the library reads and sets
//   wide         levels whose players move with 32-bit positions and velocities
// The movement module is the server operator's (sv_movement); its own interface is qcommon/kpmovecode.h.
//
// The file is written to be copied into a game library's sources unchanged, with kp_ext.h beside it. Its comments are
// the extension's rules. Maturity: draft.
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_MOVE_DRAFT1). NULL (a Kingpin 1.21 server, a
// server without the extension, a hosted library): the library moves its players with gi.Pmove on classic levels and
// uses no movement module's values, record or types. The table pointer is valid until the server begins to call the
// library's Shutdown.
//
// How the table grows (KP-RFC 0002, Section 4.2). The table begins with size, the number of bytes of it the server
// fills. New calls are added at the end, under the same name; a call is never removed, moved or given other arguments,
// statuses or meaning, and a record passed to a call never changes its layout (a call that needs another record is a
// new call). So:
//  - a call is there when KP_MOVE_HAS (table, Call) is true, and then its pointer is not NULL. It is false for a NULL
//    table, so the library needs no NULL test of its own. Test once, after GetExtension, for each call the library
//    uses; never read a call that is not there, and never compare size with a fixed number;
//  - a server older than a call gives a shorter table: the library does without that call (each group below says how);
//  - a server newer than the library gives a longer table: the library does not see the calls it was not built with;
//  - a call the server does not serve (never did, or no longer) is still in the table and answers UNAVAILABLE: do as
//    without the call.
// Only a change that is not an addition takes a new name (KP_DRAFT_MOVE_2). Until a release carries this name, the
// table may still change in any way.
//
// Every call is made on the main thread, from within a call the server made into the library (between Init and
// Shutdown), never from SetGameExtensions. None long-jumps, calls the error routine or ends the process: every failure
// is a status, and a failed call changes nothing (except WidePmove's BAD_VALUE after the move). Treat a status a call
// does not list as a failure that changed nothing; UNAVAILABLE from a call the server does not serve is one such
// status. Each call's statuses are tested in the order listed. A pointer given to a call is used during the call only.
//
// Terms. Client number: the slot number from 0 (the player's entity number minus 1). A good client: a number from 0
// below the server's maxclients whose slot holds a connection the server has accepted (from the return of the library's
// ClientConnect with true until its ClientDisconnect). No module: the server runs no movement module in this game
// (sv_movement empty, or its module refused); this does not change between the library's Init and its Shutdown.
//
// ---- The module ----
//
// The server runs its module for the movement types the module declares (every type, for a module that declares none)
// and the engine's own movement for the others.
//
// ModuleRuns (pm_type, runs): *runs becomes 1 if a step of movement type pm_type runs in the module, and 0 if it is the
// engine's own movement (for a type from 10 up the engine's movement ignores the player's forward, side and up moves,
// as it does from PM_DEAD up).
//   NO_MODULE    no module: every step is the engine's own movement
//   BAD_VALUE    pm_type outside 0 to 255; runs NULL
//   OK           *runs is the answer
// The answer holds for gi.Pmove and for WidePmove, which refuses a type from 10 to 15 itself. The server loads its
// module before the library and keeps it until the library's Shutdown, so the answer for a type is the same from Init
// to Shutdown: ask at Init or in SpawnEntities, before any player moves. A new game (the map command, a saved game
// loaded, a change of game folder) loads the library again, with the module sv_movement names then.
// Without the call: the library learns what runs only from its players' steps.
//
// ModuleDeclares (num_values, state_floats, state_ints): *num_values becomes the number of movement values the module
// reads, counted from the first (KP_MOVE_VALUES_COUNT for a module that declares none); *state_floats and *state_ints
// become the float words and the integer words of its state record (0 and 0 for a module that declares no record).
//   NO_MODULE    no module: no step reads a value or keeps a record
//   BAD_VALUE    num_values, state_floats or state_ints NULL
//   OK           the three counts are the answer
// The counts are the same from Init to Shutdown, like ModuleRuns's answer. In the table the call comes after the wide
// calls.
// Without the call: the library knows the counts only from the module it was written for.
//
// ---- Values ----
//
// Each player has KP_MOVE_VALUES_COUNT integers that the module reads in every step of that player, on the server and
// in the client's prediction alike: whether a jetpack may thrust and how hard, how many jumps a double jump allows.
// They go one way, from the library to the module. What a movement uses up (fuel, a cooldown) is the library's to
// count, in ClientThink, and to show with a stat. The library and its module define what each value means; the server
// checks none. The values are zero when the slot is given to a connection and stay across the levels of a game. The
// server does not save them: a library sets them again after a saved game's load (in ClientBegin).
//
// ValuesSet (client, values): the slot's values become *values.
// ValuesGet (client, values): *values becomes the slot's values, as the last ValuesSet gave them.
//   NO_MODULE    no module: no step would read the values, so none are kept or sent
//   BAD_CLIENT   not a good client
//   BAD_VALUE    values NULL
//   OK           done
// The module reads as many values as it declares, counted from the first (all of them for a module that declares
// none); the others are kept but no step reads them, and they are not sent. Set the values on events and on changes of
// state (a pickup, a spawn, fuel running out), not on every command: a ValuesSet reaches the player's prediction with
// the next snapshot, and shows to that player as one correction. A value other players should see belongs in an entity
// field or a stat.
// Without the calls: the library runs without the movement that needs values.
//
// ---- The state record ----
//
// A module may keep a state record per player: up to KP_MOVE_STATE_WORDS 32-bit words that its steps read and write
// and that last from one command to the next (a vehicle's orientation, its spin, its gear). The module declares how
// many words and which are floats (the first ones); what each means is the module's. A slot's record is a mode (the
// movement type whose step wrote it) and the words. It belongs to its mode: a step of another movement type starts from
// zeros and makes the record that type's. It is zeros (mode 0) when the slot is given to a connection and at each
// level's start, and the server does not save it. The library reads it to show the player's vehicle to others (it sets
// the entity's angles, frame and parts from it) and sets it at events (a spawn or a teleport inside a mode, damage).
//
// StateGet (client, mode, words, count): *mode becomes the record's mode and words[0] to words[count - 1] its first
//     count words.
// StateSet (client, mode, words, count): the record becomes mode's, its first count words words[0] to words[count - 1]
//     and the rest zeros.
//   NO_MODULE    no module: no record is kept or sent
//   BAD_CLIENT   not a good client
//   BAD_VALUE    count outside 0 to KP_MOVE_STATE_WORDS; mode NULL (StateGet); words NULL with count above 0; for
//                StateSet, mode outside 0 to 255, or a word the module declares a float that is not a finite number
//   OK           done
// A StateSet reaches the player's prediction with the next snapshot and shows as one correction: set the record on
// events, not on every command. The words the module does not declare stay as the last StateSet left them and are
// neither read nor sent.
// Without the calls: the library cannot read or set a record, and shows a vehicle from what it knows itself.
//
// ---- The step, with values and a record ----
//
// While the server runs a command of the player in slot N (its call of the library's ClientThink), the gi.Pmove the
// library makes runs the module with slot N's values and record: a step of a type the module runs reads the record and
// writes it back; a step the module fails leaves it, and the player is held in place for that step. Make one gi.Pmove
// for the player per command, as the client predicts one step per command: a second would advance the record twice. A
// gi.Pmove made at any other time (a bot or a monster moved from RunFrame, a ClientThink the library calls itself)
// reads zeros and keeps nothing. On a wide level the library names the player itself: WidePmove with client N uses
// slot N's values and record, whenever it is called, and keeps the record only when it answers OK; with client -1 the
// step reads zeros and keeps nothing. A step reads the values and the record as they are when it starts and writes the
// record when it ends: from inside gi.Pmove's trace callback a ValuesSet takes effect from the next step, and a
// StateSet is lost unless the step fails (WidePmove's callbacks may not call any extension table).
//
// What clients see of them. Slot N's values and record go to the client in slot N and to no other, with its player
// state in each snapshot: over KPNP (KP-RFC 0003) as the player class's fields pm.values.0 and pm.state.0 onwards, as
// many as the module declares. The server's own player gets them that way like any client; a local protocol 32 client
// (cl_kpnp 0, a build without KPNP, or after a level KPNP could not declare) gets them within the process. A snapshot
// carries the record as its movement type finds it (zeros when it is another type's); StateGet answers what the last
// step or StateSet left, whatever a snapshot carried. The client's prediction runs the commands it sent since the
// snapshot from those values and that record, as the server ran them. A KPNP demo carries both as it carries the player
// state.
//
// Trust. On a client the values and the record come from the server and are given only to the module, which runs in
// the engine's sandbox; a word that breaks the module's rules only makes the step fail. On the server, StateSet refuses
// a float word that is not finite, so a record holds the same kinds of value after a StateSet as after a step.
//
// ---- Wide levels ----
//
// A Kingpin game library keeps a player's position and velocity in pmove_state_t's 16-bit integers of eighths of a
// unit (game/q_shared.h), so its players stay within 4,096 units of the map's centre and below 4,096 units a second.
// On a level the library declares wide it moves them with 32-bit positions and velocities instead. Wide position: a
// kp_move_wide_pos_t, the origin in eighths of a unit and the velocity in eighths of a unit per second.
//
// WideDeclareLevel (level): the level is wide, and its players are expected within level's bounds (units).
//   BAD_TIME     not while the server's call of the library's SpawnEntities runs
//   BAD_VALUE    level NULL; or for an axis mins not below maxs, or either outside -KP_MOVE_WIDE_BOUND to
//                KP_MOVE_WIDE_BOUND
//   UNAVAILABLE  the server cannot serve a wide level now: a server built without KPNP, a dedicated server whose
//                sv_kpnp is 0 (no one could join), and any level that is not a game (a cinematic, a demo, a picture).
//                A listen server or single player always can
//   OK           the level is wide; a second call during the same SpawnEntities replaces the first
// The server checks the bounds' range, keeps them and prints them in one developer line; no position is tested against
// them. Every level starts classic: a library declares again in each SpawnEntities, a saved game's level included.
//
// WideSetPos (client, pos): the slot's wide position becomes pos, after the library changed the player's position or
// velocity outside WidePmove (spawn, teleport, knockback).
//   NOT_WIDE     the level is not wide
//   BAD_CLIENT   not a good client
//   BAD_VALUE    pos NULL
//   OK           kept for that connection
//
// WidePmove (client, pm, move_world): the server's movement step, the rules of gi.Pmove, on pm->s with the position and
// velocity in 32 bits. client is the slot whose player moves, or -1 for a move that belongs to no slot (a bot, a test).
// The step is the engine's own or the module's, as gi.Pmove's is on a classic level; the module moves the 32-bit
// position and velocity (its input's wide is 1), and a step it fails holds the player in place with the status OK.
//   NOT_WIDE     the level is not wide
//   BAD_TIME     called from inside one of move_world's callbacks
//   BAD_CLIENT   not a good client, and not -1
//   BAD_VALUE    pm, move_world, Trace or PointContents NULL, or pm->s.pm_type not 0 to 9 (PM_NORMAL to PM_FREEZE) or
//                16 to 255 (a movement module's own types)
//   OK           pm holds the moved state and the outputs (touchents and groundentity as entity numbers); with client
//                at or above 0, the result's position and velocity are the slot's wide position
//   BAD_VALUE    after the move: a Trace gave an entity outside -1 to the number of entities minus one, which the move
//                read as none; pm is written all the same, and the slot's position and record are not changed
// The engine's move keeps every rule, constant, float operation and order of the classic move. Where the classic move
// stores a value in 16 bits the wide move stores it in 32; a float position or velocity outside the 32-bit range is
// held at the range's end, and one that is not a number (a Trace can give one) keeps the value it had before the move.
// Where every stored value lies within 16 bits it gives the classic move's result bit for bit. Positions are exact to
// an eighth up to 2,097,152 units from the centre and coarser beyond; server and client compute the same, so prediction
// agrees anywhere. runscale is carried through WidePmove unchanged; the client is sent ps.pmove's. Rounding to the
// nearest eighth (the connect word "snp") is the named client's own setting; with client -1 it is off.
//
// The world's callbacks. WidePmove calls move_world->Trace and move_world->PointContents as the classic move calls
// pm.trace and pm.pointcontents, in the same order, with move_world->user. They run on the main thread, inside the
// WidePmove call, and may call gi.trace and gi.pointcontents: no other import of the game interface and no call of any
// extension table. WidePmove is not called from inside a callback of gi.Pmove either. Every pointer the server passes
// to a callback (start, mins, maxs, end, out, point) belongs to the server and is valid during that callback only. A
// Trace reports what gi.trace reports: entity 0 (the world) when nothing is hit. A callback reports no failure: a Trace
// that cannot answer fills its record with fraction 1, endpos = end and entity KP_MOVE_WIDE_NO_ENTITY. A Trace fills
// every member of its record; the server reads the plane through normal and dist and the surface through surface_flags
// only, and the move keeps the ground's flags by value, so the record may be reused. While the server runs a movement
// module that imports kp_trace_oriented or kp_trace_sphere (qcommon/kpmovecode.h), those calls' sweeps go to the
// engine's own world (the map and the entities as gi.trace sees them), not to move_world->Trace.
//
// The player state a wide library keeps. The library keeps its own copy of each player's wide state (and saves it in
// its saves). After each WidePmove it copies pm_type, pm_flags, pm_time, gravity and delta_angles from the result into
// gclient_t.ps.pmove, as a classic library copies pm.s whole: the server reads those from ps.pmove on every level, and
// the client predicts from them. ps.pmove's origin and velocity are not read on a wide level once the library has given
// the slot a wide position; until then the server widens the 16-bit ones. A library calls WideSetPos in ClientBegin and
// after every change it makes outside WidePmove. A slot's wide position is cleared when the slot is given to a new
// connection and at the start of every level.
//
// What a wide level changes for clients:
//  - It is played over KPNP only, by clients that list the KPNP extension "KP_DRAFT_MOVE_WIDE_1" in their HELLO
//    (KP-RFC 0003, Section 4.7): the server closes any other connection with reason 3 before that level's LEVEL is sent
//    to it, and protocol 32 clients are refused, or dropped at the change to it. The server's own player plays over
//    KPNP within the process, whatever sv_kpnp and maxclients say; remote players may join only when sv_kpnp is 1. The
//    server's own player with cl_kpnp 0 is refused, with a console line that says to set it to 1. If the server cannot
//    set KPNP up for its own player, or KPNP cannot declare the level, the level does not start.
//  - The server's own player is on KPNP from the game's first level, so the change to a wide level does not reconnect
//    it. A level KPNP cannot declare reconnects it over protocol 32 (the library hears ClientConnect and ClientBegin
//    again, as at a server restart). A local protocol 32 player (cl_kpnp 0, KPNP not set up at the game's start, or
//    after a level KPNP could not declare) is disconnected at the change to a level beyond protocol 32 and told to
//    connect again: the library hears ClientDisconnect for it, and ClientConnect and ClientBegin only when it connects
//    again over KPNP. A library that carries a player's state from level to level keeps it itself across that
//    disconnect.
//  - The level's movement is "kp.pmove.wide" with the identity "KP_DRAFT_MOVE_WIDE_1"; while the server runs a module,
//    "kp.movecode.wide" with the module's SHA-256. The player record's pm.origin and pm.velocity come from the slot's
//    wide position.
//  - What the library writes through the write calls of the game interface goes to clients as KPNP GAMEDATA, so a
//    position written with gi.WritePosition arrives whole.
//  - serverrecord is refused (it writes protocol 32).
// Without the calls, or when WideDeclareLevel does not answer OK: the level is classic, and the library keeps its
// players within the classic range with gi.Pmove.
//
// ---- Other rules ----
//
// KPNP. The name "KP_DRAFT_MOVE_1" is not listed in a KPNP HELLO. What a client must be able to do is told by KPNP's
// own names: "KP_DRAFT_MOVE_WIDE_1" for a wide level (above), and "KP_DRAFT_MOVECODE_1" and "KP_DRAFT_MOVE_MODES_1"
// for a level of a movement module (qcommon/kpmovecode.h), which is played over KPNP only: the server closes, at its
// HELLO and with reason 3, a remote connection that lacks a name its module needs.
// Callbacks: the only ones are move_world's, called inside WidePmove. The library registers none.
// The game host (2.0) does not carry this extension: a hosted library gets NULL.
// Depends on: KP-RFC 0002's entry point (kp_ext.h); KPNP for a wide level and for remote players of a module's level.
// Conformance: the engine's unit tests unit.svmove (the table's size and every call's presence; every status of the
// module, values and state calls, in the order given) and unit.movewide; the engine's test game (tests/game/game.c:
// its wide and wideprobe lines call the wide calls with what each refuses, and its moverun line asks ModuleRuns and
// ModuleDeclares, in the server scenario kpnp_move_module inside SpawnEntities and after a player has moved).

#ifndef KP_MOVE_H
#define KP_MOVE_H

#include <stddef.h>
#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_MOVE_DRAFT1				"KP_DRAFT_MOVE_1"	// the name for GetExtension

// the calls' statuses
#define KP_MOVE_OK					0
#define KP_MOVE_BAD_CLIENT			1	// not a slot that holds a connection the server has accepted
#define KP_MOVE_BAD_VALUE			2	// a NULL pointer, or a value outside its range
#define KP_MOVE_BAD_TIME			3	// a call when it is not allowed
#define KP_MOVE_UNAVAILABLE			4	// the server cannot serve this now, or does not serve the call
#define KP_MOVE_NOT_WIDE			5	// the level is not wide
#define KP_MOVE_NO_MODULE			6	// the server runs no movement module in this game

#define KP_MOVE_VALUES_COUNT		16			// the number of a player's movement values
#define KP_MOVE_STATE_WORDS			64			// the most words a player's state record has
#define KP_MOVE_WIDE_MAXTOUCH		32			// the size of kp_move_wide_pmove_t's touchents
#define KP_MOVE_WIDE_NO_ENTITY		(-1)		// no entity: in a Trace's record and in groundentity
#define KP_MOVE_WIDE_BOUND			268435455	// the largest magnitude of a declared bound, in units

// a player's movement values; what each means is the library's and its module's
typedef struct kp_move_values_s
{
	int32_t		v[KP_MOVE_VALUES_COUNT];
} kp_move_values_t;

// a wide level's bounds, in units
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
	int32_t		pm_type;			// 0 to 9 (PM_NORMAL to PM_FREEZE) or 16 to 255 (a movement module's own types)
	int16_t		gravity;
	int16_t		delta_angles[3];
	uint8_t		pm_flags;
	uint8_t		pm_time;
	uint8_t		runscale;
	uint8_t		pad;				// 0
} kp_move_wide_state_t;

// a command: usercmd_t's members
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

// the library's world, as WidePmove asks it
typedef struct kp_move_wide_world_s
{
	void		*user;				// given back to both callbacks unchanged
	void		(KP_EXT_CALL *Trace) (void *user, const float start[3], const float mins[3], const float maxs[3],
					const float end[3], kp_move_wide_trace_t *out);
	int32_t		(KP_EXT_CALL *PointContents) (void *user, const float point[3]);
} kp_move_wide_world_t;

// pmove_t with a wide state, entity numbers and no callbacks
typedef struct kp_move_wide_pmove_s
{
	kp_move_wide_state_t	s;		// in and out
	kp_move_wide_cmd_t		cmd;	// in
	int32_t		snapinitial;		// in: 1 if s was changed outside WidePmove
	int32_t		numtouch;			// the rest out
	int32_t		touchents[KP_MOVE_WIDE_MAXTOUCH];
	float		viewangles[3];
	float		viewheight;
	float		mins[3], maxs[3];
	int32_t		groundentity;		// KP_MOVE_WIDE_NO_ENTITY for none
	int32_t		watertype, waterlevel;
	int32_t		footsteptype;
	int32_t		wall_collision;
} kp_move_wide_pmove_t;

// the table GetExtension (KP_MOVE_DRAFT1) returns. New calls are added at the end only
typedef struct kp_move_draft1_s
{
	int32_t		size;				// the bytes of this table the server fills: test a call with KP_MOVE_HAS

	int32_t		(KP_EXT_CALL *ModuleRuns) (int32_t pm_type, int32_t *runs);

	int32_t		(KP_EXT_CALL *ValuesSet) (int32_t client, const kp_move_values_t *values);
	int32_t		(KP_EXT_CALL *ValuesGet) (int32_t client, kp_move_values_t *values);

	int32_t		(KP_EXT_CALL *StateGet) (int32_t client, int32_t *mode, int32_t *words, int32_t count);
	int32_t		(KP_EXT_CALL *StateSet) (int32_t client, int32_t mode, const int32_t *words, int32_t count);

	int32_t		(KP_EXT_CALL *WideDeclareLevel) (const kp_move_wide_level_t *level);
	int32_t		(KP_EXT_CALL *WideSetPos) (int32_t client, const kp_move_wide_pos_t *pos);
	int32_t		(KP_EXT_CALL *WidePmove) (int32_t client, kp_move_wide_pmove_t *pm,
		const kp_move_wide_world_t *move_world);

	int32_t		(KP_EXT_CALL *ModuleDeclares) (int32_t *num_values, int32_t *state_floats, int32_t *state_ints);
} kp_move_draft1_t;

// whether the server's table has the call (a member's name): the table is not NULL and the call's pointer lies within
// its size. The macro evaluates table twice
#define KP_MOVE_HAS(table, call) \
	(((table) != NULL) && ((table)->size >= (int32_t)(offsetof (kp_move_draft1_t, call) + sizeof ((table)->call))))

// compile-time checks of the layout, which 32-bit and 64-bit platforms share but for the size of a pointer: in the
// table, size takes the room of one pointer, and each call one more
#define KP_MOVE_CHECK(name, cond)	typedef char kp_move_check_##name[(cond) ? 1 : -1]

KP_MOVE_CHECK (values_size, sizeof(kp_move_values_t) == 64);
KP_MOVE_CHECK (level_size, sizeof(kp_move_wide_level_t) == 24);
KP_MOVE_CHECK (level_maxs, offsetof (kp_move_wide_level_t, maxs) == 12);
KP_MOVE_CHECK (pos_size, sizeof(kp_move_wide_pos_t) == 24);
KP_MOVE_CHECK (pos_velocity, offsetof (kp_move_wide_pos_t, velocity) == 12);
KP_MOVE_CHECK (state_size, sizeof(kp_move_wide_state_t) == 40);
KP_MOVE_CHECK (state_pm_type, offsetof (kp_move_wide_state_t, pm_type) == 24);
KP_MOVE_CHECK (state_gravity, offsetof (kp_move_wide_state_t, gravity) == 28);
KP_MOVE_CHECK (state_delta_angles, offsetof (kp_move_wide_state_t, delta_angles) == 30);
KP_MOVE_CHECK (state_pm_flags, offsetof (kp_move_wide_state_t, pm_flags) == 36);
KP_MOVE_CHECK (state_pm_time, offsetof (kp_move_wide_state_t, pm_time) == 37);
KP_MOVE_CHECK (state_runscale, offsetof (kp_move_wide_state_t, runscale) == 38);
KP_MOVE_CHECK (state_pad, offsetof (kp_move_wide_state_t, pad) == 39);
KP_MOVE_CHECK (cmd_size, sizeof(kp_move_wide_cmd_t) == 16);
KP_MOVE_CHECK (cmd_forwardmove, offsetof (kp_move_wide_cmd_t, forwardmove) == 6);
KP_MOVE_CHECK (cmd_sidemove, offsetof (kp_move_wide_cmd_t, sidemove) == 8);
KP_MOVE_CHECK (cmd_upmove, offsetof (kp_move_wide_cmd_t, upmove) == 10);
KP_MOVE_CHECK (cmd_msec, offsetof (kp_move_wide_cmd_t, msec) == 12);
KP_MOVE_CHECK (cmd_buttons, offsetof (kp_move_wide_cmd_t, buttons) == 13);
KP_MOVE_CHECK (cmd_impulse, offsetof (kp_move_wide_cmd_t, impulse) == 14);
KP_MOVE_CHECK (cmd_lightlevel, offsetof (kp_move_wide_cmd_t, lightlevel) == 15);
KP_MOVE_CHECK (trace_size, sizeof(kp_move_wide_trace_t) == 52);
KP_MOVE_CHECK (trace_startsolid, offsetof (kp_move_wide_trace_t, startsolid) == 4);
KP_MOVE_CHECK (trace_fraction, offsetof (kp_move_wide_trace_t, fraction) == 8);
KP_MOVE_CHECK (trace_endpos, offsetof (kp_move_wide_trace_t, endpos) == 12);
KP_MOVE_CHECK (trace_normal, offsetof (kp_move_wide_trace_t, normal) == 24);
KP_MOVE_CHECK (trace_dist, offsetof (kp_move_wide_trace_t, dist) == 36);
KP_MOVE_CHECK (trace_surface_flags, offsetof (kp_move_wide_trace_t, surface_flags) == 40);
KP_MOVE_CHECK (trace_contents, offsetof (kp_move_wide_trace_t, contents) == 44);
KP_MOVE_CHECK (trace_entity, offsetof (kp_move_wide_trace_t, entity) == 48);
KP_MOVE_CHECK (world_size, sizeof(kp_move_wide_world_t) == 3 * sizeof(void *));
KP_MOVE_CHECK (world_trace, offsetof (kp_move_wide_world_t, Trace) == sizeof(void *));
KP_MOVE_CHECK (world_contents, offsetof (kp_move_wide_world_t, PointContents) == 2 * sizeof(void *));
KP_MOVE_CHECK (pmove_size, sizeof(kp_move_wide_pmove_t) == 252);
KP_MOVE_CHECK (pmove_cmd, offsetof (kp_move_wide_pmove_t, cmd) == 40);
KP_MOVE_CHECK (pmove_snapinitial, offsetof (kp_move_wide_pmove_t, snapinitial) == 56);
KP_MOVE_CHECK (pmove_numtouch, offsetof (kp_move_wide_pmove_t, numtouch) == 60);
KP_MOVE_CHECK (pmove_touchents, offsetof (kp_move_wide_pmove_t, touchents) == 64);
KP_MOVE_CHECK (pmove_viewangles, offsetof (kp_move_wide_pmove_t, viewangles) == 192);
KP_MOVE_CHECK (pmove_viewheight, offsetof (kp_move_wide_pmove_t, viewheight) == 204);
KP_MOVE_CHECK (pmove_mins, offsetof (kp_move_wide_pmove_t, mins) == 208);
KP_MOVE_CHECK (pmove_maxs, offsetof (kp_move_wide_pmove_t, maxs) == 220);
KP_MOVE_CHECK (pmove_groundentity, offsetof (kp_move_wide_pmove_t, groundentity) == 232);
KP_MOVE_CHECK (pmove_watertype, offsetof (kp_move_wide_pmove_t, watertype) == 236);
KP_MOVE_CHECK (pmove_waterlevel, offsetof (kp_move_wide_pmove_t, waterlevel) == 240);
KP_MOVE_CHECK (pmove_footsteptype, offsetof (kp_move_wide_pmove_t, footsteptype) == 244);
KP_MOVE_CHECK (pmove_wall_collision, offsetof (kp_move_wide_pmove_t, wall_collision) == 248);
KP_MOVE_CHECK (table_module_runs, offsetof (kp_move_draft1_t, ModuleRuns) == sizeof(void *));
KP_MOVE_CHECK (table_values_set, offsetof (kp_move_draft1_t, ValuesSet) == 2 * sizeof(void *));
KP_MOVE_CHECK (table_values_get, offsetof (kp_move_draft1_t, ValuesGet) == 3 * sizeof(void *));
KP_MOVE_CHECK (table_state_get, offsetof (kp_move_draft1_t, StateGet) == 4 * sizeof(void *));
KP_MOVE_CHECK (table_state_set, offsetof (kp_move_draft1_t, StateSet) == 5 * sizeof(void *));
KP_MOVE_CHECK (table_wide_declare, offsetof (kp_move_draft1_t, WideDeclareLevel) == 6 * sizeof(void *));
KP_MOVE_CHECK (table_wide_setpos, offsetof (kp_move_draft1_t, WideSetPos) == 7 * sizeof(void *));
KP_MOVE_CHECK (table_wide_pmove, offsetof (kp_move_draft1_t, WidePmove) == 8 * sizeof(void *));
KP_MOVE_CHECK (table_module_declares, offsetof (kp_move_draft1_t, ModuleDeclares) == 9 * sizeof(void *));

#ifdef __cplusplus
}
#endif

#endif
