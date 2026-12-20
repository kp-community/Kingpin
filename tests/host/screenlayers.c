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
// the client's screen layers (client/kpscreen.h) as the scenes see them: host_layer registers two layers, a and b, that
// log every call they get, and pushes, pops and removes them, moves the mouse and takes the input focus away as the
// system layer would. Each layer pops itself on Escape and draws one fill while it is on top. Nothing registers until
// the command says so, so the other scenes run as they did.
#include "../../client/client.h"
#include "host.h"

static int		handles[2];
static char		calls_log[1024];
static int		draws[2];			// LayerDrawing calls since the last print
static kpscreen_t	last_screen;
static int		declined_key[2];	// the key each layer declines (0: none)
static int		kept_key;			// the key both layers take and keep holding (0: none): Escape does not pop then

static void Log (const char *fmt, ...)
{
	va_list	ap;
	size_t	n = strlen (calls_log);

	if (n + 64 > sizeof(calls_log))
		return;
	va_start (ap, fmt);
	vsnprintf (calls_log + n, sizeof(calls_log) - n, fmt, ap);
	va_end (ap);
}

// the layer's letter, from its user pointer (an index into handles)
static char Letter (void *user)
{
	return (char)('a' + (int *)user - handles);
}

static void LayerDrawing (void *user, const kpscreen_t *screen)
{
	draws[(int *)user - handles]++;
	last_screen = *screen;
	re.DrawFillRGBAlpha (8, 8, 16, 16, 1, 0, 0, 0.5f);
}

static int KeyPressed (void *user, int key, int repeat)
{
	Log (" %c:press %s", Letter (user), Key_KeynumToString (key));
	if (repeat)
		Log (".%d", repeat);
	if (key == declined_key[(int *)user - handles])
		return 0;
	if (key == K_ESCAPE && key != kept_key)
		KP_ScreenLayerPop (*(int *)user);
	return 1;
}

static void KeyReleased (void *user, int key)
{
	Log (" %c:release %s", Letter (user), Key_KeynumToString (key));
}

static void KeyCancelled (void *user, int key)
{
	Log (" %c:cancel %s", Letter (user), Key_KeynumToString (key));
}

static void CharacterTyped (void *user, int c)
{
	Log (" %c:char %c", Letter (user), c);
}

static void MouseMoved (void *user, float dx, float dy, float x, float y)
{
	Log (" %c:mouse %g,%g,%g,%g", Letter (user), dx, dy, x, y);
}

static void LayerPopped (void *user)
{
	Log (" %c:popped", Letter (user));
}

static const kpscreenlayer_t	layer = { KPSCREENLAYER_INIT, .LayerDrawing = LayerDrawing, .KeyPressed = KeyPressed,
	.KeyReleased = KeyReleased, .KeyCancelled = KeyCancelled, .CharacterTyped = CharacterTyped, .MouseMoved = MouseMoved,
	.LayerPopped = LayerPopped };

static int *LayerNamed (const char *name)
{
	if (name[0] >= 'a' && name[0] <= 'b' && !name[1])
		return &handles[name[0] - 'a'];
	Com_Printf ("host_layer: no layer named %s (a or b)\n", name);
	return NULL;
}

static void Host_LayerPush (const int *h)
{
	int		flags = !strcmp (Cmd_Argv (3), "game") ? KP_LAYER_GAME
		: !strcmp (Cmd_Argv (3), "own") ? KP_POINTER_OWN : KP_POINTER_SYSTEM;

	if (!strcmp (Cmd_Argv (4), "over"))
		flags |= KP_LAYER_OVER;
	if (!KP_ScreenLayerPush (*h, flags))
		Log (" refused");
}

// the calls logged since the last print, the draws of each layer, the stack and the size of the last screen drawn
static void Host_LayerSummary (void)
{
	Com_Printf ("host_layer [%s ] draws %d %d top %c depth %d pointer %d screen %dx%d scale %g\n", calls_log,
		draws[0], draws[1], KP_ScreenLayerOnTop (handles[0]) ? 'a' : KP_ScreenLayerOnTop (handles[1]) ? 'b' : '-',
		KP_ScreenLayerDepth (), KP_ScreenLayerPointer (), last_screen.width, last_screen.height, last_screen.scale);
	calls_log[0] = 0;
	draws[0] = draws[1] = 0;
}

// the key named by the argument of decline and keep: 0 for none
static int Host_LayerKeyArg (void)
{
	return strcmp (Cmd_Argv (2), "none") ? Key_StringToKeynum (Cmd_Argv (2)) : 0;
}

// decline KEY|none [a|b]: the layer named, or both, decline the key
static void Host_LayerDecline (void)
{
	const char	*name = Cmd_Argv (3);
	int			key = Host_LayerKeyArg (), i;

	for (i = 0; i < 2; i++)
	{
		if (!*name || name[0] == 'a' + i)
			declined_key[i] = key;
	}
}

// host_layer add | push a|b system|own|game [over] | pop a|b | remove a|b | mouse DX DY X Y | focus | cinematic |
// decline KEY|none [a|b] | keep KEY|none | (none): add registers a and b; push with over draws the layer over the one
// below it, and with game pushes it as a game-mode layer (KP_LAYER_GAME); focus lets every key go as a window that
// loses the input focus does (Key_ClearStates); mouse gives the top layer a motion as the system layer does (X and Y in
// pixels); cinematic prints whether a cinematic plays and the frame it is at; decline makes the layer named, or both,
// decline KEY (they log it and return 0; every other key is taken); keep makes them take KEY without popping on it,
// when that is Escape. With no argument: the summary of Host_LayerSummary.
static void Host_Layer_f (void)
{
	const char	*what = Cmd_Argv (1);
	int			*h = NULL;

	if (Cmd_Argc () > 2 && (!strcmp (what, "push") || !strcmp (what, "pop") || !strcmp (what, "remove")))
	{
		h = LayerNamed (Cmd_Argv (2));
		if (!h)
			return;
	}
	if (!strcmp (what, "add"))
	{
		handles[0] = KP_ScreenLayerAdd (&layer, &handles[0]);
		handles[1] = KP_ScreenLayerAdd (&layer, &handles[1]);
	}
	else if (!strcmp (what, "push") && h)
		Host_LayerPush (h);
	else if (!strcmp (what, "pop") && h)
		KP_ScreenLayerPop (*h);
	else if (!strcmp (what, "remove") && h)
		KP_ScreenLayerRemove (*h);
	else if (!strcmp (what, "mouse") && Cmd_Argc () == 6)
		KP_ScreenLayersMouse ((float)atof (Cmd_Argv (2)), (float)atof (Cmd_Argv (3)), (float)atof (Cmd_Argv (4)),
			(float)atof (Cmd_Argv (5)));
	else if (!strcmp (what, "decline") && (Cmd_Argc () == 3 || Cmd_Argc () == 4))
		Host_LayerDecline ();
	else if (!strcmp (what, "keep") && Cmd_Argc () == 3)
		kept_key = Host_LayerKeyArg ();
	else if (!strcmp (what, "focus"))
		Key_ClearStates ();
	else if (!strcmp (what, "cinematic"))
		Com_Printf ("host_layer cinematic %s frame %d\n", cl.cinematictime > 0 ? "playing" : "off", cl.cinematicframe);
	else if (!*what)
		Host_LayerSummary ();
	else
		Com_Printf ("usage: host_layer [add | push a|b system|own|game [over] | pop a|b | remove a|b | mouse DX DY X Y "
			"| focus | cinematic | decline KEY|none [a|b] | keep KEY|none]\n");
}

void Host_ScreenLayersInit (void)
{
	Cmd_AddCommand ("host_layer", Host_Layer_f);
}
