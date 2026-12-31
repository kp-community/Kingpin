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
// kp_sound.h: a game library's sounds, the extension "KP_DRAFT_SOUND_1" (KP-RFC 0002), provided by the server.
//
// One table holds every call a game library makes about sound beyond gi.sound and gi.positioned_sound:
//   Start   starts a sound as gi.sound does and says how the client plays it: where in the sound it begins, a
//           low-pass filter, how much of it the room's reverb hears, and whether the client's Doppler and occlusion
//           apply to it
//
// The file is written to be copied into a game library's sources unchanged, with kp_ext.h beside it. Its comments are
// the extension's rules. Maturity: draft.
//
// Obtaining it: in SetGameExtensions or later, table = GetExtension (KP_SOUND_DRAFT1). NULL (a Kingpin 1.21 server, a
// server without the extension, a game host that does not carry it): start sounds with gi.sound and
// gi.positioned_sound; each group below says what the library does without its calls. The table pointer is valid until
// the server begins to call the library's Shutdown.
//
// How the table grows (KP-RFC 0002, Section 4.2). The table begins with size, the number of bytes of it the server
// fills. New calls are added at the end, under the same name; a call is never removed, moved or given other arguments,
// statuses or meaning. A record a call reads follows the same section's rule for records: it begins with its size and
// may grow at its end only, so no member of it ever moves (Start says how a server reads one). So:
//  - Start is in every table.
//  - a call added later is there when KP_SOUND_HAS (table, Call) is true (false for a NULL table), and then its
//    pointer is not NULL. Test once, after GetExtension, for each call the library uses; never read a call that is
//    not there, and never compare size with a fixed number;
//  - a server older than a call gives a shorter table: the library does without that call (each group says how);
//  - a server newer than the library gives a longer table: the library does not see the calls it was not built with;
//  - a call the server does not serve (never did, or no longer) is still in the table and answers UNAVAILABLE: do as
//    without the call.
// Only a change that is not an addition takes a new name (KP_DRAFT_SOUND_2). Until a release carries this name, the
// table may still change in any way.
//
// Every call is made on the main thread, from within a call the server made into the library (between Init and
// Shutdown), never from SetGameExtensions. None long-jumps, calls the error routine or ends the process: every failure
// is a status, and a failed call changes nothing and sends nothing. Treat a status a call does not list as such a
// failure. Each call's statuses are tested in the order listed. A pointer given to a call is used during the call only.
// The extension has no callbacks: the server calls nothing in the library for it.
//
// Terms. A good entity: a number from 0 to the library's num_edicts - 1, below MAX_EDICTS, whose entity is in use (the
// world, 0, always is). A good sound: an index gi.soundindex gave for this level, from 1 below the size of the level's
// sound table, whose name is set.
//
// KPNP fields. What a call adds to a sound reaches KPNP clients as fields of the sound event "kp.sound" (KP-RFC 0003,
// Section 9.1). The server declares them on a level only when the library has looked the extension's name up before
// the server declares that level's classes: at any time since the library was loaded, the level's own SpawnEntities
// included. So a library that uses the extension asks in SetGameExtensions or Init. On a level that does not declare
// them, and for every protocol 32 client (Kingpin 1.21's among them), Start plays exactly what gi.sound or
// gi.positioned_sound would with the same values, and the additions reach no client. A client that does not know the
// fields steps over them and plays the sound without them. The name is not listed in a KPNP HELLO: the fields carry the
// project's prefix and a receiver ignores names it does not know (KP-RFC 0003, Sections 4.7 and 7.4). This server
// declares them after the event class's other fields, each as an unsigned integer of encoding 0 with no divisor; a
// receiver finds a field by its name, never by its place. KPNP demos carry the fields. Using the extension never puts a
// level beyond protocol 32.
//
// ---- Start ----
//
// A sound a game wants heard in a particular way: a door that opens from the middle of its sound, a voice on a radio
// with its high end cut, a cue played dry while the room around the player echoes. Each addition is one instruction for
// this one sound; none describes the room or the world around it.
//
// Start (sound): starts *sound as gi.sound does (gi.positioned_sound when positioned is 1), with the additions.
//   BAD_VALUE    sound NULL, or sound->size below KP_SOUND_SIZE_MIN
//   BAD_ENTITY   entity not a good entity
//   BAD_VALUE    sound not a good sound; channel outside 0 to KP_SOUND_CHANNEL_MAX; volume outside 0 to 1; attenuation
//                outside 0 to 4; timeofs outside -3.5 to 0.255; positioned not 0 or 1; with positioned 1, an origin
//                member that is not a finite number or lies outside -KP_SOUND_ORIGIN_MAX to KP_SOUND_ORIGIN_MAX;
//                start_ms outside 0 to KP_SOUND_START_MAX_MS; lowpass_hz not 0 and outside KP_SOUND_LOWPASS_MIN to
//                KP_SOUND_LOWPASS_MAX; dry outside 0 to KP_SOUND_DRY_MAX
//   NO_ROOM      the server cannot take another sound this frame: nothing is sent; try again in a later frame
//   OK           the sound is started, as gi.sound starts one
// entity, channel, volume, attenuation and timeofs mean what they mean to gi.sound: channel 0 to 7 with CHAN_NO_PHS_ADD
// (8) and CHAN_RELIABLE (16) added as wanted; timeofs a delay of up to 0.255 seconds, or below 0 Kingpin's voice pitch
// (a pitch of -timeofs, in steps of 1/64), which the server gives every sound on channel 2 of an entity with a voice
// pitch, as it does for gi.sound. A record of zeros but for those members plays as gi.sound.
// The server decides, as for gi.sound, which clients are sent the sound and the origin each is sent: it may leave out
// a client that would not hear it, and send a client that cannot see the source a rounded or moved origin. A library
// can rely on neither every client in range hearing a sound nor a client being sent its exact origin.
// The record begins with its size and may grow at its end (KP-RFC 0002, Section 4.2): members are added there only,
// each "none" at zero. The library sets size to sizeof (kp_sound_t) as it was built. The server reads the members
// that lie wholly within both size and the record it was built with, takes the rest of its own record as zero, and
// ignores what lies past it. So a server older than a member plays the sound without that addition, as a client older
// than a field does. A size below KP_SOUND_SIZE_MIN, the record's first size, is refused, a negative one too. flags
// gains flags under the same name, each on a bit not used before and "none" when clear. Start ignores a flag bit not
// defined here, as a receiver does, so a server older than a flag plays the sound without it.
// The additions, each "none" at zero:
//  - start_ms: the client skips the first start_ms milliseconds of the sound and plays from there. The time is counted
//    in the sound as recorded, before any pitch. A sound shorter than start_ms is not played, unless it has a loop:
//    then it starts where it would have got to by then, round its loop. A delay (timeofs above 0) still delays the
//    start.
//  - lowpass_hz: the client plays the sound through a low-pass filter with this cut-off, in hertz (at most the highest
//    frequency the client's mixer plays). Where the client's own occlusion or air absorption also filters the sound,
//    the lower of the two cut-offs applies.
//  - dry: how much of the sound the client's room reverb does not hear, out of KP_SOUND_DRY_MAX (0: the reverb hears
//    all of it, as it does every sound without the extension; KP_SOUND_DRY_MAX: none of it). A client without a room
//    reverb ignores it.
//  - KP_SOUND_FIXED_PITCH: the client's Doppler shift does not change this sound's pitch (music from a radio on a
//    moving car). A client shifts looping sounds only, so the flag matters for a sound with a loop.
//  - KP_SOUND_UNOCCLUDED: what lies between the sound and the listener (walls, doors, a water surface) does not
//    muffle it. Its distance still does.
//  - KP_SOUND_SKIP_SILENCE: the client starts the sound at its first real audio, skipping the quiet its file begins
//    with. For a sound that answers something a player did (a grunt, a click), where a quiet lead-in in the file only
//    makes it late. The client finds the place from the file, once, when it loads the sound; the exact place is the
//    client's to choose. This engine's client takes the first sample at least a sixteenth as loud as the file's loudest
//    and starts 20 milliseconds before it; a quiet start longer than 250 milliseconds, or than half the file, is
//    taken as meant and played whole. The flag does nothing for a sound with a loop, or with start_ms above 0:
//    start_ms is the exact start. A delay (timeofs above 0) still delays the start.
//  Without KP_SOUND_FIXED_PITCH or KP_SOUND_UNOCCLUDED, a client that shifts or muffles sounds (a player's own
//  setting) does so to this one too. Without KP_SOUND_SKIP_SILENCE a client plays the sound from its first sample,
//  unless its player has asked for every sound's leading silence to be skipped (this engine's s_skip_silence).
// Without the call: gi.sound, with no additions; a library that needs a sound to start partway gives a shorter sound.
//
// The fields, in kp.sound (each an integer, absent or 0 for none):
//  - "KP_sound.start": start_ms. "KP_sound.lowpass": lowpass_hz. "KP_sound.dry": dry. "KP_sound.flags": the flags.
// A receiver ignores a flag bit it does not know. It treats any other value outside the range Start accepts as none
// for that sound and plays the sound without that addition, never as a protocol error. This engine's client holds each
// field in 32 bits, so that every value a server is likely to send reaches that check; a declaration or a value that
// 32 bits cannot hold is one a receiver need not hold (KP-RFC 0003, Section 5.6).
//
// Trust. On a client the additions come from a server or a demo. A client checks each one as above before it uses it.
// No addition can make a sound louder than its volume or longer than its file, or start a sound the server did not
// name.
//
// ---- Other rules ----
//
// The game host (2.0) does not carry this extension: a hosted library gets NULL.
// Depends on: KP-RFC 0002's entry point (kp_ext.h); KPNP for the additions to reach a client.
// Conformance: the engine's unit test unit.svsound (the table's size and Start's presence; a record shorter than the
// first, of the server's size and longer than it; every status of Start, in the order given; the record a KPNP
// client's send is handed; the protocol 32 message the same as gi.sound's); unit.msg_kpnp (the four fields over a
// connection on a level that declares them, and none on one that does not; an origin at KP_SOUND_ORIGIN_MAX exact; the
// receiver's check of each field at the ends of its range); the test game's soundprobe line (tests/game/game.c) in the
// server scenario kpnp_sound_start; the client scene kpnp_sound_bounds (a server that sends each field out of range:
// the client plays on).

#ifndef KP_SOUND_H
#define KP_SOUND_H

#include <stddef.h>
#include <stdint.h>

#include "kp_ext.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KP_SOUND_DRAFT1				"KP_DRAFT_SOUND_1"	// the name for GetExtension

// the statuses the calls answer (each call lists its own)
#define KP_SOUND_OK					0
#define KP_SOUND_BAD_ENTITY			1	// not an entity of the library's that is in use
#define KP_SOUND_BAD_VALUE			2	// a NULL pointer, or a value outside its range
#define KP_SOUND_UNAVAILABLE		3	// the server does not serve the call
#define KP_SOUND_NO_ROOM			4	// the server cannot take another sound this frame

#define KP_SOUND_CHANNEL_MAX		31			// a channel 0 to 7 with CHAN_NO_PHS_ADD and CHAN_RELIABLE
#define KP_SOUND_ORIGIN_MAX			268435456.0f	// the largest magnitude of an origin coordinate, in units
#define KP_SOUND_START_MAX_MS		600000		// ten minutes
#define KP_SOUND_LOWPASS_MIN		50			// hertz
#define KP_SOUND_LOWPASS_MAX		20000		// hertz
#define KP_SOUND_DRY_MAX			255			// dry is a share out of this
#define KP_SOUND_SIZE_MIN			60			// kp_sound_t's first size: Start refuses a smaller one

#define KP_SOUND_FIXED_PITCH		0x01u		// the client's Doppler shift leaves it alone
#define KP_SOUND_UNOCCLUDED			0x02u		// walls and doors do not muffle it
#define KP_SOUND_SKIP_SILENCE		0x04u		// starts at its first real audio
#define KP_SOUND_FLAGS_ALL			0x07u		// every flag defined here

// a sound, as Start takes it
typedef struct kp_sound_s
{
	int32_t		size;			// sizeof (kp_sound_t) as the library was built
	int32_t		entity;			// a good entity
	int32_t		channel;		// gi.sound's channel
	int32_t		sound;			// a good sound
	float		volume;			// 0 to 1
	float		attenuation;	// 0 to 4
	float		timeofs;		// gi.sound's: a delay in seconds, or below 0 Kingpin's voice pitch
	int32_t		positioned;		// 1: plays at origin (gi.positioned_sound), 0: at the entity
	float		origin[3];
	uint32_t	flags;			// KP_SOUND_FIXED_PITCH, KP_SOUND_UNOCCLUDED, KP_SOUND_SKIP_SILENCE
	int32_t		start_ms;		// the milliseconds of the sound the client skips; 0 none
	int32_t		lowpass_hz;		// the client's low-pass cut-off; 0 none
	int32_t		dry;			// how much of it the room reverb does not hear, out of KP_SOUND_DRY_MAX; 0 none
} kp_sound_t;

// the table GetExtension (KP_SOUND_DRAFT1) returns. New calls are added at the end only
typedef struct kp_sound_draft1_s
{
	int32_t		size;				// the bytes of this table the server fills: test a later call with KP_SOUND_HAS

	int32_t		(KP_EXT_CALL *Start) (const kp_sound_t *sound);
} kp_sound_draft1_t;

// whether the server's table has the call (a member's name): its pointer lies within the table's size. Evaluates
// table twice; false for a NULL table
#define KP_SOUND_HAS(table, call) \
	((table) != NULL && (table)->size >= (int32_t)(offsetof (kp_sound_draft1_t, call) + sizeof ((table)->call)))

// compile-time checks of the layout, which 32-bit and 64-bit platforms share but for the size of a pointer: in the
// table, size takes the room of one pointer, and each call one more
#define KP_SOUND_CHECK(name, cond)	typedef char kp_sound_check_##name[(cond) ? 1 : -1]

KP_SOUND_CHECK (sound_size, sizeof (kp_sound_t) == 60);
KP_SOUND_CHECK (sound_entity, offsetof (kp_sound_t, entity) == 4);
KP_SOUND_CHECK (sound_channel, offsetof (kp_sound_t, channel) == 8);
KP_SOUND_CHECK (sound_sound, offsetof (kp_sound_t, sound) == 12);
KP_SOUND_CHECK (sound_volume, offsetof (kp_sound_t, volume) == 16);
KP_SOUND_CHECK (sound_attenuation, offsetof (kp_sound_t, attenuation) == 20);
KP_SOUND_CHECK (sound_timeofs, offsetof (kp_sound_t, timeofs) == 24);
KP_SOUND_CHECK (sound_positioned, offsetof (kp_sound_t, positioned) == 28);
KP_SOUND_CHECK (sound_origin, offsetof (kp_sound_t, origin) == 32);
KP_SOUND_CHECK (sound_flags, offsetof (kp_sound_t, flags) == 44);
KP_SOUND_CHECK (sound_start_ms, offsetof (kp_sound_t, start_ms) == 48);
KP_SOUND_CHECK (sound_lowpass_hz, offsetof (kp_sound_t, lowpass_hz) == 52);
KP_SOUND_CHECK (sound_dry, offsetof (kp_sound_t, dry) == 56);
KP_SOUND_CHECK (table_start, offsetof (kp_sound_draft1_t, Start) == sizeof (void *));

#ifdef __cplusplus
}
#endif

#endif
