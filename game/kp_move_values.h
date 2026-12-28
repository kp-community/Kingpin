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
// kp_move_values.h: a player's movement values, the extension "KP_DRAFT_MOVE_VALUES_1" (KP-RFC 0002), provided by the
// server.
//
// A server that runs a movement module (its operator's sv_movement; the module interface is qcommon/kpmovecode.h) runs
// it in place of the engine's movement (gi.Pmove, and on a wide level the Pmove of KP_DRAFT_MOVE_WIDE_1), on the server
// and in each client's prediction. The module sees the player's movement state and command, and nothing of the game.
// Through this extension the library gives each player KP_MOVE_VALUES_COUNT integers that the module reads in every
// step of that player, on the server and in the client's prediction alike: whether a jetpack may thrust and how hard,
// how many jumps a double jump allows, a dash's strength. The values go one way, from the library to the module: the
// module reads them and changes them by no means. What a movement uses up (fuel, a cooldown) is the library's, as its
// ammunition is: it counts it in ClientThink from the player's commands, shows it with a stat, and sets the values when
// that state changes. The library and its module define what each value means, except the values a presentation entry
// of the module names, whose meaning is qcommon/kpmovecode.h's; the server checks none of them.
//
// The file is written to be copied into a module's sources unchanged, with kp_ext.h beside it. Its comments are the
// extension's rules. Maturity: draft (the contract can still change; a change takes a new draft number).
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_MOVE_VALUES_DRAFT1). NULL (a Kingpin 1.21
// server, a server without the extension, a hosted module): the library has no way to give a module values of its own,
// and runs without the movement that needs them. The table pointer is valid until the server begins to call the
// library's Shutdown. Every function is called on the main thread, from within a call the server made into the library
// (between Init and Shutdown), never from SetGameExtensions. None of them long-jumps, calls the error routine or ends
// the process: every failure is a status, and a failed call changes nothing. A status other than those below is a
// failure that changed nothing.
//
// Terms. Client number: the slot number from 0 (the player's entity number minus 1). A slot's values: its
// KP_MOVE_VALUES_COUNT signed 32-bit integers, which the server keeps. They are zero when the slot is given to a
// connection, and stay as they are across the levels of a game until the library sets them again. The server does not
// save them: a library that keeps them in a saved game sets them again after the load (in ClientBegin, as it sets the
// rest of the player).
//
// Set (client, values): the slot's values become *values.
// Get (client, values): *values becomes the slot's values, as the last Set gave them.
// Statuses, tested in this order:
//   NO_MODULE    the server runs no movement module in this game (sv_movement empty, or its module refused): no step
//                would read the values, so none are kept or sent. The answer does not change between the library's
//                Init and its Shutdown: a library can take it once, at its first Set, as the sign to use its fallback
//   BAD_CLIENT   client not from 0 below the server's maxclients, or the slot holds no connection the server has
//                accepted (from the return of the library's ClientConnect with true until its ClientDisconnect)
//   BAD_VALUE    values NULL
//   OK           done
// values is read (Set) or written (Get) during the call only.
//
// The step. While the server runs a command of the player in slot N (its call of the library's ClientThink), each
// gi.Pmove the library makes runs the module with slot N's values. A gi.Pmove made at any other time (a bot or a
// monster the library moves from its RunFrame, or a ClientThink the library calls itself) gives the module zeros. On a
// wide level the library names the player itself: the Pmove of KP_DRAFT_MOVE_WIDE_1 (game/kp_move_wide.h) with client
// N runs the module with slot N's values, whenever it is called; with client -1 the module reads zeros. A step reads
// the values as they are when it starts: a Set from inside a step (from the library's trace callback) takes effect from
// the next step. The module reads the first values it declares (all KP_MOVE_VALUES_COUNT for a module that declares
// none; qcommon/kpmovecode.h); the others are kept as the last Set gave them, but no step reads them.
//
// What clients see. Slot N's values go to the client in slot N and to no other, with its player state in each snapshot:
// over KPNP (KP-RFC 0003) as the player class's fields pm.values.0 onwards, as many as the module declares values
// (pm.values.0 to pm.values.15 for a module that declares none), which the server declares only on the levels of a game
// that runs a movement module. The server's own player gets them that way like any client; a local protocol 32 client
// (cl_kpnp 0, a build without KPNP) gets them through the process. The values the module does not declare are not sent.
// The client's prediction gives every command it runs again the values of the snapshot it predicts from, as the server
// gave them. A value the library sets reaches the prediction with the first snapshot after it: the commands the client
// sent before that are predicted with the values it had, so a Set shows to that player as one correction, like any
// other change the library makes to a player's movement state. Set the values on events and on changes of state (a
// pickup, a spawn, fuel running out). A KPNP demo carries them as it carries the player state. A value other players
// should see belongs in an entity field or a stat. The client also reads the values that the module's presentation
// entry names (qcommon/kpmovecode.h, under KP_DRAFT_MOVE_PRESENT_1): a voice's sound index, a status-bar stat's
// numbers; for a library whose module's entries name none, nothing changes.
//
// Trust. On a client, the values come from the server and are given to the module, which runs in the engine's
// sandbox, and to the client's presentation of its own player, which reads only the values the module's entry names (a
// voice's sound, a status-bar stat's numbers) and checks each where it uses it.
//
// KPNP. This name is not listed in a KPNP HELLO (KP-RFC 0003, Section 4.7). A level of a movement module is played by
// the clients on whose connection the extension KP_DRAFT_MOVECODE_1 is active: the server closes, at its HELLO and with
// reason 3, a remote connection on which it is not.
//
// The game host (2.0) does not carry this extension: a hosted module gets NULL.
//
// Depends on: KP-RFC 0002's entry point (kp_ext.h); the movement module interface (qcommon/kpmovecode.h), whose step
// input carries the values; KPNP for every player but a local protocol 32 one (a level of a movement module is played
// over KPNP only). Used with KP_DRAFT_MOVE_WIDE_1 on a wide level, as above; it does not need it.
// Conformance: the engine's unit tests unit.svmovevalues (every status, in the order given; Set and Get on a slot) and
// unit.movelevel (the values a step reads, on the server and in the client's prediction).

#ifndef KP_MOVE_VALUES_H
#define KP_MOVE_VALUES_H

#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_MOVE_VALUES_DRAFT1	"KP_DRAFT_MOVE_VALUES_1"	// the name for GetExtension

#define KP_MOVE_VALUES_COUNT	16		// a player's movement values

// what Set and Get return
#define KP_MOVE_VALUES_OK			0
#define KP_MOVE_VALUES_NO_MODULE	1	// the server runs no movement module in this game
#define KP_MOVE_VALUES_BAD_CLIENT	2	// not a slot that holds a connection the server has accepted
#define KP_MOVE_VALUES_BAD_VALUE	3	// a NULL pointer

// a player's movement values; what each means is the library's and its module's
typedef struct kp_move_values_s
{
	int32_t		v[KP_MOVE_VALUES_COUNT];
} kp_move_values_t;

// the table GetExtension (KP_MOVE_VALUES_DRAFT1) returns
typedef struct kp_move_values_draft1_s
{
	int32_t		(KP_EXT_CALL *Set) (int32_t client, const kp_move_values_t *values);
	int32_t		(KP_EXT_CALL *Get) (int32_t client, kp_move_values_t *values);
} kp_move_values_draft1_t;

// the layout: the values 64 bytes, the table two function pointers (checked by C11 and C++11)
#if defined (__cplusplus) || (defined (__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
#include <assert.h>
#include <stddef.h>
static_assert (sizeof (kp_move_values_t) == 64, "kp_move_values_t size");
static_assert (sizeof (kp_move_values_draft1_t) == 2 * sizeof (void *), "kp_move_values_draft1_t size");
static_assert (offsetof (kp_move_values_draft1_t, Set) == 0, "kp_move_values_draft1_t layout");
static_assert (offsetof (kp_move_values_draft1_t, Get) == sizeof (void *), "kp_move_values_draft1_t layout");
#endif

#ifdef __cplusplus
}
#endif

#endif
