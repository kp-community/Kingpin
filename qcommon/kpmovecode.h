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
/*
 * kpmovecode.h: the interface between the engine and a movement module, version 1. One header for the engine's side and
 * for the module's author; it includes nothing of the engine.
 *
 * A movement module is one WebAssembly 1.0 file that the engine runs in place of its own player movement (Pmove), on the
 * server and in the client's prediction. The engine and the module exchange the fixed records below through the module's
 * memory: every field is a 32-bit little-endian value, and no pointer crosses. A module uses WebAssembly 1.0 instructions
 * only; an engine may refuse anything later. On a level the game declared wide (game/kp_move.h) the player's
 * position and velocity are 32-bit values (kpm_in_t.wide is 1); on any other level they are protocol 32's 16 bits.
 *
 * The module may import these two functions from KPM_IMPORT_MODULE (either, both or neither), with exactly these types;
 * any other import, or either of these with another type, refuses the file. As a module's C source declares them:
 *
 *   void    kp_trace (float start_x, float start_y, float start_z, float mins_x, float mins_y, float mins_z,
 *                     float maxs_x, float maxs_y, float maxs_z, float end_x, float end_y, float end_z,
 *                     int32_t offset, int32_t length);
 *   int32_t kp_pointcontents (float x, float y, float z);
 *
 *  - KPM_IMPORT_TRACE: the engine traces the box through the world and writes one kpm_trace_t at offset in the module's
 *    memory; length is sizeof (kpm_trace_t). A pair that does not name a record inside the memory traps the call, and so
 *    does a trace after the step's KPM_MAX_TOKENS entity tokens are used up.
 *  - KPM_IMPORT_POINTCONTENTS: the contents at that point.
 * Every float argument of a host call must be a number in its range: a coordinate (a trace's start and end, the point)
 * from -KPM_MAX_COORD to KPM_MAX_COORD, a trace's mins and maxs from -KPM_MAX_EXTENT to KPM_MAX_EXTENT. Any other value
 * traps the call, and so does a host call made outside KPM_EXPORT_MOVE (from KPM_EXPORT_IO_OFFSET, say).
 *
 * It exports these, each of its kind, and nothing else:
 *
 *   memory                               KPM_EXPORT_MEMORY
 *   int32_t kp_io_offset (void);         KPM_EXPORT_IO_OFFSET
 *   void    kp_move (void);              KPM_EXPORT_MOVE
 *   int32_t kp_decl_offset (void);       KPM_EXPORT_DECL_OFFSET (optional)
 *   int32_t __stack_pointer;             KPM_EXPORT_STACK_POINTER (optional, a mutable global)
 *
 *  - KPM_EXPORT_MEMORY: one memory whose minimum equals its maximum, at most KPM_MAX_PAGES pages;
 *  - KPM_EXPORT_IO_OFFSET: where in that memory the module keeps its kpm_io_t (asked once, at load);
 *  - KPM_EXPORT_MOVE: one movement step: reads io.in (and its state record), writes io.out (and its state record);
 *  - KPM_EXPORT_DECL_OFFSET: where in the memory's first image the module keeps its kpm_decl_t (asked once, at load,
 *    after KPM_EXPORT_IO_OFFSET; the declaration is read from the first image, so it is initialised data, not
 *    something the call writes);
 *  - KPM_EXPORT_STACK_POINTER: restored with the memory before each call.
 * It has no start function, no table import, at most one table of its own (of at most KPM_MAX_TABLE entries), no
 * other mutable global, and no function with more than KPM_MAX_LOCALS locals.
 *
 * What a module may rely on: its host calls are answered as the engine's world answers them, in the order made; its memory
 * (and the stack pointer) is its first image at the start of every call; its floating point is WebAssembly's; its own
 * functions can call each other KPM_MIN_CALL_DEPTH deep (deeper may trap, on some engines and not others). It has no
 * clock, random source, file, print or other player. Every value it writes to io.out is checked before the engine uses
 * any of it: a value out of range (for the position and the velocity, the range of the step's width), a float that is
 * not finite or an entity token the call was not given refuses the whole step.
 *
 * io.in.values are the player's movement values, which the game library gives the module (KP_DRAFT_MOVE_1,
 * game/kp_move.h): the library sets them on events and on changes of state (a pickup, fuel running out), every step of
 * that player reads them, on the server and in the client's prediction alike, and the module changes them by no means.
 * A step that is no player's command (the game moves a bot or a monster) reads zeros.
 *
 * The declaration. A module without KPM_EXPORT_DECL_OFFSET runs every step of every movement type, reads all
 * KPM_NUM_VALUES values and keeps no state. A module with it declares, in a kpm_decl_t:
 *  - modes: the movement types (pm_type) it runs. PM_NORMAL (0) to PM_FREEZE (9) are the engine's, and a module that
 *    declares one runs it in the engine's place; KPM_MODE_FIRST to KPM_MODE_LAST are a module's own, which the game
 *    library sets in the player's pm_type as it sets the engine's; 10 to 15 are the engine's, reserved. A step of a
 *    movement type the module does not declare is the engine's own movement, run natively (a number from 10 up that no
 *    module declares moves as the dead do). The client treats a mode from KPM_MODE_FIRST up as a plain player (free
 *    view angles, every step predicted); a module that declares 2 to 5 (the engine's vehicles) takes the client's rules
 *    of those numbers with them (a chase camera, the bike's yaw from the move keys, no step of the command not yet
 *    sent).
 *  - num_values: how many of io.in.values it reads (the first num_values; the others are zeros). Only those are sent
 *    to clients.
 *  - a state record: state_floats + state_ints 32-bit words at state_offset in its memory, the floats first. The engine
 *    writes the record there before each step of a declared mode and reads it back after, on the server and in the
 *    client's prediction alike: the module reads and writes it in place, and it is the only memory that lasts from one
 *    step to the next (everything else is the first image again). Each float word must be finite after every step, or
 *    the step is refused; an integer word may hold any bits. The engine never rounds or scales a word. The record
 *    belongs to the mode whose step wrote it: a step of another movement type starts from zeros, so a module treats an
 *    all-zero record as a fresh start. It is zeros too when the player's slot is given to a connection and at each
 *    level's start, and for a step that is no player's command. A refused step (a trap, a refused output or word)
 *    leaves the record as the step found it (zeros, when the record was another movement type's); the game library
 *    may set it at events (KP_DRAFT_MOVE_1, game/kp_move.h).
 *    Each player's record goes to that player's client with each snapshot (over KPNP, the player's state fields), and
 *    the client's prediction runs its commands from it, each step's record the next one's.
 *  - view rules (view[i] and heading_word[i], for modes[i]): how the client draws its own player while it predicts
 *    that mode with the module (cl_predict on, the module selected for the level, PMF_NO_PREDICTION clear, not a
 *    demo). The angles are the last predicted step's vehicle_vec, in degrees.
 *    KPM_VIEW_ROLL rolls the first-person view by vehicle_vec[2], positive the right side down. KPM_VIEW_PITCH
 *    pitches it by vehicle_vec[0], positive the nose down, as a view's pitch. With either, the eye turns with the
 *    view about the player's origin, as on the engine's vehicles, and in the chase camera the player's own model is
 *    tilted by the same angles.
 *    KPM_VIEW_CHASE_HEADING makes the chase camera (PMF_CHASECAM, which the game sets in pm_flags and a step keeps)
 *    look along a heading instead of the view's yaw, at the view's pitch, and turns the player's own model to it. The
 *    heading is the predicted record's float word heading_word[i]: a yaw in radians (anticlockwise seen from above, 0
 *    along +x: SHORT2ANGLE's yaw times pi / 180). While the predicted record is another movement type's or that word
 *    is not finite, the rule is dropped and the view's yaw is followed.
 *    Whatever its rules, a predicted mode's chase camera follows the predicted origin, and the player's own model is
 *    drawn there, turned to the predicted view's yaw when no heading is followed; this holds for every type the
 *    module runs, the engine's included (every type, for a module without a declaration). A mode whose view is 0 is
 *    otherwise drawn as the engine draws a movement type of its number. View rules are only for a module's own types
 *    (KPM_MODE_FIRST to KPM_MODE_LAST): a mode of the engine's (0 to 9) keeps the engine's roll, pitch and camera
 *    heading, and declaring rules on one is refused. The view rules are the client's alone: the server reads none of
 *    them.
 *    A declaration of KPM_DECL_SIZE_1 bytes (Community Kingpin 1.23's kpm_decl_t, which ends at state_offset) has no
 *    view rules and is read as one whose rules are all 0; its modes' chase camera is still predicted. A Community
 *    Kingpin 1.23 engine refuses a declaration of sizeof (kpm_decl_t) bytes: a module that must also run there
 *    declares KPM_DECL_SIZE_1 bytes, with no view rules.
 * Refused at load, with the module: a declaration whose size is neither KPM_DECL_SIZE_1 nor sizeof (kpm_decl_t),
 * num_modes outside 1 to KPM_MAX_MODES, a mode outside the two ranges or declared twice, num_values outside 0 to
 * KPM_NUM_VALUES, a negative count or more than KPM_MAX_STATE words, or a record or declaration that does not lie
 * inside the memory, or a record that overlaps the kpm_io_t; and for each of the first num_modes modes, view rules with
 * a bit that is not a KPM_VIEW_* one, view rules other than 0 on a mode of the engine's (0 to 9), or a heading_word
 * that is not a float word of the record (0 to state_floats - 1) with KPM_VIEW_CHASE_HEADING, or not 0 without it.
 * The entries after the first num_modes are not read. A step's io.out.s.pm_type may be 0 to 9 or one of the declared
 * modes (0 to 9 for a module without a declaration).
 * Advice, not checked: a module that integrates over a command's msec takes equal substeps of at most 16 ms (at most
 * 16 a command), which keeps it stable at any msec.
 *
 * This is version 1 of the interface, a draft: it can still change. A declaration's size says which fields it has: one
 * of KPM_DECL_SIZE_1 bytes is read as one without the later fields.
 */
#ifndef KPMOVECODE_H
#define KPMOVECODE_H

#include <stddef.h>
#include <stdint.h>

#define KPM_NUM_VALUES		16			// a player's movement values, which a step reads
#define KPM_MAX_FILE		1048576		// a module's file, at most, in bytes
#define KPM_MAX_PAGES		4			// its memory, at most, in WebAssembly pages of 64 KiB
#define KPM_MAXTOUCH		32			// the entities one step can report touching (MAXTOUCH)
#define KPM_MAX_TOKENS		4096		// the entity tokens one step can be given (one per trace that names an entity)
#define KPM_MAX_TABLE		65536		// the entries of a module's own table, at most (its minimum)
#define KPM_MAX_LOCALS		50000		// the locals one function of the module declares, at most
#define KPM_MAX_ANGLE		360			// a view or vehicle angle a step writes, at most, from 0, in degrees
#define KPM_MAX_EXTENT		4096		// the view height and the box a step writes, and the box of a trace, at most, from 0, in units
#define KPM_MAX_COORD		268435456	// a coordinate given to a host call (a trace's start and end, a point), at most, from 0, in
										// units: the 32-bit range of eighths (2^31 / 8), whatever the level
#define KPM_MIN_CALL_DEPTH	256			// calls among the module's own functions (of up to 32 locals each) that always fit
#define KPM_MODE_FIRST		16			// a module's own movement types (pm_type): KPM_MODE_FIRST to KPM_MODE_LAST
#define KPM_MODE_LAST		255
#define KPM_MAX_MODES		16			// the movement types one module declares, at most
#define KPM_MAX_STATE		64			// a state record's words, floats and integers together, at most
#define KPM_DECL_SIZE_1		88			// a declaration without view rules: Community Kingpin 1.23's, to state_offset

// a declared mode's view rules on the client (kpm_decl_t.view)
#define KPM_VIEW_ROLL			1		// the view, and the model in the chase camera, roll by vehicle_vec[2]
#define KPM_VIEW_PITCH			2		// the view, and the model in the chase camera, pitch by vehicle_vec[0]
#define KPM_VIEW_CHASE_HEADING	4		// the chase camera looks along the record's float word heading_word
#define KPM_VIEW_ALL			(KPM_VIEW_ROLL | KPM_VIEW_PITCH | KPM_VIEW_CHASE_HEADING)

// the names the module imports from and exports
#define KPM_IMPORT_MODULE			"env"
#define KPM_IMPORT_TRACE			"kp_trace"
#define KPM_IMPORT_POINTCONTENTS	"kp_pointcontents"
#define KPM_EXPORT_MEMORY			"memory"
#define KPM_EXPORT_IO_OFFSET		"kp_io_offset"
#define KPM_EXPORT_MOVE				"kp_move"
#define KPM_EXPORT_DECL_OFFSET		"kp_decl_offset"
#define KPM_EXPORT_STACK_POINTER	"__stack_pointer"

// the player's movement state (pmove_state_t), each field widened to 32 bits; the range each field has on the wire
typedef struct
{
	int32_t		pm_type;			// PM_NORMAL to PM_FREEZE, or a mode the module declares
	int32_t		origin[3];			// 1/8 units, -32768 to 32767; a wide step: any 32-bit value
	int32_t		velocity[3];		// 1/8 units a second, -32768 to 32767; a wide step: any 32-bit value
	int32_t		pm_flags;			// 0 to 255
	int32_t		pm_time;			// 0 to 255, in 8 ms units
	int32_t		gravity;			// -32768 to 32767
	int32_t		delta_angles[3];	// -32768 to 32767, as SHORT2ANGLE reads them
	int32_t		runscale;			// 0 to 255
} kpm_state_t;

// one command (usercmd_t), each field widened to 32 bits
typedef struct
{
	int32_t		msec;				// 0 to 255
	int32_t		buttons;			// 0 to 255
	int32_t		angles[3];			// -32768 to 32767
	int32_t		forwardmove, sidemove, upmove;	// -32768 to 32767
	int32_t		impulse;			// 0 to 255
	int32_t		lightlevel;			// 0 to 255
} kpm_cmd_t;

// what a step reads
typedef struct
{
	kpm_state_t	s;
	kpm_cmd_t	cmd;
	int32_t		snapinitial;		// 1: s was changed outside the movement
	int32_t		snap_nearest;		// 1: round the final position to the nearest eighth instead of towards 0
	int32_t		wide;				// 1: the level is wide: s.origin and s.velocity, in and out, take the 32-bit range
	int32_t		values[KPM_NUM_VALUES];	// the player's movement values (any value); zeros for no player's command
} kpm_in_t;

// what a step writes
typedef struct
{
	kpm_state_t	s;
	int32_t		numtouch;			// 0 to KPM_MAXTOUCH
	int32_t		touch[KPM_MAXTOUCH];	// tokens of the entities touched, as this call's traces gave them
	float		viewangles[3];		// clamped as the movement clamps them; -KPM_MAX_ANGLE to KPM_MAX_ANGLE
	float		viewheight;			// -KPM_MAX_EXTENT to KPM_MAX_EXTENT
	float		mins[3], maxs[3];	// the bounding box; -KPM_MAX_EXTENT to KPM_MAX_EXTENT
	int32_t		groundentity;		// token of the entity stood on (from this call's traces), 0 = none
	int32_t		watertype;			// CONTENTS_* bits of the water the player is in (any set)
	int32_t		waterlevel;			// 0 to 3
	int32_t		footsteptype;		// 0 to 8: the surface under the player, for footstep sounds
	int32_t		wall_collision;		// 0, or 1: a vehicle hit a wall
	float		vehicle_vec[3];		// vehicle pitch (0) and roll (2) from the ground probes; -KPM_MAX_ANGLE to KPM_MAX_ANGLE
} kpm_out_t;

// what the engine writes for one trace (KPM_IMPORT_TRACE)
typedef struct
{
	int32_t		allsolid;			// 1: the box was in a solid the whole way
	int32_t		startsolid;			// 1: it started in a solid
	float		fraction;			// 0 to 1: how far it went
	float		endpos[3];			// where it stopped
	float		normal[3];			// the plane it hit
	float		dist;
	int32_t		plane_type, signbits;
	int32_t		contents;			// CONTENTS_* of what it hit
	int32_t		surface_flags;		// SURF_* of the surface it hit, 0 = none
	int32_t		ent;				// token of the entity the trace names, the world included; 0 = none. On the server
									// a trace that hits nothing names the world too, on the client it names none
} kpm_trace_t;

// the record the module keeps at KPM_EXPORT_IO_OFFSET
typedef struct
{
	kpm_in_t	in;
	kpm_out_t	out;
} kpm_io_t;

// what a module declares, at KPM_EXPORT_DECL_OFFSET in its first memory image
typedef struct
{
	int32_t		size;					// sizeof (kpm_decl_t) in the header the module was built with
	int32_t		num_modes;				// 1 to KPM_MAX_MODES
	int32_t		modes[KPM_MAX_MODES];	// the first num_modes: PM_NORMAL to PM_FREEZE, or KPM_MODE_FIRST to KPM_MODE_LAST
	int32_t		num_values;				// 0 to KPM_NUM_VALUES: the movement values the module reads
	int32_t		state_floats;			// the state record's first words: floats, each finite after every step
	int32_t		state_ints;				// the words after them: any 32-bit value; floats and integers at most KPM_MAX_STATE
	int32_t		state_offset;			// where in the memory the module keeps its state record (any when it has no words)
	// view rules: read only from a declaration of sizeof (kpm_decl_t) bytes; all 0 for one of KPM_DECL_SIZE_1 bytes
	int32_t		view[KPM_MAX_MODES];	// for modes[i]: KPM_VIEW_* bits; 0 for none
	int32_t		heading_word[KPM_MAX_MODES];	// for modes[i] with KPM_VIEW_CHASE_HEADING: the record's float word
										// (0 to state_floats - 1) holding the heading, radians; else 0
} kpm_decl_t;

_Static_assert (sizeof (kpm_state_t) == 56, "kpm_state_t is 56 bytes");
_Static_assert (sizeof (kpm_cmd_t) == 40, "kpm_cmd_t is 40 bytes");
_Static_assert (sizeof (kpm_in_t) == 172, "kpm_in_t is 172 bytes");
_Static_assert (sizeof (kpm_out_t) == 260, "kpm_out_t is 260 bytes");
_Static_assert (sizeof (kpm_trace_t) == 60, "kpm_trace_t is 60 bytes");
_Static_assert (sizeof (kpm_io_t) == 432, "kpm_io_t is 432 bytes");
_Static_assert (sizeof (kpm_decl_t) == 216, "kpm_decl_t is 216 bytes");
_Static_assert (KPM_DECL_SIZE_1 == offsetof (kpm_decl_t, view), "a 1.23 declaration ends where the view rules begin");

#endif
