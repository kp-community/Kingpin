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
/*
 * example_second_main.c: the engine part of the example's second module: a "downstream:" line for each call, for the
 * tests of the order between modules. It leaves out RendererLoaded and MapRegistering (a member may be NULL), and
 * its size ends at MapRegistering, as a module built before AssetSourcesChanged was added (the test of compatibility,
 * KP-RFC 0001 section 8.2): its AssetSourcesChanged, set beyond that size, must never be called (it prints a line the tests
 * fail on). It
 * registers a frame event, a screen layer, a line of the Options menu for the layer and a line of Customize Controls
 * for a key held down (+example_zoom and -example_zoom), and asset sources, and removes none of them at Shutdown, which
 * upstream does (the two commands it removes itself). Its asset source goes at the end of the list and supplies assets of the server's origin: example_second.cfg, a script (found only
 * by exec, as the type is not one the game downloads), and pics/example_second.tga, an image, which the first module's
 * pics/example_made.tga is made from.
 *
 * For a play-test of the screen layers: the console command example_layer ("example_layer own") pushes that layer,
 * which shows what it receives; see EXAMPLE_Layer_f. The layer reads the flags it was pushed with from the engine
 * (KP_ScreenLayerFlags) in each call, so it draws and takes keys by its mode whoever pushed it. In "game" mode the
 * layer is a game-mode layer (KP_LAYER_GAME): it takes F9 and F10 only, and the game has every other key, Escape
 * included. The command pushes the layer at once and refuses when the server's text runs it (Cmd_FromServer), as a
 * layer meant for the player alone does (KP-RFC 0001 section 10).
 *
 * Not on DOWNSTREAM.md's source-stable list, and used here at the module's own risk: Com_sprintf, which is an internal
 * use and can change without an entry in DOWNSTREAM.md. The renderer's slots re.Draw2DQuads and re.DrawCharStyle (with
 * r2dvert_t and R2D_CHAR_ITALIC) are extended slots, frozen from the release that carries them (KP-RFC 0001 section
 * 5.3), and NULL in an older renderer, which is why the example tests them before use. The table's retail slots are
 * stable.
 */
#include <stddef.h>
#include "qcommon/qcommon.h"
#include "qcommon/kpmodule.h"
#include "client/client.h"	// every point the engine offers, with its KP_HAVE_ macro (KP-RFC 0001 section 4.4)

#ifdef KP_HAVE_SCREEN_LAYERS
static int		example_layer;			// the handle of the layer

// what the layer last received, for its panel
static struct
{
	int		pressed, released;			// the last key pressed and released
	int		character;					// the last character typed
	int		held, cancelled;			// keys held, KeyCancelled calls
	float	move_x, move_y;				// MouseMoved's position
} example_seen;

static void EXAMPLE_Text (int x, int y, const char *s)
{
	if (!re.DrawChar)
		return;
	for ( ; *s; s++, x += 8)
		re.DrawChar (x, y, *s);
}

// a line in italics, or upright with a renderer that has no DrawCharStyle
static void EXAMPLE_Italic (int x, int y, const char *s)
{
	static const float	white[4] = { 1, 1, 1, 1 };

	if (!re.DrawCharStyle)
	{
		EXAMPLE_Text (x, y, s);
		return;
	}
	for ( ; *s; s++, x += 8)
		re.DrawCharStyle (x, y, *s, white, R2D_CHAR_ITALIC);
}

static void EXAMPLE_Panel (int x, int y, int w, int h)
{
	if (re.Draw2DQuads)
	{
		// a gradient, bluer at the top
		r2dvert_t	v[4] = {
			{ x, y, 0, 0, { 0.1f, 0.2f, 0.5f, 0.75f } },
			{ x + w, y, 1, 0, { 0.1f, 0.2f, 0.5f, 0.75f } },
			{ x + w, y + h, 1, 1, { 0, 0, 0.1f, 0.75f } },
			{ x, y + h, 0, 1, { 0, 0, 0.1f, 0.75f } },
		};
		re.Draw2DQuads (NULL, v, 1, 0);
	}
	else if (re.DrawFillRGBAlpha)
		re.DrawFillRGBAlpha (x, y, w, h, 0, 0.1f, 0.3f, 0.7f);
}

static void EXAMPLE_Pointer (float x, float y)
{
	// a triangle: a quad with a repeated vertex
	static const float	c[4] = { 1, 0.9f, 0.2f, 1 };
	r2dvert_t	v[4];
	int			i;
	const float	px[4] = { 0, 0, 7, 7 }, py[4] = { 0, 12, 8, 8 };

	if (!re.Draw2DQuads)
		return;
	for (i = 0; i < 4; i++)
	{
		v[i].x = x + px[i];
		v[i].y = y + py[i];
		v[i].s = v[i].t = 0;
		memcpy (v[i].rgba, c, sizeof (c));
	}
	re.Draw2DQuads (NULL, v, 1, 0);
}

static void EXAMPLE_LayerDrawing (void *user, const kpscreen_t *screen)
{
	char	line[96];
	int		flags = KP_ScreenLayerFlags (example_layer);
	int		x = 20, y = 20;
	const char	*pointer = (flags & KP_LAYER_POINTERMASK) == KP_POINTER_OWN ? "own" : "system";
	const char	*mode = flags & KP_LAYER_GAME ? "game" : "";

	EXAMPLE_Panel (x - 8, y - 8, 360, 100);
	if (*mode)
		Com_sprintf (line, sizeof (line), "example_layer: %s, takes F9 and F10", mode);
	else
		Com_sprintf (line, sizeof (line), "example_layer: %s pointer%s", pointer,
			flags & KP_LAYER_OVER ? ", over" : "");
	EXAMPLE_Italic (x, y, line);
	Com_sprintf (line, sizeof (line), "pressed %s, released %s",
		example_seen.pressed ? Key_KeynumToString (example_seen.pressed) : "-",
		example_seen.released ? Key_KeynumToString (example_seen.released) : "-");
	EXAMPLE_Text (x, y + 10, line);
	Com_sprintf (line, sizeof (line), "typed %c  held %d  cancelled %d",
		example_seen.character ? example_seen.character : '-', example_seen.held, example_seen.cancelled);
	EXAMPLE_Text (x, y + 20, line);
	Com_sprintf (line, sizeof (line), "moved %.1f %.1f  screen %.1f %.1f", example_seen.move_x, example_seen.move_y,
		screen->pointer_x, screen->pointer_y);
	EXAMPLE_Text (x, y + 30, line);
	Com_sprintf (line, sizeof (line), "time %d ms  %s", screen->time, *mode ? "example_layer 0 pops it" : "Escape pops it");
	EXAMPLE_Text (x, y + 40, line);
	if ((flags & KP_LAYER_POINTERMASK) == KP_POINTER_OWN && screen->pointer_x >= 0)
		EXAMPLE_Pointer (screen->pointer_x, screen->pointer_y);
}

static int EXAMPLE_KeyPressed (void *user, int key, int repeat)
{
	if (key == K_F11)
		return 0;		// the screenshot key's binding runs
	if ((KP_ScreenLayerFlags (example_layer) & KP_LAYER_GAME) && key != K_F9 && key != K_F10)
		return 0;		// a game-mode layer takes two keys: the game has the others, Escape's menu included
	if (key == K_ESCAPE)
	{
		KP_ScreenLayerPop (example_layer);
		return 1;
	}
	example_seen.pressed = key;
	if (!repeat)
		example_seen.held++;
	return 1;
}

static void EXAMPLE_KeyReleased (void *user, int key)
{
	example_seen.released = key;
	if (example_seen.held > 0)
		example_seen.held--;
}

static void EXAMPLE_KeyCancelled (void *user, int key)
{
	example_seen.cancelled++;
	if (example_seen.held > 0)
		example_seen.held--;
}

static void EXAMPLE_CharacterTyped (void *user, int c)
{
	example_seen.character = c;
}

static void EXAMPLE_MouseMoved (void *user, float dx, float dy, float x, float y)
{
	example_seen.move_x = x;
	example_seen.move_y = y;
}

static const kpscreenlayer_t	EXAMPLE_SecondLayerCalls = { KPSCREENLAYER_INIT,
	.LayerDrawing = EXAMPLE_LayerDrawing,
	.KeyPressed = EXAMPLE_KeyPressed,
	.KeyReleased = EXAMPLE_KeyReleased,
	.KeyCancelled = EXAMPLE_KeyCancelled,
	.CharacterTyped = EXAMPLE_CharacterTyped,
	.MouseMoved = EXAMPLE_MouseMoved };

// example_layer MODE: "system" or "own" pushes the layer with that pointer, "over" after it ("own over", "own_over")
// adds KP_LAYER_OVER, "game" pushes it as a game-mode layer, and "0" pops it. Not for the server's text
static void EXAMPLE_Layer_f (void)
{
	const char	*s = Cmd_Argv (1);
	int			flags;

	if (Cmd_FromServer ())
	{
		Com_Printf ("example_layer: not run from the server's text\n");
		return;
	}
	if (!example_layer)
		return;
	if (!strcmp (s, "0"))
	{
		if (KP_ScreenLayerStacked (example_layer))
			Com_Printf ("downstream: example_layer popped\n");
		KP_ScreenLayerPop (example_layer);
		return;
	}
	if (!strncmp (s, "system", 6))
		flags = KP_POINTER_SYSTEM;
	else if (!strncmp (s, "own", 3))
		flags = KP_POINTER_OWN;
	else if (!strncmp (s, "game", 4))
		flags = KP_LAYER_GAME;
	else
	{
		Com_Printf ("usage: example_layer system|own|game [over] | 0\n");
		return;
	}
	if (strstr (Cmd_Args (), "over"))		// "own over" is two arguments, "own_over" one
		flags |= KP_LAYER_OVER;
	if (!KP_ScreenLayerPush (example_layer, flags))
		return;
	memset (&example_seen, 0, sizeof (example_seen));
	Com_Printf ("downstream: example_layer pushed (%s)\n", Cmd_Args ());
}

// the key held down for the control below: the pair of commands the player binds to a key in Customize Controls
static void EXAMPLE_ZoomDown_f (void)
{
	Com_Printf ("downstream: example_zoom down\n");
}

static void EXAMPLE_ZoomUp_f (void)
{
	Com_Printf ("downstream: example_zoom up\n");
}

// a line in the Options menu for the layer and one in Customize Controls for the zoom key. The control comes after the
// commands it names, which are the module's own (the prefix example_). Neither registration is removed at Shutdown,
// which upstream does
static void EXAMPLE_AddMenuLines (void)
{
	const kpmenuentry_t	entry = { KPMENUENTRY_INIT, .label = "example layer", .layer = example_layer,
		.pointer = KP_POINTER_SYSTEM };
	const kpcontrol_t	control = { KPCONTROL_INIT, .label = "example zoom", .command = "+example_zoom" };

	Cmd_AddCommand ("+example_zoom", EXAMPLE_ZoomDown_f);
	Cmd_AddCommand ("-example_zoom", EXAMPLE_ZoomUp_f);
	KP_MenuEntryAdd (&entry);
	KP_ControlAdd (&control);
}
#endif

#ifdef KP_HAVE_FRAME_EVENTS
// does nothing: the test looks at the registration
static void EXAMPLE_SecondHudDrawing (void *user, const kpframe_t *frame)
{
}

static const kpframeevents_t	EXAMPLE_SecondFrameEvents = { KPFRAMEEVENTS_INIT,
	.HudDrawing = EXAMPLE_SecondHudDrawing };
#endif

#ifdef KP_HAVE_ASSET_SOURCES
static const char	EXAMPLE_SecondText[] = "example_origin\n";

// the same shape of image as the first module's, with other bytes
static const byte	EXAMPLE_SecondImage[] = { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1, 0, 32, 8,
	32, 48, 64, 255, 80, 96, 112, 255 };

// the asset of that name: its bytes and length; both are declared as a server's, which the text is to run as
static int EXAMPLE_SecondFind (const char *name, const void **data, int *length)
{
	if (!Q_stricmp ((char *)name, "example_second.cfg"))
	{
		*data = EXAMPLE_SecondText;
		*length = (int)sizeof(EXAMPLE_SecondText) - 1;
		return 1;
	}
	if (!Q_stricmp ((char *)name, "pics/example_second.tga"))
	{
		*data = EXAMPLE_SecondImage;
		*length = (int)sizeof(EXAMPLE_SecondImage);
		return 1;
	}
	return 0;
}

static int EXAMPLE_SecondAssetHas (void *user, const char *name, const kpassetread_t *read, int *length)
{
	const void	*data;

	return EXAMPLE_SecondFind (name, &data, length) ? KP_ORIGIN_SERVER : 0;
}

static int EXAMPLE_SecondAssetLoad (void *user, const char *name, const kpassetread_t *read, kpasset_t *asset)
{
	if (!EXAMPLE_SecondFind (name, &asset->data, &asset->length))
		return 0;
	asset->origin = KP_ORIGIN_SERVER;
	return 1;
}

static const kpassetsource_t	EXAMPLE_SecondAssetSource = { KPASSETSOURCE_INIT, .label = "example_second_mem",
	.Has = EXAMPLE_SecondAssetHas, .Load = EXAMPLE_SecondAssetLoad };

static void EXAMPLE_SecondAssetSourcesAssembling (void *user)
{
	Com_Printf ("downstream: example_second assetsources\n");
	KP_AssetSourceInsert (KP_AssetSourceCount (), &EXAMPLE_SecondAssetSource, NULL);
}

static const kpassetsources_t	EXAMPLE_SecondAssetSources = { KPASSETSOURCES_INIT,
	.AssetSourcesAssembling = EXAMPLE_SecondAssetSourcesAssembling };
#endif

static void EXAMPLE_SecondStartup (void)
{
	Com_Printf ("downstream: example_second startup\n");
#ifdef KP_HAVE_FRAME_EVENTS
	KP_FrameEventsAdd (&EXAMPLE_SecondFrameEvents, NULL);
#endif
#ifdef KP_HAVE_SCREEN_LAYERS
	example_layer = KP_ScreenLayerAdd (&EXAMPLE_SecondLayerCalls, NULL);
	Cmd_AddCommand ("example_layer", EXAMPLE_Layer_f);
	EXAMPLE_AddMenuLines ();
#endif
#ifdef KP_HAVE_ASSET_SOURCES
	KP_AssetSourcesAdd (&EXAMPLE_SecondAssetSources, NULL);
#endif
}

static void EXAMPLE_SecondShutdown (void)
{
	Com_Printf ("downstream: example_second shutdown\n");
#ifdef KP_HAVE_SCREEN_LAYERS
	Cmd_RemoveCommand ("example_layer");
	Cmd_RemoveCommand ("+example_zoom");
	Cmd_RemoveCommand ("-example_zoom");
#endif
}

static void EXAMPLE_SecondGameFolderChanged (void)
{
	Com_Printf ("downstream: example_second gamefolder\n");
}

// beyond the size the module claims: a call made for it is a failure of the member test (KP_HAS)
static void EXAMPLE_SecondAssetSourcesChanged (void)
{
	Com_Printf ("downstream: example_second sourceschanged\n");
}

const kpmodule_t	EXAMPLE_SecondEngineModule = {
	// KPMODULE_INIT is the size of this header's kpmodule_t; a module built before AssetSourcesChanged was added has the
	// size that ends at MapRegistering
	.size = (int)offsetof (kpmodule_t, AssetSourcesChanged),
	.Startup = EXAMPLE_SecondStartup,
	.Shutdown = EXAMPLE_SecondShutdown,
	.GameFolderChanged = EXAMPLE_SecondGameFolderChanged,
	.AssetSourcesChanged = EXAMPLE_SecondAssetSourcesChanged,
};
