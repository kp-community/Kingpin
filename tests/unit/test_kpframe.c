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
// unit tests of the client's frame events (client/kpframe.c): the order of the calls, what a registrant may do during an
// event, the full table and the scene state
#include "acutest.h"
#include "fakes.h"
#include "../../client/kpframe.h"

static char		ev_log[256];
static int		in_scene_seen[KP_NUMFRAMEEVENTS];
static const kpframe_t	*seen_frame;
static void		*seen_user;

static void Log (char c)
{
	size_t	n = strlen (ev_log);

	ev_log[n] = c;
	ev_log[n + 1] = 0;
}

static void Fire_Clear (kpframeevent_t event, const kpframe_t *frame)
{
	ev_log[0] = 0;
	KP_FrameEventsFire (event, frame);
}

// a registrant that logs its letter (the user pointer is the letter)
static void Letter (void *user, const kpframe_t *frame)
{
	Log (*(char *)user);
}

static char	letters[] = "abcdefghijklmnopqrstuvwxyz";

static int Add_Letter (int i)
{
	kpframeevents_t	e = { KPFRAMEEVENTS_INIT, .SceneAssembling = Letter, .SceneAssembled = Letter, .HudDrawing = Letter };

	return KP_FrameEventsAdd (&e, &letters[i]);
}

// the same, with HudDrawing after the status display
static int Add_Letter_After (int i)
{
	kpframeevents_t	e = { KPFRAMEEVENTS_INIT, .SceneAssembling = Letter, .SceneAssembled = Letter, .HudDrawing = Letter,
		.hudside = KP_HUD_AFTERSTATUS };

	return KP_FrameEventsAdd (&e, &letters[i]);
}

static void Remove_All (int *h, int n)
{
	int		i;

	for (i = 0; i < n; i++)
		KP_FrameEventsRemove (h[i]);
}

static void test_order (void)
{
	kpframeevent_t	ev;
	int		h[3], i;
	kpframe_t	f;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	for (i = 0; i < 3; i++)
		h[i] = Add_Letter (i);
	for (ev = 0; ev < KP_NUMFRAMEEVENTS; ev++)
	{
		Fire_Clear (ev, &f);
		TEST_CHECK (!strcmp (ev_log, ev == KP_HUDDRAWING_AFTERSTATUS ? "" : "abc"));	// all three are before
	}
	Remove_All (h, 3);
}

static void test_null_members (void)
{
	kpframeevents_t	e = { KPFRAMEEVENTS_INIT, .HudDrawing = Letter };
	kpframe_t	f;
	int		h;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	h = KP_FrameEventsAdd (&e, &letters[0]);
	TEST_CHECK (h > 0);
	Fire_Clear (KP_SCENEASSEMBLING, &f);
	TEST_CHECK (!ev_log[0]);
	Fire_Clear (KP_SCENEASSEMBLED, &f);
	TEST_CHECK (!ev_log[0]);
	Fire_Clear (KP_HUDDRAWING_AFTERSTATUS, &f);
	TEST_CHECK (!ev_log[0]);
	Fire_Clear (KP_HUDDRAWING_BEFORESTATUS, &f);
	TEST_CHECK (!strcmp (ev_log, "a"));
	KP_FrameEventsRemove (h);
}

static void Remember (void *user, const kpframe_t *frame)
{
	seen_user = user;
	seen_frame = frame;
}

static void test_values_passed (void)
{
	kpframeevents_t	e = { KPFRAMEEVENTS_INIT, .SceneAssembling = Remember };
	kpframe_t	f;
	int		h, x;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	seen_user = NULL;
	seen_frame = NULL;
	h = KP_FrameEventsAdd (&e, &x);
	KP_FrameEventsFire (KP_SCENEASSEMBLING, &f);
	TEST_CHECK (seen_user == &x);
	TEST_CHECK (seen_frame == &f);
	KP_FrameEventsRemove (h);
}

static void test_full (void)
{
	int		h[64], n, i, refused;
	const char	*p;
	kpframe_t	f;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	memset (h, 0, sizeof(h));
	for (n = 0; n < 64; n++)
	{
		h[n] = Add_Letter (n % 26);
		if (!h[n])
			break;
	}
	TEST_CHECK (n == 16);
	refused = 0;
	for (p = fake_log; (p = strstr (p, "one more is not added")) != NULL; p++)
		refused++;
	TEST_CHECK (refused == 1);
	Add_Letter (0);		// one more refusal, one more line
	refused = 0;
	for (p = fake_log; (p = strstr (p, "one more is not added")) != NULL; p++)
		refused++;
	TEST_CHECK (refused == 2);

	KP_FrameEventsRemove (h[2]);
	h[2] = Add_Letter (25);
	TEST_CHECK (h[2] > 0);
	Fire_Clear (KP_HUDDRAWING_BEFORESTATUS, &f);
	TEST_CHECK (strlen (ev_log) == 16);
	TEST_CHECK (ev_log[15] == 'z');
	TEST_CHECK (ev_log[2] == 'd');
	for (i = 0; i < 16; i++)
		KP_FrameEventsRemove (h[i]);
}

static int	adder_handle;

static void Add_C (void *user, const kpframe_t *frame)
{
	kpframeevents_t	e = { KPFRAMEEVENTS_INIT, .SceneAssembling = Letter, .SceneAssembled = Letter, .HudDrawing = Letter };

	Log (*(char *)user);
	if (!adder_handle)
		adder_handle = KP_FrameEventsAdd (&e, &letters[2]);
}

static void test_add_during_event (void)
{
	kpframeevents_t	e = { KPFRAMEEVENTS_INIT, .SceneAssembled = Add_C, .HudDrawing = Add_C };
	kpframe_t	f;
	int		ha, hb;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	adder_handle = 0;
	ha = KP_FrameEventsAdd (&e, &letters[0]);
	hb = Add_Letter (1);
	Fire_Clear (KP_SCENEASSEMBLED, &f);
	TEST_CHECK (!strcmp (ev_log, "ab"));
	TEST_CHECK (adder_handle > 0);
	Fire_Clear (KP_SCENEASSEMBLED, &f);
	TEST_CHECK (!strcmp (ev_log, "abc"));
	KP_FrameEventsRemove (ha);
	KP_FrameEventsRemove (hb);
	KP_FrameEventsRemove (adder_handle);
}

static int	victim, remove_self, self_handle;

static void Remover (void *user, const kpframe_t *frame)
{
	Log (*(char *)user);
	KP_FrameEventsRemove (victim);
	if (remove_self)
		KP_FrameEventsRemove (self_handle);
}

static void test_remove_during_event (void)
{
	kpframeevents_t	e = { KPFRAMEEVENTS_INIT, .SceneAssembling = Remover, .SceneAssembled = Remover, .HudDrawing = Remover };
	kpframe_t	f;
	int		hb, hc;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	remove_self = 0;
	self_handle = KP_FrameEventsAdd (&e, &letters[0]);
	hb = Add_Letter (1);
	hc = Add_Letter (2);
	victim = hb;
	Fire_Clear (KP_HUDDRAWING_BEFORESTATUS, &f);
	TEST_CHECK (!strcmp (ev_log, "ac"));
	remove_self = 1;
	victim = 0;
	Fire_Clear (KP_HUDDRAWING_BEFORESTATUS, &f);
	TEST_CHECK (!strcmp (ev_log, "ac"));	// a runs once more, removing itself
	Fire_Clear (KP_SCENEASSEMBLING, &f);
	TEST_CHECK (!strcmp (ev_log, "c"));
	KP_FrameEventsRemove (hc);
}

static void test_handles_not_reused (void)
{
	kpframe_t	f;
	int		h1, h2, i, hs[15];

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	h1 = Add_Letter (0);
	KP_FrameEventsRemove (h1);
	for (i = 0; i < 15; i++)	// with h1 removed and 15 added the table is full again unless it compacted
		hs[i] = Add_Letter (1);
	h2 = Add_Letter (2);
	TEST_CHECK (h2 > 0 && h2 != h1);
	KP_FrameEventsRemove (h1);
	KP_FrameEventsRemove (0);
	KP_FrameEventsRemove (-1);
	KP_FrameEventsRemove (9999);
	Fire_Clear (KP_HUDDRAWING_BEFORESTATUS, &f);
	TEST_CHECK (strlen (ev_log) == 16);
	TEST_CHECK (ev_log[15] == 'c');
	KP_FrameEventsRemove (h2);
	Remove_All (hs, 15);
}

static void Note_Scene (void *user, const kpframe_t *frame)
{
	in_scene_seen[*(int *)user] = KP_FrameEventsInScene ();
}

static void test_in_scene (void)
{
	kpframe_t	f;
	int		ev[KP_NUMFRAMEEVENTS] = { KP_SCENEASSEMBLING, KP_SCENEASSEMBLED, KP_HUDDRAWING_BEFORESTATUS,
		KP_HUDDRAWING_AFTERSTATUS };
	int		i;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	TEST_CHECK (!KP_FrameEventsInScene ());
	// one registrant at a time, for one event, told which
	for (i = 0; i < KP_NUMFRAMEEVENTS; i++)
	{
		kpframeevents_t	one = { KPFRAMEEVENTS_INIT };
		int		h;

		if (i == 0)
			one.SceneAssembling = Note_Scene;
		else if (i == 1)
			one.SceneAssembled = Note_Scene;
		else
		{
			one.HudDrawing = Note_Scene;
			one.hudside = i == 2 ? KP_HUD_BEFORESTATUS : KP_HUD_AFTERSTATUS;
		}
		h = KP_FrameEventsAdd (&one, &ev[i]);
		in_scene_seen[i] = -1;
		KP_FrameEventsFire (ev[i], &f);
		KP_FrameEventsRemove (h);
		TEST_CHECK (in_scene_seen[i] == (i < 2));
		TEST_CHECK (!KP_FrameEventsInScene ());
	}
}

static int	nested_fired;

// fires a HudDrawing from inside SceneAssembled, once, as a registrant that draws a frame of its own would
static void Fire_Nested (void *user, const kpframe_t *frame)
{
	if (nested_fired++)
		return;
	KP_FrameEventsFire (KP_HUDDRAWING_BEFORESTATUS, frame);
}

static void test_nested_event (void)
{
	kpframeevents_t	outer = { KPFRAMEEVENTS_INIT, .SceneAssembled = Fire_Nested };
	kpframeevents_t	note = { KPFRAMEEVENTS_INIT, .SceneAssembled = Note_Scene };
	kpframe_t	f;
	int		ev = KP_SCENEASSEMBLED;
	int		h1, h2;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	nested_fired = 0;
	h1 = KP_FrameEventsAdd (&outer, NULL);
	h2 = KP_FrameEventsAdd (&note, &ev);
	in_scene_seen[KP_SCENEASSEMBLED] = -1;
	KP_FrameEventsFire (KP_SCENEASSEMBLED, &f);
	TEST_CHECK (nested_fired == 1);
	TEST_CHECK (in_scene_seen[KP_SCENEASSEMBLED] == 1);	// the registrant after the nested event is still in the scene
	TEST_CHECK (!KP_FrameEventsInScene ());
	KP_FrameEventsRemove (h1);
	KP_FrameEventsRemove (h2);
}

static jmp_buf	jump;

static void Jump (void *user, const kpframe_t *frame)
{
	longjmp (jump, 1);
}

static void test_reset_after_jump (void)
{
	kpframeevents_t	e = { KPFRAMEEVENTS_INIT, .SceneAssembled = Jump };
	kpframe_t	f;
	int		h, hc;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	h = KP_FrameEventsAdd (&e, NULL);
	hc = Add_Letter (2);
	if (!setjmp (jump))
		KP_FrameEventsFire (KP_SCENEASSEMBLED, &f);
	TEST_CHECK (KP_FrameEventsInScene () == 1);
	KP_FrameEventsReset ();
	TEST_CHECK (KP_FrameEventsInScene () == 0);
	KP_FrameEventsRemove (h);
	Fire_Clear (KP_HUDDRAWING_BEFORESTATUS, &f);
	TEST_CHECK (!strcmp (ev_log, "c"));
	KP_FrameEventsRemove (hc);
}

static void test_hud_sides (void)
{
	kpframe_t	f;
	int		h[3];

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	h[0] = Add_Letter (0);
	h[1] = Add_Letter_After (1);
	h[2] = Add_Letter (2);
	Fire_Clear (KP_HUDDRAWING_BEFORESTATUS, &f);
	TEST_CHECK (!strcmp (ev_log, "ac"));
	Fire_Clear (KP_HUDDRAWING_AFTERSTATUS, &f);
	TEST_CHECK (!strcmp (ev_log, "b"));
	Fire_Clear (KP_SCENEASSEMBLED, &f);
	TEST_CHECK (!strcmp (ev_log, "abc"));
	Remove_All (h, 3);
}

// registers a letter for SceneAssembled and HudDrawing with the given size and side
static int Add_Sized (int size, int hudside)
{
	kpframeevents_t	e = { KPFRAMEEVENTS_INIT, .SceneAssembled = Letter, .HudDrawing = Letter };

	e.size = size;
	e.hudside = hudside;
	return KP_FrameEventsAdd (&e, &letters[0]);
}

static int Count_Lines (const char *what)
{
	const char	*p;
	int		n = 0;

	for (p = fake_log; (p = strstr (p, what)) != NULL; p++)
		n++;
	return n;
}

#define END_OF(m)	((int)(offsetof (kpframeevents_t, m) + sizeof (((kpframeevents_t *)0)->m)))

static void test_size_refused (void)
{
	int		sizes[4], i, h;

	Fake_Reset ();
	sizes[0] = 0;
	sizes[1] = sizeof (int);
	sizes[2] = END_OF (SceneAssembling) - 1;
	sizes[3] = sizeof (kpframeevents_t) + 1;
	for (i = 0; i < 4; i++)
	{
		TEST_CHECK (Add_Sized (sizes[i], KP_HUD_BEFORESTATUS) == 0);
		TEST_CHECK (Count_Lines ("a registration of size") == i + 1);
	}
	h = Add_Sized (END_OF (SceneAssembling), KP_HUD_BEFORESTATUS);
	TEST_CHECK (h > 0);
	TEST_CHECK (Count_Lines ("a registration of size") == 4);
	KP_FrameEventsRemove (h);
}

static void test_size_limits_calls (void)
{
	kpframe_t	f;
	int		h;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	h = Add_Sized (END_OF (SceneAssembled), 7);		// HudDrawing and hudside lie past the size: not used, not checked
	TEST_CHECK (h > 0);
	Fire_Clear (KP_SCENEASSEMBLED, &f);
	TEST_CHECK (!strcmp (ev_log, "a"));
	Fire_Clear (KP_HUDDRAWING_BEFORESTATUS, &f);
	TEST_CHECK (!ev_log[0]);
	Fire_Clear (KP_HUDDRAWING_AFTERSTATUS, &f);
	TEST_CHECK (!ev_log[0]);
	KP_FrameEventsRemove (h);
}

static void test_hudside_refused (void)
{
	kpframeevents_t	e = { KPFRAMEEVENTS_INIT };
	int		h;

	Fake_Reset ();
	TEST_CHECK (Add_Sized (sizeof (kpframeevents_t), 2) == 0);
	TEST_CHECK (Count_Lines ("hudside 2 is refused") == 1);
	TEST_CHECK (Add_Sized (sizeof (kpframeevents_t), -1) == 0);
	TEST_CHECK (Count_Lines ("hudside -1 is refused") == 1);
	e.SceneAssembled = Letter;
	e.hudside = 2;		// no HudDrawing: the side is not read
	h = KP_FrameEventsAdd (&e, &letters[0]);
	TEST_CHECK (h > 0);
	TEST_CHECK (Count_Lines ("is refused (") == 2);
	KP_FrameEventsRemove (h);
}

static void test_has (void)
{
	kpframeevent_t	ev;
	int		h;

	Fake_Reset ();
	for (ev = 0; ev < KP_NUMFRAMEEVENTS; ev++)
		TEST_CHECK (!KP_FrameEventsHas (ev));
	h = Add_Letter_After (0);
	for (ev = 0; ev < KP_NUMFRAMEEVENTS; ev++)
		TEST_CHECK (KP_FrameEventsHas (ev) == (ev != KP_HUDDRAWING_BEFORESTATUS));
	KP_FrameEventsRemove (h);
	for (ev = 0; ev < KP_NUMFRAMEEVENTS; ev++)
		TEST_CHECK (!KP_FrameEventsHas (ev));
}

TEST_LIST = {
	{ "order", test_order },
	{ "null_members", test_null_members },
	{ "values_passed", test_values_passed },
	{ "full", test_full },
	{ "add_during_event", test_add_during_event },
	{ "remove_during_event", test_remove_during_event },
	{ "handles_not_reused", test_handles_not_reused },
	{ "in_scene", test_in_scene },
	{ "nested_event", test_nested_event },
	{ "reset_after_jump", test_reset_after_jump },
	{ "hud_sides", test_hud_sides },
	{ "size_refused", test_size_refused },
	{ "size_limits_calls", test_size_limits_calls },
	{ "hudside_refused", test_hudside_refused },
	{ "has", test_has },
	{ NULL, NULL }
};
