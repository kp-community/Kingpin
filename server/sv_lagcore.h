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
 * sv_lagcore.h: the parts of lag compensation (sv_antilag.c) that hold no engine state: the box history of one player
 * (one record per game frame), the shot clock of one player (the time its view stood at as its current command ran)
 * and the check that a frame a client acknowledges is recent enough to rewind to.
 */
#ifndef SV_LAGCORE_H
#define SV_LAGCORE_H

// cmentshape_t comes from qcommon.h, vec3_t and qboolean from the q_shared.h it includes: include it (or server.h)
// before this header

#define LAG_HISTORY	61		// records in a history, one per game frame: 1500 ms at 40 frames a second

typedef struct
{
	int				time;			// sv.time of the frame; 0: none (empty, or a break: no shot reaches back past it)
	vec3_t			origin, mins, maxs;
	vec3_t			angles;			// the entity's angles (lerped the short way round)
	cmentshape_t	shape;			// its shape; between two records, the earlier one's
} lagbox_t;

typedef struct
{
	lagbox_t	box[LAG_HISTORY];
	int			head;			// the newest record
	qboolean	teleport_flag;	// the player's PMF_TIME_TELEPORT at the previous record (SV_LagTeleport)
} laghistory_t;

typedef struct
{
	int		acked;			// time of the newest frame the client acknowledged; -1: none, its shots are not rewound
	int		shot;			// where its view stood as its current command ran
} lagclock_t;

void SV_LagClear (laghistory_t *h);			// empty
void SV_LagBreak (laghistory_t *h);			// no shot reaches back past the newest record
void SV_LagTeleport (laghistory_t *h, qboolean event, qboolean flag);	// a break on a teleport event or the flag's rising edge
void SV_LagRecord (laghistory_t *h, const lagbox_t *box);	// box->time is the frame's
qboolean SV_LagBoxAt (const laghistory_t *h, int time, lagbox_t *box);	// false: not there at that time
qboolean SV_LagBoxContains (const lagbox_t *box, const vec3_t point);	// bounds inclusive
void SV_LagClockClear (lagclock_t *c);		// acked -1
void SV_LagAck (lagclock_t *c, int acked);	// the newest acknowledged frame's time; -1 unsets
void SV_LagThink (lagclock_t *c, int frame_msec, int msec);	// a command of msec runs
int SV_LagShotTime (const lagclock_t *c, int now, int window, int cap);	// -1: no rewind (unset, or acked at or before now - window)
int SV_LagAckedTime (uint64_t frame, uint64_t now, uint64_t window, int msec);	// frame * msec; -1: outside the window

#endif
