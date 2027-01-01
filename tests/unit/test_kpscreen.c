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
// unit tests of the client's screen layers (client/kpscreen.c): registration, the stack, where input goes, the
// release or cancel of every press, and what a layer may do from its own calls
#include "acutest.h"
#include "../../client/client.h"
#include "fakes.h"

// what kpscreen.c reads of the client
client_static_t	cls;
viddef_t		viddef;
refexport_t		re;
static float	menu_scale = 1;
static float	scales_set[8];
static int		num_scales_set;

// the platform's pointer: a position in window pixels, or not known
static qboolean	pointer_known;
static float	pointer_px, pointer_py;

qboolean IN_PointerPosition (float *x, float *y)
{
	*x = pointer_px;
	*y = pointer_py;
	return pointer_known;
}

float SCR_MenuScale (void)
{
	return menu_scale;
}

// the console's scale, and the top of the chat lines in pixels (-1: none drawn apart from the notify lines)
static float	con_scale_now = 1;
static int		chat_top_px;
static int		chat_top_none = 1;		// the chat is part of the notify lines

float SCR_ConScale (void)
{
	return con_scale_now;
}

int Con_ChatTopY (int *y)
{
	if (chat_top_none)
		return 0;
	*y = chat_top_px;
	return 1;
}

// the registered commands: the names the test sets (a list ending in NULL)
static const char	*const *known_commands;

qboolean Cmd_Exists (char *name)
{
	int		i;

	for (i = 0; known_commands && known_commands[i]; i++)
	{
		if (!strcmp (known_commands[i], name))
			return true;
	}
	return false;
}

static void Set2DScale (float s)
{
	if (num_scales_set < 8)
		scales_set[num_scales_set++] = s;
}

// each call a layer gets is logged as its letter (the user pointer is the letter), what came and its key or values
static char		ev_log[512];
static kpscreen_t	seen_screen;

static void Log (const char *fmt, ...)
{
	va_list	ap;
	size_t	n = strlen (ev_log);

	va_start (ap, fmt);
	vsnprintf (ev_log + n, sizeof(ev_log) - n, fmt, ap);
	va_end (ap);
}

static char	letters[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";

static void Drawing (void *user, const kpscreen_t *screen)
{
	Log ("%cd ", *(char *)user);
	seen_screen = *screen;
}

static int	pressed_answer = 1;		// what Pressed answers: 1 takes the key, 0 declines it

static const char	*declining = "";	// the layers (their letters) that decline whatever pressed_answer is

static int Pressed (void *user, int key, int repeat)
{
	Log ("%cp%d.%d ", *(char *)user, key, repeat);
	return strchr (declining, *(char *)user) ? 0 : pressed_answer;
}

static void Released (void *user, int key)
{
	Log ("%cr%d ", *(char *)user, key);
}

static void Cancelled (void *user, int key)
{
	Log ("%cc%d ", *(char *)user, key);
}

static void Typed (void *user, int c)
{
	Log ("%ct%c ", *(char *)user, c);
}

static void Moved (void *user, float dx, float dy, float x, float y)
{
	Log ("%cm%g,%g,%g,%g ", *(char *)user, dx, dy, x, y);
}

static void Popped (void *user)
{
	Log ("%cx ", *(char *)user);
}

static const kpscreenlayer_t	full = { KPSCREENLAYER_INIT, .LayerDrawing = Drawing, .KeyPressed = Pressed,
	.KeyReleased = Released, .KeyCancelled = Cancelled, .CharacterTyped = Typed, .MouseMoved = Moved,
	.LayerPopped = Popped };

static int Add_Letter (int i)
{
	return KP_ScreenLayerAdd (&full, &letters[i]);
}

static void Start (void)
{
	Fake_Reset ();
	KP_ScreenLayersClear (1);
	memset (&cls, 0, sizeof(cls));
	memset (&re, 0, sizeof(re));
	re.Set2DScale = Set2DScale;
	viddef.width = 640;
	viddef.height = 480;
	menu_scale = 1;
	num_scales_set = 0;
	ev_log[0] = 0;
	pressed_answer = 1;
	declining = "";
}

// how many times the fake log has the text
static int Count_Lines (const char *what)
{
	const char	*p;
	int		n = 0;

	for (p = fake_log; (p = strstr (p, what)) != NULL; p++)
		n++;
	return n;
}

static void Remove_All (const int *h, int n)
{
	int		i;

	for (i = 0; i < n; i++)
		KP_ScreenLayerRemove (h[i]);
}

static void test_registration (void)
{
	kpscreenlayer_t	l = full;
	int		h[17], i;

	Start ();
	l.size = (int)offsetof (kpscreenlayer_t, LayerDrawing);
	TEST_CHECK (KP_ScreenLayerAdd (&l, NULL) == 0);
	TEST_CHECK (strstr (fake_log, "size") != NULL);
	l.size = (int)sizeof(l) + 4;
	TEST_CHECK (KP_ScreenLayerAdd (&l, NULL) == 0);

	// sixteen modules' layers, the seventeenth refused; upstream's still taken
	for (i = 0; i < 16; i++)
	{
		h[i] = Add_Letter (i);
		TEST_CHECK (h[i] > 0);
		TEST_CHECK (i == 0 || h[i] > h[i - 1]);
	}
	TEST_CHECK (Add_Letter (16) == 0);
	TEST_CHECK (strstr (fake_log, "holds 16") != NULL);
	h[16] = KP_ScreenLayerAddUpstream (&full, &letters[16]);
	TEST_CHECK (h[16] > h[15]);
	Remove_All (h, 17);

	// a freed entry is taken again, with a new handle; the old handle is no longer a layer
	i = Add_Letter (0);
	TEST_CHECK (i > h[16]);
	TEST_CHECK (KP_ScreenLayerPush (h[0], KP_POINTER_SYSTEM) == 0);
	KP_ScreenLayerRemove (i);
}

// a registration as a module built before the input calls: only LayerDrawing lies within its size
static void test_short_registration (void)
{
	kpscreenlayer_t	l = full;
	int		h;

	Start ();
	l.size = (int)(offsetof (kpscreenlayer_t, LayerDrawing) + sizeof(l.LayerDrawing));
	h = KP_ScreenLayerAdd (&l, &letters[0]);
	TEST_CHECK (h > 0);
	TEST_CHECK (KP_ScreenLayerPush (h, KP_POINTER_OWN) == 1);
	KP_ScreenLayersKey ('k', 1, 0);
	KP_ScreenLayersKey ('k', 0, 0);
	KP_ScreenLayersCharacter ('k');
	KP_ScreenLayersMouse (1, 2, 0, 0);
	KP_ScreenLayersDraw ();
	KP_ScreenLayerPop (h);
	TEST_CHECK (strcmp (ev_log, "ad ") == 0);
	TEST_MSG ("log: %s", ev_log);
	KP_ScreenLayerRemove (h);
}

static void test_stack (void)
{
	int		a, b, c;

	Start ();
	a = Add_Letter (0);
	b = Add_Letter (1);
	c = Add_Letter (2);
	TEST_CHECK (KP_ScreenLayerDepth () == 0);
	TEST_CHECK (KP_ScreenLayerPointer () == KP_POINTER_GAME);

	// a module's layer cannot take the game's mouse; upstream's can
	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_GAME) == 0);
	TEST_CHECK (KP_ScreenLayerPush (a, 3) == 0);
	TEST_CHECK (KP_ScreenLayerDepth () == 0);
	TEST_CHECK (cls.key_dest == key_game);

	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_SYSTEM) == 1);
	TEST_CHECK (cls.key_dest == key_menu);
	TEST_CHECK (KP_ScreenLayerPush (b, KP_POINTER_OWN) == 1);
	TEST_CHECK (KP_ScreenLayerPush (c, KP_POINTER_SYSTEM) == 1);
	TEST_CHECK (KP_ScreenLayerDepth () == 3);
	TEST_CHECK (KP_ScreenLayerTop () == c && KP_ScreenLayerOnTop (c) && !KP_ScreenLayerOnTop (a));
	TEST_CHECK (KP_ScreenLayerStacked (a) && KP_ScreenLayerStacked (b));

	// pushed again, a comes back to the top: c then b are popped
	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_OWN) == 1);
	TEST_CHECK (strcmp (ev_log, "cx bx ") == 0);
	TEST_MSG ("log: %s", ev_log);
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && KP_ScreenLayerPointer () == KP_POINTER_OWN);

	// a pop below the top leaves the top as it is
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM);
	ev_log[0] = 0;
	KP_ScreenLayerPop (a);
	TEST_CHECK (strcmp (ev_log, "ax ") == 0);
	TEST_CHECK (KP_ScreenLayerTop () == b && KP_ScreenLayerDepth () == 1);
	KP_ScreenLayerPop (a);		// not on the stack: nothing
	KP_ScreenLayerPop (b);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game);
	TEST_CHECK (KP_ScreenLayerTop () == 0 && !KP_ScreenLayerOnTop (0));

	// a removed layer leaves the stack without LayerPopped
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM);
	ev_log[0] = 0;
	KP_ScreenLayerRemove (b);
	TEST_CHECK (ev_log[0] == 0);
	TEST_CHECK (KP_ScreenLayerTop () == a);
	KP_ScreenLayersClear (1);
	TEST_CHECK (strcmp (ev_log, "ax ") == 0);
	TEST_CHECK (cls.key_dest == key_game);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (c);
}

static void test_full_stack (void)
{
	int		h[17], i;

	Start ();
	for (i = 0; i < 17; i++)
		h[i] = i < 16 ? Add_Letter (i) : KP_ScreenLayerAddUpstream (&full, &letters[i]);
	for (i = 0; i < 16; i++)
		TEST_CHECK (KP_ScreenLayerPush (h[i], KP_POINTER_SYSTEM) == 1);
	ev_log[0] = 0;
	KP_ScreenLayersKey ('k', 1, 0);		// held by the top while the push is refused
	TEST_CHECK (KP_ScreenLayerPush (h[16], KP_POINTER_GAME) == 0);
	TEST_CHECK (strstr (fake_log, "more than 16") != NULL);
	TEST_CHECK (strchr (ev_log, 'c') == NULL);		// no KeyCancelled: nothing changed
	TEST_CHECK (KP_ScreenLayerTop () == h[15]);
	KP_ScreenLayersKey ('k', 0, 0);
	TEST_CHECK (strcmp (ev_log, va ("%cp107.0 %cr107 ", letters[15], letters[15])) == 0);		// the release reached it
	TEST_MSG ("log: %s", ev_log);
	KP_ScreenLayersClear (1);
	Remove_All (h, 17);
}

// every press the top layer received gets its release or a cancel
static void test_keys (void)
{
	int		a, b;

	Start ();
	a = Add_Letter (0);
	b = Add_Letter (1);

	// no layer: nothing is called
	KP_ScreenLayersKey ('k', 1, 0);
	KP_ScreenLayersCharacter ('k');
	KP_ScreenLayersMouse (1, 1, 1, 1);
	KP_ScreenLayersDraw ();
	TEST_CHECK (ev_log[0] == 0);

	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayersKey ('k', 1, 0);
	KP_ScreenLayersKey ('k', 1, 1);
	KP_ScreenLayersKey ('k', 0, 0);
	KP_ScreenLayersKey ('k', 0, 0);		// a second release: not the layer's
	KP_ScreenLayersKey ('j', 0, 0);		// pressed for the game: not the layer's
	KP_ScreenLayersKey (-1, 1, 0);		// not a key
	KP_ScreenLayersKey (256, 1, 0);
	TEST_CHECK (strcmp (ev_log, "ap107.0 ap107.1 ar107 ") == 0);
	TEST_MSG ("log: %s", ev_log);

	// another layer pushed over it: its keys are cancelled, and the release goes to nobody
	ev_log[0] = 0;
	KP_ScreenLayersKey (K_MOUSE1, 1, 0);
	KP_ScreenLayersKey (K_SHIFT, 1, 0);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM);
	KP_ScreenLayersKey (K_MOUSE1, 0, 0);
	TEST_CHECK (strcmp (ev_log, va ("ap%d.0 ap%d.0 ac%d ac%d ", K_MOUSE1, K_SHIFT, K_SHIFT, K_MOUSE1)) == 0);
	TEST_MSG ("log: %s", ev_log);

	// the top popped: cancel, then LayerPopped
	ev_log[0] = 0;
	KP_ScreenLayersKey ('q', 1, 0);
	KP_ScreenLayerPop (b);
	KP_ScreenLayersKey ('q', 0, 0);
	TEST_CHECK (strcmp (ev_log, "bp113.0 bc113 bx ") == 0);
	TEST_MSG ("log: %s", ev_log);

	// the focus lost (Key_ClearStates): cancel, the layer stays
	ev_log[0] = 0;
	KP_ScreenLayersKey ('q', 1, 0);
	KP_ScreenLayersCancel ();
	KP_ScreenLayersKey ('q', 0, 0);
	TEST_CHECK (strcmp (ev_log, "ap113.0 ac113 ") == 0);
	TEST_CHECK (KP_ScreenLayerTop () == a);

	// removed while it holds a key: cancelled, no LayerPopped
	ev_log[0] = 0;
	KP_ScreenLayersKey ('q', 1, 0);
	KP_ScreenLayerRemove (a);
	TEST_CHECK (strcmp (ev_log, "ap113.0 ac113 ") == 0);
	TEST_CHECK (KP_ScreenLayerDepth () == 0);
	KP_ScreenLayerRemove (b);
}

// a layer that declines a key does not hold it: no release, no cancel; the answers are the ones the engine reads
static void test_declined_not_held (void)
{
	int		a;

	Start ();
	a = Add_Letter (0);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);

	pressed_answer = 0;
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 0);
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 0);
	TEST_CHECK (strcmp (ev_log, "ap107.0 ") == 0);
	TEST_MSG ("log: %s", ev_log);

	ev_log[0] = 0;
	KP_ScreenLayersKey ('k', 1, 0);
	KP_ScreenLayersCancel ();
	TEST_CHECK (strcmp (ev_log, "ap107.0 ") == 0);
	TEST_MSG ("log: %s", ev_log);

	// taken: the press and the release both answer 1
	ev_log[0] = 0;
	pressed_answer = 1;
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 1);
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 1);
	KP_ScreenLayerRemove (a);
}

// a declined auto-repeat leaves a taken press held; a declined first press stays not held through its repeats
static void test_declined_repeat (void)
{
	int		a;

	Start ();
	a = Add_Letter (0);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);

	KP_ScreenLayersKey ('k', 1, 0);
	pressed_answer = 0;
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 1) == 0);
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 1);
	TEST_CHECK (strcmp (ev_log, "ap107.0 ap107.1 ar107 ") == 0);
	TEST_MSG ("log: %s", ev_log);

	ev_log[0] = 0;
	KP_ScreenLayersKey ('k', 1, 0);
	KP_ScreenLayersKey ('k', 1, 1);
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 0);
	TEST_CHECK (strcmp (ev_log, "ap107.0 ap107.1 ") == 0);
	TEST_MSG ("log: %s", ev_log);
	KP_ScreenLayerRemove (a);
}

// a layer with no KeyPressed declines every key
static void test_null_pressed_declines (void)
{
	kpscreenlayer_t	l = full;
	int		a;

	Start ();
	l.KeyPressed = NULL;
	a = KP_ScreenLayerAdd (&l, &letters[0]);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 0);
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 0);
	TEST_CHECK (ev_log[0] == 0);
	KP_ScreenLayerRemove (a);
}

static void test_characters_and_mouse (void)
{
	int		a;

	Start ();
	menu_scale = 2;
	a = Add_Letter (0);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayersCharacter ('Q');
	KP_ScreenLayersMouse (4, -2, 100, 50);		// pixels: the layer gets its units
	KP_ScreenLayerPush (a, KP_POINTER_OWN);
	KP_ScreenLayersMouse (4, -2, 100, 50);		// the same in either mode
	TEST_CHECK (strcmp (ev_log, "atQ am2,-1,50,25 am2,-1,50,25 ") == 0);
	TEST_MSG ("log: %s", ev_log);
	KP_ScreenLayerRemove (a);
}

static void test_drawing (void)
{
	int		a;

	Start ();
	a = Add_Letter (0);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	cls.realtime = 1234;
	KP_ScreenLayersDraw ();
	TEST_CHECK (num_scales_set == 1 && scales_set[0] == 1);		// after the module's layer, which may have set its own
	TEST_CHECK (seen_screen.time == 1234 && seen_screen.screen_width == 640 && seen_screen.screen_height == 480);
	TEST_CHECK (seen_screen.width == 640 && seen_screen.height == 480 && seen_screen.scale == 1);

	menu_scale = 2;
	num_scales_set = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (num_scales_set == 2 && scales_set[0] == 2 && scales_set[1] == 1);
	TEST_CHECK (seen_screen.width == 320 && seen_screen.height == 240 && seen_screen.scale == 2);
	TEST_CHECK (strcmp (ev_log, "ad ad ") == 0);

	// the pointer: window pixels divided by the scale, or -1, -1 when the platform does not know
	TEST_CHECK (seen_screen.pointer_x == -1 && seen_screen.pointer_y == -1);
	pointer_known = true;
	pointer_px = 100;
	pointer_py = 50;
	KP_ScreenLayersDraw ();
	TEST_CHECK (seen_screen.pointer_x == 50 && seen_screen.pointer_y == 25);
	menu_scale = 1;
	KP_ScreenLayersDraw ();
	TEST_CHECK (seen_screen.pointer_x == 100 && seen_screen.pointer_y == 50);
	pointer_known = false;
	KP_ScreenLayersDraw ();
	TEST_CHECK (seen_screen.pointer_x == -1 && seen_screen.pointer_y == -1);

	// the read-only members: the console's scale as it is, the chat's top in the layer's units
	TEST_CHECK (seen_screen.console_scale == 1 && seen_screen.chat_top_y == -1);
	con_scale_now = 2.5f;
	chat_top_none = 0;
	chat_top_px = 300;
	menu_scale = 2;
	KP_ScreenLayersDraw ();
	TEST_CHECK (seen_screen.console_scale == 2.5f && seen_screen.chat_top_y == 150);
	con_scale_now = 1;
	chat_top_px = -20;		// a real value is divided by the scale, a negative one too: -1 is not special
	KP_ScreenLayersDraw ();
	TEST_CHECK (seen_screen.chat_top_y == -10);
	chat_top_px = -2;
	KP_ScreenLayersDraw ();
	TEST_CHECK (seen_screen.chat_top_y == -1);
	chat_top_px = -4;
	KP_ScreenLayersDraw ();
	TEST_CHECK (seen_screen.chat_top_y == -2);
	chat_top_none = 1;
	chat_top_px = 400;
	KP_ScreenLayersDraw ();
	TEST_CHECK (seen_screen.chat_top_y == -1);
	menu_scale = 1;
	KP_ScreenLayerRemove (a);
}

static void Drawing_Sets_Scale (void *user, const kpscreen_t *screen)
{
	Drawing (user, screen);
	re.Set2DScale (3);
}

// the scale is set before each layer draws, whatever it is, and back to 1 after the last
static void test_drawing_scale (void)
{
	kpscreenlayer_t	l = full;
	int		a, b, x;

	Start ();
	l.LayerDrawing = Drawing_Sets_Scale;
	a = KP_ScreenLayerAdd (&l, &letters[0]);
	b = Add_Letter (1);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	menu_scale = 2;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "ad bd ") == 0);
	TEST_CHECK (num_scales_set == 4 && scales_set[0] == 2 && scales_set[1] == 3 && scales_set[2] == 2
		&& scales_set[3] == 1);
	TEST_MSG ("%d scales, %g %g %g", num_scales_set, scales_set[0], scales_set[1], scales_set[2]);

	// a renderer without the slot: every layer draws, in the scale 1
	// upstream's layers (the menus) never change the scale: at the scale 1 nothing is set for them
	KP_ScreenLayersClear (1);
	x = KP_ScreenLayerAddUpstream (&full, &letters[2]);
	KP_ScreenLayerPush (x, KP_POINTER_GAME);
	menu_scale = 1;
	num_scales_set = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (num_scales_set == 0);
	menu_scale = 2;
	KP_ScreenLayersDraw ();
	TEST_CHECK (num_scales_set == 2 && scales_set[0] == 2 && scales_set[1] == 1);
	KP_ScreenLayerRemove (x);
	menu_scale = 1;

	re.Set2DScale = NULL;
	KP_ScreenLayersClear (1);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM);
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "bd ") == 0 && seen_screen.scale == 1);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (b);
}

// a layer pushed with KP_LAYER_OVER is drawn over the one below it: the drawing starts at the lowest layer that every
// layer above it is over, and goes up to the top
static void test_draw_over (void)
{
	int		a, b, c;

	Start ();
	a = Add_Letter (0);
	b = Add_Letter (1);
	c = Add_Letter (2);

	// the top two over: all three, bottom first
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	KP_ScreenLayerPush (c, KP_POINTER_OWN | KP_LAYER_OVER);
	TEST_CHECK (KP_ScreenLayerPointer () == KP_POINTER_OWN);
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "ad bd cd ") == 0);
	TEST_MSG ("log: %s", ev_log);

	// only the top gets input
	ev_log[0] = 0;
	KP_ScreenLayersKey ('k', 1, 0);
	KP_ScreenLayersCharacter ('k');
	TEST_CHECK (strcmp (ev_log, "cp107.0 ctk ") == 0);
	TEST_MSG ("log: %s", ev_log);

	// a layer that is not over the one below it stops the descent
	KP_ScreenLayersClear (1);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (c, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "bd cd ") == 0);
	TEST_MSG ("log: %s", ev_log);

	// a layer over the one below it that is itself not over: the top alone when it is not over
	KP_ScreenLayersClear (1);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	KP_ScreenLayerPush (c, KP_POINTER_SYSTEM);
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "cd ") == 0);
	TEST_MSG ("log: %s", ev_log);

	// the bottom layer over nothing: drawn alone
	KP_ScreenLayersClear (1);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "ad ") == 0);

	// a layer pushed again keeps its place and takes the new flags
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM);
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "bd ") == 0);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (b);
	KP_ScreenLayerRemove (c);
}

static void test_flags_refused (void)
{
	int		a, u;

	Start ();
	a = Add_Letter (0);
	u = KP_ScreenLayerAddUpstream (&full, &letters[1]);

	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_SYSTEM | 0x400) == 0);
	TEST_CHECK (strstr (fake_log, "flags 0x401 are refused") != NULL);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_SYSTEM | 0x10000) == 0);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_LAYER_OVER | 0x1000000) == 0);
	TEST_CHECK (KP_ScreenLayerPush (a, -1) == 0);
	// over alone is a pointer mode of the game's, which a module's layer does not have
	TEST_CHECK (KP_ScreenLayerPush (a, KP_LAYER_OVER) == 0);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game);
	TEST_CHECK (KP_ScreenLayerPush (u, KP_POINTER_GAME | KP_LAYER_OVER) == 1);
	TEST_CHECK (KP_ScreenLayerPointer () == KP_POINTER_GAME);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (u);
}

// ---- what a layer does from its own calls ----

static int	other_handle, self_handle;

static int Pressed_Pops_Self (void *user, int key, int repeat)
{
	int		answer = Pressed (user, key, repeat);

	KP_ScreenLayerPop (self_handle);
	return answer;
}

static int Pressed_Pushes_Other (void *user, int key, int repeat)
{
	int		answer = Pressed (user, key, repeat);

	KP_ScreenLayerPush (other_handle, KP_POINTER_SYSTEM);
	return answer;
}

static int Pressed_Removes_Self (void *user, int key, int repeat)
{
	int		answer = Pressed (user, key, repeat);

	KP_ScreenLayerRemove (self_handle);
	return answer;
}

// LayerDrawing calls that change the stack
static int	drawn_pop_handle, drawn_remove_handle;

static void Drawing_Pops_Handle (void *user, const kpscreen_t *screen)
{
	Drawing (user, screen);
	KP_ScreenLayerPop (drawn_pop_handle);
}

static void Drawing_Removes_Handle (void *user, const kpscreen_t *screen)
{
	Drawing (user, screen);
	KP_ScreenLayerRemove (drawn_remove_handle);
}

static void Popped_Pushes_Self (void *user)
{
	Popped (user);
	KP_ScreenLayerPush (self_handle, KP_POINTER_SYSTEM);
}

static void test_changes_during_calls (void)
{
	kpscreenlayer_t	l = full;

	Start ();
	other_handle = Add_Letter (1);

	// popping itself from KeyPressed: the press it was given is cancelled before LayerPopped
	l.KeyPressed = Pressed_Pops_Self;
	self_handle = KP_ScreenLayerAdd (&l, &letters[0]);
	KP_ScreenLayerPush (self_handle, KP_POINTER_SYSTEM);
	KP_ScreenLayersKey ('k', 1, 0);
	KP_ScreenLayersKey ('k', 0, 0);
	TEST_CHECK (strcmp (ev_log, "ap107.0 ac107 ax ") == 0);
	TEST_MSG ("log: %s", ev_log);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game);
	KP_ScreenLayerRemove (self_handle);

	// pushing another from KeyPressed: the press is cancelled, the release goes to nobody
	ev_log[0] = 0;
	l.KeyPressed = Pressed_Pushes_Other;
	self_handle = KP_ScreenLayerAdd (&l, &letters[0]);
	KP_ScreenLayerPush (self_handle, KP_POINTER_SYSTEM);
	KP_ScreenLayersKey ('k', 1, 0);
	KP_ScreenLayersKey ('k', 0, 0);
	TEST_CHECK (strcmp (ev_log, "ap107.0 ac107 ") == 0);
	TEST_MSG ("log: %s", ev_log);
	TEST_CHECK (KP_ScreenLayerTop () == other_handle);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (self_handle);

	// removing itself from KeyPressed
	ev_log[0] = 0;
	l.KeyPressed = Pressed_Removes_Self;
	self_handle = KP_ScreenLayerAdd (&l, &letters[0]);
	KP_ScreenLayerPush (self_handle, KP_POINTER_SYSTEM);
	KP_ScreenLayersKey ('k', 1, 0);
	KP_ScreenLayersKey ('k', 0, 0);
	TEST_CHECK (strcmp (ev_log, "ap107.0 ac107 ") == 0);
	TEST_CHECK (KP_ScreenLayerDepth () == 0);

	// a layer that pushes itself again whenever it is popped: the clear ends, and a line is printed
	ev_log[0] = 0;
	fake_log[0] = 0;
	l.KeyPressed = Pressed;
	l.LayerPopped = Popped_Pushes_Self;
	self_handle = KP_ScreenLayerAdd (&l, &letters[0]);
	KP_ScreenLayerPush (self_handle, KP_POINTER_SYSTEM);
	KP_ScreenLayersClear (1);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game);
	TEST_CHECK (strstr (fake_log, "keep pushing") != NULL);
	KP_ScreenLayerRemove (self_handle);
	KP_ScreenLayerRemove (other_handle);
}

// a layer that pops itself and declines leaves nothing held for the layer under it
static void test_declined_pop_self (void)
{
	kpscreenlayer_t	l = full;
	int		b;

	Start ();
	b = Add_Letter (1);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM);
	l.KeyPressed = Pressed_Pops_Self;
	self_handle = KP_ScreenLayerAdd (&l, &letters[0]);
	KP_ScreenLayerPush (self_handle, KP_POINTER_SYSTEM);

	pressed_answer = 0;
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 0);
	TEST_CHECK (KP_ScreenLayerTop () == b);
	ev_log[0] = 0;
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 0);
	KP_ScreenLayersCancel ();
	TEST_CHECK (ev_log[0] == 0);
	TEST_MSG ("log: %s", ev_log);
	KP_ScreenLayerRemove (self_handle);
	KP_ScreenLayerRemove (b);
}

// a LayerDrawing that changes the stack while the layers over each other are drawn
static void test_draw_over_changes (void)
{
	kpscreenlayer_t	l = full;
	int		a, b, c;

	Start ();
	a = Add_Letter (0);
	c = Add_Letter (2);

	// the middle layer pops itself: it was drawn, and the top still is
	l.LayerDrawing = Drawing_Pops_Handle;
	b = KP_ScreenLayerAdd (&l, &letters[1]);
	drawn_pop_handle = b;
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	KP_ScreenLayerPush (c, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "ad bd bx cd ") == 0);
	TEST_MSG ("log: %s", ev_log);
	TEST_CHECK (KP_ScreenLayerDepth () == 2 && KP_ScreenLayerTop () == c);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (b);

	// the bottom layer pops the top: it is not called after
	KP_ScreenLayerRemove (a);
	l.LayerDrawing = Drawing_Pops_Handle;
	a = KP_ScreenLayerAdd (&l, &letters[0]);
	b = Add_Letter (1);
	drawn_pop_handle = c;
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	KP_ScreenLayerPush (c, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "ad cx bd ") == 0);
	TEST_MSG ("log: %s", ev_log);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);

	// the bottom layer removes the middle: it is not called after, and gets no LayerPopped
	l.LayerDrawing = Drawing_Removes_Handle;
	a = KP_ScreenLayerAdd (&l, &letters[0]);
	drawn_remove_handle = b;
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	KP_ScreenLayerPush (c, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "ad cd ") == 0);
	TEST_MSG ("log: %s", ev_log);
	TEST_CHECK (KP_ScreenLayerDepth () == 2 && !KP_ScreenLayerStacked (b));

	// the only layer pops itself: the stack is empty and the draw ends
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	l.LayerDrawing = Drawing_Pops_Handle;
	a = KP_ScreenLayerAdd (&l, &letters[0]);
	drawn_pop_handle = a;
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "ad ax ") == 0);
	TEST_MSG ("log: %s", ev_log);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (b);
	KP_ScreenLayerRemove (c);
}

// a KeyCancelled and LayerPopped that change the stack while a layer is being pushed
static int	cancel_push_handle, popped_remove_handle, popped_pop_handle;

static void Cancelled_Pushes_Other (void *user, int key)
{
	Cancelled (user, key);
	KP_ScreenLayerPush (cancel_push_handle, KP_POINTER_SYSTEM);
}

static void Popped_Pushes_Self_Always (void *user)
{
	Popped (user);
	KP_ScreenLayerPush (self_handle, KP_POINTER_SYSTEM);
}

static void Popped_Removes_Handle (void *user)
{
	Popped (user);
	KP_ScreenLayerRemove (popped_remove_handle);
}

static void Popped_Pops_Handle (void *user)
{
	Popped (user);
	KP_ScreenLayerPop (popped_pop_handle);
}

static void test_push_during_calls (void)
{
	kpscreenlayer_t	l = full;
	int		h[14], p, x, r, i;

	// the top's KeyCancelled fills the stack before the push puts its layer on: refused, no write past the end
	Start ();
	for (i = 0; i < 14; i++)
		h[i] = Add_Letter (i);
	l.KeyCancelled = Cancelled_Pushes_Other;
	p = KP_ScreenLayerAdd (&l, &letters[14]);
	x = KP_ScreenLayerAddUpstream (&full, &letters[15]);
	r = KP_ScreenLayerAddUpstream (&full, &letters[16]);
	cancel_push_handle = x;
	for (i = 0; i < 14; i++)
		KP_ScreenLayerPush (h[i], KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (p, KP_POINTER_SYSTEM);
	TEST_CHECK (KP_ScreenLayerDepth () == 15);
	KP_ScreenLayersKey ('k', 1, 0);
	TEST_CHECK (KP_ScreenLayerPush (r, KP_POINTER_SYSTEM) == 0);
	TEST_CHECK (strstr (fake_log, "more than 16") != NULL);
	TEST_CHECK (KP_ScreenLayerDepth () == 16 && KP_ScreenLayerTop () == x && !KP_ScreenLayerStacked (r));
	KP_ScreenLayersClear (1);
	Remove_All (h, 14);
	KP_ScreenLayerRemove (p);
	KP_ScreenLayerRemove (x);
	KP_ScreenLayerRemove (r);

	// a layer that pushes itself again whenever it is popped: bringing a layer under it up ends, a line is printed, and it is refused
	Start ();
	l = full;
	l.LayerPopped = Popped_Pushes_Self_Always;
	self_handle = KP_ScreenLayerAdd (&l, &letters[0]);
	x = Add_Letter (1);
	KP_ScreenLayerPush (x, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (self_handle, KP_POINTER_SYSTEM);
	TEST_CHECK (KP_ScreenLayerPush (x, KP_POINTER_SYSTEM) == 0);
	TEST_CHECK (strstr (fake_log, "keep pushing") != NULL);
	TEST_CHECK (KP_ScreenLayerOnTop (self_handle) && KP_ScreenLayerDepth () == 2);
	KP_ScreenLayerRemove (self_handle);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (x);

	// the layer above removes the one being pushed when it is popped: nothing is stacked for a handle that is gone
	Start ();
	l = full;
	l.LayerPopped = Popped_Removes_Handle;
	p = KP_ScreenLayerAdd (&l, &letters[0]);
	x = Add_Letter (1);
	popped_remove_handle = x;
	KP_ScreenLayerPush (x, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (p, KP_POINTER_SYSTEM);
	TEST_CHECK (KP_ScreenLayerPush (x, KP_POINTER_SYSTEM) == 0);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game && !KP_ScreenLayerStacked (x));
	TEST_CHECK (KP_ScreenLayerTop () == 0);
	KP_ScreenLayerRemove (p);

	// the one above pops the one being pushed when it is popped: it is pushed again, on top
	l.LayerPopped = Popped_Pops_Handle;
	p = KP_ScreenLayerAdd (&l, &letters[2]);
	x = Add_Letter (3);
	popped_pop_handle = x;
	KP_ScreenLayerPush (x, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (p, KP_POINTER_SYSTEM);
	TEST_CHECK (KP_ScreenLayerPush (x, KP_POINTER_SYSTEM) == 1);
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && KP_ScreenLayerOnTop (x));
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (p);
	KP_ScreenLayerRemove (x);
}

// a registration made during module m's call (-1: none) is removed by that module's detach, off the stack with its keys
// let go and no call to the module (no KeyCancelled, no LayerPopped), and only by it
static void test_detach (void)
{
	int		h[4];

	Start ();
	fake_module_calling = 0;
	h[0] = Add_Letter (0);
	h[1] = Add_Letter (1);
	fake_module_calling = 1;
	h[2] = Add_Letter (2);
	fake_module_calling = -1;
	h[3] = Add_Letter (3);
	TEST_CHECK (fake_detach_count == 1 && fake_detach);		// once, with the first registration of the process
	KP_ScreenLayerPush (h[3], KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (h[2], KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (h[0], KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (h[1], KP_POINTER_SYSTEM);		// module 0's layers on top
	KP_ScreenLayersKey ('j', 1, 0);						// held by the top
	ev_log[0] = 0;
	fake_detach (7);									// a module with no layer
	TEST_CHECK (KP_ScreenLayerDepth () == 4 && !ev_log[0]);
	fake_detach (0);
	TEST_CHECK (!ev_log[0]);								// the module is not called: no KeyCancelled, no LayerPopped
	KP_ScreenLayersKey ('j', 0, 0);							// the key was let go: its release goes to nobody
	TEST_CHECK (KP_ScreenLayerDepth () == 2 && KP_ScreenLayerStacked (h[2]) && KP_ScreenLayerStacked (h[3]));
	TEST_CHECK (!ev_log[0] && !KP_ScreenLayerStacked (h[0]) && !KP_ScreenLayerStacked (h[1]));
	TEST_CHECK (KP_ScreenLayerPush (h[0], KP_POINTER_SYSTEM) == 0);		// no longer registered
	fake_detach (1);
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && KP_ScreenLayerOnTop (h[3]));		// the unattached stays
	KP_ScreenLayerRemove (h[3]);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game);
}

// KP_ScreenLayerRemove with the handle of one of upstream's layers is ignored: it stays registered and on the stack
static void test_remove_not_upstream (void)
{
	int		u, m;

	Start ();
	u = KP_ScreenLayerAddUpstream (&full, &letters[0]);
	m = Add_Letter (1);
	TEST_CHECK (u > 0 && m > u);
	TEST_CHECK (KP_ScreenLayerPush (u, KP_POINTER_GAME) == 1);
	fake_module_calling = 0;
	KP_ScreenLayerRemove (u);
	fake_module_calling = -1;
	KP_ScreenLayerRemove (u);
	TEST_CHECK (KP_ScreenLayerOnTop (u));
	TEST_CHECK (!Count_Lines ("screen layers"));
	KP_ScreenLayerRemove (m);
	TEST_CHECK (KP_ScreenLayerPush (m, KP_POINTER_SYSTEM) == 0);	// a module's own is removed
	KP_ScreenLayerPop (u);
	TEST_CHECK (KP_ScreenLayerDepth () == 0);
}

// inside a module's call, a push of one of upstream's layers is refused with one line and a pop of it is ignored; its
// own layers and upstream's own calls are not affected
static void test_upstream_push_pop_in_module (void)
{
	int		u, m;

	Start ();
	u = KP_ScreenLayerAddUpstream (&full, &letters[0]);
	m = Add_Letter (1);
	fake_module_calling = 0;
	TEST_CHECK (KP_ScreenLayerPush (u, KP_POINTER_SYSTEM) == 0);
	TEST_CHECK (Count_Lines ("one of upstream's layers, is refused") == 1);
	TEST_CHECK (KP_ScreenLayerDepth () == 0);
	TEST_CHECK (KP_ScreenLayerPush (m, KP_POINTER_SYSTEM) == 1);
	fake_module_calling = -1;
	TEST_CHECK (KP_ScreenLayerPush (u, KP_POINTER_GAME) == 1);
	fake_module_calling = 0;
	KP_ScreenLayerPop (u);
	TEST_CHECK (KP_ScreenLayerOnTop (u));
	TEST_CHECK (Count_Lines ("screen layers") == 1);	// the pop printed nothing
	KP_ScreenLayerPop (m);
	TEST_CHECK (KP_ScreenLayerStacked (u) && !KP_ScreenLayerStacked (m));
	fake_module_calling = -1;
	KP_ScreenLayerPop (u);
	TEST_CHECK (KP_ScreenLayerDepth () == 0);
	KP_ScreenLayerRemove (m);
}

// a module's call cannot register upstream's layer: refused with one line, nothing registered
static void test_upstream_refused_in_module (void)
{
	int		u;

	Start ();
	fake_module_calling = 2;
	TEST_CHECK (KP_ScreenLayerAddUpstream (&full, &letters[0]) == 0);
	TEST_CHECK (Count_Lines ("upstream's registration is refused") == 1);
	fake_module_calling = -1;
	u = KP_ScreenLayerAddUpstream (&full, &letters[0]);
	TEST_CHECK (u > 0);
	TEST_CHECK (KP_ScreenLayerPush (u, KP_POINTER_GAME) == 1);
	KP_ScreenLayerPop (u);
}

// a registration of no layer is refused with one line, a module's or upstream's
static void test_null_layer (void)
{
	Start ();
	TEST_CHECK (KP_ScreenLayerAdd (NULL, NULL) == 0);
	TEST_CHECK (Count_Lines ("no layer is refused") == 1);
	TEST_CHECK (KP_ScreenLayerAddUpstream (NULL, NULL) == 0);
	TEST_CHECK (Count_Lines ("no layer is refused") == 2);
}

// key_menu exactly while a layer that takes input is stacked: after every push, pop, remove and clear
static void test_key_dest_follows_stack (void)
{
	int		a, b, g;

	Start ();
	a = Add_Letter (0);
	b = Add_Letter (1);
	TEST_CHECK (cls.key_dest == key_game);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_SYSTEM) == 1);
	TEST_CHECK (cls.key_dest == key_menu);
	TEST_CHECK (KP_ScreenLayerPush (b, KP_POINTER_SYSTEM) == 1);
	TEST_CHECK (cls.key_dest == key_menu);
	KP_ScreenLayerPop (b);
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && cls.key_dest == key_menu);
	KP_ScreenLayerPop (a);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game);

	// a removal of one of two leaves key_menu, of the last leaves it
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM);
	KP_ScreenLayerRemove (a);
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && cls.key_dest == key_menu);
	KP_ScreenLayerRemove (b);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game);

	// a pop of the bottom layer, with another above it
	a = Add_Letter (0);
	b = Add_Letter (1);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM);
	KP_ScreenLayerPop (a);
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && cls.key_dest == key_menu);
	KP_ScreenLayersClear (1);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game);
	KP_ScreenLayersClear (1);		// nothing stacked: nothing changes
	TEST_CHECK (cls.key_dest == key_game);

	// a game-mode layer never changes it, and it goes back to the game when the last input layer goes
	g = Add_Letter (2);
	KP_ScreenLayerPush (g, KP_LAYER_GAME);
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && cls.key_dest == key_game);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM);
	TEST_CHECK (KP_ScreenLayerDepth () == 3 && cls.key_dest == key_menu);
	KP_ScreenLayerPop (a);
	TEST_CHECK (KP_ScreenLayerDepth () == 2 && cls.key_dest == key_menu);
	KP_ScreenLayerPop (b);
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && cls.key_dest == key_game);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPop (g);		// the game-mode layer goes from under the input layer
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && cls.key_dest == key_menu);
	KP_ScreenLayerPush (g, KP_LAYER_GAME);
	KP_ScreenLayersClear (0);
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && KP_ScreenLayerOnTop (g) && cls.key_dest == key_game);
	cls.key_dest = key_console;		// under the console a game-mode layer is pushed and removed without a change
	KP_ScreenLayerPop (g);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_console);
	KP_ScreenLayerPush (g, KP_LAYER_GAME);
	KP_ScreenLayerRemove (g);
	TEST_CHECK (cls.key_dest == key_console);
	cls.key_dest = key_game;
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (b);
}

// ---- game-mode layers (KP_LAYER_GAME) ----

// a game-mode layer leaves where the keys go to the game, and the mouse and the characters too
static void test_game_mode (void)
{
	int		a, b;

	Start ();
	a = Add_Letter (0);
	b = Add_Letter (1);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_LAYER_GAME) == 1);
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && KP_ScreenLayerOnTop (a));
	TEST_CHECK (cls.key_dest == key_game);
	TEST_CHECK (KP_ScreenLayerPointer () == KP_POINTER_GAME);

	// the keys go to it, the characters and the mouse do not
	KP_ScreenLayersMouse (4, -2, 100, 50);
	KP_ScreenLayersCharacter ('k');
	TEST_CHECK (ev_log[0] == 0);
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 1);
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 1);
	TEST_CHECK (strcmp (ev_log, "ap107.0 ar107 ") == 0);
	TEST_MSG ("log: %s", ev_log);

	// it is drawn, and the pop leaves where the keys go as it was
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "ad ") == 0);
	KP_ScreenLayerPop (a);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_LAYER_GAME | KP_LAYER_OVER) == 1);		// KP_LAYER_OVER has no effect

	// under the console the keys stay there, and the layer pushed last is on top of the game-mode layers
	cls.key_dest = key_console;
	TEST_CHECK (KP_ScreenLayerPush (b, KP_LAYER_GAME) == 1);
	TEST_CHECK (cls.key_dest == key_console && KP_ScreenLayerOnTop (b));
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "ad bd ") == 0);
	KP_ScreenLayerPop (b);
	TEST_CHECK (cls.key_dest == key_console && KP_ScreenLayerOnTop (a));
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (b);
}

// a game-mode layer is below every layer that takes input, whatever the order of the pushes
static void test_game_under_input (void)
{
	int		a, b, c, d;

	Start ();
	a = Add_Letter (0);
	b = Add_Letter (1);
	c = Add_Letter (2);
	d = Add_Letter (3);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM);
	KP_ScreenLayersKey ('k', 1, 0);
	ev_log[0] = 0;
	TEST_CHECK (KP_ScreenLayerPush (a, KP_LAYER_GAME) == 1);
	TEST_CHECK (!KP_ScreenLayerOnTop (a) && KP_ScreenLayerStacked (a) && KP_ScreenLayerOnTop (b));
	TEST_CHECK (KP_ScreenLayerDepth () == 2 && cls.key_dest == key_menu);
	TEST_CHECK (KP_ScreenLayerPointer () == KP_POINTER_SYSTEM);
	TEST_CHECK (ev_log[0] == 0);		// the top's key is not cancelled: the new layer is not the top
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 1);
	TEST_CHECK (strcmp (ev_log, "br107 ") == 0);
	TEST_MSG ("log: %s", ev_log);

	// the game-mode layer is drawn, then the layer over it, which is not drawn over it
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "ad bd ") == 0);
	TEST_MSG ("log: %s", ev_log);

	// a second game-mode layer goes above the first and below b; the chain of layers pushed over one another stops
	// at it
	TEST_CHECK (KP_ScreenLayerPush (c, KP_LAYER_GAME) == 1);
	TEST_CHECK (KP_ScreenLayerDepth () == 3 && KP_ScreenLayerTop () == b);
	KP_ScreenLayerPush (d, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "ad cd bd dd ") == 0);
	TEST_MSG ("log: %s", ev_log);

	// the layers that take input go, and the game has the keys with the game-mode layers still stacked
	ev_log[0] = 0;
	KP_ScreenLayerPop (b);
	TEST_CHECK (cls.key_dest == key_menu && KP_ScreenLayerDepth () == 3);
	KP_ScreenLayerPop (d);
	TEST_CHECK (cls.key_dest == key_game && KP_ScreenLayerDepth () == 2);
	TEST_CHECK (KP_ScreenLayerOnTop (c) && KP_ScreenLayerStacked (a));
	TEST_CHECK (strcmp (ev_log, "bx dx ") == 0);
	TEST_MSG ("log: %s", ev_log);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (b);
	KP_ScreenLayerRemove (c);
	KP_ScreenLayerRemove (d);
}

static void test_game_repush (void)
{
	int		a, b, c;

	Start ();
	a = Add_Letter (0);
	b = Add_Letter (1);
	c = Add_Letter (2);
	KP_ScreenLayerPush (a, KP_LAYER_GAME);
	KP_ScreenLayerPush (b, KP_LAYER_GAME);
	KP_ScreenLayerPush (c, KP_POINTER_SYSTEM);
	ev_log[0] = 0;

	// pushed again, a game-mode layer stays where it is and nothing is popped
	TEST_CHECK (KP_ScreenLayerPush (a, KP_LAYER_GAME) == 1);
	TEST_CHECK (KP_ScreenLayerDepth () == 3 && KP_ScreenLayerOnTop (c));
	TEST_CHECK (ev_log[0] == 0);
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "ad bd cd ") == 0);
	TEST_MSG ("log: %s", ev_log);

	// the other kind is refused, with a line, in both directions, and nothing changes
	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_SYSTEM) == 0);
	TEST_CHECK (strstr (fake_log, "pop it first") != NULL);
	TEST_CHECK (KP_ScreenLayerPush (c, KP_LAYER_GAME) == 0);
	TEST_CHECK (Count_Lines ("pop it first") == 2);
	TEST_CHECK (KP_ScreenLayerDepth () == 3 && KP_ScreenLayerOnTop (c) && cls.key_dest == key_menu);

	// popped, it is pushed as the other kind
	KP_ScreenLayerPop (a);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_SYSTEM) == 1 && KP_ScreenLayerOnTop (a));
	TEST_CHECK (KP_ScreenLayerDepth () == 3);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (b);
	KP_ScreenLayerRemove (c);
}

static int	seen_flags_handle;		// the layer whose flags Popped_Reads_Flags reads
static int	seen_flags = -1;		// what it read

static void Popped_Reads_Flags (void *user)
{
	Popped (user);
	seen_flags = KP_ScreenLayerFlags (seen_flags_handle);
}

// KP_ScreenLayerFlags: 0 unless the layer is on the stack, else the flags of its latest accepted push
static void test_flags_query (void)
{
	kpscreenlayer_t	l = full;
	int		a, b, u;

	Start ();
	a = Add_Letter (0);
	u = KP_ScreenLayerAddUpstream (&full, &letters[2]);
	TEST_CHECK (KP_ScreenLayerFlags (0) == 0 && KP_ScreenLayerFlags (-1) == 0);
	TEST_CHECK (KP_ScreenLayerFlags (a + 1000) == 0 && KP_ScreenLayerFlags (a) == 0);

	// the flags of the push, of the push again, and not of a refused one
	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_SYSTEM) == 1);
	TEST_CHECK (KP_ScreenLayerFlags (a) == KP_POINTER_SYSTEM);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_OWN | KP_LAYER_OVER) == 1);
	TEST_CHECK (KP_ScreenLayerFlags (a) == (KP_POINTER_OWN | KP_LAYER_OVER));
	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_SYSTEM | KP_LAYER_GAME) == 0);
	TEST_CHECK (KP_ScreenLayerPush (a, 0x400) == 0);
	TEST_CHECK (KP_ScreenLayerFlags (a) == (KP_POINTER_OWN | KP_LAYER_OVER));

	// gone from the stack, by a pop, a removal and a clear
	KP_ScreenLayerPop (a);
	TEST_CHECK (KP_ScreenLayerFlags (a) == 0);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerRemove (a);
	TEST_CHECK (KP_ScreenLayerFlags (a) == 0);
	a = Add_Letter (0);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayersClear (1);
	TEST_CHECK (KP_ScreenLayerFlags (a) == 0);

	// a game-mode layer
	TEST_CHECK (KP_ScreenLayerPush (a, KP_LAYER_GAME) == 1);
	TEST_CHECK (KP_ScreenLayerFlags (a) == KP_LAYER_GAME);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_LAYER_GAME | KP_LAYER_OVER) == 1);
	TEST_CHECK (KP_ScreenLayerFlags (a) == (KP_LAYER_GAME | KP_LAYER_OVER));
	KP_ScreenLayersClear (1);

	// a push again seen from the call it makes: the layer it takes off sees the earlier flags, the query then the new
	l.LayerPopped = Popped_Reads_Flags;
	b = KP_ScreenLayerAdd (&l, &letters[1]);
	seen_flags_handle = a;
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_OWN) == 1);
	TEST_CHECK (seen_flags == KP_POINTER_SYSTEM);
	TEST_CHECK (KP_ScreenLayerFlags (a) == KP_POINTER_OWN && KP_ScreenLayerFlags (b) == 0);

	// upstream's own layers are stacked with no flags
	TEST_CHECK (KP_ScreenLayerPush (u, KP_POINTER_GAME) == 1);
	TEST_CHECK (KP_ScreenLayerStacked (u) && KP_ScreenLayerFlags (u) == 0);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (b);
	KP_ScreenLayerRemove (u);
}

static void test_game_flags_refused (void)
{
	int		a, u;

	Start ();
	a = Add_Letter (0);
	u = KP_ScreenLayerAddUpstream (&full, &letters[1]);

	// a pointer mode with the flag is refused, for a module's layer and for upstream's
	TEST_CHECK (KP_ScreenLayerPush (a, KP_LAYER_GAME | KP_POINTER_SYSTEM) == 0);
	TEST_CHECK (strstr (fake_log, "KP_LAYER_GAME is refused") != NULL);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_LAYER_GAME | KP_POINTER_OWN | KP_LAYER_OVER) == 0);
	TEST_CHECK (KP_ScreenLayerPush (u, KP_LAYER_GAME | KP_POINTER_OWN) == 0);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game);
	// no pointer mode without the flag stays refused for a module
	TEST_CHECK (KP_ScreenLayerPush (a, 0) == 0);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_LAYER_OVER) == 0);
	TEST_CHECK (strstr (fake_log, "pointer 0 is refused") != NULL);
	TEST_CHECK (KP_ScreenLayerDepth () == 0);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_LAYER_GAME) == 1);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (u);
}

// Clear (0) takes the layers that take input off and leaves the game-mode layers, Clear (1) takes every layer off
static void test_clear_game_layers (void)
{
	kpscreenlayer_t	l = full;
	int		a, b, p;

	Start ();
	a = Add_Letter (0);
	b = Add_Letter (1);
	KP_ScreenLayerPush (a, KP_LAYER_GAME);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM);
	ev_log[0] = 0;
	KP_ScreenLayersClear (0);
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && KP_ScreenLayerOnTop (a) && cls.key_dest == key_game);
	TEST_CHECK (strcmp (ev_log, "bx ") == 0);
	KP_ScreenLayersClear (0);
	TEST_CHECK (KP_ScreenLayerDepth () == 1);
	ev_log[0] = 0;
	KP_ScreenLayersClear (1);
	TEST_CHECK (KP_ScreenLayerDepth () == 0 && cls.key_dest == key_game);
	TEST_CHECK (strcmp (ev_log, "ax ") == 0);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (b);

	// a layer that pushes itself when it is popped: the layers still stacked are dropped, the game-mode one stays
	Start ();
	l.LayerPopped = Popped_Pushes_Self_Always;
	self_handle = KP_ScreenLayerAdd (&l, &letters[0]);
	a = Add_Letter (1);
	p = Add_Letter (2);
	KP_ScreenLayerPush (a, KP_LAYER_GAME);
	KP_ScreenLayerPush (self_handle, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (p, KP_POINTER_SYSTEM);
	KP_ScreenLayersClear (0);
	TEST_CHECK (strstr (fake_log, "keep pushing") != NULL);
	TEST_CHECK (KP_ScreenLayerDepth () == 1 && KP_ScreenLayerOnTop (a) && cls.key_dest == key_game);
	KP_ScreenLayersClear (1);
	TEST_CHECK (KP_ScreenLayerDepth () == 0);
	KP_ScreenLayerRemove (self_handle);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (p);
}

// ---- the game-mode layers asked from the top down ----

// the text is the log: checked and cleared
#define CHECK_LOG(want) \
	do { TEST_CHECK (strcmp (ev_log, want) == 0); TEST_MSG ("log: %s", ev_log); ev_log[0] = 0; } while (0)

// the game-mode layers a (below) and b (on top) alone on the stack, with no key held
static void Game_Pair (int a, int b)
{
	KP_ScreenLayersClear (1);
	KP_ScreenLayerPush (a, KP_LAYER_GAME);
	KP_ScreenLayerPush (b, KP_LAYER_GAME);
	ev_log[0] = 0;
	declining = "";
}

// a key pressed under the layers, then the log cleared
static void Press_Quietly (int key)
{
	KP_ScreenLayersKey (key, 1, 0);
	ev_log[0] = 0;
}

// two registered layers, a and b, as game-mode layers with b on top and no key held
static void Pair_Start (int *a, int *b)
{
	Start ();
	*a = Add_Letter (0);
	*b = Add_Letter (1);
	Game_Pair (*a, *b);
}

static void Pair_End (int a, int b)
{
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (b);
}

// a layer that only draws leaves the key to the one below it
static void test_game_band_draw_only (void)
{
	static const kpscreenlayer_t	draws = { KPSCREENLAYER_INIT, .LayerDrawing = Drawing };
	int		a, d;

	Start ();
	a = Add_Letter (0);
	d = KP_ScreenLayerAdd (&draws, &letters[3]);
	KP_ScreenLayerPush (a, KP_LAYER_GAME);
	KP_ScreenLayerPush (d, KP_LAYER_GAME);
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 1);
	CHECK_LOG ("ap107.0 ");
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 1);
	CHECK_LOG ("ar107 ");
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (d);
}

// the game-mode layers are asked from the top down until one takes the key, and the one that takes it holds it
static void test_game_band (void)
{
	int		a, b;

	Pair_Start (&a, &b);
	declining = "b";
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 1);
	CHECK_LOG ("bp107.0 ap107.0 ");
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 1);
	CHECK_LOG ("ar107 ");

	// both decline: the game has the key, and nothing is held
	declining = "ab";
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 0);
	CHECK_LOG ("bp107.0 ap107.0 ");
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 0);
	CHECK_LOG ("");

	// the top takes it: the one below is not asked
	declining = "";
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 1);
	CHECK_LOG ("bp107.0 ");
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 1);
	CHECK_LOG ("br107 ");
	Pair_End (a, b);
}

// the holder's auto-repeats are its own, and a repeat it declines is not offered further; a key nobody holds has each
// auto-repeat walked
static void test_game_band_repeats (void)
{
	int		a, b;

	Pair_Start (&a, &b);
	declining = "b";
	Press_Quietly ('k');
	declining = "";
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 1) == 1);
	CHECK_LOG ("ap107.1 ");
	declining = "ab";
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 2) == 0);
	CHECK_LOG ("ap107.2 ");
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 1);
	CHECK_LOG ("ar107 ");

	Press_Quietly ('k');
	declining = "b";
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 1) == 1);
	CHECK_LOG ("bp107.1 ap107.1 ");
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 1);
	CHECK_LOG ("ar107 ");
	Pair_End (a, b);
}

// a game-mode layer pushed cancels nothing, the holder keeps its release; a layer above the holder popped: nothing for
// the holder; the holder popped: its key is cancelled first
static void test_game_band_stack (void)
{
	int		a, b, c;

	Pair_Start (&a, &b);
	c = Add_Letter (2);
	declining = "b";
	Press_Quietly ('k');
	TEST_CHECK (KP_ScreenLayerPush (c, KP_LAYER_GAME) == 1);
	CHECK_LOG ("");
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 1);
	CHECK_LOG ("ar107 ");

	Game_Pair (a, b);
	declining = "b";
	Press_Quietly ('k');
	KP_ScreenLayerPop (b);
	CHECK_LOG ("bx ");
	KP_ScreenLayerPush (b, KP_LAYER_GAME);
	KP_ScreenLayerPop (a);
	CHECK_LOG ("ac107 ax ");
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 0);
	CHECK_LOG ("");
	Pair_End (a, b);
	KP_ScreenLayerRemove (c);
}

// the layers a and b on the stack with a holding k (b declined it) and b holding j
static void Hold_Two (int a, int b)
{
	Game_Pair (a, b);
	declining = "b";
	Press_Quietly ('k');
	declining = "";
	Press_Quietly ('j');
}

// the keys are cancelled when a layer that takes input is pushed, by KP_ScreenLayersCancel, and with a removed holder
static void test_game_band_cancel (void)
{
	int		a, b, c;

	Pair_Start (&a, &b);
	c = Add_Letter (2);
	Hold_Two (a, b);
	KP_ScreenLayerPush (c, KP_POINTER_SYSTEM);
	CHECK_LOG ("bc106 ac107 ");
	TEST_CHECK (KP_ScreenLayersKey ('j', 0, 0) == 0 && KP_ScreenLayersKey ('k', 0, 0) == 0);

	Hold_Two (a, b);
	KP_ScreenLayersCancel ();
	CHECK_LOG ("bc106 ac107 ");
	TEST_CHECK (KP_ScreenLayersKey ('j', 0, 0) == 0 && KP_ScreenLayersKey ('k', 0, 0) == 0);

	// a holder removed under the layer above it: its key is cancelled, and it is not popped
	Hold_Two (a, b);
	KP_ScreenLayerRemove (a);
	CHECK_LOG ("ac107 ");
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 0);
	Pair_End (a, b);
	KP_ScreenLayerRemove (c);
}

static int Pressed_Pops_Other (void *user, int key, int repeat)
{
	int		answer = Pressed (user, key, repeat);

	KP_ScreenLayerPop (other_handle);
	return answer;
}

static int Pressed_Pushes_Game (void *user, int key, int repeat)
{
	int		answer = Pressed (user, key, repeat);

	KP_ScreenLayerPush (other_handle, KP_LAYER_GAME);
	return answer;
}

static int Pressed_Removes_Other (void *user, int key, int repeat)
{
	int		answer = Pressed (user, key, repeat);

	KP_ScreenLayerRemove (other_handle);
	return answer;
}

// the game-mode layers a (below) and b (on top, its KeyPressed the given one, declining the key) on the stack, with the
// call's other layer: a, or c when it is not 0
static void Band_Start (int (*pressed) (void *, int, int), int c, int *a, int *b)
{
	kpscreenlayer_t	l = full;

	l.KeyPressed = pressed;
	*a = Add_Letter (0);
	*b = KP_ScreenLayerAdd (&l, &letters[1]);
	self_handle = *b;
	other_handle = c ? c : *a;
	Game_Pair (*a, *b);
	declining = "b";
}

// the top layer declines after it popped the layer below, or itself, or removed the layer below: who is asked next
static void test_game_band_changes (void)
{
	int		a, b;

	Start ();
	Band_Start (Pressed_Pops_Other, 0, &a, &b);
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 0);
	CHECK_LOG ("bp107.0 ax ");
	TEST_CHECK (KP_ScreenLayerDepth () == 1);
	Pair_End (a, b);

	// itself: its key is cancelled, then the layer below is asked and takes the key
	Band_Start (Pressed_Pops_Self, 0, &a, &b);
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 1);
	CHECK_LOG ("bp107.0 bc107 bx ap107.0 ");
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 1);
	CHECK_LOG ("ar107 ");
	Pair_End (a, b);

	Band_Start (Pressed_Removes_Other, 0, &a, &b);
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 0);
	CHECK_LOG ("bp107.0 ");
	TEST_CHECK (KP_ScreenLayerDepth () == 1);
	Pair_End (a, b);
}

// the top layer declines after it pushed a layer that takes input, or a game-mode layer
static void test_game_band_pushes (void)
{
	int		a, b, c;

	Start ();
	c = Add_Letter (2);

	// its key is cancelled inside the call, and the layer below is not asked
	Band_Start (Pressed_Pushes_Other, c, &a, &b);
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 0);
	CHECK_LOG ("bp107.0 bc107 ");
	TEST_CHECK (cls.key_dest == key_menu && KP_ScreenLayerOnTop (c));
	Pair_End (a, b);
	TEST_CHECK (cls.key_dest == key_game);

	// the layer pushed is not asked for this key, the layer below is
	Band_Start (Pressed_Pushes_Game, c, &a, &b);
	TEST_CHECK (KP_ScreenLayersKey ('k', 1, 0) == 1);
	CHECK_LOG ("bp107.0 ap107.0 ");
	TEST_CHECK (KP_ScreenLayerDepth () == 3 && KP_ScreenLayerOnTop (c));
	TEST_CHECK (KP_ScreenLayersKey ('k', 0, 0) == 1);
	CHECK_LOG ("ar107 ");
	Pair_End (a, b);
	KP_ScreenLayerRemove (c);
}

// ---- the input log: the note of what the stack does, and the input.layer events of calls outside a key event ----

static void Log_On (void)
{
	kplog_max[LA_INPUT] = LL_DEBUG;
}

// whether the fake log has the line, whole
static int Has_Line (const char *line)
{
	size_t	n = strlen (line);
	const char	*p;

	for (p = fake_log; (p = strstr (p, line)) != NULL; p++)
	{
		if ((p == fake_log || p[-1] == '\n') && p[n] == '\n')
			return 1;
	}
	return 0;
}

static void test_log_off (void)
{
	int		a;

	Start ();
	a = Add_Letter (0);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPop (a);
	TEST_CHECK (strstr (fake_log, "input.") == NULL);
	TEST_CHECK (KP_ScreenLayersNoteBegin () == 0);
	KP_ScreenLayerRemove (a);
}

static void test_log_push_pop (void)
{
	int		a;

	Start ();
	Log_On ();
	a = Add_Letter (0);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	TEST_CHECK (Has_Line (va ("input.layer call=push handle=%d flags=system result=1 dest=game stack=none "
		"steps=+layer#%d:system dest_after=menu stack_after=layer#%d:system", a, a, a)));
	TEST_MSG ("log: %s", fake_log);
	KP_ScreenLayerPush (a, KP_POINTER_OWN | KP_LAYER_OVER);
	TEST_CHECK (Has_Line (va ("input.layer call=push handle=%d flags=own+over result=1 dest=menu "
		"stack=layer#%d:system steps=^layer#%d:own+over stack_after=layer#%d:own+over", a, a, a, a)));
	TEST_MSG ("log: %s", fake_log);
	KP_ScreenLayerPop (a);
	TEST_CHECK (Has_Line (va ("input.layer call=pop handle=%d dest=menu stack=layer#%d:own+over "
		"steps=-layer#%d:own+over dest_after=game stack_after=none", a, a, a)));
	TEST_MSG ("log: %s", fake_log);
	KP_ScreenLayerPop (a);		// not on the stack: nothing
	TEST_CHECK (Count_Lines ("call=pop") == 1);
	KP_ScreenLayerRemove (a);
}

static void test_log_refused_push (void)
{
	int		a;

	Start ();
	Log_On ();
	a = Add_Letter (0);
	TEST_CHECK (KP_ScreenLayerPush (a, KP_POINTER_SYSTEM | KP_LAYER_GAME) == 0);
	TEST_CHECK (Has_Line (va ("input.layer call=push handle=%d flags=0x201 result=0 dest=game stack=none", a)));
	TEST_CHECK (KP_ScreenLayerPush (a, 0x400) == 0);
	TEST_CHECK (Has_Line (va ("input.layer call=push handle=%d flags=0x400 result=0 dest=game stack=none", a)));
	TEST_MSG ("log: %s", fake_log);
	KP_ScreenLayerRemove (a);
}

static int	popped_pushes;		// the layer Popped_Pushes pushes

static void Popped_Pushes (void *user)
{
	Popped (user);
	KP_ScreenLayerPush (popped_pushes, KP_POINTER_SYSTEM);
}

// a push made by a LayerPopped inside a clear is a step of the clear's event, not an event of its own
static void test_log_nested_calls (void)
{
	kpscreenlayer_t	l = full;
	int		a, b;

	Start ();
	Log_On ();
	l.LayerPopped = Popped_Pushes;
	a = KP_ScreenLayerAdd (&l, &letters[0]);
	b = Add_Letter (1);
	popped_pushes = b;
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	fake_log[0] = 0;
	KP_ScreenLayersClear (0);
	TEST_CHECK (Has_Line (va ("input.layer call=clear handle=0 flags=0 dest=menu stack=layer#%d:system "
		"steps=-layer#%d:system,+layer#%d:system,-layer#%d:system dest_after=game stack_after=none", a, a, b, b)));
	TEST_MSG ("log: %s", fake_log);
	TEST_CHECK (Count_Lines ("call=push") == 0);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (b);
}

static void test_log_remove_detach (void)
{
	int		a, m;

	Start ();
	Log_On ();
	a = Add_Letter (0);
	fake_module_calling = 3;
	m = Add_Letter (1);
	fake_module_calling = -1;
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerRemove (a);
	TEST_CHECK (Has_Line (va ("input.layer call=remove handle=%d dest=menu stack=layer#%d:system "
		"steps=xlayer#%d:system dest_after=game stack_after=none", a, a, a)));
	TEST_MSG ("log: %s", fake_log);
	KP_ScreenLayerPush (m, KP_POINTER_OWN);
	fake_detach (3);
	TEST_CHECK (Has_Line (va ("input.layer call=detach handle=3 dest=menu stack=m3#%d:own steps=xm3#%d:own "
		"dest_after=game stack_after=none", m, m)));
	TEST_MSG ("log: %s", fake_log);
	fake_detach (4);		// no layer of that module: nothing
	TEST_CHECK (Count_Lines ("call=detach") == 1);
}

// an upstream layer is a menu by its name, or "menu"; stacked with no flags
static void test_log_menu_named (void)
{
	int		u, v;

	Start ();
	Log_On ();
	u = KP_ScreenLayerAddUpstream (&full, &letters[0]);
	v = KP_ScreenLayerAddUpstream (&full, &letters[1]);
	KP_ScreenLayerName (u, "main");
	KP_ScreenLayerPush (u, KP_POINTER_GAME);
	TEST_CHECK (Has_Line (va ("input.layer call=push handle=%d flags=0 result=1 dest=game stack=none "
		"steps=+main#%d dest_after=menu stack_after=main#%d", u, u, u)));
	TEST_MSG ("log: %s", fake_log);
	KP_ScreenLayerPush (v, KP_POINTER_GAME);
	TEST_CHECK (Has_Line (va ("input.layer call=push handle=%d flags=0 result=1 dest=menu stack=main#%d "
		"steps=+menu#%d stack_after=menu#%d,main#%d", v, u, v, v, u)));
	TEST_MSG ("log: %s", fake_log);
	KP_ScreenLayerName (u, NULL);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (u);
	KP_ScreenLayerRemove (v);
}

static int	press_pushes;		// the layer Pressed_Pushes pushes

static int Pressed_Pushes (void *user, int key, int repeat)
{
	Pressed (user, key, repeat);
	KP_ScreenLayerPush (press_pushes, KP_POINTER_SYSTEM);
	return 1;
}

// a note the caller opens (keys.c does) holds what the layers are asked and what changes, in order, and no input.layer
// event is written for the push made inside it
static void test_log_note (void)
{
	kpscreenlayer_t	l = full;
	char	text[KP_SCREEN_NOTE_TEXT];
	int		a, b, c, d;

	Start ();
	Log_On ();
	a = Add_Letter (0);
	b = Add_Letter (1);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (b, KP_POINTER_SYSTEM | KP_LAYER_OVER);
	fake_log[0] = 0;

	// declined: nothing engaged, nothing changed
	declining = "b";
	TEST_CHECK (KP_ScreenLayersNoteBegin () == 1);
	TEST_CHECK (KP_ScreenLayersNoteBegin () == 0);		// open in this frame: what happens goes into it
	KP_ScreenLayersKey ('k', 1, 0);
	TEST_CHECK (KP_ScreenLayersNoteEnd (text, sizeof(text)) == 0);
	TEST_CHECK (strcmp (text, va ("dest=menu stack=layer#%d:system+over,layer#%d:system steps=layer#%d:system+over/declined",
		b, a, b)) == 0);
	TEST_MSG ("text: %s", text);

	// taken, then its release
	declining = "";
	KP_ScreenLayersNoteBegin ();
	KP_ScreenLayersKey ('k', 1, 0);
	KP_ScreenLayersKey ('k', 0, 0);
	TEST_CHECK (KP_ScreenLayersNoteEnd (text, sizeof(text)) == 1);
	TEST_CHECK (strstr (text, va ("steps=layer#%d:system+over/took,layer#%d:system+over/released", b, b)) != NULL);
	// Noted while open, and closed with no text made (the input.key event whose level is off)
	KP_ScreenLayersNoteBegin ();
	TEST_CHECK (KP_ScreenLayersNoted () == 0);
	KP_ScreenLayersKey ('k', 1, 0);
	TEST_CHECK (KP_ScreenLayersNoted () == 1);
	TEST_CHECK (KP_ScreenLayersNoteEnd (NULL, 0) == 1);
	TEST_CHECK (KP_ScreenLayersNoted () == 0);
	TEST_CHECK (KP_ScreenLayersNoteBegin () == 1);		// it was closed
	KP_ScreenLayersKey ('k', 0, 0);
	KP_ScreenLayersNoteEnd (NULL, 0);
	TEST_MSG ("text: %s", text);
	TEST_CHECK (KP_ScreenLayersNoteEnd (text, sizeof(text)) == 0 && !text[0]);		// closed

	// a press that pushes a layer: the push is a step before the answer of the layer that pushed it
	l.KeyPressed = Pressed_Pushes;
	c = KP_ScreenLayerAdd (&l, &letters[2]);
	d = Add_Letter (3);
	press_pushes = d;
	KP_ScreenLayerPush (c, KP_POINTER_OWN);
	fake_log[0] = 0;
	KP_ScreenLayersNoteBegin ();
	KP_ScreenLayersKey ('k', 1, 0);
	TEST_CHECK (KP_ScreenLayersNoteEnd (text, sizeof(text)) == 1);
	TEST_CHECK (strcmp (text, va ("dest=menu stack=layer#%d:own,layer#%d:system+over,layer#%d:system "
		"steps=+layer#%d:system,layer#%d:own/took stack_after=layer#%d:system,layer#%d:own,layer#%d:system+over,layer#%d:system",
		c, b, a, d, c, d, c, b, a)) == 0);
	TEST_MSG ("text: %s", text);
	TEST_CHECK (Count_Lines ("input.layer") == 0);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (b);
	KP_ScreenLayerRemove (c);
	KP_ScreenLayerRemove (d);
}

// the game-mode layers are asked from the top down, a layer with no KeyPressed has nothing to answer
static void test_log_note_game_band (void)
{
	kpscreenlayer_t	l = full;
	char	text[KP_SCREEN_NOTE_TEXT];
	int		g1, g2, g3;

	Start ();
	Log_On ();
	l.KeyPressed = NULL;
	g1 = Add_Letter (0);
	g2 = Add_Letter (1);
	g3 = KP_ScreenLayerAdd (&l, &letters[2]);
	KP_ScreenLayerPush (g1, KP_LAYER_GAME);
	KP_ScreenLayerPush (g2, KP_LAYER_GAME);
	KP_ScreenLayerPush (g3, KP_LAYER_GAME);
	declining = "b";
	KP_ScreenLayersNoteBegin ();
	KP_ScreenLayersKey ('k', 1, 0);
	TEST_CHECK (KP_ScreenLayersNoteEnd (text, sizeof(text)) == 1);
	TEST_CHECK (strcmp (text, va ("dest=game stack=layer#%d:game,layer#%d:game,layer#%d:game "
		"steps=layer#%d:game/nocall,layer#%d:game/declined,layer#%d:game/took", g3, g2, g1, g3, g2, g1)) == 0);
	TEST_MSG ("text: %s", text);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (g1);
	KP_ScreenLayerRemove (g2);
	KP_ScreenLayerRemove (g3);
}

// the steps are bounded: the text ends ",..." and later steps are not kept; a tiny buffer cuts the text, terminated
static void test_log_steps_full (void)
{
	char	text[KP_SCREEN_NOTE_TEXT], tiny[32];
	char	*p;
	int		a, i;

	Start ();
	Log_On ();
	a = Add_Letter (0);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayersNoteBegin ();
	for (i = 0; i < 200; i++)
		KP_ScreenLayerPush (a, KP_POINTER_OWN);
	TEST_CHECK (KP_ScreenLayersNoteEnd (text, sizeof(text)) == 1);
	p = strstr (text, ",... stack_after=");
	TEST_CHECK (p != NULL);
	TEST_CHECK (strlen (text) < sizeof(text) - 1 && strstr (p + 1, "^") == NULL);
	TEST_MSG ("text: %s", text);

	KP_ScreenLayersNoteBegin ();
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	TEST_CHECK (KP_ScreenLayersNoteEnd (tiny, sizeof(tiny)) == 1);
	TEST_CHECK (strlen (tiny) == sizeof(tiny) - 1);
	KP_ScreenLayersClear (1);
	KP_ScreenLayerRemove (a);
}

// a note an error left open is written as input.aborted when the next frame opens one, and the call opens its own
static void test_log_stale_note (void)
{
	char	text[KP_SCREEN_NOTE_TEXT];
	int		a;

	Start ();
	Log_On ();
	a = Add_Letter (0);
	TEST_CHECK (KP_ScreenLayersNoteBegin () == 1);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);		// into the note: no event of its own
	TEST_CHECK (Count_Lines ("input.layer") == 0);
	fake_frame = 1;
	KP_ScreenLayerPop (a);
	TEST_CHECK (Has_Line (va ("input.aborted dest=game stack=none steps=+layer#%d:system", a)));
	TEST_CHECK (Has_Line (va ("input.layer call=pop handle=%d dest=menu stack=layer#%d:system "
		"steps=-layer#%d:system dest_after=game stack_after=none", a, a, a)));
	TEST_MSG ("log: %s", fake_log);
	TEST_CHECK (KP_ScreenLayersNoteEnd (text, sizeof(text)) == 0);		// the call ended its note
	KP_ScreenLayerRemove (a);
}

// ---- menu entries and controls ----

// how many lines the fake log holds from the screen layers
static int Layer_Lines (void)
{
	return Count_Lines ("screen layers: ");
}

// the registration is refused with one line printed and 0 returned
static int Entry_Refused (const kpmenuentry_t *e)
{
	int		before = Layer_Lines ();

	return KP_MenuEntryAdd (e) == 0 && Layer_Lines () == before + 1;
}

// the entry with a pointer that is not a kppointer_t is refused
static int Entry_Refused_Pointer (const kpmenuentry_t *e, int pointer)
{
	kpmenuentry_t	copy = *e;

	memcpy (&copy.pointer, &pointer, sizeof(copy.pointer));
	return Entry_Refused (&copy);
}

static int Control_Refused (const kpcontrol_t *c)
{
	int		before = Layer_Lines ();

	return KP_ControlAdd (c) == 0 && Layer_Lines () == before + 1;
}

// each refusal of a menu entry prints one line and returns 0
static void test_menu_entry_refused (void)
{
	kpmenuentry_t	e;
	char		label[26];
	int			a, other, up;

	Start ();
	fake_module_calling = 0;
	a = Add_Letter (0);
	fake_module_calling = 1;
	other = Add_Letter (1);
	fake_module_calling = -1;
	up = KP_ScreenLayerAddUpstream (&full, &letters[2]);
	fake_module_calling = 0;
	e = (kpmenuentry_t){ KPMENUENTRY_INIT, .label = "my features", .layer = a, .pointer = KP_POINTER_SYSTEM };

	TEST_CHECK (Entry_Refused (NULL));
	e.size = (int)offsetof (kpmenuentry_t, pointer);
	TEST_CHECK (Entry_Refused (&e));
	e.size = (int)sizeof(e) + 4;
	TEST_CHECK (Entry_Refused (&e));
	e.size = (int)sizeof(e);
	e.label = NULL;
	TEST_CHECK (Entry_Refused (&e));
	e.label = "";
	TEST_CHECK (Entry_Refused (&e));
	memset (label, 'x', 25);
	label[25] = 0;
	e.label = label;
	TEST_CHECK (Entry_Refused (&e));		// 25 characters
	label[24] = 0;
	label[3] = 31;
	TEST_CHECK (Entry_Refused (&e));
	label[3] = 127;
	TEST_CHECK (Entry_Refused (&e));
	e.label = "my features";
	e.layer = 0;
	TEST_CHECK (Entry_Refused (&e));
	e.layer = a + 1000;
	TEST_CHECK (Entry_Refused (&e));
	e.layer = up;							// upstream's layer is never an entry's
	TEST_CHECK (Entry_Refused (&e));
	e.layer = other;						// another module's
	TEST_CHECK (Entry_Refused (&e));
	e.layer = a;
	TEST_CHECK (Entry_Refused_Pointer (&e, 0));
	TEST_CHECK (Entry_Refused_Pointer (&e, 3));
	TEST_CHECK (Entry_Refused_Pointer (&e, KP_POINTER_GAME));
	TEST_CHECK (Layer_Lines () == 15);		// each refusal printed one line
	KP_ScreenLayerRemove (a);
	KP_ScreenLayerRemove (other);
}

// up to 3 entries are taken, in order, with a copy of the label (24 characters is the longest)
static void test_menu_entry_registration (void)
{
	kpmenuentry_t	e = { KPMENUENTRY_INIT, .pointer = KP_POINTER_OWN };
	kpentryline_t	line;
	char		label[25];
	int			h[3], i;

	Start ();
	fake_module_calling = 0;
	e.layer = Add_Letter (0);
	memset (label, 'x', 24);
	label[24] = 0;
	label[3] = 'y';
	e.label = label;
	for (i = 0; i < 3; i++)
	{
		h[i] = KP_MenuEntryAdd (&e);
		TEST_CHECK (h[i] > 0 && (i == 0 || h[i] > h[i - 1]));
		label[0] = (char)('A' + i);			// changed after the call
	}
	TEST_CHECK (Entry_Refused (&e));		// the fourth
	TEST_CHECK (strstr (fake_log, "holds 3 entries") != NULL);
	TEST_CHECK (KP_MenuEntryLine (0, &line) == 1 && line.handle == h[0]);
	TEST_CHECK (line.label[0] == 'x' && line.label[3] == 'y' && strlen (line.label) == 24);
	TEST_CHECK (KP_MenuEntryLine (3, &line) == 0 && KP_MenuEntryLine (-1, &line) == 0);
	for (i = 0; i < 3; i++)
		KP_MenuEntryRemove (h[i]);
	KP_ScreenLayerRemove (e.layer);
}

// the commands the control tests know: the good ones, and the bad ones too, so that the form check is what refuses them
static const char *const control_commands[] = { "ex_a", "kpx_a", "+ex_b", "-ex_b", "+ex_c", "kp_x", "KP_x", "x_a", "ex",
	"exampleab_c", "ex_a b", "ex_a;b", "ex_a\"b", "ex_a\n", "ex_aaaaaaaaaaaaaaaaaaaaaaaaaaaa",
	"ex_aaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "-ex_d", "ex_e", "ex_f", "ex_g", "ex_h", "ex_i", "ex_", "1x_a", NULL };

// each refusal of a control prints one line and returns 0; the line names the command up to its first unprintable
// character
static void test_control_refused (void)
{
	static const char *const bad[] = { "-ex_b", "kp_x", "KP_x", "x_a", "ex", "exampleab_c", "ex_a b", "ex_a;b",
		"ex_a\"b", "ex_a\n", "ex_aaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "+ex_c", "-ex_d", "ex_", "1x_a", "ex_zz", "+ex_zz",
		"", NULL };
	kpcontrol_t	c = { KPCONTROL_INIT, .label = "vote yes", .command = "ex_a" };
	int			i;

	Start ();
	known_commands = control_commands;
	TEST_CHECK (Control_Refused (NULL));
	c.size = (int)offsetof (kpcontrol_t, command);
	TEST_CHECK (Control_Refused (&c));
	c.size = (int)sizeof(c) + 4;
	TEST_CHECK (Control_Refused (&c));
	c.size = (int)sizeof(c);
	c.label = "";
	TEST_CHECK (Control_Refused (&c));
	c.label = "vote yes";
	c.command = NULL;
	TEST_CHECK (Control_Refused (&c));
	for (i = 0; bad[i]; i++)
	{
		c.command = bad[i];
		TEST_CHECK_ (Control_Refused (&c), "%s refused", bad[i]);
	}

	fake_log[0] = 0;
	c.command = "ex_a\x01zz\n";
	TEST_CHECK (Control_Refused (&c));
	TEST_CHECK (!strcmp (fake_log, "screen layers: the command ex_a... is not prefix_name or +prefix_name of at most "
		"31 characters, so the control is refused\n"));
	fake_log[0] = 0;
	c.command = "ex_a\xc3\xa9";
	TEST_CHECK (Control_Refused (&c));
	TEST_CHECK (!strncmp (fake_log, "screen layers: the command ex_a... is not ", 42));
	fake_log[0] = 0;
	c.command = "ex_aaaaaaaaaaaaaaaaaaaaaaaaaaaaa";		// 32 characters: refused by length
	TEST_CHECK (Control_Refused (&c));
	TEST_CHECK (!strcmp (fake_log, "screen layers: the command ex_aaaaaaaaaaaaaaaaaaaaaaaaaaaaa is not prefix_name or "
		"+prefix_name of at most 31 characters, so the control is refused\n"));
	known_commands = NULL;
}

// controls are taken in order, with a copy of the command (31 characters is the longest); one name is a control once,
// whatever its case
static void test_control_registration (void)
{
	kpcontrol_t		c = { KPCONTROL_INIT, .label = "vote yes", .command = "ex_aaaaaaaaaaaaaaaaaaaaaaaaaaaa" };
	kpcontrolline_t	line;
	char			command[16] = "ex_a";
	int				h[6], i;

	Start ();
	known_commands = control_commands;
	h[0] = KP_ControlAdd (&c);
	TEST_CHECK (h[0] > 0);
	KP_ControlRemove (h[0]);

	c.command = command;
	h[0] = KP_ControlAdd (&c);
	TEST_CHECK (h[0] > 0);
	strcpy (command, "zzzzz");
	c.command = "EX_A";
	TEST_CHECK (Control_Refused (&c));
	TEST_CHECK (strstr (fake_log, "is already a control") != NULL);
	c.command = "kpx_a";
	h[1] = KP_ControlAdd (&c);
	c.command = "+ex_b";					// a pair: +ex_b with -ex_b
	h[2] = KP_ControlAdd (&c);
	TEST_CHECK (h[1] > h[0] && h[2] > h[1]);
	TEST_CHECK (KP_ControlLine (0, &line) == 1 && line.handle == h[0] && !strcmp (line.command, "ex_a")
		&& !strcmp (line.label, "vote yes"));
	TEST_CHECK (KP_ControlLine (2, &line) == 1 && !strcmp (line.command, "+ex_b"));
	TEST_CHECK (KP_ControlLine (3, &line) == 0);

	c.command = "ex_e";
	h[3] = KP_ControlAdd (&c);
	c.command = "ex_f";
	h[4] = KP_ControlAdd (&c);
	c.command = "ex_g";
	h[5] = KP_ControlAdd (&c);
	TEST_CHECK (h[3] > 0 && h[4] > 0 && h[5] > 0);
	for (i = 0; i < 6; i++)
		KP_ControlRemove (h[i]);
	TEST_CHECK (!KP_ControlListed (h[0]));
	known_commands = NULL;
}

// 64 controls are taken, in order, and the 65th is refused with one line; a removed control's place is free again
static void test_control_limit (void)
{
	static char			names[KP_MAX_CONTROLS + 1][16];
	static const char	*list[KP_MAX_CONTROLS + 2];
	kpcontrol_t			c = { KPCONTROL_INIT, .label = "vote yes" };
	kpcontrolline_t		line;
	int					h[KP_MAX_CONTROLS], i;

	for (i = 0; i <= KP_MAX_CONTROLS; i++)
	{
		snprintf (names[i], sizeof (names[i]), "ex_c%02i", i);
		list[i] = names[i];
	}
	Start ();
	known_commands = list;
	for (i = 0; i < KP_MAX_CONTROLS; i++)
	{
		c.command = names[i];
		h[i] = KP_ControlAdd (&c);
		TEST_CHECK (h[i] > 0);
	}
	TEST_CHECK (KP_MAX_CONTROLS == 64);
	TEST_CHECK (KP_ControlLine (KP_MAX_CONTROLS - 1, &line) == 1 && !strcmp (line.command, "ex_c63"));
	TEST_CHECK (KP_ControlLine (KP_MAX_CONTROLS, &line) == 0);

	c.command = names[KP_MAX_CONTROLS];
	TEST_CHECK (Control_Refused (&c));		// the 65th
	TEST_CHECK (strstr (fake_log, "holds 64 controls") != NULL);
	KP_ControlRemove (h[10]);
	h[10] = KP_ControlAdd (&c);		// a removed control's place is free again
	TEST_CHECK (h[10] > 0);
	for (i = 0; i < KP_MAX_CONTROLS; i++)
		KP_ControlRemove (h[i]);
	known_commands = NULL;
}

// one sequence of handles for layers, entries and controls: a handle of one kind given to another kind's function is
// ignored; registration order survives a removal in the middle, and a handle is not reused
static void test_menu_handles (void)
{
	static const char *const known[] = { "ex_a", "ex_b", "ex_c", "ex_d", NULL };
	kpmenuentry_t	e = { KPMENUENTRY_INIT, .label = "a", .layer = 0, .pointer = KP_POINTER_SYSTEM };
	kpcontrol_t		c = { KPCONTROL_INIT, .label = "c", .command = "ex_a" };
	kpentryline_t	el;
	kpcontrolline_t	cl;
	int		layer, eh[3], ch[3], i;

	Start ();
	known_commands = known;
	layer = Add_Letter (0);
	e.layer = layer;
	eh[0] = KP_MenuEntryAdd (&e);
	ch[0] = KP_ControlAdd (&c);
	TEST_CHECK (eh[0] > layer && ch[0] > eh[0]);
	KP_ScreenLayerRemove (eh[0]);			// not a layer: ignored
	KP_ScreenLayerRemove (ch[0]);
	KP_MenuEntryRemove (layer);				// not an entry
	KP_MenuEntryRemove (ch[0]);
	KP_ControlRemove (layer);
	KP_ControlRemove (eh[0]);
	KP_ControlRemove (0);
	KP_MenuEntryRemove (-1);
	TEST_CHECK (KP_ScreenLayerPush (layer, KP_POINTER_SYSTEM) == 1);		// the layer is still registered
	TEST_CHECK (KP_MenuEntryLine (0, &el) && KP_ControlLine (0, &cl));
	TEST_CHECK (!KP_ControlListed (eh[0]) && !KP_ControlListed (layer) && KP_ControlListed (ch[0]));
	TEST_CHECK (!Layer_Lines ());

	e.label = "b";
	eh[1] = KP_MenuEntryAdd (&e);
	e.label = "c";
	eh[2] = KP_MenuEntryAdd (&e);
	c.command = "ex_b";
	ch[1] = KP_ControlAdd (&c);
	c.command = "ex_c";
	ch[2] = KP_ControlAdd (&c);
	KP_MenuEntryRemove (eh[1]);
	KP_ControlRemove (ch[0]);
	TEST_CHECK (KP_MenuEntryLine (0, &el) && el.handle == eh[0] && KP_MenuEntryLine (1, &el) && el.handle == eh[2]);
	TEST_CHECK (!KP_MenuEntryLine (2, &el));
	TEST_CHECK (KP_ControlLine (0, &cl) && cl.handle == ch[1] && KP_ControlLine (1, &cl) && cl.handle == ch[2]);
	TEST_CHECK (!KP_ControlLine (2, &cl));
	e.label = "d";
	i = KP_MenuEntryAdd (&e);
	TEST_CHECK (i > ch[2]);					// never an old handle
	KP_MenuEntryRemove (i);
	KP_MenuEntryRemove (eh[0]);
	KP_MenuEntryRemove (eh[2]);
	KP_ControlRemove (ch[1]);
	KP_ControlRemove (ch[2]);
	KP_ScreenLayerRemove (layer);
	known_commands = NULL;
}

// removing a layer removes the entries that name it, and only them
static void test_entries_leave_with_layer (void)
{
	kpmenuentry_t	e = { KPMENUENTRY_INIT, .label = "one", .pointer = KP_POINTER_SYSTEM };
	kpentryline_t	line;
	int		a, b, ea, ea2, eb;

	Start ();
	a = Add_Letter (0);
	b = Add_Letter (1);
	e.layer = a;
	ea = KP_MenuEntryAdd (&e);
	e.layer = b;
	eb = KP_MenuEntryAdd (&e);
	e.layer = a;
	ea2 = KP_MenuEntryAdd (&e);
	TEST_CHECK (ea > 0 && eb > 0 && ea2 > 0);
	KP_ScreenLayerRemove (a);
	TEST_CHECK (KP_MenuEntryLine (0, &line) && line.handle == eb && !KP_MenuEntryLine (1, &line));
	TEST_CHECK (KP_MenuEntryPush (ea) == 0 && KP_MenuEntryPush (ea2) == 0);
	TEST_CHECK (!Layer_Lines ());
	KP_ScreenLayerRemove (b);
	TEST_CHECK (!KP_MenuEntryLine (0, &line));
}

// choosing an entry pushes its layer over the menu; a layer stacked under the menus leaves first (LayerPopped once)
static void test_menu_entry_push (void)
{
	kpmenuentry_t	e = { KPMENUENTRY_INIT, .label = "feat", .pointer = KP_POINTER_OWN };
	int		a, u1, u2, eh;

	Start ();
	fake_module_calling = 0;
	a = Add_Letter (0);
	e.layer = a;
	eh = KP_MenuEntryAdd (&e);
	fake_module_calling = -1;
	u1 = KP_ScreenLayerAddUpstream (&full, &letters[1]);
	u2 = KP_ScreenLayerAddUpstream (&full, &letters[2]);
	TEST_CHECK (KP_MenuEntryPush (0) == 0 && KP_MenuEntryPush (a) == 0);

	KP_ScreenLayerPush (u1, KP_POINTER_GAME);
	TEST_CHECK (KP_MenuEntryPush (eh) == 1);
	TEST_CHECK (KP_ScreenLayerOnTop (a) && KP_ScreenLayerDepth () == 2);
	TEST_CHECK (KP_ScreenLayerPointer () == KP_POINTER_OWN);
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "bd ad ") == 0);		// the menu under it is drawn first

	// the layer stacked lower, under two of upstream's layers: popped, then over the one that chose it
	KP_ScreenLayersClear (1);
	KP_ScreenLayerPush (a, KP_POINTER_SYSTEM);
	KP_ScreenLayerPush (u1, KP_POINTER_GAME);
	KP_ScreenLayerPush (u2, KP_POINTER_GAME);
	ev_log[0] = 0;
	TEST_CHECK (KP_MenuEntryPush (eh) == 1);
	TEST_CHECK (strcmp (ev_log, "ax ") == 0);
	TEST_CHECK (KP_ScreenLayerDepth () == 3 && KP_ScreenLayerOnTop (a) && KP_ScreenLayerStacked (u1) &&
		KP_ScreenLayerStacked (u2));
	TEST_CHECK (KP_ScreenLayerPointer () == KP_POINTER_OWN);
	ev_log[0] = 0;
	KP_ScreenLayersDraw ();
	TEST_CHECK (strcmp (ev_log, "cd ad ") == 0);
	KP_ScreenLayersClear (1);

	// the entry left with its layer
	KP_ScreenLayerRemove (a);
	TEST_CHECK (KP_MenuEntryPush (eh) == 0);
}

// a module's Shutdown has ended: upstream removes its controls, entries and layers, and the lines of other modules and
// of upstream's own stay; the debug line has two forms
static void test_menu_lines_detach (void)
{
	static const char *const known[] = { "ex_a", "ex_b", "ex_c", "ex_d", "ex_e", NULL };
	kpmenuentry_t	e = { KPMENUENTRY_INIT, .label = "e", .pointer = KP_POINTER_SYSTEM };
	kpcontrol_t		c = { KPCONTROL_INIT, .label = "c", .command = "ex_a" };
	kpentryline_t	el;
	kpcontrolline_t	cl;
	int		layer[3], own, eh_own, ch_own;

	Start ();
	known_commands = known;
	// module 0: a layer, an entry and a control; module 1: the same; upstream's own: an entry and a control
	fake_module_calling = 0;
	layer[0] = Add_Letter (0);
	e.layer = layer[0];
	KP_MenuEntryAdd (&e);
	KP_ControlAdd (&c);
	fake_module_calling = 1;
	layer[1] = Add_Letter (1);
	e.layer = layer[1];
	KP_MenuEntryAdd (&e);
	c.command = "ex_b";
	KP_ControlAdd (&c);
	fake_module_calling = -1;
	own = Add_Letter (2);
	e.layer = own;
	eh_own = KP_MenuEntryAdd (&e);
	c.command = "ex_c";
	ch_own = KP_ControlAdd (&c);
	fake_module_calling = 2;			// a module with a control and no layer
	c.command = "ex_d";
	KP_ControlAdd (&c);
	fake_module_calling = 3;			// a module with a layer only
	layer[2] = Add_Letter (3);
	fake_module_calling = -1;
	TEST_CHECK (fake_detach != NULL && !Layer_Lines ());

	KP_ScreenLayerPush (layer[0], KP_POINTER_SYSTEM);
	fake_detach (7);					// a module with nothing
	TEST_CHECK (!Count_Lines (" removed") && KP_MenuEntryLine (2, &el) && KP_ControlLine (3, &cl));
	fake_detach (0);
	TEST_CHECK (strcmp (fake_log, "screen layers: 1 layers, 1 menu entries, 1 controls of module 0 removed\n") == 0);
	TEST_CHECK (!KP_ScreenLayerStacked (layer[0]) && KP_MenuEntryLine (1, &el) && !KP_MenuEntryLine (2, &el));
	TEST_CHECK (KP_ControlLine (2, &cl) && !KP_ControlLine (3, &cl));
	TEST_CHECK (KP_MenuEntryLine (0, &el) && !strcmp (el.label, "e"));
	TEST_CHECK (KP_ControlLine (0, &cl) && !strcmp (cl.command, "ex_b"));
	fake_log[0] = 0;
	fake_detach (2);
	TEST_CHECK (strcmp (fake_log, "screen layers: 0 layers, 0 menu entries, 1 controls of module 2 removed\n") == 0);
	fake_log[0] = 0;
	fake_detach (3);
	TEST_CHECK (strcmp (fake_log, "screen layers: 1 layers of module 3 removed\n") == 0);
	fake_log[0] = 0;
	fake_detach (1);
	TEST_CHECK (strcmp (fake_log, "screen layers: 1 layers, 1 menu entries, 1 controls of module 1 removed\n") == 0);
	// upstream's own lines stay, with their layer
	TEST_CHECK (KP_MenuEntryLine (0, &el) && el.handle == eh_own && !KP_MenuEntryLine (1, &el));
	TEST_CHECK (KP_ControlLine (0, &cl) && cl.handle == ch_own && !KP_ControlLine (1, &cl));
	TEST_CHECK (KP_ScreenLayerPush (own, KP_POINTER_SYSTEM) == 1);
	KP_ScreenLayerRemove (own);
	KP_MenuEntryRemove (eh_own);
	KP_ControlRemove (ch_own);
	known_commands = NULL;
}

TEST_LIST = {
	{ "registration", test_registration },
	{ "short_registration", test_short_registration },
	{ "stack", test_stack },
	{ "key_dest_follows_stack", test_key_dest_follows_stack },
	{ "full_stack", test_full_stack },
	{ "keys", test_keys },
	{ "declined_not_held", test_declined_not_held },
	{ "declined_repeat", test_declined_repeat },
	{ "declined_pop_self", test_declined_pop_self },
	{ "null_pressed_declines", test_null_pressed_declines },
	{ "characters_and_mouse", test_characters_and_mouse },
	{ "drawing", test_drawing },
	{ "drawing_scale", test_drawing_scale },
	{ "draw_over", test_draw_over },
	{ "flags_refused", test_flags_refused },
	{ "changes_during_calls", test_changes_during_calls },
	{ "draw_over_changes", test_draw_over_changes },
	{ "push_during_calls", test_push_during_calls },
	{ "detach", test_detach },
	{ "remove_not_upstream", test_remove_not_upstream },
	{ "upstream_push_pop_in_module", test_upstream_push_pop_in_module },
	{ "upstream_refused_in_module", test_upstream_refused_in_module },
	{ "null_layer", test_null_layer },
	{ "game_mode", test_game_mode },
	{ "game_under_input", test_game_under_input },
	{ "game_repush", test_game_repush },
	{ "flags_query", test_flags_query },
	{ "game_flags_refused", test_game_flags_refused },
	{ "clear_game_layers", test_clear_game_layers },
	{ "game_band_draw_only", test_game_band_draw_only },
	{ "game_band", test_game_band },
	{ "game_band_repeats", test_game_band_repeats },
	{ "game_band_stack", test_game_band_stack },
	{ "game_band_cancel", test_game_band_cancel },
	{ "game_band_changes", test_game_band_changes },
	{ "game_band_pushes", test_game_band_pushes },
	{ "log_off", test_log_off },
	{ "log_push_pop", test_log_push_pop },
	{ "log_refused_push", test_log_refused_push },
	{ "log_nested_calls", test_log_nested_calls },
	{ "log_remove_detach", test_log_remove_detach },
	{ "log_menu_named", test_log_menu_named },
	{ "log_note", test_log_note },
	{ "log_note_game_band", test_log_note_game_band },
	{ "log_steps_full", test_log_steps_full },
	{ "log_stale_note", test_log_stale_note },
	{ "menu_entry_refused", test_menu_entry_refused },
	{ "menu_entry_registration", test_menu_entry_registration },
	{ "control_refused", test_control_refused },
	{ "control_registration", test_control_registration },
	{ "control_limit", test_control_limit },
	{ "menu_handles", test_menu_handles },
	{ "entries_leave_with_layer", test_entries_leave_with_layer },
	{ "menu_entry_push", test_menu_entry_push },
	{ "menu_lines_detach", test_menu_lines_detach },
	{ NULL, NULL }
};
