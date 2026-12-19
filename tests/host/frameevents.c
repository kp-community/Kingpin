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
// B, that count the events and check their order, and prints what they saw since the last print. Nothing registers
// until the command says so, so the other scenes run as they did.
#include "../../client/client.h"
#include "host.h"

#define BOX_MODEL	"models/gen/box.md2"

// what an observer counts
typedef struct
{
	int		assembling, assembled;
} counts_t;

static int			handle_a, handle_b;
static counts_t		count_a, count_b;
static int			flags_seen, epoch_seen, eyes_seen;
static int			order_bad, added, refused, outside;
static int			a_called[KP_NUMFRAMEEVENTS];	// A has been called in the event's present round

// the model A adds, and the epoch it was registered in
static struct model_s	*box_model;
static int				box_epoch = -1;

// the checks of B, which stays registered; the first break is printed and the checks stop
static int	broken;
static int	open_eye = -1;			// the eye whose SceneAssembling has no SceneAssembled yet
static int	scene_framecount = -1;	// the framecount of the last scene event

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
	if (frame->eye)
		eyes_seen++;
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

static const kpframeevents_t	events_a = { KPFRAMEEVENTS_INIT, .SceneAssembling = SceneAssembling_A, .SceneAssembled = SceneAssembled_A };
static const kpframeevents_t	events_b = { KPFRAMEEVENTS_INIT, .SceneAssembling = SceneAssembling_B, .SceneAssembled = SceneAssembled_B };

static void Reset (void)
{
	memset (&count_a, 0, sizeof(count_a));
	memset (&count_b, 0, sizeof(count_b));
	memset (a_called, 0, sizeof(a_called));
	flags_seen = eyes_seen = 0;
	epoch_seen = -1;		// -1 for an interval with no event
	order_bad = added = refused = outside = 0;
}

static void Observers_On (void)
{
	KP_FrameEventsRemove (handle_a);
	KP_FrameEventsRemove (handle_b);
	Reset ();
	broken = 0;
	open_eye = scene_framecount = -1;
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
	if (handle_a && (count_a.assembling != count_b.assembling || count_a.assembled != count_b.assembled))
		Fail ("A and B were called a different number of times");
	Com_Printf ("host_frameevents assembling %d assembled %d flags %d epoch %d eyes %d order %s added %d refused %d outside %d\n",
		count_b.assembling, count_b.assembled, flags_seen, epoch_seen, eyes_seen,
		order_bad ? "bad" : "ab", added, refused, outside);
	Reset ();
}

// host_frameevents [on|off]: on registers the observers, off removes A, none prints the interval's summary. Every form
// also tries to add an entity from outside the events, which must be refused.
static void Host_FrameEvents_f (void)
{
	const char	*what = Cmd_Argc () > 1 ? Cmd_Argv (1) : "";
	entity_t	ent;

	memset (&ent, 0, sizeof(ent));
	if (!strcmp (what, "on"))
		Observers_On ();
	else if (!strcmp (what, "off"))
		Observers_Off ();
	else if (*what)
	{
		Com_Printf ("usage: host_frameevents [on|off]\n");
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
