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
// sv_kpnphud.c: each KPNP client's HUD set (game/kp_hud.h), and the sending of its changes as events.
//
// A set is for one connection and one level. The first call that finds a set made for another connection or level
// empties it, so a new client or level starts with no elements. Changes go out once a frame, within half the client's
// rate (sv_maxrate caps it), so the reliable stream is never filled ahead of the game's own messages. Nothing here
// marks a client overflowed or drops it.

#include "sv_kpnp.h"

// each client's budget is the bytes its next HUD changes may take. The most it holds at once: half the least window a
// client may state (KP-RFC 0003 4.5)
#define	SVKH_BURST			2048
#define	SVKH_RECORD_BYTES	64		// what a record takes of the budget besides its text

typedef struct
{
	hudset_t	set;
	uint32_t	conn;		// the connection the set is for
	uint64_t	serial;		// the level the set is for
	int64_t		budget;		// the bytes the next changes may take; below 0 when the last took more than was left
	qboolean	stopped;	// libkpnp refused a change: nothing more is sent this level
} svkhud_t;

static svkhud_t	svkh[MAX_CLIENTS];

// the client's set, emptied first when it was made for another connection or level
static svkhud_t *SVKH_Current (int client, const client_t *cl)
{
	svkhud_t	*h = &svkh[client];

	if (h->conn != cl->kpnp.id || h->serial != cl->kpnp.level.serial)
	{
		HUD_Free (&h->set);
		HUD_Init (&h->set, &cl->kpnp.hudroom, true);
		h->conn = cl->kpnp.id;
		h->serial = cl->kpnp.level.serial;
		h->budget = 0;
		h->stopped = false;
	}
	return h;
}

// whether a client's offer can draw anything: a kind game/kp_hud.h defines, and source NUMBER, which every slot record
// carries
static qboolean SVKH_Draws (const hudroom_t *room)
{
	return (room->kinds & HUD_ALL_KINDS) && (room->sources & (1u << KP_HUD_SOURCE_NUMBER));
}

hudset_t *SV_ClientHudSet (int client, int *status)
{
	client_t	*cl;

	*status = KP_HUD_BAD_CLIENT;
	if (client < 0 || client >= maxclients->value || svs.clients[client].state < cs_connected)
		return NULL;
	cl = &svs.clients[client];
	*status = KP_HUD_NOT_SHOWN;
	if (!cl->kpnp.id || !cl->kpnp.level.hud || !SVKH_Draws (&cl->kpnp.hudroom))
		return NULL;
	*status = KP_HUD_OK;
	return &SVKH_Current (client, cl)->set;
}

// sends change c as a reliable event of this frame; *cost is what it takes of the budget
static kpnp_result SVKH_Send (kpnp_server *svk, const client_t *cl, const hudset_t *set, const hudchange_t *c,
	int64_t *cost)
{
	static const kp_hud_element_t	removed = {0};	// kind 0
	msgk_hudcontent_t				content;
	msgk_hudelem_t					elem;
	kpnp_event_out					ev;
	const hudelem_t					*el = HUD_Find (set, c->id);

	memset (&ev, 0, sizeof(ev));
	ev.size = sizeof(ev);
	ev.tick = kpnp_tick_of ((uint64_t)sv.framenum);
	ev.reliable = true;
	*cost = SVKH_RECORD_BYTES;
	if (c->what == HUD_SEND_SLOT)
	{
		MSG_KpnpHudContentRow (&content, c->id, c->slot, &el->slots[c->slot]);
		*cost += el->slots[c->slot].len;
		ev.cls = kpnp_class_id_of (MSGK_HUD_CONTENT);
		ev.row = &content;
	}
	else
	{
		MSG_KpnpHudElementRow (&elem, c->id, c->what == HUD_SEND_REMOVE ? &removed : &el->e);
		ev.cls = kpnp_class_id_of (MSGK_HUD_ELEMENT);
		ev.row = &elem;
	}
	return kpnp_server_send_event (svk, kpnp_conn_id_of (cl->kpnp.id), &ev);
}

// sends the client's changes in the set's order while the budget lasts. A change libkpnp cannot take now waits for the
// next frame; any other refusal stops the client's elements for this level, and the rest are counted as unsent
void SV_KpnpHudFlush (kpnp_server *svk, client_t *cl)
{
	svkhud_t		*h;
	hudchange_t		c;
	const uint64_t	rate = SV_KpnpRate (cl);
	int64_t			share, cap, cost;
	kpnp_result		r;

	if (!SVKH_Draws (&cl->kpnp.hudroom))
		return;
	h = SVKH_Current ((int)(cl - svs.clients), cl);
	share = rate / 2 < INT32_MAX ? (int64_t)(rate / 2) : INT32_MAX;
	cap = share < SVKH_BURST ? share : SVKH_BURST;
	h->budget += share * svs.frame_msec / 1000;
	if (h->budget > cap)
		h->budget = cap;
	while (HUD_NextChange (&h->set, &c))
	{
		if (!h->stopped)
		{
			if (h->budget <= 0)
				return;
			r = SVKH_Send (svk, cl, &h->set, &c, &cost);
			if (r == KPNP_E_BUFFER || r == KPNP_E_NOMEM || r == KPNP_E_STATE)
				return;
			if (r == KPNP_OK)
			{
				HUD_ChangeSent (&h->set, &c);
				h->budget -= cost;
				cl->kpnp.counts.hud_records++;
				continue;
			}
			h->stopped = true;
			Com_Printf ("KPNP: %s's HUD elements stop for this level (%s)\n", cl->name, kpnp_result_name (r));
		}
		HUD_ChangeSent (&h->set, &c);
		cl->kpnp.counts.hud_unsent++;
	}
}

void SV_KpnpHudShutdown (void)
{
	int		i;

	for (i = 0; i < MAX_CLIENTS; i++)
		HUD_Free (&svkh[i].set);
	memset (svkh, 0, sizeof(svkh));
}
