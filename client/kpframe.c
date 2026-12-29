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

#define KPLOG_AREA	LA_CLIENT		// this file's prints are in this log area (qcommon.h, kplog.h)

#define MAX_REGISTRANTS		16	// modules'
#define MAX_UPSTREAM		4	// upstream's own, apart from the modules' so that a full table of modules cannot refuse them

typedef struct
{
	int		handle;			// 0: removed
	int		module;			// the module whose call registered it (KP_ModuleCalling), -1 for none
	void	(*call[KP_NUMFRAMEEVENTS]) (void *, const kpframe_t *);
	void	*user;
} registrant_t;

// a table of registrants; upstream's own are called first at each event, then the modules'
typedef struct
{
	registrant_t	*reg;
	int				max;
	int				num;
	int				live[KP_NUMFRAMEEVENTS];	// the registrants with a call for the event that are not removed
} regtable_t;

static registrant_t	upstream_regs[MAX_UPSTREAM], module_regs[MAX_REGISTRANTS];
static regtable_t	tables[2] = { { upstream_regs, MAX_UPSTREAM }, { module_regs, MAX_REGISTRANTS } };
static int			last_handle;	// handles are never reused, in either table
static int			running;		// the event being called + 1, 0 when none
static int			calling;		// the handle of the registrant being called, 0 when none
static int			calling_upstream;	// it is upstream's
static int			detach_added;	// KP_ModulesAddDetach has been called

// removes a registrant: not called again, and no longer counted
static void Drop (regtable_t *t, registrant_t *r)
{
	int		event;

	for (event = 0; event < KP_NUMFRAMEEVENTS; event++)
	{
		if (r->call[event])
			t->live[event]--;
	}
	r->handle = 0;
}

// drops the removed entries (already out of the counts), keeping the order
static void Compact (regtable_t *t)
{
	int		i, n;

	for (i = n = 0; i < t->num; i++)
	{
		if (t->reg[i].handle)
			t->reg[n++] = t->reg[i];
	}
	t->num = n;
}

// the member's value when the registration's size reaches it, else NULL
#define CALL_OF(events, m)	((events)->size >= (int)KP_MEMBER_END (kpframeevents_t, m) ? (events)->m : NULL)

// a module's Shutdown has ended: its registrants are removed (KP_ModulesAddDetach)
static void RemoveModule (int module)
{
	int		i, n = 0;

	for (i = 0; i < tables[1].num; i++)
	{
		if (tables[1].reg[i].handle && tables[1].reg[i].module == module)
		{
			Drop (&tables[1], &tables[1].reg[i]);
			n++;
		}
	}
	if (n > 0)
		Com_DPrintf ("frame events: %d registrations of module %d removed\n", n, module);
}

static int Add (regtable_t *t, const kpframeevents_t *events, void *user)
{
	registrant_t	*r;
	void	(*hud) (void *, const kpframe_t *);
	int		side, ev;

	if (!events)
	{
		Com_Printf ("frame events: a registration of no events is refused\n");
		return 0;
	}
	if (events->size < (int)KP_MEMBER_END (kpframeevents_t, SceneAssembling) || events->size > (int)sizeof (*events))
	{
		Com_Printf ("frame events: a registration of size %i is refused (%i to %i)\n", events->size,
			(int)KP_MEMBER_END (kpframeevents_t, SceneAssembling), (int)sizeof (*events));
		return 0;
	}
	hud = CALL_OF (events, HudDrawing);
	side = events->size >= (int)KP_MEMBER_END (kpframeevents_t, hudside) ? events->hudside : KP_HUD_BEFORESTATUS;
	if (hud && side != KP_HUD_BEFORESTATUS && side != KP_HUD_AFTERSTATUS)
	{
		Com_Printf ("frame events: hudside %i is refused (0 before the status display, 1 after it)\n", side);
		return 0;
	}
	// an event in progress counts on the indexes staying put
	if (!running)
		Compact (t);
	if (t->num == t->max)
	{
		Com_Printf ("frame events: the table holds %i registrants, one more is not added\n", t->max);
		return 0;
	}
	if (!detach_added)
	{
		KP_ModulesAddDetach (RemoveModule);
		detach_added = 1;
	}
	r = &t->reg[t->num++];
	r->call[KP_SCENEASSEMBLING] = CALL_OF (events, SceneAssembling);
	r->call[KP_SCENEASSEMBLED] = CALL_OF (events, SceneAssembled);
	r->call[KP_HUDDRAWING_BEFORESTATUS] = side == KP_HUD_BEFORESTATUS ? hud : NULL;
	r->call[KP_HUDDRAWING_AFTERSTATUS] = side == KP_HUD_AFTERSTATUS ? hud : NULL;
	r->call[KP_FRAMEDRAWN] = CALL_OF (events, FrameDrawn);
	r->user = user;
	r->module = t == &tables[1] ? KP_ModuleCalling () : -1;	// upstream's own belong to no module
	r->handle = ++last_handle;
	for (ev = 0; ev < KP_NUMFRAMEEVENTS; ev++)
	{
		if (r->call[ev])
			t->live[ev]++;
	}
	return r->handle;
}

int KP_FrameEventsAdd (const kpframeevents_t *events, void *user)
{
	return Add (&tables[1], events, user);
}

int KP_FrameEventsAddUpstream (const kpframeevents_t *events, void *user)
{
	if (KP_ModuleCalling () >= 0)
	{
		Com_Printf ("frame events: upstream's registration is refused inside a module's call\n");
		return 0;
	}
	return Add (&tables[0], events, user);
}

void KP_FrameEventsRemove (int handle)
{
	int		i;

	// the modules' table only: upstream's registrants are not removed
	if (handle <= 0)
		return;
	for (i = 0; i < tables[1].num; i++)
	{
		if (tables[1].reg[i].handle == handle)
		{
			Drop (&tables[1], &tables[1].reg[i]);
			return;
		}
	}
}

void KP_FrameEventsFire (kpframeevent_t event, const kpframe_t *frame, void (*after_call) (void))
{
	int		i, t, n[2], outer, outer_calling, outer_upstream;

	if (!KP_FrameEventsHas (event))
		return;
	// a registrant added meanwhile is first called at the next event
	n[0] = tables[0].num;
	n[1] = tables[1].num;
	outer = running;	// an event fired from inside a registrant returns to the one that called it
	outer_calling = calling;
	outer_upstream = calling_upstream;
	running = event + 1;
	for (t = 0; t < 2; t++)
	{
		const registrant_t	*reg = tables[t].reg;

		for (i = 0; i < n[t]; i++)
		{
			if (reg[i].handle && reg[i].call[event])
			{
				calling = reg[i].handle;
				calling_upstream = t == 0;
				reg[i].call[event] (reg[i].user, frame);
				calling = outer_calling;
				calling_upstream = outer_upstream;
				if (after_call)
					after_call ();
			}
		}
	}
	running = outer;
}

int KP_FrameEventsHas (kpframeevent_t event)
{
	return tables[0].live[event] + tables[1].live[event] > 0;
}

int KP_FrameEventsModulesInScene (void)
{
	return tables[1].live[KP_SCENEASSEMBLING] + tables[1].live[KP_SCENEASSEMBLED] > 0;
}

int KP_FrameEventsCalling (int *upstream)
{
	*upstream = calling_upstream;
	return calling;
}

int KP_FrameEventsInScene (void)
{
	return running == KP_SCENEASSEMBLING + 1 || running == KP_SCENEASSEMBLED + 1;
}

void KP_FrameEventsReset (void)
{
	running = 0;
	calling = 0;
	calling_upstream = 0;
}
