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
// The modules are small WebAssembly files written here byte by byte, built from the section macros below. Every section
// and function body gets its size from the compiler (two-byte LEB128 sizes, which WebAssembly allows). The modules that run
// keep their kpm_io_t at 1024 (IO_*). The world is a floor at z 0 and a box entity standing on it from x 100 to 200,
// 32 units high.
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

// ---- the modules ----

// a size as a two-byte LEB128, and a list of bytes preceded by its size
#define LEB2(n)				(byte)(((n) & 0x7F) | 0x80), (byte)((n) >> 7)
#define SIZED(...)			LEB2 (sizeof ((const byte[]){ __VA_ARGS__ })), __VA_ARGS__
#define SECTION(id, ...)	id, SIZED (__VA_ARGS__)
#define BODY(...)			SIZED (__VA_ARGS__)

#define HEADER				0x00, 'a', 's', 'm', 0x01, 0x00, 0x00, 0x00
#define I32					0x7F
#define F32					0x7D

#define NAME_ENV			0x03, 'e', 'n', 'v'
#define NAME_TRACE			0x08, 'k', 'p', '_', 't', 'r', 'a', 'c', 'e'
#define NAME_POINTCONTENTS	0x10, 'k', 'p', '_', 'p', 'o', 'i', 'n', 't', 'c', 'o', 'n', 't', 'e', 'n', 't', 's'
#define NAME_MEMORY			0x06, 'm', 'e', 'm', 'o', 'r', 'y'
#define NAME_IO				0x0C, 'k', 'p', '_', 'i', 'o', '_', 'o', 'f', 'f', 's', 'e', 't'
#define NAME_MOVE			0x07, 'k', 'p', '_', 'm', 'o', 'v', 'e'
#define NAME_SP				0x0F, '_', '_', 's', 't', 'a', 'c', 'k', '_', 'p', 'o', 'i', 'n', 't', 'e', 'r'
#define NAME_POST			0x12, '_', '_', 'p', 'o', 's', 't', '_', 'i', 'n', 's', 't', 'a', 'n', 't', 'i', 'a', 't', 'e'

// the records' places (unsigned LEB128 offsets): kpm_io_t at 1024, io.out at 1196
#define IO_IN_S				LEB2 (1024)		// io.in.s
#define IO_IN_ORIGIN0		LEB2 (1028)		// io.in.s.origin[0]
#define IO_IN_BUTTONS		LEB2 (1084)		// io.in.cmd.buttons
#define IO_IN_ANGLES0		LEB2 (1088)		// io.in.cmd.angles[0]
#define IO_IN_ANGLES1		LEB2 (1092)		// io.in.cmd.angles[1]
#define IO_IN_FORWARD		LEB2 (1100)		// io.in.cmd.forwardmove
#define IO_IN_UPMOVE		LEB2 (1108)		// io.in.cmd.upmove
#define IO_IN_WIDE			LEB2 (1128)		// io.in.wide
#define IO_IN_VALUE0		LEB2 (1132)		// io.in.values[0]
#define IO_IN_VALUE15		LEB2 (1192)		// io.in.values[15]
#define IO_OUT				LEB2 (1196)		// io.out (io.out.s)
#define IO_OUT_ORIGIN0		LEB2 (1200)		// io.out.s.origin[0]
#define IO_OUT_PM_FLAGS		LEB2 (1224)		// io.out.s.pm_flags
#define IO_OUT_PM_TIME		LEB2 (1228)		// io.out.s.pm_time
#define IO_OUT_VIEWHEIGHT	LEB2 (1396)		// io.out.viewheight
#define IO_OUT_GROUND		LEB2 (1424)		// io.out.groundentity
#define IO_OUT_WATERTYPE	LEB2 (1428)		// io.out.watertype
_Static_assert (offsetof (kpm_io_t, in.wide) == 1128 - 1024 && offsetof (kpm_io_t, in.values) == 1132 - 1024
	&& offsetof (kpm_io_t, out) == 1196 - 1024 && offsetof (kpm_io_t, out.watertype) == 1428 - 1024,
	"the records' places above");

// instructions
#define CONST0				0x41, 0x00					// i32.const 0
#define LOAD(...)			0x28, 0x02, __VA_ARGS__		// i32.load (aligned to 4) at the address on the stack + offset
#define STORE(...)			0x36, 0x02, __VA_ARGS__		// i32.store
#define F32_0				0x43, 0x00, 0x00, 0x00, 0x00
#define F32_64				0x43, 0x00, 0x00, 0x80, 0x42
#define F32_MINUS64			0x43, 0x00, 0x00, 0x80, 0xC2
#define F32_16				0x43, 0x00, 0x00, 0x80, 0x41
#define F32_MINUS16			0x43, 0x00, 0x00, 0x80, 0xC1
#define F32_32				0x43, 0x00, 0x00, 0x00, 0x42
#define F32_MINUS24			0x43, 0x00, 0x00, 0xC0, 0xC1
#define F32_MINUS8			0x43, 0x00, 0x00, 0x00, 0xC1

// io.out.s = io.in.s, local 0 the byte index
#define COPY_STATE \
	0x03, 0x40,										/* loop */ \
		0x20, 0x00, 0x20, 0x00, LOAD (IO_IN_S), STORE (IO_OUT),	/* out.s[i] = in.s[i] */ \
		0x20, 0x00, 0x41, 0x04, 0x6A, 0x22, 0x00,	/* i += 4 */ \
		0x41, 0x38, 0x47, 0x0D, 0x00,				/* again while i != 56 */ \
	0x0B
// (io.in.cmd.angles[0] << 16) | (io.in.cmd.angles[1] & 0xFFFF): a 32-bit value from the command
#define ANGLES_WORD \
	CONST0, LOAD (IO_IN_ANGLES0), 0x41, 0x10, 0x74, \
	CONST0, LOAD (IO_IN_ANGLES1), 0x41, 0xFF, 0xFF, 0x03, 0x71, 0x72

// the minimal module's sections: types 0 () -> () and 1 () -> i32; functions 0 kp_io_offset, 1 kp_move; one page of memory
#define TYPES_MIN			SECTION (1, 0x02, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, I32)
#define FUNCTIONS_MIN		SECTION (3, 0x02, 0x01, 0x00)
#define MEMORY_ONE			SECTION (5, 0x01, 0x01, 0x01, 0x01)
#define EXPORTS_MIN			SECTION (7, 0x03, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x00, NAME_MOVE, 0x00, 0x01)
#define BODY_IO				BODY (0x00, 0x41, 0x80, 0x08, 0x0B)			// return 1024
#define BODY_COPY			BODY (0x01, 0x01, I32, COPY_STATE, 0x0B)
#define CODE_MIN			SECTION (10, 0x02, BODY_IO, BODY_COPY)

// the full modules' sections: types 2 and 3 are the host calls', imported as functions 0 and 1; functions 2 kp_io_offset
// and 3 kp_move; global 0, __stack_pointer, starts at 65536
#define TYPES_ALL			SECTION (1, 0x04, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, I32, \
	0x60, 0x0E, F32, F32, F32, F32, F32, F32, F32, F32, F32, F32, F32, F32, I32, I32, 0x00, \
	0x60, 0x03, F32, F32, F32, 0x01, I32)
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

// a step that must be refused with why: pm and step left as they were
static void Test_Refused (movecode_t *m, pmove_t *pm, const char *expect)
{
	pmstep_t	step, stepbefore;
	pmove_t		before = *pm;
	char		why[256] = "";

	memset (&step, 0x55, sizeof(step));
	step.wide = NULL;
	stepbefore = step;
	TEST_CHECK (!Movecode_Run (m, pm, &step, NULL, why, sizeof(why)));
	TEST_CHECK_ (strstr (why, expect) != NULL, "reason \"%s\" has \"%s\"", why, expect);
	TEST_CHECK (Test_SameStep (pm, &before));
	TEST_CHECK (step.snap_nearest == stepbefore.snap_nearest && Test_SameVec (step.vehicle_vec, stepbefore.vehicle_vec));
}

static qboolean Test_Run (movecode_t *m, pmove_t *pm)
{
	pmstep_t	step;
	char		why[256] = "";
	qboolean	ran;

	memset (&step, 0, sizeof(step));
	ran = Movecode_Run (m, pm, &step, NULL, why, sizeof(why));
	TEST_CHECK_ (ran, "run: %s", why);
	return ran;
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
		TEST_CHECK_ (Movecode_Check (valid[i].data, valid[i].length, why, sizeof(why)), "%s: %s", valid[i].name, why);
	}
}

static void test_check_refusals (void)
{
	char	why[256];
	int		i;

	for (i = 0; i < (int)(sizeof(refusals) / sizeof(refusals[0])); i++)
	{
		why[0] = 0;
		TEST_CHECK_ (!Movecode_Check (refusals[i].data, refusals[i].length, why, sizeof(why)), "%s refused", refusals[i].name);
		TEST_CHECK_ (!strcmp (why, refusals[i].why), "%s: \"%s\"", refusals[i].name, why);
	}
	TEST_CHECK (!Movecode_Check (NULL, 0, why, sizeof(why)));
	TEST_CHECK (!strcmp (why, "not a WebAssembly 1.0 module"));
	// a reason is cut to the buffer and terminated
	TEST_CHECK (!Movecode_Check (ref_import_foo, sizeof(ref_import_foo), why, 7));
	TEST_CHECK (!strcmp (why, "import"));
}

static void test_check_too_big (void)
{
	byte	*data = calloc (1, KPM_MAX_FILE + 1);
	char	why[256] = "";

	TEST_ASSERT (data != NULL);
	memcpy (data, mod_copy, sizeof(mod_copy));
	TEST_CHECK (!Movecode_Check (data, KPM_MAX_FILE + 1, why, sizeof(why)));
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

	TEST_CHECK (Movecode_Check (mod_bad_code, sizeof(mod_bad_code), why, sizeof(why)));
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
		{ 0, 0, 10, "kp_move wrote s.pm_type 10 (0 to 9)" },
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
	Movecode_Run (m, pm, &step, NULL, why, sizeof(why));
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

	TEST_CHECK (Movecode_Check (mod_bulk, sizeof(mod_bulk), why, sizeof(why)));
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
	ran = Movecode_Run (m, pm, &step, NULL, why, sizeof(why));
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
	TEST_CHECK (!Movecode_Run (m, &pm, &step, NULL, why, sizeof(why)));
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
	TEST_CHECK_ (Movecode_Run (m, &pm, &step, NULL, why, sizeof(why)), "run: %s", why);
	TEST_CHECK (pm.s.pm_time == 77 && pm.s.pm_flags == PMF_DUCKED);
	TEST_CHECK (!memcmp (step.values, before, sizeof(before)));
	Test_Pmove (&pm);
	if (Test_Run (m, &pm))
		TEST_CHECK (pm.s.pm_time == 0 && pm.s.pm_flags == 0);	// zeros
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
	{ "run_wide", test_run_wide },
	{ "run_values", test_run_values },
	{ NULL, NULL }
};
