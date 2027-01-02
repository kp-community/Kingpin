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
// hudstat.c: a stat binding's rules, value and wire text (qcommon/hudstat.h)

#include <inttypes.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

#include "../game/q_shared.h"
#include "hudstat.h"

// the record's fields after size, in the wire value's order. A float field travels as its 32 bits, unsigned
static const struct
{
	size_t		offset;
	qboolean	is_float;
} hudstat_fields[] =
{
	{offsetof (kp_hud_binding_t, stat), false},
	{offsetof (kp_hud_binding_t, mode), false},
	{offsetof (kp_hud_binding_t, source), false},
	{offsetof (kp_hud_binding_t, index), false},
	{offsetof (kp_hud_binding_t, kind), false},
	{offsetof (kp_hud_binding_t, factor), true},
	{offsetof (kp_hud_binding_t, base), false},
	{offsetof (kp_hud_binding_t, levels), false},
	{offsetof (kp_hud_binding_t, limit), true},
	{offsetof (kp_hud_binding_t, hold), true},
};

// the numbers in a value: one for each field of the record after size
#define HUDSTAT_NUMBERS		((int)(sizeof(hudstat_fields) / sizeof(hudstat_fields[0])))
// the most digits a number has: 4294967295 has ten
#define HUDSTAT_MAX_DIGITS	10

_Static_assert (sizeof(kp_hud_binding_t) == sizeof(int32_t) * (1 + HUDSTAT_NUMBERS),
	"each field after size has its number in the wire value");
_Static_assert (HUDSTAT_TEXT_LONGEST <= KP_HUD_BINDING_TEXT, "the longest value fits a table entry");

// whether b obeys the rules of a NUMBER binding: its base in a stat's range, and no levels, limit or hold
static qboolean HudStat_NumberRule (const kp_hud_binding_t *b)
{
	return b->base >= INT16_MIN && b->base <= INT16_MAX && b->levels == 0 && b->limit == 0 && b->hold == 0;
}

// whether b obeys the rules of a PICTURE binding; images is the size of the level's image table
static qboolean HudStat_PictureRule (const kp_hud_binding_t *b, int images)
{
	int64_t	top = (int64_t)b->base + b->levels - 1;

	if (b->levels < 1 || b->base < 1)
		return false;
	if (b->limit > 0)
		top++;
	if (top > INT16_MAX || top >= images)
		return false;
	if (!isfinite (b->limit) || b->limit < 0 || b->limit > b->levels)
		return false;
	if (!isfinite (b->hold) || b->hold < 0 || b->hold >= 1)
		return false;
	return b->limit <= 0 || b->hold < b->limit;
}

qboolean HudStat_BindingRule (const kp_hud_binding_t *b, int images)
{
	if (b->stat < 0 || b->stat >= KP_HUD_STATS || b->mode < 0 || b->mode > 255)
		return false;
	if (b->source < KP_HUD_BIND_SOURCE_RECORD_FLOAT || b->source > KP_HUD_BIND_SOURCE_SPEED)
		return false;
	if (b->kind != KP_HUD_BIND_KIND_NUMBER && b->kind != KP_HUD_BIND_KIND_PICTURE)
		return false;
	if (b->index < 0 || (b->source == KP_HUD_BIND_SOURCE_SPEED && b->index > 1))
		return false;
	if (!isfinite (b->factor))
		return false;
	return b->kind == KP_HUD_BIND_KIND_NUMBER ? HudStat_NumberRule (b) : HudStat_PictureRule (b, images);
}

// ---- the wire text ----

qboolean HudStat_Text (const kp_hud_binding_t *b, char *text, size_t size)
{
	size_t	used = 0;
	int		i, wrote;

	for (i = 0; i < HUDSTAT_NUMBERS; i++)
	{
		uint32_t	word;

		memcpy (&word, (const byte *)b + hudstat_fields[i].offset, sizeof(word));
		if (hudstat_fields[i].is_float)
			wrote = snprintf (text + used, size - used, "%s%" PRIu32, i ? " " : "", word);
		else
			wrote = snprintf (text + used, size - used, "%s%" PRId32, i ? " " : "", (int32_t)word);
		if (wrote < 0 || (size_t)wrote >= size - used)
		{
			if (size > 0)
				text[0] = 0;
			return false;
		}
		used += (size_t)wrote;
	}
	return true;
}

// reads the number at text[*at]: an optional minus and one to ten digits, up to a space or the value's end. *v gets
// its value and *negative whether it had a minus ("-0" has one); *at moves past it
static qboolean HudStat_ReadNumber (const char *text, size_t length, size_t *at, int64_t *v, qboolean *negative)
{
	size_t		i = *at;
	int			digits = 0;
	int64_t		n = 0;

	*negative = false;

	if (i < length && text[i] == '-')
	{
		*negative = true;
		i++;
	}
	while (i < length && text[i] >= '0' && text[i] <= '9')
	{
		digits++;
		if (digits > HUDSTAT_MAX_DIGITS)
			return false;
		n = n * 10 + (text[i] - '0');
		i++;
	}
	if (digits == 0 || (i < length && text[i] != ' '))
		return false;
	*at = i;
	*v = *negative ? -n : n;
	return true;
}

// steps over one space at text[*at]; false when there is none
static qboolean HudStat_ReadSpace (const char *text, size_t length, size_t *at)
{
	if (*at >= length || text[*at] != ' ')
		return false;
	(*at)++;
	return true;
}

// reads the value's numbers into b's fields; false when it is not well formed
static qboolean HudStat_ReadFields (const char *text, size_t length, kp_hud_binding_t *b)
{
	int64_t		v;
	qboolean	negative;
	size_t		at = 0;
	int			i;

	for (i = 0; i < HUDSTAT_NUMBERS; i++)
	{
		uint32_t	word;

		if (i > 0 && !HudStat_ReadSpace (text, length, &at))
			return false;
		if (!HudStat_ReadNumber (text, length, &at, &v, &negative))
			return false;
		if (hudstat_fields[i].is_float ? (negative || v > UINT32_MAX) : (v < INT32_MIN || v > INT32_MAX))
			return false;
		word = (uint32_t)v;
		memcpy ((byte *)b + hudstat_fields[i].offset, &word, sizeof(word));
	}
	while (at < length)					// numbers a later version added are ignored
	{
		if (!HudStat_ReadSpace (text, length, &at) || !HudStat_ReadNumber (text, length, &at, &v, &negative)
			|| v < INT32_MIN || v > UINT32_MAX)
			return false;
	}
	return true;
}

qboolean HudStat_Parse (const char *text, size_t length, int images, kp_hud_binding_t *b)
{
	memset (b, 0, sizeof(*b));
	if (!HudStat_ReadFields (text, length, b) || !HudStat_BindingRule (b, images))
	{
		memset (b, 0, sizeof(*b));
		return false;
	}
	b->size = (int32_t)sizeof(*b);
	return true;
}

// ---- the source's number ----

qboolean HudStat_RecordNumber (const kp_hud_binding_t *b, const int *words, int floats, int ints, float *x)
{
	float	f;

	*x = 0;
	if (b->index < 0)
		return false;
	if (b->source == KP_HUD_BIND_SOURCE_RECORD_FLOAT && b->index < floats)
	{
		memcpy (&f, &words[b->index], sizeof(f));
		if (!isfinite (f))
			return false;
		*x = f;
		return true;
	}
	if (b->source == KP_HUD_BIND_SOURCE_RECORD_INT && b->index < ints)
	{
		int	word = words[floats + b->index];

		if (word < -HUDSTAT_SOURCE_LIMIT || word > HUDSTAT_SOURCE_LIMIT)
			return false;
		*x = (float)word;
		return true;
	}
	return false;
}

qboolean HudStat_Speed (const int velocity[3], int index, float *x)
{
	double	square = 0;
	int		i, components;

	*x = 0;
	if (index != 0 && index != 1)
		return false;
	components = 2 + index;		// index 0 reads two components, index 1 all three
	for (i = 0; i < components; i++)
	{
		if (velocity[i] < -HUDSTAT_SOURCE_LIMIT || velocity[i] > HUDSTAT_SOURCE_LIMIT)
			return false;
		square += (double)velocity[i] * velocity[i];
	}
	*x = (float)(sqrt (square) / 8);
	return true;
}

// ---- the stat's value ----

// the level a picture binding shows for p. A lower level than last, the level shown before, is taken only when p is
// more than hold below last's lower edge. A last level the binding cannot give counts as none
static int HudStat_Level (const kp_hud_binding_t *b, double p, int last)
{
	int		top = b->limit > 0 ? b->levels : b->levels - 1;
	int		level;
	double	edge;

	if (b->limit > 0 && p >= b->limit)
		level = b->levels;
	else
		level = p < 0 ? 0 : p > b->levels - 1 ? b->levels - 1 : (int)floor (p);
	if (last < 0 || last > top || level >= last)
		return level;
	edge = last == b->levels ? b->limit : last;
	return p < edge - b->hold ? level : last;
}

qboolean HudStat_Value (const kp_hud_binding_t *b, float x, int last, int *value, int *level)
{
	double	p, v;

	*value = 0;
	*level = -1;
	if (!isfinite (x))
		return false;
	p = (double)x * b->factor;
	if (b->kind == KP_HUD_BIND_KIND_NUMBER)
	{
		v = round (p) + b->base;
		if (v < INT16_MIN)
			v = INT16_MIN;
		if (v > INT16_MAX)
			v = INT16_MAX;
		*value = (int)v;
		return true;
	}
	*level = HudStat_Level (b, p, last);
	*value = b->base + *level;
	return true;
}
