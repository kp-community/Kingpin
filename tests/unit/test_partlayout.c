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
// unit tests of an entity's part layout as the engine keeps it (qcommon/partlayout.c, game/kp_part_layout.h): the rule
// both sides check a layout's groups by. The header is included alone: it compiles with nothing but game/q_shared.h.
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
#include <limits.h>
#include <math.h>
#include <stddef.h>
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

static qboolean One (const partgroup_t *g)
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
	TEST_CHECK (One (&g));
	g.parts = 0;
	TEST_CHECK (!One (&g));
	g.parts = 1u << PL_PART_BITS;
	TEST_CHECK (!One (&g));
	g.parts = PL_PART_ALL | 1u << PL_PART_BITS;
	TEST_CHECK (!One (&g));
	g.parts = 1u << 31;
	TEST_CHECK (!One (&g));
	for (bit = 0; bit < PL_PART_BITS; bit++)
	{
		g.parts = 1u << bit;
		TEST_CHECK_ (One (&g), "bit %d", bit);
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
	TEST_CHECK (One (&g));
	g.turn = 2;
	TEST_CHECK (!One (&g));
	g.turn = UINT_MAX;
	TEST_CHECK (!One (&g));
	Open (&g);
	g.frame_rule = PL_FRAME_FIXED;
	TEST_CHECK (One (&g));
	g.frame_rule = 2;
	TEST_CHECK (!One (&g));
	g.frame_rule = UINT_MAX;
	TEST_CHECK (!One (&g));
	Open (&g);
	g.frame = PL_MAX_FRAME;
	TEST_CHECK (One (&g));
	g.frame = PL_MAX_FRAME + 1;
	TEST_CHECK (!One (&g));			// with the entity's frame rule too
	g.frame_rule = PL_FRAME_FIXED;
	TEST_CHECK (!One (&g));
	g.frame = UINT_MAX;
	TEST_CHECK (!One (&g));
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
	return One (&g);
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
	TEST_CHECK (One (&g));
	g.yaw_min = nextafterf (30, INFINITY);
	TEST_CHECK (!One (&g));
	Open (&g);
	g.pitch_min = 10;
	g.pitch_max = -10;
	TEST_CHECK (!One (&g));
}

TEST_LIST = {
	{ "counts", test_counts },
	{ "masks", test_masks },
	{ "masks_shared", test_masks_shared },
	{ "unsigned", test_unsigned },
	{ "reals", test_reals },
	{ "clamps", test_clamps },
	{ NULL, NULL }
};
