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
// kp_move_state.h: a player's movement state record, the extension "KP_DRAFT_MOVE_STATE_1" (KP-RFC 0002), provided by
// the server.
//
// Community Kingpin 1.24 replaces this extension with KP_DRAFT_MOVE_1, a single extension for movement that later
// releases add to. Wait for it before you start new work with this one.
//
// A server that runs a movement module (its operator's sv_movement; the module interface is qcommon/kpmovecode.h) runs
// it in place of the engine's movement for the movement types (pm_type) the module declares, on the server and in each
// client's prediction. A module may keep a state record: up to KP_MOVE_STATE_WORDS 32-bit words that its steps read and
// write, which last from one command to the next and which each player's client is sent with its snapshots, so that a
// vehicle's orientation, its spin or its gear is predicted as its position is. The module declares how many words and
// which of them are floats (the first ones); what each word means is the module's. Through this extension the library
// reads a player's record (to show the player's vehicle to others: its angles, frame and parts are the library's to
// set on the entity) and sets it at events (a spawn or a teleport inside a mode, damage).
//
// The file is written to be copied into a module's sources unchanged, with kp_ext.h beside it. Its comments are the
// extension's rules. Maturity: draft (the contract can still change; a change takes a new draft number).
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_MOVE_STATE_DRAFT1). NULL (a Kingpin 1.21
// server, a server without the extension, a hosted module): the library cannot read or set a player's record. The
// table pointer is valid until the server begins to call the library's Shutdown. Every function is called on the main
// thread, from within a call the server made into the library (between Init and Shutdown), never from
// SetGameExtensions. None of them long-jumps, calls the error routine or ends the process: every failure is a status,
// and a failed call changes nothing. A status other than those below is a failure that changed nothing.
//
// Terms. Client number: the slot number from 0 (the player's entity number minus 1). A slot's record: a mode (the
// movement type whose step wrote it) and KP_MOVE_STATE_WORDS signed 32-bit words, which the server keeps. The record
// belongs to its mode: a step of any other movement type starts from zeros and makes the record that type's, so a
// module reads an all-zero record as a fresh start. It is zeros (mode 0) when the slot is given to a connection and at
// each level's start; the server does not save it: a saved game's players start their modes afresh. The module reads
// and writes only the words it declares; the others stay as the last Set left them (until a step of another movement
// type makes the record its own) and are neither read nor sent.
//
// Get (client, mode, words, count): *mode becomes the record's mode and words[0] to words[count - 1] its first count
//     words.
// Set (client, mode, words, count): the record becomes mode's, its first count words words[0] to words[count - 1] and
//     the rest zeros.
// Statuses, tested in this order:
//   NO_MODULE    the server runs no movement module in this game (sv_movement empty, or its module refused): no step
//                would read the record, so none is kept or sent. The answer does not change between the library's
//                Init and its Shutdown
//   BAD_CLIENT   client not from 0 below the server's maxclients, or the slot holds no connection the server has
//                accepted (from the return of the library's ClientConnect with true until its ClientDisconnect)
//   BAD_VALUE    count outside 0 to KP_MOVE_STATE_WORDS; mode NULL (Get); words NULL with count above 0; for Set, mode
//                outside 0 to 255, or a word the module declares a float that is not a finite number
//   OK           done
// mode and words are read (Set) or written (Get) during the call only.
//
// The step. While the server runs a command of the player in slot N (its call of the library's ClientThink), the
// gi.Pmove the library makes for that player runs with slot N's record: a step of a mode the module declares reads it
// and writes it back; a step the module refuses leaves it (the player is held in place for that step). Make one
// gi.Pmove for the player per command, as the client predicts one step per command: a second would advance the record
// twice. A gi.Pmove made at any other time (a bot or a monster the library moves from its RunFrame, or a ClientThink the
// library calls itself) reads zeros and keeps nothing. On a wide level the library names the player itself: the Pmove of
// KP_DRAFT_MOVE_WIDE_1 (game/kp_move_wide.h) with client N runs with slot N's record, which it keeps only when the call
// answers OK; with client -1 the step reads zeros and keeps nothing. A step reads the record as it is when it starts and
// writes it when it ends: a Set from inside a step (from the library's trace callback) is lost unless the step fails.
//
// What clients see. Slot N's record goes to the client in slot N and to no other, with its player state in each
// snapshot: over KPNP (KP-RFC 0003) as the player class's fields pm.state.0 onwards, as many as the module declares
// words, which the server declares only on the levels of a game whose module declares a record; to the listen server's
// own protocol 32 client within the process. Each snapshot carries the record as the snapshot's movement type finds it
// (zeros when it is another type's; sending does not change the record the server keeps, so Get's answer is the last
// step's or Set's whatever was sent), and the client's prediction runs the commands it sent since from that record, each
// step's record the next one's, as the server ran them. A Set reaches the prediction with the first snapshot after it:
// it shows to that player as one correction, like any other change the library makes to a player's movement state.
// Set the record on events, not on every command. What other players should see of a vehicle belongs in its entity
// (angles, frame, model parts), which the library sets from Get.
//
// Trust. On a client, the record comes from the server and is given only to the module, which runs in the engine's
// sandbox; a word that breaks the module's rules there only makes the step fail. On the server, Set refuses a float
// word that is not finite, so the module's record holds the same kinds of value after a Set as after a step.
//
// KPNP. This name is not listed in a KPNP HELLO (KP-RFC 0003, Section 4.7). The client's side is the extension
// KP_DRAFT_MOVE_MODES_1, with a base of zero and no block: a client that runs movement modules which declare their
// movement types and a state record lists it, and it is active on a connection when both sides list it. A server whose
// module declares them closes, at its HELLO and with reason 3, a remote connection on which it is not active, before
// any LEVEL is sent to it; a module's own movement types and the fields pm.state.N reach only connections on which it
// is active. The library registers no callback: the engine needs nothing from it beyond the calls above.
//
// The game host (2.0) does not carry this extension: a hosted module gets NULL.
//
// Depends on: KP-RFC 0002's entry point (kp_ext.h); the movement module interface (qcommon/kpmovecode.h), whose
// declaration gives the record's words; KPNP for remote players (a level of a movement module is played over KPNP
// only). Used with KP_DRAFT_MOVE_WIDE_1 on a wide level, as above; it does not need it.
// Conformance: the engine's unit tests unit.svmovestate (every status, in the order given; Get after a step; Set then a
// step) and unit.movelevel (the owner rule and the record a step reads and writes, on the server and in the client's
// prediction).

#ifndef KP_MOVE_STATE_H
#define KP_MOVE_STATE_H

#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_MOVE_STATE_DRAFT1	"KP_DRAFT_MOVE_STATE_1"	// the name for GetExtension

#define KP_MOVE_STATE_WORDS		64		// a player's state record's words, at most

// what Get and Set return
#define KP_MOVE_STATE_OK			0
#define KP_MOVE_STATE_NO_MODULE		1	// the server runs no movement module in this game
#define KP_MOVE_STATE_BAD_CLIENT	2	// not a slot that holds a connection the server has accepted
#define KP_MOVE_STATE_BAD_VALUE		3	// a NULL pointer, or a value outside its range

// the table GetExtension (KP_MOVE_STATE_DRAFT1) returns
typedef struct kp_move_state_draft1_s
{
	int32_t		(KP_EXT_CALL *Get) (int32_t client, int32_t *mode, int32_t *words, int32_t count);
	int32_t		(KP_EXT_CALL *Set) (int32_t client, int32_t mode, const int32_t *words, int32_t count);
} kp_move_state_draft1_t;

// the layout: the table two function pointers (checked by C11 and C++11)
#if defined (__cplusplus) || (defined (__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
#include <assert.h>
#include <stddef.h>
static_assert (sizeof (kp_move_state_draft1_t) == 2 * sizeof (void *), "kp_move_state_draft1_t size");
static_assert (offsetof (kp_move_state_draft1_t, Get) == 0, "kp_move_state_draft1_t layout");
static_assert (offsetof (kp_move_state_draft1_t, Set) == sizeof (void *), "kp_move_state_draft1_t layout");
#endif

#ifdef __cplusplus
}
#endif

#endif
