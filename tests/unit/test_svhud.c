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
// unit tests of the server's side of the HUD elements (server/sv_hud.c, game/kp_hud.h): the table it registers and
// every status of every call in the header's order, against a fake client slot and a fake set (fakes_hudset.c)
#include <limits.h>
#include <stdlib.h>
#include "acutest.h"
#include "fakes.h"
#include "fakes_hudset.h"
#include "../../server/server.h"

static hudslot_t	test_slots[3];
static hudelem_t	test_element;
static char			test_abc[] = "abc";

// the registered table, every client accepted and drawing everything, and element 7 a TEXT element whose slot 1
// holds the number 5 and slot 2 the text "abc"
static const kp_hud_draft1_t *Table (void)
{
	Fake_HudReset ();
	fake_hud_table = NULL;
	SV_HudRegister ();
	memset (test_slots, 0, sizeof(test_slots));
	test_slots[1].number = 5;
	test_slots[2].text = test_abc;
	test_slots[2].len = 3;
	memset (&test_element, 0, sizeof(test_element));
	test_element.id = 7;
	test_element.e.size = (int32_t)sizeof(test_element.e);
	test_element.e.kind = KP_HUD_KIND_TEXT;
	test_element.slots = test_slots;
	test_element.numslots = 3;
	fake_hud_element = &test_element;
	return fake_hud_table;
}

// a valid element of a kind
static kp_hud_element_t Element (int kind)
{
	kp_hud_element_t	e;

	memset (&e, 0, sizeof(e));
	e.size = (int32_t)sizeof(e);
	e.kind = kind;
	e.text_scale = 16;
	return e;
}

// the extension is registered under its name
static void test_register (void)
{
	const kp_hud_draft1_t	*t = Table ();

	TEST_CHECK (fake_hud_name && !strcmp (fake_hud_name, KP_HUD_DRAFT1));
	TEST_CHECK (t && t->Shown && t->Set && t->Text && t->Value && t->Remove && t->Clear);
}

// size is the whole table, and KP_HUD_HAS finds each of the six calls with a pointer that is not NULL, and none in a
// NULL table
static void test_table_size (void)
{
	const kp_hud_draft1_t	*t = Table ();
	const kp_hud_draft1_t	*none = NULL;

	TEST_CHECK (t->size == (int32_t)sizeof (kp_hud_draft1_t));
	TEST_CHECK (KP_HUD_HAS (t, Shown) && t->Shown);
	TEST_CHECK (KP_HUD_HAS (t, Set) && t->Set);
	TEST_CHECK (KP_HUD_HAS (t, Text) && t->Text);
	TEST_CHECK (KP_HUD_HAS (t, Value) && t->Value);
	TEST_CHECK (KP_HUD_HAS (t, Remove) && t->Remove);
	TEST_CHECK (KP_HUD_HAS (t, Clear) && t->Clear);
	TEST_CHECK (!KP_HUD_HAS (none, Shown) && !KP_HUD_HAS (none, Clear));
}

// how many of the six calls, in order, KP_HUD_HAS finds in a copy of the table cut to size; -1 when it finds a call
// after one it did not
static int Found (int32_t size)
{
	kp_hud_draft1_t	t = *Table ();
	qboolean		has[6];
	int				n = 0, i;

	t.size = size;
	has[0] = KP_HUD_HAS (&t, Shown);
	has[1] = KP_HUD_HAS (&t, Set);
	has[2] = KP_HUD_HAS (&t, Text);
	has[3] = KP_HUD_HAS (&t, Value);
	has[4] = KP_HUD_HAS (&t, Remove);
	has[5] = KP_HUD_HAS (&t, Clear);
	for (i = 0; i < 6; i++)
		if (has[i] && n++ != i)
			return -1;
	return n;
}

// a table cut short holds the calls that end within its size and no other; a size of 0 or below holds none
static void test_cut_short (void)
{
	int		n;

	for (n = 1; n <= 6; n++)
	{
		int32_t	end = (int32_t)((n + 1) * sizeof (void *));	// where call n ends (the header's layout checks)

		TEST_CHECK_ (Found (end) == n, "size %d holds %d calls", (int)end, n);
		TEST_CHECK_ (Found (end - 1) == n - 1, "size %d holds %d calls", (int)end - 1, n - 1);
	}
	TEST_CHECK (Found (0) == 0);
	TEST_CHECK (Found (-1) == 0);
}

// a client number with no accepted connection answers BAD_CLIENT whatever the arguments, and reads none of them
static void test_bad_client (void)
{
	const kp_hud_draft1_t	*t = Table ();

	fake_hud_client = KP_HUD_BAD_CLIENT;
	TEST_CHECK (t->Shown (0, 99) == KP_HUD_BAD_CLIENT);
	TEST_CHECK (t->Set (-1, -1, NULL) == KP_HUD_BAD_CLIENT);
	TEST_CHECK (t->Text (0, -1, KP_HUD_SLOTS, (const char *)(uintptr_t)1) == KP_HUD_BAD_CLIENT);	// (never read)
	TEST_CHECK (t->Value (0, -1, -1, 9, INT_MIN) == KP_HUD_BAD_CLIENT);
	TEST_CHECK (t->Remove (0, -1) == KP_HUD_BAD_CLIENT);
	TEST_CHECK (t->Clear (0) == KP_HUD_BAD_CLIENT);
	TEST_CHECK (fake_hud_calls == 0);
}

// a client that draws no elements: bad arguments are BAD_VALUE first, good ones NOT_SHOWN, and nothing is set
static void test_not_shown (void)
{
	const kp_hud_draft1_t	*t = Table ();
	kp_hud_element_t		e = Element (KP_HUD_KIND_TEXT);

	fake_hud_client = KP_HUD_NOT_SHOWN;
	TEST_CHECK (t->Shown (0, 0) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Shown (0, KP_HUD_KIND_TEXT) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (t->Set (0, -1, &e) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Set (0, 7, &e) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (t->Text (0, -1, 0, "x") == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Text (0, 7, 0, "x") == KP_HUD_NOT_SHOWN);
	TEST_CHECK (t->Value (0, -1, 0, KP_HUD_SOURCE_NUMBER, 0) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_NUMBER, 0) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (t->Remove (0, -1) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Remove (0, 7) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (t->Clear (0) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (fake_hud_calls == 0);
}

// Shown: a kind outside 1 to 6 is BAD_VALUE; a kind outside the client's room NOT_SHOWN
static void test_shown (void)
{
	const kp_hud_draft1_t	*t = Table ();

	TEST_CHECK (t->Shown (0, 0) == KP_HUD_BAD_VALUE && t->Shown (0, KP_HUD_KIND_NUMBER + 1) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Shown (0, KP_HUD_KIND_TEXT) == KP_HUD_OK && t->Shown (0, KP_HUD_KIND_NUMBER) == KP_HUD_OK);
	fake_hud_set.room.kinds = 1u << KP_HUD_KIND_TEXT;
	TEST_CHECK (t->Shown (0, KP_HUD_KIND_TEXT) == KP_HUD_OK && t->Shown (0, KP_HUD_KIND_BAR) == KP_HUD_NOT_SHOWN);
}

// Set: the id, the element and its size, then the element's rules against the level's image table, with the flags it
// does not know dropped; the set answers the rest
static void test_set (void)
{
	const kp_hud_draft1_t	*t = Table ();
	kp_hud_element_t		e = Element (KP_HUD_KIND_TEXT);

	TEST_CHECK (t->Set (0, -1, &e) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Set (0, 0, NULL) == KP_HUD_BAD_VALUE);
	fake_hud_element_rule = KP_HUD_BAD_VALUE;
	TEST_CHECK (t->Set (0, 0, &e) == KP_HUD_BAD_VALUE && fake_hud_images == FAKE_HUD_IMAGES);
	TEST_CHECK (fake_hud_calls == 0);

	fake_hud_element_rule = KP_HUD_OK;
	e.flags = KP_HUD_FLAGS_ALL | 0x80u;		// (a flag this server does not know: dropped)
	TEST_CHECK (t->Set (0, INT32_MAX, &e) == KP_HUD_OK && fake_hud_last.element.flags == KP_HUD_FLAGS_ALL);
	e.flags = 0;
	TEST_CHECK (t->Set (0, INT32_MAX, &e) == KP_HUD_OK);
	TEST_CHECK (fake_hud_calls == 2 && !strcmp (fake_hud_last.name, "element") && fake_hud_last.id == INT32_MAX);
	fake_hud_answer = KP_HUD_NO_ROOM;
	TEST_CHECK (t->Set (0, 0, &e) == KP_HUD_NO_ROOM);
	fake_hud_answer = KP_HUD_NOT_SHOWN;		// (a kind outside the room)
	TEST_CHECK (t->Set (0, 0, &e) == KP_HUD_NOT_SHOWN);
}

// Set's element is a growing record: one below the first size is refused, a negative size too; one longer than the
// server's is read up to the server's size, its tail ignored
static void test_set_size (void)
{
	static const int32_t	short_sizes[] = {-1, 0, KP_HUD_ELEMENT_SIZE_MIN - 4, KP_HUD_ELEMENT_SIZE_MIN - 1};
	const kp_hud_draft1_t	*t = Table ();
	struct
	{
		kp_hud_element_t	e;
		int32_t				tail[2];
	}						longer;
	size_t					i;

	for (i = 0; i < sizeof(short_sizes) / sizeof(short_sizes[0]); i++)
	{
		longer.e = Element (KP_HUD_KIND_TEXT);
		longer.e.size = short_sizes[i];
		TEST_CHECK_ (t->Set (0, 0, &longer.e) == KP_HUD_BAD_VALUE, "size %d", (int)short_sizes[i]);
	}
	TEST_CHECK (fake_hud_calls == 0);

	longer.e = Element (KP_HUD_KIND_TEXT);
	longer.e.x = -12;
	TEST_CHECK (t->Set (0, 1, &longer.e) == KP_HUD_OK && fake_hud_last.element.size == (int32_t)sizeof(longer.e)
		&& fake_hud_last.element.x == -12);
	longer.e.size = (int32_t)sizeof(longer);
	longer.tail[0] = longer.tail[1] = -1;
	TEST_CHECK (t->Set (0, 2, &longer.e) == KP_HUD_OK && fake_hud_last.id == 2);
	TEST_CHECK (fake_hud_last.element.size == (int32_t)sizeof(longer.e) && fake_hud_last.element.x == -12);
}

// Text: the id, the slot and the text, then NOT_SHOWN, NO_ELEMENT, what the kind takes in that slot; the slot keeps
// its number
static void test_text (void)
{
	const kp_hud_draft1_t	*t = Table ();
	char					*text = malloc (KP_HUD_TEXT_MAX + 1);	// exactly: a read past it is a sanitizer report

	TEST_ASSERT (text != NULL);
	memset (text, 'a', KP_HUD_TEXT_MAX + 1);
	TEST_CHECK (t->Text (0, 7, 0, NULL) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Text (0, 7, 0, text) == KP_HUD_BAD_VALUE);		// no zero within KP_HUD_TEXT_MAX + 1 bytes
	TEST_CHECK (t->Text (0, 7, -1, "x") == KP_HUD_BAD_VALUE && t->Text (0, 7, KP_HUD_SLOTS, "x") == KP_HUD_BAD_VALUE);
	TEST_CHECK (fake_hud_calls == 0);

	text[KP_HUD_TEXT_MAX] = 0;
	TEST_CHECK (t->Text (0, 7, KP_HUD_SLOTS - 1, text) == KP_HUD_OK);
	TEST_CHECK (fake_hud_calls == 1 && !strcmp (fake_hud_last.name, "slot") && fake_hud_last.id == 7);
	TEST_CHECK (fake_hud_last.slot == KP_HUD_SLOTS - 1 && fake_hud_last.len == KP_HUD_TEXT_MAX);
	TEST_CHECK (!memcmp (fake_hud_last.text, text, KP_HUD_TEXT_MAX));
	TEST_CHECK (fake_hud_rule.kind == KP_HUD_KIND_TEXT && fake_hud_rule.has_text && !fake_hud_rule.has_number);

	TEST_CASE ("the slot keeps its number");
	TEST_CHECK (t->Text (0, 7, 1, "") == KP_HUD_OK);
	TEST_CHECK (fake_hud_last.slot == 1 && fake_hud_last.source == KP_HUD_SOURCE_NUMBER && fake_hud_last.number == 5);
	TEST_CHECK (fake_hud_last.len == 0 && fake_hud_rule.has_text && fake_hud_rule.has_number);
	TEST_CHECK (fake_hud_rule.number == 5);

	TEST_CASE ("NO_ELEMENT before the kind's rule for the slot, and a removed element is none");
	fake_hud_calls = 0;
	fake_hud_slot_rule = KP_HUD_BAD_VALUE;
	TEST_CHECK (t->Text (0, 8, 0, "x") == KP_HUD_NO_ELEMENT);
	test_element.e.kind = 0;
	TEST_CHECK (t->Text (0, 7, 0, "x") == KP_HUD_NO_ELEMENT);
	test_element.e.kind = KP_HUD_KIND_TEXT;
	TEST_CHECK (t->Text (0, 7, 0, "x") == KP_HUD_BAD_VALUE);
	TEST_CHECK (fake_hud_calls == 0);
	fake_hud_slot_rule = KP_HUD_OK;
	fake_hud_answer = KP_HUD_NO_ROOM;
	TEST_CHECK (t->Text (0, 7, 0, "x") == KP_HUD_NO_ROOM);
	free (text);
}

// Value: the id, the slot, the source and its number, then NOT_SHOWN (a source the client does not read too),
// NO_ELEMENT, what the kind takes in that slot; the slot keeps its text
static void test_value (void)
{
	const kp_hud_draft1_t	*t = Table ();

	TEST_CHECK (t->Value (0, 7, 0, -1, 0) == KP_HUD_BAD_VALUE && t->Value (0, 7, 0, KP_HUD_SOURCE_CLOCK + 1, 0)
		== KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Value (0, 7, -1, KP_HUD_SOURCE_NUMBER, 0) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Value (0, 7, KP_HUD_SLOTS, KP_HUD_SOURCE_NUMBER, 0) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_STAT, -1) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_STAT, KP_HUD_STATS) == KP_HUD_BAD_VALUE);
	TEST_CHECK (fake_hud_calls == 0);

	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_STAT, KP_HUD_STATS - 1) == KP_HUD_OK);
	TEST_CHECK (fake_hud_last.source == KP_HUD_SOURCE_STAT && fake_hud_last.number == KP_HUD_STATS - 1);
	TEST_CHECK (fake_hud_rule.has_number && !fake_hud_rule.has_text && fake_hud_rule.source == KP_HUD_SOURCE_STAT);

	TEST_CASE ("the slot keeps its text");
	TEST_CHECK (t->Value (0, 7, 2, KP_HUD_SOURCE_NUMBER, -9) == KP_HUD_OK);
	TEST_CHECK (fake_hud_last.slot == 2 && fake_hud_last.number == -9 && fake_hud_last.len == 3);
	TEST_CHECK (!memcmp (fake_hud_last.text, "abc", 3) && fake_hud_rule.has_text && fake_hud_rule.has_number);

	TEST_CASE ("a source the client does not read: NOT_SHOWN before NO_ELEMENT");
	fake_hud_calls = 0;
	fake_hud_set.room.sources = 1u << KP_HUD_SOURCE_NUMBER;
	TEST_CHECK (t->Value (0, 8, 0, KP_HUD_SOURCE_STAT, 0) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (t->Value (0, 8, 0, KP_HUD_SOURCE_NUMBER, 0) == KP_HUD_NO_ELEMENT);
	fake_hud_slot_rule = KP_HUD_BAD_VALUE;
	TEST_CHECK (t->Value (0, 8, 0, KP_HUD_SOURCE_NUMBER, 0) == KP_HUD_NO_ELEMENT);
	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_NUMBER, 0) == KP_HUD_BAD_VALUE);
	TEST_CHECK (fake_hud_calls == 0);
}

// a clock's number counts server frames from this one: the slot keeps the level's tick, so the same target passed a
// frame later keeps the same tick; a tick outside 0 to INT32_MAX is BAD_VALUE
static void test_clock (void)
{
	const kp_hud_draft1_t	*t = Table ();

	sv.framenum = 100;
	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_CLOCK, 50) == KP_HUD_OK && fake_hud_last.number == 150);
	TEST_CHECK (fake_hud_rule.number == 150 && fake_hud_rule.source == KP_HUD_SOURCE_CLOCK);
	sv.framenum = 101;
	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_CLOCK, 49) == KP_HUD_OK && fake_hud_last.number == 150);
	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_CLOCK, -101) == KP_HUD_OK && fake_hud_last.number == 0);

	fake_hud_calls = 0;
	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_CLOCK, -102) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_CLOCK, INT32_MIN) == KP_HUD_BAD_VALUE);
	sv.framenum = INT32_MAX - 10;
	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_CLOCK, 11) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_CLOCK, INT32_MAX) == KP_HUD_BAD_VALUE);
	TEST_CHECK (fake_hud_calls == 0);
	TEST_CHECK (t->Value (0, 7, 0, KP_HUD_SOURCE_CLOCK, 10) == KP_HUD_OK && fake_hud_last.number == INT32_MAX);
}

// Remove and Clear: the set answers NO_ELEMENT and OK
static void test_remove_clear (void)
{
	const kp_hud_draft1_t	*t = Table ();

	TEST_CHECK (t->Remove (0, 7) == KP_HUD_OK && !strcmp (fake_hud_last.name, "remove") && fake_hud_last.id == 7);
	fake_hud_answer = KP_HUD_NO_ELEMENT;
	TEST_CHECK (t->Remove (0, 8) == KP_HUD_NO_ELEMENT);
	TEST_CHECK (t->Clear (0) == KP_HUD_OK && !strcmp (fake_hud_last.name, "clear") && fake_hud_calls == 3);
}

TEST_LIST = {
	{ "register", test_register },
	{ "table_size", test_table_size },
	{ "cut_short", test_cut_short },
	{ "bad_client", test_bad_client },
	{ "not_shown", test_not_shown },
	{ "shown", test_shown },
	{ "set", test_set },
	{ "set_size", test_set_size },
	{ "text", test_text },
	{ "value", test_value },
	{ "clock", test_clock },
	{ "remove_clear", test_remove_clear },
	{ NULL, NULL }
};
