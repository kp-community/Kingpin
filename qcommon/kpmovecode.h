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
 * only; an engine may refuse anything later. On a level the game declared wide (game/kp_move_wide.h) the player's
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
 *    kpm_otrace_t at offset in its memory (length is sizeof (kpm_otrace_t)): where the box's origin goes from and to,
 *    the box about its origin along its axes, the axes in the world and the contents that stop it. These are checked in
 *    this order, each trapping the call before the world is asked ("within" includes the limit): a step is running;
 *    the step has a world for these sweeps; the pair names a record inside the memory and length is its size; the
 *    step's KPM_MAX_TOKENS entity tokens are not used up; start and end are numbers within KPM_MAX_COORD of 0; mins and
 *    maxs are numbers within KPM_MAX_EXTENT of 0, each min not above its max; each component of the axes is a number
 *    within 2 of 0, each axis is of unit length (its dot product with itself within KPM_AXIS_TOLERANCE of 1) and each
 *    pair is at right angles (their dot product within KPM_AXIS_TOLERANCE of 0). The axes have no names and their
 *    handedness is not checked: the box is mins to maxs along axis[0], axis[1] and axis[2]. Advice, not checked: a
 *    right-handed set (forward, left and up, from the module's own vectors) is the usual one.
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
 *    wide level (game/kp_move_wide.h) these sweeps go to the engine's world too, as the client's kp_trace does. A step
 *    that is no player's command clips no entity box, but still the brush models. On the client, the snapshot's
 *    entities as its kp_trace sees them: its own player and every dead body left out, so a mask with
 *    CONTENTS_DEADMONSTER makes the server's answer differ from the prediction's.
 *    Growth: a new ability is a new import. An engine without an import refuses a module that imports it: as a server
 *    it does not run the module, as a client it does not predict with it; over KPNP a server that has the import's gate
 *    closes such a client at its HELLO first. A change to this record that a module can observe takes a new draft gate.
 *  - KPM_IMPORT_TRACE_SPHERE: the engine sweeps a sphere through the world. The module fills the kpm_strace_t at offset
 *    in its memory (length is sizeof (kpm_strace_t)): where the sphere's centre goes from and to, its radius and the
 *    contents that stop it. These are checked in this order, each trapping the call before the world is asked ("within"
 *    includes the limit): a step is running; the step has a world for these sweeps; the pair names a record inside the
 *    memory and length is its size; the step's KPM_MAX_TOKENS entity tokens are not used up; start and end are numbers
 *    within KPM_MAX_COORD of 0; the radius is a number from 0 to KPM_MAX_EXTENT. A radius of 0 is a point. Only out is
 *    written, and it holds what KPM_IMPORT_TRACE's record holds, its end point the centre's. Its plane is the face of
 *    the brush the sphere stopped at, or, where the sphere meets an edge or a corner of it, the plane that touches the
 *    sphere there, with the brush's extent along the plane's normal as dist. The sweep stops KPM_TRACE_STOP (1/32 of a
 *    unit) short of what it meets, as every trace here does, so the point of the brush it met is endpos - (radius +
 *    KPM_TRACE_STOP) * normal; a sweep that starts nearer than that to a surface and moves toward it stops at once
 *    (fraction 0), and that point then lies up to KPM_TRACE_STOP inside the surface. The sphere's own point nearest the
 *    surface is endpos - radius * normal. Its surface flags follow KPM_IMPORT_TRACE_ORIENTED's rule. The sweep never
 *    gives more contact than the brush's planes moved out by the radius, and is exact where the engine finds the
 *    brush's corners (all but a few malformed brushes). A start equal to the end is a position test. The mask is the
 *    module's to pick, its entity token follows kp_trace's rule from the same budget, and its world, its growth and its
 *    refusal are KPM_IMPORT_TRACE_ORIENTED's. Advice, not checked: a sphere is a ball, so a wheel's radius is no larger
 *    than the clearance the module keeps beside the wheel.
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
 * io.in.values are the player's movement values, which the game library gives the module (KP_DRAFT_MOVE_VALUES_1,
 * game/kp_move_values.h): the library sets them on events and on changes of state (a pickup, fuel running out), every
 * step of that player reads them, on the server and in the client's prediction alike, and the module changes them by
 * no means. A step that is no player's command (the game moves a bot or a monster) reads zeros.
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
 *    may set it at events (KP_DRAFT_MOVE_STATE_1, game/kp_move_state.h).
 *    Each player's record goes to that player's client with each snapshot (over KPNP, the player's state fields), and
 *    the client's prediction runs its commands from it, each step's record the next one's.
 *  - view rules (view[i] and heading_word[i], for modes[i]): how the client draws its own player's view while a step of
 *    that mode is the module's and is predicted (cl_predict on, the level's module selected, PMF_NO_PREDICTION clear,
 *    not a demo). KPM_VIEW_ROLL rolls the first-person view by the last predicted step's vehicle_vec[2], in degrees,
 *    positive the right side down; KPM_VIEW_PITCH pitches it by vehicle_vec[0], in degrees, positive the nose down (as
 *    a view's pitch: down); with either, the eye turns with them about the player's origin, as on the engine's
 *    vehicles. KPM_VIEW_CHASE_HEADING makes the chase camera (PMF_CHASECAM, which the game sets in pm_flags and a step
 *    keeps) look along a heading instead of the view's yaw: the predicted record's float word heading_word[i], in
 *    radians, as a yaw (anticlockwise seen from above, 0 along +x: SHORT2ANGLE's yaw times pi / 180), with the view's
 *    pitch; the player's own model is turned to it too. Whatever its rules, a predicted mode's chase camera follows the
 *    predicted origin, and the player's model is drawn there. A mode with no rules (0) is drawn by the rules of its
 *    number. The view rules are the client's alone: the server reads none of them.
 *  - local words (local_offset, local_floats, local_ints): a region of local_floats float words, then local_ints integer
 *    words, at most KPM_MAX_LOCAL together, at local_offset in its memory, which a step writes for the engine alone.
 *    After a step that succeeds the engine copies the region out (words the step did not write are the first image's);
 *    after a refused step there are none. They are never sent, never part of the state record and never seen by another
 *    player: the client's presentation of its own player reads them (below), and both sides log them as telemetry. A
 *    module that wants a signal to reach anyone else (a demo, a spectator) keeps it in its record too. A float word of
 *    the region is one of 0 to local_floats - 1, an integer word one of local_floats to local_floats + local_ints - 1.
 *  - presentation (present_offset, present_count, present_size): a table of present_count entries (kpm_present_t), each
 *    present_size bytes (sizeof (kpm_present_t) in the header the module was built with), at present_offset in the
 *    memory's first image (initialised data, read once at load, as the declaration). Each entry names one of the declared
 *    modes, and a mode is in one entry at most. It is the client's alone: the server reads none of it and it never
 *    changes a step. It applies only to the client's own player, while a step of that mode is the module's and is
 *    predicted (as the view rules), and its flags (KPM_PRESENT_*) say which effects are on; every field that no set flag
 *    uses is 0 (all bits 0: a float -0.0 is not). A pair (speed[], distance[] and the others) is its first value at
 *    speed[0] and below, its second at speed[1] and above, and in proportion between them; equal speeds step from one to
 *    the other at speed[0].
 *    - KPM_PRESENT_CAMERA: the mode's chase camera (PMF_CHASECAM) is the module's, from these numbers: speed[] (where
 *      the pairs apply, units a second: 0 <= speed[0] <= speed[1] <= KPM_PRESENT_MAX_SPEED), distance[] (behind the
 *      eye, units, 0 to KPM_PRESENT_MAX_DISTANCE), height[] (above it, within KPM_PRESENT_MAX_DISTANCE of 0), follow[]
 *      (the rate its direction follows, per second, above 0 and at most KPM_PRESENT_MAX_RATE), spring[] (the rate of
 *      its critically damped position, the same range), course (how much of the velocity's direction it turns to, 0 to
 *      1) and roll (the share of vehicle_vec[2] it rolls by, 0 to 1). The player's cam_dist and cam_zofs move it by
 *      their difference from their defaults (45 and 30), added to both ends of distance[] and height[]: a distance
 *      stops at 16 (or at the module's own, when that is less) and at KPM_PRESENT_MAX_DISTANCE, a height within
 *      KPM_PRESENT_MAX_DISTANCE of 0. cam_speed is not used.
 *    - KPM_PRESENT_FOV (any view): the field of view widens by fov[] (degrees, 0 to KPM_PRESENT_MAX_FOV), a pair over
 *      speed[] (as KPM_PRESENT_CAMERA's speed[], which this flag uses too).
 *    - KPM_PRESENT_FOV_WORD (any view): the field of view widens by the float word fov_word (degrees, within
 *      KPM_PRESENT_MAX_FOV of 0).
 *    - KPM_PRESENT_SHAKE (with KPM_PRESENT_CAMERA): the camera's eye shakes at about shake_hz (above 0, at most
 *      KPM_PRESENT_MAX_SHAKE_HZ) by up to the float word shake_word (units, 0 to KPM_PRESENT_MAX_SHAKE) along each axis.
 *    - KPM_PRESENT_LOOK (with KPM_PRESENT_CAMERA): the camera looks into a turn by look (degrees at 1 radian a second,
 *      within KPM_PRESENT_MAX_LOOK of 0) times the float word yaw_rate_word (radians a second, anticlockwise seen from
 *      above, within KPM_PRESENT_MAX_TURN of 0), never more than KPM_PRESENT_MAX_LOOK.
 *    - KPM_PRESENT_SMOKE: num_wheels wheels (1 to KPM_MAX_WHEELS) at wheel[i] (forward, left and up from the origin,
 *      units, each within KPM_MAX_EXTENT of 0, turned with the heading and vehicle_vec); a wheel whose bit i is set in the
 *      integer word contact_word smokes while the float word slip_word (0 to 1) is above smoke_slip (0 to 1).
 *    - KPM_PRESENT_VOICE0 << i: voice[i] plays looped. Its sound is KPM_VOICE_ENTITY, the player entity's own loop sound
 *      (which the game sets; it is then not played as the entity's loop too), 1 to num_values: the sound whose index
 *      the game set in movement value sound - 1, or KPM_VOICE_LIST: the sound list's entry that the integer word
 *      sound_word names (from 0; one outside the list silences the voice for the frame). Its float word pitch_word is
 *      the rate it plays at (1 as recorded, KPM_PRESENT_MIN_PITCH to KPM_PRESENT_MAX_PITCH; it is not filtered, so a
 *      higher rate aliases) and its float word volume_word its volume (0 to 1). A change of pitch, volume or sound is
 *      heard the sound device's mix-ahead (s_mixahead) later. A sound the level did not register is silent. How a
 *      change of sound is heard is the client's, not part of this interface: this engine's client cross-fades the two
 *      sounds over a short time (30 ms), starting the new one at the share of its loop the old one had reached, and a
 *      change that comes during a cross-fade waits for it.
 *    - KPM_PRESENT_AIM (with KPM_PRESENT_CAMERA; not in an entry whose mode is 2 to 5, whose view the client turns or
 *      holds itself, nor 7 to 9, the dead and the frozen): while the player aims (the look moves, or attack is held),
 *      the camera turns to the view's yaw at aim_follow (per second, above 0, at most KPM_PRESENT_MAX_RATE), and back to
 *      its course once the player has not aimed for aim_hold seconds (above 0, at most KPM_PRESENT_MAX_AIM_HOLD). The
 *      player's cam_aim can keep the camera on its course or on the aim.
 *    - KPM_PRESENT_STAT (any view): every read of one status-bar stat by the status bar and the layouts (pic, if, num)
 *      takes a picture's image index computed each drawn frame from a float word of the predicted record (after the
 *      last predicted step: it moves with the prediction, not with the snapshots), in place of the server's stat. The
 *      numbers are the game library's, in the KPM_STAT_VALUES movement values from stat_value (0 to
 *      num_values - KPM_STAT_VALUES), each read as a uint32_t. KPM_STAT_SOURCE: the stat (KPM_STAT_INDEX, 8 to
 *      KPM_STAT_MAX_STAT), the record's float word (KPM_STAT_WORD, 0 to state_floats - 1), the levels
 *      (KPM_STAT_LEVELS, 1 to KPM_STAT_MAX_LEVELS) and bits 24-31 (KPM_STAT_RESERVED) 0. KPM_STAT_THRESHOLDS, in
 *      thousandths of the word: the limit (KPM_STAT_LIMIT, 0 for none or 1 to 1000) and the hold (KPM_STAT_HOLD, with
 *      hold * levels below 1000 and, with a limit, below the limit, so that every level can be left). KPM_STAT_IMAGE:
 *      the image index of level 0's picture (an int32_t, 1 or more); the other levels' pictures follow it, then, with
 *      a limit, the limit picture, and the top one (image + levels with a limit, else image + levels - 1) is below the
 *      level's count of images and at most KPM_STAT_MAX_VALUE. All three 0: no stat. The game packs the first two with
 *      KPM_STAT_PACK_SOURCE and KPM_STAT_PACK_THRESHOLDS and sets the image once it has registered the pictures.
 *      The level, in double: w is the word held to 0 to 1; with a limit and w at least limit / 1000, the limit picture
 *      (level = levels); else floor (w * levels), held to levels - 1. A level below the last frame's is taken only once
 *      w is below edge - hold / 1000, edge being the last level's lower edge (last / levels, or limit / 1000 for the
 *      limit picture); otherwise the last level stays. Rising is at once: the limit picture comes exactly at the
 *      limit. There is no last level on the first frame, after any change of the three values, or after a frame that
 *      showed the server's stat. The stat reads image + level. A number outside its range, or a word that is not a
 *      number, shows the server's stat for that frame. A game library that also shows the stat from the server
 *      computes it by the same rule: the two agree on every rise, and falling they may differ by one level within the
 *      hold. Advice, not checked: a game sets PMF_NO_PREDICTION for a player who views another (a chase camera); that
 *      player's stat is then the server's.
 *    A local word that is not a number in its range turns its effect off for that frame. Roll has no word of its own:
 *    it is vehicle_vec[2].
 *  - a sound list (sound_offset, sound_count): sound_count names (kpm_sound_t, at most KPM_MAX_SOUNDS) at sound_offset
 *    in the memory's first image, read where they lie, from which the voices of KPM_VOICE_LIST play. Each is a sound as
 *    the game library registers it (gi.soundindex's name), in printable ASCII without spaces (33 to 126), ended by a 0
 *    within KPM_MAX_SOUND_NAME bytes, every byte after it 0. A name is only compared with the level's sound table, never
 *    opened as a file or sent: one the table does not hold plays nothing. The game library registers the sounds its
 *    module names with the rest of the level's sounds.
 * A declaration shorter than sizeof (kpm_decl_t), of KPM_DECL_SIZE_1 bytes (Community Kingpin 1.23's kpm_decl_t, which
 * ends at state_offset), reads every later field as 0: no view rules (its modes are still predicted in the chase
 * camera), no local words, no presentation, no sound list.
 * Refused at load, with the module, in this order: a declaration whose size is neither KPM_DECL_SIZE_1 nor
 * sizeof (kpm_decl_t), num_modes outside 1 to KPM_MAX_MODES, a mode outside the two ranges or declared twice, num_values
 * outside 0 to KPM_NUM_VALUES, a negative count or more than KPM_MAX_STATE words, or a record or declaration that does
 * not lie inside the memory, or a record that overlaps the kpm_io_t; for each of the first num_modes modes, view rules
 * with a bit that is not a KPM_VIEW_* one, or a heading_word that is not a float word of the record (0 to
 * state_floats - 1) with KPM_VIEW_CHASE_HEADING, or not 0 without it (the entries after the first num_modes are not
 * read); a local region with a negative count, more than KPM_MAX_LOCAL words together, or not inside the memory; a
 * sound list whose sound_count is outside 0 to KPM_MAX_SOUNDS or, when it is above 0, that is not inside the memory, or
 * one of whose names is empty, is not ended within KPM_MAX_SOUND_NAME bytes, has a byte outside 33 to 126 before its
 * end or one that is not 0 after it; a presentation table whose present_count is outside 0 to num_modes, or, when
 * present_count is above 0, whose present_size is not sizeof (kpm_present_t) or that is not inside the memory
 * (present_size is any when present_count is 0); and for each entry: a mode not declared or in an earlier entry, flags
 * that are not KPM_PRESENT_* bits, KPM_PRESENT_SHAKE, KPM_PRESENT_LOOK or KPM_PRESENT_AIM without KPM_PRESENT_CAMERA,
 * KPM_PRESENT_AIM in an entry whose mode is 2 to 5 or 7 to 9, a number of a set flag that is not finite or is outside
 * its range, a word that is not one of its kind in the local region, a voice's sound that is neither KPM_VOICE_LIST nor
 * 0 to num_values, KPM_VOICE_LIST with no sound list, a sound_word that is not an integer word of the local region
 * (with KPM_VOICE_LIST) or not 0 (without), with KPM_PRESENT_STAT a stat_value outside 0 to
 * num_values - KPM_STAT_VALUES (three values are needed), with KPM_PRESENT_SMOKE num_wheels outside 1 to KPM_MAX_WHEELS
 * or a wheel's point not a number within KPM_MAX_EXTENT of 0, or a field that no set flag uses not 0 (all bits 0). A
 * step's io.out.s.pm_type may be 0 to 9 or one of the declared modes (0 to 9 for a module without a declaration).
 * Advice, not checked: a module that integrates over a command's msec integrates at a fixed step (8 ms, say) and keeps
 * the command time left over in an integer word of its record (the carry): a command adds its msec and runs every whole
 * step the carry then holds, so the module handles the same at any command rate. To be drawn smoothly it writes
 * s.origin between its last two steps' positions by carry / step (both kept in the record), never past the last, which
 * its traces found clear, and only where a trace of the box it reports reaches from the last (between two clear
 * positions a box can still meet an edge), and keeps the exact position in the record: one step of drawn latency.
 * Advice, not checked: the view's angles a step writes (out.viewangles, and delta_angles so that the player's next
 * command starts from them) are the aim the game library shoots along. A module that limits the aim (an arc about its
 * vehicle, a pitch) limits them there: the presentation does not, and the server reads none of it. The client also
 * holds the look's pitch to the engine's own limit whatever the module writes, so only a narrower pitch is the step's.
 * Advice, not checked: a sound recorded at several engine speeds (layers, each a seamless loop) plays best on two
 * voices of KPM_VOICE_LIST: between the speeds of layers k and k + 1, layer k plays on one voice and k + 1 on the other,
 * their volume words share the blend and each pitch word is the engine's speed over its layer's; a voice moves to its
 * next layer (sound_word) while its volume is 0. Layers that loop over the same number of engine cycles, from the same
 * point of the cycle, keep their phase when a heard voice changes its sound. An engine recorded on load and off load
 * takes two such pairs, the load sharing their volumes.
 * Not part of this interface, and nothing a module relies on: while a mode's chase camera is the module's, this
 * engine's client draws its crosshair where the view's line meets the world rather than at the screen's centre.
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
 * engine without it refuses the module at load) or at the end of the declaration (its size telling which); once a
 * release carries a declaration's size, a longer declaration takes a gate of its own.
 * These gates are enforced at the server's door: a server closes, at its HELLO, a remote client that lacks a gate its
 * module needs. A client does not check that they are active; it plays what its server sends.
 *
 * KP_DRAFT_MOVE_PRESENT_1 is one contract: the declaration of sizeof (kpm_decl_t) bytes (its view rules, local words,
 * presentation and sound list), presentation entries of sizeof (kpm_present_t) bytes (present_size), and these
 * KPM_PRESENT_* flags and ranges. Until a release carries it, it is edited in place, and its entry grows in place (it
 * is 288 bytes, with the aim, eight voices and the stat; the declaration is 248 bytes, with the sound list). After a
 * release, a longer declaration, a different present_size, a new flag or a new range takes a new gate name, never
 * growth under this one. A module whose declaration is longer than KPM_DECL_SIZE_1 is played only by clients on which
 * KP_DRAFT_MOVE_PRESENT_1 is active: a server that runs one closes any other remote client at its HELLO.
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
#define KPM_DECL_SIZE_1		88			// a declaration without view rules (kpm_decl_t up to state_offset), as 1.23 has it
#define KPM_AXIS_TOLERANCE	(1.0f / 4096)	// how far an oriented trace's axes may be from unit length and right angles
#define KPM_MAX_LOCAL		64			// a step's local words (floats and integers together), at most
#define KPM_MAX_WHEELS		4			// a presentation's smoking wheels, at most
#define KPM_MAX_VOICES		8			// a presentation's voices
#define KPM_VOICE_ENTITY	0			// kpm_voice_t.sound: the player entity's own loop sound
#define KPM_VOICE_LIST		-1			// kpm_voice_t.sound: the sound list's entry that the integer word sound_word names
#define KPM_MAX_SOUNDS		256			// a declaration's sound list, at most
#define KPM_MAX_SOUND_NAME	64			// the bytes of one of its names, the terminating 0 included

// the ranges of a presentation's numbers (kpm_present_t) and of the local words it reads
#define KPM_PRESENT_MAX_SPEED		65536.0f	// speed[], units a second
#define KPM_PRESENT_MAX_DISTANCE	1024.0f		// distance[] and |height[]|, units
#define KPM_PRESENT_MAX_RATE		1000.0f		// follow[], spring[] and aim_follow, per second (above 0)
#define KPM_PRESENT_MAX_FOV			60.0f		// fov[] (from 0) and |the fov word|, degrees
#define KPM_PRESENT_MAX_LOOK		45.0f		// |look|, degrees at 1 radian a second; the look itself at most this
#define KPM_PRESENT_MAX_SHAKE_HZ	25.0f		// shake_hz (above 0)
#define KPM_PRESENT_MAX_TURN		64.0f		// |the turn rate word|, radians a second
#define KPM_PRESENT_MAX_SHAKE		32.0f		// the shake word (from 0), units
#define KPM_PRESENT_MIN_PITCH		0.25f		// a voice's pitch word, from this to KPM_PRESENT_MAX_PITCH
#define KPM_PRESENT_MAX_PITCH		4.0f
#define KPM_PRESENT_MAX_AIM_HOLD	10.0f		// aim_hold (above 0), seconds

// a presentation's effects (kpm_present_t.flags)
#define KPM_PRESENT_CAMERA		1		// the mode's chase camera
#define KPM_PRESENT_FOV			2		// the field of view by speed (any view)
#define KPM_PRESENT_FOV_WORD	4		// the field of view by a word (any view)
#define KPM_PRESENT_SHAKE		8		// the camera shakes (with KPM_PRESENT_CAMERA)
#define KPM_PRESENT_LOOK		16		// the camera looks into a turn (with KPM_PRESENT_CAMERA)
#define KPM_PRESENT_SMOKE		32		// the wheels smoke
#define KPM_PRESENT_VOICE0		64		// KPM_PRESENT_VOICE0 << i: voice[i] plays (64 to 8192)
#define KPM_PRESENT_AIM			16384	// the camera turns to the aim while the player aims (with KPM_PRESENT_CAMERA)
#define KPM_PRESENT_STAT		32768	// a status-bar stat from a float word of the record (the game's numbers in movement values)
#define KPM_PRESENT_ALL			((KPM_PRESENT_STAT << 1) - 1)

// a KPM_PRESENT_STAT entry's movement values, from stat_value, each read as a uint32_t
#define KPM_STAT_SOURCE		0		// bits 0-7 the stat, 8-15 the record's float word, 16-23 the levels, 24-31 zero
#define KPM_STAT_THRESHOLDS	1		// bits 0-15 the limit, 16-31 the hold, both thousandths of the word
#define KPM_STAT_IMAGE		2		// the image index of level 0's picture (an int32_t)
#define KPM_STAT_VALUES		3
#define KPM_STAT_PACK_SOURCE(stat, word, levels)	((int32_t)((stat) | (word) << 8 | (levels) << 16))
#define KPM_STAT_PACK_THRESHOLDS(limit, hold)		((int32_t)((limit) | (hold) << 16))
#define KPM_STAT_INDEX(v)		((int32_t)((uint32_t)(v) & 255))
#define KPM_STAT_WORD(v)		((int32_t)((uint32_t)(v) >> 8 & 255))
#define KPM_STAT_LEVELS(v)		((int32_t)((uint32_t)(v) >> 16 & 255))
#define KPM_STAT_RESERVED(v)	((int32_t)((uint32_t)(v) >> 24))
#define KPM_STAT_LIMIT(v)		((int32_t)((uint32_t)(v) & 65535))
#define KPM_STAT_HOLD(v)		((int32_t)((uint32_t)(v) >> 16))
#define KPM_STAT_MAX_STAT		31		// MAX_STATS - 1
#define KPM_STAT_MAX_LEVELS		64
#define KPM_STAT_MAX_VALUE		32767	// the largest value a stat holds

// a declared mode's view rules on the client (kpm_decl_t.view)
#define KPM_VIEW_ROLL			1		// the first-person view rolls by vehicle_vec[2]
#define KPM_VIEW_PITCH			2		// the first-person view pitches by vehicle_vec[0]
#define KPM_VIEW_CHASE_HEADING	4		// the chase camera looks along the record's float word heading_word
#define KPM_VIEW_ALL			(KPM_VIEW_ROLL | KPM_VIEW_PITCH | KPM_VIEW_CHASE_HEADING)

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
} kpm_otrace_t;

// one sphere trace (KPM_IMPORT_TRACE_SPHERE): what the module asks, and the engine's answer
typedef struct
{
	float		start[3], end[3];	// where the sphere's centre goes from and to; each within KPM_MAX_COORD of 0
	float		radius;				// 0 to KPM_MAX_EXTENT; 0 is a point
	int32_t		mask;				// CONTENTS_* bits that stop it (any set)
	kpm_trace_t	out;				// written by the engine, and nothing else of the record
} kpm_strace_t;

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
	// the rest only in a declaration of sizeof (kpm_decl_t) bytes (one of KPM_DECL_SIZE_1 bytes has them all 0)
	int32_t		view[KPM_MAX_MODES];	// for modes[i]: KPM_VIEW_* bits; 0 = the rules of its number
	int32_t		heading_word[KPM_MAX_MODES];	// for modes[i] with KPM_VIEW_CHASE_HEADING: the record's float word
										// (0 to state_floats - 1) holding the heading, radians; else 0
	int32_t		local_offset;			// where in the memory a step leaves its local words (any when it has none)
	int32_t		local_floats;			// the local words: local_floats float words, then local_ints integer words,
	int32_t		local_ints;				// KPM_MAX_LOCAL together at most
	int32_t		present_offset;			// where in the memory's first image the presentation lies (any when it has none)
	int32_t		present_count;			// its entries, 0 to num_modes
	int32_t		present_size;			// sizeof (kpm_present_t) in the header the module was built with (any when
										// present_count is 0)
	int32_t		sound_offset;			// where in the memory's first image the sound list lies (any when it has none)
	int32_t		sound_count;			// its names, 0 to KPM_MAX_SOUNDS
} kpm_decl_t;

// one name of the declaration's sound list: a sound as the game library registers it (gi.soundindex's name), ended by 0
typedef struct
{
	char		name[KPM_MAX_SOUND_NAME];
} kpm_sound_t;

// one of a presentation's voices (kpm_present_t.voice)
typedef struct
{
	int32_t		sound;				// KPM_VOICE_ENTITY, KPM_VOICE_LIST, or 1 to num_values: the sound index in movement
									// value sound - 1
	int32_t		pitch_word;			// a float word of the local region: the rate it plays at, 1 as recorded
	int32_t		volume_word;		// a float word of the local region: 0 to 1
	int32_t		sound_word;			// with KPM_VOICE_LIST: an integer word of the local region, the list's entry (from
									// 0); else 0
} kpm_voice_t;

// how the client presents its own player in one declared mode: an entry of the table at kpm_decl_t.present_offset
typedef struct
{
	int32_t		mode;				// one of the declaration's modes, each in one entry at most
	int32_t		flags;				// KPM_PRESENT_* bits; every field no set flag uses is 0
	float		speed[2];			// CAMERA or FOV: where the pairs apply, units a second
	float		distance[2], height[2];	// CAMERA: behind and above the eye, units
	float		follow[2], spring[2];	// CAMERA: rates, per second
	float		course, roll;		// CAMERA: the velocity's share of the direction, vehicle_vec[2]'s of the roll
	float		fov[2];				// FOV: degrees added
	float		look;				// LOOK: degrees at 1 radian a second
	float		shake_hz;			// SHAKE
	float		smoke_slip;			// SMOKE: the slip from which a touching wheel smokes
	int32_t		yaw_rate_word, shake_word, fov_word, slip_word;	// float words of the local region: LOOK, SHAKE, FOV_WORD,
									// SMOKE
	int32_t		contact_word;		// SMOKE: an integer word of the local region, bit i set while wheel i touches
	int32_t		num_wheels;			// SMOKE: 1 to KPM_MAX_WHEELS
	float		wheel[KPM_MAX_WHEELS][3];	// SMOKE: forward, left and up from the origin, units
	kpm_voice_t	voice[KPM_MAX_VOICES];	// KPM_PRESENT_VOICE0 << i
	float		aim_hold;			// AIM: seconds the camera stays on the aim once the player stops aiming
	float		aim_follow;			// AIM: the rate it turns to the aim, per second
	int32_t		stat_value;			// STAT: the first of the KPM_STAT_VALUES movement values that hold the stat's numbers,
									// 0 to num_values - KPM_STAT_VALUES
} kpm_present_t;

_Static_assert (sizeof (kpm_state_t) == 56, "kpm_state_t is 56 bytes");
_Static_assert (sizeof (kpm_cmd_t) == 40, "kpm_cmd_t is 40 bytes");
_Static_assert (sizeof (kpm_in_t) == 172, "kpm_in_t is 172 bytes");
_Static_assert (sizeof (kpm_out_t) == 260, "kpm_out_t is 260 bytes");
_Static_assert (sizeof (kpm_trace_t) == 60, "kpm_trace_t is 60 bytes");
_Static_assert (sizeof (kpm_otrace_t) == 148, "kpm_otrace_t is 148 bytes");
_Static_assert (offsetof (kpm_otrace_t, out) == 88, "kpm_otrace_t's answer starts at 88");
_Static_assert (sizeof (kpm_strace_t) == 92, "kpm_strace_t is 92 bytes");
_Static_assert (offsetof (kpm_strace_t, out) == 32, "kpm_strace_t's answer starts at 32");
_Static_assert (sizeof (kpm_io_t) == 432, "kpm_io_t is 432 bytes");
_Static_assert (sizeof (kpm_voice_t) == 16, "kpm_voice_t is 16 bytes");
_Static_assert (sizeof (kpm_sound_t) == KPM_MAX_SOUND_NAME, "kpm_sound_t is one name");
_Static_assert (sizeof (kpm_present_t) == 288, "kpm_present_t is 288 bytes");
_Static_assert (offsetof (kpm_present_t, aim_hold) == 276, "the aim follows the eight voices");
_Static_assert (offsetof (kpm_present_t, stat_value) == 284, "the stat follows the aim");
_Static_assert ((KPM_PRESENT_VOICE0 << KPM_MAX_VOICES) == KPM_PRESENT_AIM, "the aim's bit follows the voices'");
_Static_assert ((KPM_PRESENT_AIM << 1) == KPM_PRESENT_STAT, "the stat's bit follows the aim's");
_Static_assert (sizeof (kpm_decl_t) == 248, "kpm_decl_t is 248 bytes");
_Static_assert (offsetof (kpm_decl_t, sound_offset) == 240, "the sound list follows the presentation's fields");
_Static_assert (KPM_DECL_SIZE_1 == offsetof (kpm_decl_t, view), "a 1.23 declaration ends where the view rules begin");

#endif
