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
// movewatch.c: the server's stuck watch (movewatch.h)
#include "qcommon.h"
#include "movewatch.h"

#define WATCH_LINE	3584		// an event's text, at most (the log's line holds 4096 bytes, the event's name with it)

static const char	*const watch_ran[] = { "pmove", "module", "held" };	// by movewatch_ran_t

// an event's text, built a field at a time
typedef struct
{
	char	text[WATCH_LINE];
	size_t	len;
} watchline_t;

static void Watch_Add (watchline_t *l, const char *fmt, ...) KP_PRINTF (2, 3);

// fmt's text added to l; what does not fit is cut
static void Watch_Add (watchline_t *l, const char *fmt, ...)
{
	va_list	args;
	int		n;

	if (l->len + 1 >= sizeof(l->text))
		return;
	va_start (args, fmt);
	n = vsnprintf (l->text + l->len, sizeof(l->text) - l->len, fmt, args);
	va_end (args);
	if (n > 0)
		l->len += (size_t)n;
	if (l->len >= sizeof(l->text))
		l->len = sizeof(l->text) - 1;
}

static void Watch_Vec (watchline_t *l, const char *key, const float *v)
{
	Watch_Add (l, " %s=%g,%g,%g", key, v[0], v[1], v[2]);
}

// a value before the step and after it
static void Watch_Vecs (watchline_t *l, const char *key, const float *a, const float *b)
{
	Watch_Add (l, " %s=%g,%g,%g>%g,%g,%g", key, a[0], a[1], a[2], b[0], b[1], b[2]);
}

// count ints, comma-separated, hex when hex; "-" for none
static void Watch_Ints (watchline_t *l, const char *key, const int *v, int count, qboolean hex)
{
	int		i;

	Watch_Add (l, " %s=%s", key, count ? "" : "-");
	for (i = 0; i < count; i++)
		if (hex)
			Watch_Add (l, "%s%x", i ? "," : "", (unsigned)v[i]);
		else
			Watch_Add (l, "%s%d", i ? "," : "", v[i]);
}

const char *Movewatch_Keys (const movewho_t *who, char *buf, int size)
{
	char	conn[16] = "";

	if (who->conn)
		snprintf (conn, sizeof(conn), " conn=%08x", who->conn);
	snprintf (buf, (size_t)size, "slot=%d client=%s%s lev=%d sv_frame=%d", who->slot, KPLog_Q (who->name), conn, who->lev,
		who->frame);
	return buf;
}

// the player of the step's event, and its episode
static void Watch_Who (watchline_t *l, const movewho_t *who)
{
	const movewatch_t	*w = who->record;
	char				keys[MOVEWATCH_KEYS];

	Watch_Add (l, "%s map=%s episode=%d why=%s", Movewatch_Keys (who, keys, sizeof(keys)),
		KPLog_Q (who->map[0] ? who->map : "-"), w->total.episodes, w->why);
}

// the step's position (velocity: its velocity) in units: step->wide's, else pm->s's
static void Watch_Pos (const pmove_t *pm, const pmstep_t *step, qboolean velocity, vec3_t out)
{
	int		i;

	for (i = 0; i < 3; i++)
		if (velocity)
			out[i] = (step->wide ? step->wide->velocity[i] : pm->s.velocity[i]) * 0.125f;
		else
			out[i] = (step->wide ? step->wide->origin[i] : pm->s.origin[i]) * 0.125f;
}

// the box mins..maxs at origin in the step's world (what is solid for this player)
static trace_t Watch_Test (const movewho_t *who, pmove_t *pm, const vec3_t origin, const vec3_t mins, const vec3_t maxs)
{
	vec3_t	o, a, b;

	VectorCopy (origin, o);
	VectorCopy (mins, a);
	VectorCopy (maxs, b);
	return who->trace ? who->trace (o, a, b, o) : pm->trace (o, a, b, o);
}

// whether origin is the end of one of the step's last traces, to the eighth of a unit the position is kept in
static qboolean Watch_Traced (const movecode_traces_t *t, const vec3_t origin)
{
	int		i, j, n = t->traces < MOVECODE_ENDS ? t->traces : MOVECODE_ENDS;

	for (i = 0; i < n; i++)
	{
		for (j = 0; j < 3 && fabsf (t->ends[i][j] - origin[j]) <= 0.125f; j++)
			;
		if (j == 3)
			return true;
	}
	return false;
}

// one of the step's traces, its keys named from prefix
static void Watch_Trace (watchline_t *l, const movewho_t *who, const char *prefix, const movecode_trace_t *tr)
{
	const struct
	{
		const char	*key;
		const float	*v;
	} vecs[] = {
		{ "from", tr->start }, { "to", tr->end }, { "mins", tr->mins }, { "maxs", tr->maxs }, { "at", tr->endpos },
		{ "normal", tr->normal },
	};
	int		i;

	for (i = 0; i < (int)(sizeof(vecs) / sizeof(vecs[0])); i++)
		Watch_Add (l, " %s_%s=%g,%g,%g", prefix, vecs[i].key, vecs[i].v[0], vecs[i].v[1], vecs[i].v[2]);
	Watch_Add (l, " %s_frac=%g %s_contents=0x%x %s_ent=%d", prefix, tr->fraction, prefix, tr->contents, prefix,
		who->entity (tr->ent));
}

// the step's command and the player before and after it
static void Watch_Player (watchline_t *l, const movewho_t *who, const movewatch_step_t *s, const vec3_t origin)
{
	const pmove_t		*pm = s->pm;
	vec3_t				velocity, angles;
	int					i;

	Watch_Pos (pm, s->step, true, velocity);
	for (i = 0; i < 3; i++)
		angles[i] = SHORT2ANGLE (pm->cmd.angles[i]);
	Watch_Add (l, " step=%s type=%d>%d", watch_ran[s->ran], s->pm_type, pm->s.pm_type);
	if (s->state)
		Watch_Add (l, " mode=%d", s->state->mode);
	else
		Watch_Add (l, " mode=-");
	Watch_Add (l, " msec=%d fwd=%d side=%d up=%d buttons=%d snap_nearest=%d", pm->cmd.msec, pm->cmd.forwardmove,
		pm->cmd.sidemove, pm->cmd.upmove, pm->cmd.buttons, s->step->snap_nearest != 0);
	Watch_Vec (l, "angles", angles);
	Watch_Vec (l, "from", s->origin);
	Watch_Vec (l, "to", origin);
	Watch_Vecs (l, "vel", s->velocity, velocity);
	Watch_Add (l, " ground=%d>%d ground_ent=%d pm_flags=%d>%d pm_time=%d>%d waterlevel=%d", s->ground,
		pm->groundentity != NULL, who->entity (pm->groundentity), s->pm_flags, pm->s.pm_flags, s->pm_time, pm->s.pm_time,
		pm->waterlevel);
	Watch_Vec (l, "mins", pm->mins);
	Watch_Vec (l, "maxs", pm->maxs);
}

// where the step ended (tr, the test there), and whether its start was clear in the box the player had before it
// (was_mins, was_maxs) and in the box it left
static void Watch_End (watchline_t *l, const movewho_t *who, const movewatch_step_t *s, const trace_t *tr)
{
	const movewatch_t	*w = who->record;
	trace_t				was, grown;

	if (w->boxed)
	{
		was = Watch_Test (who, s->pm, s->origin, w->mins, w->maxs);
		grown = Watch_Test (who, s->pm, s->origin, s->pm->mins, s->pm->maxs);
		Watch_Vec (l, "was_mins", w->mins);
		Watch_Vec (l, "was_maxs", w->maxs);
		Watch_Add (l, " from_clear=%d from_clear_newbox=%d", !was.startsolid, !grown.startsolid);
	}
	else
		Watch_Add (l, " was_mins=- was_maxs=- from_clear=- from_clear_newbox=-");
	Watch_Add (l, " solid=%d allsolid=%d contents=0x%x surface=%s ent=%d still_ms=%d", tr->startsolid != 0,
		tr->allsolid != 0, tr->contents, KPLog_Q (tr->surface && tr->surface->name[0] ? tr->surface->name : "-"),
		who->entity (tr->ent), w->still_msec);
}

// the module's traces: counts, whether the step ended where one did, the last one, and the last one stopped short
static void Watch_Traces (watchline_t *l, const movewho_t *who, const movecode_traces_t *t, const vec3_t origin)
{
	if (!t)
	{
		Watch_Add (l, " traces=- to_traced=-");
		return;
	}
	Watch_Add (l, " traces=%d traces_startsolid=%d traces_allsolid=%d to_traced=%d stop=%d", t->traces, t->startsolid,
		t->allsolid, Watch_Traced (t, origin), t->stopped);
	if (t->traces)
		Watch_Trace (l, who, "last", &t->last);
	if (t->stopped)
		Watch_Trace (l, who, "stop", &t->stop);
}

// the move.stuck event: the step that opened the episode, ending at origin (tr, the test there)
static void Watch_Stuck (const movewho_t *who, const movewatch_step_t *s, const vec3_t origin, const trace_t *tr)
{
	watchline_t	l;

	l.len = 0;
	l.text[0] = 0;
	Watch_Who (&l, who);
	Watch_Add (&l, " skipped=%d", who->record->skipped);
	Watch_Player (&l, who, s, origin);
	Watch_End (&l, who, s, tr);
	Watch_Traces (&l, who, s->traces, origin);
	Watch_Ints (&l, "values", s->step->values, s->values, false);
	Watch_Ints (&l, "words", s->state ? s->state->words : NULL, s->state ? s->words : 0, true);
	KPLOG (LA_MOVE, LL_INFO, "move.stuck", "%s", l.text);
}

// an episode opens with the step s, which ended at origin (tr, the test there): its event, unless one was logged less
// than MOVEWATCH_LOG_MSEC ago
static void Watch_Open (const movewho_t *who, const movewatch_step_t *s, const char *why, const vec3_t origin,
	const trace_t *tr)
{
	movewatch_t	*w = who->record;

	w->why = why;
	w->steps = 1;
	w->msec = s->pm->cmd.msec;
	VectorCopy (origin, w->origin);
	w->total.episodes++;
	w->total.msec += w->msec;
	w->quiet = w->clock < w->next_log;
	if (w->quiet)
	{
		w->skipped++;
		return;
	}
	Watch_Stuck (who, s, origin, tr);
	w->skipped = 0;
	w->next_log = w->clock + MOVEWATCH_LOG_MSEC;
}

// the episode ends with the step s, which ended at origin: its move.free event, when its start was logged
static void Watch_Free (const movewho_t *who, const movewatch_step_t *s, const vec3_t origin)
{
	movewatch_t	*w = who->record;
	watchline_t	l;

	if (!w->quiet)
	{
		l.len = 0;
		l.text[0] = 0;
		Watch_Who (&l, who);
		Watch_Add (&l, " step=%s type=%d steps=%d msec=%d", watch_ran[s->ran], s->pm->s.pm_type, w->steps, w->msec);
		Watch_Vec (&l, "stuck_at", w->origin);
		Watch_Vec (&l, "free_at", origin);
		KPLOG (LA_MOVE, LL_INFO, "move.free", "%s", l.text);
	}
	w->why = NULL;
}

// whether a player of movement type pm_type clips: not the spectator, nor the frozen player, who does not move
static qboolean Watch_Clips (int pm_type)
{
	return pm_type != PM_SPECTATOR && pm_type != PM_FREEZE;
}

// whether the step's command asks to move a player who can (Pmove drops the dead's movement)
static qboolean Watch_Asks (const movewatch_step_t *s)
{
	const usercmd_t	*cmd = &s->pm->cmd;

	if (s->pm_type >= PM_DEAD && s->pm_type <= PM_FREEZE)
		return false;
	return cmd->forwardmove || cmd->sidemove || cmd->upmove;
}

void Movewatch_Before (movewatch_step_t *s, pmove_t *pm, const pmstep_t *step, const pmstate_t *state)
{
	memset (s, 0, sizeof(*s));
	s->pm = pm;
	s->step = step;
	s->state = state;
	Watch_Pos (pm, step, false, s->origin);
	Watch_Pos (pm, step, true, s->velocity);
	s->pm_type = pm->s.pm_type;
	s->pm_flags = pm->s.pm_flags;
	s->pm_time = pm->s.pm_time;
	s->ground = pm->groundentity != NULL;
}

void Movewatch_After (const movewho_t *who, const movewatch_step_t *s)
{
	movewatch_t	*w = who->record;
	pmove_t		*pm = s->pm;
	int			msec = pm->cmd.msec;
	const char	*why = NULL;
	qboolean	clips = Watch_Clips (s->pm_type), moved;
	vec3_t		origin;
	trace_t		tr;

	w->clock += msec;
	w->total.held += s->ran == MOVEWATCH_HELD;
	Watch_Pos (pm, s->step, false, origin);
	moved = origin[0] != s->origin[0] || origin[1] != s->origin[1] || origin[2] != s->origin[2];
	memset (&tr, 0, sizeof(tr));
	if (clips)
	{
		tr = Watch_Test (who, pm, origin, pm->mins, pm->maxs);
		w->still_msec = Watch_Asks (s) && !moved ? w->still_msec + msec : 0;
		if (tr.startsolid || tr.allsolid)
			why = "solid";
		else if (s->ran == MOVEWATCH_HELD)
			why = "held";
		else if (w->still_msec >= MOVEWATCH_BLOCKED_MSEC)
			why = "blocked";
	}
	else
		w->still_msec = 0;

	if (w->why && !why && (moved || !clips || strcmp (w->why, "blocked")))
		Watch_Free (who, s, origin);
	else if (w->why)
	{
		w->steps++;
		w->msec += msec;
		w->total.msec += msec;
	}
	else if (why)
		Watch_Open (who, s, why, origin, &tr);

	w->boxed = clips;
	VectorCopy (pm->mins, w->mins);
	VectorCopy (pm->maxs, w->maxs);
}

void Movewatch_Level (movewatch_t *w)
{
	movewatch_totals_t	total = w->total;

	memset (w, 0, sizeof(*w));
	w->total = total;
}
