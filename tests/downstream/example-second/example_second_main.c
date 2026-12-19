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
 * tests of the order between modules. It leaves out RendererLoaded and MapRegistering (a member may be NULL). It
 * registers a frame event and a screen layer and removes neither at Shutdown, which upstream does.
 */
#include "qcommon/qcommon.h"
#include "qcommon/kpmodule.h"
#include "client/client.h"	// every point the engine offers, with its KP_HAVE_ macro (KP-RFC 0001 section 4.4)

#ifdef KP_HAVE_FRAME_EVENTS
// does nothing: the test looks at the registration
static void EXAMPLE_SecondHudDrawing (void *user, const kpframe_t *frame)
{
}

static const kpframeevents_t	EXAMPLE_SecondFrameEvents = { KPFRAMEEVENTS_INIT, .HudDrawing = EXAMPLE_SecondHudDrawing };
#endif

#ifdef KP_HAVE_SCREEN_LAYERS
// does nothing: the test looks at the registration
static void EXAMPLE_SecondLayerDrawing (void *user, const kpscreen_t *screen)
{
}

static const kpscreenlayer_t	EXAMPLE_SecondLayerCalls = { KPSCREENLAYER_INIT,
	.LayerDrawing = EXAMPLE_SecondLayerDrawing };
#endif

static void EXAMPLE_SecondStartup (void)
{
	Com_Printf ("downstream: example_second startup\n");
#ifdef KP_HAVE_FRAME_EVENTS
	KP_FrameEventsAdd (&EXAMPLE_SecondFrameEvents, NULL);
#endif
#ifdef KP_HAVE_SCREEN_LAYERS
	KP_ScreenLayerAdd (&EXAMPLE_SecondLayerCalls, NULL);
#endif
}

static void EXAMPLE_SecondShutdown (void)
{
	Com_Printf ("downstream: example_second shutdown\n");
}

static void EXAMPLE_SecondGameFolderChanged (void)
{
	Com_Printf ("downstream: example_second gamefolder\n");
}

const kpmodule_t	EXAMPLE_SecondEngineModule = {
	KPMODULE_INIT,
	.Startup = EXAMPLE_SecondStartup,
	.Shutdown = EXAMPLE_SecondShutdown,
	.GameFolderChanged = EXAMPLE_SecondGameFolderChanged,
};
