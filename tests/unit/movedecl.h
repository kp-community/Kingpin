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
/*
 * movedecl.h: the unit tests' WebAssembly writing macros, and a movement module that declares its movement types and a
 * state record (qcommon/kpmovecode.h's KPM_EXPORT_DECL_OFFSET), built at run time from a kpm_decl_t the test fills.
 *
 * Every section and function body gets its size from the compiler (two-byte LEB128 sizes, which WebAssembly allows).
 * The modules keep their kpm_io_t at 1024 (IO_*). The declaring module exports memory (one page), kp_io_offset (1024),
 * kp_move and kp_decl_offset (MOVEDECL_DECL), and imports kp_pointcontents. Its kp_move, the counter, works on the state
 * record at MOVEDECL_STATE as Movedecl_Default declares it, one float word and one integer word:
 *   out.s = in.s (pm_type included), out.viewheight = 7, float word 0 += 1.0, integer word 1 += 1 + in.values[0], and
 *   out.watertype = integer word 1 (any value is a watertype, so a test sees the word it read).
 * Its first memory image holds 10.0 and 1000 in those two words, which a step never reads: the engine writes the record
 * there before each step. It also holds a presentation table of KPM_MAX_MODES entries at MOVEDECL_PRESENT, zeros unless
 * the test gives one, and the sound list the test gives at the declaration's sound_offset (Movedecl_MakePresent).
 *
 * qcommon.h (or what a test includes for its types) comes first.
 */
#ifndef MOVEDECL_H
#define MOVEDECL_H

#include <stddef.h>
#include <string.h>

#include "../../qcommon/kpmovecode.h"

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
#define NAME_TRACE_ORIENTED	0x11, 'k', 'p', '_', 't', 'r', 'a', 'c', 'e', '_', 'o', 'r', 'i', 'e', 'n', 't', 'e', 'd'
#define NAME_TRACE_SPHERE	0x0F, 'k', 'p', '_', 't', 'r', 'a', 'c', 'e', '_', 's', 'p', 'h', 'e', 'r', 'e'
#define NAME_POINTCONTENTS	0x10, 'k', 'p', '_', 'p', 'o', 'i', 'n', 't', 'c', 'o', 'n', 't', 'e', 'n', 't', 's'
// kp_trace_oriented's type, (i32 i32) -> (), which is kp_trace_sphere's too
#define TYPE_TRACE_ORIENTED	0x60, 0x02, I32, I32, 0x00
#define TYPE_TRACE_SPHERE	TYPE_TRACE_ORIENTED
#define NAME_MEMORY			0x06, 'm', 'e', 'm', 'o', 'r', 'y'
#define NAME_IO				0x0C, 'k', 'p', '_', 'i', 'o', '_', 'o', 'f', 'f', 's', 'e', 't'
#define NAME_MOVE			0x07, 'k', 'p', '_', 'm', 'o', 'v', 'e'
#define NAME_DECL			0x0E, 'k', 'p', '_', 'd', 'e', 'c', 'l', '_', 'o', 'f', 'f', 's', 'e', 't'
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
#define IO_IN_VALUE1		LEB2 (1136)		// io.in.values[1]
#define IO_IN_VALUE2		LEB2 (1140)		// io.in.values[2]
#define IO_IN_VALUE15		LEB2 (1192)		// io.in.values[15]
#define IO_OUT				LEB2 (1196)		// io.out (io.out.s)
#define IO_OUT_ORIGIN0		LEB2 (1200)		// io.out.s.origin[0]
#define IO_OUT_PM_FLAGS		LEB2 (1224)		// io.out.s.pm_flags
#define IO_OUT_PM_TIME		LEB2 (1228)		// io.out.s.pm_time
#define IO_OUT_GRAVITY		LEB2 (1232)		// io.out.s.gravity
#define IO_OUT_RUNSCALE		LEB2 (1248)		// io.out.s.runscale
#define IO_OUT_VIEWHEIGHT	LEB2 (1396)		// io.out.viewheight
#define IO_OUT_GROUND		LEB2 (1424)		// io.out.groundentity
#define IO_OUT_WATERTYPE	LEB2 (1428)		// io.out.watertype
_Static_assert (offsetof (kpm_io_t, in.wide) == 1128 - 1024 && offsetof (kpm_io_t, in.values) == 1132 - 1024
	&& offsetof (kpm_io_t, out) == 1196 - 1024 && offsetof (kpm_io_t, out.s.gravity) == 1232 - 1024
	&& offsetof (kpm_io_t, out.s.runscale) == 1248 - 1024 && offsetof (kpm_io_t, out.watertype) == 1428 - 1024,
	"the records' places above");

// a module that imports kp_trace_oriented alone: types 0 () -> (), 1 () -> i32 and 2 kp_trace_oriented's; function 0
// the import, 1 kp_io_offset, 2 kp_move; one page of memory; it exports the memory, kp_io_offset and kp_move
#define TYPES_OTRACE		SECTION (1, 0x03, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, I32, TYPE_TRACE_ORIENTED)
#define IMPORTS_OTRACE		SECTION (2, 0x01, NAME_ENV, NAME_TRACE_ORIENTED, 0x00, 0x02)
#define FUNCTIONS_OTRACE	SECTION (3, 0x02, 0x01, 0x00)
#define EXPORTS_OTRACE		SECTION (7, 0x03, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x01, NAME_MOVE, 0x00, 0x02)

// instructions
#define CONST0				0x41, 0x00					// i32.const 0
// an i32.const of n (below 2^20) in four bytes
#define I32_CONST(n)	0x41, (byte)(0x80 | ((n) & 0x7F)), (byte)(0x80 | (((n) >> 7) & 0x7F)), (byte)(((n) >> 14) & 0x3F)
#define LOAD(...)			0x28, 0x02, __VA_ARGS__		// i32.load (aligned to 4) at the address on the stack + offset
#define STORE(...)			0x36, 0x02, __VA_ARGS__		// i32.store
#define F32_LOAD(...)		0x2A, 0x02, __VA_ARGS__		// f32.load
#define F32_STORE(...)		0x38, 0x02, __VA_ARGS__		// f32.store
#define F32_0				0x43, 0x00, 0x00, 0x00, 0x00
#define F32_1				0x43, 0x00, 0x00, 0x80, 0x3F
#define F32_7				0x43, 0x00, 0x00, 0xE0, 0x40
#define F32_NAN				0x43, 0x00, 0x00, 0xC0, 0x7F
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

#define MEMORY_ONE			SECTION (5, 0x01, 0x01, 0x01, 0x01)			// one page of memory
#define BODY_IO				BODY (0x00, 0x41, 0x80, 0x08, 0x0B)			// return 1024

// ---- the declaring module ----

#define MOVEDECL_MAX		(6144 + KPM_MAX_SOUNDS * (int)sizeof(kpm_sound_t))	// the module's bytes, at most
#define MOVEDECL_DECL		2048		// where kp_decl_offset says the declaration is (Movedecl_Make)
#define MOVEDECL_STATE		3072		// where the counter keeps its float word, and its integer word after it
#define MOVEDECL_PRESENT	4096		// where the first image holds the presentation table
#define MOVEDECL_PRESENT_BYTES	(KPM_MAX_MODES * (int)sizeof(kpm_present_t))

// the variants of kp_move (and of kp_decl_offset)
enum
{
	MOVEDECL_COUNTER,		// the counter
	MOVEDECL_NAN,			// the counter, then float word 0 = NaN
	MOVEDECL_PMTYPE,		// the counter, then out.s.pm_type = in.cmd.upmove
	MOVEDECL_TRAP,			// the counter, then a trap
	MOVEDECL_VALUES,		// the counter, then out.s.gravity = in.values[1] and out.s.runscale = in.values[2]
	MOVEDECL_DECL_HOST,		// the counter; kp_decl_offset asks for the point contents before it answers
	MOVEDECL_VARIANTS
};

// types 0 () -> (), 1 () -> i32, 2 kp_pointcontents'; function 0 the import kp_pointcontents, 1 kp_io_offset, 2 kp_move,
// 3 kp_decl_offset
#define MOVEDECL_HEAD \
	HEADER, \
	SECTION (1, 0x03, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, I32, 0x60, 0x03, F32, F32, F32, 0x01, I32), \
	SECTION (2, 0x01, NAME_ENV, NAME_POINTCONTENTS, 0x00, 0x02), \
	SECTION (3, 0x03, 0x01, 0x00, 0x01), \
	MEMORY_ONE, \
	SECTION (7, 0x04, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x01, NAME_MOVE, 0x00, 0x02, NAME_DECL, 0x00, 0x03)

// the counter's words (MOVEDECL_STATE) and the word before the declaration, which kp_decl_offset answers
#define MOVEDECL_FLOAT0		LEB2 (MOVEDECL_STATE)
#define MOVEDECL_INT1		LEB2 (MOVEDECL_STATE + 4)
#define MOVEDECL_ANSWER		LEB2 (MOVEDECL_DECL - 4)

// kp_decl_offset: the answer word
#define MOVEDECL_BODY_DECL	BODY (0x00, CONST0, LOAD (MOVEDECL_ANSWER), 0x0B)

// the code section: kp_io_offset, kp_move (the counter, then the variant's instructions, ending in 0x0B), kp_decl_offset
#define MOVEDECL_CODE(decl, ...) \
	SECTION (10, 0x03, BODY_IO, BODY ( \
		0x01, 0x01, I32,														/* local 0 (COPY_STATE's) */ \
		COPY_STATE, \
		CONST0, F32_7, F32_STORE (IO_OUT_VIEWHEIGHT),							/* viewheight = 7 */ \
		CONST0, CONST0, F32_LOAD (MOVEDECL_FLOAT0), F32_1, 0x92, F32_STORE (MOVEDECL_FLOAT0),	/* float word 0 += 1 */ \
		CONST0, CONST0, LOAD (MOVEDECL_INT1), CONST0, LOAD (IO_IN_VALUE0), 0x6A, 0x41, 0x01, 0x6A, \
			STORE (MOVEDECL_INT1),												/* integer word 1 += 1 + values[0] */ \
		CONST0, CONST0, LOAD (MOVEDECL_INT1), STORE (IO_OUT_WATERTYPE),			/* watertype = integer word 1 */ \
		__VA_ARGS__), decl)

// the data section's segments (its id, size and count are written at run time): 10.0 and 1000 in the counter's words,
// then the answer word and the declaration, then the presentation table (both filled at run time), then the sound list
// when there is one
#define MOVEDECL_DATA_BYTES	(4 + (int)sizeof(kpm_decl_t))
#define MOVEDECL_DATA_PRESENT \
	0x00, 0x41, 0x80, 0x20, 0x0B, LEB2 (MOVEDECL_PRESENT_BYTES)						/* at 4096: the table */
#define MOVEDECL_DATA \
	0x00, 0x41, 0x80, 0x18, 0x0B, 0x08, 0x00, 0x00, 0x20, 0x41, 0xE8, 0x03, 0x00, 0x00,	/* at 3072: 10.0, 1000 */ \
	0x00, 0x41, 0xFC, 0x0F, 0x0B, LEB2 (MOVEDECL_DATA_BYTES)							/* at 2044: the answer and decl */

// n as an unsigned LEB128 in as few bytes as it needs, into out; its length
static inline int Movedecl_Leb (byte *out, uint32_t n)
{
	int		i = 0;

	do
	{
		out[i] = (byte)(n & 0x7F);
		n >>= 7;
		if (n)
			out[i] |= 0x80;
		i++;
	} while (n);
	return i;
}

// the bytes of a sound list that Movedecl_MakePresent writes for decl: its sound_count names when there are 1 to
// KPM_MAX_SOUNDS and they lie inside the one page of memory, else none
static inline int Movedecl_SoundBytes (const kpm_decl_t *decl)
{
	int		bytes = decl->sound_count * (int)sizeof(kpm_sound_t);

	if (decl->sound_count < 1 || decl->sound_count > KPM_MAX_SOUNDS || decl->sound_offset < 0
		|| decl->sound_offset > 65536 - bytes)
		return 0;
	return bytes;
}

// the declaring module with decl, kp_decl_offset answering at (the declaration's bytes stay at MOVEDECL_DECL), the
// presentation table present (KPM_MAX_MODES entries; NULL: zeros), the sound list sounds at decl->sound_offset (as
// far as Movedecl_SoundBytes says; NULL: none) and kp_move's variant, into data (MOVEDECL_MAX bytes); the module's
// length
static inline int Movedecl_MakePresent (byte *data, const kpm_decl_t *decl, int32_t at, const kpm_present_t *present,
	const kpm_sound_t *sounds, int variant)
{
	static const byte	head[] = { MOVEDECL_HEAD };
	static const byte	counter[] = { MOVEDECL_CODE (MOVEDECL_BODY_DECL, 0x0B) };
	static const byte	notfinite[] = { MOVEDECL_CODE (MOVEDECL_BODY_DECL,
		CONST0, F32_NAN, F32_STORE (MOVEDECL_FLOAT0), 0x0B) };
	static const byte	pmtype[] = { MOVEDECL_CODE (MOVEDECL_BODY_DECL, CONST0, CONST0, LOAD (IO_IN_UPMOVE), STORE (IO_OUT),
		0x0B) };
	static const byte	trap[] = { MOVEDECL_CODE (MOVEDECL_BODY_DECL, 0x00, 0x0B) };
	static const byte	values[] = { MOVEDECL_CODE (MOVEDECL_BODY_DECL,
		CONST0, CONST0, LOAD (IO_IN_VALUE1), STORE (IO_OUT_GRAVITY),
		CONST0, CONST0, LOAD (IO_IN_VALUE2), STORE (IO_OUT_RUNSCALE), 0x0B) };
	static const byte	declhost[] = { MOVEDECL_CODE (
		BODY (0x00, F32_0, F32_0, F32_0, 0x10, 0x00, 0x1A, CONST0, LOAD (MOVEDECL_ANSWER), 0x0B), 0x0B) };
	static const struct { const byte *code; int length; } code[MOVEDECL_VARIANTS] = {
		{ counter, sizeof(counter) }, { notfinite, sizeof(notfinite) }, { pmtype, sizeof(pmtype) }, { trap, sizeof(trap) },
		{ values, sizeof(values) }, { declhost, sizeof(declhost) },
	};
	static const byte	datahead[] = { MOVEDECL_DATA };
	static const byte	presenthead[] = { MOVEDECL_DATA_PRESENT };
	int					soundbytes = sounds ? Movedecl_SoundBytes (decl) : 0;
	int32_t				soundat = soundbytes ? decl->sound_offset : 0;
	byte				soundhead[16] = { 0x00, I32_CONST (soundat), 0x0B };	// at sound_offset (6 bytes), its size
	int					soundheadlength = 6 + Movedecl_Leb (soundhead + 6, (uint32_t)soundbytes);
	int					n, sectionbytes = 1 + (int)sizeof(datahead) + MOVEDECL_DATA_BYTES + (int)sizeof(presenthead)
							+ MOVEDECL_PRESENT_BYTES + (soundbytes ? soundheadlength + soundbytes : 0);

	memcpy (data, head, sizeof(head));
	n = sizeof(head);
	memcpy (data + n, code[variant].code, code[variant].length);
	n += code[variant].length;
	data[n++] = 11;
	n += Movedecl_Leb (data + n, (uint32_t)sectionbytes);
	data[n++] = soundbytes ? 4 : 3;
	memcpy (data + n, datahead, sizeof(datahead));
	n += sizeof(datahead);
	memcpy (data + n, &at, sizeof(at));
	memcpy (data + n + sizeof(at), decl, sizeof(*decl));
	n += MOVEDECL_DATA_BYTES;
	memcpy (data + n, presenthead, sizeof(presenthead));
	n += sizeof(presenthead);
	if (present)
		memcpy (data + n, present, MOVEDECL_PRESENT_BYTES);
	else
		memset (data + n, 0, MOVEDECL_PRESENT_BYTES);
	n += MOVEDECL_PRESENT_BYTES;
	if (!soundbytes)
		return n;
	memcpy (data + n, soundhead, soundheadlength);
	n += soundheadlength;
	memcpy (data + n, sounds, soundbytes);
	return n + soundbytes;
}

// the same with no presentation table and no sound list
static inline int Movedecl_MakeAt (byte *data, const kpm_decl_t *decl, int32_t at, int variant)
{
	return Movedecl_MakePresent (data, decl, at, NULL, NULL, variant);
}

// the same with kp_decl_offset answering MOVEDECL_DECL
static inline int Movedecl_Make (byte *data, const kpm_decl_t *decl, int variant)
{
	return Movedecl_MakeAt (data, decl, MOVEDECL_DECL, variant);
}

// the declaration the counter is written for: modes 16 and 17, 2 values, 1 float and 1 integer word at MOVEDECL_STATE
static inline void Movedecl_Default (kpm_decl_t *decl)
{
	memset (decl, 0, sizeof(*decl));
	decl->size = sizeof(*decl);
	decl->num_modes = 2;
	decl->modes[0] = 16;
	decl->modes[1] = 17;
	decl->num_values = 2;
	decl->state_floats = 1;
	decl->state_ints = 1;
	decl->state_offset = MOVEDECL_STATE;
}

// ---- the sphere probe ----
//
// A module that makes kp_trace_sphere calls from its state record (it declares mode 0 and SPROBE_WORDS integer
// words at SPROBE_STATE), and keeps what it did in the same record. The words:
//   0 the record's offset and 1 its length, as the call gets them; 2 how many kp_trace calls (a box from (0, 0, 64) down
//   to (0, 0, -64)) come first, and 3 how many kp_trace_sphere calls with the pair; 4 to 11 the query (start, end,
//   radius, mask), copied to the record at SPROBE_RECORD (the pair need not name it) before the calls.
// After the calls the 27 words of the record at SPROBE_RECORD (the kpm_strace_t and the four words after it) are copied
// to words 4 to 30, and the out member's entity token is the step's groundentity. Its memory is zero outside the
// declaration, so the answer's words are 0 before the first call.
#define SPROBE_STATE	4096
#define SPROBE_RECORD	8192
#define SPROBE_TRACE	8448			// the 60 bytes the kp_trace calls write
#define SPROBE_WORDS	31
#define SPROBE_QUERY	4				// the first word of the query
#define SPROBE_AFTER	4				// the words copied back after the record
_Static_assert (offsetof (kpm_strace_t, out) == 32 && sizeof(kpm_strace_t) == 92 && offsetof (kpm_trace_t, ent) == 56
	&& SPROBE_WORDS == SPROBE_QUERY + sizeof(kpm_strace_t) / 4 + SPROBE_AFTER, "the sphere probe's record");

// a loop that copies words from src to dest, the byte count (as an i32.const's operand bytes) given last
#define SPROBE_COPY(src, dest, ...) 	CONST0, 0x21, 0x00, 	0x03, 0x40, 		0x20, 0x00, 0x20, 0x00, LOAD (LEB2 (src)), STORE (LEB2 (dest)), 		0x20, 0x00, 0x41, 0x04, 0x6A, 0x22, 0x00, 		0x41, __VA_ARGS__, 0x47, 0x0D, 0x00,				/* again while i != the byte count */ 	0x0B

// a loop of the calls whose count is the state word at (offset), with local 1 counting
#define SPROBE_CALLS(offset, ...) 	CONST0, 0x21, 0x01, 	0x02, 0x40, 0x03, 0x40, 		0x20, 0x01, CONST0, LOAD (LEB2 (offset)), 0x4E, 0x0D, 0x01,	/* leave when local 1 >= the count */ 		__VA_ARGS__, 		0x20, 0x01, 0x41, 0x01, 0x6A, 0x21, 0x01, 		0x0C, 0x00, 	0x0B, 0x0B

#define SPROBE_MOVE 	0x01, 0x02, I32, 	SPROBE_COPY (SPROBE_STATE + 4 * SPROBE_QUERY, SPROBE_RECORD, 0x20), 	SPROBE_CALLS (SPROBE_STATE + 8, 		F32_0, F32_0, F32_64, F32_0, F32_0, F32_0, F32_0, F32_0, F32_0, F32_0, F32_0, F32_MINUS64, 		I32_CONST (SPROBE_TRACE), 0x41, 0x3C, 0x10, 0x00),		/* kp_trace (a box, the 60 bytes) */ 	SPROBE_CALLS (SPROBE_STATE + 12, 		CONST0, LOAD (LEB2 (SPROBE_STATE)), CONST0, LOAD (LEB2 (SPROBE_STATE + 4)), 0x10, 0x01), /* kp_trace_sphere */ 	SPROBE_COPY (SPROBE_RECORD, SPROBE_STATE + 4 * SPROBE_QUERY, 0xEC, 0x00), 	CONST0, CONST0, LOAD (LEB2 (SPROBE_RECORD + 88)), STORE (IO_OUT_GROUND), 	0x0B

#define SPROBE_MAX		1024
#define SPROBE_DATA_BYTES	(4 + (int)sizeof(kpm_decl_t))

// the probe module into data (SPROBE_MAX bytes); its length
static inline int Sprobe_Make (byte *data)
{
	static const byte	head[] = {
		HEADER,
		SECTION (1, 0x04, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, I32,
			0x60, 0x0E, F32, F32, F32, F32, F32, F32, F32, F32, F32, F32, F32, F32, I32, I32, 0x00, TYPE_TRACE_SPHERE),
		SECTION (2, 0x02, NAME_ENV, NAME_TRACE, 0x00, 0x02, NAME_ENV, NAME_TRACE_SPHERE, 0x00, 0x03),
		SECTION (3, 0x03, 0x01, 0x00, 0x01),
		MEMORY_ONE,
		SECTION (7, 0x04, NAME_MEMORY, 0x02, 0x00, NAME_IO, 0x00, 0x02, NAME_MOVE, 0x00, 0x03, NAME_DECL, 0x00, 0x04),
		SECTION (10, 0x03, BODY_IO, BODY (SPROBE_MOVE), MOVEDECL_BODY_DECL),
		11, LEB2 (1 + 7 + SPROBE_DATA_BYTES), 0x01, 0x00, 0x41, 0xFC, 0x0F, 0x0B, LEB2 (SPROBE_DATA_BYTES),
	};
	int32_t				at = MOVEDECL_DECL;
	kpm_decl_t			decl;

	memset (&decl, 0, sizeof(decl));
	decl.size = sizeof(decl);
	decl.num_modes = 1;
	decl.modes[0] = 0;
	decl.state_ints = SPROBE_WORDS;
	decl.state_offset = SPROBE_STATE;
	memcpy (data, head, sizeof(head));
	memcpy (data + sizeof(head), &at, sizeof(at));
	memcpy (data + sizeof(head) + sizeof(at), &decl, sizeof(decl));
	return (int)(sizeof(head) + SPROBE_DATA_BYTES);
}

#endif
