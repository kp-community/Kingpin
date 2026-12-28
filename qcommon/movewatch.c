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
// movewatch.c: the server's movement watch (movewatch.h)
#include "qcommon.h"
#include "movewatch.h"

#define WATCH_LINE	3584		// an event's text, at most (the log's line holds 4096 bytes, the event's name with it)
#define WATCH_TRAIL_TEXT	(WATCH_LINE - MOVEWATCH_KEYS - 128)	// move.trail's trail= text, at most: its other keys take the rest
#define WATCH_ENTRY	256			// one trail entry's text, at most (six numbers of a float's range, the heading, the keys)
#define WATCH_CUT	" cut=1"	// ends an event's text that did not fit: the field there and every one after it are left out

static const char	*const watch_ran[] = { "pmove", "module", "held" };	// by movewatch_ran_t
static const char	*const watch_solid[] = { "not", "trigger", "bbox", "bsp" };	// by solid_t

// an event's text, built a field at a time
typedef struct
{
	char		text[WATCH_LINE];
	size_t		len;
	qboolean	cut;		// a field did not fit (Watch_Add)
} watchline_t;

// the player after the step, worked out once for every event
typedef struct
{
	vec3_t	origin, velocity;	// in units
	vec3_t	angles;				// the command's, in degrees
} watchafter_t;

static void Watch_Add (watchline_t *l, const char *fmt, ...) KP_PRINTF (2, 3);

// fmt's text added to l whole, with room left for WATCH_CUT; a text that does not fit cuts l there
static void Watch_Add (watchline_t *l, const char *fmt, ...)
{
	va_list	args;
	size_t	room = sizeof(l->text) - (sizeof(WATCH_CUT) - 1) - l->len;
	int		n;

	if (l->cut)
		return;
	va_start (args, fmt);
	n = vsnprintf (l->text + l->len, room, fmt, args);
	va_end (args);
	if (n < 0 || (size_t)n >= room)
	{
		l->text[l->len] = 0;
		l->cut = true;
		return;
	}
	l->len += (size_t)n;
}

// l's text to log: ended with WATCH_CUT when it was cut
static const char *Watch_Text (watchline_t *l)
{
	if (l->cut)
		memcpy (l->text + l->len, WATCH_CUT, sizeof(WATCH_CUT));
	return l->text;
}

static void Watch_Vec (watchline_t *l, const char *key, const float *v)
{
	Watch_Add (l, " %s=%g,%g,%g", key, v[0], v[1], v[2]);
}

// a position of the player: exact (an eighth of a unit needs more digits than %g's)
static void Watch_At (watchline_t *l, const char *key, const float *v)
{
	Watch_Add (l, " %s=%.12g,%.12g,%.12g", key, v[0], v[1], v[2]);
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

const char *Movewatch_Words (const movecode_local_t *local, char *buf, int size)
{
	size_t	len = 0, room = (size_t)size;
	float	f;
	int		i, n;

	snprintf (buf, room, "-");
	if (!local || !room)
		return buf;
	for (i = 0; i < local->floats + local->ints; i++)
	{
		memcpy (&f, &local->words[i], sizeof(f));
		if (i >= local->floats)
			n = snprintf (buf + len, room - len, "%s%d", i ? "," : "", (int)local->words[i]);
		else if (isfinite (f))
			n = snprintf (buf + len, room - len, "%s%g", i ? "," : "", f);
		else
			n = snprintf (buf + len, room - len, "%s-", i ? "," : "");
		if (n < 0 || (size_t)n >= room - len)
		{
			buf[len] = 0;		// the word that did not fit, and every one after it, left out
			break;
		}
		len += (size_t)n;
	}
	return buf;
}

// l emptied, then the keys that join who's event to the other logs
static void Watch_Line (watchline_t *l, const movewho_t *who)
{
	char	keys[MOVEWATCH_KEYS];

	l->len = 0;
	l->text[0] = 0;
	l->cut = false;
	Watch_Add (l, "%s", Movewatch_Keys (who, keys, sizeof(keys)));
}

// l emptied, then the player of the step's event, and its episode
static void Watch_Who (watchline_t *l, const movewho_t *who)
{
	const movewatch_t	*w = who->record;

	Watch_Line (l, who);
	Watch_Add (l, " map=%s episode=%d why=%s", KPLog_Q (who->map[0] ? who->map : "-"), w->total.episodes, w->why);
}

// the details of the entity ent, its keys named from prefix: none for no entity, one that is not the game's (its number
// -2) or no describe; the world by name
static void Watch_Ent (watchline_t *l, const movewho_t *who, const char *prefix, struct edict_s *ent)
{
	movewatch_ent_t	d;
	int				number;

	if (!ent || !who->describe)
		return;
	number = who->entity (ent);
	if (number < 0)
		return;
	if (number == 0)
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

// the step's command and the player before and after it (a)
static void Watch_Player (watchline_t *l, const movewho_t *who, const movewatch_step_t *s, const watchafter_t *a)
{
	const pmove_t	*pm = s->pm;

	Watch_Add (l, " step=%s type=%d>%d", watch_ran[s->ran], s->pm_type, pm->s.pm_type);
	Watch_Mode (l, s);
	Watch_Add (l, " msec=%d fwd=%d side=%d up=%d buttons=%d snap_nearest=%d", pm->cmd.msec, pm->cmd.forwardmove,
		pm->cmd.sidemove, pm->cmd.upmove, pm->cmd.buttons, s->step->snap_nearest != 0);
	Watch_Vec (l, "angles", a->angles);
	Watch_At (l, "from", s->origin);
	Watch_At (l, "to", a->origin);
	Watch_Vecs (l, "vel", s->velocity, a->velocity);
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

// the keys the command t holds in buf: F or B (forward or back), R or L (right or left), U or D (up or down), "-" for
// none; at most 4 bytes
static void Watch_Keys (const movetrail_t *t, char *buf)
{
	char	*p = buf;

	if (t->fwd)
		*p++ = t->fwd > 0 ? 'F' : 'B';
	if (t->side)
		*p++ = t->side > 0 ? 'R' : 'L';
	if (t->up)
		*p++ = t->up > 0 ? 'U' : 'D';
	if (p == buf)
		*p++ = '-';
	*p = 0;
}

// the trail entry t in buf: its position (from prev's when there is one), speed, type, ground, the command's heading
// (yaw) and its keys and buttons; "" for none. Returns its length
static size_t Watch_Entry (const movetrail_t *t, const movetrail_t *prev, char *buf, size_t size)
{
	double	v[3];
	char	keys[4];
	int		i;

	buf[0] = 0;
	if (!t)
		return 0;
	for (i = 0; i < 3; i++)
		v[i] = Watch_Whole (t->origin[i]) - (prev ? Watch_Whole (prev->origin[i]) : 0);
	Watch_Keys (t, keys);
	snprintf (buf, size, "%.0f,%.0f,%.0f,%.0f,%d,%d,%.0f,%s,%d", v[0], v[1], v[2], Watch_Whole (t->speed), t->type,
		t->ground, Watch_Whole (t->yaw), keys, t->buttons);
	return strlen (buf);
}

// the move.trail event after who's event why: the trail's entries of the last MOVEWATCH_TRAIL_MSEC, from the first one in
// which the player stepped to this frame's (which has one). When they do not fit, the oldest are left out (cut=1): the
// first one kept is then a step's, its position absolute
void Movewatch_Trail (const movewho_t *who, const char *why)
{
	const movewatch_t	*w = who->record;
	const movetrail_t	*t, *prev = NULL;
	char				keys[MOVEWATCH_KEYS], trail[WATCH_TRAIL_TEXT], entry[WATCH_ENTRY];
	size_t				lens[MOVEWATCH_TRAIL], rest = 0, len = 0;
	int					span, count, cut, i;
	unsigned			first;		// the oldest entry's frame (the count may wrap)

	if (!KPLOG_ON (LA_MOVE, LL_DEBUG))
		return;
	span = who->frame_msec > 0 ? MOVEWATCH_TRAIL_MSEC / who->frame_msec : MOVEWATCH_TRAIL;
	span = span < 1 ? 1 : span > MOVEWATCH_TRAIL ? MOVEWATCH_TRAIL : span;
	for (count = span; count > 1 && !Watch_Trailed (w, (int)((unsigned)who->frame - (unsigned)(count - 1))); count--)
		;
	first = (unsigned)who->frame - (unsigned)(count - 1);
	for (i = 0; i < count; i++)		// each entry's text as one after the first, with its ';'
	{
		t = Watch_Trailed (w, (int)(first + (unsigned)i));
		lens[i] = Watch_Entry (t, prev, entry, sizeof(entry)) + 1;
		rest += lens[i];
		if (t)
			prev = t;
	}
	i = 0;
	while (i < count - 1
		&& Watch_Entry (Watch_Trailed (w, (int)(first + (unsigned)i)), NULL, entry, sizeof(entry)) + rest - lens[i]
			>= sizeof(trail))
	{
		do		// the oldest entry, and the empty ones after it, left out
			rest -= lens[i++];
		while (i < count - 1 && !Watch_Trailed (w, (int)(first + (unsigned)i)));
	}
	cut = i > 0;
	first += (unsigned)i;
	count -= i;

	trail[0] = 0;
	for (i = 0, prev = NULL; i < count; i++)
	{
		t = Watch_Trailed (w, (int)(first + (unsigned)i));
		Watch_Entry (t, prev, entry, sizeof(entry));
		len += (size_t)snprintf (trail + len, sizeof(trail) - len, "%s%s", i ? ";" : "", entry);
		if (t)
			prev = t;
	}
	KPLOG (LA_MOVE, LL_DEBUG, "move.trail", "%s why=%s first_frame=%d entries=%d span_ms=%d frame_ms=%d cut=%d trail=%s",
		Movewatch_Keys (who, keys, sizeof(keys)), why, (int)first, count, count * who->frame_msec, who->frame_msec, cut,
		trail);
}

// the move.stuck event: the step that opened the episode, the player after it a (tr, the test where it ended); skipped:
// the episodes not logged before it
static void Watch_Stuck (const movewho_t *who, const movewatch_step_t *s, const watchafter_t *a, const trace_t *tr,
	int skipped)
{
	watchline_t	l;

	Watch_Who (&l, who);
	Watch_Add (&l, " skipped=%d", skipped);
	Watch_Player (&l, who, s, a);
	Watch_End (&l, who, s, tr);
	Watch_Traces (&l, who, s->traces, a->origin);
	Watch_Records (&l, s);
	KPLOG (LA_MOVE, LL_INFO, "move.stuck", "%s", Watch_Text (&l));
	Movewatch_Trail (who, "stuck");
}

// an episode opens with the step s, the player after it a (tr, the test where it ended): its event, unless one was
// logged less than MOVEWATCH_LOG_MSEC ago
static void Watch_Open (const movewho_t *who, const movewatch_step_t *s, const char *why, const watchafter_t *a,
	const trace_t *tr)
{
	movewatch_t	*w = who->record;
	int			skipped;

	w->why = why;
	w->steps = 1;
	w->msec = s->pm->cmd.msec;
	VectorCopy (a->origin, w->origin);
	w->total.episodes++;
	w->total.msec += w->msec;
	w->quiet = !KPLog_Limit (&w->stuck_limit, w->clock, MOVEWATCH_LOG_MSEC, &skipped);
	if (!w->quiet)
		Watch_Stuck (who, s, a, tr, skipped);
}

// the episode ends with the step s, the player after it a: its move.free event, when its start was logged
static void Watch_Free (const movewho_t *who, const movewatch_step_t *s, const watchafter_t *a)
{
	movewatch_t	*w = who->record;
	watchline_t	l;

	if (!w->quiet)
	{
		Watch_Who (&l, who);
		Watch_Add (&l, " step=%s type=%d steps=%d msec=%d", watch_ran[s->ran], s->pm->s.pm_type, w->steps, w->msec);
		Watch_At (&l, "stuck_at", w->origin);
		Watch_At (&l, "free_at", a->origin);
		KPLOG (LA_MOVE, LL_INFO, "move.free", "%s", Watch_Text (&l));
	}
	w->why = NULL;
}

qboolean Movewatch_Clips (int pm_type)
{
	return pm_type != PM_SPECTATOR && pm_type != PM_FREEZE;
}

qboolean Movewatch_Asks (int pm_type, qboolean asks)
{
	return asks && (pm_type < PM_DEAD || pm_type > PM_FREEZE);
}

// whether the step's command asks to move a player who can
static qboolean Watch_Asks (const movewatch_step_t *s)
{
	const usercmd_t	*cmd = &s->pm->cmd;

	return Movewatch_Asks (s->pm_type, cmd->forwardmove || cmd->sidemove || cmd->upmove);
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

// the sign of a command's move: -1, 0 or 1
static signed char Watch_Sign (int v)
{
	return (signed char)((v > 0) - (v < 0));
}

// this frame's trail entry: the step s, the player after it a, while move.trail can be written. The first step of a
// record (a new slot's, a level's first) empties the trail: each entry is given a frame of another entry
static void Watch_TrailAdd (const movewho_t *who, const movewatch_step_t *s, const watchafter_t *a)
{
	movewatch_t	*w = who->record;
	movetrail_t	*t;
	int			i;

	if (!w->ended)
		for (i = 0; i < MOVEWATCH_TRAIL; i++)
			w->trail[i].frame = i + 1;
	if (!KPLOG_ON (LA_MOVE, LL_DEBUG))
		return;
	t = &w->trail[(unsigned)who->frame % MOVEWATCH_TRAIL];
	t->frame = who->frame;
	VectorCopy (a->origin, t->origin);
	t->speed = Watch_Length (a->velocity);
	t->type = (unsigned char)s->pm->s.pm_type;
	t->ground = s->pm->groundentity != NULL;
	t->yaw = a->angles[YAW];
	t->fwd = Watch_Sign (s->pm->cmd.forwardmove);
	t->side = Watch_Sign (s->pm->cmd.sidemove);
	t->up = Watch_Sign (s->pm->cmd.upmove);
	t->buttons = s->pm->cmd.buttons;
}

// the move.set event when the step s started further than MOVEWATCH_SET_UNITS from where the player's last step ended;
// then where s ended (a) is kept for the next step
static void Watch_Set (const movewho_t *who, const movewatch_step_t *s, const watchafter_t *a)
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
		Watch_At (&l, "from", w->end);
		Watch_At (&l, "to", s->origin);
		Watch_Add (&l, " dist=%g frames=%d type=%d", Watch_Length (d), who->frame - w->end_frame, s->pm_type);
		Watch_Mode (&l, s);
		Watch_Add (&l, " skipped=%d", skipped);
		KPLOG (LA_MOVE, LL_DEBUG, "move.set", "%s", Watch_Text (&l));
		Movewatch_Trail (who, "set");
	}
	VectorCopy (a->origin, w->end);
	w->end_frame = who->frame;
	w->ended = true;
}

// the move.crash event when the step s (the player after it a) lost at least MOVEWATCH_CRASH_DROP of horizontal speed
// and stopped against something: the module's trace that stopped short, or a wall (pm->wall_collision)
static void Watch_Crash (const movewho_t *who, const movewatch_step_t *s, const watchafter_t *a)
{
	movewatch_t				*w = who->record;
	const movecode_trace_t	*stop = s->traces && s->traces->stopped ? &s->traces->stop : NULL;
	watchline_t				l;
	int						skipped;

	if (!KPLOG_ON (LA_MOVE, LL_DEBUG) || (!stop && !s->pm->wall_collision)
		|| Watch_HSpeed (s->velocity) - Watch_HSpeed (a->velocity) < MOVEWATCH_CRASH_DROP
		|| !KPLog_Limit (&w->crash_limit, w->clock, MOVEWATCH_LOG_MSEC, &skipped))
		return;
	Watch_Line (&l, who);
	Watch_Add (&l, " speed=%g>%g hspeed=%g>%g", Watch_Length (s->velocity), Watch_Length (a->velocity),
		Watch_HSpeed (s->velocity), Watch_HSpeed (a->velocity));
	if (stop)
		Watch_Vec (&l, "normal", stop->normal);
	else
		Watch_Add (&l, " normal=-");
	Watch_At (&l, "pos", a->origin);
	Watch_Add (&l, " type=%d", s->pm->s.pm_type);
	Watch_Mode (&l, s);
	Watch_Add (&l, " step=%s stop_ent=%d", watch_ran[s->ran], stop ? who->entity (stop->ent) : -1);
	if (stop)
		Watch_Ent (&l, who, "stop_ent", stop->ent);
	Watch_Add (&l, " skipped=%d", skipped);
	KPLOG (LA_MOVE, LL_DEBUG, "move.crash", "%s", Watch_Text (&l));
	Movewatch_Trail (who, "crash");
}

// the move.sample event, once every MOVEWATCH_SAMPLE_MSEC of the player's command time: the step s, the player after it a
static void Watch_Sample (const movewho_t *who, const movewatch_step_t *s, const watchafter_t *a)
{
	movewatch_t		*w = who->record;
	const pmove_t	*pm = s->pm;
	watchline_t		l;
	char			words[MOVEWATCH_WORDS];

	if (!KPLOG_ON (LA_MOVE, LL_DEBUG) || (int)((unsigned)w->clock - (unsigned)w->next_sample) < 0)
		return;
	w->next_sample = (int)((unsigned)w->clock + MOVEWATCH_SAMPLE_MSEC);
	Watch_Line (&l, who);
	Watch_At (&l, "pos", a->origin);
	Watch_Vec (&l, "vel", a->velocity);
	Watch_Add (&l, " speed=%g type=%d", Watch_Length (a->velocity), pm->s.pm_type);
	Watch_Mode (&l, s);
	Watch_Add (&l, " ground=%d ground_ent=%d pm_flags=%d waterlevel=%d msec=%d fwd=%d side=%d up=%d buttons=%d",
		pm->groundentity != NULL, who->entity (pm->groundentity), pm->s.pm_flags, pm->waterlevel, pm->cmd.msec,
		pm->cmd.forwardmove, pm->cmd.sidemove, pm->cmd.upmove, pm->cmd.buttons);
	Watch_Vec (&l, "angles", a->angles);
	Watch_Records (&l, s);
	if (s->local)
		Watch_Add (&l, " tele=%s", Movewatch_Words (s->local, words, sizeof(words)));
	KPLOG (LA_MOVE, LL_DEBUG, "move.sample", "%s", Watch_Text (&l));
}

// the move.tele event after each step with local words (the step s)
static void Watch_Telemetry (const movewho_t *who, const movewatch_step_t *s)
{
	char	keys[MOVEWATCH_KEYS], words[MOVEWATCH_WORDS];

	if (!s->local || !KPLOG_ON (LA_MOVE, LL_TRACE))
		return;
	KPLOG (LA_MOVE, LL_TRACE, "move.tele", "side=server %s msec=%d tele=%s", Movewatch_Keys (who, keys, sizeof(keys)),
		s->pm->cmd.msec, Movewatch_Words (s->local, words, sizeof(words)));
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
	movewatch_t		*w = who->record;
	pmove_t			*pm = s->pm;
	int				msec = pm->cmd.msec, i;
	const char		*why = NULL;
	qboolean		clips = Movewatch_Clips (s->pm_type), moved;
	watchafter_t	a;
	trace_t			tr;

	w->clock += msec;
	w->total.held += s->ran == MOVEWATCH_HELD;
	Watch_Pos (pm, s->step, false, a.origin);
	Watch_Pos (pm, s->step, true, a.velocity);
	for (i = 0; i < 3; i++)
		a.angles[i] = SHORT2ANGLE (pm->cmd.angles[i]);
	Watch_TrailAdd (who, s, &a);
	Watch_Set (who, s, &a);
	moved = a.origin[0] != s->origin[0] || a.origin[1] != s->origin[1] || a.origin[2] != s->origin[2];
	memset (&tr, 0, sizeof(tr));
	if (clips)
	{
		tr = Watch_Test (who, pm, a.origin, pm->mins, pm->maxs);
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
		Watch_Free (who, s, &a);
	else if (w->why)
	{
		w->steps++;
		w->msec += msec;
		w->total.msec += msec;
	}
	else if (why)
		Watch_Open (who, s, why, &a, &tr);
	Watch_Crash (who, s, &a);
	Watch_Sample (who, s, &a);
	Watch_Telemetry (who, s);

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
