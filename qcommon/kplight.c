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
// kplight.c: a light's rule, its wire text and the text a game library or a map writes it in (kplight.h, whose
// comments are their contracts)

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "kplight.h"

#define	KL_MAX_INTENSITY	16.0f		// intensity from 0 to this

_Static_assert (sizeof(unsigned) == sizeof(uint32_t) && sizeof(float) == sizeof(uint32_t),
	"each member of a light is one word of its text");

#define	KL_WORD_AT(member, index)	(offsetof (kplight_t, member) + (index) * sizeof(uint32_t))

// where each word of a light's wire text lies in kplight_t, in the text's order. The word count before them and the
// cookie's length after them are not members. A word is a member's 32 bits: an unsigned's value, a float's bits
static const size_t kl_words[] =
{
	KL_WORD_AT (kind, 0), KL_WORD_AT (flags, 0), KL_WORD_AT (color, 0), KL_WORD_AT (color, 1), KL_WORD_AT (color, 2),
	KL_WORD_AT (range, 0), KL_WORD_AT (cone, 0), KL_WORD_AT (cone_inner, 0), KL_WORD_AT (nearclip, 0),
	KL_WORD_AT (beam, 0), KL_WORD_AT (style, 0), KL_WORD_AT (attach, 0), KL_WORD_AT (part, 0), KL_WORD_AT (offset, 0),
	KL_WORD_AT (offset, 1), KL_WORD_AT (offset, 2), KL_WORD_AT (aim, 0), KL_WORD_AT (angles, 0),
	KL_WORD_AT (angles, 1), KL_WORD_AT (angles, 2), KL_WORD_AT (view_offset, 0), KL_WORD_AT (view_offset, 1),
	KL_WORD_AT (view_offset, 2), KL_WORD_AT (converge, 0), KL_WORD_AT (converge, 1), KL_WORD_AT (flare, 0),
	KL_WORD_AT (flare_size, 0), KL_WORD_AT (flare_offset, 0), KL_WORD_AT (flare_offset, 1),
	KL_WORD_AT (flare_offset, 2)
};
_Static_assert (sizeof(kl_words) / sizeof(kl_words[0]) == KL_WORDS - 2,
	"a light's words are its word count, its members and its cookie's length");

/*
==============================================================================

THE RULE

==============================================================================
*/

// whether v is a number from low to high
static qboolean KL_Within (float v, float low, float high)
{
	return isfinite (v) && v >= low && v <= high;
}

static qboolean KL_Within3 (const vec3_t v, float low, float high)
{
	return KL_Within (v[0], low, high) && KL_Within (v[1], low, high) && KL_Within (v[2], low, high);
}

// the key whose value breaks a rule of how the light looks, or NULL
static const char *KL_BadLook (const kplight_t *light)
{
	if (light->kind != KL_KIND_POINT && light->kind != KL_KIND_SPOT)
		return "kind";
	if (light->flags & ~KL_FLAGS)
		return "shadows";
	if (!KL_Within3 (light->color, 0, KL_MAX_COLOR))
		return "color";
	if (!KL_Within (light->range, 1, KL_MAX_RANGE))
		return "range";
	if (!KL_Within (light->cone, 1, KL_MAX_CONE))
		return "cone";
	if (!KL_Within (light->cone_inner, 0, light->cone))
		return "cone_inner";
	if (!KL_Within (light->nearclip, 0, light->range))
		return "nearclip";
	if (!KL_Within (light->beam, 0, KL_MAX_BEAM))
		return "beam";
	if (light->style > KL_MAX_STYLE)
		return "style";
	if (!KL_Within (light->flare, 0, KL_MAX_FLARE))
		return "flare";
	if (!KL_Within (light->flare_size, 1, KL_MAX_FLARE_SIZE))
		return "flare_size";
	if (!KL_Within3 (light->flare_offset, -KL_MAX_LENGTH, KL_MAX_LENGTH))
		return "flare_offset";
	return NULL;
}

// the key whose value breaks a rule of where the light is and where it points, or NULL; a map's light is fixed in the
// world, so it has no other frame, aim or view
static const char *KL_BadPlace (const kplight_t *light, qboolean world)
{
	if (world ? light->attach != KL_ATTACH_WORLD : light->attach > KL_ATTACH_PART)
		return "attach";
	if (light->part > KL_MAX_PART)
		return "attach";
	if (!KL_Within3 (light->offset, world ? -KL_MAX_ORIGIN : -KL_MAX_LENGTH, world ? KL_MAX_ORIGIN : KL_MAX_LENGTH))
		return world ? "origin" : "offset";
	if (light->aim > KL_AIM_CONVERGE || (world && light->aim != KL_AIM_ATTACH))
		return "aim";
	if (!KL_Within (light->converge[0], 1, KL_MAX_RANGE) || !KL_Within (light->converge[1], light->converge[0],
		KL_MAX_RANGE))
		return "converge";
	if (!KL_Within3 (light->angles, -KL_MAX_ANGLE, KL_MAX_ANGLE))
		return "angles";
	if (!KL_Within3 (light->view_offset, -KL_MAX_LENGTH, KL_MAX_LENGTH) || (world && (light->flags & KL_VIEW)))
		return "view_offset";
	return NULL;
}

// whether a cookie's name breaks its rule (game/kp_entity.h), which keeps the name inside the game folder whatever a
// server sends
static qboolean KL_BadCookie (const char *cookie)
{
	const char	*end = memchr (cookie, 0, MAX_QPATH);
	const char	*c;

	if (!end || cookie[0] == '/' || strstr (cookie, "..") || strpbrk (cookie, ":\\"))
		return true;
	for (c = cookie; c < end; c++)
		if ((unsigned char)*c < ' ' || (unsigned char)*c > '~')
			return true;
	return false;
}

qboolean KL_Valid (const kplight_t *light, qboolean world, const char **bad)
{
	const char	*broken = KL_BadLook (light);

	if (!broken)
		broken = KL_BadPlace (light, world);
	if (!broken && KL_BadCookie (light->cookie))
		broken = "cookie";
	if (bad)
		*bad = broken;
	return !broken;
}

/*
==============================================================================

THE WIRE TEXT

==============================================================================
*/

static const char	kl_digits[] = "0123456789abcdef";

// a word as its digits, the most significant first
static void KL_WriteWord (uint32_t word, char *out)
{
	int		i;

	for (i = KL_WORD_DIGITS - 1; i >= 0; i--, word >>= 4)
		out[i] = kl_digits[word & 15];
}

// a digit's value, or -1 for a character that is not 0-9 or a-f
static int KL_Digit (char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	return -1;
}

// the word at in: false when one of its digits is not 0-9 or a-f
static qboolean KL_ReadWord (const char *in, uint32_t *word)
{
	uint32_t	w = 0;
	int			i, digit;

	for (i = 0; i < KL_WORD_DIGITS; i++)
	{
		digit = KL_Digit (in[i]);
		if (digit < 0)
			return false;
		w = w << 4 | (uint32_t)digit;
	}
	*word = w;
	return true;
}

// one light's text at out: its words, then the length bytes of its cookie as two digits each
static void KL_WriteLight (const kplight_t *light, int length, char *out)
{
	uint32_t	word;
	int			w;

	KL_WriteWord (KL_WORDS, out);
	for (w = 1; w < KL_WORDS - 1; w++)
	{
		memcpy (&word, (const byte *)light + kl_words[w - 1], sizeof(word));
		KL_WriteWord (word, out + w * KL_WORD_DIGITS);
	}
	KL_WriteWord ((uint32_t)length, out + (KL_WORDS - 1) * KL_WORD_DIGITS);
	out += KL_TEXT_MIN;
	for (w = 0; w < length; w++, out += 2)
	{
		out[0] = kl_digits[(byte)light->cookie[w] >> 4];
		out[1] = kl_digits[(byte)light->cookie[w] & 15];
	}
}

int KL_Text (const kplight_t *lights, int count, char *text, size_t size)
{
	const char	*end;
	size_t		length = 0, need;
	int			i;

	if (!size)
		return 0;
	text[0] = 0;
	for (i = 0; i < count; i++)
	{
		end = memchr (lights[i].cookie, 0, MAX_QPATH);
		need = end ? KL_TEXT_MIN + 2 * (size_t)(end - lights[i].cookie) : 0;
		if (!end || need >= size - length || length + need > INT_MAX)
		{
			text[0] = 0;
			return 0;
		}
		KL_WriteLight (&lights[i], (int)(end - lights[i].cookie), text + length);
		length += need;
	}
	text[length] = 0;
	return (int)length;
}

// the cookie's length bytes at in into cookie, ending 0: false for a digit that is not 0-9 or a-f, or a 0 byte
static qboolean KL_ReadCookie (const char *in, uint32_t length, char *cookie)
{
	uint32_t	i;
	int			high, low;

	for (i = 0; i < length; i++, in += 2)
	{
		high = KL_Digit (in[0]);
		low = KL_Digit (in[1]);
		if (high < 0 || low < 0 || (!high && !low))
			return false;
		cookie[i] = (char)(high << 4 | low);
	}
	cookie[length] = 0;
	return true;
}

// reads the light whose text starts at in, where left bytes remain: false unless it is there whole and valid. *used is
// its length. The word count is checked against the words left before it is multiplied, so it cannot wrap
static qboolean KL_ReadLight (const char *in, size_t left, kplight_t *light, size_t *used)
{
	uint32_t	words, word, length;
	size_t		at;
	int			w;

	if (left < KL_TEXT_MIN || !KL_ReadWord (in, &words) || words < KL_WORDS || words > left / KL_WORD_DIGITS)
		return false;
	memset (light, 0, sizeof(*light));
	for (w = 1; w < KL_WORDS - 1; w++)
	{
		if (!KL_ReadWord (in + w * KL_WORD_DIGITS, &word))
			return false;
		memcpy ((byte *)light + kl_words[w - 1], &word, sizeof(word));
	}
	if (!KL_ReadWord (in + (KL_WORDS - 1) * KL_WORD_DIGITS, &length))
		return false;
	for (at = KL_TEXT_MIN; at < (size_t)words * KL_WORD_DIGITS; at += KL_WORD_DIGITS)
		if (!KL_ReadWord (in + at, &word))
			return false;		// a word this build skips is still eight digits
	if (length >= MAX_QPATH || length > (left - at) / 2 || !KL_ReadCookie (in + at, length, light->cookie))
		return false;
	*used = at + 2 * (size_t)length;
	return KL_Valid (light, false, NULL);
}

int KL_ParseText (const char *text, size_t n, kplight_t *lights, int max)
{
	kplight_t	light;
	size_t		at = 0, used;
	int			count = 0;

	if (!text || n > KL_ENTRY_MAX)
		return 0;
	while (at < n)
	{
		if (!KL_ReadLight (text + at, n - at, &light, &used))
			return 0;
		if (lights)
		{
			if (count >= max)
				return 0;
			lights[count] = light;
		}
		count++;
		at += used;
	}
	return count;
}

/*
==============================================================================

A BLOCK'S PAIRS

==============================================================================
*/

// a block as it is read: the light, and the values folded into it once every pair is read
typedef struct
{
	kplight_t	light;
	float		intensity;
	float		angle;			// a map's "angle": a yaw, or -1 up, -2 down
	unsigned	seen;			// the keys read, a bit each; keys that fill the same value share one
} klblock_t;

#define	KL_BOTH		0			// a key a game library's text and a map's block both take
#define	KL_GAME		1			// a game library's only: refused in a map's block
#define	KL_MAP		2			// a map's only: refused in a game library's text, as an unknown key is

typedef struct klkey_s
{
	const char	*name;
	qboolean	(*read) (klblock_t *block, const struct klkey_s *key, const char *value);
	size_t		offset;			// where the value goes in klblock_t
	int			numbers;		// how many numbers the value is; 0 when it is not a list of numbers
	int			allowed;		// KL_BOTH, KL_GAME or KL_MAP
	const char	*names[3];		// a value given by name: each name's index is the value
} klkey_t;

static const kplight_t	kl_default =
{
	.kind = KL_KIND_POINT, .color = {1, 1, 1}, .range = 300, .cone = 60, .nearclip = 4, .converge = {40, 380},
	.flare_size = 8
};

// the first character from c that is not a decimal digit, or end
static const char *KL_SkipDigits (const char *c, const char *end)
{
	while (c < end && *c >= '0' && *c <= '9')
		c++;
	return c;
}

// past a sign at c, if there is one
static const char *KL_SkipSign (const char *c, const char *end)
{
	return c < end && (*c == '+' || *c == '-') ? c + 1 : c;
}

// whether c to end is a number as C writes a float: a sign, digits with one '.', an exponent. strtod reads more
// (hexadecimal, "inf", "nan"), which the text does not take
static qboolean KL_NumberForm (const char *c, const char *end)
{
	const char	*start;
	qboolean	digits;

	start = c = KL_SkipSign (c, end);
	c = KL_SkipDigits (c, end);
	digits = c > start;
	if (c < end && *c == '.')
	{
		start = ++c;
		c = KL_SkipDigits (c, end);
		digits |= c > start;
	}
	if (!digits)
		return false;
	if (c < end && (*c == 'e' || *c == 'E'))
	{
		start = c = KL_SkipSign (c + 1, end);
		c = KL_SkipDigits (c, end);
		if (c == start)
			return false;
	}
	return c == end;
}

// reads the number from start to end into *out: false unless it is a number a float holds
static qboolean KL_ReadNumber (const char *start, const char *end, float *out)
{
	char	*stop;
	double	v;

	if (!KL_NumberForm (start, end))
		return false;
	v = strtod (start, &stop);
	if (stop != end || !isfinite (v) || fabs (v) > FLT_MAX)
		return false;
	*out = (float)v;
	return true;
}

static const char *KL_SkipSpace (const char *c)
{
	while (*c && (unsigned char)*c <= ' ')
		c++;
	return c;
}

// a value of exactly count numbers, apart by spaces
static qboolean KL_ReadNumbers (const char *value, float *out, int count)
{
	const char	*end;
	int			i;

	for (i = 0; i < count; i++)
	{
		value = KL_SkipSpace (value);
		for (end = value; (unsigned char)*end > ' '; end++)
			;
		if (!KL_ReadNumber (value, end, &out[i]))
			return false;
		value = end;
	}
	return !*KL_SkipSpace (value);
}

// reads a whole number of 0 or more into *out. A number of limit or more is stored as limit, for the caller or
// KL_Valid to refuse
static qboolean KL_ReadWhole (const char *value, unsigned limit, unsigned *out)
{
	float	v;

	if (!KL_ReadNumbers (value, &v, 1) || v < 0 || v != floorf (v))
		return false;
	*out = v < (float)limit ? (unsigned)v : limit;
	return true;
}

static void *KL_ValueAt (klblock_t *block, const klkey_t *key)
{
	return (byte *)block + key->offset;
}

static qboolean KL_ReadFloats (klblock_t *block, const klkey_t *key, const char *value)
{
	return KL_ReadNumbers (value, KL_ValueAt (block, key), key->numbers);
}

// intensity's range is checked here: the record keeps only the colour it scales
static qboolean KL_ReadIntensity (klblock_t *block, const klkey_t *key, const char *value)
{
	return KL_ReadFloats (block, key, value) && block->intensity >= 0 && block->intensity <= KL_MAX_INTENSITY;
}

static qboolean KL_ReadName (klblock_t *block, const klkey_t *key, const char *value)
{
	unsigned	i;

	for (i = 0; i < sizeof(key->names) / sizeof(key->names[0]); i++)
	{
		if (key->names[i] && !strcmp (value, key->names[i]))
		{
			*(unsigned *)KL_ValueAt (block, key) = i;
			return true;
		}
	}
	return false;
}

static qboolean KL_ReadAttach (klblock_t *block, const klkey_t *key, const char *value)
{
	if (!strncmp (value, "part", 4) && value[4] && (unsigned char)value[4] <= ' ')
	{
		block->light.attach = KL_ATTACH_PART;
		return KL_ReadWhole (value + 4, KL_MAX_PART + 1, &block->light.part);
	}
	return KL_ReadName (block, key, value);
}

static qboolean KL_ReadShadows (klblock_t *block, const klkey_t *key, const char *value)
{
	unsigned	shadows;

	if (!KL_ReadWhole (value, 2, &shadows) || shadows > 1)
		return false;
	block->light.flags = shadows ? block->light.flags | KL_SHADOWS : block->light.flags & ~KL_SHADOWS;
	return true;
}

static qboolean KL_ReadStyle (klblock_t *block, const klkey_t *key, const char *value)
{
	unsigned	style;

	if (!KL_ReadWhole (value, KL_MAX_STYLE, &style))
		return false;
	block->light.style = style + 1;
	return true;
}

static qboolean KL_ReadViewOffset (klblock_t *block, const klkey_t *key, const char *value)
{
	block->light.flags |= KL_VIEW;
	return KL_ReadFloats (block, key, value);
}

// a map's mangle: yaw, pitch and roll, as the Quake light tools write it, so its pitch is positive upwards
static qboolean KL_ReadMangle (klblock_t *block, const klkey_t *key, const char *value)
{
	vec3_t	v;

	if (!KL_ReadNumbers (value, v, 3))
		return false;
	VectorSet (block->light.angles, -v[1], v[0], v[2]);
	return true;
}

static qboolean KL_ReadCookieName (klblock_t *block, const klkey_t *key, const char *value)
{
	size_t	length = strlen (value);

	if (length >= sizeof(block->light.cookie))
		return false;
	memcpy (block->light.cookie, value, length + 1);
	return true;
}

#define	KL_LIGHT(member)	offsetof (klblock_t, light.member)

static const klkey_t	kl_keys[] =
{
	{"kind",			KL_ReadName,		KL_LIGHT (kind),		0,	KL_BOTH,	{NULL, "point", "spot"}},
	{"color",			KL_ReadFloats,		KL_LIGHT (color),		3,	KL_BOTH},
	{"intensity",		KL_ReadIntensity,	offsetof (klblock_t, intensity),	1,	KL_BOTH},
	{"range",			KL_ReadFloats,		KL_LIGHT (range),		1,	KL_BOTH},
	{"cone",			KL_ReadFloats,		KL_LIGHT (cone),		1,	KL_BOTH},
	{"cone_inner",		KL_ReadFloats,		KL_LIGHT (cone_inner),	1,	KL_BOTH},
	{"shadows",			KL_ReadShadows,		KL_LIGHT (flags),		0,	KL_BOTH},
	{"nearclip",		KL_ReadFloats,		KL_LIGHT (nearclip),	1,	KL_BOTH},
	{"beam",			KL_ReadFloats,		KL_LIGHT (beam),		1,	KL_BOTH},
	{"flare",			KL_ReadFloats,		KL_LIGHT (flare),		1,	KL_BOTH},
	{"flare_size",		KL_ReadFloats,		KL_LIGHT (flare_size),	1,	KL_BOTH},
	{"flare_offset",	KL_ReadFloats,		KL_LIGHT (flare_offset),	3,	KL_BOTH},
	{"style",			KL_ReadStyle,		KL_LIGHT (style),		0,	KL_BOTH},
	{"cookie",			KL_ReadCookieName,	KL_LIGHT (cookie),		0,	KL_BOTH},
	{"attach",			KL_ReadAttach,		KL_LIGHT (attach),		0,	KL_GAME,	{"entity", "direction"}},
	{"offset",			KL_ReadFloats,		KL_LIGHT (offset),		3,	KL_GAME},
	{"aim",				KL_ReadName,		KL_LIGHT (aim),			0,	KL_GAME,	{"attach", "direction",
		"converge"}},
	{"converge",		KL_ReadFloats,		KL_LIGHT (converge),	2,	KL_BOTH},
	{"angles",			KL_ReadFloats,		KL_LIGHT (angles),		3,	KL_BOTH},
	{"view_offset",		KL_ReadViewOffset,	KL_LIGHT (view_offset),	3,	KL_GAME},
	{"origin",			KL_ReadFloats,		KL_LIGHT (offset),		3,	KL_MAP},
	{"mangle",			KL_ReadMangle,		KL_LIGHT (angles),		3,	KL_MAP},
	{"angle",			KL_ReadFloats,		offsetof (klblock_t, angle),	1,	KL_MAP}
};
#define	KL_KEYS		(int)(sizeof(kl_keys) / sizeof(kl_keys[0]))
_Static_assert (KL_KEYS <= (int)(sizeof(unsigned) * CHAR_BIT), "a block's keys are bits");

static const klkey_t *KL_FindKey (const char *name)
{
	int		i;

	for (i = 0; i < KL_KEYS; i++)
		if (!strcmp (kl_keys[i].name, name))
			return &kl_keys[i];
	return NULL;
}

// the bit in klblock_t.seen of the value at offset. Keys that fill one value share the bit of the first of them
static unsigned KL_ValueBit (size_t offset)
{
	int		i;

	for (i = 0; kl_keys[i].offset != offset; i++)
		;
	return 1u << i;
}

static qboolean KL_Refuse (const char **bad, const char *key)
{
	if (bad)
		*bad = key;
	return false;
}

// one key and value into block: false with *bad the key, or NULL for a key the block names twice
static qboolean KL_ReadPair (klblock_t *block, const char *name, const char *value, qboolean world,
	const char **bad)
{
	const klkey_t	*key = KL_FindKey (name);
	unsigned		bit;

	if (!key && world)
		return true;		// an editor's own key, or another entity's
	if (!key || key->allowed == (world ? KL_GAME : KL_MAP))
		return KL_Refuse (bad, key ? key->name : name);
	bit = KL_ValueBit (key->offset);
	if (block->seen & bit)
		return KL_Refuse (bad, NULL);
	block->seen |= bit;
	if (!key->read (block, key, value))
		return KL_Refuse (bad, key->name);
	return true;
}

// a map's light points as its angles or mangle say, else as its angle does (-1 up, -2 down, else a yaw), else a spot
// points straight down
static void KL_WorldAim (klblock_t *block)
{
	if (block->seen & KL_ValueBit (KL_LIGHT (angles)))
		return;
	if (block->seen & KL_ValueBit (offsetof (klblock_t, angle)))
	{
		if (block->angle == -1)
			block->light.angles[PITCH] = -90;
		else if (block->angle == -2)
			block->light.angles[PITCH] = 90;
		else
			block->light.angles[YAW] = block->angle;
	}
	else if (block->light.kind == KL_KIND_SPOT)
		block->light.angles[PITCH] = 90;
}

qboolean KL_FromPairs (const char *const (*pairs)[2], int count, qboolean world, kplight_t *light, const char **bad)
{
	klblock_t	block;
	int			i;

	if (bad)
		*bad = NULL;
	if (count < 0 || count > KL_MAX_PAIRS || (count && !pairs) || !light)
		return false;
	memset (&block, 0, sizeof(block));
	block.light = kl_default;
	block.light.attach = world ? KL_ATTACH_WORLD : KL_ATTACH_ENTITY;
	block.intensity = 1;
	for (i = 0; i < count; i++)
	{
		if (!pairs[i][0] || !pairs[i][1] || !KL_ReadPair (&block, pairs[i][0], pairs[i][1], world, bad))
			return false;
	}
	if (world)
		KL_WorldAim (&block);
	VectorScale (block.light.color, block.intensity, block.light.color);
	*light = block.light;
	return true;
}

/*
==============================================================================

BLOCKS

==============================================================================
*/

#define	KL_TOKEN_END	0			// the text has no more tokens
#define	KL_TOKEN_WHOLE	1
#define	KL_TOKEN_LONG	2			// one too long for COM_Parse: it came back empty or cut

// the block being read: its pairs, pointing into its own copies of the tokens
typedef struct
{
	char		tokens[KL_MAX_PAIRS][2][MAX_TOKEN_CHARS];
	const char	*pairs[KL_MAX_PAIRS][2];
	int			count;			// the pairs held, or -1 once the block is refused
} klpairs_t;

// whether token (length characters) is all that COM_Parse read between before and after. COM_Parse gives a word of
// MAX_TOKEN_CHARS characters or more as empty, and only the first MAX_TOKEN_CHARS - 1 characters of a longer string
static qboolean KL_TokenWhole (const char *before, const char *after, const char *token, size_t length)
{
	size_t	span = (size_t)(after - before);

	if (length > 0 && length < MAX_TOKEN_CHARS - 1)
		return true;
	// the text ends with the token, so it is a whole word (a string ends with its quote, which is never in the token)
	if (length > 0 && !memcmp (after - length, token, length))
		return true;
	// otherwise it is whole only as a quoted string of exactly length characters: both quotes are there, and the
	// opening quote is where a token can start
	return span >= length + 2 && after[-1] == '"' && *(after - length - 2) == '"'
		&& (span == length + 2 || (unsigned char)*(after - length - 3) <= ' ');
}

// the next token of *data into token (MAX_TOKEN_CHARS bytes): KL_TOKEN_*. COM_Parse stops at the text's 0
static int KL_NextToken (char **data, char *token)
{
	const char	*before = *data;
	const char	*parsed = COM_Parse (data);
	size_t		length;

	if (!*data)
		return KL_TOKEN_END;
	length = strlen (parsed);
	memcpy (token, parsed, length + 1);
	return KL_TokenWhole (before, *data, token, length) ? KL_TOKEN_WHOLE : KL_TOKEN_LONG;
}

// a block's pairs after its "{", to a key that starts with '}': false when the text ends first, or a key's value is
// missing or starts with '}'. A block with a token too long, or more than KL_MAX_PAIRS pairs, is read to its end and
// refused
static qboolean KL_ReadBlock (char **data, klpairs_t *pairs)
{
	char	spare[2][MAX_TOKEN_CHARS];
	char	*key, *value;
	int		key_got, value_got;

	pairs->count = 0;
	for (;;)
	{
		key = pairs->count >= 0 && pairs->count < KL_MAX_PAIRS ? pairs->tokens[pairs->count][0] : spare[0];
		value = key == spare[0] ? spare[1] : pairs->tokens[pairs->count][1];
		key_got = KL_NextToken (data, key);
		if (key_got != KL_TOKEN_END && key[0] == '}')
			return true;
		value_got = key_got == KL_TOKEN_END ? KL_TOKEN_END : KL_NextToken (data, value);
		if (value_got == KL_TOKEN_END || value[0] == '}')
			return false;
		if (key == spare[0] || key_got == KL_TOKEN_LONG || value_got == KL_TOKEN_LONG)
			pairs->count = -1;
		else
		{
			pairs->pairs[pairs->count][0] = key;
			pairs->pairs[pairs->count][1] = value;
			pairs->count++;
		}
	}
}

// reads text's blocks and calls each, when it is not NULL, with every one: their count, or -1 for text that is not
// blocks
static int KL_Blocks (const char *text, klblockfn_t each, void *user, klpairs_t *pairs)
{
	char	*data = (char *)text;		// COM_Parse only reads it
	char	open[MAX_TOKEN_CHARS];
	int		blocks = 0;

	while (KL_NextToken (&data, open) != KL_TOKEN_END)
	{
		if (open[0] != '{' || !KL_ReadBlock (&data, pairs))
			return -1;
		if (each)
			each ((const char *const (*)[2])pairs->pairs, pairs->count, user);
		blocks++;
	}
	return blocks;
}

// reads the text twice: first to check that it is all blocks, then to call each, so each is never called for a bad
// text
int KL_ParseBlocks (const char *text, klblockfn_t each, void *user)
{
	klpairs_t	pairs;

	if (!text || KL_Blocks (text, NULL, NULL, &pairs) < 0)
		return -1;
	return KL_Blocks (text, each, user, &pairs);
}
