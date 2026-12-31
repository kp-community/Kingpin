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
// unit tests of a light's rule, its wire text and the text a game library or a map writes it in (qcommon/kplight.c,
// game/kp_entity.h's light group). The header is included alone: it compiles with nothing but what it includes itself.
//
// Partitions (function, partition, case):
//
//   KL_Valid        a spot and a point light taken; light NULL refused; bad may be NULL           valid
//                   each real at both ends of its range taken, one float past either end, NaN   reals
//                   and both infinities refused, naming its key, on a spot and a point light
//                   (cone, cone_inner, beam and cookie checked on a point light, flare_size and
//                   flare_offset without a flare, converge without aim converge)
//                   kind, flags, style, attach, part and aim past their largest refused          unsigned
//                   a cookie: 63 characters taken; not ended within 64, "..", ':', '\', a       cookie
//                   leading '/', a control byte, DEL and a byte above 127 refused, on a point
//                   light too
//                   a map's light: attach world only, aim attach only, no view_offset; its      world
//                   origin within KL_MAX_ORIGIN, named "origin", where an offset stops at 4096
//   KL_Text         a light whose words all differ: every word, eight lowercase digits, and     text_known
//                   the cookie's bytes
//   KL_Text,        every field and the cookie's bytes come back bit for bit; three lights;     round_trip
//   KL_ParseText    counting only; max refused when the text holds more
//   KL_Text         a buffer one byte short, of size 0, and a cookie not ended: 0               text_short
//   KL_ParseText    KL_ENTRY_MAX bytes of lights taken, two more refused                         entry_max
//                   a word count above 32: the words past 32 skipped                             words_extra
//                   a word count below 32, past the entry's end, one that wraps when multiplied  words_bad
//                   odd length, an uppercase or other digit in a word, a skipped word or the     parse_bytes
//                   cookie, a partial light, a bad light, empty text
//                   a cookie of length 64, past the entry's end, with "..", ':', '\', a leading  parse_cookie
//                   '/', a control byte or a 0 byte
//   KL_FromPairs    no pairs: every default                                                       pairs_defaults
//                   every key of a game library's text; the design's flashlight                  pairs_keys
//                   intensity's range and its fold into the colour                               pairs_intensity
//                   numbers: the forms taken and refused, too few and too many                    pairs_numbers
//                   kind, aim and cookie: the values taken and refused                            pairs_names
//                   shadows and style: whole numbers taken, others refused                        pairs_wholes
//                   attach, "part N" among them: the values taken and refused                    pairs_attach
//                   a key twice, an unknown key, count past KL_MAX_PAIRS or below 0              pairs_block
//                   a map's block: its keys, the editor's ignored, a game library's refused      pairs_world
//                   a map's aim: angles, mangle's own order, angle's yaw, up and down, a spot's   pairs_world_aim
//                   default
//                   values the rule refuses are kept for KL_Valid to name                         pairs_rule
//   KL_ParseBlocks  blocks, quoted and bare tokens, comments, an empty value, an empty block      blocks
//                   a token that starts with '{' opens a block, a key that starts with '}'       blocks_braces
//                   closes it, a cut string among them
//                   a token of 127 characters taken; of 128 or more, bare or quoted, refuses     blocks_tokens
//                   its block and the next is read
//                   64 pairs taken; 65 refuse the block and the next is read                     blocks_pairs
//                   not blocks: text outside them, a key with no value, a block not closed, an   blocks_not
//                   open quote, NULL; each never called. Nothing past the text's 0 is read
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "acutest.h"
#include "../../qcommon/kplight.h"

// the design's flashlight on a player, as a record
static void Spot (kplight_t *l)
{
	memset (l, 0, sizeof(*l));
	l->kind = KL_KIND_SPOT;
	l->flags = KL_SHADOWS | KL_VIEW;
	VectorSet (l->color, 1, 0.96f, 0.9f);
	l->range = 900;
	l->cone = 60;
	l->cone_inner = 18;
	l->nearclip = 8;
	l->beam = 0.25f;
	l->attach = KL_ATTACH_DIRECTION;
	VectorSet (l->offset, 0, -6, 18);
	l->converge[0] = 40;
	l->converge[1] = 380;
	VectorSet (l->view_offset, 10, -7, -6);
	l->flare_size = 8;
	strcpy (l->cookie, "pics/lights/lens.png");
}

// a point light with every value a spot would use left at a value the rule takes
static void Point (kplight_t *l)
{
	Spot (l);
	l->kind = KL_KIND_POINT;
	l->flags = 0;
}

// a map's light
static void World (kplight_t *l)
{
	Spot (l);
	l->flags = 0;
	l->attach = KL_ATTACH_WORLD;
	VectorClear (l->view_offset);
}

// whether count lights are the same bit for bit, -0 and 0 told apart, as their wire texts would be
_Static_assert (sizeof(kplight_t) == (KL_WORDS - 2) * sizeof(float) + MAX_QPATH, "a light's record has no padding");
static qboolean Same (const kplight_t *a, const kplight_t *b, size_t count)
{
	return !memcmp ((const byte *)a, (const byte *)b, count * sizeof(*a));
}

// whether light is refused with bad naming key
static qboolean Refuses (const kplight_t *light, qboolean world, const char *key)
{
	const char	*bad = "(none)";

	if (KL_Valid (light, world, &bad))
	{
		TEST_MSG ("taken; %s should be refused", key);
		return false;
	}
	TEST_MSG ("refused naming %s, not %s", bad ? bad : "NULL", key);
	return bad && !strcmp (bad, key);
}

static void test_valid (void)
{
	kplight_t	l;
	const char	*bad = "(none)";

	Spot (&l);
	TEST_CHECK (KL_Valid (&l, false, &bad) && !bad);
	TEST_CHECK (KL_Valid (&l, false, NULL));
	Point (&l);
	TEST_CHECK (KL_Valid (&l, false, NULL));
	bad = "(none)";
	TEST_CHECK (!KL_Valid (NULL, false, &bad) && !bad);
	TEST_CHECK (!KL_Valid (NULL, true, NULL));
}

// each real of a light, where it lies in the record, and its range on WithReal's light
static const struct
{
	const char	*key;
	size_t		offset;
	float		low, high;
} reals[] =
{
	{ "color", offsetof (kplight_t, color), 0, KL_MAX_COLOR },
	{ "color", offsetof (kplight_t, color) + sizeof(float), 0, KL_MAX_COLOR },
	{ "color", offsetof (kplight_t, color) + 2 * sizeof(float), 0, KL_MAX_COLOR },
	{ "range", offsetof (kplight_t, range), 1, KL_MAX_RANGE },
	{ "cone", offsetof (kplight_t, cone), 1, KL_MAX_CONE },
	{ "cone_inner", offsetof (kplight_t, cone_inner), 0, 60 },
	{ "nearclip", offsetof (kplight_t, nearclip), 0, 900 },
	{ "beam", offsetof (kplight_t, beam), 0, KL_MAX_BEAM },
	{ "offset", offsetof (kplight_t, offset), -KL_MAX_LENGTH, KL_MAX_LENGTH },
	{ "offset", offsetof (kplight_t, offset) + sizeof(float), -KL_MAX_LENGTH, KL_MAX_LENGTH },
	{ "offset", offsetof (kplight_t, offset) + 2 * sizeof(float), -KL_MAX_LENGTH, KL_MAX_LENGTH },
	{ "converge", offsetof (kplight_t, converge), 1, 380 },
	{ "converge", offsetof (kplight_t, converge) + sizeof(float), 40, KL_MAX_RANGE },
	{ "angles", offsetof (kplight_t, angles), -KL_MAX_ANGLE, KL_MAX_ANGLE },
	{ "angles", offsetof (kplight_t, angles) + sizeof(float), -KL_MAX_ANGLE, KL_MAX_ANGLE },
	{ "angles", offsetof (kplight_t, angles) + 2 * sizeof(float), -KL_MAX_ANGLE, KL_MAX_ANGLE },
	{ "view_offset", offsetof (kplight_t, view_offset), -KL_MAX_LENGTH, KL_MAX_LENGTH },
	{ "view_offset", offsetof (kplight_t, view_offset) + sizeof(float), -KL_MAX_LENGTH, KL_MAX_LENGTH },
	{ "view_offset", offsetof (kplight_t, view_offset) + 2 * sizeof(float), -KL_MAX_LENGTH, KL_MAX_LENGTH },
	{ "flare", offsetof (kplight_t, flare), 0, KL_MAX_FLARE },
	{ "flare_size", offsetof (kplight_t, flare_size), 1, KL_MAX_FLARE_SIZE },
	{ "flare_offset", offsetof (kplight_t, flare_offset), -KL_MAX_LENGTH, KL_MAX_LENGTH },
	{ "flare_offset", offsetof (kplight_t, flare_offset) + sizeof(float), -KL_MAX_LENGTH, KL_MAX_LENGTH },
	{ "flare_offset", offsetof (kplight_t, flare_offset) + 2 * sizeof(float), -KL_MAX_LENGTH, KL_MAX_LENGTH }
};

// Spot's light with no nearclip or cone_inner, or that point light, with the real number r set to v
static void WithReal (kplight_t *l, qboolean point, size_t r, float v)
{
	if (point)
		Point (l);
	else
		Spot (l);
	l->nearclip = l->cone_inner = 0;
	memcpy ((byte *)l + reals[r].offset, &v, sizeof(v));
}

static void test_reals (void)
{
	const float	refused[] = { NAN, INFINITY, -INFINITY };
	kplight_t	l;
	size_t		r, i;
	int			point;

	for (point = 0; point < 2; point++)
	{
		for (r = 0; r < sizeof(reals) / sizeof(reals[0]); r++)
		{
			TEST_CASE_ ("%s %s, word at %d", point ? "point" : "spot", reals[r].key, (int)reals[r].offset);
			WithReal (&l, point, r, reals[r].low);
			TEST_CHECK (KL_Valid (&l, false, NULL));
			WithReal (&l, point, r, reals[r].high);
			TEST_CHECK (KL_Valid (&l, false, NULL));
			WithReal (&l, point, r, nextafterf (reals[r].low, -INFINITY));
			TEST_CHECK (Refuses (&l, false, reals[r].key));
			WithReal (&l, point, r, nextafterf (reals[r].high, INFINITY));
			TEST_CHECK (Refuses (&l, false, reals[r].key));
			for (i = 0; i < sizeof(refused) / sizeof(refused[0]); i++)
			{
				WithReal (&l, point, r, refused[i]);
				TEST_CHECK (Refuses (&l, false, reals[r].key));
			}
		}
	}
	TEST_CASE_ (NULL);
	Spot (&l);
	l.converge[0] = 381;		// the nearest past the furthest
	TEST_CHECK (Refuses (&l, false, "converge"));
	l.converge[0] = l.converge[1] = 380;
	TEST_CHECK (KL_Valid (&l, false, NULL));
}

static void test_unsigned (void)
{
	kplight_t	l;

	Spot (&l);
	l.kind = 0;
	TEST_CHECK (Refuses (&l, false, "kind"));
	l.kind = 3;
	TEST_CHECK (Refuses (&l, false, "kind"));
	Spot (&l);
	l.flags = KL_FLAGS + 1;
	TEST_CHECK (Refuses (&l, false, "shadows"));
	l.flags = 0;
	TEST_CHECK (KL_Valid (&l, false, NULL));
	l.style = KL_MAX_STYLE;
	TEST_CHECK (KL_Valid (&l, false, NULL));
	l.style = KL_MAX_STYLE + 1;
	TEST_CHECK (Refuses (&l, false, "style"));
	Spot (&l);
	l.attach = KL_ATTACH_PART;
	l.part = KL_MAX_PART;
	TEST_CHECK (KL_Valid (&l, false, NULL));
	l.part = KL_MAX_PART + 1;
	TEST_CHECK (Refuses (&l, false, "attach"));
	l.attach = KL_ATTACH_ENTITY;		// a part out of range though it is not used
	TEST_CHECK (Refuses (&l, false, "attach"));
	l.part = 0;
	l.attach = KL_ATTACH_WORLD;
	TEST_CHECK (Refuses (&l, false, "attach"));
	Spot (&l);
	l.aim = KL_AIM_CONVERGE;
	TEST_CHECK (KL_Valid (&l, false, NULL));
	l.aim = KL_AIM_CONVERGE + 1;
	TEST_CHECK (Refuses (&l, false, "aim"));
}

static void test_cookie (void)
{
	const char	*refused[] = { "a/../b.png", "..", "pics/a..png", "c:/x.png", "pics:x.png", "pics\\x.png",
		"/pics/x.png", "pics/\x01.png", "pics/\x1f.png", "pics/\x7f.png", "pics/\x80.png", "pics/\xff.png" };
	kplight_t	l;
	size_t		i;
	int			point;

	for (point = 0; point < 2; point++)
	{
		if (point)
			Point (&l);
		else
			Spot (&l);
		memset (l.cookie, 'a', MAX_QPATH - 1);
		l.cookie[MAX_QPATH - 1] = 0;
		TEST_CHECK (KL_Valid (&l, false, NULL));
		l.cookie[MAX_QPATH - 1] = 'a';		// 64 characters, no end
		TEST_CHECK (Refuses (&l, false, "cookie"));
		strcpy (l.cookie, "pics/a b.png");
		TEST_CHECK (KL_Valid (&l, false, NULL));
		l.cookie[0] = 0;
		TEST_CHECK (KL_Valid (&l, false, NULL));
		for (i = 0; i < sizeof(refused) / sizeof(refused[0]); i++)
		{
			TEST_CASE_ ("%s, cookie %d", point ? "point" : "spot", (int)i);
			strcpy (l.cookie, refused[i]);
			TEST_CHECK (Refuses (&l, false, "cookie"));
		}
	}
}

static void test_world (void)
{
	kplight_t	l;

	World (&l);
	TEST_CHECK (KL_Valid (&l, true, NULL));
	TEST_CHECK (Refuses (&l, false, "attach"));
	Spot (&l);
	l.flags = 0;
	TEST_CHECK (Refuses (&l, true, "attach"));
	World (&l);
	l.aim = KL_AIM_DIRECTION;
	TEST_CHECK (Refuses (&l, true, "aim"));
	World (&l);
	l.flags = KL_VIEW;
	TEST_CHECK (Refuses (&l, true, "view_offset"));
	World (&l);
	l.offset[1] = 5000;
	TEST_CHECK (KL_Valid (&l, true, NULL));
	TEST_CHECK (Refuses (&l, false, "attach"));
	Spot (&l);
	l.offset[1] = 5000;
	TEST_CHECK (Refuses (&l, false, "offset"));
	World (&l);
	VectorSet (l.offset, KL_MAX_ORIGIN, -KL_MAX_ORIGIN, KL_MAX_ORIGIN);
	TEST_CHECK (KL_Valid (&l, true, NULL));
	l.offset[1] = nextafterf (-KL_MAX_ORIGIN, -INFINITY);
	TEST_CHECK (Refuses (&l, true, "origin"));
	l.offset[1] = 0;
	l.offset[2] = nextafterf (KL_MAX_ORIGIN, INFINITY);
	TEST_CHECK (Refuses (&l, true, "origin"));
	World (&l);
	l.flags = KL_SHADOWS;
	TEST_CHECK (KL_Valid (&l, true, NULL));
}

// the word number w of a light's text at text
static void Word (const char *text, int w, char out[9])
{
	memcpy (out, text + w * 8, 8);
	out[8] = 0;
}

static qboolean WordIs (const char *text, int w, const char *expected)
{
	char	word[9];

	Word (text, w, word);
	TEST_MSG ("word %d is %s, not %s", w, word, expected);
	return !strcmp (word, expected);
}

// every word of a light whose words all differ, so a member written in another's place is seen
static void test_text_known (void)
{
	static const char *const	words[KL_WORDS] =
	{
		"00000020", "00000002", "00000003",			// the word count, kind spot, flags shadows and view
		"3f800000", "3f75c28f", "3f666666",			// color 1 0.96 0.9
		"44610000", "42700000", "41900000",			// range 900, cone 60, cone_inner 18
		"41000000", "3e800000", "00000005",			// nearclip 8, beam 0.25, style 5
		"00000000", "00000007",						// attach entity, part 7
		"40a00000", "c0c00000", "41880000",			// offset 5 -6 17
		"00000001",									// aim direction
		"3fc00000", "40200000", "40600000",			// angles 1.5 2.5 3.5
		"41200000", "c0e00000", "c0a00000",			// view_offset 10 -7 -5
		"42200000", "43be0000",						// converge 40 380
		"40000000", "41100000",						// flare 2, flare_size 9
		"80000000", "3f000000", "40400000",			// flare_offset -0 0.5 3
		"00000004"									// the cookie's length
	};
	kplight_t	l;
	char		text[KL_TEXT_MIN + 2 * MAX_QPATH + 1];
	int			length, w;

	Spot (&l);
	strcpy (l.cookie, "a/Zq");
	l.attach = KL_ATTACH_ENTITY;
	l.part = 7;
	l.aim = KL_AIM_DIRECTION;
	l.style = 5;
	l.offset[0] = 5;
	l.offset[2] = 17;
	VectorSet (l.angles, 1.5f, 2.5f, 3.5f);
	l.view_offset[2] = -5;
	l.flare = 2;
	l.flare_size = 9;
	VectorSet (l.flare_offset, -0.0f, 0.5f, 3);
	TEST_CHECK (KL_Valid (&l, false, NULL));
	length = KL_Text (&l, 1, text, sizeof(text));
	TEST_CHECK (length == KL_TEXT_MIN + 8 && (int)strlen (text) == length);
	for (w = 0; w < KL_WORDS; w++)
		TEST_CHECK (WordIs (text, w, words[w]));
	TEST_CHECK (!strcmp (text + KL_TEXT_MIN, "612f5a71"));	// "a/Zq"
}

// a light with every value away from its default and a cookie of most printable characters (no ".." can form: each
// character is three past the one before it)
static void Distinct (kplight_t *l, int i)
{
	int		c;

	Spot (l);
	l->kind = i % 2 ? KL_KIND_POINT : KL_KIND_SPOT;
	l->flags = (unsigned)i % 4;
	VectorSet (l->color, 0.125f * i, 16, FLT_MIN / 4);		// a denormal
	l->range = 65536;
	l->cone = 1 + i;
	l->cone_inner = 0.5f;
	l->nearclip = 3.25f;
	l->beam = 16;
	l->style = 256 - (unsigned)i;
	l->attach = KL_ATTACH_PART;
	l->part = 9 - (unsigned)i;
	VectorSet (l->offset, -4096, 4096, -0.0f);
	l->aim = KL_AIM_CONVERGE;
	VectorSet (l->angles, -360, 359.5f, 1);
	VectorSet (l->view_offset, -1, -2, -3);
	l->converge[0] = 2;
	l->converge[1] = 65536;
	l->flare = 16;
	l->flare_size = 1024;
	VectorSet (l->flare_offset, 4096, -4096, 0.001f);
	for (c = 0; c < MAX_QPATH - 1; c++)
		l->cookie[c] = (char)(' ' + (c * 3 + i) % 95);
	memset (l->cookie + c - 1 - i, 0, sizeof(l->cookie) - (size_t)(c - 1 - i));		// lengths 62, 61 and 60
	for (c = 0; l->cookie[c]; c++)
		if (l->cookie[c] == ':' || l->cookie[c] == '\\' || (!c && l->cookie[c] == '/'))
			l->cookie[c] = '_';
}

static void test_round_trip (void)
{
	kplight_t	lights[3], parsed[3], one;
	static char	text[3 * (KL_TEXT_MIN + 2 * MAX_QPATH) + 1];
	int			length, i;

	for (i = 0; i < 3; i++)
	{
		Distinct (&lights[i], i);
		TEST_CHECK_ (KL_Valid (&lights[i], false, NULL), "light %d", i);
	}
	length = KL_Text (lights, 3, text, sizeof(text));
	TEST_CHECK (length > 3 * KL_TEXT_MIN && (int)strlen (text) == length);
	memset (parsed, 0x55, sizeof(parsed));
	TEST_CHECK (KL_ParseText (text, (size_t)length, parsed, 3) == 3);
	TEST_CHECK (Same (parsed, lights, 3));
	TEST_CHECK (KL_ParseText (text, (size_t)length, NULL, 0) == 3);
	TEST_CHECK (KL_ParseText (text, (size_t)length, parsed, 2) == 0);
	length = KL_Text (lights, 1, text, sizeof(text));
	TEST_CHECK (KL_ParseText (text, (size_t)length, &one, 1) == 1 && Same (&one, &lights[0], 1));
	TEST_CHECK (KL_Text (lights, 0, text, sizeof(text)) == 0 && !text[0]);
}

static void test_text_short (void)
{
	kplight_t	l;
	char		text[KL_TEXT_MIN + 2 * MAX_QPATH + 1];
	int			length;

	Spot (&l);
	length = KL_Text (&l, 1, text, sizeof(text));
	TEST_CHECK (length == KL_TEXT_MIN + 2 * (int)strlen (l.cookie));
	TEST_CHECK (KL_Text (&l, 1, text, (size_t)length + 1) == length);
	memset (text, 'x', sizeof(text));
	TEST_CHECK (KL_Text (&l, 1, text, (size_t)length) == 0 && !text[0] && text[1] == 'x');
	memset (text, 'x', sizeof(text));
	TEST_CHECK (KL_Text (&l, 1, text, 0) == 0 && text[0] == 'x');
	memset (l.cookie, 'a', sizeof(l.cookie));		// not ended
	TEST_CHECK (KL_Text (&l, 1, text, sizeof(text)) == 0);
}

static void test_entry_max (void)
{
	static kplight_t	lights[KL_ENTRY_MAX / KL_TEXT_MIN + 1];
	static char			text[KL_ENTRY_MAX + KL_TEXT_MIN + 1];
	const int			fit = KL_ENTRY_MAX / KL_TEXT_MIN;
	int					i;

	TEST_CHECK (fit * KL_TEXT_MIN == KL_ENTRY_MAX);
	for (i = 0; i <= fit; i++)
	{
		Spot (&lights[i]);
		lights[i].cookie[0] = 0;
	}
	TEST_CHECK (KL_Text (lights, fit + 1, text, sizeof(text)) == KL_ENTRY_MAX + KL_TEXT_MIN);
	TEST_CHECK (KL_ParseText (text, KL_ENTRY_MAX, NULL, 0) == fit);
	TEST_CHECK (KL_ParseText (text, KL_ENTRY_MAX, lights, fit) == fit);
	TEST_CHECK (KL_ParseText (text, KL_ENTRY_MAX + 2, NULL, 0) == 0);
	TEST_CHECK (KL_ParseText (text, KL_ENTRY_MAX + KL_TEXT_MIN, NULL, 0) == 0);
}

// text: Spot's light with its word count words and the words past 32 given, then its cookie
static size_t Stretched (char *text, const char *words, const char *extra)
{
	kplight_t	l;
	char		plain[KL_TEXT_MIN + 2 * MAX_QPATH + 1];

	Spot (&l);
	KL_Text (&l, 1, plain, sizeof(plain));
	memcpy (text, words, 8);
	memcpy (text + 8, plain + 8, KL_TEXT_MIN - 8);
	strcpy (text + KL_TEXT_MIN, extra);
	strcat (text, plain + KL_TEXT_MIN);
	return strlen (text);
}

static void test_words_extra (void)
{
	kplight_t	l, parsed;
	char		text[1024];
	size_t		n;

	Spot (&l);
	n = Stretched (text, "00000022", "deadbeef01234567");
	TEST_CHECK (KL_ParseText (text, n, &parsed, 1) == 1 && Same (&parsed, &l, 1));
	n = Stretched (text, "00000021", "deadbeef");
	TEST_CHECK (KL_ParseText (text, n, &parsed, 1) == 1 && Same (&parsed, &l, 1));
	n = Stretched (text, "00000021", "deadBeef");		// a word skipped is still lowercase digits
	TEST_CHECK (KL_ParseText (text, n, NULL, 0) == 0);
}

static void test_words_bad (void)
{
	char	text[1024];
	char	count[9];
	size_t	n;

	n = Stretched (text, "0000001f", "");
	TEST_CHECK (KL_ParseText (text, n, NULL, 0) == 0);
	n = Stretched (text, "00000000", "");
	TEST_CHECK (KL_ParseText (text, n, NULL, 0) == 0);
	n = Stretched (text, "ffffffff", "");
	TEST_CHECK (KL_ParseText (text, n, NULL, 0) == 0);
	n = Stretched (text, "20000000", "");		// eight times this wraps to 0 in 32 bits
	TEST_CHECK (KL_ParseText (text, n, NULL, 0) == 0);
	n = Stretched (text, "20000020", "");
	TEST_CHECK (KL_ParseText (text, n, NULL, 0) == 0);
	n = Stretched (text, "00000020", "");		// the whole text as words: one past it
	snprintf (count, sizeof(count), "%08x", (unsigned)(n / 8 + 1));
	memcpy (text, count, 8);
	TEST_CHECK (KL_ParseText (text, n, NULL, 0) == 0);
}

// a copy of Spot's light's text with the byte at at replaced, parsed
static int ParsedWith (int at, char c)
{
	kplight_t	l;
	char		text[KL_TEXT_MIN + 2 * MAX_QPATH + 1];
	int			length;

	Spot (&l);
	length = KL_Text (&l, 1, text, sizeof(text));
	text[at] = c;
	return KL_ParseText (text, (size_t)length, NULL, 0);
}

static void test_parse_bytes (void)
{
	kplight_t	l, two[2];
	char		text[2 * (KL_TEXT_MIN + 2 * MAX_QPATH) + 1];
	int			length;

	TEST_CHECK (ParsedWith (0, '0') == 1);
	TEST_CHECK (ParsedWith (6 * 8, 'C') == 0);				// range's first digit, uppercase
	TEST_CHECK (ParsedWith (6 * 8 + 2, 'g') == 0);
	TEST_CHECK (ParsedWith (6 * 8 + 2, ' ') == 0);
	TEST_CHECK (ParsedWith (6 * 8 + 2, 0) == 0);
	TEST_CHECK (ParsedWith (KL_TEXT_MIN, '6') == 1);		// the cookie's 'p' as '`'
	TEST_CHECK (ParsedWith (KL_TEXT_MIN + 1, 'F') == 0);	// uppercase in the cookie
	TEST_CHECK (ParsedWith (KL_TEXT_MIN + 1, 'x') == 0);
	TEST_CHECK (ParsedWith (6 * 8, '0') == 0);				// range 0x04610000: a bad light
	TEST_CHECK (ParsedWith (12 * 8 + 7, '3') == 0);			// attach world
	Spot (&l);
	length = KL_Text (&l, 1, text, sizeof(text));
	TEST_CHECK (KL_ParseText (text, (size_t)length - 1, NULL, 0) == 0);	// odd
	TEST_CHECK (KL_ParseText (text, (size_t)length - 2, NULL, 0) == 0);	// partial cookie
	TEST_CHECK (KL_ParseText (text, KL_TEXT_MIN - 8, NULL, 0) == 0);		// partial light
	TEST_CHECK (KL_ParseText (text, (size_t)length, NULL, 0) == 1);		// only n bytes read
	text[length] = '0';
	TEST_CHECK (KL_ParseText (text, (size_t)length, NULL, 0) == 1);
	TEST_CHECK (KL_ParseText ("", 0, NULL, 0) == 0);
	TEST_CHECK (KL_ParseText (NULL, 0, NULL, 0) == 0);
	two[0] = two[1] = l;
	two[1].cookie[0] = 0;
	length = KL_Text (two, 2, text, sizeof(text));
	TEST_CHECK (KL_ParseText (text, (size_t)length, NULL, 0) == 2);
	TEST_CHECK (KL_ParseText (text, (size_t)length - 8, NULL, 0) == 0);	// the second light partial
}

// Spot's light with no cookie, its cookie length word set to length and the cookie's bytes given as digits
static int ParsedCookie (const char *length, const char *digits)
{
	kplight_t	l;
	char		text[KL_TEXT_MIN + 4 * MAX_QPATH + 1];

	Spot (&l);
	l.cookie[0] = 0;
	KL_Text (&l, 1, text, sizeof(text));
	memcpy (text + (KL_WORDS - 1) * 8, length, 8);
	strcpy (text + KL_TEXT_MIN, digits);
	return KL_ParseText (text, strlen (text), NULL, 0);
}

static void test_parse_cookie (void)
{
	char	digits[2 * MAX_QPATH + 1];
	int		i;

	TEST_CHECK (ParsedCookie ("00000003", "612e62") == 1);		// "a.b"
	TEST_CHECK (ParsedCookie ("00000004", "612e62") == 0);		// past the entry's end
	TEST_CHECK (ParsedCookie ("00000002", "612e62") == 0);		// a byte left over
	TEST_CHECK (ParsedCookie ("00000004", "612e2e62") == 0);	// "a..b"
	TEST_CHECK (ParsedCookie ("00000003", "613a62") == 0);		// "a:b"
	TEST_CHECK (ParsedCookie ("00000003", "615c62") == 0);		// "a\b"
	TEST_CHECK (ParsedCookie ("00000003", "2f6162") == 0);		// "/ab"
	TEST_CHECK (ParsedCookie ("00000003", "610962") == 0);		// a tab
	TEST_CHECK (ParsedCookie ("00000003", "610062") == 0);		// a 0 byte
	TEST_CHECK (ParsedCookie ("00000003", "61ff62") == 0);
	for (i = 0; i < MAX_QPATH; i++)
		memcpy (digits + 2 * i, "61", 2);
	digits[2 * (MAX_QPATH - 1)] = 0;
	TEST_CHECK (ParsedCookie ("0000003f", digits) == 1);
	digits[2 * MAX_QPATH] = 0;
	memcpy (digits + 2 * (MAX_QPATH - 1), "61", 2);
	TEST_CHECK (ParsedCookie ("00000040", digits) == 0);
}

// a block's pairs as KL_FromPairs takes them, from an array of pairs or a flat list of keys and values
#define	AS_PAIRS(array)	((const char *const (*)[2])(array))

static int FromList (const char *const *list, int count, qboolean world, kplight_t *light, const char **bad)
{
	return KL_FromPairs (AS_PAIRS (list), count, world, light, bad);
}

#define	PAIRS(list)		(int)(sizeof(list) / sizeof(list[0]) / 2)

static void test_pairs_defaults (void)
{
	kplight_t	l, expected;
	const char	*bad = "(none)";

	TEST_CHECK (KL_FromPairs (NULL, 0, false, &l, &bad) == 1 && !bad);
	memset (&expected, 0, sizeof(expected));
	expected.kind = KL_KIND_POINT;
	VectorSet (expected.color, 1, 1, 1);
	expected.range = 300;
	expected.cone = 60;
	expected.nearclip = 4;
	expected.converge[0] = 40;
	expected.converge[1] = 380;
	expected.flare_size = 8;
	TEST_CHECK (Same (&l, &expected, 1));
	TEST_CHECK (KL_Valid (&l, false, NULL));
	TEST_CHECK (KL_FromPairs (NULL, 0, true, &l, NULL) == 1);
	expected.attach = KL_ATTACH_WORLD;
	TEST_CHECK (Same (&l, &expected, 1));
	TEST_CHECK (KL_Valid (&l, true, NULL));
}

static void test_pairs_keys (void)
{
	static const char *const	every[] =
	{
		"kind", "spot", "color", "1 0.96 0.9", "range", "900", "cone", "60", "cone_inner", "18", "shadows", "1",
		"nearclip", "8", "beam", "0.25", "cookie", "pics/lights/lens.png", "attach", "direction", "offset",
		"0 -6 18", "view_offset", "10 -7 -6", "converge", "40 380", "flare_size", "8", "intensity", "1",
		"aim", "attach", "angles", "0 0 0", "flare", "0", "flare_offset", "0 0 0", "style", "0"
	};
	kplight_t	l, expected;

	TEST_CHECK (FromList (every, PAIRS (every), false, &l, NULL) == 1);
	Spot (&expected);
	expected.style = 1;
	TEST_CHECK (Same (&l, &expected, 1));
	TEST_CHECK (KL_Valid (&l, false, NULL));
}

static void test_pairs_intensity (void)
{
	const char	*pairs[][2] = { { "color", "1 0.5 0.25" }, { "intensity", "2" } };
	kplight_t	l;
	const char	*bad;

	TEST_CHECK (KL_FromPairs (AS_PAIRS (pairs), 2, false, &l, &bad) == 1);
	TEST_CHECK (l.color[0] == 2 && l.color[1] == 1 && l.color[2] == 0.5f);
	pairs[0][1] = "1 1 1";
	pairs[1][1] = "16";
	TEST_CHECK (KL_FromPairs (AS_PAIRS (pairs), 2, false, &l, &bad) == 1 && l.color[0] == 16);
	TEST_CHECK (KL_Valid (&l, false, NULL));
	pairs[0][1] = "2 1 1";			// a product past 16: the rule's
	TEST_CHECK (KL_FromPairs (AS_PAIRS (pairs), 2, false, &l, &bad) == 1 && Refuses (&l, false, "color"));
	pairs[1][1] = "16.001";
	TEST_CHECK (KL_FromPairs (AS_PAIRS (pairs), 2, false, &l, &bad) == 0 && bad && !strcmp (bad, "intensity"));
	pairs[1][1] = "-0.5";
	TEST_CHECK (KL_FromPairs (AS_PAIRS (pairs), 2, false, &l, &bad) == 0 && bad && !strcmp (bad, "intensity"));
	pairs[1][1] = "0";
	TEST_CHECK (KL_FromPairs (AS_PAIRS (pairs), 2, false, &l, &bad) == 1 && l.color[0] == 0);
}

// a block of one pair, key and value: KL_FromPairs' answer, *bad its key when refused
static int One (const char *key, const char *value, qboolean world, kplight_t *light)
{
	const char	*pair[1][2];
	const char	*bad = "(none)";
	int			taken;

	pair[0][0] = key;
	pair[0][1] = value;
	taken = KL_FromPairs (AS_PAIRS (pair), 1, world, light, &bad);
	if (taken)
		TEST_CHECK_ (!bad, "%s \"%s\" taken with bad set", key, value);
	else
		TEST_CHECK_ (bad && !strcmp (bad, key), "%s \"%s\" refused naming %s", key, value, bad ? bad : "NULL");
	return taken;
}

static void test_pairs_numbers (void)
{
	const char	*taken[] = { "5", "+5", "5.", ".5", "-0", "5e1", "5E+1", "500e-2", "0005.0", "  5  ", "\t5\n" };
	const char	*refused[] = { "", " ", "abc", "5x", "0x10", "inf", "nan", "-inf", "1e", "1e+", ".", "-", "+-1",
		"--1", "1.2.3", "1,5", "5 5", "1e39", "1e400", "-1e39" };
	kplight_t	l;
	size_t		i;

	for (i = 0; i < sizeof(taken) / sizeof(taken[0]); i++)
		TEST_CHECK_ (One ("range", taken[i], false, &l), "\"%s\"", taken[i]);
	TEST_CHECK (One ("range", "1e1", false, &l) && l.range == 10);
	TEST_CHECK (One ("range", "-0", false, &l) && l.range == 0 && signbit (l.range));
	TEST_CHECK (One ("range", "1e-50", false, &l) && l.range == 0);
	TEST_CHECK (One ("range", "3.4e38", false, &l) && isfinite (l.range));
	for (i = 0; i < sizeof(refused) / sizeof(refused[0]); i++)
		TEST_CHECK_ (!One ("range", refused[i], false, &l), "\"%s\"", refused[i]);
	TEST_CHECK (One ("color", "1 2 3", false, &l) && l.color[2] == 3);
	TEST_CHECK (!One ("color", "1 2", false, &l));
	TEST_CHECK (!One ("color", "1 2 3 4", false, &l));
	TEST_CHECK (!One ("color", "1 2 x", false, &l));
	TEST_CHECK (One ("converge", "100 200", false, &l) && l.converge[0] == 100 && l.converge[1] == 200);
	TEST_CHECK (!One ("converge", "100", false, &l));
	TEST_CHECK (One ("flare_offset", "1 -2 3", false, &l) && l.flare_offset[1] == -2);
	TEST_CHECK (One ("view_offset", "1 2 3", false, &l) && (l.flags & KL_VIEW) && l.view_offset[0] == 1);
	TEST_CHECK (!One ("view_offset", "1 2", false, &l));
}

static void test_pairs_names (void)
{
	kplight_t	l;

	TEST_CHECK (One ("kind", "spot", false, &l) && l.kind == KL_KIND_SPOT);
	TEST_CHECK (One ("kind", "point", false, &l) && l.kind == KL_KIND_POINT);
	TEST_CHECK (!One ("kind", "Spot", false, &l));
	TEST_CHECK (!One ("kind", "spot ", false, &l));
	TEST_CHECK (!One ("kind", "", false, &l));
	TEST_CHECK (One ("aim", "attach", false, &l) && l.aim == KL_AIM_ATTACH);
	TEST_CHECK (One ("aim", "direction", false, &l) && l.aim == KL_AIM_DIRECTION);
	TEST_CHECK (One ("aim", "converge", false, &l) && l.aim == KL_AIM_CONVERGE);
	TEST_CHECK (!One ("aim", "entity", false, &l));
	TEST_CHECK (One ("cookie", "pics/x.png", false, &l) && !strcmp (l.cookie, "pics/x.png"));
	TEST_CHECK (One ("cookie", "", false, &l) && !l.cookie[0]);
}

static void test_pairs_wholes (void)
{
	kplight_t	l;

	TEST_CHECK (One ("shadows", "1", false, &l) && l.flags == KL_SHADOWS);
	TEST_CHECK (One ("shadows", "0", false, &l) && l.flags == 0);
	TEST_CHECK (!One ("shadows", "2", false, &l));
	TEST_CHECK (!One ("shadows", "0.5", false, &l));
	TEST_CHECK (!One ("shadows", "-1", false, &l));
	TEST_CHECK (One ("style", "0", false, &l) && l.style == 1);
	TEST_CHECK (One ("style", "255", false, &l) && l.style == 256 && KL_Valid (&l, false, NULL));
	TEST_CHECK (!One ("style", "-1", false, &l));
	TEST_CHECK (!One ("style", "1.5", false, &l));
	TEST_CHECK (!One ("style", "x", false, &l));
}

static void test_pairs_attach (void)
{
	kplight_t	l;

	TEST_CHECK (One ("attach", "entity", false, &l) && l.attach == KL_ATTACH_ENTITY);
	TEST_CHECK (One ("attach", "direction", false, &l) && l.attach == KL_ATTACH_DIRECTION);
	TEST_CHECK (One ("attach", "part 0", false, &l) && l.attach == KL_ATTACH_PART && l.part == 0);
	TEST_CHECK (One ("attach", "part  9", false, &l) && l.part == 9 && KL_Valid (&l, false, NULL));
	TEST_CHECK (!One ("attach", "part", false, &l) && !One ("attach", "part x", false, &l));
	TEST_CHECK (!One ("attach", "part 1 2", false, &l) && !One ("attach", "part -1", false, &l));
	TEST_CHECK (!One ("attach", "parts 1", false, &l) && !One ("attach", "part1", false, &l));
	TEST_CHECK (!One ("attach", "world", false, &l) && !One ("attach", "Entity", false, &l));
}

static void test_pairs_block (void)
{
	const char	*twice[][2] = { { "range", "10" }, { "color", "1 1 1" }, { "range", "10" } };
	const char	*unknown[][2] = { { "range", "10" }, { "colour", "1 1 1" } };
	const char	*many[KL_MAX_PAIRS + 1][2];
	kplight_t	l;
	const char	*bad;
	int			i;

	bad = "(none)";
	TEST_CHECK (KL_FromPairs (AS_PAIRS (twice), 3, false, &l, &bad) == 0 && !bad);
	TEST_CHECK (KL_FromPairs (AS_PAIRS (twice), 2, false, &l, &bad) == 1);
	TEST_CHECK (KL_FromPairs (AS_PAIRS (unknown), 2, false, &l, &bad) == 0 && bad == unknown[1][0]);
	TEST_CHECK (KL_FromPairs (AS_PAIRS (unknown), 2, true, &l, &bad) == 1 && !bad);
	for (i = 0; i <= KL_MAX_PAIRS; i++)
	{
		many[i][0] = "_tb_layer";
		many[i][1] = "1";
	}
	TEST_CHECK (KL_FromPairs (AS_PAIRS (many), KL_MAX_PAIRS, true, &l, &bad) == 1);
	TEST_CHECK (KL_FromPairs (AS_PAIRS (many), KL_MAX_PAIRS + 1, true, &l, &bad) == 0 && !bad);
	TEST_CHECK (KL_FromPairs (AS_PAIRS (many), -1, true, &l, &bad) == 0 && !bad);
	TEST_CHECK (KL_FromPairs (NULL, 1, true, &l, &bad) == 0);
	many[0][1] = NULL;
	TEST_CHECK (KL_FromPairs (AS_PAIRS (many), 1, true, &l, &bad) == 0);
	TEST_CHECK (KL_FromPairs (AS_PAIRS (many), 0, true, NULL, &bad) == 0);
}

static void test_pairs_world (void)
{
	static const char *const	lamp[] =
	{
		"classname", "kp_light", "origin", "10 -20 30", "kind", "spot", "_tb_layer", "2", "targetname", "t1",
		"style", "5", "angles", "-30 45 0"
	};
	static const char *const	both[] = { "angle", "90", "mangle", "10 20 30" };
	static const char *const	aims[] = { "angles", "1 2 3", "mangle", "4 5 6" };
	kplight_t					l;

	TEST_CHECK (FromList (lamp, PAIRS (lamp), true, &l, NULL) == 1 && KL_Valid (&l, true, NULL));
	TEST_CHECK (l.attach == KL_ATTACH_WORLD && l.offset[0] == 10 && l.offset[2] == 30 && l.style == 6);
	TEST_CHECK (l.angles[PITCH] == -30 && l.angles[YAW] == 45);
	TEST_CHECK (FromList (lamp, PAIRS (lamp), false, &l, NULL) == 0);		// classname, in a game's text
	TEST_CHECK (FromList (both, PAIRS (both), true, &l, NULL) == 1 && l.angles[YAW] == 10 && l.angles[PITCH] == -20);
	TEST_CHECK (FromList (aims, PAIRS (aims), true, &l, NULL) == 0);		// one value given twice
	TEST_CHECK (!One ("attach", "entity", true, &l));
	TEST_CHECK (!One ("offset", "0 0 0", true, &l));
	TEST_CHECK (!One ("aim", "attach", true, &l));
	TEST_CHECK (!One ("view_offset", "0 0 0", true, &l));
	TEST_CHECK (!One ("origin", "0 0 0", false, &l));
	TEST_CHECK (!One ("angle", "0", false, &l));
	TEST_CHECK (!One ("mangle", "0 0 0", false, &l));
	TEST_CHECK (!One ("origin", "0 0", true, &l));
	TEST_CHECK (One ("flare", "2", true, &l) && One ("flare_size", "16", true, &l) && One ("flare_offset", "0 0 4",
		true, &l));
}

// a map's light aims by its angles (pitch yaw roll, pitch down) or mangle (yaw pitch roll, pitch up), else its angle
// (-1 up, -2 down), else a spot straight down
static void test_pairs_world_aim (void)
{
	kplight_t	l;

	TEST_CHECK (One ("mangle", "30 -90 10", true, &l) && l.angles[PITCH] == 90 && l.angles[YAW] == 30
		&& l.angles[ROLL] == 10);
	TEST_CHECK (One ("mangle", "0 90 0", true, &l) && l.angles[PITCH] == -90);
	TEST_CHECK (One ("angles", "90 30 10", true, &l) && l.angles[PITCH] == 90 && l.angles[YAW] == 30);
	TEST_CHECK (!One ("mangle", "0 0", true, &l));

	TEST_CHECK (One ("angle", "45", true, &l) && l.angles[PITCH] == 0 && l.angles[YAW] == 45);
	TEST_CHECK (One ("angle", "-1", true, &l) && l.angles[PITCH] == -90 && l.angles[YAW] == 0);
	TEST_CHECK (One ("angle", "-2", true, &l) && l.angles[PITCH] == 90);
	TEST_CHECK (One ("kind", "spot", true, &l) && l.angles[PITCH] == 90 && l.angles[YAW] == 0);
	TEST_CHECK (One ("kind", "point", true, &l) && l.angles[PITCH] == 0);
	TEST_CHECK (One ("mangle", "0 0 0", true, &l) && l.angles[PITCH] == 0);
}

// values the record holds but the rule refuses: KL_FromPairs keeps them and KL_Valid names the key
static void test_pairs_rule (void)
{
	static const struct
	{
		const char	*key, *value, *bad;
	} cases[] =
	{
		{ "range", "0", "range" }, { "range", "70000", "range" }, { "cone", "171", "cone" },
		{ "cone_inner", "61", "cone_inner" }, { "nearclip", "301", "nearclip" }, { "beam", "17", "beam" },
		{ "color", "0 0 17", "color" }, { "style", "256", "style" }, { "style", "99999999999", "style" },
		{ "attach", "part 10", "attach" }, { "attach", "part 4000000000", "attach" },
		{ "offset", "0 4097 0", "offset" }, { "converge", "500 100", "converge" }, { "converge", "0 100", "converge" },
		{ "angles", "0 0 361", "angles" }, { "view_offset", "-4097 0 0", "view_offset" }, { "flare", "17", "flare" },
		{ "flare_size", "0.5", "flare_size" }, { "flare_size", "1025", "flare_size" },
		{ "flare_offset", "0 0 5000", "flare_offset" },
		{ "cookie", "../x.png", "cookie" }, { "cookie", "pics\\x.png", "cookie" }, { "cookie", "/x.png", "cookie" }
	};
	kplight_t	l;
	size_t		i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		TEST_CASE_ ("%s \"%s\"", cases[i].key, cases[i].value);
		TEST_CHECK (One (cases[i].key, cases[i].value, false, &l));
		TEST_CHECK (Refuses (&l, false, cases[i].bad));
	}
	TEST_CASE_ (NULL);
	TEST_CHECK (One ("angle", "400", true, &l) && Refuses (&l, true, "angles"));	// a map's angle names its aim
	TEST_CHECK (!One ("cookie", "0123456789012345678901234567890123456789012345678901234567890123", false, &l));
	TEST_CHECK (One ("cookie", "012345678901234567890123456789012345678901234567890123456789012", false, &l));
}

// what KL_ParseBlocks handed over: each call's count and its first and last pair
typedef struct
{
	int		calls;
	int		counts[8];
	char	first[8][2][MAX_TOKEN_CHARS];
	char	last[8][2][MAX_TOKEN_CHARS];
} handed_t;

static void Hand (const char *const (*pairs)[2], int count, void *user)
{
	handed_t	*h = user;
	int			j;

	if (h->calls < 8)
	{
		h->counts[h->calls] = count;
		for (j = 0; count > 0 && j < 2; j++)
		{
			strcpy (h->first[h->calls][j], pairs[0][j]);
			strcpy (h->last[h->calls][j], pairs[count - 1][j]);
		}
	}
	h->calls++;
}

static int Blocks (const char *text, handed_t *h)
{
	memset (h, 0, sizeof(*h));
	return KL_ParseBlocks (text, Hand, h);
}

static void test_blocks (void)
{
	handed_t	h;

	TEST_CHECK (Blocks ("{ \"a\" \"b c\" d e }\n{\n\"classname\" \"kp_light\"\n}", &h) == 2 && h.calls == 2);
	TEST_CHECK (h.counts[0] == 2 && !strcmp (h.first[0][0], "a") && !strcmp (h.first[0][1], "b c"));
	TEST_CHECK (!strcmp (h.last[0][0], "d") && !strcmp (h.last[0][1], "e"));
	TEST_CHECK (h.counts[1] == 1 && !strcmp (h.first[1][1], "kp_light"));
	TEST_CHECK (Blocks ("// a map\n{ a b // the rest\n c \"// d\" } // end", &h) == 1);
	TEST_CHECK (h.counts[0] == 2 && !strcmp (h.last[0][0], "c") && !strcmp (h.last[0][1], "// d"));
	TEST_CHECK (Blocks ("{ a \"\" }", &h) == 1 && h.counts[0] == 1 && !h.first[0][1][0]);
	TEST_CHECK (Blocks ("{ } { }", &h) == 2 && h.counts[0] == 0 && h.counts[1] == 0);
	TEST_CHECK (Blocks ("", &h) == 0 && !h.calls);
	TEST_CHECK (Blocks (" \n\t ", &h) == 0 && !h.calls);
	TEST_CHECK (Blocks ("// nothing", &h) == 0);
	TEST_CHECK (KL_ParseBlocks ("{ a b } { c d }", NULL, NULL) == 2);
}

// a block opens at a token that starts with '{' and closes at a key that starts with '}', as the game library's reader
// of a map's entities ends them, so the two always agree where each block lies
static void test_blocks_braces (void)
{
	char		text[MAX_TOKEN_CHARS + 32];
	char		string[MAX_TOKEN_CHARS + 8];
	handed_t	h;

	TEST_CHECK (Blocks ("{ a b }x { c d }", &h) == 2 && h.counts[0] == 1 && h.counts[1] == 1);
	TEST_CHECK (Blocks ("{x a b }", &h) == 1 && h.counts[0] == 1 && !strcmp (h.first[0][0], "a"));
	TEST_CHECK (Blocks ("{ a b }}", &h) == 1 && h.counts[0] == 1);
	TEST_CHECK (Blocks ("\"{\" a b }x", &h) == 1 && h.counts[0] == 1);
	TEST_CHECK (Blocks ("{ a b \"}", &h) == 1 && h.counts[0] == 1);		// an open quote before the last brace
	TEST_CHECK (Blocks ("{ a b \"}x\"", &h) == 1 && h.counts[0] == 1);		// a quoted key that starts with '}'
	// a cut string that starts with '}' closes the block too
	memset (string, 'x', sizeof(string));
	string[0] = '}';
	string[MAX_TOKEN_CHARS + 2] = 0;
	snprintf (text, sizeof(text), "{ a b \"%s\" }", string);
	TEST_CHECK (Blocks (text, &h) == -1);
	snprintf (text, sizeof(text), "{ a b \"%s\" { c d }", string);
	TEST_CHECK (Blocks (text, &h) == 2 && h.counts[0] == 1 && h.counts[1] == 1);
}

// a block with a token of length characters, bare or quoted, as its first pair's key or value, then a block of one
// pair: what was handed over
static int LongToken (int length, qboolean quoted, qboolean key, handed_t *h)
{
	static char	text[1024];
	char		token[512];

	memset (token, 'x', (size_t)length);
	token[length] = 0;
	snprintf (text, sizeof(text), key ? "{ %s%s%s v k v }\n{ a b }" : "{ k %s%s%s k v }\n{ a b }",
		quoted ? "\"" : "", token, quoted ? "\"" : "");
	return Blocks (text, h);
}

static void test_blocks_tokens (void)
{
	char		word[MAX_TOKEN_CHARS + 1];
	char		text[MAX_TOKEN_CHARS + 16];
	handed_t	h;
	int			quoted, key;

	for (quoted = 0; quoted < 2; quoted++)
	{
		for (key = 0; key < 2; key++)
		{
			TEST_CASE_ ("%s %s", quoted ? "quoted" : "bare", key ? "key" : "value");
			TEST_CHECK (LongToken (MAX_TOKEN_CHARS - 1, quoted, key, &h) == 2 && h.counts[0] == 2);
			TEST_CHECK ((int)strlen (h.first[0][key ? 0 : 1]) == MAX_TOKEN_CHARS - 1);
			TEST_CHECK (LongToken (MAX_TOKEN_CHARS, quoted, key, &h) == 2 && h.counts[0] == -1);
			TEST_CHECK (h.counts[1] == 1 && !strcmp (h.first[1][0], "a"));
			TEST_CHECK (LongToken (300, quoted, key, &h) == 2 && h.counts[0] == -1 && h.counts[1] == 1);
		}
	}
	TEST_CASE_ (NULL);
	// an empty quoted string next to the one before it; a long word that ends in two quotes
	TEST_CHECK (Blocks ("{ \"a\"\"\" b c }", &h) == 1 && h.counts[0] == 2 && !h.first[0][1][0]);
	memset (word, 'x', MAX_TOKEN_CHARS);
	word[MAX_TOKEN_CHARS] = 0;
	snprintf (text, sizeof(text), "{ k %s\"\" a b }", word);
	TEST_CHECK (Blocks (text, &h) == 1 && h.counts[0] == -1);
}

static void test_blocks_pairs (void)
{
	static char	text[8192];
	handed_t	h;
	int			i, at;

	for (at = i = 0; i < KL_MAX_PAIRS; i++)
		at += snprintf (text + at, sizeof(text) - at, "%s k%d v%d", i ? "" : "{", i, i);
	strcpy (text + at, " }\n{ a b }");
	TEST_CHECK (Blocks (text, &h) == 2 && h.counts[0] == KL_MAX_PAIRS && h.counts[1] == 1);
	TEST_CHECK (!strcmp (h.last[0][0], "k63") && !strcmp (h.last[0][1], "v63"));
	strcpy (text + at, " k64 v64 }\n{ a b }");
	TEST_CHECK (Blocks (text, &h) == 2 && h.counts[0] == -1 && h.counts[1] == 1 && !strcmp (h.first[1][1], "b"));
}

static void test_blocks_not (void)
{
	static const char	past[] = "{ a \"b\0\" } { c d }";
	static const char	*texts[] =
	{
		"x { a b }", "{ a b } x", "{ a b } }", "{ a }", "{ a b", "{ a b c", "{ a \"b }", "{ a b } { c \"d",
		"{ a b } /", "{ \"a\" \"}\" }", "{ a }x }", "{ a \"}x\" }"
	};
	handed_t			h;
	size_t				i;

	for (i = 0; i < sizeof(texts) / sizeof(texts[0]); i++)
		TEST_CHECK_ (Blocks (texts[i], &h) == -1 && !h.calls, "%s", texts[i]);
	TEST_CHECK (Blocks (past, &h) == -1 && !h.calls);
	TEST_CHECK (KL_ParseBlocks (NULL, Hand, &h) == -1);
	TEST_CHECK (Blocks ("{ a b }\0{ c", &h) == 1);
}

// the design's flashlight, from a game library's text to a valid light
typedef struct
{
	kplight_t	light;
	int			taken;
} flashlight_t;

static void Flashlight (const char *const (*pairs)[2], int count, void *user)
{
	flashlight_t	*f = user;

	f->taken = KL_FromPairs (pairs, count, false, &f->light, NULL) && KL_Valid (&f->light, false, NULL);
}

static void test_blocks_flashlight (void)
{
	flashlight_t	f = { 0 };
	kplight_t		expected;

	TEST_CHECK (KL_ParseBlocks ("{ kind spot color \"1 0.96 0.9\" range 900 cone 60 cone_inner 18 shadows 1 nearclip 8"
		" beam 0.25 cookie pics/lights/lens.png attach direction offset \"0 -6 18\" view_offset \"10 -7 -6\" }",
		Flashlight, &f) == 1);
	Spot (&expected);
	TEST_CHECK (f.taken && Same (&f.light, &expected, 1));
}

TEST_LIST = {
	{ "valid", test_valid },
	{ "reals", test_reals },
	{ "unsigned", test_unsigned },
	{ "cookie", test_cookie },
	{ "world", test_world },
	{ "text_known", test_text_known },
	{ "round_trip", test_round_trip },
	{ "text_short", test_text_short },
	{ "entry_max", test_entry_max },
	{ "words_extra", test_words_extra },
	{ "words_bad", test_words_bad },
	{ "parse_bytes", test_parse_bytes },
	{ "parse_cookie", test_parse_cookie },
	{ "pairs_defaults", test_pairs_defaults },
	{ "pairs_keys", test_pairs_keys },
	{ "pairs_intensity", test_pairs_intensity },
	{ "pairs_numbers", test_pairs_numbers },
	{ "pairs_names", test_pairs_names },
	{ "pairs_wholes", test_pairs_wholes },
	{ "pairs_attach", test_pairs_attach },
	{ "pairs_block", test_pairs_block },
	{ "pairs_world", test_pairs_world },
	{ "pairs_world_aim", test_pairs_world_aim },
	{ "pairs_rule", test_pairs_rule },
	{ "blocks", test_blocks },
	{ "blocks_braces", test_blocks_braces },
	{ "blocks_tokens", test_blocks_tokens },
	{ "blocks_pairs", test_blocks_pairs },
	{ "blocks_not", test_blocks_not },
	{ "blocks_flashlight", test_blocks_flashlight },
	{ NULL, NULL }
};
