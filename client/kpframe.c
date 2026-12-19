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
// the client's frame events: a fixed table of registrants and the calls to them (kpframe.h)
#include "../qcommon/qcommon.h"
#include "kpframe.h"

#define MAX_REGISTRANTS		16

typedef struct
{
	int		handle;			// 0: removed
	void	(*call[KP_NUMFRAMEEVENTS]) (void *, const kpframe_t *);
	void	*user;
} registrant_t;

static registrant_t	regs[MAX_REGISTRANTS];
static int			num_regs;
static int			last_handle;	// handles are never reused
static int			running;		// the event being called + 1, 0 when none

// drops the removed entries, keeping the order
static void Compact (void)
{
	int		i, n;

	for (i = n = 0; i < num_regs; i++)
	{
		if (regs[i].handle)
			regs[n++] = regs[i];
	}
	num_regs = n;
}

int KP_FrameEventsAdd (const kpframeevents_t *events, void *user)
{
	registrant_t	*r;

	// an event in progress counts on the indexes staying put
	if (!running)
		Compact ();
	if (num_regs == MAX_REGISTRANTS)
	{
		Com_Printf ("frame events: the table holds %i registrants, one more is not added\n", MAX_REGISTRANTS);
		return 0;
	}
	r = &regs[num_regs++];
	r->call[KP_SCENEBEGIN] = events->SceneBegin;
	r->call[KP_SCENEEND] = events->SceneEnd;
	r->call[KP_FRAMEEND] = events->FrameEnd;
	r->user = user;
	r->handle = ++last_handle;
	return r->handle;
}

void KP_FrameEventsRemove (int handle)
{
	int		i;

	if (handle <= 0)
		return;
	for (i = 0; i < num_regs; i++)
	{
		if (regs[i].handle == handle)
		{
			regs[i].handle = 0;
			return;
		}
	}
}

void KP_FrameEventsFire (kpframeevent_t event, const kpframe_t *frame)
{
	int		i, n, outer;

	n = num_regs;		// a registrant added meanwhile is first called at the next event
	outer = running;	// an event fired from inside a registrant returns to the one that called it
	running = event + 1;
	for (i = 0; i < n; i++)
	{
		if (regs[i].handle && regs[i].call[event])
			regs[i].call[event] (regs[i].user, frame);
	}
	running = outer;
}

int KP_FrameEventsInScene (void)
{
	return running == KP_SCENEBEGIN + 1 || running == KP_SCENEEND + 1;
}

void KP_FrameEventsReset (void)
{
	running = 0;
}
