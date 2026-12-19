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
// the client's frame events (client/kpframe.h) as the scenes see them: host_frameevents registers two observers, A and
// B, that count the events and check their order, and prints what they saw since the last print. A registers its
// HudDrawing after the status display and B before it, so that the scene events show registration order (A first) and
// HudDrawing the side (B first). Nothing registers until the command says so, so the other scenes run as they did.
#include "../../client/client.h"
#include "host.h"

#define BOX_MODEL	"models/gen/box.md2"

// what an observer counts
typedef struct
{
	int		assembling, assembled, hud;
} counts_t;

static int			handle_a, handle_b;
static counts_t		count_a, count_b;
static int			flags_seen, epoch_seen, eyes_seen;
static int			order_bad, added, refused, outside;
static int			drawing;			// each observer draws one fill in HudDrawing
static int			b_hud;				// B has been called in HudDrawing since A last was
static int			screen_w, screen_h, hud_w, hud_h;	// from B's last HudDrawing
static float		hud_scale;
static int			a_called[KP_NUMFRAMEEVENTS];	// A has been called in the event's present round

// the model A adds, and the epoch it was registered in
static struct model_s	*box_model;
static int				box_epoch = -1;

// the checks of B, which stays registered; the first break is printed and the checks stop
static int	broken;
static int	open_eye = -1;			// the eye whose SceneAssembling has no SceneAssembled yet
static int	scene_framecount = -1;	// the framecount of the last scene event
static int	scene_eye = -1;			// the eye of the last scene, until a HudDrawing has seen it
static int	scene_epoch = -1;		// the epoch of the last scene

static void Fail (const char *what)
{
	if (!broken)
		Com_Printf ("host_frameevents error %s\n", what);
	broken = 1;
}

static void Note (const kpframe_t *frame)
{
	flags_seen |= frame->flags;
	epoch_seen = frame->epoch;
	if (frame->frame_ms < 0)
		Fail ("frame_ms below 0");
}

// B must be called after A in every event while A is registered
static void CheckOrder (kpframeevent_t event)
{
	if (handle_a && !a_called[event])
		order_bad = 1;
	a_called[event] = 0;
}

static void SceneAssembling_B (void *user, const kpframe_t *frame)
{
	CheckOrder (KP_SCENEASSEMBLING);
	count_b.assembling++;
	Note (frame);
	if (open_eye >= 0)
		Fail ("SceneAssembling inside a scene");
	open_eye = frame->eye;
	scene_framecount = frame->framecount;
}

static void SceneAssembled_B (void *user, const kpframe_t *frame)
{
	CheckOrder (KP_SCENEASSEMBLED);
	count_b.assembled++;
	Note (frame);
	if (open_eye != frame->eye)
		Fail ("SceneAssembled without its SceneAssembling");
	if (frame->framecount != scene_framecount)
		Fail ("framecount changed within a scene");
	open_eye = -1;
	scene_eye = frame->eye;
	scene_epoch = frame->epoch;
}

static void HudDrawing_B (void *user, const kpframe_t *frame)
{
	entity_t	ent;

	count_b.hud++;
	Note (frame);
	if (frame->eye)
		eyes_seen++;
	if (open_eye >= 0)
		Fail ("HudDrawing inside a scene");
	if (scene_eye >= 0 && scene_eye != frame->eye)
		Fail ("HudDrawing's eye is not that of the scene");
	scene_eye = -1;
	if (scene_epoch != frame->epoch)
		Fail ("HudDrawing before any scene of its epoch");
	if (frame->hud_width <= 0 || frame->hud_height <= 0 || frame->hud_scale < 1)
		Fail ("HudDrawing's HUD size is not set");
	screen_w = frame->screen_width;
	screen_h = frame->screen_height;
	hud_w = frame->hud_width;
	hud_h = frame->hud_height;
	hud_scale = frame->hud_scale;
	b_hud = 1;
	memset (&ent, 0, sizeof(ent));
	if (KP_SceneAddEntity (&ent))
		outside++;
	if (drawing)
		re.DrawFill (0, 0, 8, 8, 1);
}

static void HudDrawing_A (void *user, const kpframe_t *frame)
{
	// after the status display, so after B, which draws before it
	if (!b_hud)
		order_bad = 1;
	b_hud = 0;
	count_a.hud++;
	if (drawing)
		re.DrawFill (8, 0, 8, 8, 2);
}

static void SceneAssembling_A (void *user, const kpframe_t *frame)
{
	a_called[KP_SCENEASSEMBLING] = 1;
	count_a.assembling++;
}

// a box 64 units in front of the view
static void AddBox (const kpframe_t *frame)
{
	entity_t	ent;
	int			i;

	memset (&ent, 0, sizeof(ent));
	ent.model = box_model;
	ent.scale = 1;
	ent.alpha = 1;
	for (i = 0; i < 3; i++)
		ent.origin[i] = ent.oldorigin[i] = frame->vieworg[i] + 64 * frame->forward[i];
	if (KP_SceneAddEntity (&ent))
		added++;
	else
		refused++;
}

static void SceneAssembled_A (void *user, const kpframe_t *frame)
{
	a_called[KP_SCENEASSEMBLED] = 1;
	count_a.assembled++;
	if (box_epoch != frame->epoch)
	{
		box_model = re.RegisterModel (BOX_MODEL);
		box_epoch = frame->epoch;
	}
	AddBox (frame);
}

static const kpframeevents_t	events_a = { KPFRAMEEVENTS_INIT, .SceneAssembling = SceneAssembling_A, .SceneAssembled = SceneAssembled_A,
	.HudDrawing = HudDrawing_A, .hudside = KP_HUD_AFTERSTATUS };
static const kpframeevents_t	events_b = { KPFRAMEEVENTS_INIT, .SceneAssembling = SceneAssembling_B, .SceneAssembled = SceneAssembled_B,
	.HudDrawing = HudDrawing_B, .hudside = KP_HUD_BEFORESTATUS };

static void Reset (void)
{
	memset (&count_a, 0, sizeof(count_a));
	memset (&count_b, 0, sizeof(count_b));
	memset (a_called, 0, sizeof(a_called));
	flags_seen = eyes_seen = 0;
	epoch_seen = -1;		// -1 for an interval with no event
	order_bad = added = refused = outside = 0;
	b_hud = 0;
	screen_w = screen_h = hud_w = hud_h = 0;
	hud_scale = 0;
}

static void Observers_On (void)
{
	KP_FrameEventsRemove (handle_a);
	KP_FrameEventsRemove (handle_b);
	Reset ();
	broken = 0;
	open_eye = scene_framecount = scene_eye = scene_epoch = -1;
	box_model = re.RegisterModel (BOX_MODEL);
	box_epoch = cls.epoch;
	handle_a = KP_FrameEventsAdd (&events_a, NULL);
	handle_b = KP_FrameEventsAdd (&events_b, NULL);
}

static void Observers_Off (void)
{
	KP_FrameEventsRemove (handle_a);
	handle_a = 0;
}

// the summary of the interval since the last print: B's counts, and A's when A is on, which must agree
static void Summary (void)
{
	if (handle_a && (count_a.assembling != count_b.assembling || count_a.assembled != count_b.assembled
		|| count_a.hud != count_b.hud))
		Fail ("A and B were called a different number of times");
	Com_Printf ("host_frameevents assembling %d assembled %d hud %d flags %d epoch %d eyes %d order %s added %d refused %d "
		"outside %d screen %dx%d hud %dx%d scale %g\n",
		count_b.assembling, count_b.assembled, count_b.hud, flags_seen, epoch_seen, eyes_seen,
		order_bad ? "bad" : "ab", added, refused, outside, screen_w, screen_h, hud_w, hud_h, hud_scale);
	Reset ();
}

// host_frameevents [on|draw|off]: on registers the observers, draw does too and has each draw a fill in HudDrawing, off
// removes A, none prints the interval's summary. Every form
// also tries to add an entity from outside the events, which must be refused.
static void Host_FrameEvents_f (void)
{
	const char	*what = Cmd_Argc () > 1 ? Cmd_Argv (1) : "";
	entity_t	ent;

	memset (&ent, 0, sizeof(ent));
	if (!strcmp (what, "on") || !strcmp (what, "draw"))
	{
		Observers_On ();
		drawing = *what == 'd';
	}
	else if (!strcmp (what, "off"))
		Observers_Off ();
	else if (*what)
	{
		Com_Printf ("usage: host_frameevents [on|draw|off]\n");
		return;
	}
	if (KP_SceneAddEntity (&ent))
		outside++;
	if (!*what)
		Summary ();
}

void Host_FrameEventsInit (void)
{
	Cmd_AddCommand ("host_frameevents", Host_FrameEvents_f);
}
