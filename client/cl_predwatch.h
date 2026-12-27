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
 * cl_predwatch.h: the client's prediction watch, while its movement is a module (Movelevel_ClientRunsModule): the
 * snapshots the prediction missed (pred.miss, pred.settled, pred.reset) and the predicted player stuck in a solid or
 * blocked (move.stuck, move.free with side=client), in the move log area.
 *
 * It reads no client state: cl_pred.c fills a predcheck_t or predstep_t and calls it.
 *
 * qcommon.h comes first: this header needs its types.
 */
#ifndef CL_PREDWATCH_H
#define CL_PREDWATCH_H

#define PREDWATCH_SETTLE_MSEC	500		// a miss episode settles after this long with no miss

// a snapshot checked against the prediction (CL_CheckPredictionError); positions in 1/8 units
typedef struct
{
	int		srv_frame, ack, realtime;	// the snapshot's server frame, the command it acknowledges, cls.realtime
	int		predicted[3], server[3], delta[3], len;	// where the prediction put the player, the server, the difference
	int		pm_type, mode, pm_flags;
} predcheck_t;

// one new predicted command's step (CL_PredictMovement)
typedef struct
{
	int			srv_frame, ack, realtime;
	vec3_t		at, mins, maxs, velocity;	// where the step ended, the box, the velocity
	int			pm_type, mode;
	qboolean	ground, asks;			// it ended on the ground; its command asks to move
	int			server[3];				// the last snapshot's position, in 1/8 units
	trace_t		(*trace) (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end);	// the client's world
} predstep_t;

// the watch's state: zero, or CL_PredWatchClear, at a level's start
typedef struct
{
	int			episode;				// miss episodes opened
	qboolean	missing;				// one is open
	int			misses, max;			// its misses and the largest
	int			first_frame, last_frame, first_time, last_time;	// its first and last miss: srv_frame and realtime
	kplimit_t	miss_limit, reset_limit;
	const char	*stuck;					// the open stuck episode's why ("solid", "blocked"); NULL: none
	int			stuck_episode, stuck_steps, stuck_msec, still_msec;
	vec3_t		stuck_at;
	kplimit_t	stuck_limit;
} predwatch_t;

// a snapshot's check: the miss episodes and the prediction's resets
void		CL_PredWatchCheck (predwatch_t *w, const predcheck_t *c);

// a predicted command's step: the stuck episodes
void		CL_PredWatchStep (predwatch_t *w, const predstep_t *s);

// a level starts: everything to zero, without an event
void		CL_PredWatchClear (predwatch_t *w);

#endif
