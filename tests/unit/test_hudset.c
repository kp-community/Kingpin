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
// unit tests of a player's HUD element set (qcommon/hudset.c, game/kp_hud.h): its rules, its room and the changes the
// server has not sent. The expected results are written from the header's rules. Each text the set reads is a heap
// copy of exactly its length, with no zero after it, so the sanitizer catches a read past its end.
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "acutest.h"
#include "../../qcommon/hudset.h"

#define	T_IMAGES	10		// the size of the level's image table the picture rules are tested against

static const hudroom_t	t_roomy = {HUD_CLIENT_KINDS, HUD_CLIENT_SOURCES, 1000, 100000, 1000000};

// a valid element of that kind, every other field at its plainest
static kp_hud_element_t T_Element (int kind)
{
	kp_hud_element_t	e;

	memset (&e, 0, sizeof(e));
	e.size = (int32_t)sizeof(e);
	e.kind = kind;
	e.colour = 0xffffffffu;
	e.text_scale = 16;
	if (kind == KP_HUD_KIND_PICTURE)
		e.picture = 1;
	return e;
}

// a heap copy of len bytes of s, no zero after them (the caller frees it)
static char *T_Copy (const char *s, size_t len)
{
	char	*copy = malloc (len ? len : 1);

	TEST_ASSERT (copy != NULL);
	memcpy (copy, s, len);
	return copy;
}

// sets a slot's text (source NUMBER, number 0) from a heap copy of exactly its length
static int T_Text (hudset_t *set, int32_t id, int slot, const char *s)
{
	size_t	len = strlen (s);
	char	*copy = T_Copy (s, len);
	int		status = HUD_SetSlot (set, id, slot, KP_HUD_SOURCE_NUMBER, 0, copy, len);

	free (copy);
	return status;
}

static int T_Set (hudset_t *set, int32_t id, int kind)
{
	kp_hud_element_t	e = T_Element (kind);

	return HUD_SetElement (set, id, &e);
}

// sends every change the set has, recording up to max of them; their count
static int T_Drain (hudset_t *set, hudchange_t *changes, int max)
{
	hudchange_t	c;
	int			n = 0;

	while (HUD_NextChange (set, &c))
	{
		TEST_ASSERT (n < 1000);
		if (n < max)
			changes[n] = c;
		n++;
		HUD_ChangeSent (set, &c);
	}
	TEST_CHECK (!HUD_NextChange (set, &c));
	return n;
}

// whether the set has a change not yet sent
static qboolean T_Pending (const hudset_t *set)
{
	hudchange_t	c;

	return HUD_NextChange (set, &c);
}

static qboolean T_Is (const hudchange_t *c, hudsend_t what, int32_t id, int slot)
{
	return c->what == what && c->id == id && (what != HUD_SEND_SLOT || c->slot == slot);
}

// a new set is empty and has the room it was given
static void test_init (void)
{
	hudroom_t	room = {HUD_CLIENT_KINDS, HUD_CLIENT_SOURCES, 2, 3, 10};
	hudset_t	set;

	HUD_Init (&set, &room, true);
	TEST_CHECK (set.numelems == 0 && !set.elems && !T_Pending (&set));
	TEST_CHECK (set.room.elements == 2 && set.room.slots == 3 && set.room.text == 10 && set.track);
	HUD_Free (&set);
}

// the element's 32-bit fields that each lie in one range, with the range the header gives
static const struct
{
	const char	*name;
	size_t		offset;
	int32_t		lo, hi;
} t_ranges[] =
{
	{ "anchor", offsetof (kp_hud_element_t, anchor), 0, 8 },
	{ "x", offsetof (kp_hud_element_t, x), -4096, 4096 },
	{ "y", offsetof (kp_hud_element_t, y), -4096, 4096 },
	{ "width", offsetof (kp_hud_element_t, width), 0, 4096 },
	{ "height", offsetof (kp_hud_element_t, height), 0, 4096 },
	{ "depth", offsetof (kp_hud_element_t, depth), 0, 255 },
	{ "align", offsetof (kp_hud_element_t, align), 0, 2 },
	{ "text_scale", offsetof (kp_hud_element_t, text_scale), 4, 64 }
};

// a TEXT element with one 32-bit field changed
static int T_FieldRule (size_t offset, int32_t value)
{
	kp_hud_element_t	e = T_Element (KP_HUD_KIND_TEXT);

	memcpy ((byte *)&e + offset, &value, sizeof(value));
	return HUD_ElementRule (&e, T_IMAGES);
}

// each range field: refused one past each end, taken at each end
static void test_element_ranges (void)
{
	size_t	i;

	for (i = 0; i < sizeof(t_ranges) / sizeof(t_ranges[0]); i++)
	{
		TEST_CASE (t_ranges[i].name);
		TEST_CHECK (T_FieldRule (t_ranges[i].offset, t_ranges[i].lo - 1) == KP_HUD_BAD_VALUE);
		TEST_CHECK (T_FieldRule (t_ranges[i].offset, t_ranges[i].lo) == KP_HUD_OK);
		TEST_CHECK (T_FieldRule (t_ranges[i].offset, t_ranges[i].hi) == KP_HUD_OK);
		TEST_CHECK (T_FieldRule (t_ranges[i].offset, t_ranges[i].hi + 1) == KP_HUD_BAD_VALUE);
	}
}

// kind, flags, picture by kind, and each column's stop and alignment
static void test_element_fields (void)
{
	kp_hud_element_t	e;
	int					kind, k;

	for (kind = KP_HUD_KIND_TEXT; kind <= KP_HUD_KIND_NUMBER; kind++)
	{
		e = T_Element (kind);
		TEST_CHECK_ (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_OK, "kind %d", kind);
	}
	e = T_Element (KP_HUD_KIND_TEXT);
	e.kind = 0;
	TEST_CHECK (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_BAD_VALUE);
	e.kind = KP_HUD_KIND_NUMBER + 1;
	TEST_CHECK (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_BAD_VALUE);

	e = T_Element (KP_HUD_KIND_TEXT);
	e.flags = KP_HUD_FLAGS;
	TEST_CHECK (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_OK);
	e.flags = 0x80u;
	TEST_CHECK (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_BAD_VALUE);
	e.flags = 0x80000000u;
	TEST_CHECK (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_BAD_VALUE);

	for (k = 0; k < KP_HUD_COLUMNS; k++)
	{
		TEST_CASE_ ("column %d", k);
		e = T_Element (KP_HUD_KIND_TABLE);
		e.column_x[k] = -4096;
		TEST_CHECK (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_OK);
		e.column_x[k] = 4096;
		TEST_CHECK (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_OK);
		e.column_x[k] = -4097;
		TEST_CHECK (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_BAD_VALUE);
		e.column_x[k] = 4097;
		TEST_CHECK (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_BAD_VALUE);
		e.column_x[k] = 0;
		e.column_align[k] = KP_HUD_ALIGN_RIGHT;
		TEST_CHECK (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_OK);
		e.column_align[k] = KP_HUD_ALIGN_RIGHT + 1;
		TEST_CHECK (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_BAD_VALUE);
		e.column_align[k] = 255;
		TEST_CHECK (HUD_ElementRule (&e, T_IMAGES) == KP_HUD_BAD_VALUE);
	}
	TEST_CASE_ (NULL);
}

static int T_PictureRule (int kind, int32_t picture)
{
	kp_hud_element_t	e = T_Element (kind);

	e.picture = picture;
	return HUD_ElementRule (&e, T_IMAGES);
}

// PICTURE needs an image of the level's table, BAR takes one or none, every other kind none
static void test_element_picture (void)
{
	static const int	none[] = {KP_HUD_KIND_TEXT, KP_HUD_KIND_TABLE, KP_HUD_KIND_LAYOUT, KP_HUD_KIND_NUMBER};
	int					i;

	TEST_CHECK (T_PictureRule (KP_HUD_KIND_PICTURE, -1) == KP_HUD_BAD_VALUE);
	TEST_CHECK (T_PictureRule (KP_HUD_KIND_PICTURE, 0) == KP_HUD_BAD_VALUE);
	TEST_CHECK (T_PictureRule (KP_HUD_KIND_PICTURE, 1) == KP_HUD_OK);
	TEST_CHECK (T_PictureRule (KP_HUD_KIND_PICTURE, T_IMAGES - 1) == KP_HUD_OK);
	TEST_CHECK (T_PictureRule (KP_HUD_KIND_PICTURE, T_IMAGES) == KP_HUD_BAD_VALUE);
	TEST_CHECK (T_PictureRule (KP_HUD_KIND_BAR, -1) == KP_HUD_BAD_VALUE);
	TEST_CHECK (T_PictureRule (KP_HUD_KIND_BAR, 0) == KP_HUD_OK);
	TEST_CHECK (T_PictureRule (KP_HUD_KIND_BAR, 1) == KP_HUD_OK);
	TEST_CHECK (T_PictureRule (KP_HUD_KIND_BAR, T_IMAGES - 1) == KP_HUD_OK);
	TEST_CHECK (T_PictureRule (KP_HUD_KIND_BAR, T_IMAGES) == KP_HUD_BAD_VALUE);
	for (i = 0; i < 4; i++)
	{
		TEST_CHECK_ (T_PictureRule (none[i], 0) == KP_HUD_OK, "kind %d", none[i]);
		TEST_CHECK_ (T_PictureRule (none[i], 1) == KP_HUD_BAD_VALUE, "kind %d", none[i]);
	}
}

// "Which slots take what", as the header writes it: each kind's slots, text, and number sources
static const struct
{
	int			kind, slots;
	qboolean	text;
	qboolean	sources[3];		// NUMBER, STAT, CLOCK
} t_slots[] =
{
	{ KP_HUD_KIND_TEXT, 256, true, { true, false, false } },
	{ KP_HUD_KIND_TABLE, 256, true, { true, false, false } },
	{ KP_HUD_KIND_LAYOUT, 256, true, { false, false, false } },
	{ KP_HUD_KIND_PICTURE, 0, false, { false, false, false } },
	{ KP_HUD_KIND_BAR, 3, false, { true, true, true } },
	{ KP_HUD_KIND_NUMBER, 1, false, { true, true, true } }
};

// one kind's slot against every (text, number, source)
static void T_SlotCase (size_t k, int slot)
{
	int		text, number, source, expect;

	for (text = 0; text < 2; text++)
	{
		for (number = 0; number < 2; number++)
		{
			for (source = 0; source < 3; source++)
			{
				expect = slot >= 0 && slot < t_slots[k].slots && (!text || t_slots[k].text)
					&& (!number || t_slots[k].sources[source]) ? KP_HUD_OK : KP_HUD_BAD_VALUE;
				TEST_CHECK_ (HUD_SlotRule (t_slots[k].kind, slot, text, number, source, 1) == expect,
					"kind %d slot %d text %d number %d source %d", t_slots[k].kind, slot, text, number, source);
			}
		}
	}
}

// every kind x slot x (text, number, source)
static void test_slot_rule (void)
{
	static const int	slots[] = {-1, 0, 1, 2, 3, 255, 256};
	size_t				k, i;

	for (k = 0; k < sizeof(t_slots) / sizeof(t_slots[0]); k++)
	{
		for (i = 0; i < sizeof(slots) / sizeof(slots[0]); i++)
			T_SlotCase (k, slots[i]);
	}
}

// kinds and sources outside their values, and the STAT range
static void test_slot_rule_limits (void)
{
	TEST_CHECK (HUD_SlotRule (0, 0, true, false, KP_HUD_SOURCE_NUMBER, 0) == KP_HUD_BAD_VALUE);
	TEST_CHECK (HUD_SlotRule (KP_HUD_KIND_NUMBER + 1, 0, false, true, KP_HUD_SOURCE_NUMBER, 0) == KP_HUD_BAD_VALUE);
	TEST_CHECK (HUD_SlotRule (KP_HUD_KIND_BAR, 0, false, true, -1, 0) == KP_HUD_BAD_VALUE);
	TEST_CHECK (HUD_SlotRule (KP_HUD_KIND_BAR, 0, false, true, KP_HUD_SOURCE_CLOCK + 1, 0) == KP_HUD_BAD_VALUE);
	TEST_CHECK (HUD_SlotRule (KP_HUD_KIND_BAR, 0, false, true, KP_HUD_SOURCE_STAT, -1) == KP_HUD_BAD_VALUE);
	TEST_CHECK (HUD_SlotRule (KP_HUD_KIND_BAR, 0, false, true, KP_HUD_SOURCE_STAT, 0) == KP_HUD_OK);
	TEST_CHECK (HUD_SlotRule (KP_HUD_KIND_BAR, 2, false, true, KP_HUD_SOURCE_STAT, KP_HUD_STATS - 1) == KP_HUD_OK);
	TEST_CHECK (HUD_SlotRule (KP_HUD_KIND_NUMBER, 0, false, true, KP_HUD_SOURCE_STAT, KP_HUD_STATS)
		== KP_HUD_BAD_VALUE);
	TEST_CHECK (HUD_SlotRule (KP_HUD_KIND_NUMBER, 0, false, true, KP_HUD_SOURCE_CLOCK, -2147483647 - 1) == KP_HUD_OK);
	TEST_CHECK (HUD_SlotRule (KP_HUD_KIND_TEXT, 0, true, true, KP_HUD_SOURCE_NUMBER, -5) == KP_HUD_OK);
}

// a room of 2 elements, 3 slots and 10 text bytes: each refused exactly one past, the refusal changing nothing
static void T_Room (qboolean track)
{
	hudroom_t			room = {HUD_CLIENT_KINDS, HUD_CLIENT_SOURCES, 2, 3, 10};
	hudset_t			set;
	const hudelem_t		*el;

	HUD_Init (&set, &room, track);
	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_PICTURE) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	TEST_CHECK (T_Set (&set, 2, KP_HUD_KIND_TABLE) == KP_HUD_OK);
	TEST_CHECK (T_Set (&set, 3, KP_HUD_KIND_TEXT) == KP_HUD_NO_ROOM);
	TEST_CHECK (set.numelems == 2 && set.used_elements == 2 && !HUD_Find (&set, 3));

	TEST_CHECK (HUD_SetSlot (&set, 1, 0, KP_HUD_SOURCE_STAT, 0, NULL, 0) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (HUD_SetSlot (&set, 1, 0, KP_HUD_SOURCE_CLOCK, 0, NULL, 0) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (T_Text (&set, 3, 0, "x") == KP_HUD_NO_ELEMENT);
	TEST_CHECK (T_Text (&set, 1, 1, "abcd") == KP_HUD_OK);		// slots 0 and 1
	TEST_CHECK (T_Text (&set, 2, 0, "efg") == KP_HUD_OK);
	TEST_CHECK (set.used_slots == 3 && set.used_text == 7);
	TEST_CHECK (T_Text (&set, 2, 1, "") == KP_HUD_NO_ROOM);
	TEST_CHECK (T_Text (&set, 1, 2, "") == KP_HUD_NO_ROOM);
	TEST_CHECK (T_Text (&set, 1, 0, "hij") == KP_HUD_OK);
	TEST_CHECK (set.used_text == 10);
	TEST_CHECK (T_Text (&set, 2, 0, "efgh") == KP_HUD_NO_ROOM);
	el = HUD_Find (&set, 2);
	TEST_CHECK (el && el->numslots == 1 && el->slots[0].len == 3 && !strcmp (el->slots[0].text, "efg"));
	TEST_CHECK (set.used_slots == 3 && set.used_text == 10);
	TEST_CHECK (T_Text (&set, 2, 0, "xy") == KP_HUD_OK);		// shrinking makes room (the client holds nothing yet)
	TEST_CHECK (set.used_text == 9);
	TEST_CHECK (HUD_SetSlot (&set, 2, 0, KP_HUD_SOURCE_NUMBER, 7, NULL, 0) == KP_HUD_OK);
	TEST_CHECK (set.used_text == 7);
	HUD_Free (&set);
}

static void test_room_client (void)
{
	T_Room (false);
}

static void test_room_server (void)
{
	T_Room (true);
}

// a change of kind empties the slots; a set of the same kind keeps them
static void test_change_kind (void)
{
	hudset_t			set;
	kp_hud_element_t	e = T_Element (KP_HUD_KIND_TEXT);
	const hudelem_t		*el;

	HUD_Init (&set, &t_roomy, false);
	TEST_CHECK (HUD_SetElement (&set, 4, &e) == KP_HUD_OK);
	TEST_CHECK (T_Text (&set, 4, 2, "abc") == KP_HUD_OK);
	e.x = 10;
	TEST_CHECK (HUD_SetElement (&set, 4, &e) == KP_HUD_OK);
	el = HUD_Find (&set, 4);
	TEST_CHECK (el && el->e.x == 10 && el->numslots == 3 && el->slots[2].len == 3);
	e.kind = KP_HUD_KIND_TABLE;
	TEST_CHECK (HUD_SetElement (&set, 4, &e) == KP_HUD_OK);
	el = HUD_Find (&set, 4);
	TEST_CHECK (el && el->e.kind == KP_HUD_KIND_TABLE && el->numslots == 0);
	TEST_CHECK (set.used_elements == 1 && set.used_slots == 0 && set.used_text == 0);
	HUD_Free (&set);
}

// bytes 0-8, 11-31 and 127 are dropped; 9, 10 and 128-255 kept, and the room counts what is kept
static void test_text_dropped_bytes (void)
{
	hudroom_t			room = {HUD_CLIENT_KINDS, HUD_CLIENT_SOURCES, 1, 1, 225};
	hudset_t			set;
	char				all[256], *copy;
	const hudelem_t		*el;
	int					i, j;
	int					same = 1;

	for (i = 0; i < 256; i++)
		all[i] = (char)i;
	copy = T_Copy (all, sizeof(all));
	HUD_Init (&set, &room, true);
	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_LAYOUT) == KP_HUD_OK);
	TEST_CHECK (HUD_SetSlot (&set, 1, 0, KP_HUD_SOURCE_NUMBER, 0, copy, sizeof(all)) == KP_HUD_OK);
	el = HUD_Find (&set, 1);
	TEST_ASSERT (el && el->numslots == 1);
	TEST_CHECK (el->slots[0].len == 225 && set.used_text == 225);
	for (i = 0, j = 0; i < 256; i++)
	{
		if (i == 9 || i == 10 || (i >= 32 && i != 127))
			same &= (byte)el->slots[0].text[j++] == i;
	}
	TEST_CHECK (same && j == 225 && el->slots[0].text[225] == 0);
	// the same bytes again change nothing; a text of dropped bytes alone is empty
	HUD_ChangeSent (&set, &(hudchange_t){HUD_SEND_ELEMENT, 1, 0});
	HUD_ChangeSent (&set, &(hudchange_t){HUD_SEND_SLOT, 1, 0});
	TEST_CHECK (!T_Pending (&set));
	TEST_CHECK (HUD_SetSlot (&set, 1, 0, KP_HUD_SOURCE_NUMBER, 0, copy, sizeof(all)) == KP_HUD_OK && !T_Pending (&set));
	TEST_CHECK (HUD_SetSlot (&set, 1, 0, KP_HUD_SOURCE_NUMBER, 0, copy, 9) == KP_HUD_OK);
	TEST_CHECK (el->slots[0].len == 0 && el->slots[0].text == NULL && T_Pending (&set));
	free (copy);
	HUD_Free (&set);
}

// a slot, length or NULL text out of bounds is refused before anything is read or written
static void test_slot_arguments (void)
{
	hudset_t		set;
	char			*copy = T_Copy ("x", 1), *longest;
	const hudelem_t	*el;

	HUD_Init (&set, &t_roomy, false);
	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	TEST_CHECK (HUD_SetSlot (&set, 1, -1, KP_HUD_SOURCE_NUMBER, 0, copy, 1) == KP_HUD_BAD_VALUE);
	TEST_CHECK (HUD_SetSlot (&set, 1, KP_HUD_SLOTS, KP_HUD_SOURCE_NUMBER, 0, copy, 1) == KP_HUD_BAD_VALUE);
	TEST_CHECK (HUD_SetSlot (&set, 1, 0, KP_HUD_SOURCE_NUMBER, 0, NULL, 1) == KP_HUD_BAD_VALUE);
	TEST_CHECK (HUD_SetSlot (&set, 1, 0, KP_HUD_SOURCE_NUMBER, 0, copy, KP_HUD_TEXT_MAX + 1) == KP_HUD_BAD_VALUE);
	TEST_CHECK (HUD_SetSlot (&set, 1, 0, -1, 0, copy, 1) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (HUD_SetSlot (&set, 1, 0, 3, 0, copy, 1) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (HUD_SetSlot (&set, 1, KP_HUD_SLOTS - 1, KP_HUD_SOURCE_NUMBER, 0, copy, 1) == KP_HUD_OK);
	TEST_CHECK (HUD_Find (&set, 1)->numslots == KP_HUD_SLOTS && set.used_slots == KP_HUD_SLOTS);
	free (copy);

	// a text of exactly KP_HUD_TEXT_MAX bytes is taken whole
	longest = malloc (KP_HUD_TEXT_MAX);
	TEST_ASSERT (longest != NULL);
	memset (longest, 'a', KP_HUD_TEXT_MAX);
	TEST_CHECK (HUD_SetSlot (&set, 1, 0, KP_HUD_SOURCE_NUMBER, 0, longest, KP_HUD_TEXT_MAX) == KP_HUD_OK);
	el = HUD_Find (&set, 1);
	TEST_CHECK (el && el->slots[0].len == KP_HUD_TEXT_MAX && el->slots[0].text[KP_HUD_TEXT_MAX] == 0);
	free (longest);
	HUD_Free (&set);
}

// a slot set from its own text keeps that text
static void test_slot_own_text (void)
{
	hudset_t		set;
	const hudelem_t	*el;

	HUD_Init (&set, &t_roomy, true);
	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_TEXT) == KP_HUD_OK && T_Text (&set, 1, 0, "abc") == KP_HUD_OK);
	el = HUD_Find (&set, 1);
	TEST_ASSERT (el != NULL);
	TEST_CHECK (HUD_SetSlot (&set, 1, 0, KP_HUD_SOURCE_NUMBER, 5, el->slots[0].text, el->slots[0].len) == KP_HUD_OK);
	TEST_CHECK (el->slots[0].number == 5 && el->slots[0].len == 3 && !strcmp (el->slots[0].text, "abc"));
	TEST_CHECK (set.used_text == 3);
	HUD_Free (&set);
}

// Shown: a kind that is not one, and a kind outside the room
static void test_shown (void)
{
	static const int	not_kinds[] = {-1, 0, 7, 40};
	hudroom_t			room = {1u << KP_HUD_KIND_TEXT, HUD_CLIENT_SOURCES, 1, 1, 1};
	hudset_t			set;
	size_t				i;

	HUD_Init (&set, &room, true);
	for (i = 0; i < sizeof(not_kinds) / sizeof(not_kinds[0]); i++)
		TEST_CHECK_ (HUD_Shown (&set, not_kinds[i]) == KP_HUD_NOT_SHOWN, "kind %d", not_kinds[i]);
	TEST_CHECK (HUD_Shown (&set, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	TEST_CHECK (HUD_Shown (&set, KP_HUD_KIND_TABLE) == KP_HUD_NOT_SHOWN);
	HUD_Free (&set);
}

// the server counts a shrunk text at the length the client holds until that slot is sent
static void test_count_shrunk_text (void)
{
	hudroom_t	room = {HUD_CLIENT_KINDS, HUD_CLIENT_SOURCES, 2, 3, 10};
	hudset_t	set;
	hudchange_t	c;

	HUD_Init (&set, &room, true);
	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	TEST_CHECK (T_Text (&set, 1, 0, "abcdefghij") == KP_HUD_OK);
	T_Drain (&set, NULL, 0);
	TEST_CHECK (T_Text (&set, 1, 0, "ab") == KP_HUD_OK);
	TEST_CHECK (set.used_text == 10);
	TEST_CHECK (T_Text (&set, 1, 1, "c") == KP_HUD_NO_ROOM);
	TEST_CHECK (HUD_NextChange (&set, &c) && T_Is (&c, HUD_SEND_SLOT, 1, 0));
	HUD_ChangeSent (&set, &c);
	TEST_CHECK (set.used_text == 2 && set.used_slots == 1);
	TEST_CHECK (T_Text (&set, 1, 1, "c") == KP_HUD_OK);
	TEST_CHECK (set.used_text == 3 && set.used_slots == 2);
	HUD_Free (&set);
}

// the server counts a removed element the client holds, and its slots, until its removal is sent
static void test_count_removed (void)
{
	hudroom_t	room = {HUD_CLIENT_KINDS, HUD_CLIENT_SOURCES, 2, 3, 10};
	hudset_t	set;
	hudchange_t	c;

	HUD_Init (&set, &room, true);
	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	TEST_CHECK (T_Set (&set, 2, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	TEST_CHECK (T_Text (&set, 1, 1, "abcdef") == KP_HUD_OK);
	T_Drain (&set, NULL, 0);
	TEST_CHECK (HUD_Remove (&set, 1) == KP_HUD_OK);
	TEST_CHECK (!HUD_Find (&set, 1) && HUD_Remove (&set, 1) == KP_HUD_NO_ELEMENT);
	TEST_CHECK (T_Text (&set, 1, 0, "x") == KP_HUD_NO_ELEMENT);
	TEST_CHECK (set.used_elements == 2 && set.used_slots == 2 && set.used_text == 6);
	TEST_CHECK (T_Set (&set, 3, KP_HUD_KIND_TEXT) == KP_HUD_NO_ROOM);
	TEST_CHECK (T_Text (&set, 2, 1, "") == KP_HUD_NO_ROOM);
	TEST_CHECK (HUD_NextChange (&set, &c) && T_Is (&c, HUD_SEND_REMOVE, 1, 0));
	HUD_ChangeSent (&set, &c);
	TEST_CHECK (set.used_elements == 1 && set.used_slots == 0 && set.used_text == 0 && set.numelems == 1);
	TEST_CHECK (!T_Pending (&set) && T_Set (&set, 3, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	HUD_Free (&set);
}

// an element the client holds is set to a new kind: its removal goes first, and the slots the client holds count
// until then
static void test_count_new_kind (void)
{
	hudroom_t	room = {HUD_CLIENT_KINDS, HUD_CLIENT_SOURCES, 2, 3, 10};
	hudset_t	set;
	hudchange_t	changes[4];

	HUD_Init (&set, &room, true);
	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	TEST_CHECK (T_Text (&set, 1, 2, "abcdefgh") == KP_HUD_OK);
	T_Drain (&set, NULL, 0);
	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_LAYOUT) == KP_HUD_OK);
	TEST_CHECK (HUD_Find (&set, 1)->numslots == 0);
	TEST_CHECK (set.used_slots == 3 && set.used_text == 8);
	TEST_CHECK (T_Text (&set, 1, 0, "123") == KP_HUD_NO_ROOM);
	TEST_CHECK (T_Text (&set, 1, 0, "12") == KP_HUD_OK);
	TEST_CHECK (set.used_slots == 3 && set.used_text == 10);
	TEST_CHECK (T_Drain (&set, changes, 4) == 3);
	TEST_CHECK (T_Is (&changes[0], HUD_SEND_REMOVE, 1, 0) && T_Is (&changes[1], HUD_SEND_ELEMENT, 1, 0)
		&& T_Is (&changes[2], HUD_SEND_SLOT, 1, 0));
	TEST_CHECK (set.used_slots == 1 && set.used_text == 2 && HUD_Find (&set, 1)->held_slots == 1);
	HUD_Free (&set);
}

// removals, then elements, then slots, each by ascending id and slot; Remove then Set sends a removal first
static void test_change_order (void)
{
	hudset_t			set;
	hudchange_t			changes[8];
	kp_hud_element_t	e = T_Element (KP_HUD_KIND_TEXT);
	int					n;

	HUD_Init (&set, &t_roomy, true);
	TEST_CHECK (T_Set (&set, 30, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	TEST_CHECK (T_Set (&set, 10, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	TEST_CHECK (T_Set (&set, 20, KP_HUD_KIND_TABLE) == KP_HUD_OK);
	TEST_CHECK (T_Text (&set, 20, 2, "c") == KP_HUD_OK);
	TEST_CHECK (T_Text (&set, 20, 0, "a") == KP_HUD_OK);
	TEST_CHECK (T_Text (&set, 10, 1, "b") == KP_HUD_OK);
	TEST_CHECK (T_Pending (&set));
	n = T_Drain (&set, changes, 8);
	TEST_CHECK (n == 6);
	TEST_CHECK (T_Is (&changes[0], HUD_SEND_ELEMENT, 10, 0) && T_Is (&changes[1], HUD_SEND_ELEMENT, 20, 0)
		&& T_Is (&changes[2], HUD_SEND_ELEMENT, 30, 0));
	TEST_CHECK (T_Is (&changes[3], HUD_SEND_SLOT, 10, 1) && T_Is (&changes[4], HUD_SEND_SLOT, 20, 0)
		&& T_Is (&changes[5], HUD_SEND_SLOT, 20, 2));

	// a set of what is already there is no change
	TEST_CHECK (T_Set (&set, 30, KP_HUD_KIND_TEXT) == KP_HUD_OK && T_Text (&set, 20, 2, "c") == KP_HUD_OK);
	TEST_CHECK (!HUD_NextChange (&set, &changes[0]));

	TEST_CHECK (T_Text (&set, 20, 0, "z") == KP_HUD_OK);
	e.depth = 3;
	TEST_CHECK (HUD_SetElement (&set, 20, &e) == KP_HUD_OK);	// TABLE to TEXT: a removal first
	TEST_CHECK (HUD_Remove (&set, 30) == KP_HUD_OK);
	TEST_CHECK (HUD_Remove (&set, 10) == KP_HUD_OK);
	TEST_CHECK (T_Set (&set, 10, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	TEST_CHECK (T_Text (&set, 10, 0, "y") == KP_HUD_OK);
	n = T_Drain (&set, changes, 8);
	TEST_CHECK_ (n == 6, "%d changes", n);
	TEST_CHECK (T_Is (&changes[0], HUD_SEND_REMOVE, 10, 0) && T_Is (&changes[1], HUD_SEND_REMOVE, 20, 0)
		&& T_Is (&changes[2], HUD_SEND_REMOVE, 30, 0));
	TEST_CHECK (T_Is (&changes[3], HUD_SEND_ELEMENT, 10, 0) && T_Is (&changes[4], HUD_SEND_ELEMENT, 20, 0)
		&& T_Is (&changes[5], HUD_SEND_SLOT, 10, 0));
	TEST_CHECK (set.numelems == 2 && set.used_elements == 2 && set.used_slots == 1 && set.used_text == 1);
	HUD_Free (&set);
}

// an element the client holds changes within its kind: one element change, no removal, its slots kept
static void test_same_kind_change (void)
{
	hudset_t			set;
	hudchange_t			changes[4];
	kp_hud_element_t	e = T_Element (KP_HUD_KIND_TEXT);
	const hudelem_t		*el;

	HUD_Init (&set, &t_roomy, true);
	TEST_CHECK (HUD_SetElement (&set, 1, &e) == KP_HUD_OK && T_Text (&set, 1, 2, "abc") == KP_HUD_OK);
	T_Drain (&set, NULL, 0);
	e.depth = 7;
	TEST_CHECK (HUD_SetElement (&set, 1, &e) == KP_HUD_OK);
	TEST_CHECK (T_Drain (&set, changes, 4) == 1 && T_Is (&changes[0], HUD_SEND_ELEMENT, 1, 0));
	el = HUD_Find (&set, 1);
	TEST_CHECK (el && el->e.depth == 7 && el->numslots == 3 && el->held_slots == 3);
	HUD_Free (&set);
}

// a change marked sent that HUD_NextChange did not give does nothing
static void test_stale_change_sent (void)
{
	hudset_t		set;
	hudchange_t		c;
	const hudelem_t	*el;

	HUD_Init (&set, &t_roomy, true);
	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	T_Drain (&set, NULL, 0);
	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_TABLE) == KP_HUD_OK);	// its removal is pending
	HUD_ChangeSent (&set, &(hudchange_t){HUD_SEND_ELEMENT, 1, 0});
	HUD_ChangeSent (&set, &(hudchange_t){HUD_SEND_ELEMENT, 9, 0});
	HUD_ChangeSent (&set, &(hudchange_t){HUD_SEND_REMOVE, 9, 0});
	el = HUD_Find (&set, 1);
	TEST_CHECK (el && el->held && el->reset && set.numelems == 1 && T_Pending (&set));
	TEST_CHECK (HUD_NextChange (&set, &c) && T_Is (&c, HUD_SEND_REMOVE, 1, 0));
	HUD_Free (&set);
}

// a slot changed and changed back is still sent once; an element set twice the same while unsent stays one change
static void test_changed_back (void)
{
	hudset_t			set;
	hudchange_t			changes[4];
	kp_hud_element_t	e = T_Element (KP_HUD_KIND_TEXT);

	HUD_Init (&set, &t_roomy, true);
	TEST_CHECK (HUD_SetElement (&set, 1, &e) == KP_HUD_OK && T_Text (&set, 1, 0, "a") == KP_HUD_OK);
	T_Drain (&set, NULL, 0);
	TEST_CHECK (T_Text (&set, 1, 0, "b") == KP_HUD_OK && T_Text (&set, 1, 0, "a") == KP_HUD_OK);
	TEST_CHECK (T_Drain (&set, changes, 4) == 1 && T_Is (&changes[0], HUD_SEND_SLOT, 1, 0));
	e.x = 4;
	TEST_CHECK (HUD_SetElement (&set, 1, &e) == KP_HUD_OK && HUD_SetElement (&set, 1, &e) == KP_HUD_OK);
	TEST_CHECK (T_Drain (&set, changes, 4) == 1 && T_Is (&changes[0], HUD_SEND_ELEMENT, 1, 0));
	HUD_Free (&set);
}

// an element the client never held leaves no change when removed; Clear keeps only those the client holds, until sent
static void test_never_held (void)
{
	hudset_t	set;
	hudchange_t	changes[4];

	HUD_Init (&set, &t_roomy, true);
	TEST_CHECK (T_Set (&set, 5, KP_HUD_KIND_TEXT) == KP_HUD_OK && T_Text (&set, 5, 3, "abc") == KP_HUD_OK);
	TEST_CHECK (HUD_Remove (&set, 5) == KP_HUD_OK);
	TEST_CHECK (!HUD_NextChange (&set, &changes[0]));
	TEST_CHECK (set.numelems == 0 && set.used_elements == 0 && set.used_slots == 0 && set.used_text == 0);

	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	T_Drain (&set, NULL, 0);
	TEST_CHECK (T_Set (&set, 2, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	HUD_Clear (&set);
	TEST_CHECK (set.numelems == 1 && !HUD_Find (&set, 1) && !HUD_Find (&set, 2));
	TEST_CHECK (T_Drain (&set, changes, 4) == 1 && T_Is (&changes[0], HUD_SEND_REMOVE, 1, 0));
	TEST_CHECK (set.numelems == 0 && set.used_elements == 0);
	HUD_Free (&set);
}

// the client's store removes at once and has nothing to send; kind 0 through Set removes
static void test_client_mode (void)
{
	hudset_t			set;
	hudchange_t			c;
	kp_hud_element_t	removal;

	memset (&removal, 0, sizeof(removal));
	HUD_Init (&set, &t_roomy, false);
	TEST_CHECK (T_Set (&set, 1, KP_HUD_KIND_TEXT) == KP_HUD_OK && T_Text (&set, 1, 0, "abc") == KP_HUD_OK);
	TEST_CHECK (T_Set (&set, 2, KP_HUD_KIND_TABLE) == KP_HUD_OK);
	TEST_CHECK (!HUD_NextChange (&set, &c));
	TEST_CHECK (HUD_SetElement (&set, 1, &removal) == KP_HUD_OK);
	TEST_CHECK (HUD_SetElement (&set, 1, &removal) == KP_HUD_NO_ELEMENT);
	TEST_CHECK (!HUD_Find (&set, 1) && set.numelems == 1 && set.used_elements == 1 && set.used_text == 0);
	TEST_CHECK (HUD_Remove (&set, 2) == KP_HUD_OK && set.numelems == 0 && set.used_elements == 0);
	TEST_CHECK (!HUD_NextChange (&set, &c));
	HUD_Free (&set);
}

// the elements stay in ascending id whatever order they are set in, and each is found
static void test_find (void)
{
	hudset_t	set;
	int			i;
	int32_t		id;
	int			ordered = 1, found = 1;

	HUD_Init (&set, &t_roomy, false);
	for (i = 0; i < 200; i++)
	{
		id = (int32_t)((i * 7919) % 200) * 3;
		TEST_CHECK (T_Set (&set, id, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	}
	TEST_CHECK (T_Set (&set, 2147483647, KP_HUD_KIND_TEXT) == KP_HUD_OK);
	TEST_CHECK (set.numelems == 201);
	for (i = 1; i < set.numelems; i++)
		ordered &= set.elems[i - 1].id < set.elems[i].id;
	for (i = 0; i < 200; i++)
		found &= HUD_Find (&set, i * 3) != NULL && HUD_Find (&set, i * 3)->id == i * 3 && !HUD_Find (&set, i * 3 + 1);
	TEST_CHECK (ordered && found);
	TEST_CHECK (HUD_Find (&set, 2147483647) && !HUD_Find (&set, -1) && !HUD_Find (&set, 600));
	HUD_Free (&set);
}

// the nine anchors on an 853 x 480 screen, a box of odd size: each edge rounded toward zero
static void test_element_box (void)
{
	static const int	left[3] = {0, 376, 752}, top[3] = {0, 214, 429};	// (853 - 101) / 2, (480 - 51) / 2
	kp_hud_element_t	e = T_Element (KP_HUD_KIND_TEXT);
	int					a, l, t;

	e.width = 101;
	e.height = 51;
	for (a = 0; a < 9; a++)
	{
		e.anchor = a;
		HUD_ElementBox (&e, 853, 480, &l, &t);
		TEST_CHECK_ (l == left[a % 3] && t == top[a / 3], "anchor %d: %d %d", a, l, t);
	}
	e.anchor = KP_HUD_ANCHOR_TOP_RIGHT;
	e.x = -3;
	e.y = 5;
	HUD_ElementBox (&e, 853, 480, &l, &t);
	TEST_CHECK (l == 749 && t == 5);
	// (853 - 2 * 500) / 2 = -73.5 and (480 - 51 - 2 * 4096) / 2 = -3881.5
	e.anchor = KP_HUD_ANCHOR_CENTRE;
	e.width = 0;
	e.x = -500;
	e.y = -4096;
	HUD_ElementBox (&e, 853, 480, &l, &t);
	TEST_CHECK_ (l == -73 && t == -3881, "%d %d", l, t);
}

// Free releases everything and leaves an empty set with no room, which a second Free accepts
static void test_free (void)
{
	hudset_t	set;
	int			i;

	HUD_Init (&set, &t_roomy, true);
	for (i = 0; i < 40; i++)
	{
		TEST_CHECK (T_Set (&set, i, KP_HUD_KIND_TEXT) == KP_HUD_OK);
		TEST_CHECK (T_Text (&set, i, i % 5, "some text") == KP_HUD_OK);
	}
	T_Drain (&set, NULL, 0);
	for (i = 0; i < 40; i += 2)
		TEST_CHECK (HUD_Remove (&set, i) == KP_HUD_OK);
	TEST_CHECK (T_Text (&set, 1, 0, "more") == KP_HUD_OK);
	HUD_Free (&set);
	TEST_CHECK (!set.elems && set.numelems == 0 && set.maxelems == 0);
	TEST_CHECK (set.used_elements == 0 && set.used_slots == 0 && set.used_text == 0);
	TEST_CHECK (set.room.kinds == 0 && set.room.elements == 0 && set.room.text == 0);
	TEST_CHECK (HUD_Shown (&set, KP_HUD_KIND_TEXT) == KP_HUD_NOT_SHOWN);
	HUD_Free (&set);
}

TEST_LIST = {
	{ "init", test_init },
	{ "element_ranges", test_element_ranges },
	{ "element_fields", test_element_fields },
	{ "element_picture", test_element_picture },
	{ "slot_rule", test_slot_rule },
	{ "slot_rule_limits", test_slot_rule_limits },
	{ "room_client", test_room_client },
	{ "room_server", test_room_server },
	{ "change_kind", test_change_kind },
	{ "text_dropped_bytes", test_text_dropped_bytes },
	{ "slot_arguments", test_slot_arguments },
	{ "slot_own_text", test_slot_own_text },
	{ "shown", test_shown },
	{ "count_shrunk_text", test_count_shrunk_text },
	{ "count_removed", test_count_removed },
	{ "count_new_kind", test_count_new_kind },
	{ "change_order", test_change_order },
	{ "same_kind_change", test_same_kind_change },
	{ "stale_change_sent", test_stale_change_sent },
	{ "changed_back", test_changed_back },
	{ "never_held", test_never_held },
	{ "client_mode", test_client_mode },
	{ "find", test_find },
	{ "element_box", test_element_box },
	{ "free", test_free },
	{ NULL, NULL }
};
