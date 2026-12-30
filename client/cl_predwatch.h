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
 * cl_predwatch.h: the client's prediction watch, in the log's move area, while the client predicts with a module.
 *   debug: pred.miss when a snapshot differs from the prediction by PRED_TELEPORT or less; pred.settled once no miss
 *          has come for PREDWATCH_SETTLE_MSEC; pred.reset for a larger difference.
 *   info:  move.stuck and move.free (side=client) for the predicted steps, by the server watch's rules (movewatch.h).
 * Each kind is logged at most once per MOVEWATCH_LOG_MSEC; an episode whose start was skipped does not log its end.
 * It reads no client state: cl_pred.c fills a predcheck_t or a predstep_t and calls it.
 *
 * Include qcommon.h before this header: it needs qcommon.h's types.
 */
#ifndef CL_PREDWATCH_H
#define CL_PREDWATCH_H

#include "../qcommon/movewatch.h"

#define PREDWATCH_SETTLE_MSEC	500		// a miss episode settles after this long with no miss

// a snapshot checked against the prediction (CL_CheckPredictionError); positions in 1/8 units
typedef struct
{
	int		srv_frame, ack, realtime;	// the snapshot's server frame, the command it acknowledges, cls.realtime
	int		predicted[3], server[3], delta[3], len;	// where the prediction put the player, the server, the difference
	int		pm_type, mode, pm_flags;	// the snapshot's; mode: the last sent command's (cl.pred.sent.mode)
} predcheck_t;

// one new predicted command's step (CL_PredictMovement)
typedef struct
{
	int			srv_frame, ack, realtime;
	int			msec;					// its command's time
	vec3_t		at, mins, maxs, velocity;	// where the step ended, the box, the velocity
	int			pm_type, mode;
	qboolean	ground, asks;			// it ended on the ground; its command asks to move
	int			server[3];				// the last snapshot's position, in 1/8 units
	trace_t		(*trace) (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end);	// the client's world
	int			(*entity) (struct edict_s *ent);	// the number of a trace's entity; -1 for NULL
} predstep_t;

// the watch's state; all zero at a level's start (CL_PredWatchClear)
typedef struct
{
	int			miss_episode;			// miss episodes opened
	qboolean	miss_open;				// one is open
	qboolean	miss_quiet;				// the rate limit skipped its pred.miss, so its pred.settled is skipped too
	int			misses, miss_max;		// its misses and the largest (len, 1/8 units)
	int			first_frame, last_frame, first_time, last_time;	// its first and last miss: srv_frame and realtime
	kplimit_t	miss_limit, reset_limit;
	movewatch_stuck_t	stuck_why;		// why the open stuck episode started; MOVEWATCH_NOT_STUCK: none is open
	qboolean	stuck_quiet;			// the rate limit skipped its move.stuck, so its move.free is skipped too
	int			stuck_episode, stuck_steps, stuck_time;	// stuck episodes opened; the open one's steps, its start's realtime
	vec3_t		stuck_at;				// where its first step ended
	int			still_msec;				// command time the player has asked to move without moving
	qboolean	stepped;				// last_at holds the last step's end
	vec3_t		last_at;
	kplimit_t	stuck_limit;
} predwatch_t;

// takes one snapshot check: tracks miss episodes and logs resets
void		CL_PredWatchCheck (predwatch_t *w, const predcheck_t *c);

// takes one predicted step: tracks stuck episodes
void		CL_PredWatchStep (predwatch_t *w, const predstep_t *s);

// a level starts: everything to zero, without an event
void		CL_PredWatchClear (predwatch_t *w);

#endif
