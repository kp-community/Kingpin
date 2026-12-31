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
// unit tests of an entity's part layout as the engine keeps it (qcommon/partlayout.c, game/kp_entity.h): the rule
// both sides check a layout's groups by, and the layout's text in a KPNP table entry. The header is included alone: it
// compiles with nothing but the headers it includes itself.
//
// Partitions (function, partition, case):
//
//   PL_GroupsValid   count 1 and 10 (each group one part) taken; 0, -1 and 11 refused        counts
//                    a mask of 0, past the ten bits (bit 10, bit 31), every bit alone, the   masks
//                    model and attached bits, all ten in one group
//                    a part two groups name (next to each other and not)                     masks_shared
//                    turn and frame rule 0 and 1 taken, 2 and UINT_MAX refused; frame        unsigned
//                    65535 taken, 65536 refused whatever the frame rule
//                    each real at both ends of its range taken, just past either end, NaN    reals
//                    and both infinities refused
//                    a min equal to its max taken, above it refused (yaw and pitch)          clamps
//   PL_LayoutText    a known group: each word in order, eight lowercase digits, most         text_known
//                    significant first, reals as their bits (1, -0.0, the smallest denormal)
//   PL_LayoutText,   random valid layouts of 1 to 10 groups (fixed seed; -0.0, denormals     round_trip
//   PL_ParseLayout   and the ends of each range among the reals) come back bit for bit
//   PL_LayoutText    a buffer one byte short of the text and its 0, and of size 0: 0, no     text_short
//                    byte written; 10 groups: exactly PL_TEXT_MAX
//   PL_ParseLayout   lengths 0, 127, 129, 11 groups refused; only n bytes read               parse_lengths
//                    an uppercase digit, a space, a 0 byte, bytes next to the digits refused parse_bytes
//                    NaN and both infinities in each real's word refused                     parse_reals
//                    turn, frame rule and frame above their largest refused                  parse_unsigned
//                    a decoded rule broken: masks shared, empty, past the ten bits; a        parse_rules
//                    factor past its range; a min above its max
//                    a refused text leaves groups as they were                               (each refusal)
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "acutest.h"
#include "../../qcommon/partlayout.h"

// a group that takes every part, turns by the direction with factors 1 and open clamps, no pivot or offset, and draws
// the entity's frame
static void Open (partgroup_t *g)
{
	memset (g, 0, sizeof(*g));
	g->parts = PL_PART_ALL;
	g->turn = PL_TURN_DIRECTION;
	g->yaw_factor = g->pitch_factor = 1;
	g->yaw_min = -180;
	g->yaw_max = 180;
	g->pitch_min = -90;
	g->pitch_max = 90;
}

static qboolean ValidAlone (const partgroup_t *g)
{
	return PL_GroupsValid (g, 1);
}

static void test_counts (void)
{
	partgroup_t	groups[PL_MAX_GROUPS + 1];
	int			i;

	for (i = 0; i <= PL_MAX_GROUPS; i++)
	{
		Open (&groups[i]);
		groups[i].parts = 1u << (i % PL_PART_BITS);
	}
	TEST_CHECK (PL_GroupsValid (groups, 1));
	TEST_CHECK (PL_GroupsValid (groups, PL_MAX_GROUPS));
	TEST_CHECK (PL_MAX_GROUPS == 10);
	TEST_CHECK (!PL_GroupsValid (groups, 0));
	TEST_CHECK (!PL_GroupsValid (groups, -1));
	TEST_CHECK (!PL_GroupsValid (groups, PL_MAX_GROUPS + 1));
}

static void test_masks (void)
{
	partgroup_t	g;
	int			bit;

	Open (&g);
	TEST_CHECK (ValidAlone (&g));
	g.parts = 0;
	TEST_CHECK (!ValidAlone (&g));
	g.parts = 1u << PL_PART_BITS;
	TEST_CHECK (!ValidAlone (&g));
	g.parts = PL_PART_ALL | 1u << PL_PART_BITS;
	TEST_CHECK (!ValidAlone (&g));
	g.parts = 1u << 31;
	TEST_CHECK (!ValidAlone (&g));
	for (bit = 0; bit < PL_PART_BITS; bit++)
	{
		g.parts = 1u << bit;
		TEST_CHECK_ (ValidAlone (&g), "bit %d", bit);
	}
	TEST_CHECK (PL_PART_MODEL == 1u << 8 && PL_PART_ATTACHED == 1u << 9 && PL_PART_ALL == 0x3ffu);
}

static void test_masks_shared (void)
{
	partgroup_t	groups[3];
	int			i;

	for (i = 0; i < 3; i++)
		Open (&groups[i]);
	groups[0].parts = 0x003;
	groups[1].parts = 0x00c;
	groups[2].parts = PL_PART_MODEL | PL_PART_ATTACHED;
	TEST_CHECK (PL_GroupsValid (groups, 3));
	groups[1].parts = 0x006;		// part 1 again, in the next group
	TEST_CHECK (!PL_GroupsValid (groups, 3));
	groups[1].parts = 0x00c;
	groups[2].parts = PL_PART_MODEL | 0x001;	// part 0 again, two groups on
	TEST_CHECK (!PL_GroupsValid (groups, 3));
}

static void test_unsigned (void)
{
	partgroup_t	g;

	Open (&g);
	g.turn = PL_TURN_ENTITY;
	TEST_CHECK (ValidAlone (&g));
	g.turn = 2;
	TEST_CHECK (!ValidAlone (&g));
	g.turn = UINT_MAX;
	TEST_CHECK (!ValidAlone (&g));
	Open (&g);
	g.frame_rule = PL_FRAME_FIXED;
	TEST_CHECK (ValidAlone (&g));
	g.frame_rule = 2;
	TEST_CHECK (!ValidAlone (&g));
	g.frame_rule = UINT_MAX;
	TEST_CHECK (!ValidAlone (&g));
	Open (&g);
	g.frame = PL_MAX_FRAME;
	TEST_CHECK (ValidAlone (&g));
	g.frame = PL_MAX_FRAME + 1;
	TEST_CHECK (!ValidAlone (&g));			// with the entity's frame rule too
	g.frame_rule = PL_FRAME_FIXED;
	TEST_CHECK (!ValidAlone (&g));
	g.frame = UINT_MAX;
	TEST_CHECK (!ValidAlone (&g));
}

// each real of a group, where it lies in the record, and its range
static const struct
{
	const char	*name;
	size_t		offset;
	float		lo, hi;
} reals[] =
{
	{ "yaw_factor", offsetof (partgroup_t, yaw_factor), -PL_MAX_FACTOR, PL_MAX_FACTOR },
	{ "pitch_factor", offsetof (partgroup_t, pitch_factor), -PL_MAX_FACTOR, PL_MAX_FACTOR },
	{ "yaw_min", offsetof (partgroup_t, yaw_min), -180, 180 },
	{ "yaw_max", offsetof (partgroup_t, yaw_max), -180, 180 },
	{ "pitch_min", offsetof (partgroup_t, pitch_min), -90, 90 },
	{ "pitch_max", offsetof (partgroup_t, pitch_max), -90, 90 },
	{ "pivot x", offsetof (partgroup_t, pivot), -PL_MAX_LENGTH, PL_MAX_LENGTH },
	{ "pivot y", offsetof (partgroup_t, pivot) + sizeof(float), -PL_MAX_LENGTH, PL_MAX_LENGTH },
	{ "pivot z", offsetof (partgroup_t, pivot) + 2 * sizeof(float), -PL_MAX_LENGTH, PL_MAX_LENGTH },
	{ "offset x", offsetof (partgroup_t, offset), -PL_MAX_LENGTH, PL_MAX_LENGTH },
	{ "offset y", offsetof (partgroup_t, offset) + sizeof(float), -PL_MAX_LENGTH, PL_MAX_LENGTH },
	{ "offset z", offsetof (partgroup_t, offset) + 2 * sizeof(float), -PL_MAX_LENGTH, PL_MAX_LENGTH }
};

// whether the open group with the real number r set to v is taken
static qboolean RealTaken (size_t r, float v)
{
	partgroup_t	g;

	Open (&g);
	memcpy ((byte *)&g + reals[r].offset, &v, sizeof(v));
	return ValidAlone (&g);
}

// both ends taken (an open clamp's min at its max, or its max at its min, is a clamp of no width), one float past
// either refused, and NaN and the infinities refused
static void test_reals (void)
{
	size_t	r;

	for (r = 0; r < sizeof(reals) / sizeof(reals[0]); r++)
	{
		TEST_CASE (reals[r].name);
		TEST_CHECK (RealTaken (r, reals[r].lo) && RealTaken (r, reals[r].hi) && RealTaken (r, 0));
		TEST_CHECK (!RealTaken (r, nextafterf (reals[r].lo, -INFINITY)));
		TEST_CHECK (!RealTaken (r, nextafterf (reals[r].hi, INFINITY)));
		TEST_CHECK (!RealTaken (r, NAN) && !RealTaken (r, INFINITY) && !RealTaken (r, -INFINITY));
	}
}

static void test_clamps (void)
{
	partgroup_t	g;

	Open (&g);
	g.yaw_min = g.yaw_max = 30;
	g.pitch_min = g.pitch_max = -10;
	TEST_CHECK (ValidAlone (&g));
	g.yaw_min = nextafterf (30, INFINITY);
	TEST_CHECK (!ValidAlone (&g));
	Open (&g);
	g.pitch_min = 10;
	g.pitch_max = -10;
	TEST_CHECK (!ValidAlone (&g));
}

// ---- the text ----

#define	WORD_TEXT	(PL_GROUP_TEXT / PL_GROUP_WORDS)

// a float from its binary32 bits
static float Bits (uint32_t bits)
{
	float	v;

	memcpy (&v, &bits, sizeof(v));
	return v;
}

// whether count groups are the same bit for bit
static qboolean SameBits (const partgroup_t *a, const partgroup_t *b, int count)
{
	uint32_t	wa[PL_MAX_GROUPS * PL_GROUP_WORDS], wb[PL_MAX_GROUPS * PL_GROUP_WORDS];
	size_t		n = (size_t)count * sizeof(*a);

	memcpy (wa, a, n);
	memcpy (wb, b, n);
	return !memcmp (wa, wb, n);
}

static void test_text_known (void)
{
	static const char	want[PL_GROUP_TEXT + 1] =
		"00000301"	// parts 0, 8 and 9
		"00000001"	// turn by the direction
		"3f800000"	// yaw factor 1
		"bf000000"	// pitch factor -0.5
		"c3340000"	// yaw min -180
		"43340000"	// yaw max 180
		"80000000"	// pitch min -0.0
		"00000001"	// pitch max, the smallest denormal
		"45800000"	// pivot x 4096
		"c5800000"	// pivot y -4096
		"00000000"	// pivot z 0
		"41000000"	// offset x 8
		"00000000"	// offset y 0
		"c0800000"	// offset z -4
		"00000001"	// a fixed frame
		"0000fffe";	// frame 65534
	partgroup_t	g, back[PL_MAX_GROUPS];
	char		text[PL_GROUP_TEXT + 1];

	Open (&g);
	g.parts = PL_PART_ATTACHED | PL_PART_MODEL | 1;
	g.pitch_factor = -0.5f;
	g.pitch_min = Bits (0x80000000);
	g.pitch_max = Bits (0x00000001);
	VectorSet (g.pivot, 4096, -4096, 0);
	VectorSet (g.offset, 8, 0, -4);
	g.frame_rule = PL_FRAME_FIXED;
	g.frame = 65534;
	TEST_ASSERT (ValidAlone (&g));
	TEST_CHECK (PL_LayoutText (&g, 1, text, sizeof(text)) == PL_GROUP_TEXT);
	TEST_CHECK (!memcmp (text, want, sizeof(want)));
	TEST_MSG ("text %s", text);
	TEST_CHECK (PL_ParseLayout (want, PL_GROUP_TEXT, back) == 1);
	TEST_CHECK (SameBits (back, &g, 1));
}

static uint32_t	rng_state;

static uint32_t NextRandom (void)
{
	rng_state ^= rng_state << 13;
	rng_state ^= rng_state >> 17;
	rng_state ^= rng_state << 5;
	return rng_state;
}

// a real from -bound to bound, picked by its bits: one time in four an edge value (either zero, the smallest or
// largest denormal of either sign, either end of the range), else any bits that give a value in the range
static float RandomReal (float bound)
{
	static const uint32_t	tiny[] = { 0x00000000, 0x80000000, 0x00000001, 0x80000001, 0x007fffff, 0x807fffff };
	const float				edges[] = { Bits (tiny[0]), Bits (tiny[1]), Bits (tiny[2]), Bits (tiny[3]),
								Bits (tiny[4]), Bits (tiny[5]), -bound, bound };
	uint32_t				pick = NextRandom ();
	float					v;

	if (pick % 4 == 0)
		return edges[(pick >> 2) % (sizeof(edges) / sizeof(edges[0]))];
	do
		v = Bits (NextRandom ());
	while (!isfinite (v) || v < -bound || v > bound);
	return v;
}

// a clamp from -bound to bound, the min not above the max
static void RandomClamp (float *min, float *max, float bound)
{
	float	a = RandomReal (bound), b = RandomReal (bound);

	*min = a < b ? a : b;
	*max = a < b ? b : a;
}

// count valid groups that share the ten parts out at random, every other member random too
static void RandomLayout (partgroup_t *groups, int count)
{
	int		owner[PL_PART_BITS];
	int		i, j, t;

	for (i = 0; i < PL_PART_BITS; i++)
		owner[i] = i < count ? i : (int)(NextRandom () % (uint32_t)(count + 1)) - 1;	// -1: in no group
	for (i = PL_PART_BITS - 1; i > 0; i--)
	{
		j = (int)(NextRandom () % (uint32_t)(i + 1));
		t = owner[i];
		owner[i] = owner[j];
		owner[j] = t;
	}
	for (i = 0; i < count; i++)
	{
		memset (&groups[i], 0, sizeof(groups[i]));
		for (j = 0; j < PL_PART_BITS; j++)
			if (owner[j] == i)
				groups[i].parts |= 1u << j;
		groups[i].turn = NextRandom () % 2;
		groups[i].yaw_factor = RandomReal (PL_MAX_FACTOR);
		groups[i].pitch_factor = RandomReal (PL_MAX_FACTOR);
		RandomClamp (&groups[i].yaw_min, &groups[i].yaw_max, 180);
		RandomClamp (&groups[i].pitch_min, &groups[i].pitch_max, 90);
		for (j = 0; j < 3; j++)
		{
			groups[i].pivot[j] = RandomReal (PL_MAX_LENGTH);
			groups[i].offset[j] = RandomReal (PL_MAX_LENGTH);
		}
		groups[i].frame_rule = NextRandom () % 2;
		groups[i].frame = NextRandom () % (PL_MAX_FRAME + 1);
	}
}

// whether every byte of n is 0-9 or a-f
static qboolean LowerHex (const char *text, int n)
{
	int		i;

	for (i = 0; i < n; i++)
		if (!(text[i] >= '0' && text[i] <= '9') && !(text[i] >= 'a' && text[i] <= 'f'))
			return false;
	return true;
}

static void test_round_trip (void)
{
	partgroup_t	groups[PL_MAX_GROUPS], back[PL_MAX_GROUPS];
	char		text[PL_TEXT_MAX + 1];
	int			trial, count, n;

	rng_state = 0x5eed0001;
	for (trial = 0; trial < 2000; trial++)
	{
		count = 1 + trial % PL_MAX_GROUPS;
		RandomLayout (groups, count);
		TEST_ASSERT_ (PL_GroupsValid (groups, count), "trial %d", trial);
		n = PL_LayoutText (groups, count, text, sizeof(text));
		if (!TEST_CHECK_ (n == count * PL_GROUP_TEXT && !text[n] && LowerHex (text, n), "trial %d", trial))
			break;
		memset (back, 0xa5, sizeof(back));
		if (!TEST_CHECK_ (PL_ParseLayout (text, (size_t)n, back) == count, "trial %d", trial))
			break;
		if (!TEST_CHECK_ (SameBits (back, groups, count), "trial %d", trial))
			break;
	}
}

// count groups: group i holds part i alone and is otherwise open
static void Simple (partgroup_t *groups, int count)
{
	int		i;

	for (i = 0; i < count; i++)
	{
		Open (&groups[i]);
		groups[i].parts = 1u << i;
	}
}

static void test_text_short (void)
{
	partgroup_t	groups[PL_MAX_GROUPS];
	char		text[PL_TEXT_MAX + 2];
	int			count;
	size_t		i;

	Simple (groups, PL_MAX_GROUPS);
	for (count = 1; count <= PL_MAX_GROUPS; count++)
	{
		memset (text, '#', sizeof(text));
		TEST_CHECK_ (!PL_LayoutText (groups, count, text, (size_t)count * PL_GROUP_TEXT), "%d groups", count);
		for (i = 0; i < sizeof(text) && text[i] == '#'; i++)
			;
		TEST_CHECK_ (i == sizeof(text), "%d groups: byte %d written", count, (int)i);
	}
	TEST_CHECK (!PL_LayoutText (groups, 1, text, 0));
	TEST_CHECK (PL_LayoutText (groups, PL_MAX_GROUPS, text, PL_TEXT_MAX + 1) == PL_TEXT_MAX);
	TEST_CHECK (PL_TEXT_MAX == 1280 && !text[PL_TEXT_MAX] && text[PL_TEXT_MAX + 1] == '#');
}

// a layout's text, set aside to change a byte or a word of, and the groups the parser must leave alone
static char			parse_text[PL_TEXT_MAX + PL_GROUP_TEXT + 1];
static partgroup_t	parse_groups[PL_MAX_GROUPS];

// parse_text of count simple groups and its length
static int SimpleText (int count)
{
	partgroup_t	groups[PL_MAX_GROUPS];

	Simple (groups, count);
	return PL_LayoutText (groups, count, parse_text, sizeof(parse_text));
}

// PL_ParseLayout of n bytes of parse_text refused, groups untouched
static qboolean Refused (size_t n)
{
	partgroup_t	before[PL_MAX_GROUPS];

	memset (parse_groups, 0x5a, sizeof(parse_groups));
	memcpy (before, parse_groups, sizeof(before));
	return !PL_ParseLayout (parse_text, n, parse_groups) && SameBits (before, parse_groups, PL_MAX_GROUPS);
}

// group g's word w of parse_text set to word
static void SetWord (int g, int w, uint32_t word)
{
	char	*out = parse_text + g * PL_GROUP_TEXT + w * WORD_TEXT;
	int		i;

	for (i = WORD_TEXT - 1; i >= 0; i--, word >>= 4)
		out[i] = "0123456789abcdef"[word & 15];
}

static void test_parse_lengths (void)
{
	partgroup_t	groups[PL_MAX_GROUPS + 1];
	char		*exact;
	int			n;

	n = SimpleText (2);
	TEST_CHECK (PL_ParseLayout (parse_text, (size_t)n, parse_groups) == 2);
	TEST_CHECK (Refused (0));
	TEST_CHECK (Refused (PL_GROUP_TEXT - 1));
	TEST_CHECK (Refused (PL_GROUP_TEXT + 1));
	TEST_CHECK (PL_ParseLayout (parse_text, PL_GROUP_TEXT, parse_groups) == 1);	// the first n bytes only

	// eleven groups' text, each group valid alone
	Simple (groups, PL_MAX_GROUPS);
	groups[PL_MAX_GROUPS] = groups[0];
	TEST_ASSERT (PL_LayoutText (groups, PL_MAX_GROUPS, parse_text, sizeof(parse_text)) == PL_TEXT_MAX);
	TEST_ASSERT (PL_LayoutText (groups + PL_MAX_GROUPS, 1, parse_text + PL_TEXT_MAX, PL_GROUP_TEXT + 1)
		== PL_GROUP_TEXT);
	TEST_CHECK (PL_ParseLayout (parse_text, PL_TEXT_MAX, parse_groups) == PL_MAX_GROUPS);
	TEST_CHECK (Refused (PL_TEXT_MAX + PL_GROUP_TEXT));

	// a text with no 0 after it, in a block of its own size
	n = SimpleText (1);
	exact = malloc ((size_t)n);
	TEST_ASSERT (exact != NULL);
	memcpy (exact, parse_text, (size_t)n);
	TEST_CHECK (PL_ParseLayout (exact, (size_t)n, parse_groups) == 1);
	free (exact);
}

static void test_parse_bytes (void)
{
	const char	bad[] = { 'A', 'F', ' ', 0, 'g', '/', ':', '`', 'x', '-', (char)0xe1 };
	size_t		b;
	int			n;

	for (b = 0; b < sizeof(bad); b++)
	{
		n = SimpleText (2);
		SetWord (1, 15, 0xa);		// the second group's frame, its last digit 'a'
		TEST_ASSERT (PL_ParseLayout (parse_text, (size_t)n, parse_groups) == 2);
		parse_text[n - 1] = bad[b];
		TEST_CHECK_ (Refused ((size_t)n), "byte 0x%02x last", (unsigned char)bad[b]);
		SimpleText (2);
		parse_text[3] = bad[b];			// a '0' of the first group's parts
		TEST_CHECK_ (Refused ((size_t)n), "byte 0x%02x fourth", (unsigned char)bad[b]);
	}
}

static void test_parse_reals (void)
{
	const uint32_t	bad[] = { 0x7fc00000, 0xffc00000, 0x7f800001, 0x7fffffff, 0x7f800000, 0xff800000 };
	size_t			b;
	int				w, n;

	for (w = 2; w < 14; w++)
	{
		for (b = 0; b < sizeof(bad) / sizeof(bad[0]); b++)
		{
			n = SimpleText (2);
			SetWord (1, w, bad[b]);
			TEST_CHECK_ (Refused ((size_t)n), "word %d, %08x", w, (unsigned)bad[b]);
		}
	}
}

static void test_parse_unsigned (void)
{
	const struct
	{
		int			w;
		uint32_t	good, bad;
	} cases[] =
	{
		{ 1, PL_TURN_DIRECTION, 2 }, { 1, PL_TURN_ENTITY, 0xffffffff },
		{ 14, PL_FRAME_FIXED, 2 }, { 14, PL_FRAME_ENTITY, 0xffffffff },
		{ 15, PL_MAX_FRAME, PL_MAX_FRAME + 1 }, { 15, 0, 0xffffffff }
	};
	size_t	c;
	int		n;

	for (c = 0; c < sizeof(cases) / sizeof(cases[0]); c++)
	{
		n = SimpleText (2);
		SetWord (1, cases[c].w, cases[c].good);
		TEST_CHECK_ (PL_ParseLayout (parse_text, (size_t)n, parse_groups) == 2, "word %d, %u", cases[c].w,
			(unsigned)cases[c].good);
		SetWord (1, cases[c].w, cases[c].bad);
		TEST_CHECK_ (Refused ((size_t)n), "word %d, %u", cases[c].w, (unsigned)cases[c].bad);
	}
}

static void test_parse_rules (void)
{
	int		n;

	n = SimpleText (2);
	SetWord (1, 0, 0x3);			// part 0 in both groups
	TEST_CHECK (Refused ((size_t)n));
	SetWord (1, 0, 0);
	TEST_CHECK (Refused ((size_t)n));
	SetWord (1, 0, 1u << PL_PART_BITS);
	TEST_CHECK (Refused ((size_t)n));
	SetWord (1, 0, PL_PART_ATTACHED);
	TEST_CHECK (PL_ParseLayout (parse_text, (size_t)n, parse_groups) == 2);

	SimpleText (2);
	SetWord (1, 2, 0x41880000);		// a yaw factor of 17
	TEST_CHECK (Refused ((size_t)n));
	SimpleText (2);
	SetWord (1, 4, 0x41200000);		// a yaw min of 10, its max 0
	SetWord (1, 5, 0x00000000);
	TEST_CHECK (Refused ((size_t)n));
	SetWord (1, 5, 0x41200000);		// a max of 10 too
	TEST_CHECK (PL_ParseLayout (parse_text, (size_t)n, parse_groups) == 2);
}

TEST_LIST = {
	{ "counts", test_counts },
	{ "masks", test_masks },
	{ "masks_shared", test_masks_shared },
	{ "unsigned", test_unsigned },
	{ "reals", test_reals },
	{ "clamps", test_clamps },
	{ "text_known", test_text_known },
	{ "round_trip", test_round_trip },
	{ "text_short", test_text_short },
	{ "parse_lengths", test_parse_lengths },
	{ "parse_bytes", test_parse_bytes },
	{ "parse_reals", test_parse_reals },
	{ "parse_unsigned", test_parse_unsigned },
	{ "parse_rules", test_parse_rules },
	{ NULL, NULL }
};
