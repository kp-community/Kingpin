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
// unit tests of a stat binding's rules, value and wire text (qcommon/hudstat.c). Each expected result is worked out
// from the rules in game/kp_hud.h
//
// Partitions: an empty value (test_empty); each field of the record at each side of its bound, for a picture, a
// number and a level's image table (test_rule); a picture's level over one table of rows, each with its own levels,
// limit and hold and the level shown in the frame before: every level edge and the float below it, the limit, the hold
// rising, held and dropped, a factor, limit and hold that are not exact, and the client scenes' meter (test_levels); a
// number's rounding and range, and a last level the binding cannot give (test_value); the wire text and its longest
// (test_text); records with a field at each extreme written and read again (test_round_trip); every refusal of the
// reader and what it accepts after the tenth number (test_parse); the speed from the velocity, exact and at each limit
// (test_speed); a record's float and integer words at each limit (test_record_number).
#include <float.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "acutest.h"
#include "../../game/q_shared.h"
#include "../../qcommon/hudstat.h"

#define T_IMAGES	100		// the size of the level's image table the rules are tested against

// a binding in the form the client scenes use: stat 15 in movement type 17 (a bike), record word 12, a picture of 64
// levels from image 2, the limit's picture from 6.4 and a hold of 0.64
static kp_hud_binding_t T_Meter (void)
{
	kp_hud_binding_t	b;

	memset (&b, 0, sizeof(b));
	b.size = (int32_t)sizeof(b);
	b.stat = 15;
	b.mode = 17;
	b.source = KP_HUD_BIND_SOURCE_RECORD_FLOAT;
	b.index = 12;
	b.kind = KP_HUD_BIND_KIND_PICTURE;
	b.factor = 64;
	b.base = 2;
	b.levels = 64;
	b.limit = 6.4f;
	b.hold = 0.64f;
	return b;
}

// the meter's value on the wire
#define T_METER_TEXT	"15 17 1 12 2 1115684864 2 64 1087163597 1059313418"

// a number binding: stat 3 in movement type 0, the speed across the ground with factor 1
static kp_hud_binding_t T_Number (void)
{
	kp_hud_binding_t	b;

	memset (&b, 0, sizeof(b));
	b.size = (int32_t)sizeof(b);
	b.stat = 3;
	b.source = KP_HUD_BIND_SOURCE_SPEED;
	b.kind = KP_HUD_BIND_KIND_NUMBER;
	b.factor = 1;
	return b;
}

// a float's 32 bits
static uint32_t T_Bits (float f)
{
	uint32_t	bits;

	memcpy (&bits, &f, sizeof(bits));
	return bits;
}

// whether a and b hold the same record, every field; the floats by their bits, so -0 is not 0
static qboolean T_Same (const kp_hud_binding_t *a, const kp_hud_binding_t *b)
{
	return a->size == b->size && a->stat == b->stat && a->mode == b->mode && a->source == b->source
		&& a->index == b->index && a->kind == b->kind && T_Bits (a->factor) == T_Bits (b->factor) && a->base == b->base
		&& a->levels == b->levels && T_Bits (a->limit) == T_Bits (b->limit) && T_Bits (a->hold) == T_Bits (b->hold);
}

// the record HudStat_Parse leaves when it refuses a value: every field zero
static const kp_hud_binding_t	t_none;

// a heap copy of exactly len bytes of s, no zero after them (the caller frees it), so the sanitizer catches a read past
// the end
static char *T_Copy (const char *s, size_t len)
{
	char	*copy = malloc (len ? len : 1);

	TEST_ASSERT (copy != NULL);
	memcpy (copy, s, len);
	return copy;
}

// whether HudStat_Parse accepts the whole of s, read from a heap copy of its length
static qboolean T_Parse (const char *s, kp_hud_binding_t *b)
{
	size_t		len = strlen (s);
	char		*copy = T_Copy (s, len);
	qboolean	ok = HudStat_Parse (copy, len, T_IMAGES, b);

	free (copy);
	return ok;
}

// ---- the record and an empty value ----

// an empty value is not a binding: *b is zeroed
static void test_empty (void)
{
	kp_hud_binding_t	b;

	memset (&b, 0xff, sizeof(b));
	TEST_CHECK (!HudStat_Parse ("", 0, 10, &b));
	TEST_CHECK (T_Same (&b, &t_none));
}

// ---- the rules ----

// one field of a base binding set to v (an integer field cast to int32_t, a float field to float), and whether the
// rules hold then
typedef struct
{
	const char	*name;
	qboolean	number;		// the base is the number binding (NUMBER), else the meter (METER)
	size_t		offset;
	qboolean	is_float;
	double		v;
	qboolean	ok;
} rulerow_t;

#define R_INT(base, field, v, ok)	{ #field " " #v, base, offsetof (kp_hud_binding_t, field), false, v, ok }
#define R_FLT(base, field, v, ok)	{ #field " " #v, base, offsetof (kp_hud_binding_t, field), true, v, ok }
#define METER	false
#define NUMBER	true

static const rulerow_t	t_rules[] =
{
	R_INT (METER, stat, -1, false), R_INT (METER, stat, 0, true), R_INT (METER, stat, 31, true),
	R_INT (METER, stat, 32, false), R_INT (METER, stat, INT32_MAX, false), R_INT (METER, stat, INT32_MIN, false),
	R_INT (METER, mode, -1, false), R_INT (METER, mode, 0, true), R_INT (METER, mode, 255, true),
	R_INT (METER, mode, 256, false),
	// source 3 (SPEED) is refused here only because the meter's index is 12
	R_INT (METER, source, 0, false), R_INT (METER, source, 1, true), R_INT (METER, source, 2, true),
	R_INT (METER, source, 3, false), R_INT (METER, source, 4, false), R_INT (METER, source, -1, false),
	R_INT (METER, kind, 0, false), R_INT (METER, kind, 1, false), R_INT (METER, kind, 2, true),
	R_INT (METER, kind, 3, false),
	R_INT (METER, index, -1, false), R_INT (METER, index, 0, true), R_INT (METER, index, INT32_MAX, true),
	R_FLT (METER, factor, NAN, false), R_FLT (METER, factor, INFINITY, false), R_FLT (METER, factor, -INFINITY, false),
	R_FLT (METER, factor, 0, true), R_FLT (METER, factor, -FLT_MAX, true), R_FLT (METER, factor, FLT_MAX, true),
	R_INT (METER, base, INT32_MIN, false), R_INT (METER, base, 0, false), R_INT (METER, base, 1, true),
	R_INT (METER, base, 35, true), R_INT (METER, base, 36, false), R_INT (METER, base, INT32_MAX, false),
	R_INT (METER, levels, INT32_MIN, false), R_INT (METER, levels, 0, false), R_INT (METER, levels, 1, false),
	R_INT (METER, levels, 6, false), R_INT (METER, levels, 7, true),		// the limit 6.4 is not above the levels
	R_INT (METER, levels, 65, true), R_INT (METER, levels, 97, true), R_INT (METER, levels, 98, false),
	R_INT (METER, levels, INT32_MAX, false),
	R_FLT (METER, limit, NAN, false), R_FLT (METER, limit, INFINITY, false), R_FLT (METER, limit, -0.5, false),
	R_FLT (METER, limit, 0, true), R_FLT (METER, limit, 0.7, true), R_FLT (METER, limit, 64, true),
	R_FLT (METER, limit, 64.01, false),
	R_FLT (METER, hold, NAN, false), R_FLT (METER, hold, INFINITY, false), R_FLT (METER, hold, -0.25, false),
	R_FLT (METER, hold, 0, true), R_FLT (METER, hold, 0.64, true), R_FLT (METER, hold, 6.4, false),
	R_FLT (METER, hold, 1, false), R_FLT (METER, hold, 0.99, true),
	// a number: its base in 16 bits, and no levels, limit or hold
	R_INT (NUMBER, base, -32769, false), R_INT (NUMBER, base, -32768, true), R_INT (NUMBER, base, 32767, true),
	R_INT (NUMBER, base, 32768, false), R_INT (NUMBER, levels, 1, false), R_INT (NUMBER, levels, -1, false),
	R_FLT (NUMBER, limit, 1, false), R_FLT (NUMBER, limit, NAN, false), R_FLT (NUMBER, limit, -0.0, true),
	R_FLT (NUMBER, hold, 0.5, false), R_FLT (NUMBER, hold, -0.0, true),
	R_INT (NUMBER, index, 1, true), R_INT (NUMBER, index, 2, false), R_INT (NUMBER, index, -1, false),
	R_INT (NUMBER, source, 1, true), R_INT (NUMBER, source, 2, true), R_INT (NUMBER, index, INT32_MAX, false),
};

static void test_rule (void)
{
	int		i;

	for (i = 0; i < (int)(sizeof(t_rules) / sizeof(t_rules[0])); i++)
	{
		const rulerow_t	*row = &t_rules[i];
		kp_hud_binding_t	b = row->number ? T_Number () : T_Meter ();

		if (row->is_float)
		{
			float	f = (float)row->v;

			memcpy ((byte *)&b + row->offset, &f, sizeof(f));
		}
		else
		{
			int32_t	n = (int32_t)row->v;

			memcpy ((byte *)&b + row->offset, &n, sizeof(n));
		}
		TEST_CHECK (HudStat_BindingRule (&b, T_IMAGES) == row->ok);
		TEST_MSG ("row %d: %s %s", i, row->number ? "number" : "meter", row->name);
	}

	// the size of the level's image table: the top picture is base + levels (with the limit) and is below it
	{
		kp_hud_binding_t	b = T_Meter ();

		TEST_CHECK (HudStat_BindingRule (&b, 67));
		TEST_CHECK (!HudStat_BindingRule (&b, 66));
		TEST_CHECK (!HudStat_BindingRule (&b, 0) && !HudStat_BindingRule (&b, -1));
		b.limit = 0;
		b.hold = 0;
		TEST_CHECK (HudStat_BindingRule (&b, 66));
		TEST_CHECK (!HudStat_BindingRule (&b, 65));
		b.base = 32704;			// no limit: the top picture is base + levels - 1
		TEST_CHECK (HudStat_BindingRule (&b, 40000));		// 32767 is the top with no limit
		b.base = 32705;
		TEST_CHECK (!HudStat_BindingRule (&b, 40000));
	}

	// the top picture is also held to 32767, with or without the limit
	{
		kp_hud_binding_t	b = T_Meter ();

		b.base = 32703;
		TEST_CHECK (HudStat_BindingRule (&b, 40000));
		b.base = 32704;
		TEST_CHECK (!HudStat_BindingRule (&b, 40000));
	}

	// the size is not looked at
	{
		kp_hud_binding_t	b = T_Meter ();

		b.size = 0;
		TEST_CHECK (HudStat_BindingRule (&b, T_IMAGES));
	}
}

// ---- a picture's level ----

#define F_0       0x00000000u		// the words: 0
#define F_N0      0x80000000u		// -0
#define F_MIN     0x00000001u		// the least float above 0
#define F_1_64    0x3C800000u		// 1/64, and the float below it
#define F_1_64_B  0x3C7FFFFFu
#define F_1_1024  0x3A800000u		// 1/1024: times 4, below the limit 0.004
#define F_1_512   0x3B000000u		// 1/512: above it
#define F_25      0x3E800000u		// 0.25 and the float below
#define F_25_B    0x3E7FFFFFu
#define F_375     0x3EC00000u		// 0.375 and the float below
#define F_375_B   0x3EBFFFFFu
#define F_484     0x3EF80000u		// 0.484375 (31/64)
#define F_492     0x3EFC0000u		// 0.4921875 (63/128)
#define F_5       0x3F000000u		// 0.5 and the float below
#define F_5_B     0x3EFFFFFFu
#define F_625     0x3F200000u		// 0.625 and the float below
#define F_625_B   0x3F1FFFFFu
#define F_75      0x3F400000u		// 0.75 and the float below
#define F_75_B    0x3F3FFFFFu
#define F_95_B    0x3F733333u		// 0.95f, just below 0.95
#define F_95      0x3F733334u		// the float above it, the first at or above 0.95
#define F_1       0x3F800000u		// 1 and the float below
#define F_1_B     0x3F7FFFFFu
#define F_15      0x3FC00000u		// 1.5
#define F_2       0x40000000u		// 2
#define F_M5      0xBF000000u		// -0.5
#define F_INF     0x7F800000u		// infinity, its negative, not a number
#define F_MINF    0xFF800000u
#define F_NAN     0x7FC00000u

static float T_FloatOf (uint32_t bits)
{
	float	f;

	memcpy (&f, &bits, sizeof(f));
	return f;
}

// a picture binding of levels levels whose factor is levels too, so a word from 0 to 1 runs over them; the record
// word's bits, the level shown in the frame before (-1: none), and the level shown now. -1: no value, because the
// rules refuse the binding or the word is not a number
typedef struct
{
	uint32_t	word;
	int			last;
	int			stat, levels;
	float		limit, hold;
	int			base;
	int			level;
} levelrow_t;

static const levelrow_t	t_levels[] =
{
	// 4 levels, no limit: the word times 4 rounded down, held to 0 to 3
	{ F_0, -1, 15, 4, 0, 0, 100, 0 },
	{ F_N0, -1, 15, 4, 0, 0, 100, 0 },
	{ F_MIN, -1, 15, 4, 0, 0, 100, 0 },
	{ F_25_B, -1, 15, 4, 0, 0, 100, 0 },
	{ F_25, -1, 15, 4, 0, 0, 100, 1 },
	{ F_5_B, -1, 15, 4, 0, 0, 100, 1 },
	{ F_5, -1, 15, 4, 0, 0, 100, 2 },
	{ F_75, -1, 15, 4, 0, 0, 100, 3 },
	{ F_1, -1, 15, 4, 0, 0, 100, 3 },
	{ F_15, -1, 15, 4, 0, 0, 100, 3 },
	{ F_M5, -1, 15, 4, 0, 0, 100, 0 },
	{ F_INF, -1, 15, 4, 0, 0, 100, -1 },
	{ F_MINF, -1, 15, 4, 0, 0, 100, -1 },
	{ F_NAN, -1, 15, 4, 0, 0, 100, -1 },
	{ F_1_64_B, -1, 15, 64, 0, 0, 100, 0 },
	{ F_1_64, -1, 15, 64, 0, 0, 100, 1 },
	{ F_1_B, -1, 15, 64, 0, 0, 100, 63 },
	{ F_1, -1, 15, 1, 0, 0, 100, 0 },
	// the limit's picture (level levels) from the limit: 3 of 4, 4 of 4, 0.004 of 4
	{ F_75_B, -1, 15, 4, 3, 0, 100, 2 },
	{ F_75, -1, 15, 4, 3, 0, 100, 4 },
	{ F_1, -1, 15, 4, 3, 0, 100, 4 },
	{ F_2, -1, 15, 4, 3, 0, 100, 4 },
	{ F_1_B, -1, 15, 4, 4, 0, 100, 3 },
	{ F_1, -1, 15, 4, 4, 0, 100, 4 },
	{ F_1_1024, -1, 15, 4, 0.004f, 0, 100, 0 },
	{ F_1_512, -1, 15, 4, 0.004f, 0, 100, 4 },
	// 10 levels, the limit at 9.5: 0.95f times 10 is below 9.5 in double, and would round to 9.5 in float
	{ F_95_B, -1, 15, 10, 9.5f, 0.15f, 100, 9 },
	{ F_95, -1, 15, 10, 9.5f, 0.15f, 100, 10 },
	{ F_5, -1, 15, 10, 9.5f, 0.15f, 100, 5 },
	// a hold of 0.5 with 4 levels: a level below last only below last - 0.5; a higher level at once
	{ F_375, 2, 15, 4, 0, 0.5f, 100, 2 },
	{ F_375_B, 2, 15, 4, 0, 0.5f, 100, 1 },
	{ F_25, 2, 15, 4, 0, 0.5f, 100, 1 },
	{ F_0, 2, 15, 4, 0, 0.5f, 100, 0 },
	{ F_M5, 2, 15, 4, 0, 0.5f, 100, 0 },
	{ F_NAN, 2, 15, 4, 0, 0.5f, 100, -1 },
	{ F_625, 3, 15, 4, 0, 0.5f, 100, 3 },
	{ F_625_B, 3, 15, 4, 0, 0.5f, 100, 2 },
	{ F_1, 3, 15, 4, 0, 0.5f, 100, 3 },
	{ F_75, 1, 15, 4, 0, 0.5f, 100, 3 },
	{ F_5_B, -1, 15, 4, 0, 0.5f, 100, 1 },
	{ F_5_B, 2, 15, 4, 0, 0, 100, 1 },				// no hold
	{ F_5, 2, 15, 4, 0, 0, 100, 2 },
	{ F_492, 5, 15, 10, 0, 0.15f, 100, 5 },			// 4.921875 is not below 5 - 0.15f
	{ F_484, 5, 15, 10, 0, 0.15f, 100, 4 },			// 4.84375 is
	// the hold from the limit's picture: below 3 - 0.5; rising to it at once
	{ F_75_B, 4, 15, 4, 3, 0.5f, 100, 4 },
	{ F_625, 4, 15, 4, 3, 0.5f, 100, 4 },
	{ F_625_B, 4, 15, 4, 3, 0.5f, 100, 2 },
	{ F_75, 2, 15, 4, 3, 0.5f, 100, 4 },
	{ F_75, 3, 15, 4, 3, 0.5f, 100, 4 },
	// each number at both edges of its range, the word 0.5
	{ F_5, -1, 0, 4, 0, 0, 100, 2 },				// the stat: 0 to 31
	{ F_5, -1, 7, 4, 0, 0, 100, 2 },
	{ F_5, -1, 8, 4, 0, 0, 100, 2 },
	{ F_5, -1, 31, 4, 0, 0, 100, 2 },
	{ F_5, -1, 32, 4, 0, 0, 100, -1 },
	{ F_5, -1, 15, 0, 0, 0, 100, -1 },				// the levels: 1 or more
	{ F_5, -1, 15, 1, 0, 0, 100, 0 },
	{ F_5, -1, 15, 64, 0, 0, 100, 32 },
	{ F_5, -1, 15, 65, 0, 0, 100, 32 },
	{ F_5, -1, 15, 4, 4, 0, 100, 2 },				// the limit: 0 to levels
	{ F_5, -1, 15, 4, 4.004f, 0, 100, -1 },
	{ F_5, -1, 15, 4, 262.14f, 0, 100, -1 },
	{ F_5, -1, 15, 27, 0, 0.999f, 100, 13 },		// the hold: below 1
	{ F_5, -1, 15, 25, 0, 1, 100, -1 },
	{ F_5, -1, 15, 1, 0.1f, 0.099f, 100, 1 },		// and below the limit
	{ F_5, -1, 15, 1, 0.1f, 0.1f, 100, -1 },
	{ F_5, -1, 15, 4, 0, 262.14f, 100, -1 },
	{ F_5, -1, 15, 4, 0, 0, 0, -1 },				// level 0's image: 1 or more
	{ F_5, -1, 15, 4, 0, 0, -1, -1 },
	{ F_5, -1, 15, 4, 0, 0, INT32_MIN, -1 },
	{ F_5, -1, 15, 4, 0, 0, 1, 2 },
	{ F_5, -1, 15, 4, 0, 0, MAX_IMAGES - 4, 2 },	// the top picture below the images
	{ F_5, -1, 15, 4, 0, 0, MAX_IMAGES - 3, -1 },
	{ F_5, -1, 15, 4, 3, 0, MAX_IMAGES - 5, 2 },	// the limit's picture is the top one
	{ F_5, -1, 15, 4, 3, 0, MAX_IMAGES - 4, -1 },
	{ F_5, -1, 15, 1, 0, 0, INT32_MAX, -1 },		// far past the images: no sum overflows
	{ F_5, -1, 0, 0, 0, 0, 0, -1 },
	// the client scenes' meter: 64 levels from image 2, the limit 6.4f (0.1f times 64 exactly), the hold 0.64f
	{ 0x3DCCCCCDu, -1, 15, 64, 6.4f, 0.64f, 2, 64 },	// 0.1f: at the limit
	{ 0x3DCCCCCCu, -1, 15, 64, 6.4f, 0.64f, 2, 6 },		// the float below
	{ 0x3DCCCCCDu, 7, 15, 64, 6.4f, 0.64f, 2, 64 },		// rising to the limit's picture at once
	{ 0x3DCCCCCCu, 7, 15, 64, 6.4f, 0.64f, 2, 7 },		// 6.3999996 is not below 7 - 0.64f
	{ 0x3DC00000u, 64, 15, 64, 6.4f, 0.64f, 2, 64 },	// 6 is not below 6.4f - 0.64f
	{ 0x3DB851ECu, 64, 15, 64, 6.4f, 0.64f, 2, 64 },	// 0.09f: 5.7600002 is not below it either
	{ 0x3DB851EBu, 64, 15, 64, 6.4f, 0.64f, 2, 5 },		// the float below 0.09f: 5.7599998 is
	{ 0x3DB00000u, 6, 15, 64, 6.4f, 0.64f, 2, 6 },		// 5.5 is not below 6 - 0.64f
	{ 0x3DAB851Fu, 6, 15, 64, 6.4f, 0.64f, 2, 6 },		// 5.3600001 is not
	{ 0x3DAB851Eu, 6, 15, 64, 6.4f, 0.64f, 2, 5 },		// 5.3599997 is
};

static void test_levels (void)
{
	int		i, value, level;

	for (i = 0; i < (int)(sizeof(t_levels) / sizeof(t_levels[0])); i++)
	{
		const levelrow_t	*row = &t_levels[i];
		kp_hud_binding_t	b = T_Meter ();
		qboolean			ok;

		b.stat = row->stat;
		b.factor = (float)row->levels;
		b.base = row->base;
		b.levels = row->levels;
		b.limit = row->limit;
		b.hold = row->hold;
		value = level = -1;
		ok = HudStat_BindingRule (&b, MAX_IMAGES)
			&& HudStat_Value (&b, T_FloatOf (row->word), row->last, &value, &level);
		TEST_CASE_ ("row %d: word %08x, last %d", i, (unsigned)row->word, row->last);
		if (row->level < 0)
			TEST_CHECK (!ok);
		else
			TEST_CHECK_ (ok && level == row->level && value == row->base + row->level, "level %d, value %d (%d)",
				level, value, row->level);
	}
}

// ---- the value ----

// a binding's kind, its factor, base, levels, limit and hold, the number x and the level shown before, and the value
// and level (-1 for a number) it gives
typedef struct
{
	int		kind;
	float	factor;
	int		base, levels;
	float	limit, hold;
	float	x;
	int		last;
	int		value, level;
} valuerow_t;

#define N_(factor, base, x, value)	{ KP_HUD_BIND_KIND_NUMBER, factor, base, 0, 0, 0, x, -1, value, -1 }
#define P_(factor, base, levels, limit, hold, x, last, level)	\
	{ KP_HUD_BIND_KIND_PICTURE, factor, base, levels, limit, hold, x, last, (base) + (level), level }

static const valuerow_t	t_values[] =
{
	// a number: rounded to the nearest, halves away from 0, plus base, held to -32768 to 32767
	N_ (1, 0, 0, 0), N_ (1, 0, 0.5f, 1), N_ (1, 0, 1.5f, 2), N_ (1, 0, 2.5f, 3), N_ (1, 0, -0.5f, -1),
	N_ (1, 0, -1.5f, -2), N_ (1, 0, -2.5f, -3), N_ (1, 0, 0.49999997f, 0), N_ (1, 0, -0.49999997f, 0),
	N_ (1, 10, 2.5f, 13), N_ (1, -10, 2.5f, -7), N_ (0.5f, 0, 5, 3), N_ (-1, 0, 2, -2), N_ (0.25f, 100, 6, 102),
	N_ (1, 0, 32767, 32767), N_ (1, 0, 32768, 32767), N_ (1, 0, 1e9f, 32767), N_ (1, 0, -32768, -32768),
	N_ (1, 0, -32769, -32768), N_ (1, 0, -1e9f, -32768), N_ (1, 32767, 10, 32767), N_ (1, -32768, -10, -32768),
	N_ (1, 32767, -1e9f, -32768), N_ (1, -32768, 1e9f, 32767), N_ (FLT_MAX, 0, FLT_MAX, 32767),
	N_ (FLT_MAX, 0, -FLT_MAX, -32768), N_ (1, 0, 16777216, 32767), N_ (1e-3f, 0, 16777216, 16777),
	// a picture of 4 levels from image 100, p = x * 4, no limit, no hold: floor, held to 0 to 3
	P_ (4, 100, 4, 0, 0, 0, -1, 0), P_ (4, 100, 4, 0, 0, 0.24999999f, -1, 0), P_ (4, 100, 4, 0, 0, 0.25f, -1, 1),
	P_ (4, 100, 4, 0, 0, 0.5f, -1, 2), P_ (4, 100, 4, 0, 0, 0.75f, -1, 3), P_ (4, 100, 4, 0, 0, 1, -1, 3),
	P_ (4, 100, 4, 0, 0, 1.5f, -1, 3), P_ (4, 100, 4, 0, 0, -0.5f, -1, 0), P_ (4, 100, 4, 0, 0, 1e30f, -1, 3),
	P_ (4, 100, 4, 0, 0, -1e30f, -1, 0), P_ (4, 100, 1, 0, 0, 1, -1, 0), P_ (-4, 100, 4, 0, 0, -0.5f, -1, 2),
	// a limit of 3: p at or above it gives the limit's picture (level 4)
	P_ (4, 100, 4, 3, 0, 0.74999994f, -1, 2), P_ (4, 100, 4, 3, 0, 0.75f, -1, 4), P_ (4, 100, 4, 3, 0, 1, -1, 4),
	P_ (4, 100, 4, 3, 0, 1e30f, -1, 4), P_ (4, 100, 4, 4, 0, 0.99999994f, -1, 3), P_ (4, 100, 4, 4, 0, 1, -1, 4),
	P_ (4, 100, 4, 0.5f, 0, 0.125f, -1, 4), P_ (4, 100, 4, 0.5f, 0, 0.12499999f, -1, 0),
	// a hold of 0.5: a lower level than the last is taken only below last - 0.5 (p = x * 4), a higher one at once
	P_ (4, 100, 4, 0, 0.5f, 0.4f, 2, 2), P_ (4, 100, 4, 0, 0.5f, 0.375f, 2, 2),
	P_ (4, 100, 4, 0, 0.5f, 0.37499997f, 2, 1),
	P_ (4, 100, 4, 0, 0.5f, 0.625f, 3, 3), P_ (4, 100, 4, 0, 0.5f, 0.62499994f, 3, 2),
	P_ (4, 100, 4, 0, 0.5f, 0.75f, 1, 3), P_ (4, 100, 4, 0, 0.5f, 0.3f, 3, 1), P_ (4, 100, 4, 0, 0.5f, 0, 2, 0),
	P_ (4, 100, 4, 0, 0.5f, -1, 3, 0), P_ (4, 100, 4, 0, 0.5f, 0.5f, 2, 2), P_ (4, 100, 4, 0, 0, 0.4f, 2, 1),
	// the last level from the limit's picture: held to the limit less the hold
	P_ (4, 100, 4, 3, 0.5f, 0.7f, 4, 4), P_ (4, 100, 4, 3, 0.5f, 0.625f, 4, 4),
	P_ (4, 100, 4, 3, 0.5f, 0.62499994f, 4, 2),
	P_ (4, 100, 4, 3, 0.5f, 0.75f, 2, 4), P_ (4, 100, 4, 3, 0.5f, 0.75f, 3, 4),
	// a last level the binding cannot give (below 0, above its top) is no last level
	P_ (4, 100, 4, 0, 0.5f, 0.4f, -2, 1), P_ (4, 100, 4, 0, 0.5f, 0.4f, 4, 1), P_ (4, 100, 4, 0, 0.5f, 0.4f, 1000, 1),
	P_ (4, 100, 4, 0, 0.5f, 0.4f, INT32_MAX, 1), P_ (4, 100, 4, 3, 0.5f, 0.4f, 5, 1),
};

static void test_value (void)
{
	int		i, value, level;

	for (i = 0; i < (int)(sizeof(t_values) / sizeof(t_values[0])); i++)
	{
		const valuerow_t	*row = &t_values[i];
		kp_hud_binding_t	b = row->kind == KP_HUD_BIND_KIND_NUMBER ? T_Number () : T_Meter ();

		b.factor = row->factor;
		b.base = row->base;
		b.levels = row->levels;
		b.limit = row->limit;
		b.hold = row->hold;
		TEST_CHECK (HudStat_Value (&b, row->x, row->last, &value, &level));
		TEST_CHECK (value == row->value && level == row->level);
		TEST_MSG ("row %d: x %g last %d: value %d (%d), level %d (%d)", i, row->x, row->last, value, row->value, level,
			row->level);
	}

	// not a number, or infinite: no value
	{
		const float			bad[] = { NAN, INFINITY, -INFINITY };
		kp_hud_binding_t	b = T_Meter ();

		for (i = 0; i < 3; i++)
		{
			value = level = 99;
			TEST_CHECK (!HudStat_Value (&b, bad[i], -1, &value, &level) && value == 0 && level == -1);
		}
	}
}

// ---- the wire text ----

// the meter's text is the header's form, the longest is HUDSTAT_TEXT_LONGEST and no smaller room is enough
static void test_text (void)
{
	kp_hud_binding_t	b = T_Meter (), longest;
	char				text[HUDSTAT_TEXT_LONGEST + 1];
	uint32_t			bits = 0xFFFFFFFFu;
	size_t				size;

	TEST_CHECK (HudStat_Text (&b, text, sizeof(text)) && !strcmp (text, T_METER_TEXT));
	for (size = 1; size <= strlen (T_METER_TEXT); size++)
		TEST_CHECK (!HudStat_Text (&b, text, size) && text[0] == 0);
	TEST_CHECK (HudStat_Text (&b, text, strlen (T_METER_TEXT) + 1));
	TEST_CHECK (!HudStat_Text (&b, text, 0));

	longest.size = (int32_t)sizeof(longest);
	longest.stat = longest.mode = longest.source = longest.index = longest.kind = INT32_MIN;
	longest.base = longest.levels = INT32_MIN;
	memcpy (&longest.factor, &bits, sizeof(bits));
	memcpy (&longest.limit, &bits, sizeof(bits));
	memcpy (&longest.hold, &bits, sizeof(bits));
	TEST_CHECK (HudStat_Text (&longest, text, sizeof(text)) && strlen (text) == HUDSTAT_TEXT_LONGEST);
	for (size = 1; size < sizeof(text); size++)
		TEST_CHECK (!HudStat_Text (&longest, text, size));
}

// a record that obeys the rules, written and read again, is the same record: the meter, and records with each field at
// an extreme
static void test_round_trip (void)
{
	kp_hud_binding_t	rows[6], back;
	char				text[HUDSTAT_TEXT_LONGEST + 1];
	int					i;

	rows[0] = T_Meter ();
	rows[1] = T_Number ();
	rows[1].base = -32768;
	rows[1].factor = -FLT_MAX;
	rows[1].stat = 31;
	rows[1].mode = 255;
	rows[1].index = 1;
	rows[2] = T_Number ();
	rows[2].source = KP_HUD_BIND_SOURCE_RECORD_INT;
	rows[2].index = INT32_MAX;
	rows[2].base = 32767;
	rows[2].factor = FLT_MIN;
	rows[3] = T_Meter ();
	rows[3].base = 32703 - 1;
	rows[3].levels = 64;
	rows[3].limit = 64;
	rows[3].hold = 0.99f;
	rows[3].source = KP_HUD_BIND_SOURCE_RECORD_INT;
	rows[3].factor = FLT_MAX;
	rows[4] = T_Meter ();
	rows[4].stat = 0;
	rows[4].mode = 0;
	rows[4].limit = 0;
	rows[4].hold = 0;
	rows[4].levels = 1;
	rows[4].base = 1;
	rows[4].index = 0;
	rows[5] = T_Number ();
	rows[5].limit = -0.0f;
	rows[5].hold = -0.0f;
	for (i = 0; i < 6; i++)
	{
		TEST_CHECK (HudStat_BindingRule (&rows[i], 40000));
		TEST_CHECK (HudStat_Text (&rows[i], text, sizeof(text)));
		TEST_CHECK (HudStat_Parse (text, strlen (text), 40000, &back) && T_Same (&back, &rows[i]));
		TEST_MSG ("row %d: %s", i, text);
	}
	// the last record's limit and hold, -0, travel as their bits
	TEST_CHECK (strlen (text) > 21 && !strcmp (text + strlen (text) - 21, "2147483648 2147483648"));
}

// a value the reader refuses leaves *b zeroed; numbers after the tenth are accepted and ignored
static void test_parse (void)
{
	static const char	*const refused[] =
	{
		"",
		" ",
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418 ",		// a trailing space
		" 15 17 1 12 2 1115684864 2 64 1087163597 1059313418",		// a leading space
		"15  17 1 12 2 1115684864 2 64 1087163597 1059313418",		// a double space
		"15 17 1 12 2 1115684864 2 64 1087163597",					// nine numbers
		"15 17 1 12 2 1115684864 2 64 1087163597 ",
		"15\t17 1 12 2 1115684864 2 64 1087163597 1059313418",		// a tab
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418\n",
		"00000000015 17 1 12 2 1115684864 2 64 1087163597 1059313418",		// 11 digits
		"2147483648 17 1 12 2 1115684864 2 64 1087163597 1059313418",		// past a signed field
		"15 17 1 12 2 1115684864 2147483648 64 1087163597 1059313418",
		"15 17 1 12 2 -1 2 64 1087163597 1059313418",						// a minus in an unsigned field
		"15 17 1 12 2 1115684864 2 64 -1 1059313418",
		"15 17 1 12 2 1115684864 2 64 1087163597 -0",
		"15 17 1 12 2 4294967296 2 64 1087163597 1059313418",				// past an unsigned field
		"15 17 1 12 2 1115684864 2 64 1087163597 4294967296",
		"-2147483649 17 1 12 2 1115684864 2 64 1087163597 1059313418",
		"- 17 1 12 2 1115684864 2 64 1087163597 1059313418",				// a minus alone
		"15 17 1 12 2 1115684864 2 64 1087163597 -",
		"15 17 1 12 2 1115684864 2 - 1087163597 1059313418",
		"1a 17 1 12 2 1115684864 2 64 1087163597 1059313418",				// another byte
		"15 17 1 12 2 1115684864 2 6+ 1087163597 1059313418",
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418x",
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418 x",				// a bad trailing number
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418 4294967296",
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418 -2147483649",
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418  5",
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418 5 ",
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418 5-",
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418 00000000001",
		"32 17 1 12 2 1115684864 2 64 1087163597 1059313418",				// well formed, but breaks a rule
		"15 17 0 12 2 1115684864 2 64 1087163597 1059313418",
		"15 17 1 12 2 2143289344 2 64 1087163597 1059313418",				// a factor that is not a number
		"15 17 1 12 2 1115684864 2 64 1087163597 1065353216",				// a hold of 1
	};
	static const char	*const accepted[] =
	{
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418",
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418 5",
		"15 17 1 12 2 1115684864 2 64 1087163597 1059313418 -7 4294967295 -2147483648 0000000000",
		"0000000015 017 1 12 2 1115684864 2 64 1087163597 1059313418",
		"-0 0 1 0 2 0 1 1 0 0",
	};
	kp_hud_binding_t	b, meter = T_Meter ();
	int					i;

	for (i = 0; i < (int)(sizeof(refused) / sizeof(refused[0])); i++)
	{
		memset (&b, 0x55, sizeof(b));
		TEST_CHECK (!T_Parse (refused[i], &b));
		TEST_CHECK (T_Same (&b, &t_none));
		TEST_MSG ("refused %d: \"%s\"", i, refused[i]);
	}
	for (i = 0; i < (int)(sizeof(accepted) / sizeof(accepted[0])); i++)
	{
		memset (&b, 0x55, sizeof(b));
		TEST_CHECK (T_Parse (accepted[i], &b) && b.size == (int32_t)sizeof(b));
		TEST_MSG ("accepted %d: \"%s\"", i, accepted[i]);
	}
	TEST_CHECK (T_Parse (T_METER_TEXT " 5", &b) && T_Same (&b, &meter));

	// the level's image table decides: 67 images hold the meter's top picture, 66 do not
	{
		size_t	len = strlen (T_METER_TEXT);
		char	*copy = T_Copy (T_METER_TEXT " x", len + 2);

		TEST_CHECK (HudStat_Parse (copy, len, 67, &b) && T_Same (&b, &meter));
		TEST_CHECK (!HudStat_Parse (copy, len, 66, &b) && T_Same (&b, &t_none));
		TEST_CHECK (!HudStat_Parse (copy, len + 2, 67, &b));		// the length is the value's end
		// one byte short is another number, and so another hold
		TEST_CHECK (HudStat_Parse (copy, len - 1, 67, &b) && b.hold == T_FloatOf (105931341u));
		free (copy);
	}
}

// ---- the source's number ----

static void test_speed (void)
{
	const int	walk[3] = { 40, 0, 0 }, corner[3] = { 3, 4, 0 }, fall[3] = { 0, 0, 40 }, one[3] = { 1, 1, 0 };
	const int	zero[3] = { 0, 0, 0 }, fast[3] = { 16777216, 0, 0 }, slow[3] = { -16777216, 0, 0 };
	const int	over[3] = { 16777217, 0, 0 }, under[3] = { 0, -16777217, 0 }, up[3] = { 0, 0, 16777217 };
	const int	diagonal[3] = { 16777216, 16777216, 16777216 };
	float		x = -1;

	TEST_CHECK (HudStat_Speed (walk, 0, &x) && x == 5);
	TEST_CHECK (HudStat_Speed (walk, 1, &x) && x == 5);
	TEST_CHECK (HudStat_Speed (corner, 0, &x) && x == 0.625f);
	TEST_CHECK (HudStat_Speed (zero, 0, &x) && x == 0);
	TEST_CHECK (HudStat_Speed (zero, 1, &x) && x == 0);
	TEST_CHECK (HudStat_Speed (fall, 0, &x) && x == 0);			// across the ground: the third is not read
	TEST_CHECK (HudStat_Speed (fall, 1, &x) && x == 5);
	TEST_CHECK (HudStat_Speed (one, 0, &x) && x == 0.17677669529663688f);
	TEST_CHECK (HudStat_Speed (fast, 0, &x) && x == 2097152);
	TEST_CHECK (HudStat_Speed (slow, 1, &x) && x == 2097152);
	TEST_CHECK (!HudStat_Speed (over, 0, &x) && x == 0);
	TEST_CHECK (!HudStat_Speed (over, 1, &x) && x == 0);
	TEST_CHECK (!HudStat_Speed (under, 0, &x) && x == 0);
	TEST_CHECK (HudStat_Speed (up, 0, &x) && x == 0);			// past the limit, but not read
	TEST_CHECK (!HudStat_Speed (up, 1, &x) && x == 0);
	TEST_CHECK (HudStat_Speed (diagonal, 1, &x) && x == (float)(sqrt (3 * 16777216.0 * 16777216.0) / 8));
	x = -1;
	TEST_CHECK (!HudStat_Speed (walk, 2, &x) && x == 0);
	x = -1;
	TEST_CHECK (!HudStat_Speed (walk, -1, &x) && x == 0);
}

static int T_Word (float f)
{
	int		word;

	memcpy (&word, &f, sizeof(word));
	return word;
}

static void test_record_number (void)
{
	int					words[5] = { 0, 0, 0, 7, -7 };
	kp_hud_binding_t	b = T_Meter ();
	float				x = -1;

	words[0] = T_Word (1.5f);
	words[1] = T_Word (-2.25f);
	words[2] = T_Word (0);
	// a float word: any index below floats
	b.index = 0;
	TEST_CHECK (HudStat_RecordNumber (&b, words, 3, 2, &x) && x == 1.5f);
	b.index = 1;
	TEST_CHECK (HudStat_RecordNumber (&b, words, 3, 2, &x) && x == -2.25f);
	b.index = 2;
	TEST_CHECK (HudStat_RecordNumber (&b, words, 3, 2, &x) && x == 0);
	x = -1;
	b.index = 3;
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 2, &x) && x == 0);
	b.index = -1;
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 2, &x));
	b.index = 0;
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 0, 5, &x));
	words[0] = T_Word (NAN);
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 2, &x) && x == 0);
	words[0] = T_Word (INFINITY);
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 2, &x));
	words[0] = T_Word (-INFINITY);
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 2, &x));

	// an integer word: counted from the first integer, within 2^24
	b.source = KP_HUD_BIND_SOURCE_RECORD_INT;
	b.index = 0;
	TEST_CHECK (HudStat_RecordNumber (&b, words, 3, 2, &x) && x == 7);
	b.index = 1;
	TEST_CHECK (HudStat_RecordNumber (&b, words, 3, 2, &x) && x == -7);
	b.index = 2;
	x = -1;
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 2, &x) && x == 0);
	b.index = -1;
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 2, &x));
	b.index = 0;
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 0, &x));
	words[3] = 16777216;
	TEST_CHECK (HudStat_RecordNumber (&b, words, 3, 2, &x) && x == 16777216);
	words[3] = -16777216;
	TEST_CHECK (HudStat_RecordNumber (&b, words, 3, 2, &x) && x == -16777216);
	words[3] = 16777217;
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 2, &x) && x == 0);
	words[3] = -16777217;
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 2, &x));
	words[3] = INT32_MIN;
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 2, &x));
	words[3] = INT32_MAX;
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 2, &x));

	// the speed is not a record's
	b.source = KP_HUD_BIND_SOURCE_SPEED;
	b.index = 0;
	TEST_CHECK (!HudStat_RecordNumber (&b, words, 3, 2, &x));
}

TEST_LIST = {
	{ "empty", test_empty },
	{ "rule", test_rule },
	{ "levels", test_levels },
	{ "value", test_value },
	{ "text", test_text },
	{ "round_trip", test_round_trip },
	{ "parse", test_parse },
	{ "speed", test_speed },
	{ "record_number", test_record_number },
	{ NULL, NULL }
};
