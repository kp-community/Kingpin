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
	int		begin, end, frameend;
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
static int	open_eye = -1;			// the eye whose SceneBegin has no SceneEnd yet
static int	scene_framecount = -1;	// the framecount of the last scene event
static int	scenes_this_frame;		// scenes begun since the last FrameEnd
static int	last_frameend = -1;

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

static void SceneBegin_B (void *user, const kpframe_t *frame)
{
	(void)user;
	CheckOrder (KP_SCENEBEGIN);
	count_b.begin++;
	Note (frame);
	if (frame->eye)
		eyes_seen++;
	if (open_eye >= 0)
		Fail ("SceneBegin inside a scene");
	open_eye = frame->eye;
	scene_framecount = frame->framecount;
	scenes_this_frame++;
}

static void SceneEnd_B (void *user, const kpframe_t *frame)
{
	(void)user;
	CheckOrder (KP_SCENEEND);
	count_b.end++;
	Note (frame);
	if (open_eye != frame->eye)
		Fail ("SceneEnd without its SceneBegin");
	if (frame->framecount != scene_framecount)
		Fail ("framecount changed within a scene");
	open_eye = -1;
}

static void FrameEnd_B (void *user, const kpframe_t *frame)
{
	(void)user;
	CheckOrder (KP_FRAMEEND);
	count_b.frameend++;
	Note (frame);
	if (open_eye >= 0)
		Fail ("FrameEnd inside a scene");
	if (scenes_this_frame && frame->framecount != scene_framecount)
		Fail ("framecount of FrameEnd differs from its scene's");
	if (frame->framecount <= last_frameend)
		Fail ("framecount did not go up");
	last_frameend = frame->framecount;
	scenes_this_frame = 0;
}

static void SceneBegin_A (void *user, const kpframe_t *frame)
{
	(void)user; (void)frame;
	a_called[KP_SCENEBEGIN] = 1;
	count_a.begin++;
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

static void SceneEnd_A (void *user, const kpframe_t *frame)
{
	(void)user;
	a_called[KP_SCENEEND] = 1;
	count_a.end++;
	if (box_epoch != frame->epoch)
	{
		box_model = re.RegisterModel (BOX_MODEL);
		box_epoch = frame->epoch;
	}
	AddBox (frame);
}

static void FrameEnd_A (void *user, const kpframe_t *frame)
{
	(void)user; (void)frame;
	a_called[KP_FRAMEEND] = 1;
	count_a.frameend++;
}

static const kpframeevents_t	events_a = { SceneBegin_A, SceneEnd_A, FrameEnd_A };
static const kpframeevents_t	events_b = { SceneBegin_B, SceneEnd_B, FrameEnd_B };

static void Reset (void)
{
	memset (&count_a, 0, sizeof(count_a));
	memset (&count_b, 0, sizeof(count_b));
	memset (a_called, 0, sizeof(a_called));
	flags_seen = eyes_seen = 0;
	order_bad = added = refused = outside = 0;
}

static void Observers_On (void)
{
	KP_FrameEventsRemove (handle_a);
	KP_FrameEventsRemove (handle_b);
	Reset ();
	broken = 0;
	open_eye = last_frameend = scene_framecount = -1;
	scenes_this_frame = 0;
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
	if (handle_a && (count_a.begin != count_b.begin || count_a.end != count_b.end || count_a.frameend != count_b.frameend))
		Fail ("A and B were called a different number of times");
	Com_Printf ("host_frameevents begin %d end %d frameend %d flags %d epoch %d eyes %d order %s added %d refused %d outside %d\n",
		count_b.begin, count_b.end, count_b.frameend, flags_seen, epoch_seen, eyes_seen,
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
