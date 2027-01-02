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
#include "../../qcommon/hudstat.h"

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
	TEST_CHECK (t && t->Shown && t->Set && t->Text && t->Value && t->Remove && t->Clear && t->Bind);
}

// size is the whole table, and KP_HUD_HAS finds each of the seven calls with a pointer that is not NULL, and none in a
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
	TEST_CHECK (KP_HUD_HAS (t, Bind) && t->Bind);
	TEST_CHECK (!KP_HUD_HAS (none, Shown) && !KP_HUD_HAS (none, Clear));
}

// how many of the seven calls, in order, KP_HUD_HAS finds in a copy of the table cut to size; -1 when it finds a call
// after one it did not
static int Found (int32_t size)
{
	kp_hud_draft1_t	t = *Table ();
	qboolean		has[7];
	int				n = 0, i;

	t.size = size;
	has[0] = KP_HUD_HAS (&t, Shown);
	has[1] = KP_HUD_HAS (&t, Set);
	has[2] = KP_HUD_HAS (&t, Text);
	has[3] = KP_HUD_HAS (&t, Value);
	has[4] = KP_HUD_HAS (&t, Remove);
	has[5] = KP_HUD_HAS (&t, Clear);
	has[6] = KP_HUD_HAS (&t, Bind);
	for (i = 0; i < 7; i++)
		if (has[i] && n++ != i)
			return -1;
	return n;
}

// a table cut short holds the calls that end within its size and no other; a size of 0 or below holds none
static void test_cut_short (void)
{
	int		n;

	for (n = 1; n <= 7; n++)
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

// a meter: stat 15 in movement type 17 shows one of 64 pictures from image 2, by float word 12 of the record
static kp_hud_binding_t Meter (void)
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

// a speedometer: stat 15 in movement type 0 shows the speed across the ground as a number
static kp_hud_binding_t Speed (void)
{
	kp_hud_binding_t	b;

	memset (&b, 0, sizeof(b));
	b.size = (int32_t)sizeof(b);
	b.stat = 15;
	b.source = KP_HUD_BIND_SOURCE_SPEED;
	b.kind = KP_HUD_BIND_KIND_NUMBER;
	b.factor = 1;
	return b;
}

// a module of 40 words, 24 of them floats, that runs movement types 0 and 17
static void Module (void)
{
	fake_hud_module = true;
	fake_module_words = 40;
	fake_module_floats = 24;
	fake_module_modes = 1u << 0 | 1u << 17;
}

// the binding number is checked first, with or without a record, and nothing is sent
static void test_bind_number (void)
{
	const kp_hud_draft1_t	*t = Table ();
	kp_hud_binding_t		b = Speed ();

	TEST_CHECK (t->Bind (-1, &b) == KP_HUD_BAD_VALUE && t->Bind (KP_HUD_BINDINGS, &b) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Bind (-1, NULL) == KP_HUD_BAD_VALUE && t->Bind (INT32_MIN, NULL) == KP_HUD_BAD_VALUE);
	TEST_CHECK (t->Bind (INT32_MAX, NULL) == KP_HUD_BAD_VALUE);
	fake_bind_declared = 0;
	TEST_CHECK (t->Bind (-1, NULL) == KP_HUD_BAD_VALUE && t->Bind (KP_HUD_BINDINGS, &b) == KP_HUD_BAD_VALUE);
	fake_bind_declared = 1;
	TEST_CHECK (t->Bind (0, &b) == KP_HUD_OK && t->Bind (KP_HUD_BINDINGS - 1, NULL) == KP_HUD_OK);
	TEST_CHECK (fake_bind_sent == 1 && fake_bind_last == 0);
}

// the record is a growing one: a size below the first is refused (a negative one too), the server's size and a longer
// one are read up to the server's size, and the rest of the record is not read
static void test_bind_size (void)
{
	static const int32_t	short_sizes[] = {INT32_MIN, -1, 0, 4,
		KP_HUD_BINDING_SIZE_MIN - 4, KP_HUD_BINDING_SIZE_MIN - 1};
	const kp_hud_draft1_t	*t = Table ();
	struct
	{
		kp_hud_binding_t	b;
		int32_t				tail[2];
	}						longer;
	kp_hud_binding_t		held;
	size_t					i;

	fake_bind_declared = 0;
	for (i = 0; i < sizeof(short_sizes) / sizeof(short_sizes[0]); i++)
	{
		longer.b = Speed ();
		longer.b.size = short_sizes[i];
		TEST_CHECK_ (t->Bind (0, &longer.b) == KP_HUD_BAD_VALUE, "size %d", (int)short_sizes[i]);
	}
	TEST_CHECK (fake_bind_sent == 0 && !SV_HudBinding (0, &held));
	fake_bind_declared = 1;

	longer.b = Speed ();
	longer.b.factor = 2;
	longer.tail[0] = longer.tail[1] = -1;
	TEST_CHECK (t->Bind (0, &longer.b) == KP_HUD_OK && SV_HudBinding (0, &held));
	TEST_CHECK (held.size == (int32_t)sizeof(held) && held.factor == 2);
	longer.b.size = (int32_t)sizeof(longer);
	longer.b.factor = 3;
	longer.b.stat = 14;
	TEST_CHECK (t->Bind (1, &longer.b) == KP_HUD_OK && SV_HudBinding (1, &held));
	TEST_CHECK (held.size == (int32_t)sizeof(held) && held.factor == 3 && held.hold == 0);
	longer.b.size = (int32_t)sizeof(longer.b) + 3;		// not a whole member more
	longer.b.factor = 4;
	longer.b.stat = 13;
	TEST_CHECK (t->Bind (2, &longer.b) == KP_HUD_OK && SV_HudBinding (2, &held) && held.factor == 4);
}

// the rules that need no module come first (with the level's image table's size), then NOT_SHOWN, and a refused record
// changes nothing
static void test_bind_rule (void)
{
	const kp_hud_draft1_t	*t = Table ();
	kp_hud_binding_t		b = Speed (), held;

	b.stat = KP_HUD_STATS;
	fake_bind_declared = 0;
	TEST_CHECK (t->Bind (0, &b) == KP_HUD_BAD_VALUE);
	b = Speed ();
	b.index = 2;
	TEST_CHECK (t->Bind (0, &b) == KP_HUD_BAD_VALUE);
	b = Meter ();
	b.base = FAKE_HUD_IMAGES - 64;		// the top picture (with a limit, base + levels) must be below the image table
	TEST_CHECK (t->Bind (0, &b) == KP_HUD_BAD_VALUE);
	b.limit = 0;							// (then base + levels - 1 is)
	TEST_CHECK (t->Bind (0, &b) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (fake_bind_sent == 0 && !SV_HudBinding (0, &held));
}

// NOT_SHOWN: the server has no KPNP or declared the level without the table (0), or has not declared it yet and its
// tables have no room; a level not declared yet with room, and one declared with the table, take the binding
static void test_bind_not_shown (void)
{
	const kp_hud_draft1_t	*t = Table ();
	kp_hud_binding_t		b = Speed (), held;

	fake_bind_declared = 0;
	TEST_CHECK (t->Bind (0, &b) == KP_HUD_NOT_SHOWN && t->Bind (0, NULL) == KP_HUD_NOT_SHOWN);
	TEST_CHECK (fake_tables_fit_calls == 0 && fake_bind_sent == 0);
	fake_bind_declared = -1;
	fake_tables_fit = false;
	fake_layout_entries = 9;
	TEST_CHECK (t->Bind (0, &b) == KP_HUD_NOT_SHOWN && fake_tables_fit_calls == 1 && !SV_HudBinding (0, &held));
	TEST_CHECK (fake_tables_fit_entries == 9);		// asked with the level's layouts
	fake_tables_fit = true;
	TEST_CHECK (t->Bind (0, &b) == KP_HUD_OK && fake_tables_fit_calls == 2 && SV_HudBinding (0, &held));
	fake_bind_declared = 1;
	TEST_CHECK (t->Bind (1, &b) == KP_HUD_BAD_VALUE);	// (the stat and the type of binding 0)
	b.stat = 14;
	TEST_CHECK (t->Bind (1, &b) == KP_HUD_OK && fake_tables_fit_calls == 2);

	TEST_CASE ("NOT_SHOWN comes before the module's statuses");
	fake_bind_declared = 0;
	b = Meter ();
	TEST_CHECK (t->Bind (2, &b) == KP_HUD_NOT_SHOWN);
}

// a record source needs the server's module (NO_MODULE), a type it runs and a word of the right kind of its record
// (BAD_VALUE); SPEED needs none of it
static void test_bind_module (void)
{
	const kp_hud_draft1_t	*t = Table ();
	kp_hud_binding_t		b = Meter ();

	TEST_CHECK (t->Bind (0, &b) == KP_HUD_NO_MODULE);
	b.source = KP_HUD_BIND_SOURCE_RECORD_INT;
	TEST_CHECK (t->Bind (0, &b) == KP_HUD_NO_MODULE);
	b = Speed ();
	TEST_CHECK (t->Bind (0, &b) == KP_HUD_OK);
	b = Meter ();
	b.mode = 0;							// the stat and type binding 0 holds: NO_MODULE still comes first
	TEST_CHECK (t->Bind (1, &b) == KP_HUD_NO_MODULE);
	fake_hud_module = true;				// a module that runs type 17 and has no state record: BAD_VALUE
	fake_module_modes = 1u << 17;
	b = Meter ();
	TEST_CHECK (t->Bind (1, &b) == KP_HUD_BAD_VALUE);

	Module ();
	b = Meter ();
	b.mode = 3;
	TEST_CHECK (t->Bind (1, &b) == KP_HUD_BAD_VALUE);
	b.mode = 17;
	b.index = 23;						// the last float word
	TEST_CHECK (t->Bind (1, &b) == KP_HUD_OK);
	b.index = 24;
	b.mode = 0;
	TEST_CHECK (t->Bind (2, &b) == KP_HUD_BAD_VALUE);
	b.source = KP_HUD_BIND_SOURCE_RECORD_INT;	// the integer words count from 0 and there are 16
	b.stat = 14;
	b.index = 15;
	TEST_CHECK (t->Bind (2, &b) == KP_HUD_OK);
	b.index = 16;
	TEST_CHECK (t->Bind (3, &b) == KP_HUD_BAD_VALUE);
	b = Speed ();
	b.mode = 5;							// SPEED runs in any type, module or none
	b.stat = 13;
	TEST_CHECK (t->Bind (3, &b) == KP_HUD_OK);
	fake_module_floats = 40;			// no integer words
	b = Meter ();
	b.source = KP_HUD_BIND_SOURCE_RECORD_INT;
	b.index = 0;
	b.stat = 12;
	TEST_CHECK (t->Bind (4, &b) == KP_HUD_BAD_VALUE);
}

// one binding of a stat in a movement type: a second number with the same pair is BAD_VALUE, the same number again (a
// change) is not, and another type or another stat is not
static void test_bind_duplicate (void)
{
	const kp_hud_draft1_t	*t = Table ();
	kp_hud_binding_t		b = Speed (), held;

	b.stat = 0;							// an empty slot's stat and type: taken by no binding
	TEST_CHECK (t->Bind (3, &b) == KP_HUD_OK && t->Bind (4, &b) == KP_HUD_BAD_VALUE);
	b.stat = 15;
	TEST_CHECK (t->Bind (7, &b) == KP_HUD_OK);
	TEST_CHECK (t->Bind (8, &b) == KP_HUD_BAD_VALUE);
	b.factor = 2;
	TEST_CHECK (t->Bind (7, &b) == KP_HUD_OK && fake_bind_sent == 3);
	b.mode = 1;
	TEST_CHECK (t->Bind (8, &b) == KP_HUD_OK);
	TEST_CHECK (t->Bind (7, &b) == KP_HUD_BAD_VALUE && SV_HudBinding (7, &held) && held.mode == 0 && held.factor == 2);

	TEST_CASE ("a number freed leaves its pair free");
	TEST_CHECK (t->Bind (8, NULL) == KP_HUD_OK);
	TEST_CHECK (t->Bind (9, &b) == KP_HUD_OK);
}

// a change calls SV_KpnpHudBinding once; the same record again, or emptying an empty binding, calls it no more
static void test_bind_send (void)
{
	const kp_hud_draft1_t	*t = Table ();
	kp_hud_binding_t		b = Speed (), held;

	TEST_CHECK (t->Bind (5, &b) == KP_HUD_OK && fake_bind_sent == 1 && fake_bind_last == 5);
	TEST_CHECK (SV_HudBinding (5, &held) && held.size == b.size && held.stat == 15 && held.source == b.source
		&& held.kind == b.kind && held.factor == 1);
	TEST_CHECK (t->Bind (5, &b) == KP_HUD_OK && fake_bind_sent == 1);
	b.hold = 0;
	b.factor = 0.5f;
	TEST_CHECK (t->Bind (5, &b) == KP_HUD_OK && fake_bind_sent == 2 && SV_HudBinding (5, &held) && held.factor == 0.5f);
	TEST_CHECK (t->Bind (6, NULL) == KP_HUD_OK && fake_bind_sent == 2);
	TEST_CHECK (t->Bind (5, NULL) == KP_HUD_OK && fake_bind_sent == 3 && fake_bind_last == 5
		&& !SV_HudBinding (5, &held));
	TEST_CHECK (t->Bind (5, NULL) == KP_HUD_OK && fake_bind_sent == 3);
	TEST_CHECK (!SV_HudBinding (-1, &held) && !SV_HudBinding (KP_HUD_BINDINGS, &held));
}

// binding 0 becomes b, which differs from what it held in member alone: sent once, and not again for the same record
static void Rebind (const kp_hud_draft1_t *t, const kp_hud_binding_t *b, const char *member)
{
	const int	sent = fake_bind_sent;

	TEST_CHECK_ (t->Bind (0, b) == KP_HUD_OK && fake_bind_sent == sent + 1, "%s", member);
	TEST_CHECK_ (t->Bind (0, b) == KP_HUD_OK && fake_bind_sent == sent + 1, "%s again", member);
}

// a change of any one member of the record is a change, so no member is left out of the comparison
static void test_bind_members (void)
{
	const kp_hud_draft1_t	*t = Table ();
	kp_hud_binding_t		b = Meter ();

	Module ();
	TEST_CHECK (t->Bind (0, &b) == KP_HUD_OK && fake_bind_sent == 1);
	b.stat = 14;
	Rebind (t, &b, "stat");
	b.mode = 0;
	Rebind (t, &b, "mode");
	b.index = 11;
	Rebind (t, &b, "index");
	b.source = KP_HUD_BIND_SOURCE_RECORD_INT;		// index 11 is an integer word of the module too
	Rebind (t, &b, "source");
	b.factor = 32;
	Rebind (t, &b, "factor");
	b.base = 3;
	Rebind (t, &b, "base");
	b.levels = 32;
	Rebind (t, &b, "levels");
	b.limit = 0;
	Rebind (t, &b, "limit");
	b.hold = 0.5f;
	Rebind (t, &b, "hold");
	b.kind = KP_HUD_BIND_KIND_NUMBER;
	b.levels = 0;
	b.hold = 0;
	b.base = 0;
	Rebind (t, &b, "kind");
}

// the bindings belong to the level: the next level starts with none, and a stat and type the last one bound are
// free again
static void test_bind_level (void)
{
	const kp_hud_draft1_t	*t = Table ();
	kp_hud_binding_t		b = Speed (), held;

	TEST_CHECK (t->Bind (0, &b) == KP_HUD_OK && t->Bind (1023, &b) == KP_HUD_BAD_VALUE);
	b.stat = 1;
	TEST_CHECK (t->Bind (1023, &b) == KP_HUD_OK && SV_HudBinding (1023, &held));
	sv.lev++;
	TEST_CHECK (!SV_HudBinding (0, &held) && !SV_HudBinding (1023, &held));
	b.stat = 15;
	TEST_CHECK (t->Bind (1, &b) == KP_HUD_OK && !SV_HudBinding (0, &held) && SV_HudBinding (1, &held));
	sv.lev++;
	TEST_CHECK (t->Bind (1, NULL) == KP_HUD_OK && fake_bind_sent == 3);	// (emptied by the level: the same as none)
}

// the table's entries are the library's when it looked the extension up and the tables have room, else none; its share
// of the budget is its entries and their longest values, only once the library looked the extension up
static void test_bind_entries (void)
{
	int64_t		entries, bytes;

	Table ();
	TEST_CHECK (SV_HudBindingEntries () == KP_HUD_BINDINGS && fake_tables_fit_calls == 1);
	fake_tables_fit = false;
	TEST_CHECK (SV_HudBindingEntries () == 0);
	fake_tables_fit = true;
	SV_HudTableReserve (&entries, &bytes);
	TEST_CHECK (entries == KP_HUD_BINDINGS && bytes == (int64_t)KP_HUD_BINDINGS * HUDSTAT_TEXT_LONGEST);
	fake_hud_requested = false;
	TEST_CHECK (SV_HudBindingEntries () == 0);
	SV_HudTableReserve (&entries, &bytes);
	TEST_CHECK (entries == 0 && bytes == 0);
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
	{ "bind_number", test_bind_number },
	{ "bind_size", test_bind_size },
	{ "bind_rule", test_bind_rule },
	{ "bind_not_shown", test_bind_not_shown },
	{ "bind_module", test_bind_module },
	{ "bind_duplicate", test_bind_duplicate },
	{ "bind_send", test_bind_send },
	{ "bind_members", test_bind_members },
	{ "bind_level", test_bind_level },
	{ "bind_entries", test_bind_entries },
	{ NULL, NULL }
};
