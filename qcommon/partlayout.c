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
// partlayout.c: an entity's part layout, its rules and its text (partlayout.h, whose comments are its rules)

#include <math.h>
#include <stddef.h>
#include "partlayout.h"

#define	PL_WORD_TEXT	(PL_GROUP_TEXT / PL_GROUP_WORDS)	// hexadecimal digits a word

// where each word of a group's text lies in the record, in the text's order: the unsigned members are their values,
// the reals their binary32 bits
static const size_t pl_words[PL_GROUP_WORDS] =
{
	offsetof (partgroup_t, parts),
	offsetof (partgroup_t, turn),
	offsetof (partgroup_t, yaw_factor),
	offsetof (partgroup_t, pitch_factor),
	offsetof (partgroup_t, yaw_min),
	offsetof (partgroup_t, yaw_max),
	offsetof (partgroup_t, pitch_min),
	offsetof (partgroup_t, pitch_max),
	offsetof (partgroup_t, pivot),
	offsetof (partgroup_t, pivot) + sizeof(float),
	offsetof (partgroup_t, pivot) + 2 * sizeof(float),
	offsetof (partgroup_t, offset),
	offsetof (partgroup_t, offset) + sizeof(float),
	offsetof (partgroup_t, offset) + 2 * sizeof(float),
	offsetof (partgroup_t, frame_rule),
	offsetof (partgroup_t, frame)
};

_Static_assert (sizeof(unsigned) == sizeof(uint32_t) && sizeof(float) == sizeof(uint32_t),
	"each member of a group is one word of its text");
_Static_assert (sizeof(partgroup_t) == PL_GROUP_WORDS * sizeof(uint32_t), "a group's words are the whole record");

// a finite value from -bound to bound
static qboolean PL_Within (float v, float bound)
{
	return isfinite (v) && v >= -bound && v <= bound;
}

// a clamp: both ends within bound, the min not above the max
static qboolean PL_ClampValid (float min, float max, float bound)
{
	return PL_Within (min, bound) && PL_Within (max, bound) && min <= max;
}

// one group's values, its mask apart: the turn, the frame rule and the frame at or below their largest, the factors,
// clamps, pivot and offset finite and within their bounds
static qboolean PL_GroupValues (const partgroup_t *g)
{
	int		i;

	if (g->turn > PL_TURN_DIRECTION || g->frame_rule > PL_FRAME_FIXED || g->frame > PL_MAX_FRAME)
		return false;
	if (!PL_Within (g->yaw_factor, PL_MAX_FACTOR) || !PL_Within (g->pitch_factor, PL_MAX_FACTOR))
		return false;
	if (!PL_ClampValid (g->yaw_min, g->yaw_max, 180) || !PL_ClampValid (g->pitch_min, g->pitch_max, 90))
		return false;
	for (i = 0; i < 3; i++)
		if (!PL_Within (g->pivot[i], PL_MAX_LENGTH) || !PL_Within (g->offset[i], PL_MAX_LENGTH))
			return false;
	return true;
}

qboolean PL_GroupsValid (const partgroup_t *groups, int count)
{
	unsigned	held = 0;		// the parts the groups before have named
	int			i;

	if (count < 1 || count > PL_MAX_GROUPS)
		return false;
	for (i = 0; i < count; i++)
	{
		if (!groups[i].parts || (groups[i].parts & ~PL_PART_ALL) || (groups[i].parts & held))
			return false;
		if (!PL_GroupValues (&groups[i]))
			return false;
		held |= groups[i].parts;
	}
	return true;
}

// a word as its digits, the most significant first
static void PL_WriteWord (uint32_t word, char *out)
{
	static const char	digits[] = "0123456789abcdef";
	int					i;

	for (i = PL_WORD_TEXT - 1; i >= 0; i--, word >>= 4)
		out[i] = digits[word & 15];
}

int PL_LayoutText (const partgroup_t *groups, int count, char *text, size_t size)
{
	uint32_t	word;
	char		*out = text;
	int			i, w;

	if (count < 1 || (size_t)count * PL_GROUP_TEXT + 1 > size)
		return 0;
	for (i = 0; i < count; i++)
	{
		for (w = 0; w < PL_GROUP_WORDS; w++, out += PL_WORD_TEXT)
		{
			memcpy (&word, (const byte *)&groups[i] + pl_words[w], sizeof(word));
			PL_WriteWord (word, out);
		}
	}
	*out = 0;
	return (int)(out - text);
}

// the word of a group's text at in: false when one of its digits is not 0-9 or a-f
static qboolean PL_ReadWord (const char *in, uint32_t *word)
{
	uint32_t	w = 0;
	int			i;

	for (i = 0; i < PL_WORD_TEXT; i++)
	{
		if (in[i] >= '0' && in[i] <= '9')
			w = w << 4 | (uint32_t)(in[i] - '0');
		else if (in[i] >= 'a' && in[i] <= 'f')
			w = w << 4 | (uint32_t)(in[i] - 'a' + 10);
		else
			return false;
	}
	*word = w;
	return true;
}

int PL_ParseLayout (const char *text, size_t n, partgroup_t groups[PL_MAX_GROUPS])
{
	partgroup_t	parsed[PL_MAX_GROUPS];
	uint32_t	word;
	int			count, i, w;

	if (!n || n % PL_GROUP_TEXT || n > PL_TEXT_MAX)
		return 0;
	count = (int)(n / PL_GROUP_TEXT);
	for (i = 0; i < count; i++)
	{
		for (w = 0; w < PL_GROUP_WORDS; w++, text += PL_WORD_TEXT)
		{
			if (!PL_ReadWord (text, &word))
				return 0;
			memcpy ((byte *)&parsed[i] + pl_words[w], &word, sizeof(word));
		}
	}
	if (!PL_GroupsValid (parsed, count))
		return 0;
	memcpy (groups, parsed, (size_t)count * sizeof(parsed[0]));
	return count;
}
