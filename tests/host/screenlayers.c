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
// system layer would. Each layer pops itself on Escape and draws one fill while it is on top. host_menuline adds and
// removes the lines of the Options menu and Customize Controls for them. Nothing registers until a command says so, so
// the other scenes run as they did.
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

// ---- host_menuline: the menu entries and controls (client/kpscreen.h) ----

#define MAX_HOST_LINES	16

static int		entry_handles[MAX_HOST_LINES];
static int		control_handles[MAX_HOST_LINES];

// what the controls' commands print when they run: their own name
static void Host_Ctl_f (void)
{
	Com_Printf ("%s\n", Cmd_Argv (0));
}

// host_ctl_x, host_ctl_a to host_ctl_p, +host_ctl_y and -host_ctl_y exist once a control is added (commands the other
// scenes never see)
static void Host_CtlCommands (void)
{
	static char		names[MAX_HOST_LINES][12];
	static qboolean	added;
	int		i;

	if (added)
		return;
	added = true;
	Cmd_AddCommand ("host_ctl_x", Host_Ctl_f);
	for (i = 0; i < MAX_HOST_LINES; i++)
	{
		Com_sprintf (names[i], sizeof (names[i]), "host_ctl_%c", 'a' + i);
		Cmd_AddCommand (names[i], Host_Ctl_f);
	}
	Cmd_AddCommand ("+host_ctl_y", Host_Ctl_f);
	Cmd_AddCommand ("-host_ctl_y", Host_Ctl_f);
}

// the first place of a list of lines that holds none: MAX_HOST_LINES when all do
static int Host_FreePlace (const int *handles_of)
{
	int		i;

	for (i = 0; i < MAX_HOST_LINES && handles_of[i]; i++)
		;
	return i;
}

// the lines the registry holds: each entry's label, each control's label and command
static void Host_MenuLineSummary (void)
{
	kpentryline_t	e;
	kpcontrolline_t	c;
	int		i;

	Com_Printf ("host_menuline");
	for (i = 0; KP_MenuEntryLine (i, &e); i++)
		Com_Printf (" entry \"%s\"", e.label);
	for (i = 0; KP_ControlLine (i, &c); i++)
		Com_Printf (" control \"%s\" %s", c.label, c.command);
	Com_Printf ("\n");
}

static void Host_MenuLineAdd (void)
{
	int		i;

	if (!strcmp (Cmd_Argv (1), "entry") && Cmd_Argc () == 5)
	{
		kpmenuentry_t	e = { KPMENUENTRY_INIT, .label = Cmd_Argv (2), .layer = handles[Cmd_Argv (3)[0] == 'b'],
			.pointer = strcmp (Cmd_Argv (4), "own") ? KP_POINTER_SYSTEM : KP_POINTER_OWN };

		i = Host_FreePlace (entry_handles);
		if (i < MAX_HOST_LINES)
			entry_handles[i] = KP_MenuEntryAdd (&e);
	}
	else
	{
		kpcontrol_t		c = { KPCONTROL_INIT, .label = Cmd_Argv (2), .command = Cmd_Argv (3) };

		Host_CtlCommands ();
		i = Host_FreePlace (control_handles);
		if (i < MAX_HOST_LINES)
			control_handles[i] = KP_ControlAdd (&c);
	}
}

static void Host_MenuLineRemove (void)
{
	int		i = atoi (Cmd_Argv (3));

	if (i < 0 || i >= MAX_HOST_LINES)
		return;
	if (!strcmp (Cmd_Argv (2), "entry"))
	{
		KP_MenuEntryRemove (entry_handles[i]);
		entry_handles[i] = 0;
	}
	else
	{
		KP_ControlRemove (control_handles[i]);
		control_handles[i] = 0;
	}
}

// host_menuline entry LABEL a|b system|own | control LABEL COMMAND | remove entry|control N | gamedir | (none): entry
// adds a line to the Options menu for layer a or b of host_layer; control adds a line to Customize Controls for
// host_ctl_x, +host_ctl_y or another command; each takes the first free place of the host's list of 16 (a refused
// line leaves it free) and remove takes the line of place N (0 up) out again; gamedir makes the menus say that the game
// folder has changed (as after a mod's gamedir); with no argument the registry's lines are printed
static void Host_MenuLine_f (void)
{
	const char	*what = Cmd_Argv (1);

	if ((!strcmp (what, "entry") && Cmd_Argc () == 5) || (!strcmp (what, "control") && Cmd_Argc () == 4))
		Host_MenuLineAdd ();
	else if (!strcmp (what, "remove") && Cmd_Argc () == 4)
		Host_MenuLineRemove ();
	else if (!strcmp (what, "gamedir"))
		fs_gamedir_changed = true;
	else if (!*what)
		Host_MenuLineSummary ();
	else
		Com_Printf ("usage: host_menuline [entry LABEL a|b system|own | control LABEL COMMAND | remove entry|control N "
			"| gamedir]\n");
}

void Host_ScreenLayersInit (void)
{
	Cmd_AddCommand ("host_layer", Host_Layer_f);
	Cmd_AddCommand ("host_menuline", Host_MenuLine_f);
}
