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
//                    the token budget shared by kp_trace, kp_trace_oriented's kind and kp_trace_sphere  run_strace_tokens
//                    coordinates at their limits and past them, NaN and the infinities               run_strace_ranges
//                    the radius: 0, -0.0 (the world is given +0) and KPM_MAX_EXTENT taken; the        run_strace_radius
//                    next float past either end, negative values, NaN and the infinities refused
//                    masks of no bit and every bit                                                    run_strace_mask
//                    each pair of faults refused with the earlier check's reason                      run_strace_check_order
//                    no world, or a world with no callback: the call traps, pm and step kept          run_strace_no_world
//   Movecode_Open    kp_io_offset calls kp_trace_sphere: outside a step                               open_strace_io
//                    the local region, the sound list's count and place, the presentation table:   decl_refusals
//                    each refusal with its reason, in the header's order; sizes 88 and 248 open,
//                    216 and 240 refused; present_size 208 refused
//                    the sound list's names: empty, not ended, a byte outside 33 to 126, a byte     decl_sounds
//                    after the end, each with its entry, byte and place; the longest and shortest
//                    names; the list at the memory's end, and one byte past it
//                    each mode's sound list through Movecode_View (256 names, where they lie);     decl_sound_view
//                    none for a mode without an entry or a module without a list
//                    each refusal of a presentation entry in the header's order (mode, flags,      decl_present
//                    numbers, words, voices, the stat's values, wheels, unused fields) and the
//                    boundaries that pass
//                    a list voice with no list, a sound word without its flag; the flags 1024 and   decl_present_bits
//                    2048 as voices 4 and 5
//                    the flags 16384 as the aim and 32768 as the stat; a voice's fault before the   decl_present_aim_stat
//                    stat's
//                    the table inside the memory, a mode twice; each mode's entry through           decl_present_table
//                    Movecode_View, a copy the module keeps; none for a mode without one
//   Movecode_Run     the local words after a step that succeeds; none before, after a refused      run_local
//                    step
//                    none without a region; Movecode_Presents for 248, 88 and no declaration       run_local_none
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

// the oriented trace: kp_trace_oriented alone, and all three host calls (functions 0 to 2; kp_io_offset 3, kp_move 4)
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
#define OTRACE_QUERY	88				// offsetof (kpm_otrace_t, out)
#define OTRACE_LEFT		65388			// the last place a record fits: 65536 - sizeof (kpm_otrace_t)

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

_Static_assert (OTRACE_QUERY == offsetof (kpm_otrace_t, out) && OTRACE_LEFT + sizeof(kpm_otrace_t) == 65536,
	"the oriented trace test module's record");

// the module with rec in its memory at at, and its copy at OTRACE_COPY, into data; the module's length
static int Otrace_Module (byte *data, const kpm_otrace_t *rec, uint32_t at)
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
static movecode_t *Otrace_Open (const kpm_otrace_t *rec, uint32_t at)
{
	byte		data[2048];
	char		why[256] = "";
	movecode_t	*m = Movecode_Open (data, Otrace_Module (data, rec, at), why, sizeof(why));

	TEST_ASSERT_ (m != NULL, "open: %s", why);
	return m;
}

// word i of the record's floats (start, end, mins, maxs, axes: 0 to 20) set to f
static void Otrace_Set (kpm_otrace_t *rec, int i, float f)
{
	memcpy ((byte *)rec + 4 * i, &f, sizeof(f));
}

// a valid record: a box from (0, 0, 64) to (0, 0, -64), mins -16 -16 -24, maxs 16 16 32, the upright axes
static void Otrace_Base (kpm_otrace_t *rec)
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
static void Otrace_Try (const kpm_otrace_t *rec, uint32_t at, pmove_t *pm, const char *expect)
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
static void Otrace_Plain (const kpm_otrace_t *rec, const char *expect)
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
	kpm_otrace_t	rec;
	movecode_t		*m;
	pmove_t			pm;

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
		{ OTRACE_AT, sizeof(kpm_otrace_t), NULL },
		{ OTRACE_LEFT, sizeof(kpm_otrace_t), NULL },			// the last record that fits
		{ OTRACE_LEFT + 1, sizeof(kpm_otrace_t), "kp_trace_oriented: a record of 148 bytes at 65389" },
		{ 0xFFFFFFF0u, sizeof(kpm_otrace_t), "kp_trace_oriented: a record of " },	// wraps in 32 bits
		{ 65536, sizeof(kpm_otrace_t), "kp_trace_oriented: a record of " },
		{ OTRACE_AT, sizeof(kpm_otrace_t) - 1, "kp_trace_oriented: a record of 147 bytes at 2048" },
		{ OTRACE_AT, sizeof(kpm_otrace_t) + 1, "kp_trace_oriented: a record of 149 bytes at 2048" },
		{ OTRACE_AT, 0, "kp_trace_oriented: a record of 0 bytes" },
	};
	kpm_otrace_t	rec;
	pmove_t			pm;
	int				i;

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
	kpm_otrace_t	rec;
	pmove_t			pm;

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
	kpm_otrace_t	rec;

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
static void Otrace_Fault (const kpm_otrace_t *rec, int length, int traces, const pmworld_t *world, const char *expect)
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
	const int		whole = sizeof(kpm_otrace_t);
	kpm_otrace_t	rec;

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
	kpm_otrace_t	rec;
	int				i;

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
	const float		tol = KPM_AXIS_TOLERANCE;
	const float		scale = 1.0f + 1.0f / 8192;		// its square is 1 + tol, less a rounding
	kpm_otrace_t	rec;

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
	static const int	masks[] = { 0, -1, INT_MIN, 1 };
	kpm_otrace_t		rec;
	int					i;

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
	kpm_otrace_t			rec;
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
static void Sphere_Base (kpm_strace_t *rec)
{
	memset (rec, 0, sizeof(*rec));
	rec->start[2] = 64;
	rec->end[2] = -64;
	rec->radius = 16;
	rec->mask = CONTENTS_SOLID | CONTENTS_WINDOW | CONTENTS_MONSTER;
}

// word i of the record's floats (start, end, radius: 0 to 6) set to f
static void Sphere_Set (kpm_strace_t *rec, int i, float f)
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

// a step of the probe with rec, the pair (at, length), traces kp_trace calls and calls kp_trace_sphere calls, in world,
// the world fresh; the step's result
static qboolean Sphere_Step (movecode_t *m, const kpm_strace_t *rec, uint32_t at, uint32_t length, int traces, int calls,
	const pmworld_t *world, sstep_t *s)
{
	memset (&sw, 0, sizeof(sw));
	memset (&s->state, 0, sizeof(s->state));
	s->state.words[0] = (int)at;
	s->state.words[1] = (int)length;
	s->state.words[2] = traces;
	s->state.words[3] = calls;
	memcpy (&s->state.words[SPROBE_QUERY], rec, offsetof (kpm_strace_t, out));
	Test_Pmove (&s->pm);
	memset (&s->step, 0, sizeof(s->step));
	s->why[0] = 0;
	return Movecode_Run (m, &s->pm, &s->step, &s->state, world, s->why, sizeof(s->why));
}

// the same, which must be refused with a reason that has expect: the world is not asked (unless asked is set), and pm and
// the state record are as they were; NULL: the step runs and the world is asked calls times
static void Sphere_Try (movecode_t *m, const kpm_strace_t *rec, uint32_t at, uint32_t length, int traces, int calls,
	const pmworld_t *world, const char *expect, sstep_t *s)
{
	pmove_t		before;
	pmstate_t	state;
	qboolean	ran;

	Test_Pmove (&before);
	ran = Sphere_Step (m, rec, at, length, traces, calls, world, s);
	if (!expect)
	{
		TEST_CHECK_ (ran, "run: %s", s->why);
		TEST_CHECK_ (sw.calls == calls, "the world was asked %d times", sw.calls);
		return;
	}
	TEST_CHECK_ (!ran, "the step ran");
	TEST_CHECK_ (strstr (s->why, expect) != NULL, "reason \"%s\" has \"%s\"", s->why, expect);
	TEST_CHECK (Test_SameStep (&s->pm, &before));
	memset (&state, 0, sizeof(state));
	state.words[0] = (int)at;
	state.words[1] = (int)length;
	state.words[2] = traces;
	state.words[3] = calls;
	memcpy (&state.words[SPROBE_QUERY], rec, offsetof (kpm_strace_t, out));
	TEST_CHECK (!memcmp (state.words, s->state.words, sizeof(state.words)));
}

// the usual place and size, one call, no kp_trace before; the world sw_world
static void Sphere_Plain (movecode_t *m, const kpm_strace_t *rec, const char *expect)
{
	static sstep_t	s;

	Sphere_Try (m, rec, SPROBE_RECORD, sizeof(*rec), 0, 1, &sw_world, expect, &s);
}

// the record the module held after the step: the query, the answer and the four words after it
static void Sphere_Held (const sstep_t *s, kpm_strace_t *rec, int *after)
{
	memcpy (rec, &s->state.words[SPROBE_QUERY], sizeof(*rec));
	memcpy (after, &s->state.words[SPROBE_QUERY + sizeof(*rec) / 4], SPROBE_AFTER * sizeof(*after));
}

// the record reaches the world as written, in bits, as a sphere (no box), with the world's mover; only out is written;
// the answer is the world's and its entity is a token the step can use as the ground
static void test_run_strace (void)
{
	static sstep_t	s;
	kpm_strace_t	rec, held;
	movecode_t		*m = Sphere_Open ();
	uint32_t		bits;
	int				after[SPROBE_AFTER], i;

	Sphere_Base (&rec);
	rec.start[0] = 1.5f;
	rec.end[1] = -3.25f;
	rec.radius = 7.5f;
	rec.mask = -1;
	Sphere_Try (m, &rec, SPROBE_RECORD, sizeof(rec), 0, 1, &sw_world, NULL, &s);
	TEST_CHECK (Otrace_SameBits (sw.start, rec.start, 3) && Otrace_SameBits (sw.end, rec.end, 3));
	memcpy (&bits, &rec.radius, sizeof(bits));
	TEST_CHECK_ (sw.box == NULL && sw.radius == bits, "box %p, radius bits %08x", (const void *)sw.box, sw.radius);
	TEST_CHECK_ (sw.mask == -1 && sw.mover == 7, "mask %d, mover %d", sw.mask, sw.mover);
	Sphere_Held (&s, &held, after);
	TEST_CHECK (!memcmp (&held, &rec, offsetof (kpm_strace_t, out)));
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
		{ SPROBE_RECORD, sizeof(kpm_strace_t), NULL },
		{ 65536 - sizeof(kpm_strace_t), sizeof(kpm_strace_t), NULL },			// the last record that fits
		{ 65536 - sizeof(kpm_strace_t) + 1, sizeof(kpm_strace_t), "kp_trace_sphere: a record of 92 bytes at 65445" },
		{ 0xFFFFFFF0u, sizeof(kpm_strace_t), "kp_trace_sphere: a record of " },	// wraps in 32 bits
		{ 65536, sizeof(kpm_strace_t), "kp_trace_sphere: a record of " },
		{ SPROBE_RECORD, sizeof(kpm_strace_t) - 1, "kp_trace_sphere: a record of 91 bytes at 8192" },
		{ SPROBE_RECORD, sizeof(kpm_strace_t) + 1, "kp_trace_sphere: a record of 93 bytes at 8192" },
		{ SPROBE_RECORD, 0, "kp_trace_sphere: a record of 0 bytes" },
	};
	static sstep_t	s;
	kpm_strace_t	rec;
	movecode_t		*m = Sphere_Open ();
	int				i;

	Sphere_Base (&rec);
	for (i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); i++)
	{
		TEST_CASE_ ("%u, %u", cases[i].offset, cases[i].length);
		Sphere_Try (m, &rec, cases[i].offset, cases[i].length, 0, 1, &sw_world, cases[i].expect, &s);
	}
	Movecode_Close (m);
}

// the budget of tokens is shared by kp_trace and kp_trace_sphere (and by kp_trace_oriented through the same helper): the
// last token is the sphere trace's, and one more traps
static void test_run_strace_tokens (void)
{
	static sstep_t	s;
	kpm_strace_t	rec;
	movecode_t		*m = Sphere_Open ();
	const char		*used = "kp_trace_sphere: the step's 4096 entity tokens are used up";

	Sphere_Base (&rec);
	TEST_CASE ("only sphere traces, the budget");
	Sphere_Try (m, &rec, SPROBE_RECORD, sizeof(rec), 0, KPM_MAX_TOKENS, &sw_world, NULL, &s);
	TEST_CASE ("only sphere traces, one past the budget");
	Sphere_Try (m, &rec, SPROBE_RECORD, sizeof(rec), 0, KPM_MAX_TOKENS + 1, &sw_world, used, &s);
	TEST_CASE ("kp_trace calls and a sphere trace, the budget");
	Sphere_Try (m, &rec, SPROBE_RECORD, sizeof(rec), KPM_MAX_TOKENS - 1, 1, &sw_world, NULL, &s);
	TEST_CHECK (s.pm.groundentity == BOX);
	TEST_CASE ("kp_trace calls and a sphere trace, one past the budget");
	Sphere_Try (m, &rec, SPROBE_RECORD, sizeof(rec), KPM_MAX_TOKENS, 1, &sw_world, used, &s);
	TEST_CASE ("both kinds, the budget");
	Sphere_Try (m, &rec, SPROBE_RECORD, sizeof(rec), 100, KPM_MAX_TOKENS - 100, &sw_world, NULL, &s);
	TEST_CASE ("both kinds, one past the budget");
	Sphere_Try (m, &rec, SPROBE_RECORD, sizeof(rec), 100, KPM_MAX_TOKENS - 99, &sw_world, used, &s);
	Movecode_Close (m);
}

// the reasons of the values the checks refuse: a coordinate, the radius
#define SREASON_COORD	"kp_trace_sphere: a coordinate that is not a number from -268435456 to 268435456"
#define SREASON_RADIUS	"kp_trace_sphere: a radius that is not a number from 0 to 4096"

// a record with word i set to value: the step runs, or is refused with expect
static void Sphere_Word (movecode_t *m, int i, float value, const char *expect)
{
	kpm_strace_t	rec;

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
	static sstep_t	s;
	kpm_strace_t	rec;
	movecode_t		*m = Sphere_Open ();
	uint32_t		bits;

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
	Sphere_Try (m, &rec, SPROBE_RECORD, sizeof(rec), 0, 1, &sw_world, NULL, &s);
	TEST_CHECK_ (sw.radius == 0, "the world was given the bits %08x", sw.radius);
	TEST_CHECK (Movecode_Traces (m)->last.maxs[0] == 0 && Movecode_Traces (m)->last.mins[2] == 0);
	Movecode_Close (m);
}

// a mask of no bit or of every bit is the world's to take
static void test_run_strace_mask (void)
{
	static const int	masks[] = { 0, -1, INT_MIN, 1 };
	kpm_strace_t		rec;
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
	static sstep_t	s;
	const uint32_t	whole = sizeof(kpm_strace_t);
	kpm_strace_t	rec;
	movecode_t		*m = Sphere_Open ();

	Sphere_Base (&rec);
	TEST_CASE ("no world and a wrong length");
	Sphere_Try (m, &rec, SPROBE_RECORD, whole - 1, 0, 1, NULL, "kp_trace_sphere: the step has no world for sphere", &s);
	TEST_CASE ("a wrong length and the tokens used up");
	Sphere_Try (m, &rec, SPROBE_RECORD, whole - 1, KPM_MAX_TOKENS, 1, &sw_world, "kp_trace_sphere: a record of 91 bytes", &s);

	rec.start[0] = NAN;
	TEST_CASE ("the tokens used up and a start that is NaN");
	Sphere_Try (m, &rec, SPROBE_RECORD, whole, KPM_MAX_TOKENS, 1, &sw_world, "kp_trace_sphere: the step's 4096 entity tokens",
		&s);

	Sphere_Base (&rec);
	rec.end[1] = INFINITY;
	rec.radius = NAN;
	TEST_CASE ("an end that is infinite and a radius that is NaN");
	Sphere_Try (m, &rec, SPROBE_RECORD, whole, 0, 1, &sw_world, SREASON_COORD, &s);
	Movecode_Close (m);
}

// no world, or a world with no callback: the call traps, and pm and step are as they were
static void test_run_strace_no_world (void)
{
	static const pmworld_t	nocallback = { NULL, 3 };
	static sstep_t			s;
	kpm_strace_t			rec;
	movecode_t				*m = Sphere_Open ();

	Sphere_Base (&rec);
	Sphere_Try (m, &rec, SPROBE_RECORD, sizeof(rec), 0, 1, NULL, "kp_trace_sphere: the step has no world for sphere traces",
		&s);
	Sphere_Try (m, &rec, SPROBE_RECORD, sizeof(rec), 0, 1, &nocallback,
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

// KPM_MAX_SOUNDS names, "engine/layer0.wav" up, each padded with zeros
static const kpm_sound_t *Test_Sounds (void)
{
	static kpm_sound_t	list[KPM_MAX_SOUNDS];
	int					i;

	if (!list[0].name[0])
		for (i = 0; i < KPM_MAX_SOUNDS; i++)
			snprintf (list[i].name, sizeof(list[i].name), "engine/layer%d.wav", i);
	return list;
}

// the declaring module with decl (Test_Sounds' names in its sound list), kp_decl_offset answering at, and kp_move's
// variant; NULL: why says why
static movecode_t *Test_OpenDecl (const kpm_decl_t *decl, int32_t at, int variant, char *why, int whysize)
{
	byte	data[MOVEDECL_MAX];
	int		length = Movedecl_MakePresent (data, decl, at, NULL, Test_Sounds (), variant);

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
#define DECL_ONE(f, v, why)			{ #f " " #v, offsetof (kpm_decl_t, f), v, offsetof (kpm_decl_t, f), v, MOVEDECL_DECL, 	why }
#define DECL_TWO(f, v, g, w, why)	{ #f " " #v ", " #g " " #w, offsetof (kpm_decl_t, f), v, offsetof (kpm_decl_t, g), w, \
	MOVEDECL_DECL, why }
#define DECL_AT(at, why)			{ "at " #at, 0, sizeof(kpm_decl_t), 0, sizeof(kpm_decl_t), at, why }

// the declarations test_decl_refusals opens: each refusal, in the header's order (a declaration with two faults gives
// the first), and the boundary values that pass
static const struct
{
	const char	*what;
	size_t		field1;
	int32_t		value1;
	size_t		field2;
	int32_t		value2;
	int32_t		at;
	const char	*why;
} decl_cases[] = {
	DECL_AT (-1, "kp_decl_offset gave -1: the 88 bytes of the declaration do not fit in the memory of 65536"),
	DECL_AT (65536 - 87,
		"kp_decl_offset gave 65449: the 88 bytes of the declaration do not fit in the memory of 65536"),
	DECL_AT (65536 - 88, "the declaration's size is 0, not 88 or 248"),
	DECL_ONE (size, 92, "the declaration's size is 92, not 88 or 248"),
	DECL_ONE (size, 216, "the declaration's size is 216, not 88 or 248"),
	DECL_ONE (size, 240, "the declaration's size is 240, not 88 or 248"),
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
	DECL_TWO (state_floats, 33, state_ints, 32,
		"the declaration's state_floats 33 and state_ints 32 are over 64 words"),
	DECL_ONE (state_offset, 65536 - 7,
		"the declaration's state record of 2 words at 65529 does not fit in the memory of 65536"),
	DECL_ONE (state_offset, -4, "the declaration's state record of 2 words at -4 does not fit in the memory of 65536"),
	DECL_ONE (state_offset, 1024 + 432 - 4,
		"the declaration's state record of 2 words at 1452 overlaps the 432 bytes of the records at 1024"),
	DECL_ONE (state_offset, 1024 - 4,
		"the declaration's state record of 2 words at 1020 overlaps the 432 bytes of the records at 1024"),
	DECL_ONE (view[0], 8, "the declaration's view[0] is 8 (bits of 7)"),
	DECL_ONE (view[1], -1, "the declaration's view[1] is -1 (bits of 7)"),
	DECL_ONE (view[1], KPM_VIEW_CHASE_HEADING, NULL),
	DECL_TWO (view[1], KPM_VIEW_CHASE_HEADING, heading_word[1], 1,
		"the declaration's heading_word[1] is 1 (a float word, 0 to 0)"),
	DECL_TWO (view[0], KPM_VIEW_ALL, heading_word[0], -1,
		"the declaration's heading_word[0] is -1 (a float word, 0 to 0)"),
	DECL_TWO (view[0], KPM_VIEW_ROLL, heading_word[0], 1,
		"the declaration's heading_word[0] is 1, without a heading (0)"),
	DECL_TWO (state_floats, 0, view[0], KPM_VIEW_CHASE_HEADING,
		"the declaration's heading_word[0] is 0 (a float word, 0 to -1)"),
	DECL_ONE (local_floats, -1, "the declaration's local_floats is -1 (0 to 64)"),
	DECL_ONE (local_floats, 65, "the declaration's local_floats is 65 (0 to 64)"),
	DECL_ONE (local_ints, -1, "the declaration's local_ints is -1 (0 to 64)"),
	DECL_TWO (local_floats, 33, local_ints, 31, NULL),
	DECL_TWO (local_floats, 32, local_ints, 32, NULL),
	DECL_TWO (local_floats, 33, local_ints, 32,
		"the declaration's local_floats 33 and local_ints 32 are over 64 words"),
	DECL_TWO (local_ints, 2, local_offset, -4,
		"the declaration's local region of 2 words at -4 does not fit in the memory of 65536"),
	DECL_TWO (local_floats, 2, local_offset, 65536 - 7,
		"the declaration's local region of 2 words at 65529 does not fit in the memory of 65536"),
	DECL_TWO (local_floats, 2, local_offset, 65536 - 8, NULL),
	DECL_TWO (local_floats, 2, local_offset, 1024, NULL),	// the region may lie anywhere in the memory
	DECL_ONE (local_offset, -1, NULL),						// a region of no words lies anywhere
	DECL_ONE (sound_count, -1, "the declaration's sound_count is -1 (0 to 256)"),
	DECL_ONE (sound_count, 257, "the declaration's sound_count is 257 (0 to 256)"),
	DECL_TWO (sound_count, 2, sound_offset, 65536 - 127,
		"the declaration's sound list of 2 names at 65409 does not fit in the memory of 65536"),
	DECL_TWO (sound_count, 2, sound_offset, -64,
		"the declaration's sound list of 2 names at -64 does not fit in the memory of 65536"),
	DECL_TWO (sound_count, 2, sound_offset, 65536 - 128, NULL),
	DECL_TWO (sound_count, 256, sound_offset, 65536 - 256 * 64, NULL),
	DECL_ONE (sound_offset, -1, NULL),						// no names: the list lies anywhere
	DECL_ONE (sound_offset, 65536, NULL),
	DECL_ONE (present_count, -1, "the declaration's present_count is -1 (0 to 2)"),
	DECL_ONE (present_count, 3, "the declaration's present_count is 3 (0 to 2)"),
	DECL_TWO (num_modes, 1, present_count, 2, "the declaration's present_count is 2 (0 to 1)"),
	DECL_ONE (present_count, 1, "the declaration's present_size is 0, not 288"),
	DECL_TWO (present_count, 2, present_size, 195, "the declaration's present_size is 195, not 288"),
	DECL_TWO (present_count, 2, present_size, 196, "the declaration's present_size is 196, not 288"),
	DECL_TWO (present_count, 2, present_size, 208, "the declaration's present_size is 208, not 288"),
	DECL_ONE (present_size, 5, NULL),						// no table: its size and place are not read
	DECL_ONE (present_offset, -1, NULL),
	// two faults: the first in the header's order
	DECL_TWO (view[0], 8, local_floats, -1, "the declaration's view[0] is 8"),
	DECL_TWO (local_floats, -1, present_count, -1, "the declaration's local_floats is -1"),
	DECL_TWO (local_ints, -1, present_count, 3, "the declaration's local_ints is -1"),
	DECL_TWO (local_ints, -1, sound_count, -1, "the declaration's local_ints is -1"),
	DECL_TWO (sound_count, 257, present_count, -1, "the declaration's sound_count is 257"),
	DECL_TWO (size, KPM_DECL_SIZE_1, sound_count, -1, NULL),	// a 1.23 declaration: no sound list read
	DECL_TWO (size, KPM_DECL_SIZE_1, local_floats, -1, NULL),	// a 1.23 declaration: nothing after it read
	DECL_TWO (size, KPM_DECL_SIZE_1, present_count, 1, NULL),
	DECL_TWO (size, 92, num_modes, 0, "the declaration's size is 92"),
	DECL_TWO (state_offset, -4, view[0], 8, "the declaration's state record"),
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
	DECL_TWO (view[0], KPM_VIEW_ALL, view[1], KPM_VIEW_ROLL | KPM_VIEW_PITCH, NULL),
	DECL_TWO (num_modes, 1, view[1], 8, NULL),		// past num_modes: not read
	DECL_TWO (num_modes, 1, heading_word[1], 5, NULL),
	DECL_TWO (size, KPM_DECL_SIZE_1, view[0], 8, NULL),	// a 1.23 declaration: no view rules read
	DECL_TWO (size, KPM_DECL_SIZE_1, heading_word[0], 5, NULL),
};

// each of decl_cases (the default declaration with its change); a record of no words, sixteen modes, the export's
// call
static void test_decl_refusals (void)
{
	int			blocks = fake_zone_blocks, i;
	kpm_decl_t	decl;
	char		why[256];
	movecode_t	*m;

	for (i = 0; i < (int)(sizeof(decl_cases) / sizeof(decl_cases[0])); i++)
	{
		Movedecl_Default (&decl);
		memcpy ((byte *)&decl + decl_cases[i].field1, &decl_cases[i].value1, sizeof(int32_t));
		memcpy ((byte *)&decl + decl_cases[i].field2, &decl_cases[i].value2, sizeof(int32_t));
		why[0] = 0;
		m = Test_OpenDecl (&decl, decl_cases[i].at, MOVEDECL_COUNTER, why, sizeof(why));
		TEST_CASE (decl_cases[i].what);
		if (!decl_cases[i].why)
			TEST_CHECK_ (m != NULL, "opens: %s", why);
		else
		{
			TEST_CHECK (m == NULL);
			TEST_CHECK_ (strstr (why, decl_cases[i].why) != NULL, "reason \"%s\" has \"%s\"", why, decl_cases[i].why);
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
	TEST_CHECK_ (!strcmp (why, "the declaration's size is 0, not 88 or 248"), "%s", why);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// the view rules a declaration gives each mode it declares (Movecode_View); a 1.23 declaration (KPM_DECL_SIZE_1
// bytes) gives none, whatever lies after it
static void test_decl_view (void)
{
	kpm_decl_t	decl;
	char		why[256] = "";
	movecode_t	*m;
	movecode_view_t	v;
	int			size;

	for (size = KPM_DECL_SIZE_1; size <= (int)sizeof(decl); size += (int)sizeof(decl) - KPM_DECL_SIZE_1)
	{
		TEST_CASE_ ("size %d", size);
		Movedecl_Default (&decl);
		decl.size = size;
		decl.state_floats = 3;
		decl.view[0] = KPM_VIEW_ROLL;
		decl.view[1] = KPM_VIEW_ALL;
		decl.heading_word[1] = 2;
		m = Test_OpenDecl (&decl, MOVEDECL_DECL, MOVEDECL_COUNTER, why, sizeof(why));
		TEST_ASSERT_ (m != NULL, "open: %s", why);
		memset (&v, 0xFF, sizeof(v));
		Movecode_View (m, 16, &v);
		TEST_CHECK (v.rules == (size == KPM_DECL_SIZE_1 ? 0 : KPM_VIEW_ROLL) && v.heading_word == 0 && !v.present);
		memset (&v, 0xFF, sizeof(v));
		Movecode_View (m, 17, &v);
		TEST_CHECK (v.rules == (size == KPM_DECL_SIZE_1 ? 0 : KPM_VIEW_ALL)
			&& v.heading_word == (size == KPM_DECL_SIZE_1 ? 0 : 2) && !v.present);
		memset (&v, 0xFF, sizeof(v));
		Movecode_View (m, PM_NORMAL, &v);
		TEST_CHECK (v.rules == 0 && v.heading_word == 0 && !v.present);
		Movecode_Close (m);
	}
	m = OPEN (mod_poke);
	TEST_ASSERT (m != NULL);
	memset (&v, 0xFF, sizeof(v));
	Movecode_View (m, PM_NORMAL, &v);
	TEST_CHECK (v.rules == 0 && v.heading_word == 0 && !v.present);
	Movecode_Close (m);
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

// ---- the local words and the presentation ----

#define TEST_SOUND_COUNT	2		// Test_PresentDecl's sound list
#define TEST_SOUND_OFFSET	16384	// where it lies (past the presentation table)

// the default declaration with a local region of 4 float words and 1 integer word at the counter's record (its float
// word, its integer word read as a float, then the first image's zeros), the three movement values a stat needs, a
// table of count entries at MOVEDECL_PRESENT and a sound list of TEST_SOUND_COUNT names at TEST_SOUND_OFFSET
static void Test_PresentDecl (kpm_decl_t *decl, int count)
{
	Movedecl_Default (decl);
	decl->num_values = KPM_STAT_VALUES;
	decl->local_offset = MOVEDECL_STATE;
	decl->local_floats = 4;
	decl->local_ints = 1;
	decl->present_offset = MOVEDECL_PRESENT;
	decl->present_count = count;
	decl->present_size = sizeof(kpm_present_t);
	decl->sound_offset = TEST_SOUND_OFFSET;
	decl->sound_count = TEST_SOUND_COUNT;
}

// an entry for mode with every effect on and every number and word in range (the stat's values from 0; voices 5 and 7
// play the sound list's entry in the integer word)
static void Test_PresentFull (kpm_present_t *p, int mode)
{
	static const kpm_voice_t	voices[KPM_MAX_VOICES] = {
		{ 0, 0, 1, 0 }, { 1, 2, 3, 0 }, { 2, 0, 0, 0 }, { 0, 1, 1, 0 },
		{ 3, 3, 2, 0 }, { KPM_VOICE_LIST, 2, 1, 4 }, { 1, 1, 0, 0 }, { KPM_VOICE_LIST, 1, 3, 4 }
	};

	memset (p, 0, sizeof(*p));
	p->mode = mode;
	p->flags = KPM_PRESENT_ALL;
	p->speed[0] = 100;
	p->speed[1] = 1000;
	p->distance[0] = 64;
	p->distance[1] = 128;
	p->height[0] = -16;
	p->height[1] = 32;
	p->follow[0] = 5;
	p->follow[1] = 10;
	p->spring[0] = 8;
	p->spring[1] = 12;
	p->course = 0.5f;
	p->roll = 0.25f;
	p->fov[1] = 10;
	p->look = 10;
	p->shake_hz = 12;
	p->smoke_slip = 0.25f;
	p->shake_word = 1;
	p->fov_word = 2;
	p->slip_word = 3;
	p->contact_word = 4;
	p->num_wheels = 2;
	VectorSet (p->wheel[0], 32, 16, -8);
	VectorSet (p->wheel[1], -32, -16, -8);
	memcpy (p->voice, voices, sizeof(voices));
	p->aim_hold = 0.6f;
	p->aim_follow = 12;
}

// the declaring module with decl, the table present (KPM_MAX_MODES entries) and the names sounds in its sound list;
// NULL: why says why
static movecode_t *Test_OpenSounds (const kpm_decl_t *decl, const kpm_present_t *present, const kpm_sound_t *sounds,
	char *why, int whysize)
{
	byte	data[MOVEDECL_MAX];
	int		length = Movedecl_MakePresent (data, decl, MOVEDECL_DECL, present, sounds, MOVEDECL_COUNTER);

	TEST_ASSERT (length <= MOVEDECL_MAX);
	return Movecode_Open (data, length, why, whysize);
}

// the same with Test_Sounds' names
static movecode_t *Test_OpenPresent (const kpm_decl_t *decl, const kpm_present_t *present, char *why, int whysize)
{
	return Test_OpenSounds (decl, present, Test_Sounds (), why, whysize);
}

// a change of Test_PresentFull's entry: its flags, a float field (PF), an integer field or a float's bits (PI), or
// both; why NULL: it opens
#define PRESENT_NONE			sizeof(kpm_present_t)
#define PF(flags, f, v, why)	{ #flags ", " #f " " #v, flags, offsetof (kpm_present_t, f), v, PRESENT_NONE, 0, why }
#define PI(flags, f, v, why)	{ #flags ", " #f " " #v, flags, PRESENT_NONE, 0, offsetof (kpm_present_t, f), v, why }
#define PFI(flags, f, v, g, w, why) \
	{ #flags ", " #f " " #v ", " #g " " #w, flags, offsetof (kpm_present_t, f), v, offsetof (kpm_present_t, g), w, why }
#define ALL						KPM_PRESENT_ALL
#define NAN_BITS				0x7FC00000
#define INF_BITS				0x7F800000

// the presentation entries test_decl_present opens: each refusal, in the header's order (an entry with two faults
// gives the first), and the boundary values that pass
static const struct
{
	const char	*what;
	int32_t		flags;
	size_t		ffield;
	float		fvalue;
	size_t		ifield;
	int32_t		ivalue;
	const char	*why;
} present_cases[] = {
	PI (ALL, mode, 18, "the declaration's present[0].mode is 18, not a declared mode"),
	PI (ALL, mode, PM_NORMAL, "the declaration's present[0].mode is 0, not a declared mode"),
	PI (ALL, mode, 17, NULL),
	PI (65536, mode, 16, "the declaration's present[0].flags is 65536 (bits of 65535)"),
	PI (-1, mode, 16, "the declaration's present[0].flags is -1 (bits of 65535)"),
	PI (ALL & ~KPM_PRESENT_CAMERA, mode, 16,
		"the declaration's present[0].flags is 65534, with a shake, a look or an aim (16408) but no camera (1)"),
	PI (KPM_PRESENT_LOOK, mode, 16,
		"the declaration's present[0].flags is 16, with a shake, a look or an aim (16408) but no camera (1)"),
	PI (KPM_PRESENT_AIM, mode, 16,
		"the declaration's present[0].flags is 16384, with a shake, a look or an aim (16408) but no camera (1)"),
	// the aim, not in a mode of 2 to 5 or 7 to 9 (the camera's own numbers read first, and the rule comes before them);
	// modes 1 and 6 may have it
#define AIM_MODE(m) \
	PI (KPM_PRESENT_CAMERA | KPM_PRESENT_AIM, mode, m, \
		"the declaration's present[0].flags has the aim (16384), which a mode of 2 to 5 or 7 to 9 cannot have")
	AIM_MODE (PM_HOVERCAR), AIM_MODE (PM_HOVERCAR_GROUND), AIM_MODE (PM_BIKE), AIM_MODE (PM_CAR),
	AIM_MODE (PM_DEAD), AIM_MODE (PM_GIB), AIM_MODE (PM_FREEZE),
#undef AIM_MODE
	PI (ALL, mode, PM_NORMAL_WITH_JETPACK, NULL),
	PI (ALL, mode, PM_SPECTATOR, NULL),
	// the numbers of a set flag
	PF (ALL, speed[0], -1, "the declaration's present[0].speed[0] is -1 (0 to 65536)"),
	PF (ALL, speed[1], 65537, "the declaration's present[0].speed[1] is 65537 (0 to 65536)"),
	PF (ALL, speed[0], 1001, "the declaration's present[0].speed[1] is 1000, below speed[0] 1001"),
	PF (ALL, speed[0], 1000, NULL),		// equal ends
	PF (ALL, speed[0], 0, NULL),
	PF (ALL, speed[1], 65536, NULL),
	PF (ALL, distance[1], 1025, "the declaration's present[0].distance[1] is 1025 (0 to 1024)"),
	PF (ALL, distance[0], -1, "the declaration's present[0].distance[0] is -1 (0 to 1024)"),
	PF (ALL, height[0], -1025, "the declaration's present[0].height[0] is -1025 (-1024 to 1024)"),
	PF (ALL, height[0], -1024, NULL),
	PF (ALL, follow[0], 0, "the declaration's present[0].follow[0] is 0 (above 0, at most 1000)"),
	PF (ALL, spring[1], 1000.5f, "the declaration's present[0].spring[1] is 1000.5 (above 0, at most 1000)"),
	PF (ALL, spring[1], 1000, NULL),
	PI (ALL, spring[0], INF_BITS, "the declaration's present[0].spring[0] is not a finite number"),
	PF (ALL, course, 1.5f, "the declaration's present[0].course is 1.5 (0 to 1)"),
	PI (ALL, course, NAN_BITS, "the declaration's present[0].course is not a finite number"),
	PF (ALL, roll, -0.25f, "the declaration's present[0].roll is -0.25 (0 to 1)"),
	PF (ALL, roll, 1, NULL),
	PF (ALL, fov[1], 61, "the declaration's present[0].fov[1] is 61 (0 to 60)"),
	PF (ALL, look, -46, "the declaration's present[0].look is -46 (-45 to 45)"),
	PF (ALL, look, -45, NULL),
	PF (ALL, shake_hz, 0, "the declaration's present[0].shake_hz is 0 (above 0, at most 25)"),
	PF (ALL, shake_hz, 25.5f, "the declaration's present[0].shake_hz is 25.5 (above 0, at most 25)"),
	PF (ALL, shake_hz, 25, NULL),
	PF (ALL, smoke_slip, 1.5f, "the declaration's present[0].smoke_slip is 1.5 (0 to 1)"),
	PF (KPM_PRESENT_FOV | KPM_PRESENT_FOV_WORD | KPM_PRESENT_SMOKE | (KPM_PRESENT_VOICE0 * 255), distance[0], 0,
		"the declaration's present[0].distance[1] is 128, without its flag (0)"),	// speed is FOV's too
	// the aim's numbers
	PF (ALL, aim_hold, 0, "the declaration's present[0].aim_hold is 0 (above 0, at most 10)"),
	PI (ALL, aim_hold, (int32_t)0x80000000, "the declaration's present[0].aim_hold is -0 (above 0, at most 10)"),
	PI (ALL, aim_hold, NAN_BITS, "the declaration's present[0].aim_hold is not a finite number"),
	PI (ALL, aim_hold, INF_BITS, "the declaration's present[0].aim_hold is not a finite number"),
	PF (ALL, aim_hold, 10.001f, "the declaration's present[0].aim_hold is 10.001 (above 0, at most 10)"),
	PF (ALL, aim_hold, 10, NULL),
	PF (ALL, aim_hold, 0.001f, NULL),
	PF (ALL, aim_follow, 0, "the declaration's present[0].aim_follow is 0 (above 0, at most 1000)"),
	PF (ALL, aim_follow, 1000.5f, "the declaration's present[0].aim_follow is 1000.5 (above 0, at most 1000)"),
	PI (ALL, aim_follow, NAN_BITS, "the declaration's present[0].aim_follow is not a finite number"),
	PF (ALL, aim_follow, 1000, NULL),
	// the words of a set flag
	PI (ALL, yaw_rate_word, 4, "the declaration's present[0].yaw_rate_word is 4 (a float word of the local region, "
		"0 to 3)"),
	PI (ALL, shake_word, -1,
		"the declaration's present[0].shake_word is -1 (a float word of the local region, 0 to 3)"),
	PI (ALL, fov_word, 3, NULL),
	PI (ALL, slip_word, 4, "the declaration's present[0].slip_word is 4 (a float word"),
	PI (ALL, contact_word, 3,
		"the declaration's present[0].contact_word is 3 (an integer word of the local region, 4 to 4)"),
	PI (ALL, contact_word, 5, "the declaration's present[0].contact_word is 5 (an integer word"),
	PI (ALL, voice[1].pitch_word, 4, "the declaration's present[0].voice[1].pitch_word is 4 (a float word"),
	PI (ALL, voice[3].volume_word, -1, "the declaration's present[0].voice[3].volume_word is -1 (a float word"),
	PI (ALL, voice[7].pitch_word, 4, "the declaration's present[0].voice[7].pitch_word is 4 (a float word"),
	PI (ALL, voice[6].volume_word, 3, NULL),
	// the stat's values: the three from stat_value among the 3 declared
	PI (ALL, stat_value, 1, "the declaration's present[0].stat_value is 1 (three values are needed, 0 to 0)"),
	PI (ALL, stat_value, 2, "the declaration's present[0].stat_value is 2 (three values are needed, 0 to 0)"),
	PI (ALL, stat_value, -1, "the declaration's present[0].stat_value is -1 (three values are needed, 0 to 0)"),
	// the voices' sounds: the entity's, a movement value's or the sound list's entry in an integer word
	PI (ALL, voice[3].sound, 4, "the declaration's present[0].voice[3].sound is 4 (-1, or 0 to 3)"),
	PI (ALL, voice[0].sound, -2, "the declaration's present[0].voice[0].sound is -2 (-1, or 0 to 3)"),
	PI (ALL, voice[0].sound, 3, NULL),
	PI (ALL, voice[0].sound, KPM_VOICE_LIST,
		"the declaration's present[0].voice[0].sound_word is 0 (an integer word of the local region, 4 to 4)"),
	PI (ALL, voice[7].sound_word, 3,
		"the declaration's present[0].voice[7].sound_word is 3 (an integer word of the local region, 4 to 4)"),
	PI (ALL, voice[7].sound_word, 5,
		"the declaration's present[0].voice[7].sound_word is 5 (an integer word of the local region, 4 to 4)"),
	PI (ALL, voice[5].sound_word, -1, "the declaration's present[0].voice[5].sound_word is -1 (an integer word"),
	PI (ALL, voice[0].sound_word, 5,
		"the declaration's present[0].voice[0].sound_word is 5, with sound 0 (0 unless sound is -1)"),
	PI (ALL, voice[2].sound_word, 4,
		"the declaration's present[0].voice[2].sound_word is 4, with sound 2 (0 unless sound is -1)"),
	// the wheels
	PI (ALL, num_wheels, 0, "the declaration's present[0].num_wheels is 0 (1 to 4)"),
	PI (ALL, num_wheels, 5, "the declaration's present[0].num_wheels is 5 (1 to 4)"),
	PI (ALL, num_wheels, 4, NULL),		// the wheels after the two given at 0, 0, 0
	PF (ALL, wheel[1][2], 4097, "the declaration's present[0].wheel[1][2] is 4097 (-4096 to 4096)"),
	PF (ALL, wheel[0][0], -4096, NULL),
	PI (ALL, wheel[0][1], NAN_BITS, "the declaration's present[0].wheel[0][1] is not a finite number"),
	// the fields no set flag uses
	PI (KPM_PRESENT_CAMERA, mode, 16, "the declaration's present[0].fov[1] is 10, without its flag (0)"),
	PI (ALL & ~KPM_PRESENT_FOV_WORD, mode, 16, "the declaration's present[0].fov_word is 2, without its flag (0)"),
	PI (ALL & ~KPM_PRESENT_SMOKE, mode, 16,
		"the declaration's present[0].smoke_slip is 0.25, without its flag (0)"),
	PI (ALL & ~(KPM_PRESENT_VOICE0 << 2), mode, 16,
		"the declaration's present[0].voice[2].sound is 2, without its flag (0)"),
	PI (ALL & ~(KPM_PRESENT_VOICE0 << 7), mode, 16,
		"the declaration's present[0].voice[7].pitch_word is 1, without its flag (0)"),
	PI (ALL & ~(KPM_PRESENT_VOICE0 << 7), voice[7].pitch_word, 0,
		"the declaration's present[0].voice[7].volume_word is 3, without its flag (0)"),
	PI (ALL & ~KPM_PRESENT_AIM, mode, 16, "the declaration's present[0].aim_hold is 0.6, without its flag (0)"),
	PFI (ALL & ~KPM_PRESENT_AIM, aim_hold, 0, aim_follow, 0, NULL),
	PF (ALL & ~KPM_PRESENT_AIM, aim_hold, 0, "the declaration's present[0].aim_follow is 12, without its flag (0)"),
	PI (ALL & ~KPM_PRESENT_AIM, aim_hold, (int32_t)0x80000000,
		"the declaration's present[0].aim_hold is -0, without its flag"),
	PI (ALL, num_wheels, 1, "the declaration's present[0].wheel[1][0] is -32, past its wheels (0)"),
	PF (ALL, wheel[3][2], 1, "the declaration's present[0].wheel[3][2] is 1, past its wheels (0)"),
	PI (ALL & ~KPM_PRESENT_LOOK, look, (int32_t)0x80000000,
		"the declaration's present[0].look is -0, without its flag"),
	PI (ALL & ~KPM_PRESENT_STAT, stat_value, 1, "the declaration's present[0].stat_value is 1, without its flag (0)"),
	PI (ALL & ~KPM_PRESENT_STAT, stat_value, 0, NULL),
	// two faults: the first in the header's order
	PFI (ALL, course, 2, mode, 18, "the declaration's present[0].mode is 18"),
	PFI (ALL, look, 50, yaw_rate_word, 9, "the declaration's present[0].look is 50"),
	PFI (ALL, smoke_slip, 2, num_wheels, 0, "the declaration's present[0].smoke_slip is 2"),
	PFI (ALL, speed[0], -1, contact_word, 0, "the declaration's present[0].speed[0] is -1"),
	PFI (ALL & ~KPM_PRESENT_FOV, fov[0], 1, voice[2].sound, 4, "the declaration's present[0].voice[2].sound is 4"),
	PFI (ALL & ~KPM_PRESENT_SHAKE, wheel[0][0], 5000, shake_word, 0,
		"the declaration's present[0].wheel[0][0] is 5000"),
	PFI (ALL, aim_hold, 0, voice[0].sound, -2, "the declaration's present[0].aim_hold is 0"),
	PFI (ALL, wheel[0][0], 5000, voice[7].sound_word, 0, "the declaration's present[0].voice[7].sound_word is 0"),
	PFI (ALL & ~KPM_PRESENT_SMOKE, smoke_slip, 0, voice[3].sound, 4,
		"the declaration's present[0].voice[3].sound is 4"),
};

// each of present_cases: an entry of mode 16 in a table of one
static void test_decl_present (void)
{
	kpm_decl_t		decl;
	kpm_present_t	present[KPM_MAX_MODES];
	char			why[256];
	movecode_t		*m;
	int				blocks = fake_zone_blocks, i, j;

	for (i = 0; i < (int)(sizeof(present_cases) / sizeof(present_cases[0])); i++)
	{
		Test_PresentDecl (&decl, 1);
		for (j = PM_NORMAL_WITH_JETPACK ; j <= PM_FREEZE ; j++)	// the engine's modes 1 to 9 too, for the aim's rule
			decl.modes[decl.num_modes++] = j;
		memset (present, 0, sizeof(present));
		Test_PresentFull (&present[0], 16);
		present[0].flags = present_cases[i].flags;
		if (present_cases[i].ffield != PRESENT_NONE)
			memcpy ((byte *)&present[0] + present_cases[i].ffield, &present_cases[i].fvalue, sizeof(float));
		if (present_cases[i].ifield != PRESENT_NONE)
			memcpy ((byte *)&present[0] + present_cases[i].ifield, &present_cases[i].ivalue, sizeof(int32_t));
		why[0] = 0;
		m = Test_OpenPresent (&decl, present, why, sizeof(why));
		TEST_CASE (present_cases[i].what);
		if (!present_cases[i].why)
			TEST_CHECK_ (m != NULL, "opens: %s", why);
		else
		{
			TEST_CHECK (m == NULL);
			TEST_CHECK_ (strstr (why, present_cases[i].why) != NULL, "reason \"%s\" has \"%s\"", why,
				present_cases[i].why);
		}
		Movecode_Close (m);
	}
	TEST_CHECK (fake_zone_blocks == blocks);
}

#undef PF
#undef PI
#undef PFI
#undef ALL

// names of 16 and 63 bytes
#define A16		"aaaaaaaaaaaaaaaa"
#define A63		A16 A16 A16 "aaaaaaaaaaaaaaa"

// the names test_decl_sounds puts in sounds[3] of a list of four: its bytes (the rest 0), then byte poke at place
// (none: -1); why NULL: it opens
static const struct
{
	const char	*what;
	char		name[KPM_MAX_SOUND_NAME + 1];
	int			place, poke;
	const char	*why;
} sound_cases[] = {
	{ "empty", "", -1, 0, "the declaration's sounds[3] is empty" },
	{ "64 bytes", A63 "a", -1, 0, "the declaration's sounds[3] is not ended within 64 bytes" },
	{ "byte 32", "engine/ a.wav", -1, 0, "the declaration's sounds[3] has byte 32 at 7 (33 to 126 before its end)" },
	{ "byte 127", "engine/\177.wav", -1, 0,
		"the declaration's sounds[3] has byte 127 at 7 (33 to 126 before its end)" },
	{ "byte 200", "engine/\310.wav", -1, 0,
		"the declaration's sounds[3] has byte 200 at 7 (33 to 126 before its end)" },
	{ "byte 1 at 0", "\001", -1, 0, "the declaration's sounds[3] has byte 1 at 0 (33 to 126 before its end)" },
	{ "a byte after the end", "engine/a.wav\0x", -1, 0,
		"the declaration's sounds[3] has byte 120 at 13, after its end (0)" },
	{ "the last byte after the end", "a", 63, 200,
		"the declaration's sounds[3] has byte 200 at 63, after its end (0)" },
	{ "empty, a byte after", "", 1, 97, "the declaration's sounds[3] is empty" },
	{ "64 bytes, a space", A63 " ", -1, 0, "the declaration's sounds[3] is not ended within 64 bytes" },
	{ "a space, a byte after", "a b\0c", -1, 0,
		"the declaration's sounds[3] has byte 32 at 1 (33 to 126 before its end)" },
	// the names that pass
	{ "63 bytes", A63, -1, 0, NULL },
	{ "one byte", "a", -1, 0, NULL },
	{ "bytes 33 and 126", "!~", -1, 0, NULL },
};

#undef A16
#undef A63

// each of sound_cases; two bad names (the first is named); the list ending at the memory's end, and one byte past
static void test_decl_sounds (void)
{
	kpm_sound_t	list[4];
	kpm_decl_t	decl;
	char		why[256];
	movecode_t	*m;
	int			blocks = fake_zone_blocks, i;

	Test_PresentDecl (&decl, 0);
	decl.sound_count = 4;
	for (i = 0; i < (int)(sizeof(sound_cases) / sizeof(sound_cases[0])); i++)
	{
		memcpy (list, Test_Sounds (), sizeof(list));
		memcpy (list[3].name, sound_cases[i].name, sizeof(list[3].name));
		if (sound_cases[i].place >= 0)
			list[3].name[sound_cases[i].place] = (char)sound_cases[i].poke;
		why[0] = 0;
		m = Test_OpenSounds (&decl, NULL, list, why, sizeof(why));
		TEST_CASE (sound_cases[i].what);
		if (!sound_cases[i].why)
			TEST_CHECK_ (m != NULL, "opens: %s", why);
		else
		{
			TEST_CHECK (m == NULL);
			TEST_CHECK_ (!strcmp (why, sound_cases[i].why), "reason \"%s\", not \"%s\"", why, sound_cases[i].why);
		}
		Movecode_Close (m);
	}

	TEST_CASE ("two bad names");
	memcpy (list, Test_Sounds (), sizeof(list));
	list[1].name[2] = ' ';
	list[3].name[0] = 0;
	TEST_CHECK (!Test_OpenSounds (&decl, NULL, list, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "the declaration's sounds[1] has byte 32 at 2 (33 to 126 before its end)"), "%s", why);

	TEST_CASE ("at the memory's end");
	decl.sound_offset = 65536 - (int)sizeof(list);
	m = Test_OpenSounds (&decl, NULL, Test_Sounds (), why, sizeof(why));
	TEST_CHECK_ (m != NULL, "open: %s", why);
	Movecode_Close (m);
	decl.sound_offset++;
	TEST_CHECK (!Test_OpenSounds (&decl, NULL, Test_Sounds (), why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "the declaration's sound list of 4 names at 65281 does not fit in the memory of 65536"),
		"%s", why);
	TEST_CHECK (fake_zone_blocks == blocks);
}

// the sound list through Movecode_View: 256 names where they lie in the module, for a mode with an entry; none for a
// mode without one, for a module without a list and for a module without a presentation
static void test_decl_sound_view (void)
{
	kpm_decl_t		decl;
	kpm_present_t	present[KPM_MAX_MODES];
	movecode_view_t	v;
	char			why[256] = "";
	movecode_t		*m;

	Test_PresentDecl (&decl, 1);
	decl.sound_count = KPM_MAX_SOUNDS;
	memset (present, 0, sizeof(present));
	Test_PresentFull (&present[0], 16);
	m = Test_OpenPresent (&decl, present, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	memset (&v, 0xFF, sizeof(v));
	Movecode_View (m, 16, &v);
	TEST_CHECK (v.present != NULL && v.sounds != NULL && v.sounds != Test_Sounds () && v.num_sounds == KPM_MAX_SOUNDS);
	if (v.sounds)
		TEST_CHECK_ (!strcmp (v.sounds[0].name, "engine/layer0.wav")
			&& !strcmp (v.sounds[255].name, "engine/layer255.wav")
			&& !memcmp (v.sounds, Test_Sounds (), KPM_MAX_SOUNDS * sizeof(kpm_sound_t)), "%.64s", v.sounds[255].name);
	TEST_CHECK (v.present != NULL && v.present->voice[7].sound == KPM_VOICE_LIST
		&& v.present->voice[7].sound_word == 4);
	memset (&v, 0xFF, sizeof(v));
	Movecode_View (m, 17, &v);
	TEST_CHECK (v.present == NULL && v.sounds == NULL && v.num_sounds == 0);
	Movecode_Close (m);

	// no list (and no list voice)
	decl.sound_count = 0;
	present[0].voice[5].sound = present[0].voice[7].sound = KPM_VOICE_ENTITY;
	present[0].voice[5].sound_word = present[0].voice[7].sound_word = 0;
	m = Test_OpenPresent (&decl, present, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	memset (&v, 0xFF, sizeof(v));
	Movecode_View (m, 16, &v);
	TEST_CHECK (v.present != NULL && v.sounds == NULL && v.num_sounds == 0);
	Movecode_Close (m);

	// a list and no presentation
	Test_PresentDecl (&decl, 0);
	m = Test_OpenPresent (&decl, NULL, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	memset (&v, 0xFF, sizeof(v));
	Movecode_View (m, 16, &v);
	TEST_CHECK (v.present == NULL && v.sounds == NULL && v.num_sounds == 0);
	Movecode_Close (m);
}

// the declaring module with Test_PresentDecl's declaration (seven values) and the one entry p for mode 16; whether it
// opens, and why not
static qboolean Test_OpenEntry (const kpm_present_t *p, int sound_count, char *why, int whysize)
{
	kpm_decl_t		decl;
	kpm_present_t	present[KPM_MAX_MODES];
	movecode_t		*m;

	Test_PresentDecl (&decl, 1);
	decl.num_values = 7;
	decl.sound_count = sound_count;
	memset (present, 0, sizeof(present));
	present[0] = *p;
	why[0] = 0;
	m = Test_OpenPresent (&decl, present, why, whysize);
	Movecode_Close (m);
	return m != NULL;
}

// a list voice with no list; a sound word without its voice's flag; the flags by number: 1024 and 2048 are voices 4
// and 5
static void test_decl_present_bits (void)
{
	kpm_present_t	p;
	char			why[256];

	Test_PresentFull (&p, 16);
	TEST_CHECK (Test_OpenEntry (&p, TEST_SOUND_COUNT, why, sizeof(why)));
	TEST_CHECK (!Test_OpenEntry (&p, 0, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "the declaration's present[0].voice[5].sound is -1, with no sound list"), "%s", why);
	p.flags &= ~(KPM_PRESENT_VOICE0 << 7);
	p.voice[7].sound = p.voice[7].pitch_word = p.voice[7].volume_word = 0;
	TEST_CHECK (!Test_OpenEntry (&p, TEST_SOUND_COUNT, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "the declaration's present[0].voice[7].sound_word is 4, without its flag (0)"), "%s",
		why);

	TEST_CASE ("1024 and 2048");
	memset (&p, 0, sizeof(p));
	p.mode = 16;
	p.flags = 1024;
	p.voice[4] = (kpm_voice_t){ 7, 3, 2, 0 };
	TEST_CHECK_ (Test_OpenEntry (&p, 0, why, sizeof(why)), "%s", why);
	p.voice[4].sound = 8;
	TEST_CHECK (!Test_OpenEntry (&p, 0, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "the declaration's present[0].voice[4].sound is 8 (-1, or 0 to 7)"), "%s", why);
	memset (&p.voice[4], 0, sizeof(p.voice[4]));
	p.flags = 2048;
	p.voice[5] = (kpm_voice_t){ KPM_VOICE_LIST, 0, 1, 4 };
	TEST_CHECK_ (Test_OpenEntry (&p, TEST_SOUND_COUNT, why, sizeof(why)), "%s", why);
	p.voice[5].sound_word = 3;
	TEST_CHECK (!Test_OpenEntry (&p, TEST_SOUND_COUNT, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why,
		"the declaration's present[0].voice[5].sound_word is 3 (an integer word of the local region, 4 to 4)"), "%s",
		why);
	p.flags = 1024;
	TEST_CHECK (!Test_OpenEntry (&p, TEST_SOUND_COUNT, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "the declaration's present[0].voice[5].volume_word is 1, without its flag (0)"), "%s",
		why);
}

// the flags by number: 16384 is the aim (with the camera), 32768 the stat; a voice's fault is said before the stat's
static void test_decl_present_aim_stat (void)
{
	kpm_present_t	p;
	char			why[256];

	TEST_CASE ("16384 with the camera");
	Test_PresentFull (&p, 16);
	memset (p.voice, 0, sizeof(p.voice));
	p.fov[1] = p.look = p.shake_hz = p.smoke_slip = 0;
	p.yaw_rate_word = p.shake_word = p.fov_word = p.slip_word = p.contact_word = p.num_wheels = 0;
	memset (p.wheel, 0, sizeof(p.wheel));
	p.flags = KPM_PRESENT_CAMERA | 16384;
	TEST_CHECK_ (Test_OpenEntry (&p, 0, why, sizeof(why)), "%s", why);
	p.flags = KPM_PRESENT_CAMERA;
	TEST_CHECK (!Test_OpenEntry (&p, 0, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "the declaration's present[0].aim_hold is 0.6, without its flag (0)"), "%s", why);

	TEST_CASE ("32768");
	memset (&p, 0, sizeof(p));
	p.mode = 16;
	p.flags = 32768;
	p.stat_value = 7 - KPM_STAT_VALUES;
	TEST_CHECK_ (Test_OpenEntry (&p, 0, why, sizeof(why)), "%s", why);
	p.stat_value++;
	TEST_CHECK (!Test_OpenEntry (&p, 0, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "the declaration's present[0].stat_value is 5 (three values are needed, 0 to 4)"), "%s",
		why);

	TEST_CASE ("a voice before the stat");
	Test_PresentFull (&p, 16);
	p.voice[0].sound = -2;
	p.stat_value = 5;
	TEST_CHECK (!Test_OpenEntry (&p, TEST_SOUND_COUNT, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "the declaration's present[0].voice[0].sound is -2 (-1, or 0 to 7)"), "%s", why);
}

// the table: inside the memory (at its end, and one byte past), a mode in two entries, every field 0 with no flag; each
// mode's checked entry through Movecode_View, kept by the module (none for a mode without one)
static void test_decl_present_table (void)
{
	kpm_decl_t		decl;
	kpm_present_t	present[KPM_MAX_MODES];
	movecode_view_t	v;
	char			why[256] = "";
	movecode_t		*m;

	Test_PresentDecl (&decl, 2);
	memset (present, 0, sizeof(present));
	Test_PresentFull (&present[0], 16);
	Test_PresentFull (&present[1], 16);
	TEST_CHECK (!Test_OpenPresent (&decl, present, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "the declaration's present[1].mode is 16, as present[0].mode is"), "%s", why);

	decl.present_offset = 65536 - 2 * (int)sizeof(kpm_present_t) + 1;
	TEST_CHECK (!Test_OpenPresent (&decl, present, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why,
		"the declaration's presentation of 2 entries at 64961 does not fit in the memory of 65536"), "%s", why);
	decl.present_offset = -4;
	TEST_CHECK (!Test_OpenPresent (&decl, present, why, sizeof(why)));
	TEST_CHECK_ (strstr (why, "of 2 entries at -4 does not fit") != NULL, "%s", why);
	decl.present_offset = 65536 - 2 * (int)sizeof(kpm_present_t);		// zeros there: mode 0 is not declared
	TEST_CHECK (!Test_OpenPresent (&decl, present, why, sizeof(why)));
	TEST_CHECK_ (!strcmp (why, "the declaration's present[0].mode is 0, not a declared mode"), "%s", why);

	// an entry with no flag and every other field 0; a full one for mode 17
	decl.present_offset = MOVEDECL_PRESENT;
	memset (&present[0], 0, sizeof(present[0]));
	present[0].mode = 16;
	Test_PresentFull (&present[1], 17);
	m = Test_OpenPresent (&decl, present, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	memset (&v, 0xFF, sizeof(v));
	Movecode_View (m, 17, &v);
	TEST_CHECK (v.present != NULL && v.present != present + 1
		&& !memcmp ((const byte *)v.present, (const byte *)&present[1], sizeof(present[1])));	// the bits as given
	TEST_CHECK (v.rules == 0 && v.heading_word == 0);
	TEST_CHECK (v.present != NULL && (v.present->flags & KPM_PRESENT_AIM) && v.present->aim_hold == 0.6f
		&& v.present->aim_follow == 12);
	Movecode_View (m, 16, &v);
	TEST_CHECK (v.present != NULL && v.present->mode == 16 && v.present->flags == 0);
	Movecode_View (m, PM_NORMAL, &v);
	TEST_CHECK (v.present == NULL);
	Movecode_Close (m);

	// a mode without an entry
	decl.present_count = 1;
	present[0] = present[1];
	m = Test_OpenPresent (&decl, present, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	Movecode_View (m, 16, &v);
	TEST_CHECK (v.present == NULL);
	Movecode_View (m, 17, &v);
	TEST_CHECK (v.present != NULL && v.present->mode == 17);
	Movecode_Close (m);
}

// the local words of the last step: none before one, the region's words after one that succeeds (the record's words as
// the step left them, the first image's after them), none after a refused step
static void test_run_local (void)
{
	const movecode_local_t	*local;
	kpm_decl_t				decl;
	pmstate_t				state;
	pmove_t					pm;
	char					why[256] = "";
	movecode_t				*m;
	int						variant;

	Test_PresentDecl (&decl, 0);
	decl.local_floats = 1;
	decl.local_ints = 2;
	m = Test_OpenDecl (&decl, MOVEDECL_DECL, MOVEDECL_COUNTER, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	TEST_CHECK (Movecode_Local (m) == NULL && Movecode_Presents (m));
	Test_Pmove (&pm);
	Test_State (&state);
	TEST_CHECK_ (Test_StepState (m, &pm, &state, why, sizeof(why)), "%s", why);
	local = Movecode_Local (m);
	TEST_ASSERT (local != NULL);
	TEST_CHECK_ (local->floats == 1 && local->ints == 2 && local->words[0] == 0x40400000 && local->words[1] == 46
		&& local->words[2] == 0, "%d %d: %x %d %d", local->floats, local->ints, (unsigned)local->words[0],
		local->words[1], local->words[2]);
	TEST_CHECK (!Movecode_Local (m)->words[3]);
	Movecode_Close (m);

	// a refused step (a NaN float word, a trap): none; a step that succeeds, then one refused (a movement type out):
	// none
	for (variant = MOVEDECL_NAN; variant <= MOVEDECL_TRAP; variant += MOVEDECL_TRAP - MOVEDECL_NAN)
	{
		TEST_CASE_ ("variant %d", variant);
		m = Test_OpenDecl (&decl, MOVEDECL_DECL, variant, why, sizeof(why));
		TEST_ASSERT_ (m != NULL, "open: %s", why);
		Test_Pmove (&pm);
		TEST_CHECK (!Test_StepState (m, &pm, NULL, why, sizeof(why)));
		TEST_CHECK (Movecode_Local (m) == NULL);
		Movecode_Close (m);
	}
	m = Test_OpenDecl (&decl, MOVEDECL_DECL, MOVEDECL_PMTYPE, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	Test_Pmove (&pm);
	TEST_CHECK_ (Test_StepState (m, &pm, NULL, why, sizeof(why)), "%s", why);
	TEST_CHECK (Movecode_Local (m) != NULL);
	pm.cmd.upmove = 12;		// writes s.pm_type 12: refused
	TEST_CHECK (!Test_StepState (m, &pm, NULL, why, sizeof(why)));
	TEST_CHECK (Movecode_Local (m) == NULL);
	Movecode_Close (m);
}

// no local words without a region (a declaration without one, a 1.23 declaration, none); Movecode_Presents: a
// declaration longer than KPM_DECL_SIZE_1
static void test_run_local_none (void)
{
	kpm_decl_t	decl;
	pmove_t		pm;
	char		why[256] = "";
	movecode_t	*m;

	m = Test_OpenDefault (MOVEDECL_COUNTER);
	TEST_ASSERT (m != NULL);
	Test_Pmove (&pm);
	TEST_CHECK_ (Test_StepState (m, &pm, NULL, why, sizeof(why)), "%s", why);
	TEST_CHECK (Movecode_Local (m) == NULL && Movecode_Presents (m));
	Movecode_Close (m);
	Movedecl_Default (&decl);
	decl.size = KPM_DECL_SIZE_1;
	m = Test_OpenDecl (&decl, MOVEDECL_DECL, MOVEDECL_COUNTER, why, sizeof(why));
	TEST_ASSERT_ (m != NULL, "open: %s", why);
	TEST_CHECK (!Movecode_Presents (m));
	Movecode_Close (m);
	m = OPEN (mod_poke);
	TEST_ASSERT (m != NULL);
	Test_Pmove (&pm);
	TEST_CHECK_ (Movecode_Run (m, &pm, &(pmstep_t){ 0 }, NULL, NULL, why, sizeof(why)), "%s", why);
	TEST_CHECK (Movecode_Local (m) == NULL && !Movecode_Presents (m));
	Movecode_Close (m);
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
	{ "decl_view", test_decl_view },
	{ "decl_none", test_decl_none },
	{ "decl_sounds", test_decl_sounds },
	{ "decl_sound_view", test_decl_sound_view },
	{ "decl_present", test_decl_present },
	{ "decl_present_bits", test_decl_present_bits },
	{ "decl_present_aim_stat", test_decl_present_aim_stat },
	{ "decl_present_table", test_decl_present_table },
	{ "run_local", test_run_local },
	{ "run_local_none", test_run_local_none },
	{ "run_state", test_run_state },
	{ "run_state_kept", test_run_state_kept },
	{ "run_state_nonfinite", test_run_state_nonfinite },
	{ "run_mode_out", test_run_mode_out },
	{ "run_values_count", test_run_values_count },
	{ NULL, NULL }
};
