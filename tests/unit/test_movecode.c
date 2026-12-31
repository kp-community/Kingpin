/*
Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.
*/
// unit tests of the movement modules' check and bridge (qcommon/movecode.c, movecode_check.c) and their runtime seam
// (qcommon/movecode_wamr.c)
//
// The modules are small WebAssembly files written here byte by byte, built from the section macros of movedecl.h, which
// also builds the declaring module (its counter and variants). The modules that run keep their kpm_io_t at 1024 (IO_*).
// The world is a floor at z 0 and a box entity standing on it from x 100 to 200, 32 units high.
//
// Partitions (function, partition, case):
//
//   Movecode_Check   valid modules, with and without imports, a custom section, an own table    check_valid
//                    header, section sizes and ids, imports, start, table, memory, globals,       check_refusals
//                    exports: each refused with its reason
//                    over KPM_MAX_FILE                                                            check_too_big
//   Movecode_Open    a refused file: the check's reason; nothing kept                             open_refused
//                    the runtime refuses the code                                                 open_runtime_refuses
//                    kp_io_offset's records inside the memory, and one byte past it               open_io_range
//   Movecode_Run     a copy of the state                                                          run_copy
//                    a trace and point contents: the floor (world), the box entity, a miss       run_trace
//                    an output out of range, not finite, or with a token not given               run_bad_output
//                    a record pair outside the memory or of the wrong length                      run_bad_pair
//                    the token limit                                                              run_tokens
//                    memory and stack pointer restored before every step                          run_restores
//                    unbounded recursion traps; the next step works                               run_recursion
//                    calls KPM_MIN_CALL_DEPTH deep work, far deeper trap                          run_call_depth
//                    a world callback left by longjmp; the next step works                        run_abandoned
//   Mcrt_Load        a host call while the instance is made traps                                 host_call_instantiating
//   the runtime      bulk memory refused at load; an indirect call of another type traps           runtime_features
//   Movecode_Run     a host call's coordinates and box values at their limits, past them, NaN     run_argument_range
//                    and infinities, for each argument of both host calls
//   Movecode_Open    kp_io_offset makes a host call, or answers below 0                           open_io_refused
//   Movecode_Run     an immutable __stack_pointer: opens and runs                                  run_fixed_stack_pointer
//                    a wide step: in.wide, the 32-bit position and velocity in and out; out of     run_wide
//                    16 bits accepted for them only
//                    the step's values reach in.values; nothing of the step writes them           run_values
//   Movecode_Check   kp_decl_offset of another type or kind refused; () -> i32 accepted           check_decl_export
//   Movecode_Open    the default declaration: its modes, values and words                         decl_valid
//                    each refusal of the declaration with its reason, in the header's order, and  decl_refusals
//                    the boundary values that pass
//                    no declaration: every type runs, 16 values, no words, pm_type out 0 to 9     decl_none
//   Movecode_Run     the state record in and out; none given: zeros in, nothing written; words    run_state
//                    past the declared count untouched
//                    a trap or a refused output or word: the record as it was                     run_state_kept
//                    NaN and the infinities in a float word refused, in an integer word kept      run_state_nonfinite
//                    pm_type out: a declared mode passes, 12 and an undeclared 20 refused         run_mode_out
//                    only the declared count of values reaches in.values                          run_values_count
//   Movecode_Open    the declaration's size: 88 and 112 in the memory whole, at its end and one     decl_size_edges
//                    byte short of it; 0, 89, 111, 113 and below 0 refused
//                    a declaration with a presentation opens; Movecode_Presents                    present_base
//                    the same with the two effects the tests write opens                           present_effects_base
//                    the same with the two layers the tests write opens                            present_layers_base
//                    the layer's 108 bytes: the names' span at 88, the pick at 100, a name 64 bytes  present_layer_layout
//                    the same with a layer of names (three names, no pick) opens                   present_names_base
//                    each name's bytes: 1, 63 bytes pass, 64 with no end, an empty name, a byte
//                    32 and 127 (and 0 to 31, 128 to 255) before the end, 33 and 126, a byte
//                    that is not 0 after the end, at each of three names                           present_names
//                    each refusal of the presentation with its status and text: local words (a      present_refusals
//                    negative count, outside the memory and at its edge, none anywhere), every
//                    span (count, offset, size, memory, an empty one anywhere, shared bytes),
//                    modes, view bits, signals (source, index in each source's count), curves
//                    (needed, input for the count, finite, x never falling, equal x), numbers
//                    (roll, shake_hz with and without a shake, aim_rate, recenter_wait with and
//                    without an aim_rate), the aim on modes 2 to 5 and 7 to 9 (taken on 0, 1, 6
//                    and the module's own), the effects (their span, kind, each point's edge,
//                    gate's source, index and integer word, gate_bit with and without a gate, rate
//                    curve), the layers (their span, sound source, value against num_values,
//                    curves' points and inputs, names (their span, no names, names or pick without
//                    KPM_SOUND_NAMES, a shared table), the pick (integer sources, indices, none)),
//                    and the first of two faults
//                    each curve's y at both ends of its range, one float outside it, not a number  present_ranges
//                    the camera's roll and shake_hz at their edges                                 present_numbers
//                    the tables added up (a table named twice twice): the memory's size and one   present_sum
//                    point more; the effects' and the layers' spans at the same two edges          present_effects_sum
//                                                                                                  present_layers_sum
//                    the names' tables in the sum: the room left by the named tables, one name more   present_names_sum
//                    a 1.23 declaration (88 bytes) with garbage after it is not read; 112 bytes    present_presents
//                    and no declaration (Movecode_Presents)
//   Movecode_View    a declared type's entry by mode, the image and the counts; nothing for any    present_view
//                    other type or a module with no declaration; the image is not written
//                    an entry's effects as the tables hold them                                    present_effects_view
//                    an entry's layers as the tables hold them                                     present_layers_view
//                    a layer's names' table and pick as the tables hold them                      present_names_view
//   Movecode_Local   the words a succeeded step left; none before a step, after a refused step,     present_local
//                    for a module with none, or with no declaration
//   Movecode_Check   kp_trace_oriented alone, and with the other two: accepted; of the wrong type    check_valid
//                    ((i32 i32) -> i32, (f32 f32 f32) -> (), () -> i32) or twice: refused             check_refusals
//   Movecode_Run     an oriented trace: its record reaches the world as written (bits) with the      run_otrace
//                    world's mover; only out is written; the answer's fields and token; a miss
//                    the record's pair: at the memory's end and one byte past, a wrong length         run_otrace_pair
//                    the token budget shared with kp_trace                                            run_otrace_tokens
//                    coordinates and box values at their limits and past them, NaN and the            run_otrace_ranges
//                    infinities in every float
//                    mins at maxs, and one float step above it                                        run_otrace_order
//                    axes: a component past 2, unit length and right angles just inside and           run_otrace_axes
//                    just outside KPM_AXIS_TOLERANCE, left-handed sets taken
//                    masks of no bit and every bit                                                    run_otrace_mask
//                    each pair of faults refused with the earlier check's reason                  run_otrace_check_order
//                    no world, or a world with no callback: the call traps, pm and step kept       run_otrace_no_world
//   Movecode_Open    kp_io_offset calls kp_trace_oriented: outside a step                             open_otrace_io
//   Movecode_Check   kp_trace_sphere alone, and with the other three: accepted; of the wrong type     check_valid
//                    or twice: refused                                                                check_refusals
//   Movecode_Run     a sphere trace: its record reaches the world as written (bits) with the         run_strace
//                    world's mover and no box; only out is written; the answer's fields and token
//                    the record's pair: at the memory's end and one byte past, a wrong length         run_strace_pair
//                    the token budget shared with kp_trace                                            run_strace_tokens
//                    coordinates at their limits and past them, NaN and the infinities               run_strace_ranges
//                    the radius: 0, -0.0 (the world is given +0) and KPM_MAX_EXTENT taken; the        run_strace_radius
//                    next float past either end, negative values, NaN and the infinities refused
//                    masks of no bit and every bit                                                    run_strace_mask
//                    each pair of faults refused with the earlier check's reason                      run_strace_check_order
//                    no world, or a world with no callback: the call traps, pm and step kept          run_strace_no_world
//   Movecode_Open    kp_io_offset calls kp_trace_sphere: outside a step                               open_strace_io
#include <float.h>
#include <limits.h>
#include <math.h>
#include <setjmp.h>
#include <stddef.h>

#include "acutest.h"
#include "fakes.h"
#include "fakes_fs.h"
#include "../../qcommon/movecode.h"
#include "../../qcommon/movecode_rt.h"
#include "../../qcommon/kpmovecode.h"
#include "movedecl.h"

// ---- the modules ----

// (io.in.cmd.angles[0] << 16) | (io.in.cmd.angles[1] & 0xFFFF): a 32-bit value from the command
#define ANGLES_WORD \
	CONST0, LOAD (IO_IN_ANGLES0), 0x41, 0x10, 0x74, \
	CONST0, LOAD (IO_IN_ANGLES1), 0x41, 0xFF, 0xFF, 0x03, 0x71, 0x72

// the minimal module's sections: types 0 () -> () and 1 () -> i32; functions 0 kp_io_offset, 1 kp_move; one page of memory
#define TYPES_MIN			SECTION (1, 0x02, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, I32)
#define FUNCTIONS_MIN		SECTION (3, 0x02, 0x01, 0x00)
#define EXPORTS_MIN			SECTION (7, 0x03, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x00, NAME_MOVE, 0x00, 0x01)
#define BODY_COPY			BODY (0x01, 0x01, I32, COPY_STATE, 0x0B)
#define CODE_MIN			SECTION (10, 0x02, BODY_IO, BODY_COPY)

// the full modules' sections: types 2 and 3 are the host calls', imported as functions 0 and 1; functions 2 kp_io_offset
// and 3 kp_move; global 0, __stack_pointer, starts at 65536
#define TYPE_LIST_ALL		0x60, 0x00, 0x00, 0x60, 0x00, 0x01, I32, \
	0x60, 0x0E, F32, F32, F32, F32, F32, F32, F32, F32, F32, F32, F32, F32, I32, I32, 0x00, \
	0x60, 0x03, F32, F32, F32, 0x01, I32
#define TYPES_ALL			SECTION (1, 0x04, TYPE_LIST_ALL)
// and type 4 kp_trace_oriented's, 5 (i32 i32) -> i32 and 6 (f32 f32 f32) -> (), which it must not have
#define TYPES_ALL3			SECTION (1, 0x07, TYPE_LIST_ALL, TYPE_TRACE_ORIENTED, \
	0x60, 0x02, I32, I32, 0x01, I32, 0x60, 0x03, F32, F32, F32, 0x00)
#define IMPORTS_BOTH		SECTION (2, 0x02, NAME_ENV, NAME_TRACE, 0x00, 0x02, NAME_ENV, NAME_POINTCONTENTS, 0x00, 0x03)
#define FUNCTIONS_FULL		SECTION (3, 0x02, 0x01, 0x00)
#define GLOBAL_SP			SECTION (6, 0x01, I32, 0x01, 0x41, 0x80, 0x80, 0x04, 0x0B)
#define EXPORTS_FULL		SECTION (7, 0x04, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x02, NAME_MOVE, 0x00, 0x03, \
	NAME_SP, 0x03, 0x00)
#define MODULE_FULL(...) \
	HEADER, TYPES_ALL, IMPORTS_BOTH, FUNCTIONS_FULL, MEMORY_ONE, GLOBAL_SP, EXPORTS_FULL, \
	SECTION (10, 0x02, BODY_IO, BODY (__VA_ARGS__))

// kp_move copies io.in.s to io.out.s, and leaves the rest of io.out 0
static const byte mod_copy[] = { HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, EXPORTS_MIN, CODE_MIN };

// kp_move copies the state, then traces a box (mins -16 -16 -24, maxs 16 16 32) from (origin[0], 0, 64) down to
// (origin[0], 0, -64), 1 + cmd.upmove times (at least once), into the record at ANGLES_WORD with the length cmd.forwardmove;
// then groundentity = the last trace's ent, viewheight = its fraction, watertype = the point contents at (0, 0, -8)
static const byte mod_trace[] = { MODULE_FULL (
	0x01, 0x02, I32,								// locals 0 (a counter) and 1 (the record's offset)
	COPY_STATE,
	ANGLES_WORD, 0x21, 0x01,						// local 1 = the record's offset
	CONST0, 0x21, 0x00,								// local 0 = 0
	0x03, 0x40,										// loop
		CONST0, LOAD (IO_IN_ORIGIN0), 0xB2, F32_0, F32_64,			// start
		F32_MINUS16, F32_MINUS16, F32_MINUS24, F32_16, F32_16, F32_32,	// mins, maxs
		CONST0, LOAD (IO_IN_ORIGIN0), 0xB2, F32_0, F32_MINUS64,		// end
		0x20, 0x01, CONST0, LOAD (IO_IN_FORWARD),	// offset, length
		0x10, 0x00,									// call kp_trace
		0x20, 0x00, 0x41, 0x01, 0x6A, 0x22, 0x00,	// local 0 += 1
		CONST0, LOAD (IO_IN_UPMOVE), 0x48, 0x0D, 0x00,	// again while local 0 < cmd.upmove
	0x0B,
	CONST0, 0x20, 0x01, LOAD (0x38), STORE (IO_OUT_GROUND),			// groundentity = trace.ent
	CONST0, 0x20, 0x01, LOAD (0x08), STORE (IO_OUT_VIEWHEIGHT),		// viewheight = trace.fraction
	CONST0, F32_0, F32_0, F32_MINUS8, 0x10, 0x01, STORE (IO_OUT_WATERTYPE),	// watertype = kp_pointcontents
	0x0B) };

// kp_move copies the state, then writes ANGLES_WORD at io.out + cmd.forwardmove
static const byte mod_poke[] = { MODULE_FULL (
	0x01, 0x01, I32,
	COPY_STATE,
	CONST0, LOAD (IO_IN_FORWARD), ANGLES_WORD, STORE (IO_OUT),
	0x0B) };

// kp_move copies the state, then writes in.values[0] as s.pm_time and in.values[15] as s.pm_flags
static const byte mod_values[] = { MODULE_FULL (
	0x01, 0x01, I32,
	COPY_STATE,
	CONST0, CONST0, LOAD (IO_IN_VALUE0), STORE (IO_OUT_PM_TIME),
	CONST0, CONST0, LOAD (IO_IN_VALUE15), STORE (IO_OUT_PM_FLAGS),
	0x0B) };

// kp_move copies the state, then writes in.wide as s.pm_time
static const byte mod_wide[] = { MODULE_FULL (
	0x01, 0x01, I32,
	COPY_STATE,
	CONST0, CONST0, LOAD (IO_IN_WIDE), STORE (IO_OUT_PM_TIME),
	0x0B) };

// kp_move adds 1 to the word at 0 and 16 bytes to the stack pointer's depth: s.pm_time = the word,
// s.origin[0] = the stack pointer / 16
static const byte mod_count[] = { MODULE_FULL (
	0x00,
	CONST0, CONST0, LOAD (0x00), 0x41, 0x01, 0x6A, STORE (0x00),	// word += 1
	0x23, 0x00, 0x41, 0x10, 0x6B, 0x24, 0x00,						// __stack_pointer -= 16
	CONST0, CONST0, LOAD (0x00), STORE (IO_OUT_PM_TIME),
	CONST0, 0x23, 0x00, 0x41, 0x04, 0x75, STORE (IO_OUT_ORIGIN0),
	0x0B) };

// kp_move calls itself while cmd.buttons is not 0
static const byte mod_recurse[] = { MODULE_FULL (
	0x00,
	CONST0, LOAD (IO_IN_BUTTONS), 0x04, 0x40, 0x10, 0x03, 0x0B,
	0x0B) };

// kp_move calls function 2 with cmd.forwardmove; function 2, of one parameter and 32 locals, calls itself with its
// parameter less 1 until it is 0
static const byte mod_depth[] = {
	HEADER, SECTION (1, 0x03, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, I32, 0x60, 0x01, I32, 0x00),
	SECTION (3, 0x03, 0x01, 0x00, 0x02), MEMORY_ONE, EXPORTS_MIN,
	SECTION (10, 0x03, BODY_IO, BODY (0x00, CONST0, LOAD (IO_IN_FORWARD), 0x10, 0x02, 0x0B),
		BODY (0x01, 0x20, I32, 0x20, 0x00, 0x04, 0x40, 0x20, 0x00, 0x41, 0x01, 0x6B, 0x10, 0x02, 0x0B, 0x0B)) };

// the minimal module whose kp_move declares KPM_MAX_LOCALS locals in two entries
static const byte mod_locals_max[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, EXPORTS_MIN,
	SECTION (10, 0x02, BODY_IO, BODY (0x02, 0xA8, 0xC3, 0x01, I32, 0xA8, 0xC3, 0x01, I32, 0x0B)) };

// the minimal module with a custom section between two others and its own table of 3 entries
static const byte mod_custom_table[] = {
	HEADER, TYPES_MIN,
	SECTION (0, 0x04, 'n', 'o', 't', 'e', 0xFF, 0x00),			// custom "note"
	FUNCTIONS_MIN,
	SECTION (4, 0x01, 0x70, 0x01, 0x03, 0x03),					// table: funcref, 3 to 3
	MEMORY_ONE, EXPORTS_MIN, CODE_MIN };

// the minimal module, kp_move leaving an i32 on the stack: the runtime's validation refuses it
static const byte mod_bad_code[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, EXPORTS_MIN,
	SECTION (10, 0x02, BODY_IO, BODY (0x00, CONST0, 0x0B)) };

// the minimal module with kp_io_offset giving 65104 (the records end at the memory's end) and 65105
static const byte mod_io_last[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, EXPORTS_MIN,
	SECTION (10, 0x02, BODY (0x00, 0x41, 0xD0, 0xFC, 0x03, 0x0B), BODY_COPY) };
static const byte mod_io_past[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, EXPORTS_MIN,
	SECTION (10, 0x02, BODY (0x00, 0x41, 0xD1, 0xFC, 0x03, 0x0B), BODY_COPY) };

// the full module's imports and functions, and a function 4 exported as __post_instantiate that asks for the point
// contents: a name the runtime would call while it makes the instance
static const byte mod_post[] = {
	HEADER, TYPES_ALL, IMPORTS_BOTH, SECTION (3, 0x03, 0x01, 0x00, 0x00), MEMORY_ONE,
	SECTION (7, 0x04, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x02, NAME_MOVE, 0x00, 0x03, NAME_POST, 0x00, 0x04),
	SECTION (10, 0x03, BODY_IO, BODY_COPY, BODY (0x00, F32_0, F32_0, F32_0, 0x10, 0x01, 0x1A, 0x0B)) };

// what the runtime is built to refuse or trap, though the check reads no code: kp_move fills memory (bulk memory, not
// WebAssembly 1.0); kp_move calls table entry 0, kp_io_offset, as a function () -> ()
static const byte mod_bulk[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, EXPORTS_MIN,
	SECTION (10, 0x02, BODY_IO, BODY (0x00, CONST0, CONST0, CONST0, 0xFC, 0x0B, 0x00, 0x0B)) };
static const byte mod_indirect[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (4, 0x01, 0x70, 0x00, 0x01), MEMORY_ONE, EXPORTS_MIN,
	SECTION (9, 0x01, 0x00, CONST0, 0x0B, 0x01, 0x00),
	SECTION (10, 0x02, BODY_IO, BODY (0x00, CONST0, 0x11, 0x00, 0x00, 0x0B)) };

// local 1 if cmd.buttons is k, else 0: the k-th argument of a host call
#define ARG_IF(k)			0x20, 0x01, F32_0, CONST0, LOAD (IO_IN_BUTTONS), 0x41, k, 0x46, 0x1B

// kp_move copies the state, takes ANGLES_WORD as a float's bits into local 1, and traces with that value as argument
// cmd.buttons (0 to 11: start, mins, maxs, end) and 0 for the others, into the record at 0
static const byte mod_range_trace[] = { MODULE_FULL (
	0x02, 0x01, I32, 0x01, F32,						// local 0 (COPY_STATE's) and local 1 (the value)
	COPY_STATE,
	ANGLES_WORD, 0xBE, 0x21, 0x01,					// local 1 = ANGLES_WORD's bits as a float
	ARG_IF (0), ARG_IF (1), ARG_IF (2), ARG_IF (3), ARG_IF (4), ARG_IF (5),
	ARG_IF (6), ARG_IF (7), ARG_IF (8), ARG_IF (9), ARG_IF (10), ARG_IF (11),
	CONST0, 0x41, 0x3C,								// offset 0, length 60
	0x10, 0x00,										// call kp_trace
	0x0B) };

// the same for the point contents, with the value as argument cmd.buttons (0 to 2)
static const byte mod_range_point[] = { MODULE_FULL (
	0x02, 0x01, I32, 0x01, F32,
	COPY_STATE,
	ANGLES_WORD, 0xBE, 0x21, 0x01,
	ARG_IF (0), ARG_IF (1), ARG_IF (2),
	0x10, 0x01, 0x1A,								// call kp_pointcontents, drop
	0x0B) };

// kp_io_offset asks for the point contents before it answers 1024; kp_io_offset answers -1
static const byte mod_io_host[] = {
	HEADER, TYPES_ALL, IMPORTS_BOTH, FUNCTIONS_FULL, MEMORY_ONE, GLOBAL_SP, EXPORTS_FULL,
	SECTION (10, 0x02, BODY (0x00, F32_0, F32_0, F32_0, 0x10, 0x01, 0x1A, 0x41, 0x80, 0x08, 0x0B), BODY_COPY) };
static const byte mod_io_negative[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, EXPORTS_MIN, SECTION (10, 0x02, BODY (0x00, 0x41, 0x7F, 0x0B), BODY_COPY) };

// the copying module with an immutable i32 global exported as __stack_pointer: it opens, and nothing is restored there
static const byte mod_fixed_sp[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, SECTION (6, 0x01, I32, 0x00, CONST0, 0x0B),
	SECTION (7, 0x04, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x00, NAME_MOVE, 0x00, 0x01, NAME_SP, 0x03, 0x00), CODE_MIN };

// the oriented trace: kp_trace_oriented alone, and with kp_trace and kp_pointcontents (functions 0 to 2; kp_io_offset
// 3, kp_move 4)
static const byte mod_otrace_alone[] = {
	HEADER, TYPES_OTRACE, IMPORTS_OTRACE, FUNCTIONS_OTRACE, MEMORY_ONE, EXPORTS_OTRACE,
	SECTION (10, 0x02, BODY_IO, BODY_COPY) };
static const byte mod_import_all3[] = {
	HEADER, TYPES_ALL3,
	SECTION (2, 0x03, NAME_ENV, NAME_TRACE, 0x00, 0x02, NAME_ENV, NAME_POINTCONTENTS, 0x00, 0x03,
		NAME_ENV, NAME_TRACE_ORIENTED, 0x00, 0x04),
	FUNCTIONS_FULL, MEMORY_ONE,
	SECTION (7, 0x03, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x03, NAME_MOVE, 0x00, 0x04),
	SECTION (10, 0x02, BODY_IO, BODY_COPY) };

// kp_io_offset calls kp_trace_oriented before it answers 1024
static const byte mod_otrace_io[] = {
	HEADER, TYPES_OTRACE, IMPORTS_OTRACE, FUNCTIONS_OTRACE, MEMORY_ONE, EXPORTS_OTRACE,
	SECTION (10, 0x02, BODY (0x00, CONST0, CONST0, 0x10, 0x00, 0x41, 0x80, 0x08, 0x0B), BODY_COPY) };

// the sphere trace: kp_trace_sphere alone, and all four host calls (functions 0 to 3; kp_io_offset 4, kp_move 5)
#define IMPORTS_STRACE		SECTION (2, 0x01, NAME_ENV, NAME_TRACE_SPHERE, 0x00, 0x02)
static const byte mod_strace_alone[] = {
	HEADER, TYPES_OTRACE, IMPORTS_STRACE, FUNCTIONS_OTRACE, MEMORY_ONE, EXPORTS_OTRACE,
	SECTION (10, 0x02, BODY_IO, BODY_COPY) };
static const byte mod_import_all4[] = {
	HEADER, TYPES_ALL3,
	SECTION (2, 0x04, NAME_ENV, NAME_TRACE, 0x00, 0x02, NAME_ENV, NAME_POINTCONTENTS, 0x00, 0x03,
		NAME_ENV, NAME_TRACE_ORIENTED, 0x00, 0x04, NAME_ENV, NAME_TRACE_SPHERE, 0x00, 0x04),
	FUNCTIONS_FULL, MEMORY_ONE,
	SECTION (7, 0x03, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x04, NAME_MOVE, 0x00, 0x05),
	SECTION (10, 0x02, BODY_IO, BODY_COPY) };

// kp_io_offset calls kp_trace_sphere before it answers 1024
static const byte mod_strace_io[] = {
	HEADER, TYPES_OTRACE, IMPORTS_STRACE, FUNCTIONS_OTRACE, MEMORY_ONE, EXPORTS_OTRACE,
	SECTION (10, 0x02, BODY (0x00, CONST0, CONST0, 0x10, 0x00, 0x41, 0x80, 0x08, 0x0B), BODY_COPY) };

// ---- the refused modules ----

static const byte ref_version[] = { 0x00, 'a', 's', 'm', 0x02, 0x00, 0x00, 0x00 };
static const byte ref_past_end[] = { HEADER, 0x01, LEB2 (100), 0x00 };
static const byte ref_long_size[] = { HEADER, 0x01, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00 };	// a size of six bytes
static const byte ref_section12[] = { HEADER, TYPES_MIN, 0x0C, 0x01, 0x00 };
static const byte ref_order[] = { HEADER, TYPES_MIN, FUNCTIONS_MIN, EXPORTS_MIN, MEMORY_ONE, CODE_MIN };
static const byte ref_start[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, EXPORTS_MIN, SECTION (8, 0x01), CODE_MIN };
// imports: env.foo; mod.kp_trace; a long name with a control byte; kp_trace as () -> (); kp_pointcontents twice;
// a table and a memory
static const byte ref_import_foo[] = {
	HEADER, TYPES_MIN, SECTION (2, 0x01, NAME_ENV, 0x03, 'f', 'o', 'o', 0x00, 0x00) };
static const byte ref_import_module[] = {
	HEADER, TYPES_ALL, SECTION (2, 0x01, 0x03, 'm', 'o', 'd', NAME_TRACE, 0x00, 0x02) };
static const byte ref_import_long[] = {
	HEADER, TYPES_MIN, SECTION (2, 0x01, NAME_ENV,
	0x28, 'a', 'a', 'a', 'a', 'a', 'a', 'a', 'a', 'a', 'a', 0x01, 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b',
	'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 'b', 0x00, 0x00) };
static const byte ref_import_type[] = { HEADER, TYPES_ALL, SECTION (2, 0x01, NAME_ENV, NAME_TRACE, 0x00, 0x00) };
static const byte ref_import_twice[] = {
	HEADER, TYPES_ALL, SECTION (2, 0x02, NAME_ENV, NAME_POINTCONTENTS, 0x00, 0x03, NAME_ENV, NAME_POINTCONTENTS, 0x00, 0x03) };
// kp_trace_oriented imported with the type (i32 i32) -> i32, (f32 f32 f32) -> () and () -> i32, and twice
static const byte ref_otrace_result[] = {
	HEADER, TYPES_ALL3, SECTION (2, 0x01, NAME_ENV, NAME_TRACE_ORIENTED, 0x00, 0x05) };
static const byte ref_otrace_floats[] = {
	HEADER, TYPES_ALL3, SECTION (2, 0x01, NAME_ENV, NAME_TRACE_ORIENTED, 0x00, 0x06) };
static const byte ref_otrace_empty[] = {
	HEADER, TYPES_ALL3, SECTION (2, 0x01, NAME_ENV, NAME_TRACE_ORIENTED, 0x00, 0x01) };
static const byte ref_otrace_twice[] = {
	HEADER, TYPES_ALL3,
	SECTION (2, 0x02, NAME_ENV, NAME_TRACE_ORIENTED, 0x00, 0x04, NAME_ENV, NAME_TRACE_ORIENTED, 0x00, 0x04) };
// kp_trace_sphere imported with the same three wrong types, and twice
static const byte ref_strace_result[] = {
	HEADER, TYPES_ALL3, SECTION (2, 0x01, NAME_ENV, NAME_TRACE_SPHERE, 0x00, 0x05) };
static const byte ref_strace_floats[] = {
	HEADER, TYPES_ALL3, SECTION (2, 0x01, NAME_ENV, NAME_TRACE_SPHERE, 0x00, 0x06) };
static const byte ref_strace_empty[] = {
	HEADER, TYPES_ALL3, SECTION (2, 0x01, NAME_ENV, NAME_TRACE_SPHERE, 0x00, 0x01) };
static const byte ref_strace_twice[] = {
	HEADER, TYPES_ALL3,
	SECTION (2, 0x02, NAME_ENV, NAME_TRACE_SPHERE, 0x00, 0x04, NAME_ENV, NAME_TRACE_SPHERE, 0x00, 0x04) };
static const byte ref_import_table[] = {
	HEADER, TYPES_MIN, SECTION (2, 0x01, NAME_ENV, 0x05, 't', 'a', 'b', 'l', 'e', 0x01, 0x70, 0x00, 0x01) };
static const byte ref_import_memory[] = {
	HEADER, TYPES_MIN, SECTION (2, 0x01, NAME_ENV, NAME_MEMORY, 0x02, 0x01, 0x01, 0x01) };
// a table of 65537 entries
static const byte ref_table[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (4, 0x01, 0x70, 0x00, 0x81, 0x80, 0x04), MEMORY_ONE, EXPORTS_MIN, CODE_MIN };
// memory: none; two; no maximum; minimum 1 and maximum 2; 5 pages
static const byte ref_no_memory[] = { HEADER, TYPES_MIN, FUNCTIONS_MIN, EXPORTS_MIN, CODE_MIN };
static const byte ref_two_memories[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (5, 0x02, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01), EXPORTS_MIN, CODE_MIN };
static const byte ref_no_maximum[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (5, 0x01, 0x00, 0x01), EXPORTS_MIN, CODE_MIN };
static const byte ref_min_max[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (5, 0x01, 0x01, 0x01, 0x02), EXPORTS_MIN, CODE_MIN };
static const byte ref_pages[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (5, 0x01, 0x01, 0x05, 0x05), EXPORTS_MIN, CODE_MIN };
// globals: a mutable one not exported; two mutable ones; a mutable i64 exported as __stack_pointer
static const byte ref_global_hidden[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, SECTION (6, 0x01, I32, 0x01, CONST0, 0x0B), EXPORTS_MIN, CODE_MIN };
static const byte ref_global_two[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, SECTION (6, 0x02, I32, 0x01, CONST0, 0x0B, I32, 0x01, CONST0, 0x0B),
	EXPORTS_MIN, CODE_MIN };
static const byte ref_global_i64[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, SECTION (6, 0x01, 0x7E, 0x01, 0x42, 0x00, 0x0B),
	SECTION (7, 0x04, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x00, NAME_MOVE, 0x00, 0x01, NAME_SP, 0x03, 0x00), CODE_MIN };
// exports: no kp_move; kp_move as () -> i32; no memory
static const byte ref_no_move[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, SECTION (7, 0x02, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x00), CODE_MIN };
static const byte ref_move_type[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE,
	SECTION (7, 0x03, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x00, NAME_MOVE, 0x00, 0x00), CODE_MIN };
static const byte ref_no_memory_export[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, SECTION (7, 0x02, NAME_IO, 0x00, 0x00, NAME_MOVE, 0x00, 0x01), CODE_MIN };
// locals: kp_move declares 50001 (two entries); a code count past the end; a body cut inside its locals
static const byte ref_locals[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, EXPORTS_MIN,
	SECTION (10, 0x02, BODY_IO, BODY (0x02, 0xA8, 0xC3, 0x01, I32, 0xA9, 0xC3, 0x01, I32, 0x0B)) };
static const byte ref_code_count[] = { HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, EXPORTS_MIN, SECTION (10, 0x7F) };
static const byte ref_locals_cut[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, EXPORTS_MIN, SECTION (10, 0x02, BODY_IO, 0x02, 0x01, 0x05) };
// exports nothing else: kp_move also exported as "extra"; __stack_pointer as a function
static const byte ref_export_extra[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE,
	SECTION (7, 0x04, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x00, NAME_MOVE, 0x00, 0x01, 0x05, 'e', 'x', 't', 'r', 'a', 0x00,
	0x01), CODE_MIN };
// an imported global; kp_move exported as the imported kp_trace; no kp_io_offset; kp_io_offset of type () -> ();
// memory exported as a function
static const byte ref_import_global[] = { HEADER, TYPES_MIN, SECTION (2, 0x01, NAME_ENV, 0x01, 'g', 0x03, I32, 0x00) };
static const byte ref_move_imported[] = {
	HEADER, TYPES_ALL, IMPORTS_BOTH, FUNCTIONS_FULL, MEMORY_ONE,
	SECTION (7, 0x03, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x02, NAME_MOVE, 0x00, 0x00),
	SECTION (10, 0x02, BODY_IO, BODY_COPY) };
static const byte ref_no_io[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, SECTION (7, 0x02, NAME_MEMORY, 0x02, 0x00, NAME_MOVE, 0x00, 0x01), CODE_MIN };
static const byte ref_io_type[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE,
	SECTION (7, 0x03, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x01, NAME_MOVE, 0x00, 0x01), CODE_MIN };
static const byte ref_memory_kind[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE,
	SECTION (7, 0x03, NAME_MEMORY, 0x00, 0x00, NAME_IO, 0x00, 0x00, NAME_MOVE, 0x00, 0x01), CODE_MIN };
// a shared memory (flags 3) and a 64-bit one (flags 4)
static const byte ref_memory_shared[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (5, 0x01, 0x03, 0x01, 0x01), EXPORTS_MIN, CODE_MIN };
static const byte ref_memory_64[] = { HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (5, 0x01, 0x04, 0x01), EXPORTS_MIN, CODE_MIN };
// tables: two; of another type; a maximum under the minimum
static const byte ref_two_tables[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (4, 0x02, 0x70, 0x00, 0x01, 0x70, 0x00, 0x01), MEMORY_ONE, EXPORTS_MIN, CODE_MIN };
static const byte ref_table_type[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (4, 0x01, 0x6F, 0x00, 0x01), MEMORY_ONE, EXPORTS_MIN, CODE_MIN };
static const byte ref_table_max[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (4, 0x01, 0x70, 0x01, 0x03, 0x02), MEMORY_ONE, EXPORTS_MIN, CODE_MIN };
// a function type with two results
static const byte ref_two_results[] = { HEADER, SECTION (1, 0x01, 0x60, 0x00, 0x02, I32, I32) };
// counts that cannot be read, or that are more than the bytes left
static const byte ref_import_count[] = { HEADER, TYPES_MIN, SECTION (2, 0x7F) };
static const byte ref_table_count[] = { HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (4, 0x80) };
static const byte ref_memory_count[] = { HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (5, 0x80) };
// a byte left over after each section's entries
static const byte ref_types_long[] = { HEADER, SECTION (1, 0x01, 0x60, 0x00, 0x00, 0x00) };
static const byte ref_imports_long[] = { HEADER, TYPES_MIN, SECTION (2, 0x00, 0x00) };
static const byte ref_functions_long[] = { HEADER, TYPES_MIN, SECTION (3, 0x02, 0x01, 0x00, 0x00) };
static const byte ref_table_long[] = { HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (4, 0x01, 0x70, 0x00, 0x01, 0x00) };
static const byte ref_memory_long[] = { HEADER, TYPES_MIN, FUNCTIONS_MIN, SECTION (5, 0x01, 0x01, 0x01, 0x01, 0x00) };
static const byte ref_globals_long[] = { HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, SECTION (6, 0x00, 0x00) };
static const byte ref_exports_long[] = { HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, SECTION (7, 0x00, 0x00) };
static const byte ref_export_kind[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE,
	SECTION (7, 0x04, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x00, NAME_MOVE, 0x00, 0x01, NAME_SP, 0x00, 0x01), CODE_MIN };
// kp_decl_offset: kp_move's () -> (); a global; kp_io_offset's () -> i32 (accepted)
static const byte ref_decl_type[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE,
	SECTION (7, 0x04, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x00, NAME_MOVE, 0x00, 0x01, NAME_DECL, 0x00, 0x01), CODE_MIN };
static const byte ref_decl_kind[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE, SECTION (6, 0x01, I32, 0x00, CONST0, 0x0B),
	SECTION (7, 0x04, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x00, NAME_MOVE, 0x00, 0x01, NAME_DECL, 0x03, 0x00), CODE_MIN };
static const byte mod_decl_io[] = {
	HEADER, TYPES_MIN, FUNCTIONS_MIN, MEMORY_ONE,
	SECTION (7, 0x04, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x00, NAME_MOVE, 0x00, 0x01, NAME_DECL, 0x00, 0x00), CODE_MIN };

#define REFUSAL(module, why)	{ #module, module, sizeof(module), why }

static const struct
{
	const char	*name;
	const byte	*data;
	int			length;
	const char	*why;
} refusals[] = {
	REFUSAL (ref_version, "not a WebAssembly 1.0 module"),
	REFUSAL (ref_past_end, "a section runs past the end of the file"),
	REFUSAL (ref_long_size, "a section runs past the end of the file"),
	REFUSAL (ref_section12, "section 12 is not a WebAssembly 1.0 section"),
	REFUSAL (ref_order, "section 5 is out of order or repeated"),
	REFUSAL (ref_start, "a start function (no code may run when the module loads)"),
	REFUSAL (ref_import_foo, "import env.foo is not a movement host call"),
	REFUSAL (ref_import_module, "import mod.kp_trace is not a movement host call"),
	REFUSAL (ref_import_long, "import env.aaaaaaaaaa?bbbbbbbbbbbbbbbbbbbbb is not a movement host call"),
	REFUSAL (ref_import_type, "import kp_trace has the wrong type"),
	REFUSAL (ref_import_twice, "import kp_pointcontents twice"),
	REFUSAL (ref_otrace_result, "import kp_trace_oriented has the wrong type"),
	REFUSAL (ref_otrace_floats, "import kp_trace_oriented has the wrong type"),
	REFUSAL (ref_otrace_empty, "import kp_trace_oriented has the wrong type"),
	REFUSAL (ref_otrace_twice, "import kp_trace_oriented twice"),
	REFUSAL (ref_strace_result, "import kp_trace_sphere has the wrong type"),
	REFUSAL (ref_strace_floats, "import kp_trace_sphere has the wrong type"),
	REFUSAL (ref_strace_empty, "import kp_trace_sphere has the wrong type"),
	REFUSAL (ref_strace_twice, "import kp_trace_sphere twice"),
	REFUSAL (ref_import_table, "import env.table is not a function"),
	REFUSAL (ref_import_memory, "import env.memory is not a function"),
	REFUSAL (ref_table, "a table of 65537 entries, over the limit of 65536"),
	REFUSAL (ref_no_memory, "no memory"),
	REFUSAL (ref_two_memories, "2 memories: a module has exactly one"),
	REFUSAL (ref_no_maximum, "the memory has no maximum (its minimum must equal its maximum)"),
	REFUSAL (ref_min_max, "the memory's minimum of 1 pages is not its maximum of 2"),
	REFUSAL (ref_pages, "a memory of 5 pages (1 to 4)"),
	REFUSAL (ref_global_hidden, "global 0 is mutable: only an exported i32 __stack_pointer may be"),
	REFUSAL (ref_global_two, "globals 0 and 1 are mutable: only __stack_pointer may be"),
	REFUSAL (ref_global_i64, "global 0 is mutable: only an exported i32 __stack_pointer may be"),
	REFUSAL (ref_no_move, "no export kp_move () -> ()"),
	REFUSAL (ref_move_type, "export kp_move is not a function () -> ()"),
	REFUSAL (ref_no_memory_export, "no export memory"),
	REFUSAL (ref_export_extra, "export extra (kind 0) is not one a movement module has"),
	REFUSAL (ref_export_kind, "export __stack_pointer (kind 0) is not one a movement module has"),
	REFUSAL (mod_post, "export __post_instantiate (kind 0) is not one a movement module has"),
	REFUSAL (ref_import_global, "import env.g is not a function"),
	REFUSAL (ref_move_imported, "export kp_move is not a function () -> ()"),
	REFUSAL (ref_no_io, "no export kp_io_offset () -> i32"),
	REFUSAL (ref_io_type, "export kp_io_offset is not a function () -> i32"),
	REFUSAL (ref_memory_kind, "export memory (kind 0) is not one a movement module has"),
	REFUSAL (ref_memory_shared, "bad memory limits"),
	REFUSAL (ref_memory_64, "bad memory limits"),
	REFUSAL (ref_two_tables, "more than one table"),
	REFUSAL (ref_table_type, "bad table"),
	REFUSAL (ref_table_max, "the table's maximum of 2 entries is under its minimum of 3"),
	REFUSAL (ref_two_results, "function type 0 has more than one result"),
	REFUSAL (ref_import_count, "bad import count"),
	REFUSAL (ref_table_count, "bad table count"),
	REFUSAL (ref_memory_count, "bad memory count"),
	REFUSAL (ref_types_long, "the type section is longer than its types"),
	REFUSAL (ref_imports_long, "the import section is longer than its imports"),
	REFUSAL (ref_functions_long, "the function section is longer than its functions"),
	REFUSAL (ref_table_long, "the table section is longer than its tables"),
	REFUSAL (ref_memory_long, "the memory section is longer than its memory"),
	REFUSAL (ref_globals_long, "the global section is longer than its globals"),
	REFUSAL (ref_exports_long, "the export section is longer than its exports"),
	REFUSAL (ref_locals, "function 1 has more than 50000 locals"),
	REFUSAL (ref_code_count, "bad code count"),
	REFUSAL (ref_locals_cut, "bad locals of function 1"),
};

// ---- the world ----

static byte			world_entities[2];
#define WORLD		((struct edict_s *)&world_entities[0])
#define BOX			((struct edict_s *)&world_entities[1])
static csurface_t	world_surface = { "floor", 0, 0 };
static int			world_traces;		// the traces asked for
static int			world_points;		// the point contents asked for
static qboolean		world_escape;		// the next trace leaves by longjmp to world_jump
static int			world_empty;		// 1: no floor and no box, a miss names no entity (as the client's world); 2: a miss
										// names the world (as the server's)
static jmp_buf		world_jump;

// the floor at z 0, the box's top at z 32 for x 100 to 200; only a box moving down hits either
static trace_t World_Trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	float	top = start[0] >= 100 && start[0] <= 200 ? 32 : 0;
	float	bottom = start[2] + mins[2], travel = start[2] - end[2];
	trace_t	tr;

	world_traces++;
	if (world_escape)
	{
		world_escape = false;
		longjmp (world_jump, 1);
	}
	memset (&tr, 0, sizeof(tr));
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	tr.surface = &world_surface;
	if (world_empty)
	{
		tr.ent = world_empty == 2 ? WORLD : NULL;
		return tr;
	}
	if (travel > 0 && bottom >= top && end[2] + mins[2] < top)
	{
		tr.fraction = (bottom - top) / travel;
		tr.endpos[2] = top - mins[2];
		tr.plane.normal[2] = 1;
		tr.plane.dist = top;
		tr.contents = CONTENTS_SOLID;
		tr.ent = top ? BOX : WORLD;
	}
	return tr;
}

static int World_PointContents (vec3_t point)
{
	world_points++;
	return point[2] < 0 ? CONTENTS_SOLID : 0;
}

// ---- helpers ----

static qboolean Test_SameVec (const float *a, const float *b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

static qboolean Test_SameState (const pmove_state_t *a, const pmove_state_t *b)
{
	int		i;

	for (i = 0; i < 3; i++)
		if (a->origin[i] != b->origin[i] || a->velocity[i] != b->velocity[i] || a->delta_angles[i] != b->delta_angles[i])
			return false;
	return a->pm_type == b->pm_type && a->pm_flags == b->pm_flags && a->pm_time == b->pm_time && a->gravity == b->gravity
		&& a->runscale == b->runscale;
}

// the state and every output of a step
static qboolean Test_SameStep (const pmove_t *a, const pmove_t *b)
{
	int		i;

	if (!Test_SameState (&a->s, &b->s) || a->numtouch != b->numtouch || a->groundentity != b->groundentity
		|| a->viewheight != b->viewheight || a->watertype != b->watertype || a->waterlevel != b->waterlevel
		|| a->footsteptype != b->footsteptype || a->wall_collision != b->wall_collision)
		return false;
	for (i = 0; i < MAXTOUCH; i++)
		if (a->touchents[i] != b->touchents[i])
			return false;
	return Test_SameVec (a->viewangles, b->viewangles) && Test_SameVec (a->mins, b->mins) && Test_SameVec (a->maxs, b->maxs);
}

static void Test_Pmove (pmove_t *pm)
{
	memset (pm, 0, sizeof(*pm));
	pm->s.pm_type = PM_NORMAL;
	pm->s.origin[0] = 16;
	pm->s.origin[1] = -8;
	pm->s.origin[2] = 200;
	pm->s.velocity[0] = 300;
	pm->s.pm_flags = PMF_ON_GROUND;
	pm->s.gravity = 800;
	pm->s.delta_angles[1] = -1000;
	pm->s.runscale = 100;
	pm->cmd.msec = 16;
	pm->trace = World_Trace;
	pm->pointcontents = World_PointContents;
	world_traces = world_points = 0;
	world_escape = false;
	world_empty = 0;
}

static movecode_t *Test_Open (const byte *data, int length)
{
	char		why[256] = "";
	movecode_t	*m = Movecode_Open (data, length, why, sizeof(why));

	TEST_ASSERT_ (m != NULL, "open: %s", why);
	return m;
}

#define OPEN(module)	Test_Open (module, sizeof(module))

// a step with world (NULL: none) that must be refused with why: pm and step left as they were
static void Test_RefusedIn (movecode_t *m, pmove_t *pm, const pmworld_t *world, const char *expect)
{
	pmstep_t	step, stepbefore;
	pmove_t		before = *pm;
	char		why[256] = "";

	memset (&step, 0x55, sizeof(step));
	step.wide = NULL;
	stepbefore = step;
	TEST_CHECK (!Movecode_Run (m, pm, &step, NULL, world, why, sizeof(why)));
	TEST_CHECK_ (strstr (why, expect) != NULL, "reason \"%s\" has \"%s\"", why, expect);
	TEST_CHECK (Test_SameStep (pm, &before));
	TEST_CHECK (step.snap_nearest == stepbefore.snap_nearest && Test_SameVec (step.vehicle_vec, stepbefore.vehicle_vec));
}

static void Test_Refused (movecode_t *m, pmove_t *pm, const char *expect)
{
	Test_RefusedIn (m, pm, NULL, expect);
}

static qboolean Test_RunIn (movecode_t *m, pmove_t *pm, const pmworld_t *world)
{
	pmstep_t	step;
	char		why[256] = "";
	qboolean	ran;

	memset (&step, 0, sizeof(step));
	ran = Movecode_Run (m, pm, &step, NULL, world, why, sizeof(why));
	TEST_CHECK_ (ran, "run: %s", why);
	return ran;
}

static qboolean Test_Run (movecode_t *m, pmove_t *pm)
{
	return Test_RunIn (m, pm, NULL);
}

// ---- the tests ----

// a module's stored file is named by the hex of its hash's first bytes
static void test_store_path (void)
{
	byte	hash[SHA256_BYTES];
	char	path[MAX_QPATH];
	int		i;

	for (i = 0; i < SHA256_BYTES; i++)
		hash[i] = (byte)(i * 11);
	Movecode_StorePath (hash, path, sizeof(path));
	TEST_CHECK (!strcmp (path, "kpmove/000b16212c37424d58636e79848f9aa5b0bbc6d1dce7f2fd.wasm"));
	TEST_MSG ("%s", path);
}

static void test_check_valid (void)
{
	static const struct { const char *name; const byte *data; int length; } valid[] = {
		{ "copy", mod_copy, sizeof(mod_copy) },
		{ "trace", mod_trace, sizeof(mod_trace) },
		{ "oriented trace alone", mod_otrace_alone, sizeof(mod_otrace_alone) },
		{ "all three host calls", mod_import_all3, sizeof(mod_import_all3) },
		{ "sphere trace alone", mod_strace_alone, sizeof(mod_strace_alone) },
		{ "all four host calls", mod_import_all4, sizeof(mod_import_all4) },
		{ "poke", mod_poke, sizeof(mod_poke) },
		{ "count", mod_count, sizeof(mod_count) },
		{ "recurse", mod_recurse, sizeof(mod_recurse) },
		{ "custom and table", mod_custom_table, sizeof(mod_custom_table) },
		{ "locals at the limit", mod_locals_max, sizeof(mod_locals_max) },
	};
	char	why[256];
	int		i;

	for (i = 0; i < (int)(sizeof(valid) / sizeof(valid[0])); i++)
	{
		why[0] = 0;
		TEST_CHECK_ (Movecode_Check (valid[i].data, valid[i].length, NULL, why, sizeof(why)), "%s: %s", valid[i].name, why);
	}
}

static void test_check_refusals (void)
{
	char	why[256];
	int		i;

	for (i = 0; i < (int)(sizeof(refusals) / sizeof(refusals[0])); i++)
	{
		why[0] = 0;
		TEST_CHECK_ (!Movecode_Check (refusals[i].data, refusals[i].length, NULL, why, sizeof(why)), "%s refused", refusals[i].name);
		TEST_CHECK_ (!strcmp (why, refusals[i].why), "%s: \"%s\"", refusals[i].name, why);
	}
	TEST_CHECK (!Movecode_Check (NULL, 0, NULL, why, sizeof(why)));
	TEST_CHECK (!strcmp (why, "not a WebAssembly 1.0 module"));
	// a reason is cut to the buffer and terminated
	TEST_CHECK (!Movecode_Check (ref_import_foo, sizeof(ref_import_foo), NULL, why, 7));
	TEST_CHECK (!strcmp (why, "import"));
}

static void test_check_too_big (void)
{
	byte	*data = calloc (1, KPM_MAX_FILE + 1);
	char	why[256] = "";

	TEST_ASSERT (data != NULL);
	memcpy (data, mod_copy, sizeof(mod_copy));
	TEST_CHECK (!Movecode_Check (data, KPM_MAX_FILE + 1, NULL, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "1048577 bytes, over the limit of 1048576"), "%s", why);
	free (data);
}

static void test_open_refused (void)
{
	int		blocks = fake_zone_blocks;
	char	why[256] = "";

	TEST_CHECK (!Movecode_Open (ref_import_foo, sizeof(ref_import_foo), why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "import env.foo is not a movement host call"), "%s", why);
	TEST_CHECK (fake_zone_blocks == blocks);
}

static void test_open_runtime_refuses (void)
{
	int		blocks = fake_zone_blocks;
	char	why[256] = "";

	TEST_CHECK (Movecode_Check (mod_bad_code, sizeof(mod_bad_code), NULL, why, sizeof(why)));
	TEST_CHECK (!Movecode_Open (mod_bad_code, sizeof(mod_bad_code), why, sizeof(why)));
	TEST_CHECK_ (strstr (why, "type mismatch") != NULL, "%s", why);
	TEST_CHECK (fake_zone_blocks == blocks);
}

static void test_open_io_range (void)
{
	int			blocks = fake_zone_blocks;
	char		why[256] = "";
	movecode_t	*m = OPEN (mod_io_last);

	Movecode_Close (m);
	TEST_CHECK (!Movecode_Open (mod_io_past, sizeof(mod_io_past), why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "kp_io_offset gave 65105: the 432 bytes of the records do not fit in the memory of 65536"),
		"%s", why);
	TEST_CHECK (fake_zone_blocks == blocks);
}

static void test_run_copy (void)
{
	int			blocks = fake_zone_blocks;
	movecode_t	*m = OPEN (mod_copy);
	pmove_t		pm, before;

	Test_Pmove (&pm);
	pm.numtouch = 5;
	pm.groundentity = BOX;
	pm.viewheight = 22;
	before = pm;
	if (Test_Run (m, &pm))
	{
		TEST_CHECK (Test_SameState (&pm.s, &before.s));
		TEST_CHECK (pm.numtouch == 0 && pm.groundentity == NULL && pm.viewheight == 0);
		TEST_CHECK (world_traces == 0);
	}
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// the trace module on the floor and on the box: the ground entity is the trace's entity, through its token
static void test_run_trace (void)
{
	movecode_t	*m = OPEN (mod_trace);
	pmove_t		pm;

	Test_Pmove (&pm);
	pm.cmd.angles[1] = 2048;				// the record at 2048
	pm.cmd.forwardmove = sizeof(kpm_trace_t);
	if (Test_Run (m, &pm))
	{
		TEST_CHECK (pm.groundentity == WORLD);
		TEST_CHECK_ (pm.viewheight == 0.3125f, "fraction %g", pm.viewheight);	// (64 - 24) / 128
		TEST_CHECK (pm.watertype == CONTENTS_SOLID);
		TEST_CHECK (pm.s.origin[0] == 16 && pm.s.origin[2] == 200 && world_traces == 1);
	}
	Test_Pmove (&pm);
	pm.s.origin[0] = 150;
	pm.cmd.angles[1] = 2048;
	pm.cmd.forwardmove = sizeof(kpm_trace_t);
	if (Test_Run (m, &pm))
	{
		TEST_CHECK (pm.groundentity == BOX);
		TEST_CHECK_ (pm.viewheight == 0.0625f, "fraction %g", pm.viewheight);	// (40 - 32) / 128
	}
	// a trace that hits nothing: a token when the world names an entity for it (the server's), else 0 (the client's)
	Test_Pmove (&pm);
	pm.cmd.angles[1] = 2048;
	pm.cmd.forwardmove = sizeof(kpm_trace_t);
	world_empty = 2;
	if (Test_Run (m, &pm))
		TEST_CHECK (pm.groundentity == WORLD && pm.viewheight == 1);
	Test_Pmove (&pm);
	pm.cmd.angles[1] = 2048;
	pm.cmd.forwardmove = sizeof(kpm_trace_t);
	world_empty = 1;
	if (Test_Run (m, &pm))
		TEST_CHECK (pm.groundentity == NULL && pm.viewheight == 1);
	Movecode_Close (m);
}

// each refused output: written at io.out + forwardmove as (angles[0] << 16) | angles[1]
static void test_run_bad_output (void)
{
	static const struct { int offset; int high, low; const char *why; } cases[] = {
		{ 200, 0x7FC0, 0, "kp_move wrote viewheight that is not a finite number" },		// NaN
		{ 188, 0x7F80, 0, "kp_move wrote viewangles that is not a finite number" },		// infinity
		{ 248 + 8, 0xFF80, 0, "kp_move wrote vehicle_vec that is not a finite number" },	// -infinity
		{ 4, 0, 40000, "kp_move wrote s.origin 40000 (-32768 to 32767)" },
		{ 40, -1, -32769, "kp_move wrote s.delta_angles -32769 (-32768 to 32767)" },
		{ 0, 0, 10, "kp_move wrote s.pm_type 10: not PM_NORMAL to PM_FREEZE or a mode the module declares" },
		{ 28, 0, 256, "kp_move wrote s.pm_flags 256 (0 to 255)" },
		{ 56, 0, 33, "kp_move wrote numtouch 33 (0 to 32)" },
		{ 56, 0, 1, "kp_move wrote a touched entity 0: the step's traces gave 0 tokens" },
		{ 228, 0, 1, "kp_move wrote groundentity 1: the step's traces gave 0 tokens" },
		{ 236, 0, 4, "kp_move wrote waterlevel 4 (0 to 3)" },
		{ 240, 0, 9, "kp_move wrote footsteptype 9 (0 to 8)" },
		{ 240, -1, -1, "kp_move wrote footsteptype -1 (0 to 8)" },
		{ 244, 0, 2, "kp_move wrote wall_collision 2 (0 to 1)" },
		{ 188, 0x43C8, 0, "kp_move wrote viewangles 400 (-360 to 360)" },				// 400.0f
		{ 216, 0xC59C, 0x4000, "kp_move wrote maxs -5000 (-4096 to 4096)" },			// -5000.0f
		{ 248, 0x43B5, 0x0080, "kp_move wrote vehicle_vec 362.004 (-360 to 360)" },	// 362.00391f
	};
	int			blocks = fake_zone_blocks;
	movecode_t	*m = OPEN (mod_poke);
	pmove_t		pm;
	int			i;

	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		Test_Pmove (&pm);
		pm.cmd.forwardmove = (short)cases[i].offset;
		pm.cmd.angles[0] = (short)cases[i].high;
		pm.cmd.angles[1] = (short)cases[i].low;
		TEST_CASE_ ("%d", i);
		Test_Refused (m, &pm, cases[i].why);
	}
	// and a value in range goes through
	Test_Pmove (&pm);
	pm.cmd.forwardmove = 236;
	pm.cmd.angles[1] = 3;
	if (Test_Run (m, &pm))
		TEST_CHECK (pm.waterlevel == 3);
	Test_Pmove (&pm);
	pm.cmd.forwardmove = 240;
	pm.cmd.angles[1] = 8;
	if (Test_Run (m, &pm))
		TEST_CHECK (pm.footsteptype == 8);
	Test_Pmove (&pm);
	pm.cmd.forwardmove = 216;
	pm.cmd.angles[0] = (short)0x4580;		// 4096.0f
	if (Test_Run (m, &pm))
		TEST_CHECK (pm.maxs[0] == 4096);
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// a record pair outside the memory or of the wrong length traps before the world is asked
static void test_run_bad_pair (void)
{
	static const struct { uint32_t offset; int length; } cases[] = {
		{ 0xFFFFFFF0u, 60 },			// wraps in 32 bits
		{ 2048, 59 },
		{ 2048, 61 },
		{ 65536 - 59, 60 },				// one byte past the memory
		{ 65536, 60 },
	};
	movecode_t	*m = OPEN (mod_trace);
	pmove_t		pm;
	int			i;

	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		Test_Pmove (&pm);
		pm.cmd.angles[0] = (short)(cases[i].offset >> 16);
		pm.cmd.angles[1] = (short)(cases[i].offset & 0xFFFF);
		pm.cmd.forwardmove = (short)cases[i].length;
		TEST_CASE_ ("%u, %d", cases[i].offset, cases[i].length);
		Test_Refused (m, &pm, "kp_trace: a record of ");
		TEST_CHECK (world_traces == 0);
	}
	// the last record that fits
	Test_Pmove (&pm);
	pm.cmd.angles[1] = (short)(65536 - 60);
	pm.cmd.forwardmove = sizeof(kpm_trace_t);
	if (Test_Run (m, &pm))
		TEST_CHECK (pm.groundentity == WORLD);
	Movecode_Close (m);
}

// KPM_MAX_TOKENS traces that hit an entity are answered; the next one traps without a trace
static void test_run_tokens (void)
{
	movecode_t	*m = OPEN (mod_trace);
	pmove_t		pm;

	Test_Pmove (&pm);
	pm.cmd.angles[1] = 2048;
	pm.cmd.forwardmove = sizeof(kpm_trace_t);
	pm.cmd.upmove = KPM_MAX_TOKENS;
	if (Test_Run (m, &pm))
		TEST_CHECK (pm.groundentity == WORLD && world_traces == KPM_MAX_TOKENS);
	Test_Pmove (&pm);
	pm.cmd.angles[1] = 2048;
	pm.cmd.forwardmove = sizeof(kpm_trace_t);
	pm.cmd.upmove = KPM_MAX_TOKENS + 1;
	Test_Refused (m, &pm, "kp_trace: the step's 4096 entity tokens are used up");
	TEST_CHECK (world_traces == KPM_MAX_TOKENS);
	Movecode_Close (m);
}

// every step sees the first memory image and stack pointer, whatever the step before wrote
static void test_run_restores (void)
{
	movecode_t	*m = OPEN (mod_count);
	pmove_t		pm;
	int			i;

	for (i = 0; i < 3; i++)
	{
		Test_Pmove (&pm);
		if (Test_Run (m, &pm))
		{
			TEST_CHECK_ (pm.s.pm_time == 1, "step %d: word %d", i, pm.s.pm_time);
			TEST_CHECK_ (pm.s.origin[0] == (65536 - 16) / 16, "step %d: stack pointer / 16 = %d", i, pm.s.origin[0]);
		}
	}
	Movecode_Close (m);
}

static void test_run_recursion (void)
{
	movecode_t	*m = OPEN (mod_recurse);
	pmove_t		pm;

	Test_Pmove (&pm);
	pm.cmd.buttons = 1;
	Test_Refused (m, &pm, "stack overflow");
	Test_Pmove (&pm);
	Test_Run (m, &pm);
	Movecode_Close (m);
}

// a module's own functions of 32 locals call each other KPM_MIN_CALL_DEPTH deep; far deeper traps
static void test_run_call_depth (void)
{
	movecode_t	*m = OPEN (mod_depth);
	pmove_t		pm;

	Test_Pmove (&pm);
	pm.cmd.forwardmove = KPM_MIN_CALL_DEPTH;
	Test_Run (m, &pm);
	Test_Pmove (&pm);
	pm.cmd.forwardmove = 30000;
	Test_Refused (m, &pm, "stack overflow");
	Movecode_Close (m);
}

// a step whose first trace leaves by longjmp, as the engine's error path leaves through a world callback
static void Test_Abandon (movecode_t *m, pmove_t *pm)
{
	pmstep_t	step;
	char		why[256];

	memset (&step, 0, sizeof(step));
	world_escape = true;
	if (setjmp (world_jump))
		return;
	Movecode_Run (m, pm, &step, NULL, NULL, why, sizeof(why));
	TEST_CHECK_ (false, "the step returned: %s", why);
}

// steps abandoned in the middle: each next step runs in a new instance, and gives what the first step gave
static void test_run_abandoned (void)
{
	int			blocks = fake_zone_blocks;
	movecode_t	*m = OPEN (mod_trace);
	pmove_t		pm, reference;
	int			i;

	Test_Pmove (&reference);
	reference.cmd.angles[1] = 2048;
	reference.cmd.forwardmove = sizeof(kpm_trace_t);
	Test_Run (m, &reference);
	for (i = 0; i < 1000; i++)
	{
		pm = reference;
		Test_Abandon (m, &pm);
	}
	Test_Pmove (&pm);
	pm.cmd.angles[1] = 2048;
	pm.cmd.forwardmove = sizeof(kpm_trace_t);
	if (Test_Run (m, &pm))
		TEST_CHECK (Test_SameStep (&pm, &reference));

	// and an instance left in a step closes
	Test_Abandon (m, &pm);
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// the runtime's build refuses an instruction past WebAssembly 1.0 at load, and traps an indirect call of another type
static void test_runtime_features (void)
{
	movecode_t	*m;
	pmove_t		pm;
	char		why[256] = "";

	TEST_CHECK (Movecode_Check (mod_bulk, sizeof(mod_bulk), NULL, why, sizeof(why)));
	TEST_CHECK (!Movecode_Open (mod_bulk, sizeof(mod_bulk), why, sizeof(why)));
	TEST_CHECK_ (strstr (why, "unsupported opcode fc 0b") != NULL, "bulk memory: %s", why);
	m = OPEN (mod_indirect);
	Test_Pmove (&pm);
	Test_Refused (m, &pm, "type mismatch");
	Movecode_Close (m);
}

// value as argument arg of m's host call: the step runs and asks the world once, or is refused with refusal before the
// world is asked
static void Test_Argument (movecode_t *m, int arg, float value, const char *refusal)
{
	pmove_t		pm;
	uint32_t	bits;

	memcpy (&bits, &value, sizeof(bits));
	Test_Pmove (&pm);
	pm.cmd.buttons = (byte)arg;
	pm.cmd.angles[0] = (short)(bits >> 16);
	pm.cmd.angles[1] = (short)(bits & 0xFFFF);
	if (!refusal)
	{
		Test_Run (m, &pm);
		TEST_CHECK_ (world_traces + world_points == 1, "argument %d, %g: the world asked %d times", arg, value,
			world_traces + world_points);
		return;
	}
	Test_Refused (m, &pm, refusal);
	TEST_CHECK_ (world_traces + world_points == 0, "argument %d, %g: the world asked %d times", arg, value,
		world_traces + world_points);
}

// every argument of a host call at its limits and the next floats past them, NaN and the infinities
static void Test_Arguments (movecode_t *m, int arg, float limit, const char *refusal)
{
	Test_Argument (m, arg, limit, NULL);
	Test_Argument (m, arg, -limit, NULL);
	Test_Argument (m, arg, nextafterf (limit, INFINITY), refusal);
	Test_Argument (m, arg, nextafterf (-limit, -INFINITY), refusal);
	Test_Argument (m, arg, NAN, refusal);
	Test_Argument (m, arg, INFINITY, refusal);
	Test_Argument (m, arg, -INFINITY, refusal);
}

// a host call's coordinates are accepted to KPM_MAX_COORD from 0 and a trace's box values to KPM_MAX_EXTENT; any other
// value traps the call before the world is asked
static void test_run_argument_range (void)
{
	static const char	*trace_coord = "kp_trace: a coordinate that is not a number from -268435456 to 268435456";
	static const char	*trace_box = "kp_trace: a box value that is not a number from -4096 to 4096";
	movecode_t			*m = OPEN (mod_range_trace);
	int					arg;

	for (arg = 0; arg < 12; arg++)
		if (arg >= 3 && arg < 9)
			Test_Arguments (m, arg, KPM_MAX_EXTENT, trace_box);
		else
			Test_Arguments (m, arg, KPM_MAX_COORD, trace_coord);
	Movecode_Close (m);
	m = OPEN (mod_range_point);
	for (arg = 0; arg < 3; arg++)
		Test_Arguments (m, arg, KPM_MAX_COORD,
			"kp_pointcontents: a coordinate that is not a number from -268435456 to 268435456");
	Movecode_Close (m);
}

// ---- the oriented trace ----

// kp_move copies the state, then
//   - traces (as mod_trace does, without a loop) cmd.upmove times into the record at 4096,
//   - calls kp_trace_oriented with the pair (ANGLES_WORD, cmd.forwardmove),
//   - writes the answer's ent as groundentity and its fraction as viewheight,
//   - and writes as watertype the number of words that differ from the copy at OTRACE_COPY, in the record's first
//     OTRACE_QUERY bytes and in the 16 bytes after the record at OTRACE_AT.
// The module's data is two copies of one record, built by Otrace_Module.
#define OTRACE_AT		2048			// where the module's record is, unless a test moves it
#define OTRACE_COPY		8192			// the copy of the record kept as it was
#define OTRACE_QUERY	88				// offsetof (kpm_trace_oriented_t, out)
#define OTRACE_LEFT		65388			// the last place a record fits: 65536 - sizeof (kpm_trace_oriented_t)

// local 3 += the k-th word after the record at OTRACE_AT differs from the copy's
#define OTRACE_AFTER(k) \
	0x20, 0x03, CONST0, LOAD (LEB2 (OTRACE_AT + 148 + 4 * (k))), CONST0, LOAD (LEB2 (OTRACE_COPY + 148 + 4 * (k))), \
	0x47, 0x6A, 0x21, 0x03

static const byte mod_otrace_head[] = {
	HEADER, TYPES_ALL3,
	SECTION (2, 0x02, NAME_ENV, NAME_TRACE, 0x00, 0x02, NAME_ENV, NAME_TRACE_ORIENTED, 0x00, 0x04),
	FUNCTIONS_FULL, MEMORY_ONE,
	SECTION (7, 0x03, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x02, NAME_MOVE, 0x00, 0x03),
	SECTION (10, 0x02, BODY_IO, BODY (
		0x01, 0x04, I32,								// locals 0 (a counter), 1 (the offset), 2 (an index), 3
		COPY_STATE,
		ANGLES_WORD, 0x21, 0x01,						// local 1 = the record's offset
		CONST0, 0x21, 0x00,								// local 0 = 0
		0x02, 0x40, 0x03, 0x40,							// block, loop
			0x20, 0x00, CONST0, LOAD (IO_IN_UPMOVE), 0x4E, 0x0D, 0x01,		// leave when local 0 >= cmd.upmove
			CONST0, LOAD (IO_IN_ORIGIN0), 0xB2, F32_0, F32_64,
			F32_MINUS16, F32_MINUS16, F32_MINUS24, F32_16, F32_16, F32_32,
			CONST0, LOAD (IO_IN_ORIGIN0), 0xB2, F32_0, F32_MINUS64,
			0x41, 0x80, 0x20, 0x41, 0x3C,				// the record at 4096, 60 bytes
			0x10, 0x00,									// call kp_trace
			0x20, 0x00, 0x41, 0x01, 0x6A, 0x21, 0x00,	// local 0 += 1
			0x0C, 0x00,
		0x0B, 0x0B,
		0x20, 0x01, CONST0, LOAD (IO_IN_FORWARD), 0x10, 0x01,			// call kp_trace_oriented
		CONST0, 0x20, 0x01, LOAD (LEB2 (144)), STORE (IO_OUT_GROUND),		// groundentity = out.ent
		CONST0, 0x20, 0x01, F32_LOAD (LEB2 (96)), F32_STORE (IO_OUT_VIEWHEIGHT),	// viewheight = out.fraction
		CONST0, 0x21, 0x02,								// local 2 = 0
		0x03, 0x40,										// loop
			0x20, 0x03,
			0x20, 0x01, 0x20, 0x02, 0x6A, LOAD (0x00),	// the record's word
			0x20, 0x02, LOAD (LEB2 (OTRACE_COPY)),		// the copy's word
			0x47, 0x6A, 0x21, 0x03,						// local 3 += they differ
			0x20, 0x02, 0x41, 0x04, 0x6A, 0x22, 0x02,	// local 2 += 4
			0x41, 0xD8, 0x00, 0x48, 0x0D, 0x00,			// again while local 2 < OTRACE_QUERY
		0x0B,
		OTRACE_AFTER (0), OTRACE_AFTER (1), OTRACE_AFTER (2), OTRACE_AFTER (3),
		CONST0, 0x20, 0x03, STORE (IO_OUT_WATERTYPE),
		0x0B)) };

_Static_assert (OTRACE_QUERY == offsetof (kpm_trace_oriented_t, out)
	&& OTRACE_LEFT + sizeof(kpm_trace_oriented_t) == 65536,
	"the oriented trace test module's record");

// the module with rec in its memory at at, and its copy at OTRACE_COPY, into data; the module's length
static int Otrace_Module (byte *data, const kpm_trace_oriented_t *rec, uint32_t at)
{
	const uint32_t	places[2] = { at, OTRACE_COPY };
	byte			*p = data + sizeof(mod_otrace_head);
	int				i;

	memcpy (data, mod_otrace_head, sizeof(mod_otrace_head));
	*p++ = 11;										// the data section: two segments of one record
	*p++ = 0x80 | ((1 + 2 * (6 + 2 + sizeof(*rec))) & 0x7F);
	*p++ = (1 + 2 * (6 + 2 + sizeof(*rec))) >> 7;
	*p++ = 2;
	for (i = 0; i < 2; i++)
	{
		*p++ = 0x00;								// memory 0
		*p++ = 0x41;								// i32.const, in three bytes
		*p++ = 0x80 | (places[i] & 0x7F);
		*p++ = 0x80 | ((places[i] >> 7) & 0x7F);
		*p++ = (places[i] >> 14) & 0x3F;
		*p++ = 0x0B;
		*p++ = 0x80 | (sizeof(*rec) & 0x7F);
		*p++ = sizeof(*rec) >> 7;
		memcpy (p, rec, sizeof(*rec));
		p += sizeof(*rec);
	}
	return (int)(p - data);
}

// the module with rec at at; the test stops when it does not open
static movecode_t *Otrace_Open (const kpm_trace_oriented_t *rec, uint32_t at)
{
	byte		data[2048];
	char		why[256] = "";
	movecode_t	*m = Movecode_Open (data, Otrace_Module (data, rec, at), why, sizeof(why));

	TEST_ASSERT_ (m != NULL, "open: %s", why);
	return m;
}

// word i of the record's floats (start, end, mins, maxs, axes: 0 to 20) set to f
static void Otrace_Set (kpm_trace_oriented_t *rec, int i, float f)
{
	memcpy ((byte *)rec + 4 * i, &f, sizeof(f));
}

// a valid record: a box from (0, 0, 64) to (0, 0, -64), mins -16 -16 -24, maxs 16 16 32, the upright axes
static void Otrace_Base (kpm_trace_oriented_t *rec)
{
	static const float	values[21] = { 0, 0, 64, 0, 0, -64, -16, -16, -24, 16, 16, 32, 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	int					i;

	memset (rec, 0, sizeof(*rec));
	for (i = 0; i < 21; i++)
		Otrace_Set (rec, i, values[i]);
	rec->mask = CONTENTS_SOLID | CONTENTS_WINDOW | CONTENTS_MONSTER;
}

// the command: the record at offset of length bytes, and upmove traces before the oriented one
static void Otrace_Pmove (pmove_t *pm, uint32_t offset, int length, int traces)
{
	Test_Pmove (pm);
	pm->cmd.angles[0] = (short)(offset >> 16);
	pm->cmd.angles[1] = (short)(offset & 0xFFFF);
	pm->cmd.forwardmove = (short)length;
	pm->cmd.upmove = (short)traces;
}

// ---- the world of the oriented traces: it keeps its arguments and answers the first call a hit on the box ----

static struct
{
	int			calls;
	vec3_t		start, end;
	cmobox_t	box;
	int			mask, mover;
} otw;

static csurface_t	otw_surface = { "box", 7, 0 };

static trace_t World_Oriented (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	trace_t		tr;

	otw.calls++;
	VectorCopy (start, otw.start);
	VectorCopy (end, otw.end);
	otw.box = *shape->box;
	otw.mask = mask;
	otw.mover = mover;
	memset (&tr, 0, sizeof(tr));
	tr.fraction = 1;
	VectorCopy (end, tr.endpos);
	tr.surface = &world_surface;
	if (otw.calls == 1)
	{
		tr.fraction = 0.25f;
		VectorSet (tr.endpos, 1, 2, 3);
		VectorSet (tr.plane.normal, 0, 0, 1);
		tr.plane.dist = 32;
		tr.contents = CONTENTS_SOLID;
		tr.surface = &otw_surface;
		tr.ent = BOX;
	}
	return tr;
}

static const pmworld_t	otw_world = { World_Oriented, 7 };

// rec at at and the command pm: run in otw_world with the world fresh. expect NULL: the step runs and the world is
// asked once; else it is refused with a reason that has expect, and the world is not asked
static void Otrace_Try (const kpm_trace_oriented_t *rec, uint32_t at, pmove_t *pm, const char *expect)
{
	movecode_t	*m = Otrace_Open (rec, at);

	memset (&otw, 0, sizeof(otw));
	if (!expect)
	{
		Test_RunIn (m, pm, &otw_world);
		TEST_CHECK_ (otw.calls == 1, "the world was asked %d times", otw.calls);
	}
	else
	{
		Test_RefusedIn (m, pm, &otw_world, expect);
		TEST_CHECK_ (otw.calls == 0, "the world was asked %d times", otw.calls);
	}
	Movecode_Close (m);
}

// the same with the record in its usual place, of its size, and no trace before it
static void Otrace_Plain (const kpm_trace_oriented_t *rec, const char *expect)
{
	pmove_t		pm;

	Otrace_Pmove (&pm, OTRACE_AT, sizeof(*rec), 0);
	Otrace_Try (rec, OTRACE_AT, &pm, expect);
}

// the bits of n floats are the same
static qboolean Otrace_SameBits (const float *a, const float *b, int n)
{
	uint32_t	x, y;
	int			i;

	for (i = 0; i < n; i++)
	{
		memcpy (&x, &a[i], sizeof(x));
		memcpy (&y, &b[i], sizeof(y));
		if (x != y)
			return false;
	}
	return true;
}

// the record as the module wrote it reaches the world as written, in bits; only out is written; the answer is the
// world's, and its entity is a token the step can use as the ground
static void test_run_otrace (void)
{
	kpm_trace_oriented_t	rec;
	movecode_t				*m;
	pmove_t					pm;

	Otrace_Base (&rec);
	rec.start[0] = 1.5f;
	rec.end[1] = -3.25f;
	rec.mins[2] = -7;
	rec.axis[1][0] = -1;
	rec.axis[1][1] = 0;
	rec.axis[1][2] = 0;
	rec.axis[0][0] = 0;
	rec.axis[0][1] = 1;
	rec.mask = -1;
	m = Otrace_Open (&rec, OTRACE_AT);
	memset (&otw, 0, sizeof(otw));

	Otrace_Pmove (&pm, OTRACE_AT, sizeof(rec), 0);
	if (Test_RunIn (m, &pm, &otw_world))
	{
		TEST_CHECK (otw.calls == 1);
		TEST_CHECK (Otrace_SameBits (otw.start, rec.start, 3) && Otrace_SameBits (otw.end, rec.end, 3));
		TEST_CHECK (Otrace_SameBits (otw.box.mins, rec.mins, 3) && Otrace_SameBits (otw.box.maxs, rec.maxs, 3));
		TEST_CHECK (Otrace_SameBits (otw.box.axis[0], rec.axis[0], 9));
		TEST_CHECK_ (otw.mask == -1 && otw.mover == 7, "mask %d, mover %d", otw.mask, otw.mover);
		TEST_CHECK_ (pm.watertype == 0, "%d words before out or just after the record changed", pm.watertype);
		TEST_CHECK (pm.groundentity == BOX);
		TEST_CHECK_ (pm.viewheight == 0.25f, "fraction %g", pm.viewheight);
		TEST_CHECK (Movecode_Traces (m)->traces == 1);
		TEST_CHECK (Test_SameVec (Movecode_Traces (m)->last.mins, rec.mins));
		TEST_CHECK (Test_SameVec (Movecode_Traces (m)->last.maxs, rec.maxs));
		TEST_CHECK (Test_SameVec (Movecode_Traces (m)->last.start, rec.start));
	}

	// the second answer is a miss: no entity, the whole way
	Otrace_Pmove (&pm, OTRACE_AT, sizeof(rec), 0);
	if (Test_RunIn (m, &pm, &otw_world))
	{
		TEST_CHECK (otw.calls == 2 && pm.groundentity == NULL && pm.viewheight == 1 && pm.watertype == 0);
		TEST_CHECK (Movecode_Traces (m)->traces == 1 && !Movecode_Traces (m)->stopped);
	}

	// the token follows kp_trace's: the box is the step's second token after a trace that hit the world
	Otrace_Pmove (&pm, OTRACE_AT, sizeof(rec), 1);
	otw.calls = 0;
	if (Test_RunIn (m, &pm, &otw_world))
	{
		TEST_CHECK (pm.groundentity == BOX && world_traces == 1);
		TEST_CHECK (Movecode_Traces (m)->traces == 2 && Movecode_Traces (m)->stopped);
	}
	Movecode_Close (m);
}

// the checks in the header's order, with the world asked only when all pass
static void test_run_otrace_pair (void)
{
	static const struct { uint32_t offset; int length; const char *expect; } cases[] = {
		{ OTRACE_AT, sizeof(kpm_trace_oriented_t), NULL },
		{ OTRACE_LEFT, sizeof(kpm_trace_oriented_t), NULL },			// the last record that fits
		{ OTRACE_LEFT + 1, sizeof(kpm_trace_oriented_t), "kp_trace_oriented: a record of 148 bytes at 65389" },
		{ 0xFFFFFFF0u, sizeof(kpm_trace_oriented_t), "kp_trace_oriented: a record of " },	// wraps in 32 bits
		{ 65536, sizeof(kpm_trace_oriented_t), "kp_trace_oriented: a record of " },
		{ OTRACE_AT, sizeof(kpm_trace_oriented_t) - 1, "kp_trace_oriented: a record of 147 bytes at 2048" },
		{ OTRACE_AT, sizeof(kpm_trace_oriented_t) + 1, "kp_trace_oriented: a record of 149 bytes at 2048" },
		{ OTRACE_AT, 0, "kp_trace_oriented: a record of 0 bytes" },
	};
	kpm_trace_oriented_t	rec;
	pmove_t					pm;
	int						i;

	Otrace_Base (&rec);
	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		TEST_CASE_ ("%u, %d", cases[i].offset, cases[i].length);
		Otrace_Pmove (&pm, cases[i].offset, cases[i].length, 0);
		Otrace_Try (&rec, cases[i].offset == OTRACE_LEFT ? OTRACE_LEFT : OTRACE_AT, &pm, cases[i].expect);
	}
}

// the budget of tokens is shared with kp_trace: the last token is the oriented trace's, and one more traps
static void test_run_otrace_tokens (void)
{
	kpm_trace_oriented_t	rec;
	pmove_t					pm;

	Otrace_Base (&rec);
	Otrace_Pmove (&pm, OTRACE_AT, sizeof(rec), KPM_MAX_TOKENS - 1);
	Otrace_Try (&rec, OTRACE_AT, &pm, NULL);
	Otrace_Pmove (&pm, OTRACE_AT, sizeof(rec), KPM_MAX_TOKENS);
	Otrace_Try (&rec, OTRACE_AT, &pm, "kp_trace_oriented: the step's 4096 entity tokens are used up");
}

// the reasons of the values the checks refuse: a coordinate, a box value, an axis component
#define REASON_COORD	"kp_trace_oriented: a coordinate that is not a number from -268435456 to 268435456"
#define REASON_BOX		"kp_trace_oriented: a box value that is not a number from -4096 to 4096"
#define REASON_AXIS		"kp_trace_oriented: an axis component that is not a number from -2 to 2"
#define REASON_ORDER	"kp_trace_oriented: mins["
#define REASON_AXES		"kp_trace_oriented: the axes are not of unit length and at right angles within 0.000244141"

static const char *Otrace_Reason (int word)
{
	return word < 6 ? REASON_COORD : word < 12 ? REASON_BOX : REASON_AXIS;
}

// a record with word i set to value: the step runs, or is refused with expect
static void Otrace_Word (int i, float value, const char *expect)
{
	kpm_trace_oriented_t	rec;

	Otrace_Base (&rec);
	Otrace_Set (&rec, i, value);
	TEST_CASE_ ("word %d, %g", i, value);
	Otrace_Plain (&rec, expect);
}

// every coordinate and box value at its limit passes and past it traps; NaN and the infinities trap in every member
static void test_run_otrace_ranges (void)
{
	int		i;

	for (i = 0; i < 12; i++)
	{
		float	limit = i < 6 ? KPM_MAX_COORD : KPM_MAX_EXTENT;

		// a min at the top of the range, or a max at the bottom of it, is a number but not under its max
		Otrace_Word (i, -limit, i >= 9 ? REASON_ORDER : NULL);
		Otrace_Word (i, limit, i >= 6 && i < 9 ? REASON_ORDER : NULL);
		Otrace_Word (i, nextafterf (limit, INFINITY), Otrace_Reason (i));
		Otrace_Word (i, nextafterf (-limit, -INFINITY), Otrace_Reason (i));
	}
	for (i = 0; i < 21; i++)
	{
		Otrace_Word (i, NAN, Otrace_Reason (i));
		Otrace_Word (i, INFINITY, Otrace_Reason (i));
		Otrace_Word (i, -INFINITY, Otrace_Reason (i));
	}
}

// a step with the fault pair (a record with two faults, a pair, a number of traces before it, a world) is refused with
// expect, the earlier check's reason, and the world is not asked
static void Otrace_Fault (const kpm_trace_oriented_t *rec, int length, int traces, const pmworld_t *world,
	const char *expect)
{
	movecode_t	*m = Otrace_Open (rec, OTRACE_AT);
	pmove_t		pm;

	Otrace_Pmove (&pm, OTRACE_AT, length, traces);
	memset (&otw, 0, sizeof(otw));
	Test_RefusedIn (m, &pm, world, expect);
	TEST_CHECK_ (otw.calls == 0, "the world was asked %d times", otw.calls);
	Movecode_Close (m);
}

// two faults at once: the check that comes first in the header's order gives the reason
static void test_run_otrace_check_order (void)
{
	const int				whole = sizeof(kpm_trace_oriented_t);
	kpm_trace_oriented_t	rec;

	Otrace_Base (&rec);
	TEST_CASE ("no world and a wrong length");
	Otrace_Fault (&rec, whole - 1, 0, NULL, "kp_trace_oriented: the step has no world");
	TEST_CASE ("a wrong length and the tokens used up");
	Otrace_Fault (&rec, whole - 1, KPM_MAX_TOKENS, &otw_world, "kp_trace_oriented: a record of 147 bytes");

	rec.start[0] = NAN;
	TEST_CASE ("the tokens used up and a start that is NaN");
	Otrace_Fault (&rec, whole, KPM_MAX_TOKENS, &otw_world, "kp_trace_oriented: the step's 4096 entity tokens");

	Otrace_Base (&rec);
	rec.end[1] = INFINITY;
	rec.mins[0] = NAN;
	TEST_CASE ("an end that is infinite and a mins that is NaN");
	Otrace_Fault (&rec, whole, 0, &otw_world, REASON_COORD);

	Otrace_Base (&rec);
	rec.maxs[0] = KPM_MAX_EXTENT + 1;
	rec.mins[1] = rec.maxs[1] + 1;
	TEST_CASE ("a maxs past the range and a mins above its maxs on another axis");
	Otrace_Fault (&rec, whole, 0, &otw_world, REASON_BOX);

	Otrace_Base (&rec);
	rec.mins[0] = rec.maxs[0] + 1;
	rec.axis[0][0] = 3;
	TEST_CASE ("a mins above its maxs and an axis component of 3");
	Otrace_Fault (&rec, whole, 0, &otw_world, REASON_ORDER);

	Otrace_Base (&rec);
	rec.axis[2][2] = 3;
	rec.axis[0][0] = 0.5f;
	TEST_CASE ("an axis component of 3 in axis 2 and an axis 0 of length 0.5");
	Otrace_Fault (&rec, whole, 0, &otw_world, REASON_AXIS);
}

// each min may equal its max, and is refused one float step above it
static void test_run_otrace_order (void)
{
	kpm_trace_oriented_t	rec;
	int						i;

	for (i = 0; i < 3; i++)
	{
		Otrace_Base (&rec);
		Otrace_Set (&rec, 6 + i, rec.maxs[i]);
		TEST_CASE_ ("mins[%d] = maxs[%d]", i, i);
		Otrace_Plain (&rec, NULL);
		Otrace_Set (&rec, 6 + i, nextafterf (rec.maxs[i], INFINITY));
		TEST_CASE_ ("mins[%d] one step above maxs[%d]", i, i);
		Otrace_Plain (&rec, REASON_ORDER);
	}
}

// the axes: a component of 2 is a number (and then not of unit length), past it is not; unit length and right angles
// are accepted to KPM_AXIS_TOLERANCE and refused past it; a left-handed set is taken
static void test_run_otrace_axes (void)
{
	const float				tol = KPM_AXIS_TOLERANCE;
	const float				scale = 1.0f + 1.0f / 8192;		// its square is 1 + tol, less a rounding
	kpm_trace_oriented_t	rec;

	Otrace_Word (12, 2, REASON_AXES);
	Otrace_Word (12, -2, REASON_AXES);
	Otrace_Word (12, nextafterf (2, INFINITY), REASON_AXIS);
	Otrace_Word (12, nextafterf (-2, -INFINITY), REASON_AXIS);

	// the length: just under and just over the tolerance
	Otrace_Word (12, nextafterf (scale, 0), NULL);
	Otrace_Word (12, nextafterf (scale, INFINITY), REASON_AXES);
	Otrace_Word (12, 2 - scale, NULL);
	Otrace_Word (12, 0.5f, REASON_AXES);
	Otrace_Word (20, 0, REASON_AXES);

	// the right angle: axis 1 leans toward axis 0 by tol (a dot product of tol), and by a float step more
	Otrace_Base (&rec);
	Otrace_Set (&rec, 15, tol);
	Otrace_Plain (&rec, NULL);
	Otrace_Set (&rec, 15, -tol);
	Otrace_Plain (&rec, NULL);
	Otrace_Set (&rec, 15, nextafterf (tol, INFINITY));
	Otrace_Plain (&rec, REASON_AXES);
	Otrace_Set (&rec, 15, nextafterf (-tol, -INFINITY));
	Otrace_Plain (&rec, REASON_AXES);

	// a left-handed set: axis 2 reversed, and axes 0 and 1 swapped; no handedness check
	Otrace_Base (&rec);
	Otrace_Set (&rec, 20, -1);
	Otrace_Plain (&rec, NULL);
	Otrace_Set (&rec, 20, 1);
	Otrace_Set (&rec, 12, 0);
	Otrace_Set (&rec, 13, 1);
	Otrace_Set (&rec, 15, 1);
	Otrace_Set (&rec, 16, 0);
	Otrace_Plain (&rec, NULL);
}

// a mask of no bit or of every bit is the world's to take; the checks come before the world is asked, so a step with
// the world's answer a hit still runs
static void test_run_otrace_mask (void)
{
	static const int		masks[] = { 0, -1, INT_MIN, 1 };
	kpm_trace_oriented_t	rec;
	int						i;

	for (i = 0; i < (int)(sizeof(masks) / sizeof(masks[0])); i++)
	{
		Otrace_Base (&rec);
		rec.mask = masks[i];
		Otrace_Plain (&rec, NULL);
		TEST_CHECK_ (otw.mask == masks[i], "mask %d reached the world as %d", masks[i], otw.mask);
	}
}

// no world, or a world with no callback: the call traps, and pm and step are as they were
static void test_run_otrace_no_world (void)
{
	static const pmworld_t	nocallback = { NULL, 3 };
	kpm_trace_oriented_t	rec;
	movecode_t				*m;
	pmove_t					pm;

	Otrace_Base (&rec);
	m = Otrace_Open (&rec, OTRACE_AT);
	Otrace_Pmove (&pm, OTRACE_AT, sizeof(rec), 0);
	Test_RefusedIn (m, &pm, NULL, "kp_trace_oriented: the step has no world for oriented traces");
	Test_RefusedIn (m, &pm, &nocallback, "kp_trace_oriented: the step has no world for oriented traces");
	Movecode_Close (m);
}

// kp_io_offset calling it is outside a step
static void test_open_otrace_io (void)
{
	int		blocks = fake_zone_blocks;
	char	why[256] = "";

	TEST_CHECK (!Movecode_Open (mod_otrace_io, sizeof(mod_otrace_io), why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "kp_trace_oriented called outside a step"), "%s", why);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// ---- the sphere trace ----

// the probe module of movedecl.h makes the calls: its state record holds the pair, the number of kp_trace calls and of
// kp_trace_sphere calls, and the query; afterwards the record as the module holds it
typedef struct
{
	pmove_t		pm;
	pmstep_t	step;
	pmstate_t	state;
	char		why[256];
} sstep_t;

static movecode_t *Sphere_Open (void)
{
	byte		data[SPROBE_MAX];
	char		why[256] = "";
	movecode_t	*m = Movecode_Open (data, Sprobe_Make (data), why, sizeof(why));

	TEST_ASSERT_ (m != NULL, "open: %s", why);
	return m;
}

// a valid query: a sphere of radius 16 from (0, 0, 64) to (0, 0, -64)
static void Sphere_Base (kpm_trace_sphere_t *rec)
{
	memset (rec, 0, sizeof(*rec));
	rec->start[2] = 64;
	rec->end[2] = -64;
	rec->radius = 16;
	rec->mask = CONTENTS_SOLID | CONTENTS_WINDOW | CONTENTS_MONSTER;
}

// word i of the record's floats (start, end, radius: 0 to 6) set to f
static void Sphere_Set (kpm_trace_sphere_t *rec, int i, float f)
{
	memcpy ((byte *)rec + 4 * i, &f, sizeof(f));
}

// ---- the world of the sphere traces: it keeps its arguments and answers every call a hit on the box ----

static struct
{
	int				calls;
	vec3_t			start, end;
	const cmobox_t	*box;
	uint32_t		radius;			// the radius's bits
	int				mask, mover;
} sw;

static trace_t World_Sphere (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	trace_t		tr;

	sw.calls++;
	VectorCopy (start, sw.start);
	VectorCopy (end, sw.end);
	sw.box = shape->box;
	memcpy (&sw.radius, &shape->radius, sizeof(sw.radius));
	sw.mask = mask;
	sw.mover = mover;
	memset (&tr, 0, sizeof(tr));
	tr.fraction = 0.25f;
	VectorSet (tr.endpos, 1, 2, 3);
	VectorSet (tr.plane.normal, 0, 0, 1);
	tr.plane.dist = 32;
	tr.contents = CONTENTS_SOLID;
	tr.surface = &otw_surface;
	tr.ent = BOX;
	return tr;
}

static const pmworld_t	sw_world = { World_Sphere, 7 };

// one sphere probe call's record placement, call counts and world
typedef struct
{
	uint32_t		at, length;
	int				traces, calls;
	const pmworld_t	*world;
} sprobe_t;

// a step of the probe with rec and probe parameters p, the world fresh; returns the step's result
static qboolean Sphere_Step (movecode_t *m, const kpm_trace_sphere_t *rec, const sprobe_t *p, sstep_t *s)
{
	memset (&sw, 0, sizeof(sw));
	memset (&s->state, 0, sizeof(s->state));
	s->state.words[0] = (int)p->at;
	s->state.words[1] = (int)p->length;
	s->state.words[2] = p->traces;
	s->state.words[3] = p->calls;
	memcpy (&s->state.words[SPROBE_QUERY], rec, offsetof (kpm_trace_sphere_t, out));
	Test_Pmove (&s->pm);
	memset (&s->step, 0, sizeof(s->step));
	s->why[0] = 0;
	return Movecode_Run (m, &s->pm, &s->step, &s->state, p->world, s->why, sizeof(s->why));
}

// runs Sphere_Step and checks the outcome: with expect non-NULL, the step must fail with expect (without asking the
// world on a single call) and leave pm and the state record unchanged; with expect NULL, it runs and asks p->calls
// times
static void Sphere_Try (movecode_t *m, const kpm_trace_sphere_t *rec, const sprobe_t *p, const char *expect, sstep_t *s)
{
	pmove_t		before;
	pmstate_t	state;
	qboolean	ran;

	Test_Pmove (&before);
	ran = Sphere_Step (m, rec, p, s);
	if (!expect)
	{
		TEST_CHECK_ (ran, "run: %s", s->why);
		TEST_CHECK_ (sw.calls == p->calls, "the world was asked %d times", sw.calls);
		return;
	}
	TEST_CHECK_ (!ran, "the step ran");
	TEST_CHECK_ (strstr (s->why, expect) != NULL, "reason \"%s\" has \"%s\"", s->why, expect);
	if (p->calls == 1)
		TEST_CHECK_ (sw.calls == 0, "the world was asked %d times", sw.calls);
	TEST_CHECK (Test_SameStep (&s->pm, &before));
	memset (&state, 0, sizeof(state));
	state.words[0] = (int)p->at;
	state.words[1] = (int)p->length;
	state.words[2] = p->traces;
	state.words[3] = p->calls;
	memcpy (&state.words[SPROBE_QUERY], rec, offsetof (kpm_trace_sphere_t, out));
	TEST_CHECK (!memcmp (state.words, s->state.words, sizeof(state.words)));
}

// the usual place and size, one call, no kp_trace before; the world sw_world
static void Sphere_Plain (movecode_t *m, const kpm_trace_sphere_t *rec, const char *expect)
{
	static sstep_t	s;
	const sprobe_t	p = { SPROBE_RECORD, sizeof(*rec), 0, 1, &sw_world };

	Sphere_Try (m, rec, &p, expect, &s);
}

// the record the module held after the step: the query, the answer and the four words after it
static void Sphere_Held (const sstep_t *s, kpm_trace_sphere_t *rec, int *after)
{
	memcpy (rec, &s->state.words[SPROBE_QUERY], sizeof(*rec));
	memcpy (after, &s->state.words[SPROBE_QUERY + sizeof(*rec) / 4], SPROBE_AFTER * sizeof(*after));
}

// the record reaches the world as written, in bits, as a sphere (no box), with the world's mover; only out is written;
// the answer is the world's and its entity is a token the step can use as the ground
static void test_run_strace (void)
{
	static sstep_t		s;
	kpm_trace_sphere_t	rec, held;
	movecode_t			*m = Sphere_Open ();
	uint32_t			bits;
	int					after[SPROBE_AFTER], i;

	Sphere_Base (&rec);
	rec.start[0] = 1.5f;
	rec.end[1] = -3.25f;
	rec.radius = 7.5f;
	rec.mask = -1;
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, sizeof(rec), 0, 1, &sw_world }, NULL, &s);
	TEST_CHECK (Otrace_SameBits (sw.start, rec.start, 3) && Otrace_SameBits (sw.end, rec.end, 3));
	memcpy (&bits, &rec.radius, sizeof(bits));
	TEST_CHECK_ (sw.box == NULL && sw.radius == bits, "box %p, radius bits %08x", (const void *)sw.box, sw.radius);
	TEST_CHECK_ (sw.mask == -1 && sw.mover == 7, "mask %d, mover %d", sw.mask, sw.mover);
	Sphere_Held (&s, &held, after);
	TEST_CHECK (!memcmp (&held, &rec, offsetof (kpm_trace_sphere_t, out)));
	for (i = 0; i < SPROBE_AFTER; i++)
		TEST_CHECK_ (after[i] == 0, "word %d after the record is %d", i, after[i]);
	TEST_CHECK_ (held.out.fraction == 0.25f && held.out.endpos[2] == 3 && held.out.normal[2] == 1 && held.out.dist == 32,
		"fraction %g, endpos %g, normal %g, dist %g", held.out.fraction, held.out.endpos[2], held.out.normal[2],
		held.out.dist);
	TEST_CHECK (held.out.contents == CONTENTS_SOLID && held.out.surface_flags == 7 && held.out.ent == 1);
	TEST_CHECK (s.pm.groundentity == BOX);
	TEST_CHECK (Movecode_Traces (m)->traces == 1 && Movecode_Traces (m)->stopped);
	TEST_CHECK (Test_SameVec (Movecode_Traces (m)->last.start, rec.start));
	TEST_CHECK (Movecode_Traces (m)->last.mins[0] == -7.5f && Movecode_Traces (m)->last.maxs[2] == 7.5f);
	Movecode_Close (m);
}

// the checks in the header's order, with the world asked only when all pass
static void test_run_strace_pair (void)
{
	static const struct { uint32_t offset; uint32_t length; const char *expect; } cases[] = {
		{ SPROBE_RECORD, sizeof(kpm_trace_sphere_t), NULL },
		{ 65536 - sizeof(kpm_trace_sphere_t), sizeof(kpm_trace_sphere_t), NULL },	// the last record that fits
		{ 65536 - sizeof(kpm_trace_sphere_t) + 1, sizeof(kpm_trace_sphere_t),
			"kp_trace_sphere: a record of 92 bytes at 65445" },
		{ 0xFFFFFFF0u, sizeof(kpm_trace_sphere_t), "kp_trace_sphere: a record of " },	// wraps in 32 bits
		{ 65536, sizeof(kpm_trace_sphere_t), "kp_trace_sphere: a record of " },
		{ SPROBE_RECORD, sizeof(kpm_trace_sphere_t) - 1, "kp_trace_sphere: a record of 91 bytes at 8192" },
		{ SPROBE_RECORD, sizeof(kpm_trace_sphere_t) + 1, "kp_trace_sphere: a record of 93 bytes at 8192" },
		{ SPROBE_RECORD, 0, "kp_trace_sphere: a record of 0 bytes" },
	};
	static sstep_t		s;
	kpm_trace_sphere_t	rec;
	movecode_t			*m = Sphere_Open ();
	int					i;

	Sphere_Base (&rec);
	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		TEST_CASE_ ("%u, %u", cases[i].offset, cases[i].length);
		Sphere_Try (m, &rec, &(sprobe_t){ cases[i].offset, cases[i].length, 0, 1, &sw_world }, cases[i].expect, &s);
	}
	Movecode_Close (m);
}

// the budget of tokens is shared by kp_trace and kp_trace_sphere (and by kp_trace_oriented through the same helper):
// the last token is the sphere trace's, and one more traps
static void test_run_strace_tokens (void)
{
	static sstep_t		s;
	kpm_trace_sphere_t	rec;
	movecode_t			*m = Sphere_Open ();
	const char			*used = "kp_trace_sphere: the step's 4096 entity tokens are used up";

	Sphere_Base (&rec);
	TEST_CASE ("only sphere traces, the budget");
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, sizeof(rec), 0, KPM_MAX_TOKENS, &sw_world }, NULL, &s);
	TEST_CASE ("only sphere traces, one past the budget");
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, sizeof(rec), 0, KPM_MAX_TOKENS + 1, &sw_world }, used, &s);
	TEST_CASE ("kp_trace calls and a sphere trace, the budget");
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, sizeof(rec), KPM_MAX_TOKENS - 1, 1, &sw_world }, NULL, &s);
	TEST_CHECK (s.pm.groundentity == BOX);
	TEST_CASE ("kp_trace calls and a sphere trace, one past the budget");
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, sizeof(rec), KPM_MAX_TOKENS, 1, &sw_world }, used, &s);
	TEST_CASE ("both kinds, the budget");
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, sizeof(rec), 100, KPM_MAX_TOKENS - 100, &sw_world }, NULL, &s);
	TEST_CASE ("both kinds, one past the budget");
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, sizeof(rec), 100, KPM_MAX_TOKENS - 99, &sw_world }, used, &s);
	Movecode_Close (m);
}

// the reasons of the values the checks refuse: a coordinate, the radius
#define SREASON_COORD	"kp_trace_sphere: a coordinate that is not a number from -268435456 to 268435456"
#define SREASON_RADIUS	"kp_trace_sphere: a radius that is not a number from 0 to 4096"

// a record with word i set to value: the step runs, or is refused with expect
static void Sphere_Word (movecode_t *m, int i, float value, const char *expect)
{
	kpm_trace_sphere_t	rec;

	Sphere_Base (&rec);
	Sphere_Set (&rec, i, value);
	TEST_CASE_ ("word %d, %g", i, value);
	Sphere_Plain (m, &rec, expect);
}

// each coordinate at its limit passes and past it traps; NaN and the infinities trap in every float
static void test_run_strace_ranges (void)
{
	movecode_t	*m = Sphere_Open ();
	int			i;

	for (i = 0; i < 6; i++)
	{
		Sphere_Word (m, i, KPM_MAX_COORD, NULL);
		Sphere_Word (m, i, -KPM_MAX_COORD, NULL);
		Sphere_Word (m, i, nextafterf (KPM_MAX_COORD, INFINITY), SREASON_COORD);
		Sphere_Word (m, i, nextafterf (-KPM_MAX_COORD, -INFINITY), SREASON_COORD);
	}
	for (i = 0; i < 7; i++)
	{
		const char	*reason = i < 6 ? SREASON_COORD : SREASON_RADIUS;

		Sphere_Word (m, i, NAN, reason);
		Sphere_Word (m, i, INFINITY, reason);
		Sphere_Word (m, i, -INFINITY, reason);
	}
	Movecode_Close (m);
}

// the radius is from 0 to KPM_MAX_EXTENT inclusive, and a radius of -0.0 reaches the world as +0
static void test_run_strace_radius (void)
{
	static sstep_t		s;
	kpm_trace_sphere_t	rec;
	movecode_t			*m = Sphere_Open ();
	uint32_t			bits;

	Sphere_Word (m, 6, 0, NULL);
	TEST_CHECK (sw.box == NULL && sw.radius == 0);
	Sphere_Word (m, 6, KPM_MAX_EXTENT, NULL);
	TEST_CHECK_ (sw.radius == 0x45800000u, "the world was given the bits %08x", sw.radius);
	Sphere_Word (m, 6, nextafterf (KPM_MAX_EXTENT, INFINITY), SREASON_RADIUS);
	Sphere_Word (m, 6, nextafterf (0, -1), SREASON_RADIUS);
	Sphere_Word (m, 6, -1, SREASON_RADIUS);
	Sphere_Word (m, 6, -KPM_MAX_EXTENT, SREASON_RADIUS);

	Sphere_Base (&rec);
	Sphere_Set (&rec, 6, -0.0f);
	memcpy (&bits, &rec.radius, sizeof(bits));
	TEST_CHECK_ (bits == 0x80000000u, "the record's radius has the bits %08x", bits);
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, sizeof(rec), 0, 1, &sw_world }, NULL, &s);
	TEST_CHECK_ (sw.radius == 0, "the world was given the bits %08x", sw.radius);
	TEST_CHECK (Movecode_Traces (m)->last.maxs[0] == 0 && Movecode_Traces (m)->last.mins[2] == 0);
	Movecode_Close (m);
}

// a mask of no bit or of every bit is the world's to take
static void test_run_strace_mask (void)
{
	static const int	masks[] = { 0, -1, INT_MIN, 1 };
	kpm_trace_sphere_t	rec;
	movecode_t			*m = Sphere_Open ();
	int					i;

	for (i = 0; i < (int)(sizeof(masks) / sizeof(masks[0])); i++)
	{
		Sphere_Base (&rec);
		rec.mask = masks[i];
		Sphere_Plain (m, &rec, NULL);
		TEST_CHECK_ (sw.mask == masks[i], "mask %d reached the world as %d", masks[i], sw.mask);
	}
	Movecode_Close (m);
}

// two faults at once: the check that comes first in the header's order gives the reason
static void test_run_strace_check_order (void)
{
	static sstep_t		s;
	const uint32_t		whole = sizeof(kpm_trace_sphere_t);
	kpm_trace_sphere_t	rec;
	movecode_t			*m = Sphere_Open ();

	Sphere_Base (&rec);
	TEST_CASE ("no world and a wrong length");
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, whole - 1, 0, 1, NULL },
		"kp_trace_sphere: the step has no world for sphere", &s);
	TEST_CASE ("a wrong length and the tokens used up");
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, whole - 1, KPM_MAX_TOKENS, 1, &sw_world },
		"kp_trace_sphere: a record of 91 bytes", &s);

	rec.start[0] = NAN;
	TEST_CASE ("the tokens used up and a start that is NaN");
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, whole, KPM_MAX_TOKENS, 1, &sw_world },
		"kp_trace_sphere: the step's 4096 entity tokens", &s);

	Sphere_Base (&rec);
	rec.end[1] = INFINITY;
	rec.radius = NAN;
	TEST_CASE ("an end that is infinite and a radius that is NaN");
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, whole, 0, 1, &sw_world }, SREASON_COORD, &s);
	Movecode_Close (m);
}

// no world, or a world with no callback: the call traps, and pm and step are as they were
static void test_run_strace_no_world (void)
{
	static const pmworld_t	nocallback = { NULL, 3 };
	static sstep_t			s;
	kpm_trace_sphere_t		rec;
	movecode_t				*m = Sphere_Open ();

	Sphere_Base (&rec);
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, sizeof(rec), 0, 1, NULL },
		"kp_trace_sphere: the step has no world for sphere traces", &s);
	Sphere_Try (m, &rec, &(sprobe_t){ SPROBE_RECORD, sizeof(rec), 0, 1, &nocallback },
		"kp_trace_sphere: the step has no world for sphere traces", &s);
	TEST_CHECK (sw.calls == 0);
	Movecode_Close (m);
}

// kp_io_offset calling it is outside a step
static void test_open_strace_io (void)
{
	int		blocks = fake_zone_blocks;
	char	why[256] = "";

	TEST_CHECK (!Movecode_Open (mod_strace_io, sizeof(mod_strace_io), why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "kp_trace_sphere called outside a step"), "%s", why);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// kp_io_offset making a host call, or answering below 0, refuses the module with the bridge's reason
static void test_open_io_refused (void)
{
	int		blocks = fake_zone_blocks;
	char	why[256] = "";

	TEST_CHECK (!Movecode_Open (mod_io_host, sizeof(mod_io_host), why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "kp_pointcontents called outside a step"), "%s", why);
	TEST_CHECK (!Movecode_Open (mod_io_negative, sizeof(mod_io_negative), why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "kp_io_offset gave -1: the 432 bytes of the records do not fit in the memory of 65536"),
		"%s", why);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// an immutable global exported as __stack_pointer: the module opens and runs, and nothing is restored there
static void test_run_fixed_stack_pointer (void)
{
	movecode_t	*m = OPEN (mod_fixed_sp);
	pmove_t		pm;

	Test_Pmove (&pm);
	Test_Run (m, &pm);
	Test_Run (m, &pm);
	Movecode_Close (m);
}

static int Host_Trace (void *ctx, const uint32_t args[14], byte *memory, uint32_t memsize)
{
	world_traces++;
	return 0;
}

static int Host_PointContents (void *ctx, const uint32_t args[3], int32_t *result)
{
	world_traces++;
	*result = 0;
	return 0;
}

// a module the check would refuse, given to the runtime seam directly: a host call made while the runtime makes the
// instance traps, the host is never asked, and the load fails with nothing kept
static void test_host_call_instantiating (void)
{
	static const mcrt_host_t	host = { Host_Trace, Host_PointContents };
	int							blocks = fake_zone_blocks;
	char						why[256] = "";

	world_traces = 0;
	TEST_CHECK (Mcrt_Load (mod_post, sizeof(mod_post), &host, NULL, why, sizeof(why)) == NULL);
	TEST_CHECK_ (strstr (why, "host call outside a call") != NULL, "%s", why);
	TEST_CHECK (world_traces == 0);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// a wide step in m: its position and velocity in and out through w
static qboolean Test_RunWide (movecode_t *m, pmove_t *pm, pmwide_t *w)
{
	pmstep_t	step;
	char		why[256] = "";
	qboolean	ran;

	memset (&step, 0, sizeof(step));
	step.wide = w;
	ran = Movecode_Run (m, pm, &step, NULL, NULL, why, sizeof(why));
	TEST_CHECK_ (ran, "run: %s", why);
	return ran;
}

// a wide step: the module reads in.wide 1 (0 on a classic step) and the 32-bit position and velocity; what it writes
// for them goes to the step's, pm->s's are left; any 32-bit value is in range for them, and for no other field
static void test_run_wide (void)
{
	movecode_t	*m = OPEN (mod_wide);
	pmove_t		pm;
	pmwide_t	w = { { 100000, -8, -300000 }, { -70000, 0, 2147483647 } }, before = w;
	pmstep_t	step;
	char		why[256] = "";

	Test_Pmove (&pm);
	if (Test_RunWide (m, &pm, &w))
	{
		TEST_CHECK (pm.s.pm_time == 1);
		TEST_CHECK (!memcmp (&w, &before, sizeof(w)));
		TEST_CHECK (pm.s.origin[0] == 16 && pm.s.origin[2] == 200 && pm.s.velocity[0] == 300);
	}
	Test_Pmove (&pm);
	if (Test_Run (m, &pm))
		TEST_CHECK (pm.s.pm_time == 0);
	Movecode_Close (m);

	m = OPEN (mod_poke);
	Test_Pmove (&pm);
	pm.cmd.forwardmove = 4;					// s.origin[0] = 40000
	pm.cmd.angles[1] = (short)40000;
	if (Test_RunWide (m, &pm, &w))
		TEST_CHECK (w.origin[0] == 40000 && pm.s.origin[0] == 16);
	Test_Pmove (&pm);
	pm.cmd.forwardmove = 24;				// s.velocity[2]
	pm.cmd.angles[0] = (short)0x8000;
	pm.cmd.angles[1] = 0;
	if (Test_RunWide (m, &pm, &w))
		TEST_CHECK (w.velocity[2] == INT_MIN);
	Test_Pmove (&pm);
	pm.cmd.forwardmove = 40;				// s.delta_angles[0] = -32769: 16 bits on any step
	pm.cmd.angles[0] = -1;
	pm.cmd.angles[1] = (short)-32769;
	before = w;
	memset (&step, 0, sizeof(step));
	step.wide = &w;
	TEST_CHECK (!Movecode_Run (m, &pm, &step, NULL, NULL, why, sizeof(why)));
	TEST_CHECK_ (strstr (why, "kp_move wrote s.delta_angles -32769 (-32768 to 32767)") != NULL, "reason \"%s\"", why);
	TEST_CHECK (!memcmp (&w, &before, sizeof(w)) && pm.s.delta_angles[0] == 0);
	Movecode_Close (m);
}

// the step's movement values are the module's in.values, every one of them, and the step leaves them as they were
static void test_run_values (void)
{
	movecode_t	*m = OPEN (mod_values);
	pmove_t		pm;
	pmstep_t	step;
	char		why[256] = "";
	int			i, before[PM_NUM_VALUES];

	Test_Pmove (&pm);
	memset (&step, 0, sizeof(step));
	for (i = 0; i < PM_NUM_VALUES; i++)
		step.values[i] = 1000 + i;
	step.values[0] = 77;
	step.values[PM_NUM_VALUES - 1] = PMF_DUCKED;
	memcpy (before, step.values, sizeof(before));
	TEST_CHECK_ (Movecode_Run (m, &pm, &step, NULL, NULL, why, sizeof(why)), "run: %s", why);
	TEST_CHECK (pm.s.pm_time == 77 && pm.s.pm_flags == PMF_DUCKED);
	TEST_CHECK (!memcmp (step.values, before, sizeof(before)));
	Test_Pmove (&pm);
	if (Test_Run (m, &pm))
		TEST_CHECK (pm.s.pm_time == 0 && pm.s.pm_flags == 0);	// zeros
	Movecode_Close (m);
}

// kp_decl_offset is accepted only as a function () -> i32 the module defines
static void test_check_decl_export (void)
{
	char	why[256] = "";

	TEST_CHECK (!Movecode_Check (ref_decl_type, sizeof(ref_decl_type), NULL, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "export kp_decl_offset is not a function () -> i32"), "%s", why);
	TEST_CHECK (!Movecode_Check (ref_decl_kind, sizeof(ref_decl_kind), NULL, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "export kp_decl_offset (kind 3) is not one a movement module has"), "%s", why);
	TEST_CHECK_ (Movecode_Check (mod_decl_io, sizeof(mod_decl_io), NULL, why, sizeof(why)), "%s", why);
}

// ---- the declaring module (movedecl.h) ----

// the declaring module with decl, kp_decl_offset answering at, and kp_move's variant; NULL: why says why
static movecode_t *Test_OpenDecl (const kpm_decl_t *decl, int32_t at, int variant, char *why, int whysize)
{
	byte	data[MOVEDECL_MAX];
	int		length = Movedecl_MakeAt (data, decl, at, variant);

	return Movecode_Open (data, length, why, whysize);
}

// the declaring module with the default declaration and kp_move's variant
static movecode_t *Test_OpenDefault (int variant)
{
	kpm_decl_t	decl;
	char		why[256] = "";
	movecode_t	*m;

	Movedecl_Default (&decl);
	m = Test_OpenDecl (&decl, MOVEDECL_DECL, variant, why, sizeof(why));
	TEST_CHECK_ (m != NULL, "open: %s", why);
	return m;
}

// a step of movement type 16 with the record state (NULL: none), value 0 5
static qboolean Test_StepState (movecode_t *m, pmove_t *pm, pmstate_t *state, char *why, int whysize)
{
	pmstep_t	step;

	memset (&step, 0, sizeof(step));
	step.values[0] = 5;
	PM_SetType (&pm->s, 16);
	return Movecode_Run (m, pm, &step, state, NULL, why, whysize);
}

// a record: 2.0 in float word 0, 40 in integer word 1, the rest 0x5A bytes
static void Test_State (pmstate_t *state)
{
	memset (state, 0x5A, sizeof(*state));
	state->mode = 16;
	state->words[0] = 0x40000000;
	state->words[1] = 40;
}

// the default declaration: modes 16 and 17, 2 values, 2 words
static void test_decl_valid (void)
{
	int			blocks = fake_zone_blocks, values, words;
	movecode_t	*m = Test_OpenDefault (MOVEDECL_COUNTER);

	TEST_ASSERT (m != NULL);
	TEST_CHECK (Movecode_Declares (m));
	TEST_CHECK (Movecode_Runs (m, 16) && Movecode_Runs (m, 17));
	TEST_CHECK (!Movecode_Runs (m, PM_NORMAL) && !Movecode_Runs (m, 18));
	Movecode_Records (m, &values, &words);
	TEST_CHECK_ (values == 2 && words == 2, "%d values, %d words", values, words);
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// a change of the default declaration: one or two fields set, or kp_decl_offset's answer; why NULL: it opens
#define DECL_ONE(f, v, why)			{ #f " " #v, offsetof (kpm_decl_t, f), v, offsetof (kpm_decl_t, f), v, \
	MOVEDECL_DECL, why }
#define DECL_TWO(f, v, g, w, why)	{ #f " " #v ", " #g " " #w, offsetof (kpm_decl_t, f), v, offsetof (kpm_decl_t, g), w, \
	MOVEDECL_DECL, why }
#define DECL_AT(at, why)			{ "at " #at, 0, sizeof(kpm_decl_t), 0, sizeof(kpm_decl_t), at, why }

// each refusal of the declaration, in the header's order (a declaration with two faults gives the first), and the
// boundary values that pass
static void test_decl_refusals (void)
{
	static const struct
	{
		const char	*what;
		size_t		field1;
		int32_t		value1;
		size_t		field2;
		int32_t		value2;
		int32_t		at;
		const char	*why;
	} cases[] = {
		DECL_AT (-1, "kp_decl_offset gave -1: the 88 bytes of the declaration do not fit in the memory of 65536"),
		DECL_AT (65536 - 87, "kp_decl_offset gave 65449: the 88 bytes of the declaration do not fit in the memory of 65536"),
		DECL_AT (65536 - 88, "the declaration's size is 0, not 88 or 112"),
		DECL_ONE (size, 92, "the declaration's size is 92, not 88 or 112"),
		DECL_ONE (num_modes, 0, "the declaration's num_modes is 0 (1 to 16)"),
		DECL_ONE (num_modes, 17, "the declaration's num_modes is 17 (1 to 16)"),
		DECL_ONE (modes[0], 10, "the declaration's modes[0] is 10 (0 to 9, or 16 to 255)"),
		DECL_ONE (modes[1], 15, "the declaration's modes[1] is 15 (0 to 9, or 16 to 255)"),
		DECL_ONE (modes[1], 256, "the declaration's modes[1] is 256 (0 to 9, or 16 to 255)"),
		DECL_ONE (modes[0], -1, "the declaration's modes[0] is -1 (0 to 9, or 16 to 255)"),
		DECL_ONE (modes[1], 16, "the declaration's modes[1] is 16, as modes[0] is"),
		DECL_ONE (num_values, -1, "the declaration's num_values is -1 (0 to 16)"),
		DECL_ONE (num_values, 17, "the declaration's num_values is 17 (0 to 16)"),
		DECL_ONE (state_floats, -1, "the declaration's state_floats is -1 (0 to 64)"),
		DECL_ONE (state_ints, -1, "the declaration's state_ints is -1 (0 to 64)"),
		DECL_ONE (state_ints, 65, "the declaration's state_ints is 65 (0 to 64)"),
		DECL_TWO (state_floats, 33, state_ints, 32, "the declaration's state_floats 33 and state_ints 32 are over 64 words"),
		DECL_ONE (state_offset, 65536 - 7,
			"the declaration's state record of 2 words at 65529 does not fit in the memory of 65536"),
		DECL_ONE (state_offset, -4, "the declaration's state record of 2 words at -4 does not fit in the memory of 65536"),
		DECL_ONE (state_offset, 1024 + 432 - 4,
			"the declaration's state record of 2 words at 1452 overlaps the 432 bytes of the records at 1024"),
		DECL_ONE (state_offset, 1024 - 4,
			"the declaration's state record of 2 words at 1020 overlaps the 432 bytes of the records at 1024"),
		// two faults: the first in the header's order
		DECL_TWO (size, 92, num_modes, 0, "the declaration's size is 92"),
		DECL_TWO (num_modes, 0, num_values, 17, "the declaration's num_modes is 0"),
		DECL_TWO (modes[0], 10, num_values, 17, "the declaration's modes[0] is 10"),
		DECL_TWO (num_values, 17, state_floats, -1, "the declaration's num_values is 17"),
		DECL_TWO (state_ints, -1, state_offset, -4, "the declaration's state_ints is -1"),
		// the boundaries that pass
		DECL_ONE (num_values, 0, NULL),
		DECL_ONE (num_values, 16, NULL),
		DECL_TWO (state_floats, 64, state_ints, 0, NULL),
		DECL_TWO (state_floats, 0, state_ints, 64, NULL),
		DECL_TWO (modes[0], 9, modes[1], 255, NULL),
		DECL_TWO (modes[0], PM_NORMAL, modes[1], 16, NULL),
		DECL_ONE (state_offset, 65536 - 8, NULL),
		DECL_ONE (state_offset, 1024 + 432, NULL),
		DECL_ONE (state_offset, 1024 - 8, NULL),
		DECL_TWO (state_floats, 0, state_ints, 0, NULL),
	};
	int			blocks = fake_zone_blocks, i;
	kpm_decl_t	decl;
	char		why[256];
	movecode_t	*m;

	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		Movedecl_Default (&decl);
		memcpy ((byte *)&decl + cases[i].field1, &cases[i].value1, sizeof(int32_t));
		memcpy ((byte *)&decl + cases[i].field2, &cases[i].value2, sizeof(int32_t));
		why[0] = 0;
		m = Test_OpenDecl (&decl, cases[i].at, MOVEDECL_COUNTER, why, sizeof(why));
		TEST_CASE (cases[i].what);
		if (!cases[i].why)
			TEST_CHECK_ (m != NULL, "opens: %s", why);
		else
		{
			TEST_CHECK (m == NULL);
			TEST_CHECK_ (strstr (why, cases[i].why) != NULL, "reason \"%s\" has \"%s\"", why, cases[i].why);
		}
		Movecode_Close (m);
	}

	// a record of no words lies anywhere; sixteen modes, the engine's and a module's own
	TEST_CASE ("no words, sixteen modes");
	Movedecl_Default (&decl);
	decl.state_floats = decl.state_ints = 0;
	decl.state_offset = -1;
	m = Test_OpenDecl (&decl, MOVEDECL_DECL, MOVEDECL_COUNTER, why, sizeof(why));
	TEST_CHECK_ (m != NULL, "no words at -1: %s", why);
	Movecode_Close (m);
	decl.num_modes = KPM_MAX_MODES;
	for (i = 0; i < KPM_MAX_MODES; i++)
		decl.modes[i] = i <= PM_FREEZE ? i : KPM_MODE_LAST - i;
	m = Test_OpenDecl (&decl, MOVEDECL_DECL, MOVEDECL_COUNTER, why, sizeof(why));
	TEST_CHECK_ (m != NULL, "16 modes: %s", why);
	if (m)
		TEST_CHECK (Movecode_Runs (m, PM_FREEZE) && Movecode_Runs (m, KPM_MODE_LAST - 10) && !Movecode_Runs (m, 16));
	Movecode_Close (m);

	// kp_decl_offset asking the world; kp_decl_offset being kp_io_offset (zeros at 1024)
	TEST_CASE ("the export's call");
	Movedecl_Default (&decl);
	TEST_CHECK (!Test_OpenDecl (&decl, MOVEDECL_DECL, MOVEDECL_DECL_HOST, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "kp_pointcontents called outside a step"), "%s", why);
	TEST_CHECK (!Movecode_Open (mod_decl_io, sizeof(mod_decl_io), why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "the declaration's size is 0, not 88 or 112"), "%s", why);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// a module without a declaration runs every movement type, reads every value, keeps no words, and writes 0 to 9 only
static void test_decl_none (void)
{
	movecode_t	*m = OPEN (mod_poke);
	pmove_t		pm;
	int			values, words, nan[PM_STATE_WORDS] = { 0x7FC00000 };

	TEST_CHECK (!Movecode_Declares (m));
	TEST_CHECK (Movecode_Runs (m, PM_NORMAL) && Movecode_Runs (m, PM_FREEZE) && Movecode_Runs (m, 16));
	TEST_CHECK (Movecode_Runs (m, 255));
	Movecode_Records (m, &values, &words);
	TEST_CHECK_ (values == KPM_NUM_VALUES && words == 0, "%d values, %d words", values, words);
	TEST_CHECK (Movecode_StateRefused (m, nan) == -1);
	Test_Pmove (&pm);
	pm.cmd.angles[1] = 16;					// s.pm_type = 16
	Test_Refused (m, &pm, "kp_move wrote s.pm_type 16: not PM_NORMAL to PM_FREEZE or a mode the module declares");
	Test_Pmove (&pm);
	pm.cmd.angles[1] = PM_FREEZE;
	if (Test_Run (m, &pm))
		TEST_CHECK (pm.s.pm_type == PM_FREEZE);
	Movecode_Close (m);
}

// the record in and out, step after step; no record: zeros in (not the image's), nothing kept; the words past the
// declared count are not touched
static void test_run_state (void)
{
	int			blocks = fake_zone_blocks, i;
	movecode_t	*m = Test_OpenDefault (MOVEDECL_COUNTER);
	pmove_t		pm;
	pmstate_t	state;
	char		why[256] = "";

	TEST_ASSERT (m != NULL);
	Test_State (&state);
	for (i = 0; i < 2; i++)
	{
		Test_Pmove (&pm);
		TEST_CHECK_ (Test_StepState (m, &pm, &state, why, sizeof(why)), "step %d: %s", i, why);
	}
	// 2.0 + 1 + 1, 40 + 2 * (1 + 5)
	TEST_CHECK_ (state.words[0] == 0x40800000 && state.words[1] == 52, "words %#x, %d", state.words[0], state.words[1]);
	TEST_CHECK (pm.watertype == 52 && pm.viewheight == 7 && pm.s.pm_type == 16);
	TEST_CHECK (state.mode == 16 && state.words[2] == 0x5A5A5A5A && state.words[PM_STATE_WORDS - 1] == 0x5A5A5A5A);

	Test_Pmove (&pm);
	TEST_CHECK_ (Test_StepState (m, &pm, NULL, why, sizeof(why)), "no record: %s", why);
	TEST_CHECK_ (pm.watertype == 6, "no record: integer word %d", pm.watertype);	// 0 + 1 + 5, not 1000 + 1 + 5
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// a step of variant with cmd.upmove, refused with expect: the record and pm as they were
static void Test_StateKept (int variant, int upmove, const char *expect)
{
	movecode_t	*m = Test_OpenDefault (variant);
	pmove_t		pm, before;
	pmstate_t	state, kept;
	char		why[256] = "";

	TEST_ASSERT (m != NULL);
	Test_Pmove (&pm);
	PM_SetType (&pm.s, 16);
	pm.cmd.upmove = (short)upmove;
	before = pm;
	Test_State (&state);
	kept = state;
	TEST_CHECK (!Test_StepState (m, &pm, &state, why, sizeof(why)));
	TEST_CHECK_ (strstr (why, expect) != NULL, "reason \"%s\" has \"%s\"", why, expect);
	TEST_CHECK (!memcmp (&state, &kept, sizeof(state)));
	TEST_CHECK (Test_SameStep (&pm, &before));
	Movecode_Close (m);
}

// a trap, a refused output and a refused word leave the record as the step found it
static void test_run_state_kept (void)
{
	Test_StateKept (MOVEDECL_TRAP, 0, "unreachable");
	Test_StateKept (MOVEDECL_PMTYPE, 12, "kp_move wrote s.pm_type 12");
	Test_StateKept (MOVEDECL_NAN, 0, "kp_move wrote state word 0, a float that is not finite");
}

// NaN, +inf and -inf in a float word refuse the step; the same bits in an integer word are kept
static void test_run_state_nonfinite (void)
{
	static const int	bits[] = { 0x7FC00000, 0x7F800000, (int)0xFF800000 };
	kpm_decl_t			decl;
	movecode_t			*m = Test_OpenDefault (MOVEDECL_COUNTER);
	pmove_t				pm;
	pmstate_t			state, kept;
	char				why[256] = "";
	int					i;

	TEST_ASSERT (m != NULL);
	for (i = 0; i < 3; i++)
	{
		Test_State (&state);
		state.words[0] = bits[i];
		kept = state;
		TEST_CHECK (Movecode_StateRefused (m, state.words) == 0);
		Test_Pmove (&pm);
		TEST_CHECK_ (!Test_StepState (m, &pm, &state, why, sizeof(why)), "%#x refused", bits[i]);
		TEST_CHECK_ (strstr (why, "kp_move wrote state word 0, a float that is not finite") != NULL, "%s", why);
		TEST_CHECK (!memcmp (&state, &kept, sizeof(state)));
	}
	Movecode_Close (m);

	Movedecl_Default (&decl);
	decl.state_floats = 0;
	decl.state_ints = 2;
	m = Test_OpenDecl (&decl, MOVEDECL_DECL, MOVEDECL_COUNTER, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	for (i = 0; i < 3; i++)
	{
		Test_State (&state);
		state.words[0] = bits[i];
		TEST_CHECK (Movecode_StateRefused (m, state.words) == -1);
		Test_Pmove (&pm);
		TEST_CHECK_ (Test_StepState (m, &pm, &state, why, sizeof(why)), "%#x: %s", bits[i], why);
		TEST_CHECK_ ((state.words[0] & 0x7F800000) == 0x7F800000 && state.words[1] == 46, "%#x: words %#x, %d", bits[i],
			state.words[0], state.words[1]);
	}
	Movecode_Close (m);
}

// the movement type a step writes: the engine's or a declared mode passes; 12 (reserved) and an undeclared 20 refuse
static void test_run_mode_out (void)
{
	static const struct { int pm_type; qboolean passes; } cases[] = {
		{ 16, true }, { 17, true }, { PM_NORMAL, true }, { PM_FREEZE, true }, { 12, false }, { 20, false }, { -1, false },
	};
	movecode_t	*m = Test_OpenDefault (MOVEDECL_PMTYPE);
	pmove_t		pm;
	pmstate_t	state;
	char		why[256] = "";
	int			i;

	TEST_ASSERT (m != NULL);
	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		Test_Pmove (&pm);
		pm.cmd.upmove = (short)cases[i].pm_type;
		Test_State (&state);
		TEST_CASE_ ("%d", cases[i].pm_type);
		if (cases[i].passes)
		{
			TEST_CHECK_ (Test_StepState (m, &pm, &state, why, sizeof(why)), "%s", why);
			TEST_CHECK (pm.s.pm_type == cases[i].pm_type && state.words[1] == 46);
		}
		else
		{
			TEST_CHECK (!Test_StepState (m, &pm, &state, why, sizeof(why)));
			TEST_CHECK_ (strstr (why, "not PM_NORMAL to PM_FREEZE or a mode the module declares") != NULL, "%s", why);
		}
	}
	Movecode_Close (m);
}

// only the declared count of values reaches in.values: values[1] read and values[2] zero with 2 declared, both read with
// 16, none with 0; the step's values are left as they were
static void test_run_values_count (void)
{
	static const struct { int num_values; int gravity, runscale, watertype; } cases[] = {
		{ 2, 300, 0, 6 }, { 16, 300, 7, 6 }, { 0, 0, 0, 1 },
	};
	kpm_decl_t	decl;
	movecode_t	*m;
	pmove_t		pm;
	pmstep_t	step;
	char		why[256] = "";
	int			i, j, before[PM_NUM_VALUES];

	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		Movedecl_Default (&decl);
		decl.num_values = cases[i].num_values;
		m = Test_OpenDecl (&decl, MOVEDECL_DECL, MOVEDECL_VALUES, why, sizeof(why));
		TEST_ASSERT_ (m != NULL, "open: %s", why);
		memset (&step, 0, sizeof(step));
		for (j = 0; j < PM_NUM_VALUES; j++)
			step.values[j] = 99;
		step.values[0] = 5;
		step.values[1] = 300;
		step.values[2] = 7;
		memcpy (before, step.values, sizeof(before));
		Test_Pmove (&pm);
		TEST_CASE_ ("%d values", cases[i].num_values);
		TEST_CHECK_ (Movecode_Run (m, &pm, &step, NULL, NULL, why, sizeof(why)), "%s", why);
		TEST_CHECK_ (pm.s.gravity == cases[i].gravity && pm.s.runscale == cases[i].runscale
			&& pm.watertype == cases[i].watertype, "gravity %d, runscale %d, watertype %d", pm.s.gravity, pm.s.runscale,
			pm.watertype);
		TEST_CHECK (!memcmp (step.values, before, sizeof(before)));
		Movecode_Close (m);
	}
}

// ---- the presentation (qcommon/kpmovecode.h) ----

// the places, from MOVEDECL_TABLES, of the tables Pres_Base writes
#define T_E0		0			// present[0]: mode 16, a field of view curve and the camera
#define T_E1		64			// present[1]: mode 17, nothing else
#define T_CAM		128			// the camera (156 bytes)
#define P_DIST		284			// one point each, for the camera's seven curves and a field of view
#define P_HEIGHT	292
#define P_ROTATE	300
#define P_POSITION	308
#define P_COURSE	316
#define P_LOOK		324
#define P_SHAKE		332
#define P_FOV1		340
#define S3			348			// three points, x 0, 50 and 100, y 0.5: the field of view's, with the speed as its input
#define T_FX		372			// two effects (96 bytes), which no entry names until a test says so (FXON)
#define P_RATE0		468			// the first effect's rate: one point, y 10
#define P_RATE1		476			// the second's: two points over the speed, (0, 0) and (100, 40)
#define T_LAY		492			// two layers (216 bytes), which no entry names until a test says so (LAYON)
#define P_LVOL0		708			// the first layer's volume: two points over local float 0, (0, 0.5) and (1, 1)
#define P_LPITCH1	724			// the second's pitch: one point, y 1.5
#define P_SPARE		732			// one point, for a curve a test moves (Pres_YOpens)
#define T_NAMES		740			// three sound names (192 bytes), which no layer has until a test says so (NAMON)
#define T_END		932			// the tables' bytes
#define PT(rel)		(MOVEDECL_TABLES + (rel))

// a declaration with a presentation and its tables
typedef struct
{
	kpm_decl_t	decl;
	byte		tables[MOVEDECL_TABLES_MAX];
} pres_t;

static void Pres_Span (kpm_span_t *span, int rel, int count, int size)
{
	span->offset = PT (rel);
	span->count = count;
	span->size = size;
}

// curve c: the signal, and count points at rel
static void Pres_Curve (kpm_curve_t *c, int source, int index, int rel, int count)
{
	c->input.source = source;
	c->input.index = index;
	Pres_Span (&c->points, rel, count, sizeof(kpm_point_t));
}

static kpm_point_t *Pres_Points (pres_t *p, int rel)
{
	return (kpm_point_t *)(p->tables + rel);
}

static kpm_present_t *Pres_Entry (pres_t *p, int rel)
{
	return (kpm_present_t *)(p->tables + rel);
}

// two entries (modes 16 and 17); the first has a field of view of three points over the speed and a camera, each of
// whose seven curves has one point (distance 100, height 20, rotation rate 5, position rate 6, course 0.5, look-ahead 10,
// shake 2), roll 0.5 and shake_hz 8. The declaration has 2 float and 3 integer local words at MOVEDECL_STATE, over the
// counter's record. The two effects at T_FX are written but named by no entry: the first is smoke at (10, -5, 2) while
// bit 5 of local integer 1 is set, 10 a second; the second is dust at (-10, 5, -2), always, 0 to 40 a second over the
// speed from 0 to 100. So are the two layers at T_LAY: the first plays the entity's loop sound, its volume from 0.5 to 1
// over local float 0; the second plays the sound of movement value 1 at pitch 1.5. T_NAMES holds "gen/a.wav",
// "gen/b.wav" and "gen/c.wav", which no layer names. Every check passes
static void Pres_Base (pres_t *p)
{
	kpm_present_t	*e = Pres_Entry (p, T_E0);
	kpm_camera_t	*c = (kpm_camera_t *)(p->tables + T_CAM);
	kpm_effect_t	*fx = (kpm_effect_t *)(p->tables + T_FX);
	kpm_layer_t		*ly = (kpm_layer_t *)(p->tables + T_LAY);
	int				i;

	memset (p, 0, sizeof(*p));
	Movedecl_Default (&p->decl);
	p->decl.local_offset = MOVEDECL_STATE;
	p->decl.local_floats = 2;
	p->decl.local_ints = 3;
	Pres_Span (&p->decl.present, T_E0, 2, sizeof(kpm_present_t));
	e[0].mode = 16;
	Pres_Curve (&e[0].fov, KPM_SIGNAL_SPEED, 0, S3, 3);
	Pres_Span (&e[0].camera, T_CAM, 1, sizeof(kpm_camera_t));
	e[1].mode = 17;
	Pres_Curve (&c->distance, KPM_SIGNAL_NONE, 0, P_DIST, 1);
	Pres_Curve (&c->height, KPM_SIGNAL_NONE, 0, P_HEIGHT, 1);
	Pres_Curve (&c->rotation_rate, KPM_SIGNAL_NONE, 0, P_ROTATE, 1);
	Pres_Curve (&c->position_rate, KPM_SIGNAL_NONE, 0, P_POSITION, 1);
	Pres_Curve (&c->course, KPM_SIGNAL_NONE, 0, P_COURSE, 1);
	Pres_Curve (&c->look_ahead, KPM_SIGNAL_NONE, 0, P_LOOK, 1);
	Pres_Curve (&c->shake, KPM_SIGNAL_NONE, 0, P_SHAKE, 1);
	c->roll = 0.5f;
	c->shake_hz = 8;
	Pres_Points (p, P_DIST)->y = 100;
	Pres_Points (p, P_HEIGHT)->y = 20;
	Pres_Points (p, P_ROTATE)->y = 5;
	Pres_Points (p, P_POSITION)->y = 6;
	Pres_Points (p, P_COURSE)->y = 0.5f;
	Pres_Points (p, P_LOOK)->y = 10;
	Pres_Points (p, P_SHAKE)->y = 2;
	Pres_Points (p, P_FOV1)->y = 1;
	for (i = 0; i < 3; i++)
	{
		Pres_Points (p, S3 + 8 * i)->x = 50.0f * i;
		Pres_Points (p, S3 + 8 * i)->y = 0.5f;
	}
	fx[0].effect = KPM_EFFECT_SMOKE;
	VectorSet (fx[0].point, 10, -5, 2);
	fx[0].gate.source = KPM_SIGNAL_LOCAL_INT;
	fx[0].gate.index = 1;
	fx[0].gate_bit = 5;
	Pres_Curve (&fx[0].rate, KPM_SIGNAL_NONE, 0, P_RATE0, 1);
	Pres_Points (p, P_RATE0)->y = 10;
	fx[1].effect = KPM_EFFECT_DUST;
	VectorSet (fx[1].point, -10, 5, -2);
	Pres_Curve (&fx[1].rate, KPM_SIGNAL_SPEED, 0, P_RATE1, 2);
	Pres_Points (p, P_RATE1 + 8)->x = 100;
	Pres_Points (p, P_RATE1 + 8)->y = 40;
	ly[0].sound = KPM_SOUND_ENTITY;
	Pres_Curve (&ly[0].volume, KPM_SIGNAL_LOCAL, 0, P_LVOL0, 2);
	Pres_Points (p, P_LVOL0)->y = 0.5f;
	Pres_Points (p, P_LVOL0 + 8)->x = 1;
	Pres_Points (p, P_LVOL0 + 8)->y = 1;
	ly[1].sound = KPM_SOUND_VALUE;
	ly[1].value = 1;
	Pres_Curve (&ly[1].pitch, KPM_SIGNAL_NONE, 0, P_LPITCH1, 1);
	Pres_Points (p, P_LPITCH1)->y = 1.5f;
	strcpy ((char *)p->tables + T_NAMES, "gen/a.wav");
	strcpy ((char *)p->tables + T_NAMES + KPM_MAX_SOUND_NAME, "gen/b.wav");
	strcpy ((char *)p->tables + T_NAMES + 2 * KPM_MAX_SOUND_NAME, "gen/c.wav");
}

// the declaring module with p's declaration and tables and kp_move's variant; NULL: why says why
static movecode_t *Pres_OpenWith (const pres_t *p, int variant, char *why, int whysize)
{
	byte	data[MOVEDECL_TABLES_BUF];
	int		length = Movedecl_MakeTables (data, &p->decl, variant, p->tables, T_END);

	return Movecode_Open (data, length, why, whysize);
}

static movecode_t *Pres_Open (const pres_t *p, char *why, int whysize)
{
	return Pres_OpenWith (p, MOVEDECL_COUNTER, why, whysize);
}

// a change of Pres_Base: a 32-bit value (an integer, or a float's bits) at an offset of the declaration ('d') or of the
// tables ('t': an integer, 'f': a float); where 0 ends a list
typedef struct
{
	char		where;
	size_t		at;
	int32_t		bits;
	float		f;
} poke_t;

#define DK(field, v)	{ 'd', offsetof (kpm_decl_t, field), (int32_t)(v), 0 }
#define TI(at, v)		{ 't', (at), (int32_t)(v), 0 }
#define TF(at, v)		{ 'f', (at), 0, (v) }

static void Pres_Poke (pres_t *p, const poke_t *k)
{
	byte	*base = k->where == 'd' ? (byte *)&p->decl : p->tables;

	if (k->where == 'f')
		memcpy (base + k->at, &k->f, sizeof(k->f));
	else
		memcpy (base + k->at, &k->bits, sizeof(k->bits));
}

// where a field lies in the tables, from the entry, the camera and the curve
#define FOV				(T_E0 + offsetof (kpm_present_t, fov))
#define E0F(f)			(T_E0 + offsetof (kpm_present_t, f))
#define E1F(f)			(T_E1 + offsetof (kpm_present_t, f))
#define CAMC(f)			(T_CAM + offsetof (kpm_camera_t, f))
#define SRC(c)			((c) + offsetof (kpm_curve_t, input.source))
#define IDX(c)			((c) + offsetof (kpm_curve_t, input.index))
#define POFF(c)			((c) + offsetof (kpm_curve_t, points.offset))
#define PCNT(c)			((c) + offsetof (kpm_curve_t, points.count))
#define PSIZ(c)			((c) + offsetof (kpm_curve_t, points.size))

// the reasons, which start with the status's name
#define BL	"KPM_PRESENT_BAD_LOCAL: "
#define BT	"KPM_PRESENT_BAD_TABLE: "
#define BM	"KPM_PRESENT_BAD_MODE: "
#define BV	"KPM_PRESENT_BAD_VIEW: "
#define BS	"KPM_PRESENT_BAD_SIGNAL: "
#define BC	"KPM_PRESENT_BAD_CURVE: "
#define BN	"KPM_PRESENT_BAD_NUMBER: "
#define NZ	"KPM_PRESENT_NOT_ZERO: "
#define BE	"KPM_PRESENT_BAD_EFFECT: "
#define BD	"KPM_PRESENT_BAD_SOUND: "
#define BA	"KPM_PRESENT_BAD_AIM: "

// the field of view's curve given a signal's source and index
#define SIGNAL(name, source, index, why)	{ name, { TI (SRC (FOV), source), TI (IDX (FOV), index) }, why }
#define FOV_INPUT	"present[0].fov.input"
#define CAM0		"present[0].camera[0]"
#define EF0			"present[0].effects[0]"
#define EF1			"present[0].effects[1]"
#define LY0			"present[0].layers[0]"
#define LY1			"present[0].layers[1]"

// where a field of effect j lies in the tables, and the changes that make entry 0 name both effects
#define FXB(j, f)	((size_t)T_FX + (j) * sizeof(kpm_effect_t) + offsetof (kpm_effect_t, f))
#define FXON		TI (E0F (effects.offset), PT (T_FX)), TI (E0F (effects.count), 2), \
					TI (E0F (effects.size), sizeof(kpm_effect_t))

// where a field of layer j lies in the tables, and the changes that make entry 0 name both layers
#define LYB(j, f)	((size_t)T_LAY + (j) * sizeof(kpm_layer_t) + offsetof (kpm_layer_t, f))
#define LAYON		TI (E0F (layers.offset), PT (T_LAY)), TI (E0F (layers.count), 2), \
					TI (E0F (layers.size), sizeof(kpm_layer_t))

// the changes that make layer j play KPM_SOUND_NAMES over the three names at T_NAMES (no value, no pick), and layer 0 so
#define NAMEL(j)	TI (LYB (j, sound), KPM_SOUND_NAMES), TI (LYB (j, names.offset), PT (T_NAMES)), \
					TI (LYB (j, names.count), 3), TI (LYB (j, names.size), sizeof(kpm_sound_t))
#define NAMON		LAYON, NAMEL (0)
#define NM0			"present[0].layers[0].names"
#define PK0			"present[0].layers[0].pick"

// the first effect's point component c at v
#define EPOINT(c, v, why)	{ "point[" #c "] " #v, { FXON, TF (FXB (0, point[c]), v) }, why }

// each refusal of the presentation with its status and reason, the first check that fails when two do, and the values
// at the edges that pass (why NULL: the module opens)
static void test_present_refusals (void)
{
	static const struct
	{
		const char	*what;
		poke_t		pokes[14];
		const char	*why;
	} cases[] = {
		// the local words
		{ "local_floats -1", { DK (local_floats, -1) }, BL "local_floats -1 or local_ints 3 is below 0" },
		{ "local_ints -1", { DK (local_ints, -1) }, BL "local_floats 2 or local_ints -1 is below 0" },
		{ "both below 0", { DK (local_floats, -2), DK (local_ints, -3) }, BL "local_floats -2 or local_ints -3 is below 0" },
		{ "words at -4", { DK (local_offset, -4) }, BL "the 5 local words at -4 do not fit in the memory of 65536" },
		{ "words one past the end", { DK (local_offset, 65536 - 20 + 4) },
			BL "the 5 local words at 65520 do not fit in the memory of 65536" },
		{ "words at the end", { DK (local_offset, 65536 - 20) }, NULL },
		{ "two counts past the range of one", { DK (local_floats, INT32_MAX), DK (local_ints, INT32_MAX),
			DK (local_offset, 0) }, BL "the 4294967294 local words at 0 do not fit in the memory of 65536" },
		{ "as many words as the memory has", { DK (local_floats, 16384), DK (local_ints, 0), DK (local_offset, 0) }, NULL },
		{ "one word more", { DK (local_floats, 16384), DK (local_ints, 1), DK (local_offset, 0) },
			BL "the 16385 local words at 0 do not fit in the memory of 65536" },
		{ "no words, offset -1", { DK (local_floats, 0), DK (local_ints, 0), DK (local_offset, -1) }, NULL },
		{ "no words, the lowest offset", { DK (local_floats, 0), DK (local_ints, 0), DK (local_offset, INT32_MIN) }, NULL },

		// the declaration's span of entries
		{ "present.count -1", { DK (present.count, -1) }, BT "present.count is -1 (0 to 2)" },
		{ "present.count 3", { DK (present.count, 3) }, BT "present.count is 3 (0 to 2)" },
		{ "present.count 1", { DK (present.count, 1) }, NULL },
		{ "present.count 0, any offset and size", { DK (present.count, 0), DK (present.offset, 3), DK (present.size, 7) },
			NULL },
		{ "present.offset 2 past a multiple of 4", { DK (present.offset, PT (T_E0) + 2) },
			BT "present.offset is 4098, not a multiple of 4" },
		{ "present.size 52", { DK (present.size, 52) }, BT "present.size is 52, not 64" },
		{ "present.size 68", { DK (present.size, 68) }, BT "present.size is 68, not 64" },
		{ "present at -4", { DK (present.offset, -4) },
			BT "present of 2 entries at -4 does not fit in the memory of 65536" },
		{ "present one past the end", { DK (present.offset, 65536 - 128 + 4) },
			BT "present of 2 entries at 65412 does not fit in the memory of 65536" },
		{ "present at the end", { DK (present.offset, 65536 - 128) }, BM "present[0].mode is 0, not a declared mode" },

		// an entry's camera span
		{ "camera.count 2", { TI (E0F (camera.count), 2) }, BT "present[0].camera.count is 2 (0 to 1)" },
		{ "camera.count -1", { TI (E0F (camera.count), -1) }, BT "present[0].camera.count is -1 (0 to 1)" },
		{ "camera.count 0, any offset and size", { TI (E0F (camera.count), 0), TI (E0F (camera.offset), 1),
			TI (E0F (camera.size), 2) }, NULL },
		{ "camera.offset 1 past a multiple of 4", { TI (E0F (camera.offset), PT (T_CAM) + 1) },
			BT "present[0].camera.offset is 4225, not a multiple of 4" },
		{ "camera.size 144", { TI (E0F (camera.size), 144) }, BT "present[0].camera.size is 144, not 156" },
		{ "camera at -4", { TI (E0F (camera.offset), -4) },
			BT "present[0].camera of 1 entries at -4 does not fit in the memory of 65536" },
		{ "camera one past the end", { TI (E0F (camera.offset), 65536 - 156 + 4) },
			BT "present[0].camera of 1 entries at 65384 does not fit in the memory of 65536" },
		{ "camera at the end", { TI (E0F (camera.offset), 65536 - 156) },
			BC CAM0 ".distance has no points, which it needs" },
		{ "entry 1's camera.count 2", { TI (E1F (camera.count), 2) }, BT "present[1].camera.count is 2 (0 to 1)" },
		{ "two entries share a camera", { TI (E1F (camera.offset), PT (T_CAM)), TI (E1F (camera.count), 1),
			TI (E1F (camera.size), 156) }, NULL },

		// a curve's span of points
		{ "points.count -1", { TI (PCNT (FOV), -1) },
			BT "present[0].fov.points.count is -1 (0 to 2147483647)" },
		{ "points.offset 2 past a multiple of 4", { TI (POFF (FOV), PT (S3) + 2) },
			BT "present[0].fov.points.offset is 4446, not a multiple of 4" },
		{ "points.size 4", { TI (PSIZ (FOV), 4) }, BT "present[0].fov.points.size is 4, not 8" },
		{ "points one past the end", { TI (POFF (FOV), 65536 - 24 + 4) },
			BT "present[0].fov.points of 3 entries at 65516 does not fit in the memory of 65536" },
		{ "points at the end", { TI (POFF (FOV), 65536 - 24) }, NULL },
		{ "points.count 2147483647", { TI (PCNT (FOV), INT32_MAX) },
			BT "present[0].fov.points of 2147483647 entries at 4444 does not fit in the memory of 65536" },
		{ "no points, any offset, size and no input", { TI (PCNT (FOV), 0), TI (SRC (FOV), 0), TI (POFF (FOV), 1),
			TI (PSIZ (FOV), 3) }, NULL },
		{ "a camera curve's points at -4", { TI (POFF (CAMC (distance)), -4) },
			BT CAM0 ".distance.points of 1 entries at -4 does not fit in the memory of 65536" },
		{ "a camera curve's points 2 past a multiple of 4", { TI (POFF (CAMC (distance)), PT (P_DIST) + 2) },
			BT CAM0 ".distance.points.offset is 4382, not a multiple of 4" },
		{ "two curves share their points", { TI (POFF (CAMC (height)), PT (P_DIST)) }, NULL },

		// the entries' modes
		{ "mode 18, not declared", { TI (E1F (mode), 18) }, BM "present[1].mode is 18, not a declared mode" },
		{ "mode 0, not declared", { TI (E0F (mode), 0) }, BM "present[0].mode is 0, not a declared mode" },
		{ "mode -1", { TI (E0F (mode), -1) }, BM "present[0].mode is -1, not a declared mode" },
		{ "mode 16 twice", { TI (E1F (mode), 16) }, BM "present[1].mode is 16, as present[0].mode is" },
		{ "the modes in the other order", { TI (E0F (mode), 17), TI (E1F (mode), 16) }, NULL },

		// the view bits
		{ "view 8", { TI (E0F (view), 8) }, BV "present[0].view is 8 (bits of 7)" },
		{ "view 16", { TI (E0F (view), 16) }, BV "present[0].view is 16 (bits of 7)" },
		{ "view -1", { TI (E0F (view), -1) }, BV "present[0].view is -1 (bits of 7)" },
		{ "view 1", { TI (E0F (view), KPM_VIEW_ROLL) }, NULL },
		{ "view 2", { TI (E0F (view), KPM_VIEW_PITCH) }, NULL },
		{ "view 4", { TI (E0F (view), KPM_VIEW_HEADING) }, NULL },
		{ "view 7 on mode 16", { TI (E0F (view), KPM_VIEW_ALL) }, NULL },
		{ "view 1 on mode 0", { DK (modes[1], 0), TI (E1F (mode), 0), TI (E1F (view), 1) },
			BV "present[1].view is 1 on mode 0, one of the engine's" },
		{ "view 4 on mode 9", { DK (modes[1], 9), TI (E1F (mode), 9), TI (E1F (view), 4) },
			BV "present[1].view is 4 on mode 9, one of the engine's" },
		{ "view 9 on mode 0: the bits first", { DK (modes[1], 0), TI (E1F (mode), 0), TI (E1F (view), 9) },
			BV "present[1].view is 9 (bits of 7)" },
		{ "no view on mode 0", { DK (modes[1], 0), TI (E1F (mode), 0) }, NULL },
		{ "no view on mode 9", { DK (modes[1], 9), TI (E1F (mode), 9) }, NULL },
		{ "view 7 on mode 255", { DK (modes[1], 255), TI (E1F (mode), 255), TI (E1F (view), 7) }, NULL },

		// the signal of the field of view's curve: its source, and its index within the source's count (2 local floats,
		// 3 local integers, 1 float and 1 integer word in the record, 2 speeds, 3 angles)
		SIGNAL ("source 7", 7, 0, BS FOV_INPUT ".source is 7 (0 to 6)"),
		SIGNAL ("source -1", -1, 0, BS FOV_INPUT ".source is -1 (0 to 6)"),
		SIGNAL ("local 1", KPM_SIGNAL_LOCAL, 1, NULL),
		SIGNAL ("local 2", KPM_SIGNAL_LOCAL, 2, BS FOV_INPUT ".index is 2 (0 to 1 for source 1)"),
		SIGNAL ("local -1", KPM_SIGNAL_LOCAL, -1, BS FOV_INPUT ".index is -1 (0 to 1 for source 1)"),
		SIGNAL ("local integer 2", KPM_SIGNAL_LOCAL_INT, 2, NULL),
		SIGNAL ("local integer 3", KPM_SIGNAL_LOCAL_INT, 3, BS FOV_INPUT ".index is 3 (0 to 2 for source 2)"),
		SIGNAL ("record 0", KPM_SIGNAL_RECORD, 0, NULL),
		SIGNAL ("record 1", KPM_SIGNAL_RECORD, 1, BS FOV_INPUT ".index is 1 (0 to 0 for source 3)"),
		SIGNAL ("record integer 0", KPM_SIGNAL_RECORD_INT, 0, NULL),
		SIGNAL ("record integer 1", KPM_SIGNAL_RECORD_INT, 1, BS FOV_INPUT ".index is 1 (0 to 0 for source 4)"),
		SIGNAL ("speed 1", KPM_SIGNAL_SPEED, 1, NULL),
		SIGNAL ("speed 2", KPM_SIGNAL_SPEED, 2, BS FOV_INPUT ".index is 2 (0 to 1 for source 5)"),
		SIGNAL ("angle 2", KPM_SIGNAL_ANGLE, 2, NULL),
		SIGNAL ("angle 3", KPM_SIGNAL_ANGLE, 3, BS FOV_INPUT ".index is 3 (0 to 2 for source 6)"),
		SIGNAL ("angle -1", KPM_SIGNAL_ANGLE, -1, BS FOV_INPUT ".index is -1 (0 to 2 for source 6)"),
		{ "no local floats, local 0", { DK (local_floats, 0), TI (SRC (FOV), KPM_SIGNAL_LOCAL), TI (IDX (FOV), 0) },
			BS FOV_INPUT ".index is 0 (0 to -1 for source 1)" },

		// a curve's points and its input
		{ "distance has no points", { TI (PCNT (CAMC (distance)), 0) },
			BC CAM0 ".distance has no points, which it needs" },
		{ "height has no points", { TI (PCNT (CAMC (height)), 0) }, BC CAM0 ".height has no points, which it needs" },
		{ "rotation_rate has no points", { TI (PCNT (CAMC (rotation_rate)), 0) },
			BC CAM0 ".rotation_rate has no points, which it needs" },
		{ "position_rate has no points", { TI (PCNT (CAMC (position_rate)), 0) },
			BC CAM0 ".position_rate has no points, which it needs" },
		{ "course has no points", { TI (PCNT (CAMC (course)), 0) }, NULL },
		{ "look_ahead has no points", { TI (PCNT (CAMC (look_ahead)), 0) }, NULL },
		{ "shake has no points, nor shake_hz", { TI (PCNT (CAMC (shake)), 0), TF (CAMC (shake_hz), 0) }, NULL },
		{ "1 point with an input", { TI (SRC (CAMC (distance)), 1) },
			BC CAM0 ".distance has 1 points and an input (source 1, index 0)" },
		{ "1 point with an index and no source", { TI (IDX (CAMC (distance)), 2) },
			BC CAM0 ".distance has 1 points and an input (source 0, index 2)" },
		{ "0 points with an input", { TI (PCNT (CAMC (course)), 0), TI (SRC (CAMC (course)), 5) },
			BC CAM0 ".course has 0 points and an input (source 5, index 0)" },
		{ "0 points with an index and no source", { TI (PCNT (CAMC (course)), 0), TI (IDX (CAMC (course)), 4) },
			BC CAM0 ".course has 0 points and an input (source 0, index 4)" },
		{ "2 points with no input", { TI (POFF (CAMC (distance)), PT (S3)), TI (PCNT (CAMC (distance)), 2) },
			BC CAM0 ".distance has 2 points and no input" },
		{ "3 points with an index and no source", { TI (POFF (CAMC (distance)), PT (S3)),
			TI (PCNT (CAMC (distance)), 3), TI (IDX (CAMC (distance)), 1) },
			BC CAM0 ".distance has 3 points and no input" },
		{ "2 points with an input", { TI (POFF (CAMC (distance)), PT (S3)), TI (PCNT (CAMC (distance)), 2),
			TI (SRC (CAMC (distance)), KPM_SIGNAL_SPEED) }, NULL },
		{ "the field of view with no input", { TI (SRC (FOV), 0) }, BC "present[0].fov has 3 points and no input" },
		{ "the field of view, 1 point with an input", { TI (PCNT (FOV), 1) },
			BC "present[0].fov has 1 points and an input (source 5, index 0)" },

		// a curve's points: finite, x never falling, y in the field's range
		{ "point 0's x is NaN", { TF (S3, NAN) }, BC "present[0].fov's point 0 is not finite" },
		{ "point 0's y is infinite", { TF (S3 + 4, INFINITY) }, BC "present[0].fov's point 0 is not finite" },
		{ "point 1's x is -infinite", { TF (S3 + 8, -INFINITY) }, BC "present[0].fov's point 1 is not finite" },
		{ "point 2's y is NaN", { TF (S3 + 20, NAN) }, BC "present[0].fov's point 2 is not finite" },
		{ "x falls at point 1", { TF (S3 + 8, -1) }, BC "present[0].fov's point 1 has x -1, below point 0's 0" },
		{ "x falls at point 2", { TF (S3 + 16, 49) }, BC "present[0].fov's point 2 has x 49, below point 1's 50" },
		{ "x equal at points 0 and 1", { TF (S3 + 8, 0) }, NULL },
		{ "x equal at all three", { TF (S3 + 8, 0), TF (S3 + 16, 0) }, NULL },
		{ "x below 0 and rising", { TF (S3, -100), TF (S3 + 8, -50), TF (S3 + 16, 0) }, NULL },
		{ "y 181", { TF (S3 + 4, 181) }, BC "present[0].fov's point 0 has y 181 (-180, at most 180)" },
		{ "y -181", { TF (S3 + 12, -181) }, BC "present[0].fov's point 1 has y -181 (-180, at most 180)" },
		{ "y 180 and -180", { TF (S3 + 4, 180), TF (S3 + 12, -180) }, NULL },
		{ "point 0's y before point 1's x", { TF (S3 + 4, 181), TF (S3 + 8, -1) },
			BC "present[0].fov's point 0 has y 181" },
		{ "point 1's x before its y", { TF (S3 + 8, -1), TF (S3 + 12, 181) }, BC "present[0].fov's point 1 has x -1" },

		// the camera's numbers
		{ "roll 0", { TF (CAMC (roll), 0) }, NULL },
		{ "roll -0", { TF (CAMC (roll), -0.0f) }, NULL },
		{ "roll 1", { TF (CAMC (roll), 1) }, NULL },
		{ "roll 1.5", { TF (CAMC (roll), 1.5f) }, BN CAM0 ".roll is 1.5 (0, at most 1)" },
		{ "roll -0.5", { TF (CAMC (roll), -0.5f) }, BN CAM0 ".roll is -0.5 (0, at most 1)" },
		{ "roll NaN", { TF (CAMC (roll), NAN) }, BN CAM0 ".roll is not finite" },
		{ "roll infinite", { TF (CAMC (roll), INFINITY) }, BN CAM0 ".roll is not finite" },
		{ "shake_hz 0 with a shake", { TF (CAMC (shake_hz), 0) }, BN CAM0 ".shake_hz is 0 (above 0, at most " },
		{ "shake_hz -1 with a shake", { TF (CAMC (shake_hz), -1) }, BN CAM0 ".shake_hz is -1 (above 0, at most " },
		{ "shake_hz -0 with a shake", { TF (CAMC (shake_hz), -0.0f) }, BN CAM0 ".shake_hz is -0 (above 0, at most " },
		{ "shake_hz NaN with a shake", { TF (CAMC (shake_hz), NAN) }, BN CAM0 ".shake_hz is not finite" },
		{ "shake_hz infinite with a shake", { TF (CAMC (shake_hz), INFINITY) }, BN CAM0 ".shake_hz is not finite" },
		{ "shake_hz FLT_MAX with a shake", { TF (CAMC (shake_hz), FLT_MAX) }, NULL },
		{ "shake_hz FLT_MIN with a shake", { TF (CAMC (shake_hz), FLT_MIN) }, NULL },
		{ "shake_hz without a shake", { TI (PCNT (CAMC (shake)), 0) },
			NZ CAM0 ".shake_hz is 8, without shake (0)" },
		{ "shake_hz -0 without a shake", { TI (PCNT (CAMC (shake)), 0), TF (CAMC (shake_hz), -0.0f) },
			NZ CAM0 ".shake_hz is -0, without shake (0)" },
		{ "shake_hz NaN without a shake", { TI (PCNT (CAMC (shake)), 0), TF (CAMC (shake_hz), NAN) },
			NZ CAM0 ".shake_hz is " },

		// the aim: aim_rate from 0 and finite; recenter_wait above 0 with an aim_rate, all bits 0 without one
		{ "aim_rate 12, recenter_wait 0.6", { TF (CAMC (aim_rate), 12), TF (CAMC (recenter_wait), 0.6f) }, NULL },
		{ "aim_rate and recenter_wait FLT_MAX", { TF (CAMC (aim_rate), FLT_MAX), TF (CAMC (recenter_wait), FLT_MAX) },
			NULL },
		{ "recenter_wait FLT_MIN", { TF (CAMC (aim_rate), 12), TF (CAMC (recenter_wait), FLT_MIN) }, NULL },
		{ "aim_rate -1", { TF (CAMC (aim_rate), -1), TF (CAMC (recenter_wait), 0.6f) },
			BN CAM0 ".aim_rate is -1 (0, at most " },
		{ "aim_rate NaN", { TF (CAMC (aim_rate), NAN), TF (CAMC (recenter_wait), 0.6f) },
			BN CAM0 ".aim_rate is not finite" },
		{ "aim_rate infinite", { TF (CAMC (aim_rate), INFINITY), TF (CAMC (recenter_wait), 0.6f) },
			BN CAM0 ".aim_rate is not finite" },
		{ "aim_rate -infinite", { TF (CAMC (aim_rate), -INFINITY), TF (CAMC (recenter_wait), 0.6f) },
			BN CAM0 ".aim_rate is not finite" },
		{ "recenter_wait 0 with an aim", { TF (CAMC (aim_rate), 12) },
			BN CAM0 ".recenter_wait is 0 (above 0, at most " },
		{ "recenter_wait -1 with an aim", { TF (CAMC (aim_rate), 12), TF (CAMC (recenter_wait), -1) },
			BN CAM0 ".recenter_wait is -1 (above 0, at most " },
		{ "recenter_wait -0 with an aim", { TF (CAMC (aim_rate), 12), TF (CAMC (recenter_wait), -0.0f) },
			BN CAM0 ".recenter_wait is -0 (above 0, at most " },
		{ "recenter_wait NaN with an aim", { TF (CAMC (aim_rate), 12), TF (CAMC (recenter_wait), NAN) },
			BN CAM0 ".recenter_wait is not finite" },
		{ "recenter_wait infinite with an aim", { TF (CAMC (aim_rate), 12), TF (CAMC (recenter_wait), INFINITY) },
			BN CAM0 ".recenter_wait is not finite" },
		// aim_rate -0 is in its range and its bits are not all 0, so it asks for a wait (the client takes it as no aim)
		{ "aim_rate -0 with no wait", { TF (CAMC (aim_rate), -0.0f) },
			BN CAM0 ".recenter_wait is 0 (above 0, at most " },
		{ "recenter_wait without an aim", { TF (CAMC (recenter_wait), 0.6f) },
			NZ CAM0 ".recenter_wait is 0.6, without aim_rate (0)" },
		{ "recenter_wait -0 without an aim", { TF (CAMC (recenter_wait), -0.0f) },
			NZ CAM0 ".recenter_wait is -0, without aim_rate (0)" },
		{ "recenter_wait NaN without an aim", { TF (CAMC (recenter_wait), NAN) }, NZ CAM0 ".recenter_wait is " },

		// the aim on the engine's modes (entry 0, whose view is 0): refused on 2 to 5 and 7 to 9, after the camera's
		// numbers; 0, 1 and 6 take it, as the module's own 16 does, and a camera without an aim is taken on any of them
#define AIM_ON(m, why) \
		{ "the aim on mode " #m, { DK (modes[0], m), TI (E0F (mode), m), TF (CAMC (aim_rate), 12), \
			TF (CAMC (recenter_wait), 0.6f) }, why }
#define AIM_REFUSED(m)	AIM_ON (m, BA CAM0 ".aim_rate is 12 on mode " #m ", one of 2 to 5 or 7 to 9")
		AIM_ON (0, NULL), AIM_ON (1, NULL), AIM_ON (6, NULL),
		AIM_REFUSED (2), AIM_REFUSED (3), AIM_REFUSED (4), AIM_REFUSED (5),
		AIM_REFUSED (7), AIM_REFUSED (8), AIM_REFUSED (9),
#undef AIM_REFUSED
#undef AIM_ON
		{ "a camera without an aim on mode 4", { DK (modes[0], 4), TI (E0F (mode), 4) }, NULL },
		{ "aim_rate -0 on mode 4, with a wait", { DK (modes[0], 4), TI (E0F (mode), 4), TF (CAMC (aim_rate), -0.0f),
			TF (CAMC (recenter_wait), 0.6f) }, NULL },
		{ "aim_rate FLT_MIN on mode 9", { DK (modes[0], 9), TI (E0F (mode), 9), TF (CAMC (aim_rate), FLT_MIN),
			TF (CAMC (recenter_wait), 0.6f) }, BA CAM0 ".aim_rate is 1.17549e-38 on mode 9, one of 2 to 5 or 7 to 9" },
		{ "an aim's bad number on mode 4: the number first", { DK (modes[0], 4), TI (E0F (mode), 4),
			TF (CAMC (aim_rate), 12) }, BN CAM0 ".recenter_wait is 0 (above 0, at most " },

		// an entry's effects span
		{ "effects named, as the tests write them", { FXON }, NULL },
		{ "effects.count -1", { FXON, TI (E0F (effects.count), -1) },
			BT "present[0].effects.count is -1 (0 to 2147483647)" },
		{ "effects.count 1", { FXON, TI (E0F (effects.count), 1) }, NULL },
		{ "effects.count 0, any offset and size", { FXON, TI (E0F (effects.count), 0), TI (E0F (effects.offset), 1),
			TI (E0F (effects.size), 2) }, NULL },
		{ "effects.offset 2 past a multiple of 4", { FXON, TI (E0F (effects.offset), PT (T_FX) + 2) },
			BT "present[0].effects.offset is 4470, not a multiple of 4" },
		{ "effects.size 44", { FXON, TI (E0F (effects.size), 44) }, BT "present[0].effects.size is 44, not 48" },
		{ "effects.size 52", { FXON, TI (E0F (effects.size), 52) }, BT "present[0].effects.size is 52, not 48" },
		{ "effects at -4", { FXON, TI (E0F (effects.offset), -4) },
			BT "present[0].effects of 2 entries at -4 does not fit in the memory of 65536" },
		{ "effects one past the end", { FXON, TI (E0F (effects.offset), 65536 - 96 + 4) },
			BT "present[0].effects of 2 entries at 65444 does not fit in the memory of 65536" },
		{ "effects at the end", { FXON, TI (E0F (effects.offset), 65536 - 96) }, BE EF0 ".effect is 0 (1 or 2)" },
		{ "effects.count 2147483647", { FXON, TI (E0F (effects.count), INT32_MAX) },
			BT "present[0].effects of 2147483647 entries at 4468 does not fit in the memory of 65536" },
		{ "entry 1's effects.count -1", { FXON, TI (E1F (effects.count), -1) },
			BT "present[1].effects.count is -1 (0 to 2147483647)" },
		{ "two entries share the effects", { FXON, TI (E1F (effects.offset), PT (T_FX)), TI (E1F (effects.count), 2),
			TI (E1F (effects.size), sizeof(kpm_effect_t)) }, NULL },

		// an effect's kind
		{ "effect 0", { FXON, TI (FXB (0, effect), 0) }, BE EF0 ".effect is 0 (1 or 2)" },
		{ "effect 3", { FXON, TI (FXB (0, effect), 3) }, BE EF0 ".effect is 3 (1 or 2)" },
		{ "effect -1", { FXON, TI (FXB (0, effect), -1) }, BE EF0 ".effect is -1 (1 or 2)" },
		{ "effect 3 in the second", { FXON, TI (FXB (1, effect), 3) }, BE EF1 ".effect is 3 (1 or 2)" },
		{ "dust first, smoke second", { FXON, TI (FXB (0, effect), KPM_EFFECT_DUST),
			TI (FXB (1, effect), KPM_EFFECT_SMOKE) }, NULL },

		// an effect's point: each component within KPM_MAX_EXTENT of 0
		EPOINT (0, 4096, NULL),
		EPOINT (0, 4097, BN EF0 ".point[0] is 4097 (-4096, at most 4096)"),
		EPOINT (0, -4096, NULL),
		EPOINT (0, -4097, BN EF0 ".point[0] is -4097 (-4096, at most 4096)"),
		EPOINT (1, 4096, NULL),
		EPOINT (1, 4097, BN EF0 ".point[1] is 4097 (-4096, at most 4096)"),
		EPOINT (1, -4096, NULL),
		EPOINT (1, -4097, BN EF0 ".point[1] is -4097 (-4096, at most 4096)"),
		EPOINT (2, 4096, NULL),
		EPOINT (2, 4097, BN EF0 ".point[2] is 4097 (-4096, at most 4096)"),
		EPOINT (2, -4096, NULL),
		EPOINT (2, -4097, BN EF0 ".point[2] is -4097 (-4096, at most 4096)"),
		EPOINT (0, NAN, BN EF0 ".point[0] is not finite"),
		EPOINT (1, INFINITY, BN EF0 ".point[1] is not finite"),
		EPOINT (2, -INFINITY, BN EF0 ".point[2] is not finite"),
		EPOINT (0, 0, NULL),
		{ "the second's point[2] 5000", { FXON, TF (FXB (1, point[2]), 5000) },
			BN EF1 ".point[2] is 5000 (-4096, at most 4096)" },

		// an effect's rate: points where it needs them, y from 0, an input for two points or more
		{ "rate has no points", { FXON, TI (PCNT (FXB (0, rate)), 0) },
			BC EF0 ".rate has no points, which it needs" },
		{ "the second's rate has no points", { FXON, TI (PCNT (FXB (1, rate)), 0) },
			BC EF1 ".rate has no points, which it needs" },
		{ "rate y 0", { FXON, TF (P_RATE0 + 4, 0) }, NULL },
		{ "rate y -0", { FXON, TF (P_RATE0 + 4, -0.0f) }, NULL },
		{ "rate y below 0", { FXON, TF (P_RATE0 + 4, -0x1p-149f) }, BC EF0 ".rate's point 0 has y -1.4" },
		{ "rate y -1", { FXON, TF (P_RATE0 + 4, -1) }, BC EF0 ".rate's point 0 has y -1 (0, at most " },
		{ "rate y FLT_MAX", { FXON, TF (P_RATE0 + 4, FLT_MAX) }, NULL },
		{ "rate y infinite", { FXON, TF (P_RATE0 + 4, INFINITY) }, BC EF0 ".rate's point 0 is not finite" },
		{ "rate y NaN", { FXON, TF (P_RATE0 + 4, NAN) }, BC EF0 ".rate's point 0 is not finite" },
		{ "the second's second point's y -1", { FXON, TF (P_RATE1 + 12, -1) },
			BC EF1 ".rate's point 1 has y -1 (0, at most " },
		{ "rate x falls", { FXON, TF (P_RATE1 + 8, -1) }, BC EF1 ".rate's point 1 has x -1, below point 0's 0" },
		{ "2 points with no input", { FXON, TI (SRC (FXB (1, rate)), 0) }, BC EF1 ".rate has 2 points and no input" },
		{ "1 point with an input", { FXON, TI (SRC (FXB (0, rate)), KPM_SIGNAL_SPEED) },
			BC EF0 ".rate has 1 points and an input (source 5, index 0)" },
		{ "rate input source 7", { FXON, TI (SRC (FXB (1, rate)), 7) }, BS EF1 ".rate.input.source is 7 (0 to 6)" },
		{ "rate input speed 2", { FXON, TI (IDX (FXB (1, rate)), 2) },
			BS EF1 ".rate.input.index is 2 (0 to 1 for source 5)" },
		{ "rate input a local float", { FXON, TI (SRC (FXB (1, rate)), KPM_SIGNAL_LOCAL) }, NULL },
		{ "rate input a local float 2", { FXON, TI (SRC (FXB (1, rate)), KPM_SIGNAL_LOCAL),
			TI (IDX (FXB (1, rate)), 2) }, BS EF1 ".rate.input.index is 2 (0 to 1 for source 1)" },

		// an effect's gate: none, or an integer word with a bit 0 to 31
		{ "no gate", { FXON, TI (FXB (0, gate.source), 0), TI (FXB (0, gate.index), 0), TI (FXB (0, gate_bit), 0) },
			NULL },
		{ "local integer 2, bit 31", { FXON, TI (FXB (0, gate.index), 2), TI (FXB (0, gate_bit), 31) }, NULL },
		{ "local integer 0, bit 0", { FXON, TI (FXB (0, gate.index), 0), TI (FXB (0, gate_bit), 0) }, NULL },
		{ "record integer 0, bit 7", { FXON, TI (FXB (0, gate.source), KPM_SIGNAL_RECORD_INT),
			TI (FXB (0, gate.index), 0), TI (FXB (0, gate_bit), 7) }, NULL },
		{ "the second's gate", { FXON, TI (FXB (1, gate.source), KPM_SIGNAL_LOCAL_INT), TI (FXB (1, gate_bit), 9) },
			NULL },
		{ "the second's gate source 7", { FXON, TI (FXB (1, gate.source), 7) }, BS EF1 ".gate.source is 7 (0 to 6)" },
		{ "gate_bit 32", { FXON, TI (FXB (0, gate_bit), 32) }, BE EF0 ".gate_bit is 32 (0 to 31; 0 without a gate)" },
		{ "gate_bit -1", { FXON, TI (FXB (0, gate_bit), -1) }, BE EF0 ".gate_bit is -1 (0 to 31; 0 without a gate)" },
		{ "gate_bit INT32_MIN", { FXON, TI (FXB (0, gate_bit), INT32_MIN) },
			BE EF0 ".gate_bit is -2147483648 (0 to 31" },
		{ "gate_bit INT32_MAX", { FXON, TI (FXB (0, gate_bit), INT32_MAX) },
			BE EF0 ".gate_bit is 2147483647 (0 to 31" },
		{ "no gate, bit 1", { FXON, TI (FXB (0, gate.source), 0), TI (FXB (0, gate.index), 0),
			TI (FXB (0, gate_bit), 1) }, BE EF0 ".gate_bit is 1 (0 to 31; 0 without a gate)" },
		{ "no gate, bit 31", { FXON, TI (FXB (0, gate.source), 0), TI (FXB (0, gate.index), 0),
			TI (FXB (0, gate_bit), 31) }, BE EF0 ".gate_bit is 31 (0 to 31; 0 without a gate)" },
		{ "no gate, an index", { FXON, TI (FXB (0, gate.source), 0), TI (FXB (0, gate.index), 1),
			TI (FXB (0, gate_bit), 0) }, NZ EF0 ".gate.index is 1, with no source (0)" },
		{ "no gate, an index and a bit: the index first", { FXON, TI (FXB (0, gate.source), 0),
			TI (FXB (0, gate.index), 1), TI (FXB (0, gate_bit), 3) }, NZ EF0 ".gate.index is 1, with no source (0)" },
		{ "gate source 7", { FXON, TI (FXB (0, gate.source), 7) }, BS EF0 ".gate.source is 7 (0 to 6)" },
		{ "gate source -1", { FXON, TI (FXB (0, gate.source), -1) }, BS EF0 ".gate.source is -1 (0 to 6)" },
		{ "gate local integer 3", { FXON, TI (FXB (0, gate.index), 3) },
			BS EF0 ".gate.index is 3 (0 to 2 for source 2)" },
		{ "gate local integer -1", { FXON, TI (FXB (0, gate.index), -1) },
			BS EF0 ".gate.index is -1 (0 to 2 for source 2)" },
		{ "gate record integer 1", { FXON, TI (FXB (0, gate.source), KPM_SIGNAL_RECORD_INT),
			TI (FXB (0, gate.index), 1) }, BS EF0 ".gate.index is 1 (0 to 0 for source 4)" },
		{ "no local integers, gate local integer 1", { FXON, DK (local_ints, 0) },
			BS EF0 ".gate.index is 1 (0 to -1 for source 2)" },
		{ "gate a local float", { FXON, TI (FXB (0, gate.source), KPM_SIGNAL_LOCAL), TI (FXB (0, gate.index), 0) },
			BS EF0 ".gate.source is 1, not an integer word (2 or 4)" },
		{ "gate a record float", { FXON, TI (FXB (0, gate.source), KPM_SIGNAL_RECORD), TI (FXB (0, gate.index), 0) },
			BS EF0 ".gate.source is 3, not an integer word (2 or 4)" },
		{ "gate the speed", { FXON, TI (FXB (0, gate.source), KPM_SIGNAL_SPEED), TI (FXB (0, gate.index), 1) },
			BS EF0 ".gate.source is 5, not an integer word (2 or 4)" },
		{ "gate an angle", { FXON, TI (FXB (0, gate.source), KPM_SIGNAL_ANGLE), TI (FXB (0, gate.index), 2) },
			BS EF0 ".gate.source is 6, not an integer word (2 or 4)" },
		{ "gate a local float, its index past: the index first", { FXON, TI (FXB (0, gate.source), KPM_SIGNAL_LOCAL),
			TI (FXB (0, gate.index), 2) }, BS EF0 ".gate.index is 2 (0 to 1 for source 1)" },
		{ "gate the speed, its index past: the index first", { FXON, TI (FXB (0, gate.source), KPM_SIGNAL_SPEED),
			TI (FXB (0, gate.index), 2) }, BS EF0 ".gate.index is 2 (0 to 1 for source 5)" },

		// an entry's layers span
		{ "layers named, as the tests write them", { LAYON }, NULL },
		{ "layers.count -1", { LAYON, TI (E0F (layers.count), -1) },
			BT "present[0].layers.count is -1 (0 to 2147483647)" },
		{ "layers.count 1", { LAYON, TI (E0F (layers.count), 1) }, NULL },
		{ "layers.count 0, any offset and size", { LAYON, TI (E0F (layers.count), 0), TI (E0F (layers.offset), 1),
			TI (E0F (layers.size), 2) }, NULL },
		{ "layers.offset 2 past a multiple of 4", { LAYON, TI (E0F (layers.offset), PT (T_LAY) + 2) },
			BT "present[0].layers.offset is 4590, not a multiple of 4" },
		{ "layers.size 88", { LAYON, TI (E0F (layers.size), 88) }, BT "present[0].layers.size is 88, not 108" },
		{ "layers.size 104", { LAYON, TI (E0F (layers.size), 104) }, BT "present[0].layers.size is 104, not 108" },
		{ "layers.size 112", { LAYON, TI (E0F (layers.size), 112) }, BT "present[0].layers.size is 112, not 108" },
		{ "layers at -4", { LAYON, TI (E0F (layers.offset), -4) },
			BT "present[0].layers of 2 entries at -4 does not fit in the memory of 65536" },
		{ "layers one past the end", { LAYON, TI (E0F (layers.offset), 65536 - 216 + 4) },
			BT "present[0].layers of 2 entries at 65324 does not fit in the memory of 65536" },
		{ "layers at the end", { LAYON, TI (E0F (layers.offset), 65536 - 216) },
			BD LY0 ".sound is 0 (1 to 3)" },
		{ "layers.count 2147483647", { LAYON, TI (E0F (layers.count), INT32_MAX) },
			BT "present[0].layers of 2147483647 entries at 4588 does not fit in the memory of 65536" },
		{ "entry 1's layers.count -1", { LAYON, TI (E1F (layers.count), -1) },
			BT "present[1].layers.count is -1 (0 to 2147483647)" },
		{ "two entries share the layers", { LAYON, TI (E1F (layers.offset), PT (T_LAY)), TI (E1F (layers.count), 2),
			TI (E1F (layers.size), sizeof(kpm_layer_t)) }, NULL },

		// a layer's sound source, and the movement value it names (2 values: 0 and 1)
		{ "sound 0", { LAYON, TI (LYB (0, sound), 0) }, BD LY0 ".sound is 0 (1 to 3)" },
		{ "sound 4", { LAYON, TI (LYB (0, sound), 4) }, BD LY0 ".sound is 4 (1 to 3)" },
		{ "sound -1", { LAYON, TI (LYB (0, sound), -1) }, BD LY0 ".sound is -1 (1 to 3)" },
		{ "sound 4 in the second", { LAYON, TI (LYB (1, sound), 4) }, BD LY1 ".sound is 4 (1 to 3)" },
		{ "the value sound first, the entity's second", { LAYON, TI (LYB (0, sound), KPM_SOUND_VALUE),
			TI (LYB (0, value), 1), TI (LYB (1, sound), KPM_SOUND_ENTITY), TI (LYB (1, value), 0) }, NULL },
		{ "value 0", { LAYON, TI (LYB (1, value), 0) }, NULL },
		{ "value 1, the top of 2 values", { LAYON, TI (LYB (1, value), 1) }, NULL },
		{ "value 2", { LAYON, TI (LYB (1, value), 2) }, BD LY1 ".value is 2 (0 to 1)" },
		{ "value -1", { LAYON, TI (LYB (1, value), -1) }, BD LY1 ".value is -1 (0 to 1)" },
		{ "value INT32_MAX", { LAYON, TI (LYB (1, value), INT32_MAX) }, BD LY1 ".value is 2147483647 (0 to 1)" },
		{ "value INT32_MIN", { LAYON, TI (LYB (1, value), INT32_MIN) }, BD LY1 ".value is -2147483648 (0 to 1)" },
		{ "value 3 of 4 values", { LAYON, DK (num_values, 4), TI (LYB (1, value), 3) }, NULL },
		{ "value 4 of 4 values", { LAYON, DK (num_values, 4), TI (LYB (1, value), 4) },
			BD LY1 ".value is 4 (0 to 3)" },
		{ "value 15 of 16 values", { LAYON, DK (num_values, 16), TI (LYB (1, value), 15) }, NULL },
		{ "value 16 of 16 values", { LAYON, DK (num_values, 16), TI (LYB (1, value), 16) },
			BD LY1 ".value is 16 (0 to 15)" },
		{ "no values, value 0", { LAYON, DK (num_values, 0), TI (LYB (1, value), 0) }, BD LY1 ".value is 0 (0 to -1)" },
		{ "the entity's sound with a value", { LAYON, TI (LYB (0, value), 1) },
			NZ LY0 ".value is 1, without KPM_SOUND_VALUE (0)" },
		{ "the entity's sound with value -1", { LAYON, TI (LYB (0, value), -1) },
			NZ LY0 ".value is -1, without KPM_SOUND_VALUE (0)" },
		{ "a bad sound with a value: the sound first", { LAYON, TI (LYB (0, sound), 4), TI (LYB (0, value), 5) },
			BD LY0 ".sound is 4" },

		// a layer's curves: points optional, an input for two points or more; the range of each y is present_ranges'
		{ "volume's points gone, its input kept", { LAYON, TI (PCNT (LYB (0, volume)), 0) },
			BC LY0 ".volume has 0 points and an input (source 1, index 0)" },
		{ "volume's points gone with its input", { LAYON, TI (PCNT (LYB (0, volume)), 0), TI (SRC (LYB (0, volume)), 0) },
			NULL },
		{ "volume with 2 points and no input", { LAYON, TI (SRC (LYB (0, volume)), 0) },
			BC LY0 ".volume has 2 points and no input" },
		{ "gain 0 points with an input", { LAYON, TI (SRC (LYB (0, gain)), KPM_SIGNAL_SPEED) },
			BC LY0 ".gain has 0 points and an input (source 5, index 0)" },
		{ "pitch 0 points with an input", { LAYON, TI (SRC (LYB (0, pitch)), KPM_SIGNAL_SPEED) },
			BC LY0 ".pitch has 0 points and an input (source 5, index 0)" },
		{ "lowpass 0 points with an input", { LAYON, TI (SRC (LYB (0, lowpass)), KPM_SIGNAL_SPEED) },
			BC LY0 ".lowpass has 0 points and an input (source 5, index 0)" },
		{ "pitch's 1 point with an input", { LAYON, TI (SRC (LYB (1, pitch)), KPM_SIGNAL_SPEED) },
			BC LY1 ".pitch has 1 points and an input (source 5, index 0)" },
		{ "a layer's input source 7", { LAYON, TI (SRC (LYB (0, volume)), 7) },
			BS LY0 ".volume.input.source is 7 (0 to 6)" },
		{ "a layer's input local float 2", { LAYON, TI (IDX (LYB (0, volume)), 2) },
			BS LY0 ".volume.input.index is 2 (0 to 1 for source 1)" },
		{ "a layer's volume x falls", { LAYON, TF (P_LVOL0 + 8, -1) },
			BC LY0 ".volume's point 1 has x -1, below point 0's 0" },
		{ "a layer's pitch point not finite", { LAYON, TF (P_LPITCH1 + 4, NAN) },
			BC LY1 ".pitch's point 0 is not finite" },

		// a layer of names: its table (span), the names' bytes are test_present_names', and its pick
		{ "names, no pick: the first name", { NAMON }, NULL },
		{ "names.count 1", { NAMON, TI (LYB (0, names.count), 1) }, NULL },
		{ "names.count 2", { NAMON, TI (LYB (0, names.count), 2) }, NULL },
		{ "names.count 0", { NAMON, TI (LYB (0, names.count), 0) }, BD LY0 " has no names" },
		{ "names.count 0, any offset and size", { NAMON, TI (LYB (0, names.count), 0), TI (LYB (0, names.offset), 1),
			TI (LYB (0, names.size), 2) }, BD LY0 " has no names" },
		{ "names.count -1", { NAMON, TI (LYB (0, names.count), -1) },
			BT NM0 ".count is -1 (0 to 2147483647)" },
		{ "names.count 2147483647", { NAMON, TI (LYB (0, names.count), INT32_MAX) },
			BT NM0 " of 2147483647 entries at 4836 does not fit in the memory of 65536" },
		{ "names.offset 2 past a multiple of 4", { NAMON, TI (LYB (0, names.offset), PT (T_NAMES) + 2) },
			BT NM0 ".offset is 4838, not a multiple of 4" },
		{ "names.size 60", { NAMON, TI (LYB (0, names.size), 60) }, BT NM0 ".size is 60, not 64" },
		{ "names.size 68", { NAMON, TI (LYB (0, names.size), 68) }, BT NM0 ".size is 68, not 64" },
		{ "names at -4", { NAMON, TI (LYB (0, names.offset), -4) },
			BT NM0 " of 3 entries at -4 does not fit in the memory of 65536" },
		{ "names one past the end", { NAMON, TI (LYB (0, names.offset), 65536 - 192 + 4) },
			BT NM0 " of 3 entries at 65348 does not fit in the memory of 65536" },
		{ "names at the end (zeros: empty names)", { NAMON, TI (LYB (0, names.offset), 65536 - 192) },
			BD NM0 "[0] is empty" },
		{ "two layers share the names", { NAMON, NAMEL (1), TI (LYB (1, value), 0) }, NULL },
		{ "names with a value", { NAMON, TI (LYB (0, value), 1) },
			NZ LY0 ".value is 1, without KPM_SOUND_VALUE (0)" },
		{ "the names' sound with no names", { LAYON, TI (LYB (0, sound), KPM_SOUND_NAMES) },
			BD LY0 " has no names" },
		{ "pick local integer 0", { NAMON, TI (LYB (0, pick.source), KPM_SIGNAL_LOCAL_INT) }, NULL },
		{ "pick local integer 2, the last of 3", { NAMON, TI (LYB (0, pick.source), KPM_SIGNAL_LOCAL_INT),
			TI (LYB (0, pick.index), 2) }, NULL },
		{ "pick local integer 3", { NAMON, TI (LYB (0, pick.source), KPM_SIGNAL_LOCAL_INT),
			TI (LYB (0, pick.index), 3) }, BS PK0 ".index is 3 (0 to 2 for source 2)" },
		{ "pick local integer -1", { NAMON, TI (LYB (0, pick.source), KPM_SIGNAL_LOCAL_INT),
			TI (LYB (0, pick.index), -1) }, BS PK0 ".index is -1 (0 to 2 for source 2)" },
		{ "pick record integer 0", { NAMON, TI (LYB (0, pick.source), KPM_SIGNAL_RECORD_INT) }, NULL },
		{ "pick record integer 1", { NAMON, TI (LYB (0, pick.source), KPM_SIGNAL_RECORD_INT),
			TI (LYB (0, pick.index), 1) }, BS PK0 ".index is 1 (0 to 0 for source 4)" },
		{ "pick local float", { NAMON, TI (LYB (0, pick.source), KPM_SIGNAL_LOCAL) },
			BS PK0 ".source is 1, not an integer word (2 or 4)" },
		{ "pick record float", { NAMON, TI (LYB (0, pick.source), KPM_SIGNAL_RECORD) },
			BS PK0 ".source is 3, not an integer word (2 or 4)" },
		{ "pick speed", { NAMON, TI (LYB (0, pick.source), KPM_SIGNAL_SPEED) },
			BS PK0 ".source is 5, not an integer word (2 or 4)" },
		{ "pick angle", { NAMON, TI (LYB (0, pick.source), KPM_SIGNAL_ANGLE) },
			BS PK0 ".source is 6, not an integer word (2 or 4)" },
		{ "pick source 7", { NAMON, TI (LYB (0, pick.source), 7) }, BS PK0 ".source is 7 (0 to 6)" },
		{ "pick source -1", { NAMON, TI (LYB (0, pick.source), -1) }, BS PK0 ".source is -1 (0 to 6)" },
		{ "pick with no source and an index", { NAMON, TI (LYB (0, pick.index), 1) },
			NZ PK0 ".index is 1, with no source (0)" },
		{ "the entity's sound with a pick", { LAYON, TI (LYB (0, pick.source), KPM_SIGNAL_LOCAL_INT) },
			NZ LY0 " has names or a pick, without KPM_SOUND_NAMES" },
		{ "the entity's sound with a pick index", { LAYON, TI (LYB (0, pick.index), 1) },
			NZ LY0 " has names or a pick, without KPM_SOUND_NAMES" },
		{ "the entity's sound with names", { LAYON, TI (LYB (0, names.count), 1) },
			NZ LY0 " has names or a pick, without KPM_SOUND_NAMES" },
		{ "a value's sound with names", { LAYON, TI (LYB (1, names.count), 3) },
			NZ LY1 " has names or a pick, without KPM_SOUND_NAMES" },
		{ "a value's sound with a pick", { LAYON, TI (LYB (1, pick.source), KPM_SIGNAL_LOCAL_INT) },
			NZ LY1 " has names or a pick, without KPM_SOUND_NAMES" },
		{ "no names: an empty table anywhere", { LAYON, TI (LYB (0, names.offset), 1), TI (LYB (0, names.size), 2) },
			NULL },
		{ "no names: the bytes at T_NAMES are not read", { LAYON, TI (T_NAMES, 0) }, NULL },

		// two faults in a layer of names
		{ "the value before the names", { NAMON, TI (LYB (0, value), 5), TI (LYB (0, names.count), 0) },
			NZ LY0 ".value is 5" },
		{ "the names' span before a name", { NAMON, TI (LYB (0, names.count), -1), TI (T_NAMES, 0) },
			BT NM0 ".count is -1" },
		{ "no names before the pick", { NAMON, TI (LYB (0, names.count), 0), TI (LYB (0, pick.source), 7) },
			BD LY0 " has no names" },
		{ "a name before the pick", { NAMON, TI (T_NAMES, 0), TI (LYB (0, pick.source), 7) },
			BD NM0 "[0] is empty" },
		{ "the volume before the pick", { NAMON, TI (LYB (0, pick.source), 7), TI (SRC (LYB (0, volume)), 7) },
			BS LY0 ".volume.input.source is 7" },
		{ "the volume before the names", { NAMON, TI (T_NAMES, 0), TI (SRC (LYB (0, volume)), 7) },
			BS LY0 ".volume.input.source is 7" },
		{ "the last curve before the names", { NAMON, TI (LYB (0, names.count), 0), TI (SRC (LYB (0, lowpass)), 7) },
			BC LY0 ".lowpass has 0 points and an input" },
		{ "the first name before the second", { NAMON, TI (T_NAMES + 64, 0), TI (T_NAMES + 128, 0) },
			BD NM0 "[1] is empty" },
		{ "layer 0's names before layer 1's", { NAMON, NAMEL (1), TI (LYB (1, value), 0), TI (T_NAMES, 0) },
			BD NM0 "[0] is empty" },

		// two faults: the first in the header's order
		{ "the state record before the local words", { DK (state_offset, -4), DK (local_floats, -1) },
			"the declaration's state record of 2 words at -4 does not fit" },
		{ "the local words before the table", { DK (local_floats, -1), DK (present.count, 3) }, BL "local_floats -1" },
		{ "the mode before the view", { TI (E1F (mode), 18), TI (E1F (view), 8) }, BM "present[1].mode is 18" },
		{ "the view before the field of view", { TI (E0F (view), 8), TI (SRC (FOV), 7) }, BV "present[0].view is 8" },
		{ "the field of view before the camera span", { TI (SRC (FOV), 7), TI (E0F (camera.count), 2) },
			BS FOV_INPUT ".source is 7" },
		{ "the camera span before its curves", { TI (E0F (camera.count), 2), TI (PCNT (CAMC (distance)), 0) },
			BT "present[0].camera.count is 2" },
		{ "a curve's points before its input", { TI (POFF (CAMC (distance)), -4), TI (SRC (CAMC (distance)), 1) },
			BT CAM0 ".distance.points of 1" },
		{ "the curves in order", { TI (PCNT (CAMC (height)), 0), TI (PCNT (CAMC (distance)), 0) },
			BC CAM0 ".distance has no points" },
		{ "a curve before a number", { TI (PCNT (CAMC (distance)), 0), TF (CAMC (roll), 2) },
			BC CAM0 ".distance has no points" },
		{ "the roll before shake_hz", { TF (CAMC (roll), 2), TF (CAMC (shake_hz), 0) }, BN CAM0 ".roll is 2" },
		{ "entry 0 before entry 1", { TI (E1F (mode), 18), TI (E0F (view), 8) }, BV "present[0].view is 8" },
		{ "an effect's kind before its point", { FXON, TI (FXB (0, effect), 3), TF (FXB (0, point[0]), 5000) },
			BE EF0 ".effect is 3" },
		{ "a point's components in order", { FXON, TF (FXB (0, point[2]), 5000), TF (FXB (0, point[0]), 5000) },
			BN EF0 ".point[0] is 5000" },
		{ "a point before the gate", { FXON, TF (FXB (0, point[1]), 5000), TI (FXB (0, gate.source), 7) },
			BN EF0 ".point[1] is 5000" },
		{ "the gate before gate_bit", { FXON, TI (FXB (0, gate.source), 7), TI (FXB (0, gate_bit), 99) },
			BS EF0 ".gate.source is 7" },
		{ "the gate before the rate", { FXON, TI (FXB (0, gate.source), 7), TI (PCNT (FXB (0, rate)), 0) },
			BS EF0 ".gate.source is 7" },
		{ "gate_bit before the rate", { FXON, TI (FXB (0, gate_bit), 99), TI (PCNT (FXB (0, rate)), 0) },
			BE EF0 ".gate_bit is 99" },
		{ "gate_bit before the rate's input", { FXON, TI (FXB (0, gate_bit), 99), TI (SRC (FXB (0, rate)), 7) },
			BE EF0 ".gate_bit is 99" },
		{ "effect 0 before effect 1", { FXON, TI (FXB (1, effect), 0), TI (FXB (0, gate_bit), 99) },
			BE EF0 ".gate_bit is 99" },
		{ "the camera's numbers before the effects", { FXON, TF (CAMC (roll), 2), TI (FXB (0, effect), 0) },
			BN CAM0 ".roll is 2" },
		{ "the effects span before its effects", { FXON, TI (E0F (effects.count), -1), TI (FXB (0, effect), 0) },
			BT "present[0].effects.count is -1" },
		{ "entry 0's effects before entry 1's mode", { FXON, TI (E1F (mode), 18), TI (FXB (0, effect), 0) },
			BE EF0 ".effect is 0" },
		{ "the effects before the layers", { LAYON, FXON, TI (FXB (0, effect), 0), TI (LYB (0, sound), 0) },
			BE EF0 ".effect is 0" },
		{ "the layers span before its layers", { LAYON, TI (E0F (layers.count), -1), TI (LYB (0, sound), 0) },
			BT "present[0].layers.count is -1" },
		{ "a layer's sound before its value", { LAYON, TI (LYB (0, sound), 0), TI (LYB (0, value), 9) },
			BD LY0 ".sound is 0" },
		{ "a layer's value before its curves", { LAYON, TI (LYB (1, value), 9), TI (PCNT (LYB (1, pitch)), 0) },
			BD LY1 ".value is 9" },
		{ "layer 0 before layer 1", { LAYON, TI (LYB (1, sound), 4), TI (LYB (0, value), 1) },
			NZ LY0 ".value is 1" },
		{ "the volume before the gain", { LAYON, TI (SRC (LYB (1, gain)), 5), TI (SRC (LYB (1, volume)), 5) },
			BC LY1 ".volume has 0 points and an input" },
		{ "the gain before the pitch", { LAYON, TI (SRC (LYB (0, pitch)), 5), TI (SRC (LYB (0, gain)), 5) },
			BC LY0 ".gain has 0 points and an input" },
		{ "the pitch before the lowpass", { LAYON, TI (SRC (LYB (0, lowpass)), 5), TI (SRC (LYB (0, pitch)), 5) },
			BC LY0 ".pitch has 0 points and an input" },
		{ "entry 0's layers before entry 1's mode", { LAYON, TI (E1F (mode), 18), TI (LYB (0, sound), 0) },
			BD LY0 ".sound is 0" },
	};
	pres_t		pres;
	char		why[256];
	movecode_t	*m;
	int			blocks = fake_zone_blocks, i, j;

	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		Pres_Base (&pres);
		for (j = 0; j < 14 && cases[i].pokes[j].where; j++)
			Pres_Poke (&pres, &cases[i].pokes[j]);
		why[0] = 0;
		m = Pres_Open (&pres, why, sizeof(why));
		TEST_CASE (cases[i].what);
		if (!cases[i].why)
			TEST_CHECK_ (m != NULL, "opens: %s", why);
		else
		{
			TEST_CHECK (m == NULL);
			TEST_CHECK_ (!strncmp (why, cases[i].why, strlen (cases[i].why)), "reason \"%s\", not \"%s\"", why,
				cases[i].why);
		}
		Movecode_Close (m);
	}
	TEST_CHECK (fake_zone_blocks == blocks);
}

// the two layers the tests write open, as an entry's layers, and Pres_Base's own entries name none
static void test_present_layers_base (void)
{
	pres_t			pres;
	char			why[256] = "";
	movecode_t		*m;

	Pres_Base (&pres);
	Pres_Span (&Pres_Entry (&pres, T_E0)->layers, T_LAY, 2, sizeof(kpm_layer_t));
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	TEST_CHECK (Movecode_Presents (m));
	Movecode_Close (m);

	Pres_Base (&pres);
	TEST_CHECK (Pres_Entry (&pres, T_E0)->layers.count == 0 && Pres_Entry (&pres, T_E1)->layers.count == 0);
}

// the unchanged Pres_Base opens, with a presentation
static void test_present_base (void)
{
	pres_t		pres;
	char		why[256] = "";
	movecode_t	*m;

	Pres_Base (&pres);
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	TEST_CHECK (Movecode_Declares (m) && Movecode_Presents (m));
	Movecode_Close (m);
}

// the two effects the tests write open, as an entry's effects, and Pres_Base's own entries name none
static void test_present_effects_base (void)
{
	pres_t			pres;
	char			why[256] = "";
	movecode_t		*m;

	Pres_Base (&pres);
	Pres_Span (&Pres_Entry (&pres, T_E0)->effects, T_FX, 2, sizeof(kpm_effect_t));
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	TEST_CHECK (Movecode_Presents (m));
	Movecode_Close (m);

	Pres_Base (&pres);
	TEST_CHECK (Pres_Entry (&pres, T_E0)->effects.count == 0 && Pres_Entry (&pres, T_E1)->effects.count == 0);
}

// whether the module opens, with both layers named, with the curve at curve in the tables one point at table with y
static qboolean Pres_YOpens (size_t curve, int table, float y, char *why, int whysize)
{
	pres_t		pres;
	movecode_t	*m;

	Pres_Base (&pres);
	Pres_Span (&Pres_Entry (&pres, T_E0)->layers, T_LAY, 2, sizeof(kpm_layer_t));
	Pres_Curve ((kpm_curve_t *)(pres.tables + curve), KPM_SIGNAL_NONE, 0, table, 1);
	Pres_Points (&pres, table)->y = y;
	why[0] = 0;
	m = Pres_Open (&pres, why, whysize);
	Movecode_Close (m);
	return m != NULL;
}

// each curve's y range: both ends pass (a range that starts above 0 passes the smallest number above 0 and refuses 0),
// the next float outside is refused, and so is a number that is not finite. A refusal names the curve's point 0
static void test_present_ranges (void)
{
	static const struct
	{
		const char	*name;
		size_t		curve;
		int			table;
		float		min, max;
		qboolean	min_excluded;	// the range starts above min, not at it
	} fields[] = {
		{ "present[0].camera[0].distance", CAMC (distance), P_DIST, 0, KPM_MAX_COORD, false },
		{ "present[0].camera[0].height", CAMC (height), P_HEIGHT, -KPM_MAX_COORD, KPM_MAX_COORD, false },
		{ "present[0].camera[0].rotation_rate", CAMC (rotation_rate), P_ROTATE, 0, FLT_MAX, true },
		{ "present[0].camera[0].position_rate", CAMC (position_rate), P_POSITION, 0, FLT_MAX, true },
		{ "present[0].camera[0].course", CAMC (course), P_COURSE, 0, 1, false },
		{ "present[0].camera[0].look_ahead", CAMC (look_ahead), P_LOOK, -180, 180, false },
		{ "present[0].camera[0].shake", CAMC (shake), P_SHAKE, 0, KPM_MAX_EXTENT, false },
		{ "present[0].fov", FOV, P_FOV1, -180, 180, false },
		{ "present[0].layers[0].volume", LYB (0, volume), P_SPARE, 0, FLT_MAX, false },
		{ "present[0].layers[0].gain", LYB (0, gain), P_SPARE, 0, FLT_MAX, false },
		{ "present[0].layers[0].pitch", LYB (0, pitch), P_SPARE, 0, FLT_MAX, true },
		{ "present[0].layers[0].lowpass", LYB (0, lowpass), P_SPARE, 0, FLT_MAX, true },
		{ "present[0].layers[1].volume", LYB (1, volume), P_SPARE, 0, FLT_MAX, false },
		{ "present[0].layers[1].gain", LYB (1, gain), P_SPARE, 0, FLT_MAX, false },
		{ "present[0].layers[1].pitch", LYB (1, pitch), P_SPARE, 0, FLT_MAX, true },
		{ "present[0].layers[1].lowpass", LYB (1, lowpass), P_SPARE, 0, FLT_MAX, true },
	};
	const float	bad[] = { NAN, INFINITY, -INFINITY };
	char		why[256], refusal[128];
	int			i, j;

	for (i = 0; i < (int)(sizeof(fields) / sizeof(fields[0])); i++)
	{
		const size_t	curve = fields[i].curve;
		const int		table = fields[i].table;
		const float		min = fields[i].min, max = fields[i].max;

		TEST_CASE (fields[i].name);
		snprintf (refusal, sizeof(refusal), BC "%s's point 0 ", fields[i].name);
		TEST_CHECK_ (Pres_YOpens (curve, table, max, why, sizeof(why)), "the top: %s", why);
		TEST_CHECK (!Pres_YOpens (curve, table, nextafterf (max, INFINITY), why, sizeof(why)));
		TEST_CHECK_ (!strncmp (why, refusal, strlen (refusal)), "above the top: %s", why);
		if (fields[i].min_excluded)
		{
			TEST_CHECK (!Pres_YOpens (curve, table, 0, why, sizeof(why)));
			TEST_CHECK_ (!strncmp (why, refusal, strlen (refusal)), "0: %s", why);
			TEST_CHECK_ (Pres_YOpens (curve, table, nextafterf (0, 1), why, sizeof(why)), "the least above 0: %s", why);
			TEST_CHECK_ (Pres_YOpens (curve, table, 1, why, sizeof(why)), "1: %s", why);
			TEST_CHECK (!Pres_YOpens (curve, table, -1, why, sizeof(why)));
		}
		else
		{
			TEST_CHECK_ (Pres_YOpens (curve, table, min, why, sizeof(why)), "the bottom: %s", why);
			TEST_CHECK (!Pres_YOpens (curve, table, nextafterf (min, -INFINITY), why, sizeof(why)));
			TEST_CHECK_ (!strncmp (why, refusal, strlen (refusal)), "below the bottom: %s", why);
		}
		for (j = 0; j < 3; j++)
		{
			TEST_CHECK (!Pres_YOpens (curve, table, bad[j], why, sizeof(why)));
			TEST_CHECK_ (!strncmp (why, refusal, strlen (refusal)), "not finite: %s", why);
		}
	}
}

// the camera's numbers at their edges: roll from 0 to 1; shake_hz above 0 with a shake, 0 without one
static void test_present_numbers (void)
{
	const size_t	roll = CAMC (roll), hz = CAMC (shake_hz), shake = PCNT (CAMC (shake));
	pres_t			pres;
	char			why[256];
	movecode_t		*m;
	int				i;
	const struct
	{
		const char	*what;
		size_t		at;
		float		v;
		int32_t		shake;		// the shake curve's points
		qboolean	opens;
	} cases[] = {
		{ "roll 1", roll, 1, 1, true },
		{ "roll above 1", roll, nextafterf (1, 2), 1, false },
		{ "roll 0", roll, 0, 1, true },
		{ "roll below 0", roll, nextafterf (0, -1), 1, false },
		{ "shake_hz above 0", hz, nextafterf (0, 1), 1, true },
		{ "shake_hz 0 with a shake", hz, 0, 1, false },
		{ "shake_hz below 0", hz, nextafterf (0, -1), 1, false },
		{ "shake_hz above 0, no shake", hz, nextafterf (0, 1), 0, false },
		{ "shake_hz 0, no shake", hz, 0, 0, true },
	};

	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		Pres_Base (&pres);
		memcpy (pres.tables + cases[i].at, &cases[i].v, sizeof(float));
		memcpy (pres.tables + shake, &cases[i].shake, sizeof(int32_t));
		why[0] = 0;
		m = Pres_Open (&pres, why, sizeof(why));
		TEST_CASE (cases[i].what);
		TEST_CHECK_ ((m != NULL) == cases[i].opens, "%s", why);
		Movecode_Close (m);
	}
}

// the tables a declaration names, added up with a table named twice counted twice, may be as large as the memory and no
// larger: two entries over one camera, each with a field of view of points over zeros
static void test_present_sum (void)
{
	// named: the two entries 128, then for each its field of view's points, the camera 156 and its 7 curves' 56 bytes
	const int	rest = (65536 - 128 - 2 * (156 + 7 * 8)) / 8;
	const char	*const expect[3] = { NULL,
		BT "present[1].camera[0].shake.points makes the tables named 65544 bytes, more than the memory of 65536",
		BT "present[1].fov.points makes the tables named 65876 bytes, more than the memory of 65536" };
	pres_t		pres;
	char		why[256];
	movecode_t	*m;
	int			i, blocks = fake_zone_blocks;

	for (i = 0; i < 3; i++)
	{
		Pres_Base (&pres);
		Pres_Curve (&Pres_Entry (&pres, T_E0)->fov, KPM_SIGNAL_SPEED, 0, 0, i == 2 ? 4096 : 4000);
		Pres_Entry (&pres, T_E0)->fov.points.offset = 8192;
		Pres_Curve (&Pres_Entry (&pres, T_E1)->fov, KPM_SIGNAL_SPEED, 0, 0, i == 2 ? 4096 : rest - 4000 + i);
		Pres_Entry (&pres, T_E1)->fov.points.offset = 8192;
		Pres_Span (&Pres_Entry (&pres, T_E1)->camera, T_CAM, 1, sizeof(kpm_camera_t));
		why[0] = 0;
		m = Pres_Open (&pres, why, sizeof(why));
		TEST_CASE_ ("%d", i);
		if (!expect[i])
			TEST_CHECK_ (m != NULL, "opens: %s", why);
		else
		{
			TEST_CHECK (m == NULL);
			TEST_CHECK_ (!strncmp (why, expect[i], strlen (expect[i])), "reason \"%s\", not \"%s\"", why, expect[i]);
		}
		Movecode_Close (m);
	}
	TEST_CHECK (fake_zone_blocks == blocks);
}

// the effects' table in the sum: as many as fit with the tables named so far are read (the first has no kind: refused
// as an effect), one more is refused as a table. Named before them: the entries 128, entry 0's field of view 24, its
// camera 156 and the camera's 7 curves' 56 bytes
static void test_present_effects_sum (void)
{
	const int	room = (65536 - 128 - 24 - 156 - 7 * 8) / (int)sizeof(kpm_effect_t);
	pres_t		pres;
	char		why[256], expect[160];
	movecode_t	*m;
	int			i, blocks = fake_zone_blocks;

	for (i = 0; i < 2; i++)
	{
		Pres_Base (&pres);
		Pres_Span (&Pres_Entry (&pres, T_E0)->effects, 0, room + i, sizeof(kpm_effect_t));
		Pres_Entry (&pres, T_E0)->effects.offset = 0;	// from the memory's start, where that many fit
		why[0] = 0;
		m = Pres_Open (&pres, why, sizeof(why));
		TEST_CASE_ ("%d effects", room + i);
		TEST_CHECK (m == NULL);
		if (!i)
			snprintf (expect, sizeof(expect), BE EF0 ".effect is 0 (1 or 2)");
		else
			snprintf (expect, sizeof(expect),
				BT "present[0].effects makes the tables named %d bytes, more than the memory of 65536",
				128 + 24 + 156 + 7 * 8 + (room + 1) * (int)sizeof(kpm_effect_t));
		TEST_CHECK_ (!strncmp (why, expect, strlen (expect)), "reason \"%s\", not \"%s\"", why, expect);
		Movecode_Close (m);
	}
	TEST_CHECK (fake_zone_blocks == blocks);
}

// the layers' table in the sum, as the effects' is: as many as fit with the tables named so far are read (the first has
// no sound source: refused as a layer), one more is refused as a table
static void test_present_layers_sum (void)
{
	const int	room = (65536 - 128 - 24 - 156 - 7 * 8) / (int)sizeof(kpm_layer_t);
	pres_t		pres;
	char		why[256], expect[160];
	movecode_t	*m;
	int			i, blocks = fake_zone_blocks;

	for (i = 0; i < 2; i++)
	{
		Pres_Base (&pres);
		Pres_Span (&Pres_Entry (&pres, T_E0)->layers, 0, room + i, sizeof(kpm_layer_t));
		Pres_Entry (&pres, T_E0)->layers.offset = 0;
		why[0] = 0;
		m = Pres_Open (&pres, why, sizeof(why));
		TEST_CASE_ ("%d layers", room + i);
		TEST_CHECK (m == NULL);
		if (!i)
			snprintf (expect, sizeof(expect), BD LY0 ".sound is 0 (1 to 3)");
		else
			snprintf (expect, sizeof(expect),
				BT "present[0].layers makes the tables named %d bytes, more than the memory of 65536",
				128 + 24 + 156 + 7 * 8 + (room + 1) * (int)sizeof(kpm_layer_t));
		TEST_CHECK_ (!strncmp (why, expect, strlen (expect)), "reason \"%s\", not \"%s\"", why, expect);
		Movecode_Close (m);
	}
	TEST_CHECK (fake_zone_blocks == blocks);
}

// the layer's 108 bytes: the curves, then the names' span and the pick; a name is 64 bytes
static void test_present_layer_layout (void)
{
	TEST_CHECK (sizeof(kpm_layer_t) == 108 && sizeof(kpm_sound_t) == 64 && KPM_MAX_SOUND_NAME == 64);
	TEST_CHECK (offsetof (kpm_layer_t, volume) == 8 && offsetof (kpm_layer_t, lowpass) == 68);
	TEST_CHECK (offsetof (kpm_layer_t, names) == 88 && sizeof(((kpm_layer_t *)0)->names) == 12);
	TEST_CHECK (offsetof (kpm_layer_t, pick) == 100 && sizeof(((kpm_layer_t *)0)->pick) == 8);
	TEST_CHECK (KPM_SOUND_ENTITY == 1 && KPM_SOUND_VALUE == 2 && KPM_SOUND_NAMES == 3);
}

// the layers' names with a layer of names written as NAMON does: the module opens, and Pres_Base's own layers have none
static void test_present_names_base (void)
{
	static const poke_t	on[] = { NAMON, { 0, 0, 0, 0 } };
	pres_t				pres;
	char				why[256] = "";
	movecode_t			*m;
	int					i;

	Pres_Base (&pres);
	for (i = 0; on[i].where; i++)
		Pres_Poke (&pres, &on[i]);
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	TEST_CHECK (Movecode_Presents (m));
	Movecode_Close (m);

	Pres_Base (&pres);
	TEST_CHECK (!strcmp ((const char *)pres.tables + T_NAMES, "gen/a.wav")
		&& !strcmp ((const char *)pres.tables + T_NAMES + 64, "gen/b.wav")
		&& !strcmp ((const char *)pres.tables + T_NAMES + 128, "gen/c.wav"));
}

// each name's bytes: ended by 0 within 64 bytes, not empty, every byte before the end from 33 to 126 and every byte after
// it 0. A name of 63 bytes passes and one of 64 with no 0 is refused, at each of the three names
static void test_present_names (void)
{
	static const poke_t	on[] = { NAMON, { 0, 0, 0, 0 } };
	static const struct
	{
		const char	*what;
		int			j;			// the name
		int			fill;		// its bytes: this many 'a' then 0s; -1: as written ("gen/a.wav" and the like)
		int			at;			// then this byte (-1: none)
		int			value;		// set to this
		const char	*why;
	} cases[] = {
		{ "as written", 0, -1, -1, 0, NULL },
		{ "1 byte", 0, 1, -1, 0, NULL },
		{ "63 bytes", 0, 63, -1, 0, NULL },
		{ "63 bytes in the second", 1, 63, -1, 0, NULL },
		{ "63 bytes in the third", 2, 63, -1, 0, NULL },
		{ "64 bytes and no end", 0, 64, -1, 0, BD NM0 "[0] is not ended within 64 bytes" },
		{ "64 bytes and no end in the second", 1, 64, -1, 0, BD NM0 "[1] is not ended within 64 bytes" },
		{ "64 bytes and no end in the third", 2, 64, -1, 0, BD NM0 "[2] is not ended within 64 bytes" },
		{ "63 bytes, the last 'a'", 0, 63, 63, 'a', BD NM0 "[0] is not ended within 64 bytes" },
		{ "empty", 0, 0, -1, 0, BD NM0 "[0] is empty" },
		{ "empty second", 1, 0, -1, 0, BD NM0 "[1] is empty" },
		{ "empty third", 2, 0, -1, 0, BD NM0 "[2] is empty" },
		{ "byte 33", 0, -1, 3, 33, NULL },
		{ "byte 126", 0, -1, 3, 126, NULL },
		{ "byte 32 (space)", 0, -1, 3, 32, BD NM0 "[0] has byte 32 at 3 (33 to 126 before its end)" },
		{ "byte 31", 0, -1, 3, 31, BD NM0 "[0] has byte 31 at 3 (33 to 126 before its end)" },
		{ "byte 9 (tab)", 0, -1, 4, 9, BD NM0 "[0] has byte 9 at 4 (33 to 126 before its end)" },
		{ "byte 1 first", 0, -1, 0, 1, BD NM0 "[0] has byte 1 at 0 (33 to 126 before its end)" },
		{ "byte 127", 0, -1, 3, 127, BD NM0 "[0] has byte 127 at 3 (33 to 126 before its end)" },
		{ "byte 128", 0, -1, 3, 128, BD NM0 "[0] has byte 128 at 3 (33 to 126 before its end)" },
		{ "byte 255", 0, -1, 3, 255, BD NM0 "[0] has byte 255 at 3 (33 to 126 before its end)" },
		{ "byte 32 last before the end", 0, 63, 62, 32, BD NM0 "[0] has byte 32 at 62 (33 to 126 before its end)" },
		{ "byte 32 in the second", 1, -1, 3, 32, BD NM0 "[1] has byte 32 at 3 (33 to 126 before its end)" },
		{ "byte 127 in the third", 2, -1, 3, 127, BD NM0 "[2] has byte 127 at 3 (33 to 126 before its end)" },
		{ "ended early, bytes after", 0, -1, 3, 0, BD NM0 "[0] has byte 97 at 4, after its end (0)" },
		{ "a byte after the end", 0, 3, 4, 'b', BD NM0 "[0] has byte 98 at 4, after its end (0)" },
		{ "the last byte after the end", 0, 3, 63, 1, BD NM0 "[0] has byte 1 at 63, after its end (0)" },
		{ "byte 255 after the end", 1, 3, 10, 255, BD NM0 "[1] has byte 255 at 10, after its end (0)" },
		{ "3 bytes and 0s", 0, 3, 3, 0, NULL },
	};
	pres_t		pres;
	char		why[256];
	movecode_t	*m;
	int			blocks = fake_zone_blocks, i, j;

	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		byte	*name;

		Pres_Base (&pres);
		for (j = 0; on[j].where; j++)
			Pres_Poke (&pres, &on[j]);
		name = pres.tables + T_NAMES + cases[i].j * KPM_MAX_SOUND_NAME;
		if (cases[i].fill >= 0)
		{
			memset (name, 0, KPM_MAX_SOUND_NAME);
			memset (name, 'a', (size_t)cases[i].fill);
		}
		if (cases[i].at >= 0)
			name[cases[i].at] = (byte)cases[i].value;
		why[0] = 0;
		m = Pres_Open (&pres, why, sizeof(why));
		TEST_CASE (cases[i].what);
		if (!cases[i].why)
			TEST_CHECK_ (m != NULL, "opens: %s", why);
		else
		{
			TEST_CHECK (m == NULL);
			TEST_CHECK_ (!strncmp (why, cases[i].why, strlen (cases[i].why)), "reason \"%s\", not \"%s\"", why,
				cases[i].why);
		}
		Movecode_Close (m);
	}
	TEST_CHECK (fake_zone_blocks == blocks);
}

// the names' table in the sum: a second layer's names, as many as fit with the tables named so far (layer 0's names too)
// are read (the first is empty: refused as a name), one more is refused as a table
static void test_present_names_sum (void)
{
	// named before layer 1's names: the entries 128, entry 0's field of view 24, its camera 156 and the camera's curves
	// 56, its two layers, layer 0's volume's two points and its three names, and layer 1's pitch's one point
	const int	before = 128 + 24 + 156 + 7 * 8 + 2 * (int)sizeof(kpm_layer_t) + 2 * 8 + 3 * KPM_MAX_SOUND_NAME + 8;
	const int	room = (65536 - before) / KPM_MAX_SOUND_NAME;
	pres_t		pres;
	char		why[256], expect[200];
	movecode_t	*m;
	kpm_layer_t	*ly;
	int			i, blocks = fake_zone_blocks;

	for (i = 0; i < 2; i++)
	{
		Pres_Base (&pres);
		Pres_Span (&Pres_Entry (&pres, T_E0)->layers, T_LAY, 2, sizeof(kpm_layer_t));
		ly = (kpm_layer_t *)(pres.tables + T_LAY);
		ly[0].sound = KPM_SOUND_NAMES;
		Pres_Span (&ly[0].names, T_NAMES, 3, sizeof(kpm_sound_t));
		ly[1].sound = KPM_SOUND_NAMES;
		ly[1].value = 0;
		Pres_Span (&ly[1].names, 0, room + i, sizeof(kpm_sound_t));
		ly[1].names.offset = 0;
		why[0] = 0;
		m = Pres_Open (&pres, why, sizeof(why));
		TEST_CASE_ ("%d names", room + i);
		TEST_CHECK (m == NULL);
		if (!i)
			snprintf (expect, sizeof(expect), BD "present[0].layers[1].names[0] is empty");
		else
			snprintf (expect, sizeof(expect),
				BT "present[0].layers[1].names makes the tables named %d bytes, more than the memory of 65536",
				before + (room + 1) * KPM_MAX_SOUND_NAME);
		TEST_CHECK_ (!strncmp (why, expect, strlen (expect)), "reason \"%s\", not \"%s\"", why, expect);
		Movecode_Close (m);
	}
	TEST_CHECK (fake_zone_blocks == blocks);
}

// Movecode_View of a layer of names: its names' table and pick where they lie in the image
static void test_present_names_view (void)
{
	pres_t				pres;
	char				why[256] = "";
	movecode_t			*m;
	movecode_view_t		view;
	kpm_layer_t			*written = (kpm_layer_t *)(pres.tables + T_LAY);
	const kpm_layer_t	*ly;
	const kpm_sound_t	*names;
	int					blocks = fake_zone_blocks;

	Pres_Base (&pres);
	Pres_Span (&Pres_Entry (&pres, T_E0)->layers, T_LAY, 2, sizeof(kpm_layer_t));
	written[0].sound = KPM_SOUND_NAMES;
	Pres_Span (&written[0].names, T_NAMES, 3, sizeof(kpm_sound_t));
	written[0].pick.source = KPM_SIGNAL_LOCAL_INT;
	written[0].pick.index = 2;
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);

	Movecode_View (m, 16, &view);
	TEST_ASSERT (view.present != NULL && view.present->layers.count == 2);
	ly = (const kpm_layer_t *)(view.image + view.present->layers.offset);
	TEST_CHECK (ly[0].sound == KPM_SOUND_NAMES && ly[0].names.count == 3 && ly[0].names.size == (int)sizeof(kpm_sound_t)
		&& ly[0].names.offset == PT (T_NAMES));
	TEST_CHECK (ly[0].pick.source == KPM_SIGNAL_LOCAL_INT && ly[0].pick.index == 2);
	names = (const kpm_sound_t *)(view.image + ly[0].names.offset);
	TEST_CHECK (!strcmp (names[0].name, "gen/a.wav") && !strcmp (names[1].name, "gen/b.wav")
		&& !strcmp (names[2].name, "gen/c.wav"));
	TEST_CHECK (ly[1].sound == KPM_SOUND_VALUE && ly[1].names.count == 0 && ly[1].pick.source == KPM_SIGNAL_NONE);
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// the declaration's size is 88 (a 1.23 declaration, which ends where the local words begin) or 112; a declaration must
// lie in the memory whole
static void test_decl_size_edges (void)
{
	static const struct
	{
		const char	*what;
		int			size;			// the size the declaration states
		int			bytes;			// the bytes of the declaration the memory has, at at
		int			at;
		qboolean	presents;		// a declaration that opens: Movecode_Presents
		const char	*why;			// NULL: it opens
	} cases[] = {
		{ "88 bytes at the end of the memory", 88, 88, 65536 - 88, false, NULL },
		{ "112 bytes at the end of the memory", 112, 112, 65536 - 112, true, NULL },
		{ "112 bytes in 100 of room", 112, 4, 65536 - 100, false,
			"kp_decl_offset gave 65436: the 112 bytes of the declaration do not fit in the memory of 65536" },
		{ "size 89", 89, 4, 65536 - 100, false, "the declaration's size is 89, not 88 or 112" },
		{ "size 111", 111, 4, 65536 - 200, false, "the declaration's size is 111, not 88 or 112" },
		{ "size 113", 113, 4, 65536 - 200, false, "the declaration's size is 113, not 88 or 112" },
		{ "size 0", 0, 4, 65536 - 200, false, "the declaration's size is 0, not 88 or 112" },
		{ "size -88", -88, 4, 65536 - 200, false, "the declaration's size is -88, not 88 or 112" },
	};
	kpm_decl_t	decl;
	byte		data[MOVEDECL_TABLES_BUF], bytes[sizeof(kpm_decl_t)];
	char		why[256];
	movecode_t	*m;
	int			i, length, blocks = fake_zone_blocks;

	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		Movedecl_Default (&decl);
		decl.size = cases[i].size;
		memcpy (bytes, &decl, sizeof(bytes));
		length = Movedecl_MakeTablesAt (data, &decl, cases[i].at, MOVEDECL_COUNTER, cases[i].at, bytes, cases[i].bytes);
		why[0] = 0;
		m = Movecode_Open (data, length, why, sizeof(why));
		TEST_CASE (cases[i].what);
		if (!cases[i].why)
		{
			TEST_CHECK_ (m != NULL, "opens: %s", why);
			if (m)
				TEST_CHECK (Movecode_Presents (m) == cases[i].presents);
		}
		else
		{
			TEST_CHECK (m == NULL);
			TEST_CHECK_ (!strcmp (why, cases[i].why), "reason \"%s\", not \"%s\"", why, cases[i].why);
		}
		Movecode_Close (m);
	}
	TEST_CHECK (fake_zone_blocks == blocks);
}

// a declaration of 88 bytes is read as far as it goes: what lies after it, whatever it is, is not read, and the module
// has no local words and no presentation; one of 112 bytes presents; a module with no declaration does not
static void test_present_presents (void)
{
	pres_t			pres;
	char			why[256] = "";
	movecode_t		*m;
	movecode_view_t	view;
	pmove_t			pm;
	pmstate_t		state;
	int				blocks = fake_zone_blocks;

	Pres_Base (&pres);
	pres.decl.size = KPM_DECL_SIZE_1;
	pres.decl.local_floats = -5;				// garbage after the 88th byte
	pres.decl.local_ints = 1000000;
	pres.decl.local_offset = -1;
	pres.decl.present.count = 99;
	pres.decl.present.offset = 3;
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	TEST_CHECK (Movecode_Declares (m) && !Movecode_Presents (m));
	Movecode_View (m, 16, &view);
	TEST_CHECK (view.image && !view.present && view.state_floats == 1 && view.state_ints == 1
		&& view.local_floats == 0 && view.local_ints == 0);
	Test_Pmove (&pm);
	Test_State (&state);
	TEST_CHECK_ (Test_StepState (m, &pm, &state, why, sizeof(why)), "%s", why);
	TEST_CHECK (Movecode_Local (m) == NULL);
	Movecode_Close (m);

	Pres_Base (&pres);
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	TEST_CHECK (Movecode_Presents (m));
	Movecode_Close (m);

	m = OPEN (mod_poke);						// no declaration
	TEST_CHECK (!Movecode_Declares (m) && !Movecode_Presents (m));
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// Movecode_View: a declared type's entry, the image it lies in and the signals' counts; all 0 for a type the module does
// not declare; an entry is found by its mode, not its place
static void test_present_view (void)
{
	static const int	undeclared[] = { PM_NORMAL, PM_FREEZE, 15, 18, 255, -1 };
	pres_t				pres;
	char				why[256] = "";
	movecode_t			*m;
	movecode_view_t		view, none;
	const kpm_camera_t	*camera;
	const kpm_point_t	*point;
	const byte			*image;
	byte				copy[T_END];
	pmove_t				pm;
	pmstate_t			state;
	int					i, blocks = fake_zone_blocks;

	memset (&none, 0, sizeof(none));
	Pres_Base (&pres);
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);

	Movecode_View (m, 16, &view);
	TEST_ASSERT (view.present != NULL && view.image != NULL);
	if (!view.present || !view.image)
		return;		// (TEST_ASSERT has stopped the test; the analyser does not know it)
	TEST_CHECK ((const byte *)view.present == view.image + PT (T_E0) && view.present->mode == 16);
	TEST_CHECK (view.state_floats == 1 && view.state_ints == 1 && view.local_floats == 2 && view.local_ints == 3);
	TEST_CHECK (view.present->camera.count == 1 && view.present->fov.points.count == 3);
	camera = (const kpm_camera_t *)(view.image + view.present->camera.offset);
	point = (const kpm_point_t *)(view.image + camera->distance.points.offset);
	TEST_CHECK (camera->roll == 0.5f && camera->shake_hz == 8 && point->x == 0 && point->y == 100);

	Movecode_View (m, 17, &view);
	TEST_ASSERT (view.present != NULL);
	if (!view.present)
		return;
	TEST_CHECK ((const byte *)view.present == view.image + PT (T_E1) && view.present->mode == 17);
	TEST_CHECK (view.present->camera.count == 0 && view.local_floats == 2);

	for (i = 0; i < (int)(sizeof(undeclared) / sizeof(undeclared[0])); i++)
	{
		memset (&view, 0xFF, sizeof(view));
		Movecode_View (m, undeclared[i], &view);
		TEST_CASE_ ("type %d", undeclared[i]);
		TEST_CHECK (!memcmp (&view, &none, sizeof(view)));
	}

	// the image is never written: after a step the tables are as they were
	Movecode_View (m, 16, &view);
	image = view.image;
	memcpy (copy, view.image + MOVEDECL_TABLES, T_END);
	Test_Pmove (&pm);
	Test_State (&state);
	TEST_CHECK_ (Test_StepState (m, &pm, &state, why, sizeof(why)), "%s", why);
	Movecode_View (m, 16, &view);
	TEST_CHECK (view.image == image && !memcmp (copy, view.image + MOVEDECL_TABLES, T_END));
	Movecode_Close (m);

	// a declared mode with no entry still has its counts, and no entry
	Pres_Base (&pres);
	pres.decl.present.count = 1;
	Pres_Entry (&pres, T_E0)->mode = 17;
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	Movecode_View (m, 16, &view);
	TEST_CHECK (view.present == NULL && view.image != NULL && view.state_floats == 1 && view.local_ints == 3);
	Movecode_View (m, 17, &view);
	TEST_CHECK (view.present != NULL && view.present->mode == 17 && view.present->camera.count == 1);
	Movecode_Close (m);

	// the entries in the other order
	Pres_Base (&pres);
	Pres_Entry (&pres, T_E0)->mode = 17;
	Pres_Entry (&pres, T_E1)->mode = 16;
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	Movecode_View (m, 16, &view);
	TEST_CHECK (view.present != NULL && (const byte *)view.present == view.image + PT (T_E1));
	Movecode_View (m, 17, &view);
	TEST_CHECK (view.present != NULL && (const byte *)view.present == view.image + PT (T_E0));
	Movecode_Close (m);

	// no entries at all
	Pres_Base (&pres);
	pres.decl.present.count = 0;
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	Movecode_View (m, 16, &view);
	TEST_CHECK (view.present == NULL && view.image != NULL && view.local_floats == 2);
	Movecode_Close (m);

	// a module with no declaration declares no type
	m = OPEN (mod_poke);
	Movecode_View (m, PM_NORMAL, &view);
	TEST_CHECK (!memcmp (&view, &none, sizeof(view)));
	Movecode_View (m, 16, &view);
	TEST_CHECK (!memcmp (&view, &none, sizeof(view)));
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// Movecode_View of an entry with effects: the table where it lies in the image, entry 1 with none
static void test_present_effects_view (void)
{
	pres_t				pres;
	char				why[256] = "";
	movecode_t			*m;
	movecode_view_t		view;
	const kpm_effect_t	*fx;
	const kpm_point_t	*rate;
	int					blocks = fake_zone_blocks;

	Pres_Base (&pres);
	Pres_Span (&Pres_Entry (&pres, T_E0)->effects, T_FX, 2, sizeof(kpm_effect_t));
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);

	Movecode_View (m, 16, &view);
	TEST_ASSERT (view.present != NULL);
	if (!view.present)
		return;		// (TEST_ASSERT has stopped the test; the analyser does not know it)
	TEST_ASSERT (view.present->effects.count == 2 && view.present->effects.size == (int)sizeof(kpm_effect_t));
	fx = (const kpm_effect_t *)(view.image + view.present->effects.offset);
	TEST_CHECK (fx == (const kpm_effect_t *)(view.image + PT (T_FX)));
	TEST_CHECK (fx[0].effect == KPM_EFFECT_SMOKE);
	TEST_CHECK (fx[0].point[0] == 10 && fx[0].point[1] == -5 && fx[0].point[2] == 2);
	TEST_CHECK (fx[0].gate.source == KPM_SIGNAL_LOCAL_INT && fx[0].gate.index == 1 && fx[0].gate_bit == 5);
	rate = (const kpm_point_t *)(view.image + fx[0].rate.points.offset);
	TEST_CHECK (fx[0].rate.points.count == 1 && rate[0].y == 10);
	TEST_CHECK (fx[1].effect == KPM_EFFECT_DUST && fx[1].point[0] == -10 && fx[1].gate.source == KPM_SIGNAL_NONE);
	rate = (const kpm_point_t *)(view.image + fx[1].rate.points.offset);
	TEST_CHECK (fx[1].rate.input.source == KPM_SIGNAL_SPEED && fx[1].rate.points.count == 2 && rate[1].x == 100
		&& rate[1].y == 40);

	Movecode_View (m, 17, &view);
	TEST_ASSERT (view.present != NULL);
	TEST_CHECK (view.present->effects.count == 0);
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// Movecode_View of an entry with layers: the table where it lies in the image, entry 1 with none
static void test_present_layers_view (void)
{
	pres_t				pres;
	char				why[256] = "";
	movecode_t			*m;
	movecode_view_t		view;
	const kpm_layer_t	*ly;
	const kpm_point_t	*points;
	int					blocks = fake_zone_blocks;

	Pres_Base (&pres);
	Pres_Span (&Pres_Entry (&pres, T_E0)->layers, T_LAY, 2, sizeof(kpm_layer_t));
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);

	Movecode_View (m, 16, &view);
	TEST_ASSERT (view.present != NULL);
	if (!view.present)
		return;		// (TEST_ASSERT has stopped the test; the analyser does not know it)
	TEST_ASSERT (view.present->layers.count == 2 && view.present->layers.size == (int)sizeof(kpm_layer_t));
	ly = (const kpm_layer_t *)(view.image + view.present->layers.offset);
	TEST_CHECK (ly == (const kpm_layer_t *)(view.image + PT (T_LAY)));
	TEST_CHECK (ly[0].sound == KPM_SOUND_ENTITY && ly[0].value == 0 && ly[0].gain.points.count == 0
		&& ly[0].pitch.points.count == 0 && ly[0].lowpass.points.count == 0);
	points = (const kpm_point_t *)(view.image + ly[0].volume.points.offset);
	TEST_CHECK (ly[0].volume.input.source == KPM_SIGNAL_LOCAL && ly[0].volume.points.count == 2 && points[0].y == 0.5f
		&& points[1].x == 1 && points[1].y == 1);
	TEST_CHECK (ly[1].sound == KPM_SOUND_VALUE && ly[1].value == 1 && ly[1].volume.points.count == 0);
	points = (const kpm_point_t *)(view.image + ly[1].pitch.points.offset);
	TEST_CHECK (ly[1].pitch.points.count == 1 && points[0].y == 1.5f);

	Movecode_View (m, 17, &view);
	TEST_ASSERT (view.present != NULL);
	TEST_CHECK (view.present->layers.count == 0);
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// Movecode_Local: the words the last step left, only when it succeeded and the module declares some. Here they lie over
// the counter's record (float word 0, integer word 1, then three words of 0)
static void test_present_local (void)
{
	pres_t					pres;
	char					why[256] = "";
	movecode_t				*m;
	const movecode_local_t	*local;
	pmove_t					pm;
	pmstate_t				state;
	int						blocks = fake_zone_blocks;

	// a module whose step's movement type is cmd.upmove: 16 and 17 pass, 12 is refused
	Pres_Base (&pres);
	m = Pres_OpenWith (&pres, MOVEDECL_PMTYPE, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	TEST_CHECK (Movecode_Local (m) == NULL);							// no step yet

	Test_Pmove (&pm);
	pm.cmd.upmove = 16;
	Test_State (&state);												// 2.0 and 40
	TEST_CHECK_ (Test_StepState (m, &pm, &state, why, sizeof(why)), "%s", why);
	local = Movecode_Local (m);
	TEST_ASSERT (local != NULL);
	TEST_CHECK (local->floats == 2 && local->ints == 3);
	TEST_CHECK_ (local->words[0] == 0x40400000 && local->words[1] == 46 && !local->words[2] && !local->words[3]
		&& !local->words[4], "words %#x %d %d %d %d", local->words[0], local->words[1], local->words[2], local->words[3],
		local->words[4]);

	Test_Pmove (&pm);													// the next step: 3.0 and 46 become 4.0 and 52
	pm.cmd.upmove = 17;
	TEST_CHECK_ (Test_StepState (m, &pm, &state, why, sizeof(why)), "%s", why);
	local = Movecode_Local (m);
	TEST_CHECK (local != NULL && local->words[0] == 0x40800000 && local->words[1] == 52);

	Test_Pmove (&pm);													// a refused step leaves none
	pm.cmd.upmove = 12;
	TEST_CHECK (!Test_StepState (m, &pm, &state, why, sizeof(why)));
	TEST_CHECK (Movecode_Local (m) == NULL);

	Test_Pmove (&pm);													// the next that succeeds has them again
	pm.cmd.upmove = 16;
	TEST_CHECK_ (Test_StepState (m, &pm, &state, why, sizeof(why)), "%s", why);
	TEST_CHECK (Movecode_Local (m) != NULL);
	Movecode_Close (m);

	// a step with no record: the counter's words from zero, as the step left them
	Pres_Base (&pres);
	m = Pres_Open (&pres, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	Test_Pmove (&pm);
	TEST_CHECK_ (Test_StepState (m, &pm, NULL, why, sizeof(why)), "%s", why);
	local = Movecode_Local (m);
	TEST_CHECK (local != NULL && local->words[0] == 0x3F800000 && local->words[1] == 6);
	Movecode_Close (m);

	// a module that declares no local words has none after a step, and nor has one with no declaration
	m = Test_OpenDefault (MOVEDECL_COUNTER);
	TEST_ASSERT (m != NULL);
	Test_Pmove (&pm);
	Test_State (&state);
	TEST_CHECK_ (Test_StepState (m, &pm, &state, why, sizeof(why)), "%s", why);
	TEST_CHECK (Movecode_Local (m) == NULL);
	Movecode_Close (m);

	m = OPEN (mod_poke);
	Test_Pmove (&pm);
	TEST_CHECK (Test_Run (m, &pm));
	TEST_CHECK (Movecode_Local (m) == NULL);
	Movecode_Close (m);
	TEST_CHECK (fake_zone_blocks == blocks);
}

TEST_LIST = {
	{ "store_path", test_store_path },
	{ "check_valid", test_check_valid },
	{ "check_refusals", test_check_refusals },
	{ "check_too_big", test_check_too_big },
	{ "open_refused", test_open_refused },
	{ "open_runtime_refuses", test_open_runtime_refuses },
	{ "open_io_range", test_open_io_range },
	{ "run_copy", test_run_copy },
	{ "run_trace", test_run_trace },
	{ "run_bad_output", test_run_bad_output },
	{ "run_bad_pair", test_run_bad_pair },
	{ "run_tokens", test_run_tokens },
	{ "run_restores", test_run_restores },
	{ "run_recursion", test_run_recursion },
	{ "run_call_depth", test_run_call_depth },
	{ "run_abandoned", test_run_abandoned },
	{ "host_call_instantiating", test_host_call_instantiating },
	{ "runtime_features", test_runtime_features },
	{ "run_argument_range", test_run_argument_range },
	{ "open_io_refused", test_open_io_refused },
	{ "run_fixed_stack_pointer", test_run_fixed_stack_pointer },
	{ "run_otrace", test_run_otrace },
	{ "run_otrace_pair", test_run_otrace_pair },
	{ "run_otrace_tokens", test_run_otrace_tokens },
	{ "run_otrace_ranges", test_run_otrace_ranges },
	{ "run_otrace_check_order", test_run_otrace_check_order },
	{ "run_otrace_order", test_run_otrace_order },
	{ "run_otrace_axes", test_run_otrace_axes },
	{ "run_otrace_mask", test_run_otrace_mask },
	{ "run_otrace_no_world", test_run_otrace_no_world },
	{ "open_otrace_io", test_open_otrace_io },
	{ "run_strace", test_run_strace },
	{ "run_strace_pair", test_run_strace_pair },
	{ "run_strace_tokens", test_run_strace_tokens },
	{ "run_strace_ranges", test_run_strace_ranges },
	{ "run_strace_radius", test_run_strace_radius },
	{ "run_strace_mask", test_run_strace_mask },
	{ "run_strace_check_order", test_run_strace_check_order },
	{ "run_strace_no_world", test_run_strace_no_world },
	{ "open_strace_io", test_open_strace_io },
	{ "run_wide", test_run_wide },
	{ "run_values", test_run_values },
	{ "check_decl_export", test_check_decl_export },
	{ "decl_valid", test_decl_valid },
	{ "decl_refusals", test_decl_refusals },
	{ "decl_none", test_decl_none },
	{ "run_state", test_run_state },
	{ "run_state_kept", test_run_state_kept },
	{ "run_state_nonfinite", test_run_state_nonfinite },
	{ "run_mode_out", test_run_mode_out },
	{ "run_values_count", test_run_values_count },
	{ "decl_size_edges", test_decl_size_edges },
	{ "present_base", test_present_base },
	{ "present_effects_base", test_present_effects_base },
	{ "present_layers_base", test_present_layers_base },
	{ "present_layer_layout", test_present_layer_layout },
	{ "present_names_base", test_present_names_base },
	{ "present_names", test_present_names },
	{ "present_refusals", test_present_refusals },
	{ "present_ranges", test_present_ranges },
	{ "present_numbers", test_present_numbers },
	{ "present_sum", test_present_sum },
	{ "present_effects_sum", test_present_effects_sum },
	{ "present_layers_sum", test_present_layers_sum },
	{ "present_names_sum", test_present_names_sum },
	{ "present_presents", test_present_presents },
	{ "present_view", test_present_view },
	{ "present_effects_view", test_present_effects_view },
	{ "present_layers_view", test_present_layers_view },
	{ "present_names_view", test_present_names_view },
	{ "present_local", test_present_local },
	{ NULL, NULL }
};
