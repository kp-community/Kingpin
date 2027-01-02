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
// cl_hudstat.c: the level's stat bindings on the client, and the stats they give in each frame (cl_hudstat.h)

#include "client.h"
#include "../qcommon/hudstat.h"
#include "../qcommon/movelevel.h"

// sets binding index from its wire value (cl_hudstat.h)
void CL_HudStatSet (clhudstat_t *h, int index, const char *value, size_t length, int images)
{
	int		i;

	if (index < 0 || index >= KP_HUD_BINDINGS)
		return;
	for (i = 0; i < MAX_STATS; i++)
		if (h->stats[i].on && h->stats[i].binding == index)
			h->stats[i].on = false;

	memset (&h->bindings[index], 0, sizeof(h->bindings[index]));
	if (length && !HudStat_Parse (value, length, images, &h->bindings[index]))
		Com_PrintfOnce (LO_CLIENT_LEVEL, "cl.hudstat", 0, "KPNP: entry %d of %s is not used (this client cannot "
			"read it): its stat shows the server's value\n", index, MSGK_HUD_BINDING_NAME);

	if (h->bindings[index].size && index >= h->count)
		h->count = index + 1;
	while (h->count > 0 && !h->bindings[h->count - 1].size)
		h->count--;
}

// reads b's source where the prediction ended into *x; false when it cannot be read there (a value out of range, or a
// record of another movement type)
static qboolean CL_HudStatNumber (const kp_hud_binding_t *b, const prediction_t *p, int floats, int ints, float *x)
{
	if (b->source == KP_HUD_BIND_SOURCE_SPEED)
		return HudStat_Speed (p->end.velocity, b->index, x);
	if (!Movelevel_ClientRuns (true, b->mode) || p->end.state.mode != b->mode)
		return false;
	return HudStat_RecordNumber (b, p->end.state.words, floats, ints, x);
}

_Static_assert (KP_HUD_STATS == MAX_STATS,
	"a binding's stat is below KP_HUD_STATS and indexes the stats array");

// works out each bound stat from where the prediction run ended. The bindings are read in number order, so the
// lowest one of a stat and movement type takes the stat
void CL_HudStatFrame (clhudstat_t *h, const prediction_t *p, qboolean predicted)
{
	qboolean	taken[MAX_STATS];
	int			last_binding[MAX_STATS];
	int			floats, ints, i, stat, last_level, value, level;
	float		x;

	for (i = 0; i < MAX_STATS; i++)
	{
		last_binding[i] = h->stats[i].on ? h->stats[i].binding : -1;
		h->stats[i].on = false;
	}
	if (!predicted)
		return;
	memset (taken, 0, sizeof(taken));
	Movelevel_ClientStateWords (&floats, &ints);
	for (i = 0; i < h->count; i++)
	{
		const kp_hud_binding_t	*b = &h->bindings[i];

		stat = b->stat;
		if (!b->size || b->mode != p->end.pm_type || taken[stat])
			continue;
		taken[stat] = true;
		if (!CL_HudStatNumber (b, p, floats, ints, &x))
			continue;
		last_level = last_binding[stat] == i ? h->stats[stat].level : -1;
		if (!HudStat_Value (b, x, last_level, &value, &level))
			continue;
		h->stats[stat].on = true;
		h->stats[stat].binding = i;
		h->stats[stat].value = value;
		h->stats[stat].level = level;
	}
}

// stat's bound value in this frame, else the server's
int CL_HudStat (const clhudstat_t *h, int stat, int server_value)
{
	if (stat >= 0 && stat < MAX_STATS && h->stats[stat].on)
		return h->stats[stat].value;
	return server_value;
}
