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
 * cl_predwatch.h: the client's prediction watch, while its movement is a module (Movelevel_ClientRunsModule), in the move
 * log area.
 *
 * Misses: a snapshot whose position differs from the one predicted for the command it acknowledges (by PRED_TELEPORT or
 * less) opens an episode with a pred.miss event, unless one is open; the episode settles (pred.settled: its misses, the
 * largest, its span) at the first check PREDWATCH_SETTLE_MSEC or more after its last miss. A difference over
 * PRED_TELEPORT is a reset of the prediction (pred.reset), unless nothing was predicted for the command the snapshot
 * acknowledges (the position 0,0,0 the ring starts with: a connection's first snapshots). These events are at the debug
 * level.
 *
 * Stuck: a new command's predicted step that ends inside a solid (why=solid, one position test of the box there), or the
 * commands asking to move for MOVEWATCH_BLOCKED_MSEC while the predicted end does not change (why=blocked), opens an
 * episode with a move.stuck event (side=client); its first step that ends clear (for blocked: and moves the player)
 * gives move.free. The spectator and the frozen player are not watched: their step ends an episode. These events are at
 * the info level.
 *
 * Each kind of event (miss episodes, resets, stuck episodes) is logged at most once per MOVEWATCH_LOG_MSEC of realtime;
 * the next one logged says how many were not (skipped), and an episode not logged does not log its end.
 *
 * It reads no client state: cl_pred.c fills a predcheck_t or predstep_t and calls it.
 *
 * qcommon.h comes first: this header needs its types.
 */
#ifndef CL_PREDWATCH_H
#define CL_PREDWATCH_H

#include "../qcommon/movecode.h"

#define PREDWATCH_SETTLE_MSEC	500		// a miss episode settles after this long with no miss

// a snapshot checked against the prediction (CL_CheckPredictionError); positions in 1/8 units
typedef struct
{
	int		srv_frame, ack, realtime;	// the snapshot's server frame, the command it acknowledges, cls.realtime
	int		predicted[3], server[3], delta[3], len;	// where the prediction put the player, the server, the difference
	int		pm_type, mode, pm_flags;	// the snapshot's; mode: the prediction's after the last sent command (cl.pred.mode)
} predcheck_t;

// one new predicted command's step (CL_PredictMovement)
typedef struct
{
	int			srv_frame, ack, realtime;
	int			seq;					// its command's sequence
	int			msec;					// its command's
	vec3_t		at, mins, maxs, velocity;	// where the step ended, the box, the velocity
	int			pm_type, mode;
	qboolean	ground, asks;			// it ended on the ground; its command asks to move
	int			server[3];				// the last snapshot's position, in 1/8 units
	trace_t		(*trace) (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end);	// the client's world
	int			(*entity) (struct edict_s *ent);	// the number of a trace's entity; -1 for NULL
	const movecode_local_t	*local;		// the run's last step's local words; NULL: none
	qboolean	pending;				// they are the pending command's (not yet sent), which ran last
} predstep_t;

// the watch's state: zero, or CL_PredWatchClear, at a level's start
typedef struct
{
	int			episode;				// miss episodes opened
	qboolean	missing;				// one is open
	qboolean	miss_quiet;				// its pred.miss was not logged, nor is its pred.settled
	int			misses, max;			// its misses and the largest (len, 1/8 units)
	int			first_frame, last_frame, first_time, last_time;	// its first and last miss: srv_frame and realtime
	kplimit_t	miss_limit, reset_limit;
	const char	*stuck;					// the open stuck episode's why ("solid", "blocked"); NULL: none
	qboolean	stuck_quiet;			// its move.stuck was not logged, nor is its move.free
	int			stuck_episode, stuck_steps, stuck_time;	// stuck episodes opened; the open one's steps, its start's realtime
	vec3_t		stuck_at;				// where its first step ended
	int			still_msec;				// the command time of the last steps in a row that asked to move and ended where
										// the one before did
	qboolean	stepped;				// last_at holds the last step's end
	vec3_t		last_at;
	kplimit_t	stuck_limit;
} predwatch_t;

// a snapshot's check: the miss episodes and the prediction's resets
void		CL_PredWatchCheck (predwatch_t *w, const predcheck_t *c);

// a predicted command's step: the stuck episodes
void		CL_PredWatchStep (predwatch_t *w, const predstep_t *s);

// a level starts: everything to zero, without an event
void		CL_PredWatchClear (predwatch_t *w);

#endif
