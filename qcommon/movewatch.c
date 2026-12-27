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
#define WATCH_TRAIL_TEXT	(WATCH_LINE - MOVEWATCH_KEYS - 128)	// move.trail's trail= text, at most: its other keys take the rest
#define WATCH_ENTRY	192			// one trail entry's text, at most (six numbers of a float's range)

static const char	*const watch_ran[] = { "pmove", "module", "held" };	// by movewatch_ran_t
static const char	*const watch_solid[] = { "not", "trigger", "bbox", "bsp" };	// by solid_t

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

// l emptied, then the keys that join who's event to the other logs
static void Watch_Line (watchline_t *l, const movewho_t *who)
{
	char	keys[MOVEWATCH_KEYS];

	l->len = 0;
	l->text[0] = 0;
	Watch_Add (l, "%s", Movewatch_Keys (who, keys, sizeof(keys)));
}

// l emptied, then the player of the step's event, and its episode
static void Watch_Who (watchline_t *l, const movewho_t *who)
{
	const movewatch_t	*w = who->record;

	Watch_Line (l, who);
	Watch_Add (l, " map=%s episode=%d why=%s", KPLog_Q (who->map[0] ? who->map : "-"), w->total.episodes, w->why);
}

// the details of the entity ent, its keys named from prefix: none for no entity or no describe, the world by name
static void Watch_Ent (watchline_t *l, const movewho_t *who, const char *prefix, struct edict_s *ent)
{
	movewatch_ent_t	d;

	if (!ent || !who->describe)
		return;
	if (who->entity (ent) == 0)
	{
		Watch_Add (l, " %s_model=world", prefix);
		return;
	}
	memset (&d, 0, sizeof(d));
	who->describe (ent, &d);
	d.model[sizeof(d.model) - 1] = 0;
	Watch_Add (l, " %s_model=%s", prefix, KPLog_Q (d.model[0] ? d.model : "-"));
	if (d.solid >= 0 && d.solid < (int)(sizeof(watch_solid) / sizeof(watch_solid[0])))
		Watch_Add (l, " %s_solid=%s", prefix, watch_solid[d.solid]);
	else
		Watch_Add (l, " %s_solid=%d", prefix, d.solid);
	Watch_Add (l, " %s_origin=%g,%g,%g %s_box=%g,%g,%g>%g,%g,%g", prefix, d.origin[0], d.origin[1], d.origin[2], prefix,
		d.absmin[0], d.absmin[1], d.absmin[2], d.absmax[0], d.absmax[1], d.absmax[2]);
	Watch_Add (l, " %s_owner=%d %s_svflags=0x%x %s_clipmask=0x%x %s_player=%d", prefix, d.owner, prefix,
		(unsigned)d.svflags, prefix, (unsigned)d.clipmask, prefix, d.player);
	if (!d.inuse)
		Watch_Add (l, " %s_inuse=0", prefix);
}

// the movement mode of the step's state record; "-" for none
static void Watch_Mode (watchline_t *l, const movewatch_step_t *s)
{
	if (s->state)
		Watch_Add (l, " mode=%d", s->state->mode);
	else
		Watch_Add (l, " mode=-");
}

// the step's movement values and state words, as the module declares them
static void Watch_Records (watchline_t *l, const movewatch_step_t *s)
{
	Watch_Ints (l, "values", s->step->values, s->values, false);
	Watch_Ints (l, "words", s->state ? s->state->words : NULL, s->state ? s->words : 0, true);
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

// one of the step's traces, its keys named from prefix, and its entity's details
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
	char	key[16];
	int		i;

	for (i = 0; i < (int)(sizeof(vecs) / sizeof(vecs[0])); i++)
		Watch_Add (l, " %s_%s=%g,%g,%g", prefix, vecs[i].key, vecs[i].v[0], vecs[i].v[1], vecs[i].v[2]);
	Watch_Add (l, " %s_frac=%g %s_contents=0x%x %s_ent=%d", prefix, tr->fraction, prefix, tr->contents, prefix,
		who->entity (tr->ent));
	snprintf (key, sizeof(key), "%s_ent", prefix);
	Watch_Ent (l, who, key, tr->ent);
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
	Watch_Mode (l, s);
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
	Watch_Ent (l, who, "ent", tr->ent);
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

// the trail's entry of server frame frame; NULL: the player did not step in it
static const movetrail_t *Watch_Trailed (const movewatch_t *w, int frame)
{
	const movetrail_t	*t = &w->trail[(unsigned)frame % MOVEWATCH_TRAIL];

	return t->frame == frame ? t : NULL;
}

// a value in whole units
static double Watch_Whole (float v)
{
	return floor ((double)v + 0.5);
}

// the trail entry t in buf: its position (from prev's when there is one), speed, type and ground; "" for none
static void Watch_Entry (const movetrail_t *t, const movetrail_t *prev, char *buf, size_t size)
{
	double	v[3];
	int		i;

	buf[0] = 0;
	if (!t)
		return;
	for (i = 0; i < 3; i++)
		v[i] = Watch_Whole (t->origin[i]) - (prev ? Watch_Whole (prev->origin[i]) : 0);
	snprintf (buf, size, "%.0f,%.0f,%.0f,%.0f,%d,%d", v[0], v[1], v[2], Watch_Whole (t->speed), t->type, t->ground);
}

// the move.trail event after who's event why: the trail's entries of the last MOVEWATCH_TRAIL_MSEC, from the first one in
// which the player stepped to this frame's; cut=1 when the newest did not fit
static void Watch_Trail (const movewho_t *who, const char *why)
{
	const movewatch_t	*w = who->record;
	const movetrail_t	*t, *prev = NULL;
	char				keys[MOVEWATCH_KEYS], trail[WATCH_TRAIL_TEXT], entry[WATCH_ENTRY];
	int					span, first, frame, entries = 0, cut = 0;
	size_t				len = 0, n;

	if (!KPLOG_ON (LA_MOVE, LL_DEBUG))
		return;
	span = who->frame_msec > 0 ? MOVEWATCH_TRAIL_MSEC / who->frame_msec : MOVEWATCH_TRAIL;
	span = span < 1 ? 1 : span > MOVEWATCH_TRAIL ? MOVEWATCH_TRAIL : span;
	for (first = who->frame - span + 1; first < who->frame && !Watch_Trailed (w, first); first++)
		;
	trail[0] = 0;
	for (frame = first; frame <= who->frame; frame++, entries++)
	{
		t = Watch_Trailed (w, frame);
		Watch_Entry (t, prev, entry, sizeof(entry));
		n = strlen (entry) + (entries > 0);
		if (len + n >= sizeof(trail))
		{
			cut = 1;
			break;
		}
		snprintf (trail + len, sizeof(trail) - len, "%s%s", entries > 0 ? ";" : "", entry);
		len += n;
		if (t)
			prev = t;
	}
	KPLOG (LA_MOVE, LL_DEBUG, "move.trail", "%s why=%s first_frame=%d entries=%d span_ms=%d frame_ms=%d cut=%d trail=%s",
		Movewatch_Keys (who, keys, sizeof(keys)), why, first, entries, entries * who->frame_msec, who->frame_msec, cut,
		trail);
}

// the move.stuck event: the step that opened the episode, ending at origin (tr, the test there); skipped: the episodes
// not logged before it
static void Watch_Stuck (const movewho_t *who, const movewatch_step_t *s, const vec3_t origin, const trace_t *tr,
	int skipped)
{
	watchline_t	l;

	Watch_Who (&l, who);
	Watch_Add (&l, " skipped=%d", skipped);
	Watch_Player (&l, who, s, origin);
	Watch_End (&l, who, s, tr);
	Watch_Traces (&l, who, s->traces, origin);
	Watch_Records (&l, s);
	KPLOG (LA_MOVE, LL_INFO, "move.stuck", "%s", l.text);
	Watch_Trail (who, "stuck");
}

// an episode opens with the step s, which ended at origin (tr, the test there): its event, unless one was logged less
// than MOVEWATCH_LOG_MSEC ago
static void Watch_Open (const movewho_t *who, const movewatch_step_t *s, const char *why, const vec3_t origin,
	const trace_t *tr)
{
	movewatch_t	*w = who->record;
	int			skipped;

	w->why = why;
	w->steps = 1;
	w->msec = s->pm->cmd.msec;
	VectorCopy (origin, w->origin);
	w->total.episodes++;
	w->total.msec += w->msec;
	w->quiet = !KPLog_Limit (&w->stuck_limit, w->clock, MOVEWATCH_LOG_MSEC, &skipped);
	if (!w->quiet)
		Watch_Stuck (who, s, origin, tr, skipped);
}

// the episode ends with the step s, which ended at origin: its move.free event, when its start was logged
static void Watch_Free (const movewho_t *who, const movewatch_step_t *s, const vec3_t origin)
{
	movewatch_t	*w = who->record;
	watchline_t	l;

	if (!w->quiet)
	{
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

// a vector's length
static float Watch_Length (const vec3_t v)
{
	return sqrtf (DotProduct (v, v));
}

// a horizontal speed
static float Watch_HSpeed (const vec3_t v)
{
	return sqrtf (v[0] * v[0] + v[1] * v[1]);
}

// this frame's trail entry: the step s, which ended at origin, while move.trail can be written. The first step of a
// record (a new slot's, a level's first) empties the trail: each entry is given a frame of another entry
static void Watch_TrailAdd (const movewho_t *who, const movewatch_step_t *s, const vec3_t origin)
{
	movewatch_t	*w = who->record;
	movetrail_t	*t;
	vec3_t		velocity;
	int			i;

	if (!w->ended)
		for (i = 0; i < MOVEWATCH_TRAIL; i++)
			w->trail[i].frame = i + 1;
	if (!KPLOG_ON (LA_MOVE, LL_DEBUG))
		return;
	t = &w->trail[(unsigned)who->frame % MOVEWATCH_TRAIL];
	Watch_Pos (s->pm, s->step, true, velocity);
	t->frame = who->frame;
	VectorCopy (origin, t->origin);
	t->speed = Watch_Length (velocity);
	t->type = (unsigned char)s->pm->s.pm_type;
	t->ground = s->pm->groundentity != NULL;
}

// the move.set event when the step s started further than MOVEWATCH_SET_UNITS from where the player's last step ended;
// then where s ended (origin) is kept for the next step
static void Watch_Set (const movewho_t *who, const movewatch_step_t *s, const vec3_t origin)
{
	movewatch_t	*w = who->record;
	watchline_t	l;
	vec3_t		d;
	int			skipped;

	VectorSubtract (s->origin, w->end, d);
	if (w->ended && KPLOG_ON (LA_MOVE, LL_DEBUG) && DotProduct (d, d) > MOVEWATCH_SET_UNITS * MOVEWATCH_SET_UNITS
		&& KPLog_Limit (&w->set_limit, w->clock, MOVEWATCH_LOG_MSEC, &skipped))
	{
		Watch_Line (&l, who);
		Watch_Vec (&l, "from", w->end);
		Watch_Vec (&l, "to", s->origin);
		Watch_Add (&l, " dist=%g frames=%d type=%d", Watch_Length (d), who->frame - w->end_frame, s->pm_type);
		Watch_Mode (&l, s);
		Watch_Add (&l, " skipped=%d", skipped);
		KPLOG (LA_MOVE, LL_DEBUG, "move.set", "%s", l.text);
		Watch_Trail (who, "set");
	}
	VectorCopy (origin, w->end);
	w->end_frame = who->frame;
	w->ended = true;
}

// the move.crash event when the step s, which ended at origin, lost at least MOVEWATCH_CRASH_DROP of horizontal speed
// and stopped against something: the module's trace that stopped short, or a wall (pm->wall_collision)
static void Watch_Crash (const movewho_t *who, const movewatch_step_t *s, const vec3_t origin)
{
	movewatch_t				*w = who->record;
	const movecode_trace_t	*stop = s->traces && s->traces->stopped ? &s->traces->stop : NULL;
	watchline_t				l;
	vec3_t					velocity;
	int						skipped;

	if (!KPLOG_ON (LA_MOVE, LL_DEBUG) || (!stop && !s->pm->wall_collision))
		return;
	Watch_Pos (s->pm, s->step, true, velocity);
	if (Watch_HSpeed (s->velocity) - Watch_HSpeed (velocity) < MOVEWATCH_CRASH_DROP
		|| !KPLog_Limit (&w->crash_limit, w->clock, MOVEWATCH_LOG_MSEC, &skipped))
		return;
	Watch_Line (&l, who);
	Watch_Add (&l, " speed=%g>%g hspeed=%g>%g", Watch_Length (s->velocity), Watch_Length (velocity),
		Watch_HSpeed (s->velocity), Watch_HSpeed (velocity));
	if (stop)
		Watch_Vec (&l, "normal", stop->normal);
	else
		Watch_Add (&l, " normal=-");
	Watch_Vec (&l, "pos", origin);
	Watch_Add (&l, " type=%d", s->pm->s.pm_type);
	Watch_Mode (&l, s);
	Watch_Add (&l, " step=%s stop_ent=%d", watch_ran[s->ran], stop ? who->entity (stop->ent) : -1);
	if (stop)
		Watch_Ent (&l, who, "stop_ent", stop->ent);
	Watch_Add (&l, " skipped=%d", skipped);
	KPLOG (LA_MOVE, LL_DEBUG, "move.crash", "%s", l.text);
	Watch_Trail (who, "crash");
}

// the move.sample event, once every MOVEWATCH_SAMPLE_MSEC of the player's command time: the step s, which ended at origin
static void Watch_Sample (const movewho_t *who, const movewatch_step_t *s, const vec3_t origin)
{
	movewatch_t		*w = who->record;
	const pmove_t	*pm = s->pm;
	watchline_t		l;
	vec3_t			velocity, angles;
	int				i;

	if (!KPLOG_ON (LA_MOVE, LL_DEBUG) || (int)((unsigned)w->clock - (unsigned)w->next_sample) < 0)
		return;
	w->next_sample = (int)((unsigned)w->clock + MOVEWATCH_SAMPLE_MSEC);
	Watch_Pos (pm, s->step, true, velocity);
	for (i = 0; i < 3; i++)
		angles[i] = SHORT2ANGLE (pm->cmd.angles[i]);
	Watch_Line (&l, who);
	Watch_Vec (&l, "pos", origin);
	Watch_Vec (&l, "vel", velocity);
	Watch_Add (&l, " speed=%g type=%d", Watch_Length (velocity), pm->s.pm_type);
	Watch_Mode (&l, s);
	Watch_Add (&l, " ground=%d ground_ent=%d pm_flags=%d waterlevel=%d msec=%d fwd=%d side=%d up=%d buttons=%d",
		pm->groundentity != NULL, who->entity (pm->groundentity), pm->s.pm_flags, pm->waterlevel, pm->cmd.msec,
		pm->cmd.forwardmove, pm->cmd.sidemove, pm->cmd.upmove, pm->cmd.buttons);
	Watch_Vec (&l, "angles", angles);
	Watch_Records (&l, s);
	KPLOG (LA_MOVE, LL_DEBUG, "move.sample", "%s", l.text);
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
	Watch_TrailAdd (who, s, origin);
	Watch_Set (who, s, origin);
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
	Watch_Crash (who, s, origin);
	Watch_Sample (who, s, origin);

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
