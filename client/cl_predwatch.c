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
// cl_predwatch.c: the client's prediction watch (cl_predwatch.h)
#include "../qcommon/qcommon.h"
#include "../qcommon/movewatch.h"
#include "cl_predcore.h"
#include "cl_predwatch.h"

// the buffer PredWatch_Eighths needs: three %.12g numbers (19 characters at most each), two commas and the terminator
#define PREDWATCH_VEC	64

// writes v (1/8 units) to buf (PREDWATCH_VEC bytes) as exact units, comma-separated; returns buf
static const char *PredWatch_Eighths (char *buf, const int v[3])
{
	snprintf (buf, PREDWATCH_VEC, "%.12g,%.12g,%.12g", v[0] * 0.125, v[1] * 0.125, v[2] * 0.125);
	return buf;
}

// ends the open miss episode, and logs pred.settled if its pred.miss was logged
static void PredWatch_Settle (predwatch_t *w, const predcheck_t *c)
{
	if (!w->miss_quiet)
		KPLOG (LA_MOVE, LL_DEBUG, "pred.settled", "srv_frame=%d episode=%d misses=%d max=%.12g span_ms=%d "
			"first_frame=%d last_frame=%d", c->srv_frame, w->miss_episode, w->misses, w->miss_max * 0.125,
			w->last_time - w->first_time, w->first_frame, w->last_frame);
	w->miss_open = false;
}

// a miss: opens an episode and logs pred.miss, or adds to the open episode
static void PredWatch_Miss (predwatch_t *w, const predcheck_t *c)
{
	char	predicted[PREDWATCH_VEC], server[PREDWATCH_VEC], delta[PREDWATCH_VEC];
	int		skipped;

	w->last_frame = c->srv_frame;
	w->last_time = c->realtime;
	if (w->miss_open)
	{
		w->misses++;
		if (c->len > w->miss_max)
			w->miss_max = c->len;
		return;
	}
	w->miss_episode++;
	w->miss_open = true;
	w->misses = 1;
	w->miss_max = c->len;
	w->first_frame = c->srv_frame;
	w->first_time = c->realtime;
	w->miss_quiet = !KPLog_Limit (&w->miss_limit, c->realtime, MOVEWATCH_LOG_MSEC, &skipped);
	if (!w->miss_quiet)
		KPLOG (LA_MOVE, LL_DEBUG, "pred.miss", "srv_frame=%d ack=%d predicted=%s server=%s delta=%s len=%.12g type=%d "
			"mode=%d pm_flags=%d episode=%d skipped=%d", c->srv_frame, c->ack, PredWatch_Eighths (predicted, c->predicted),
			PredWatch_Eighths (server, c->server), PredWatch_Eighths (delta, c->delta), c->len * 0.125, c->pm_type,
			c->mode, c->pm_flags, w->miss_episode, skipped);
}

// the prediction was too far off to ease out: logs pred.reset
static void PredWatch_Reset (predwatch_t *w, const predcheck_t *c)
{
	char	predicted[PREDWATCH_VEC], server[PREDWATCH_VEC];
	int		skipped;

	if (KPLog_Limit (&w->reset_limit, c->realtime, MOVEWATCH_LOG_MSEC, &skipped))
		KPLOG (LA_MOVE, LL_DEBUG, "pred.reset", "srv_frame=%d ack=%d predicted=%s server=%s len=%.12g teleport=%d type=%d "
			"mode=%d skipped=%d", c->srv_frame, c->ack, PredWatch_Eighths (predicted, c->predicted),
			PredWatch_Eighths (server, c->server), c->len * 0.125, (c->pm_flags & PMF_TIME_TELEPORT) != 0, c->pm_type,
			c->mode, skipped);
}

void CL_PredWatchCheck (predwatch_t *w, const predcheck_t *c)
{
	if (w->miss_open && c->realtime - w->last_time >= PREDWATCH_SETTLE_MSEC)
		PredWatch_Settle (w, c);
	if (c->len > PRED_TELEPORT)
	{
		if (c->predicted[0] || c->predicted[1] || c->predicted[2])	// 0,0,0: nothing was predicted for that command
			PredWatch_Reset (w, c);
	}
	else if (c->len)
		PredWatch_Miss (w, c);
}

// tests the player's box where the step ended
static trace_t PredWatch_Test (const predstep_t *s)
{
	vec3_t	at, mins, maxs;

	VectorCopy (s->at, at);
	VectorCopy (s->mins, mins);
	VectorCopy (s->maxs, maxs);
	return s->trace (at, mins, maxs, at);
}

// opens a stuck episode at step s and logs move.stuck, unless the rate limit skips it
static void PredWatch_Stuck (predwatch_t *w, const predstep_t *s, movewatch_stuck_t why, const trace_t *tr)
{
	char	server[PREDWATCH_VEC];
	int		skipped;

	w->stuck_why = why;
	w->stuck_episode++;
	w->stuck_steps = 1;
	w->stuck_time = s->realtime;
	VectorCopy (s->at, w->stuck_at);
	w->stuck_quiet = !KPLog_Limit (&w->stuck_limit, s->realtime, MOVEWATCH_LOG_MSEC, &skipped);
	if (!w->stuck_quiet)
		KPLOG (LA_MOVE, LL_INFO, "move.stuck", "side=client srv_frame=%d ack=%d why=%s episode=%d skipped=%d "
			"at=%.12g,%.12g,%.12g box=%g,%g,%g>%g,%g,%g vel=%g,%g,%g type=%d mode=%d ground=%d contents=0x%x ent=%d "
			"server_at=%s",
			s->srv_frame, s->ack, Movewatch_StuckName (why), w->stuck_episode, skipped, s->at[0], s->at[1], s->at[2],
			s->mins[0], s->mins[1], s->mins[2], s->maxs[0], s->maxs[1], s->maxs[2], s->velocity[0], s->velocity[1], s->velocity[2], s->pm_type,
			s->mode, s->ground != 0, tr->contents, s->entity ? s->entity (tr->ent) : -1,
			PredWatch_Eighths (server, s->server));
}

// ends the stuck episode, and logs move.free if its move.stuck was logged
static void PredWatch_Free (predwatch_t *w, const predstep_t *s)
{
	if (!w->stuck_quiet)
		KPLOG (LA_MOVE, LL_INFO, "move.free", "side=client srv_frame=%d episode=%d steps=%d span_ms=%d "
			"stuck_at=%.12g,%.12g,%.12g free_at=%.12g,%.12g,%.12g", s->srv_frame, w->stuck_episode, w->stuck_steps,
			s->realtime - w->stuck_time,
			w->stuck_at[0], w->stuck_at[1], w->stuck_at[2], s->at[0], s->at[1], s->at[2]);
	w->stuck_why = MOVEWATCH_NOT_STUCK;
}

// whether step s ended at a different place from the step before
static qboolean PredWatch_Moved (const predwatch_t *w, const predstep_t *s)
{
	return !w->stepped || s->at[0] != w->last_at[0] || s->at[1] != w->last_at[1] || s->at[2] != w->last_at[2];
}

void CL_PredWatchStep (predwatch_t *w, const predstep_t *s)
{
	movewatch_stuck_t	why = MOVEWATCH_NOT_STUCK;
	qboolean	clips = Movewatch_Clips (s->pm_type), moved = PredWatch_Moved (w, s);
	trace_t		tr;

	memset (&tr, 0, sizeof(tr));
	if (clips)
	{
		tr = PredWatch_Test (s);
		why = Movewatch_Why (&w->still_msec, s->msec, Movewatch_Asks (s->pm_type, s->asks), moved,
			tr.startsolid || tr.allsolid, false);
	}
	else
		w->still_msec = 0;

	if (Movewatch_Ends (w->stuck_why, why, moved, clips))
		PredWatch_Free (w, s);
	else if (w->stuck_why != MOVEWATCH_NOT_STUCK)
		w->stuck_steps++;
	else if (why != MOVEWATCH_NOT_STUCK)
		PredWatch_Stuck (w, s, why, &tr);

	w->stepped = true;
	VectorCopy (s->at, w->last_at);
}

void CL_PredWatchClear (predwatch_t *w)
{
	memset (w, 0, sizeof(*w));
}
