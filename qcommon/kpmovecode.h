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
 * The module may import these four functions from KPM_IMPORT_MODULE (any of them, all or none), with exactly these
 * types; any other import, or one of these with another type, refuses the file. As a module's C source declares them:
 *
 *   void    kp_trace (float start_x, float start_y, float start_z, float mins_x, float mins_y, float mins_z,
 *                     float maxs_x, float maxs_y, float maxs_z, float end_x, float end_y, float end_z,
 *                     int32_t offset, int32_t length);
 *   int32_t kp_pointcontents (float x, float y, float z);
 *   void    kp_trace_oriented (int32_t offset, int32_t length);
 *   void    kp_trace_sphere (int32_t offset, int32_t length);
 *
 *  - KPM_IMPORT_TRACE: the engine traces the box through the world and writes one kpm_trace_t at offset in the module's
 *    memory; length is sizeof (kpm_trace_t). A pair that does not name a record inside the memory traps the call, and so
 *    does a trace after the step's KPM_MAX_TOKENS entity tokens are used up.
 *  - KPM_IMPORT_POINTCONTENTS: the contents at that point.
 *  - KPM_IMPORT_TRACE_ORIENTED: the engine sweeps a box with axes of its own through the world. The module fills the
 *    kpm_trace_oriented_t at offset in its memory (length is sizeof (kpm_trace_oriented_t)): where the box's origin
 *    goes from and to, the box about its origin along its axes, the axes in the world and the contents that stop it.
 *    These are checked in this order, each trapping the call before the world is asked ("within" includes the limit): a
 *    step is running; the step has a world for these sweeps; the pair names a record inside the memory and length is
 *    its size; the step's KPM_MAX_TOKENS entity tokens are not used up; start and end are numbers within KPM_MAX_COORD
 *    of 0; mins and maxs are numbers within KPM_MAX_EXTENT of 0, each min not above its max; each component of the axes
 *    is a number within 2 of 0, each axis is of unit length (its dot product with itself within KPM_AXIS_TOLERANCE of
 *    1) and each pair is at right angles (their dot product within KPM_AXIS_TOLERANCE of 0). The axes have no names and
 *    their handedness is not checked: the box is mins to maxs along axis[0], axis[1] and axis[2]. Advice, not checked:
 *    a right-handed set (forward, left and up, from the module's own vectors) is the usual one.
 *    Only out is written, and it holds what KPM_IMPORT_TRACE's record holds. Its plane is the face of the brush the box
 *    stopped at, or, where the box meets an edge or a corner of it, the plane that separates them there, with the
 *    brush's extent along the plane's normal as dist; its surface flags are those of the brush side that entered last.
 *    The sweep never gives more contact than the box trace's planes would give that box; identity axes are not
 *    promised to answer as kp_trace does. A start equal to the end is a position test. The mask is the module's to pick
 *    (from pm_type for the dead, as the engine's movement does); kp_trace's is the game's, and the client's kp_trace
 *    uses MASK_PLAYERSOLID. Its entity token follows kp_trace's rule, from the same budget. The engine uses no
 *    trigonometry on the record's values.
 *    The world: on the server, the engine's map, its brush models turned with their entities and the solid entities as
 *    gi.trace collides with them, by gi.trace's rules with the moving player's entity as the pass entity: it, what it
 *    owns and its owner are left out, and a dead body is in the way only when the mask has CONTENTS_DEADMONSTER. The
 *    game library's pm.trace is not asked for these sweeps, though the module's kp_trace calls still go to it; on a
 *    wide level (WidePmove, game/kp_move.h) these sweeps go to the engine's world too, as the client's kp_trace does.
 *    A step that is no player's command clips no entity box, but still the brush models. On the client, the snapshot's
 *    entities as its kp_trace sees them: its own player and every dead body left out, so a mask with
 *    CONTENTS_DEADMONSTER makes the server's answer differ from the prediction's.
 *    Growth: a new ability is a new import. An engine without an import refuses a module that imports it: as a server
 *    it does not run the module, as a client it does not predict with it. Over KPNP a client whose engine answers the
 *    call lists the import's gate in its HELLO, and a server whose module imports the call closes, at HELLO, a remote
 *    client that did not list it (reason 3, the gate named in the text); the client does not check the gate. A change
 *    to this record that a module can observe takes a new draft gate.
 *  - KPM_IMPORT_TRACE_SPHERE: the engine sweeps a sphere through the world. The module fills the kpm_trace_sphere_t at
 *    offset in its memory (length is sizeof (kpm_trace_sphere_t)): where the sphere's centre goes from and to, its
 *    radius and the contents that stop it. These are checked in this order, each trapping the call before the world is
 *    asked ("within" includes the limit): a step is running; the step has a world for these sweeps; the pair names a
 *    record inside the memory and length is its size; the step's KPM_MAX_TOKENS entity tokens are not used up; start
 *    and end are numbers within KPM_MAX_COORD of 0; the radius is a number from 0 to KPM_MAX_EXTENT. A radius of 0 is a
 *    point. Only out is written, and it holds what KPM_IMPORT_TRACE's record holds, its end point the centre's. Its
 *    plane is the face of the brush the sphere stopped at, or, where the sphere meets an edge or a corner of it, the
 *    plane that touches the sphere there, with the brush's extent along the plane's normal as dist. The sweep stops
 *    KPM_TRACE_STOP (1/32 of a unit) short of what it meets, as every trace here does, so the point of the brush it met
 *    is endpos - (radius + KPM_TRACE_STOP) * normal; a sweep that starts nearer than that to a surface and moves toward
 *    it stops at once (fraction 0), and that point then lies up to KPM_TRACE_STOP inside the surface. The sphere's own
 *    point nearest the surface is endpos - radius * normal. Its surface flags follow KPM_IMPORT_TRACE_ORIENTED's rule.
 *    The sweep never gives more contact than the brush's planes moved out by the radius, and is exact where the engine
 *    finds the brush's corners (all but a few malformed brushes). A start equal to the end is a position test. The mask
 *    is the module's to pick, its entity token follows kp_trace's rule from the same budget, and its world, its growth
 *    and its refusal are KPM_IMPORT_TRACE_ORIENTED's. Advice, not checked: a sphere is a ball, so a wheel's radius is
 *    no larger than the clearance the module keeps beside the wheel.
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
 *    sent). While the client predicts a type with the module it predicts with (cl_predict on, PMF_NO_PREDICTION
 *    clear, not a demo), 2 to 5 included, its chase camera follows the predicted origin and the player's own model is
 *    drawn there, turned to the predicted view's yaw. That is how this client draws it, not something a module or a
 *    server can rely on: a Community Kingpin 1.23 client draws the chase camera from the snapshots.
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
 * Refused at load, with the module: a declaration whose size is neither KPM_DECL_SIZE_1 nor sizeof (kpm_decl_t),
 * num_modes outside 1 to KPM_MAX_MODES, a mode outside the two ranges or declared twice, num_values outside 0 to
 * KPM_NUM_VALUES, a negative count or more than KPM_MAX_STATE words, or a record or declaration that does not lie
 * inside the memory, or a record that overlaps the kpm_io_t; then the presentation, below. A step's io.out.s.pm_type
 * may be 0 to 9 or one of the declared modes (0 to 9 for a module without a declaration).
 * Advice, not checked: a module that integrates over a command's msec takes equal substeps of at most 16 ms (at most
 * 16 a command), which keeps it stable at any msec.
 *
 * The presentation (KP_DRAFT_MOVE_PRESENT_1). A declaration of sizeof (kpm_decl_t) bytes adds, after state_offset,
 * what the client needs to present its own player. The server checks it at load and uses none of it; none of it
 * changes a step.
 *  - Local words: local_floats float words, then local_ints integer words, at local_offset in the module's memory. A
 *    step writes them for the engine alone. After a step that succeeds the engine copies them out; after a refused step
 *    there are none. They are never sent and are not part of the state record: a value that must reach a demo or a
 *    spectator goes in the record as well.
 *  - The presentation table (present): one kpm_present_t for each mode the client presents, in the memory's first
 *    image.
 * A declaration of KPM_DECL_SIZE_1 bytes (Community Kingpin 1.23's, which ends at state_offset) has neither. A 1.23
 * engine refuses a longer one, so a module that must also run there declares KPM_DECL_SIZE_1 bytes.
 *
 * Tables. Every table (the presentation's entries, a camera, effects, layers, a curve's points, sound names) is named
 * by a kpm_span_t: where it lies in the memory's first image (a multiple of 4), how many entries it has, and the size
 * of one entry, which is sizeof the entry in this header. A table with no entries may lie anywhere. The engine reads
 * each table where it lies and puts no limit of its own on a count. Two spans may name the same bytes; the sizes of all
 * the tables a declaration names, added up (a table named twice counts twice), are at most the memory's size.
 *
 * Signals. A kpm_signal_t names a number the client reads each frame:
 *  - KPM_SIGNAL_LOCAL, KPM_SIGNAL_LOCAL_INT: a float or an integer local word (index counts the words of that kind);
 *  - KPM_SIGNAL_RECORD, KPM_SIGNAL_RECORD_INT: a float or an integer word of the predicted state record;
 *  - KPM_SIGNAL_SPEED: the predicted speed, units a second: index 0 the horizontal speed, 1 the speed in all three
 *    axes;
 *  - KPM_SIGNAL_ANGLE: vehicle_vec[index] of the last predicted step, degrees.
 * Words are the last predicted step's, and are read only while that step's movement type is the frame's. An integer
 * word reads as its number. When a signal cannot be read or is not finite, what reads it is off for that frame: the
 * added field of view, or the camera's course, look-ahead or shake. When it is the camera's distance, height or a rate,
 * the whole camera is off and the engine's own chase camera draws. When it is an effect's or a layer's, that effect or
 * layer is off.
 *
 * Curves. A kpm_curve_t turns a signal into a value through its points (kpm_point_t), whose x never falls. Below the
 * first x the value is the first y; above the last x, the last y; between two points, on the straight line between
 * them. Where two points share an x, the later one's y holds from that x. A curve of fewer than two points reads no
 * signal, and its input is KPM_SIGNAL_NONE: with no points the curve is unused (each field says what that means), and
 * with one point its value is always that point's y.
 *
 * A presentation entry (kpm_present_t) applies to one declared mode, to the client's own player only, and only while
 * the client predicts that mode with the module: cl_predict on, the module selected for the level, PMF_NO_PREDICTION
 * clear, not a demo.
 *  - view: KPM_VIEW_ROLL rolls the first-person view by vehicle_vec[2] (degrees, right side down), and KPM_VIEW_PITCH
 *    pitches it by vehicle_vec[0] (degrees, nose down). The eye turns with them about the player's origin, and in the
 *    chase camera the player's own model tilts the same way. KPM_VIEW_HEADING turns the chase camera and the player's
 *    own model to vehicle_vec[1] (a yaw in degrees, anticlockwise seen from above, 0 along +x) instead of the view's
 *    yaw. Each flag is refused on a mode of the engine's (0 to 9), which keeps the engine's own view.
 *  - fov: degrees added to the field of view, in any view. No points: none. The client keeps the sum within what its
 *    renderer draws.
 *  - camera: at most one kpm_camera_t, the mode's chase camera while the game sets PMF_CHASECAM. With none, the
 *    engine's own chase camera (cam_dist, cam_zofs, cam_speed) follows the predicted origin.
 *  - effects: kpm_effect_t, each emitted at a point of the player's body.
 *  - layers: kpm_layer_t, each a looped sound.
 * The player's cam_motion scales the camera's roll, look-ahead and shake, and the added field of view.
 *
 * The camera (kpm_camera_t). Its pivot is the predicted view origin. Its yaw follows, at rotation_rate, a direction
 * that course turns from the heading toward the direction of travel (the horizontal velocity's). With course 0 the yaw
 * follows the heading. With course 1 it follows the direction of travel while the two are close; the turn is scaled by
 * the cosine of the angle between them, down to none at a right angle and beyond, so a vehicle that slides sideways or
 * reverses keeps the camera on its heading. At rest there is no direction of travel and the yaw follows the heading.
 * course is a curve so that the turn can come in with speed (a curve over KPM_SIGNAL_SPEED). The eye sits distance
 * behind and height above the pivot, and a critically damped spring moves it there at position_rate. The camera looks
 * at a point ahead of the pivot along its yaw and the view's pitch. It rolls by roll times vehicle_vec[2], adds
 * look_ahead degrees to its yaw (a curve over the vehicle's yaw rate makes it look into a turn), and shakes the eye up
 * to shake units on each axis about shake_hz times a second. A trace from the pivot keeps the eye out of the map's
 * walls. The motion is the same at any frame rate.
 *   The aim: with aim_rate above 0, while the player aims (the look moves, or attack is held) the yaw follows the
 *   view's yaw at aim_rate instead. After recenter_wait seconds without aiming it follows its own direction again, at
 *   rotation_rate. The player's cam_aim can switch the aim off, or keep the camera on the aim all the time (its
 *   default). An aim is refused on modes 2 to 5 (whose view the client turns itself) and 7 to 9 (the dead and the
 *   frozen).
 *
 * Effects (kpm_effect_t). Each is emitted at point: forward, left and up of the body, which turns with the heading and
 * with the view flags' pitch and roll. It emits rate times a second while bit gate_bit of the integer signal gate is
 * set; with no gate (KPM_SIGNAL_NONE), always. KPM_EFFECT_SMOKE is a puff of smoke that rises and fades;
 * KPM_EFFECT_DUST a puff of dust that falls back and fades. Nothing about an emission is random: the puffs follow a
 * fixed sequence. What is left of an emission at the end of a frame counts in the next while the effect goes on
 * emitting, and a frame emits at most as many puffs as the client has particles.
 *
 * Layers (kpm_layer_t). Each plays one sound looped, not placed in the world:
 *  - KPM_SOUND_ENTITY: the player entity's own loop sound, which the game sets. While the frame's entry has such a
 *    layer, the client does not also play that sound as the entity's loop, whether the layer is heard or not;
 *  - KPM_SOUND_VALUE: the sound whose index the game set in movement value value;
 *  - KPM_SOUND_NAMES: one of names, chosen by the integer signal pick: 0 is the first name, and so is no pick
 *    (KPM_SIGNAL_NONE). A pick outside the list is silent for that frame. A name is a sound as the game registers it
 *    (gi.soundindex's name). The client only compares it with the level's sound table: it never opens a file by it
 *    and never sends it.
 * Its volume is volume times gain (two curves, so that it can follow two signals; no points: 1), held to 1, and it
 * plays at pitch times its recorded rate (no points: 1), which the client holds to what its mixer plays. lowpass is a
 * low-pass cut-off in hertz (no points: none), which the client holds to what its filter plays. A client without a
 * filter for each voice plays the layer unfiltered, and where another cut-off also applies the lower one wins. The
 * client may play fewer layers at once than an entry has; it leaves out the quietest. A layer's place in its loop
 * moves on at its pitch (as held to the mixer's) also while the layer is silent or left out, so a layer heard again is
 * in step with the others. The place does not move in a frame the layer is off or has no sound. A change of pitch or
 * volume is heard after the sound device's mix-ahead (s_mixahead). A sound the level did not register is silent. How
 * a layer's change of sound is heard is the client's, not this interface's (this one cross-fades).
 *
 * Refused at load, with the module, at the first check that fails; the engine's log names its KPM_PRESENT_* status (the
 * list below). The order is: the local words, the presentation table, then each entry in turn: its mode, its view, its
 * fov, its camera's span, the camera's fields in the order of kpm_camera_t, the camera's aim against the mode, its
 * effects' span, each effect's fields in the order of kpm_effect_t, its layers' span, and each layer's fields in the
 * order of kpm_layer_t. A number "within" a limit may equal it.
 *
 * KP_DRAFT_MOVE_PRESENT_1 is one contract: the declaration of sizeof (kpm_decl_t) bytes and every table, entry size,
 * flag, status and range below. Until a release carries it, it is edited in place, and every entry size is this
 * header's. After a release, a change takes a new gate name and only adds: fields at the end of an entry, numbers at
 * the end of a list. An engine then takes every entry size a release has carried, and reads a field an entry is too
 * short to hold as 0. A server whose module declares more than KPM_DECL_SIZE_1 bytes closes, at its HELLO and with KPNP
 * close reason 3 (a needed extension is not active), any remote client on which KP_DRAFT_MOVE_PRESENT_1 is not active.
 *
 * This is version 1 of the interface, a draft, carried under the KPNP draft gate KP_DRAFT_MOVECODE_1. Community Kingpin
 * 1.23 released it as a draft; a module built for 1.23 runs as it did. A change that a module or the other side can
 * observe is announced by a new draft gate: for the base interface (a record every module uses, its layout or meaning)
 * a new number of the base gate (KP_DRAFT_MOVECODE_2); for an addition that only the modules using it observe, a gate
 * of the addition's own, so that the base gate keeps its meaning and an older engine is told apart without renaming
 * the whole interface: KP_DRAFT_MOVE_MODES_1 for the declaration, KP_DRAFT_MOVE_ORIENTED_1 for
 * KPM_IMPORT_TRACE_ORIENTED and its record, KP_DRAFT_MOVE_SPHERE_1 for KPM_IMPORT_TRACE_SPHERE and its record,
 * KP_DRAFT_MOVE_PRESENT_1 for a declaration longer than KPM_DECL_SIZE_1. A module that uses none of them runs on any
 * engine that has KP_DRAFT_MOVECODE_1. While the interface is a draft, a new ability comes as a new host call (an
 * engine without it refuses the module at load) or at the end of the declaration (the declaration's size says which
 * additions it has). The server enforces these gates: at its HELLO it closes a remote client that lacks a gate its
 * module needs. A client does not check that they are active; it plays what its server sends.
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
#define KPM_TRACE_STOP		0.03125f	// a trace stops this far short of what it meets
#define KPM_MAX_COORD		268435456	// a coordinate given to a host call (a trace's start and end, a point), at most, from 0, in
										// units: the 32-bit range of eighths (2^31 / 8), whatever the level
#define KPM_MIN_CALL_DEPTH	256			// calls among the module's own functions (of up to 32 locals each) that always fit
#define KPM_MODE_FIRST		16			// a module's own movement types (pm_type): KPM_MODE_FIRST to KPM_MODE_LAST
#define KPM_MODE_LAST		255
#define KPM_MAX_MODES		16			// the movement types one module declares, at most
#define KPM_MAX_STATE		64			// a state record's words, floats and integers together, at most
#define KPM_AXIS_TOLERANCE	(1.0f / 4096)	// how far an oriented trace's axes may be from unit length and right angles
#define KPM_DECL_SIZE_1		88			// a declaration without the presentation, as Community Kingpin 1.23 has it
#define KPM_MAX_SOUND_NAME	64			// a sound name's bytes, its ending 0 included (MAX_QPATH, the protocol's)

// where a signal comes from (kpm_signal_t.source)
#define KPM_SIGNAL_NONE			0		// no signal
#define KPM_SIGNAL_LOCAL		1		// a local float word: index 0 to local_floats - 1
#define KPM_SIGNAL_LOCAL_INT	2		// a local integer word: index 0 to local_ints - 1
#define KPM_SIGNAL_RECORD		3		// a float word of the predicted record: index 0 to state_floats - 1
#define KPM_SIGNAL_RECORD_INT	4		// an integer word of the predicted record: index 0 to state_ints - 1
#define KPM_SIGNAL_SPEED		5		// the predicted speed, units a second: index 0 horizontal, 1 in all axes
#define KPM_SIGNAL_ANGLE		6		// the last predicted step's vehicle_vec[index], degrees: index 0 to 2

// how a mode's view and the player's own model turn with vehicle_vec (kpm_present_t.view); each refused on a mode of
// the engine's
#define KPM_VIEW_ROLL			1		// the view, and the player's model in the chase camera, roll by vehicle_vec[2]
#define KPM_VIEW_PITCH			2		// the view, and the player's model in the chase camera, pitch by vehicle_vec[0]
#define KPM_VIEW_HEADING		4		// the chase camera and the player's model face vehicle_vec[1]
#define KPM_VIEW_ALL			(KPM_VIEW_ROLL | KPM_VIEW_PITCH | KPM_VIEW_HEADING)

// what an effect emits (kpm_effect_t.effect)
#define KPM_EFFECT_SMOKE		1		// a puff of smoke
#define KPM_EFFECT_DUST			2		// a puff of dust

// where a layer's sound comes from (kpm_layer_t.sound)
#define KPM_SOUND_ENTITY		1		// the player entity's own loop sound
#define KPM_SOUND_VALUE			2		// the sound index in a movement value
#define KPM_SOUND_NAMES			3		// one of the layer's names, picked by a signal

// why the engine refuses a module's presentation at load (its log names the status); a status added later takes the
// next number
#define KPM_PRESENT_OK			0
#define KPM_PRESENT_BAD_LOCAL	1		// local words: a negative count, or not inside the memory
#define KPM_PRESENT_BAD_TABLE	2		// a span: a negative count, an offset not a multiple of 4, an entry size not this
										// header's, not inside the memory, more than one camera, more entries than declared
										// modes, or the tables together larger than the memory
#define KPM_PRESENT_BAD_MODE	3		// an entry's mode is not declared, or is in an earlier entry
#define KPM_PRESENT_BAD_VIEW	4		// a view bit not in KPM_VIEW_ALL, or one on a mode of the engine's
#define KPM_PRESENT_BAD_SIGNAL	5		// an unknown source, an index outside its source, or a source that is not an
										// integer word where one is needed (an effect's gate, a layer's pick)
#define KPM_PRESENT_BAD_CURVE	6		// a point not finite, an x that falls, a y outside the field's range, an input
										// with fewer than two points or none with two or more, or no points where the
										// field needs some
#define KPM_PRESENT_BAD_NUMBER	7		// a number field not finite, or outside its range
#define KPM_PRESENT_NOT_ZERO	8		// a field the entry does not use is not 0 (all bits 0)
#define KPM_PRESENT_BAD_EFFECT	9		// an unknown effect, or a gate_bit outside 0 to 31 (0 without a gate)
#define KPM_PRESENT_BAD_SOUND	10		// an unknown sound source, a value outside 0 to num_values - 1, no names with
										// KPM_SOUND_NAMES, or a name that is empty, not ended by 0 within
										// KPM_MAX_SOUND_NAME bytes, has a byte outside 33 to 126 before its end or one
										// that is not 0 after it
#define KPM_PRESENT_BAD_AIM		11		// the aim (aim_rate above 0) on a mode of 2 to 5 or 7 to 9

// the names the module imports from and exports
#define KPM_IMPORT_MODULE			"env"
#define KPM_IMPORT_TRACE			"kp_trace"
#define KPM_IMPORT_POINTCONTENTS	"kp_pointcontents"
#define KPM_IMPORT_TRACE_ORIENTED	"kp_trace_oriented"
#define KPM_IMPORT_TRACE_SPHERE		"kp_trace_sphere"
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
	float		mins[3], maxs[3];	// the bounding box; -KPM_MAX_EXTENT to KPM_MAX_EXTENT. The upright box other
									// entities and the stuck watch see: a module that traces an oriented body keeps
									// this box inside that body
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

// one oriented trace (KPM_IMPORT_TRACE_ORIENTED): what the module asks, and the engine's answer
typedef struct
{
	float		start[3], end[3];	// where the box's origin goes from and to; each within KPM_MAX_COORD of 0
	float		mins[3], maxs[3];	// the box about its origin along axis[0..2]; each within KPM_MAX_EXTENT of 0, each
									// min not above its max
	float		axis[3][3];			// the box's axes in the world: components within 2 of 0; unit length and at right
									// angles within KPM_AXIS_TOLERANCE; no names, no handedness
	int32_t		mask;				// CONTENTS_* bits that stop it (any set)
	kpm_trace_t	out;				// written by the engine, and nothing else of the record
} kpm_trace_oriented_t;

// one sphere trace (KPM_IMPORT_TRACE_SPHERE): what the module asks, and the engine's answer
typedef struct
{
	float		start[3], end[3];	// where the sphere's centre goes from and to; each within KPM_MAX_COORD of 0
	float		radius;				// 0 to KPM_MAX_EXTENT; 0 is a point
	int32_t		mask;				// CONTENTS_* bits that stop it (any set)
	kpm_trace_t	out;				// written by the engine, and nothing else of the record
} kpm_trace_sphere_t;

// the record the module keeps at KPM_EXPORT_IO_OFFSET
typedef struct
{
	kpm_in_t	in;
	kpm_out_t	out;
} kpm_io_t;

// a table in the memory's first image
typedef struct
{
	int32_t		offset;			// where it lies, a multiple of 4 (any when count is 0)
	int32_t		count;			// how many entries: 0 or more
	int32_t		size;			// one entry's bytes: sizeof the entry in this header (any when count is 0)
} kpm_span_t;

// a number the client reads each frame
typedef struct
{
	int32_t		source;			// KPM_SIGNAL_*
	int32_t		index;			// which word or component of the source; 0 for KPM_SIGNAL_NONE
} kpm_signal_t;

// one point of a curve
typedef struct
{
	float		x, y;			// both finite
} kpm_point_t;

// a value that follows a signal through points
typedef struct
{
	kpm_signal_t	input;		// the signal read as x; KPM_SIGNAL_NONE for a curve of 0 or 1 points
	kpm_span_t		points;		// kpm_point_t, x never falling
} kpm_curve_t;

// a mode's chase camera (kpm_present_t.camera)
typedef struct
{
	kpm_curve_t	distance;		// behind the pivot, units: 0 to KPM_MAX_COORD; needs points
	kpm_curve_t	height;			// above the pivot, units: within KPM_MAX_COORD of 0; needs points
	kpm_curve_t	rotation_rate;	// how fast the yaw follows its direction, per second: above 0; needs points
	kpm_curve_t	position_rate;	// how fast the eye's spring settles, per second: above 0; needs points
	kpm_curve_t	course;			// 0 (the heading) to 1 (the direction of travel): where the yaw turns to; no points: 0
	kpm_curve_t	look_ahead;		// degrees added to the yaw, anticlockwise: within 180 of 0; no points: none
	kpm_curve_t	shake;			// units the eye shakes on each axis: 0 to KPM_MAX_EXTENT; no points: none
	float		roll;			// 0 to 1: the share of vehicle_vec[2] the camera rolls by
	float		shake_hz;		// about how many times a second the eye shakes: above 0 with a shake; else 0
	float		aim_rate;		// how fast it turns to the aim, per second: 0 (never) or above
	float		recenter_wait;	// seconds without aiming before it turns back: above 0 with an aim_rate; else 0
} kpm_camera_t;

// an effect emitted at a point of the body (kpm_present_t.effects)
typedef struct
{
	int32_t		effect;			// KPM_EFFECT_*
	float		point[3];		// forward, left and up from the origin, units: each within KPM_MAX_EXTENT of 0
	kpm_signal_t	gate;		// an integer word, or KPM_SIGNAL_NONE: always
	int32_t		gate_bit;		// 0 to 31: the bit of gate that must be set; 0 without a gate
	kpm_curve_t	rate;			// emissions a second: from 0; needs points
} kpm_effect_t;

// one name of a layer's sound list: a sound as the game registers it (gi.soundindex's name), in bytes 33 to 126, then
// 0 to the end
typedef struct
{
	char		name[KPM_MAX_SOUND_NAME];
} kpm_sound_t;

// a looped sound (kpm_present_t.layers)
typedef struct
{
	int32_t		sound;			// KPM_SOUND_*
	int32_t		value;			// KPM_SOUND_VALUE: the movement value, 0 to num_values - 1; else 0
	kpm_curve_t	volume;			// from 0; no points: 1
	kpm_curve_t	gain;			// from 0, times the volume, for a second signal; no points: 1
	kpm_curve_t	pitch;			// the rate it plays at, 1 as recorded: above 0; no points: 1
	kpm_curve_t	lowpass;		// a low-pass cut-off, hertz: above 0; no points: no filter
	kpm_span_t	names;			// KPM_SOUND_NAMES: kpm_sound_t, at least one; else none
	kpm_signal_t	pick;		// KPM_SOUND_NAMES: an integer word, the name (from 0); KPM_SIGNAL_NONE: the first
} kpm_layer_t;

// how the client presents its own player in one declared mode (kpm_decl_t.present)
typedef struct
{
	int32_t		mode;			// one of the declaration's modes, each in one entry at most
	int32_t		view;			// KPM_VIEW_* bits
	kpm_curve_t	fov;			// degrees added to the field of view, any view: within 180 of 0; no points: none
	kpm_span_t	camera;			// 0 or 1 kpm_camera_t
	kpm_span_t	effects;		// kpm_effect_t
	kpm_span_t	layers;			// kpm_layer_t
} kpm_present_t;

// what a module declares, at KPM_EXPORT_DECL_OFFSET in its first memory image
typedef struct
{
	int32_t		size;					// KPM_DECL_SIZE_1, or sizeof (kpm_decl_t) in this header
	int32_t		num_modes;				// 1 to KPM_MAX_MODES
	int32_t		modes[KPM_MAX_MODES];	// the first num_modes: PM_NORMAL to PM_FREEZE, or KPM_MODE_FIRST to KPM_MODE_LAST
	int32_t		num_values;				// 0 to KPM_NUM_VALUES: the movement values the module reads
	int32_t		state_floats;			// the state record's first words: floats, each finite after every step
	int32_t		state_ints;				// the words after them: any 32-bit value; floats and integers at most KPM_MAX_STATE
	int32_t		state_offset;			// where in the memory the module keeps its state record (any when it has no words)
	// the rest only in a declaration of sizeof (kpm_decl_t) bytes
	int32_t		local_offset;			// where in the memory a step leaves its local words (any when it has none)
	int32_t		local_floats;			// the local words: local_floats float words, then local_ints integer words
	int32_t		local_ints;
	kpm_span_t	present;				// kpm_present_t, at most one for each declared mode
} kpm_decl_t;

_Static_assert (sizeof (kpm_state_t) == 56, "kpm_state_t is 56 bytes");
_Static_assert (sizeof (kpm_cmd_t) == 40, "kpm_cmd_t is 40 bytes");
_Static_assert (sizeof (kpm_in_t) == 172, "kpm_in_t is 172 bytes");
_Static_assert (sizeof (kpm_out_t) == 260, "kpm_out_t is 260 bytes");
_Static_assert (sizeof (kpm_trace_t) == 60, "kpm_trace_t is 60 bytes");
_Static_assert (sizeof (kpm_trace_oriented_t) == 148, "kpm_trace_oriented_t is 148 bytes");
_Static_assert (offsetof (kpm_trace_oriented_t, out) == 88, "kpm_trace_oriented_t's answer starts at 88");
_Static_assert (sizeof (kpm_trace_sphere_t) == 92, "kpm_trace_sphere_t is 92 bytes");
_Static_assert (offsetof (kpm_trace_sphere_t, out) == 32, "kpm_trace_sphere_t's answer starts at 32");
_Static_assert (sizeof (kpm_io_t) == 432, "kpm_io_t is 432 bytes");
_Static_assert (sizeof (kpm_span_t) == 12, "kpm_span_t is 12 bytes");
_Static_assert (sizeof (kpm_signal_t) == 8, "kpm_signal_t is 8 bytes");
_Static_assert (sizeof (kpm_point_t) == 8, "kpm_point_t is 8 bytes");
_Static_assert (sizeof (kpm_curve_t) == 20, "kpm_curve_t is 20 bytes");
_Static_assert (sizeof (kpm_camera_t) == 156, "kpm_camera_t is 156 bytes");
_Static_assert (sizeof (kpm_effect_t) == 48, "kpm_effect_t is 48 bytes");
_Static_assert (sizeof (kpm_sound_t) == KPM_MAX_SOUND_NAME, "kpm_sound_t is one name");
_Static_assert (sizeof (kpm_layer_t) == 108, "kpm_layer_t is 108 bytes");
_Static_assert (sizeof (kpm_present_t) == 64, "kpm_present_t is 64 bytes");
_Static_assert (sizeof (kpm_decl_t) == 112, "kpm_decl_t is 112 bytes");
_Static_assert (KPM_DECL_SIZE_1 == offsetof (kpm_decl_t, local_offset),
	"a 1.23 declaration ends where the local words begin");

#endif
