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
 * sv_lagcore.c: the box history, the shot clock and the acknowledged frame's window of lag compensation. See sv_lagcore.h.
 */
#include <limits.h>
#include <string.h>
#include "../game/q_shared.h"
#include "sv_lagcore.h"

static int SV_LagNext (int i)
{
	return (i + 1) % LAG_HISTORY;
}

static int SV_LagPrev (int i)
{
	return (i + LAG_HISTORY - 1) % LAG_HISTORY;
}

void SV_LagClear (laghistory_t *h)
{
	memset (h, 0, sizeof(*h));
}

// the newest record becomes a break: no lookup returns it or anything older
void SV_LagBreak (laghistory_t *h)
{
	h->box[h->head].time = 0;
}

void SV_LagTeleport (laghistory_t *h, qboolean event, qboolean flag)
{
	if (event || (flag && !h->teleport_flag))
		SV_LagBreak (h);
	h->teleport_flag = flag;
}

void SV_LagRecord (laghistory_t *h, int time, const vec3_t origin, const vec3_t mins, const vec3_t maxs)
{
	lagbox_t	*b;

	h->head = SV_LagNext (h->head);
	b = &h->box[h->head];
	b->time = time;
	VectorCopy (origin, b->origin);
	VectorCopy (mins, b->mins);
	VectorCopy (maxs, b->maxs);
}

// the box at time between record a and the later record b (a->time <= time < b->time)
static void SV_LagLerp (const lagbox_t *a, const lagbox_t *b, int time, lagbox_t *box)
{
	float	frac;
	int		i;

	frac = (float)(time - a->time) / (float)(b->time - a->time);
	box->time = time;
	for (i = 0 ; i < 3 ; i++)
	{
		box->origin[i] = a->origin[i] + frac * (b->origin[i] - a->origin[i]);
		box->mins[i] = a->mins[i] + frac * (b->mins[i] - a->mins[i]);
		box->maxs[i] = a->maxs[i] + frac * (b->maxs[i] - a->maxs[i]);
	}
}

/*
==================
SV_LagBoxAt

The box at time, in this order:
1. the newest record is a break or none: false;
2. the newest record is at or before time: the newest box;
3. the newest record r at or before time: false when r is a break or none, else the box between r and the record after
   it, whose time is the time asked for;
4. every record is later than time: the oldest box.
==================
*/
qboolean SV_LagBoxAt (const laghistory_t *h, int time, lagbox_t *box)
{
	int		i, next;

	if (h->box[h->head].time == 0)
		return false;
	if (h->box[h->head].time <= time)
	{
		*box = h->box[h->head];
		return true;
	}
	next = h->head;
	for (i = SV_LagPrev (h->head) ; i != h->head ; i = SV_LagPrev (i))
	{
		if (h->box[i].time == 0)
			return false;
		if (h->box[i].time <= time)
		{
			SV_LagLerp (&h->box[i], &h->box[next], time, box);
			return true;
		}
		next = i;
	}
	*box = h->box[SV_LagNext (h->head)];
	return true;
}

qboolean SV_LagBoxContains (const lagbox_t *box, const vec3_t point)
{
	int		i;

	for (i = 0 ; i < 3 ; i++)
	{
		if (point[i] < box->origin[i] + box->mins[i] || point[i] > box->origin[i] + box->maxs[i])
			return false;
	}
	return true;
}

void SV_LagClockClear (lagclock_t *c)
{
	c->acked = -1;
	c->shot = 0;
}

void SV_LagAck (lagclock_t *c, int acked)
{
	c->acked = acked;
}

void SV_LagThink (lagclock_t *c, int frame_msec, int msec)
{
	if (c->acked < 0)
		return;
	c->shot += msec;
	if (c->shot > c->acked)
		c->shot = c->acked;
	if (c->shot < c->acked - frame_msec)
		c->shot = c->acked - frame_msec;
}

int SV_LagShotTime (const lagclock_t *c, int now, int window, int cap)
{
	int		shot;

	if (c->acked < 0 || c->acked <= now - window)
		return -1;
	shot = c->shot;
	if (shot > now)
		shot = now;
	if (shot < now - cap)
		shot = now - cap;
	return shot;
}

// the time in milliseconds of a frame a client acknowledged, frames being msec apart: -1 when the frame is 0, newer than
// now or window frames old or more, or its time does not fit an int. A negative int converted to uint64_t is newer
// than now
int SV_LagAckedTime (uint64_t frame, uint64_t now, uint64_t window, int msec)
{
	if (frame == 0 || frame > now || now - frame >= window || frame > (uint64_t)(INT_MAX / msec))
		return -1;
	return (int)frame * msec;
}
