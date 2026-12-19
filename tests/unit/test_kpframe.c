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
	(void)frame;
	Log (*(char *)user);
}

static char	letters[] = "abcdefghijklmnopqrstuvwxyz";

static int Add_Letter (int i)
{
	kpframeevents_t	e = { Letter, Letter, Letter };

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
		TEST_CHECK (!strcmp (ev_log, "abc"));
	}
	Remove_All (h, 3);
}

static void test_null_members (void)
{
	kpframeevents_t	e = { NULL, NULL, Letter };
	kpframe_t	f;
	int		h;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	h = KP_FrameEventsAdd (&e, &letters[0]);
	TEST_CHECK (h > 0);
	Fire_Clear (KP_SCENEBEGIN, &f);
	TEST_CHECK (!ev_log[0]);
	Fire_Clear (KP_SCENEEND, &f);
	TEST_CHECK (!ev_log[0]);
	Fire_Clear (KP_FRAMEEND, &f);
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
	kpframeevents_t	e = { Remember, NULL, NULL };
	kpframe_t	f;
	int		h, x;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	seen_user = NULL;
	seen_frame = NULL;
	h = KP_FrameEventsAdd (&e, &x);
	KP_FrameEventsFire (KP_SCENEBEGIN, &f);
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
	Fire_Clear (KP_FRAMEEND, &f);
	TEST_CHECK (strlen (ev_log) == 16);
	TEST_CHECK (ev_log[15] == 'z');
	TEST_CHECK (ev_log[2] == 'd');
	for (i = 0; i < 16; i++)
		KP_FrameEventsRemove (h[i]);
}

static int	adder_handle;

static void Add_C (void *user, const kpframe_t *frame)
{
	kpframeevents_t	e = { Letter, Letter, Letter };

	(void)frame;
	Log (*(char *)user);
	if (!adder_handle)
		adder_handle = KP_FrameEventsAdd (&e, &letters[2]);
}

static void test_add_during_event (void)
{
	kpframeevents_t	e = { NULL, Add_C, Add_C };
	kpframe_t	f;
	int		ha, hb;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	adder_handle = 0;
	ha = KP_FrameEventsAdd (&e, &letters[0]);
	hb = Add_Letter (1);
	Fire_Clear (KP_SCENEEND, &f);
	TEST_CHECK (!strcmp (ev_log, "ab"));
	TEST_CHECK (adder_handle > 0);
	Fire_Clear (KP_SCENEEND, &f);
	TEST_CHECK (!strcmp (ev_log, "abc"));
	KP_FrameEventsRemove (ha);
	KP_FrameEventsRemove (hb);
	KP_FrameEventsRemove (adder_handle);
}

static int	victim, remove_self, self_handle;

static void Remover (void *user, const kpframe_t *frame)
{
	(void)frame;
	Log (*(char *)user);
	KP_FrameEventsRemove (victim);
	if (remove_self)
		KP_FrameEventsRemove (self_handle);
}

static void test_remove_during_event (void)
{
	kpframeevents_t	e = { Remover, Remover, Remover };
	kpframe_t	f;
	int		hb, hc;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	remove_self = 0;
	self_handle = KP_FrameEventsAdd (&e, &letters[0]);
	hb = Add_Letter (1);
	hc = Add_Letter (2);
	victim = hb;
	Fire_Clear (KP_FRAMEEND, &f);
	TEST_CHECK (!strcmp (ev_log, "ac"));
	remove_self = 1;
	victim = 0;
	Fire_Clear (KP_FRAMEEND, &f);
	TEST_CHECK (!strcmp (ev_log, "ac"));	// a runs once more, removing itself
	Fire_Clear (KP_SCENEBEGIN, &f);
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
	Fire_Clear (KP_FRAMEEND, &f);
	TEST_CHECK (strlen (ev_log) == 16);
	TEST_CHECK (ev_log[15] == 'c');
	KP_FrameEventsRemove (h2);
	Remove_All (hs, 15);
}

static void Note_Scene (void *user, const kpframe_t *frame)
{
	(void)frame;
	in_scene_seen[*(int *)user] = KP_FrameEventsInScene ();
}

static void test_in_scene (void)
{
	kpframe_t	f;
	int		ev[3] = { KP_SCENEBEGIN, KP_SCENEEND, KP_FRAMEEND };
	int		i;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	TEST_CHECK (!KP_FrameEventsInScene ());
	// one registrant at a time, for one event, told which
	for (i = 0; i < 3; i++)
	{
		kpframeevents_t	one = { NULL, NULL, NULL };
		int		h;

		if (i == 0)
			one.SceneBegin = Note_Scene;
		else if (i == 1)
			one.SceneEnd = Note_Scene;
		else
			one.FrameEnd = Note_Scene;
		h = KP_FrameEventsAdd (&one, &ev[i]);
		in_scene_seen[i] = -1;
		KP_FrameEventsFire (ev[i], &f);
		KP_FrameEventsRemove (h);
		TEST_CHECK (in_scene_seen[i] == (i < 2));
		TEST_CHECK (!KP_FrameEventsInScene ());
	}
}

static int	nested_fired;

// fires a FrameEnd from inside SceneEnd, once, as a registrant that draws a frame of its own would
static void Fire_Nested (void *user, const kpframe_t *frame)
{
	if (nested_fired++)
		return;
	KP_FrameEventsFire (KP_FRAMEEND, frame);
}

static void test_nested_event (void)
{
	kpframeevents_t	outer = { NULL, Fire_Nested, NULL };
	kpframeevents_t	note = { NULL, Note_Scene, NULL };
	kpframe_t	f;
	int		ev = KP_SCENEEND;
	int		h1, h2;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	nested_fired = 0;
	h1 = KP_FrameEventsAdd (&outer, NULL);
	h2 = KP_FrameEventsAdd (&note, &ev);
	in_scene_seen[KP_SCENEEND] = -1;
	KP_FrameEventsFire (KP_SCENEEND, &f);
	TEST_CHECK (nested_fired == 1);
	TEST_CHECK (in_scene_seen[KP_SCENEEND] == 1);	// the registrant after the nested event is still in the scene
	TEST_CHECK (!KP_FrameEventsInScene ());
	KP_FrameEventsRemove (h1);
	KP_FrameEventsRemove (h2);
}

static jmp_buf	jump;

static void Jump (void *user, const kpframe_t *frame)
{
	(void)user;
	(void)frame;
	longjmp (jump, 1);
}

static void test_reset_after_jump (void)
{
	kpframeevents_t	e = { NULL, Jump, NULL };
	kpframe_t	f;
	int		h, hc;

	Fake_Reset ();
	memset (&f, 0, sizeof(f));
	h = KP_FrameEventsAdd (&e, NULL);
	hc = Add_Letter (2);
	if (!setjmp (jump))
		KP_FrameEventsFire (KP_SCENEEND, &f);
	TEST_CHECK (KP_FrameEventsInScene () == 1);
	KP_FrameEventsReset ();
	TEST_CHECK (KP_FrameEventsInScene () == 0);
	KP_FrameEventsRemove (h);
	Fire_Clear (KP_FRAMEEND, &f);
	TEST_CHECK (!strcmp (ev_log, "c"));
	KP_FrameEventsRemove (hc);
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
	{ NULL, NULL }
};
