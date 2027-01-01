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

#define WATCH_LINE	(KPLOG_LINE_MAX - 512)	// the longest event text: the rest of the log's line is for the event's name
#define WATCH_TRAIL_TEXT	(WATCH_LINE - MOVEWATCH_KEYS - 128)	// the longest trail= text; the rest is for other keys
#define WATCH_ENTRY	256			// the longest text of one trail entry: four numbers of a float's range, five short fields
#define WATCH_CUT	" cut=1"	// ends a text that did not fit: that field and all later ones are dropped

static const char	*const watch_ran[] = { "pmove", "module", "held" };	// by movewatch_ran_t
static const char	*const watch_solid[] = { "not", "trigger", "bbox", "bsp" };	// by solid_t
static const char	*const watch_stuck[] = { "-", "solid", "held", "blocked" };	// by movewatch_stuck_t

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

static void Watch_Add (watchline_t *line, const char *fmt, ...) KP_PRINTF (2, 3);

// appends formatted text to line, keeping room for WATCH_CUT; if it does not fit, appends nothing and marks line cut
static void Watch_Add (watchline_t *line, const char *fmt, ...)
{
	va_list	args;
	size_t	room = sizeof(line->text) - (sizeof(WATCH_CUT) - 1) - line->len;
	int		n;

	if (line->cut)
		return;
	va_start (args, fmt);
	n = vsnprintf (line->text + line->len, room, fmt, args);
	va_end (args);
	if (n < 0 || (size_t)n >= room)
	{
		line->text[line->len] = 0;
		line->cut = true;
		return;
	}
	line->len += (size_t)n;
}

// line's text, with WATCH_CUT appended if it was cut
static const char *Watch_Text (watchline_t *line)
{
	if (line->cut)
		memcpy (line->text + line->len, WATCH_CUT, sizeof(WATCH_CUT));
	return line->text;
}

static void Watch_Vec (watchline_t *line, const char *key, const float *v)
{
	Watch_Add (line, " %s=%g,%g,%g", key, v[0], v[1], v[2]);
}

// a player position, with enough digits to show eighths of a unit exactly
static void Watch_At (watchline_t *line, const char *key, const float *v)
{
	Watch_Add (line, " %s=%.12g,%.12g,%.12g", key, v[0], v[1], v[2]);
}

// a vector before and after the step, as before>after
static void Watch_Vecs (watchline_t *line, const char *key, const float *a, const float *b)
{
	Watch_Add (line, " %s=%g,%g,%g>%g,%g,%g", key, a[0], a[1], a[2], b[0], b[1], b[2]);
}

// count ints from v, comma-separated, in hex if hex is set; "-" when count is 0
static void Watch_Ints (watchline_t *line, const char *key, const int *v, int count, qboolean hex)
{
	int		i;

	Watch_Add (line, " %s=%s", key, count ? "" : "-");
	for (i = 0; i < count; i++)
		if (hex)
			Watch_Add (line, "%s%x", i ? "," : "", (unsigned)v[i]);
		else
			Watch_Add (line, "%s%d", i ? "," : "", v[i]);
}

const char *Movewatch_Keys (const movewatch_player_t *who, char *buf, size_t size)
{
	char	conn[16] = "";

	if (who->conn)
		snprintf (conn, sizeof(conn), " conn=%08x", who->conn);
	snprintf (buf, size, "slot=%d client=%s%s lev=%d sv_frame=%d", who->slot, KPLog_Q (who->name), conn, who->lev,
		who->frame);
	return buf;
}

// starts line afresh with who's keys
static void Watch_Begin (watchline_t *line, const movewatch_player_t *who)
{
	char	keys[MOVEWATCH_KEYS];

	line->len = 0;
	line->text[0] = 0;
	line->cut = false;
	Watch_Add (line, "%s", Movewatch_Keys (who, keys, sizeof(keys)));
}

// starts line afresh with who's keys, then the map, the episode's number and its reason
static void Watch_BeginEpisode (watchline_t *line, const movewatch_player_t *who)
{
	const movewatch_t	*w = who->record;

	Watch_Begin (line, who);
	Watch_Add (line, " map=%s episode=%d why=%s", KPLog_Q (who->map[0] ? who->map : "-"), w->total.episodes,
		watch_stuck[w->stuck_why]);
}

// adds ent's details under keys named <prefix>_...; the world is <prefix>_model=world only. Adds nothing for NULL,
// for an entity that is not the game's, or when who cannot describe one
static void Watch_Ent (watchline_t *line, const movewatch_player_t *who, const char *prefix, struct edict_s *ent)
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
		Watch_Add (line, " %s_model=world", prefix);
		return;
	}
	memset (&d, 0, sizeof(d));
	who->describe (ent, &d);
	d.model[sizeof(d.model) - 1] = 0;
	Watch_Add (line, " %s_model=%s", prefix, KPLog_Q (d.model[0] ? d.model : "-"));
	if (d.solid >= 0 && d.solid < (int)(sizeof(watch_solid) / sizeof(watch_solid[0])))
		Watch_Add (line, " %s_solid=%s", prefix, watch_solid[d.solid]);
	else
		Watch_Add (line, " %s_solid=%d", prefix, d.solid);
	Watch_Add (line, " %s_origin=%g,%g,%g %s_box=%g,%g,%g>%g,%g,%g", prefix, d.origin[0], d.origin[1], d.origin[2], prefix,
		d.absmin[0], d.absmin[1], d.absmin[2], d.absmax[0], d.absmax[1], d.absmax[2]);
	Watch_Add (line, " %s_owner=%d %s_svflags=0x%x %s_clipmask=0x%x %s_player=%d", prefix, d.owner, prefix,
		(unsigned)d.svflags, prefix, (unsigned)d.clipmask, prefix, d.player);
	if (!d.inuse)
		Watch_Add (line, " %s_inuse=0", prefix);
}

// the movement mode of the step's state record; "-" for none
static void Watch_Mode (watchline_t *line, const movewatch_step_t *s)
{
	if (s->state)
		Watch_Add (line, " mode=%d", s->state->mode);
	else
		Watch_Add (line, " mode=-");
}

// the step's movement values and state words, as the module declares them
static void Watch_Records (watchline_t *line, const movewatch_step_t *s)
{
	Watch_Ints (line, "values", s->step->values, s->values, false);
	Watch_Ints (line, "words", s->state ? s->state->words : NULL, s->state ? s->words : 0, true);
}

void Movewatch_Origin (const pmove_t *pm, const pmstep_t *step, vec3_t origin)
{
	int		i;

	for (i = 0; i < 3; i++)
		origin[i] = (step->wide ? step->wide->origin[i] : pm->s.origin[i]) * 0.125f;
}

// the player's position and velocity in units: from step->wide in a wide step, else from pm->s
static void Watch_Pos (const pmove_t *pm, const pmstep_t *step, vec3_t origin, vec3_t velocity)
{
	int		i;

	Movewatch_Origin (pm, step, origin);
	for (i = 0; i < 3; i++)
		velocity[i] = (step->wide ? step->wide->velocity[i] : pm->s.velocity[i]) * 0.125f;
}

// tests the box mins..maxs at origin against what is solid for this player
static trace_t Watch_Test (const movewatch_player_t *who, pmove_t *pm, const vec3_t origin, const vec3_t mins,
	const vec3_t maxs)
{
	vec3_t	o, a, b;

	VectorCopy (origin, o);
	VectorCopy (mins, a);
	VectorCopy (maxs, b);
	return who->trace ? who->trace (o, a, b, o) : pm->trace (o, a, b, o);
}

// whether one of the step's last traces ended at origin, to within an eighth of a unit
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

// adds one trace under keys named <prefix>_..., then its entity's details
static void Watch_Trace (watchline_t *line, const movewatch_player_t *who, const char *prefix, const movecode_trace_t *tr)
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
		Watch_Add (line, " %s_%s=%g,%g,%g", prefix, vecs[i].key, vecs[i].v[0], vecs[i].v[1], vecs[i].v[2]);
	Watch_Add (line, " %s_frac=%g %s_contents=0x%x %s_ent=%d", prefix, tr->fraction, prefix, tr->contents, prefix,
		who->entity (tr->ent));
	snprintf (key, sizeof(key), "%s_ent", prefix);
	Watch_Ent (line, who, key, tr->ent);
}

// adds the step's command and the player before and after it (a)
static void Watch_Player (watchline_t *line, const movewatch_player_t *who, const movewatch_step_t *s,
	const watchafter_t *a)
{
	const pmove_t	*pm = s->pm;

	Watch_Add (line, " step=%s type=%d>%d", watch_ran[s->ran], s->pm_type, pm->s.pm_type);
	Watch_Mode (line, s);
	Watch_Add (line, " msec=%d fwd=%d side=%d up=%d buttons=%d snap_nearest=%d", pm->cmd.msec, pm->cmd.forwardmove,
		pm->cmd.sidemove, pm->cmd.upmove, pm->cmd.buttons, s->step->snap_nearest != 0);
	Watch_Vec (line, "angles", a->angles);
	Watch_At (line, "from", s->origin);
	Watch_At (line, "to", a->origin);
	Watch_Vecs (line, "vel", s->velocity, a->velocity);
	Watch_Add (line, " ground=%d>%d ground_ent=%d pm_flags=%d>%d pm_time=%d>%d waterlevel=%d", s->ground,
		pm->groundentity != NULL, who->entity (pm->groundentity), s->pm_flags, pm->s.pm_flags, s->pm_time, pm->s.pm_time,
		pm->waterlevel);
	Watch_Vec (line, "mins", pm->mins);
	Watch_Vec (line, "maxs", pm->maxs);
}

// adds the test where the step ended (tr), and whether its start was clear in the player's old box and in its new one
static void Watch_End (watchline_t *line, const movewatch_player_t *who, const movewatch_step_t *s, const trace_t *tr)
{
	const movewatch_t	*w = who->record;
	trace_t				was, grown;

	if (w->has_box)
	{
		was = Watch_Test (who, s->pm, s->origin, w->mins, w->maxs);
		grown = Watch_Test (who, s->pm, s->origin, s->pm->mins, s->pm->maxs);
		Watch_Vec (line, "was_mins", w->mins);
		Watch_Vec (line, "was_maxs", w->maxs);
		Watch_Add (line, " from_clear=%d from_clear_newbox=%d", !was.startsolid, !grown.startsolid);
	}
	else
		Watch_Add (line, " was_mins=- was_maxs=- from_clear=- from_clear_newbox=-");
	Watch_Add (line, " solid=%d allsolid=%d contents=0x%x surface=%s ent=%d still_ms=%d", tr->startsolid != 0,
		tr->allsolid != 0, tr->contents, KPLog_Q (tr->surface && tr->surface->name[0] ? tr->surface->name : "-"),
		who->entity (tr->ent), w->still_msec);
	Watch_Ent (line, who, "ent", tr->ent);
}

// adds a summary of the traces the module made in this step
static void Watch_Traces (watchline_t *line, const movewatch_player_t *who, const movecode_traces_t *t, const vec3_t origin)
{
	if (!t)
	{
		Watch_Add (line, " traces=- to_traced=-");
		return;
	}
	Watch_Add (line, " traces=%d traces_startsolid=%d traces_allsolid=%d to_traced=%d stop=%d", t->traces, t->startsolid,
		t->allsolid, Watch_Traced (t, origin), t->stopped);
	if (t->traces)
		Watch_Trace (line, who, "last", &t->last);
	if (t->stopped)
		Watch_Trace (line, who, "stop", &t->stop);
}

// the trail entry of server frame frame; NULL if the player did not step in it
static const movewatch_trail_t *Watch_TrailEntry (const movewatch_t *w, int frame)
{
	const movewatch_trail_t	*t = &w->trail[(unsigned)frame % MOVEWATCH_TRAIL];

	return t->frame == frame ? t : NULL;
}

// v rounded to whole units, halves up
static double Watch_Whole (float v)
{
	return floor ((double)v + 0.5);
}

// writes trail entry t to buf and returns its length: position (relative to prev's, if given), speed, type, ground,
// and the player's heading, keys and buttons. Writes "" for a NULL t
static size_t Watch_EntryText (const movewatch_trail_t *t, const movewatch_trail_t *prev, char *buf, size_t size)
{
	double	v[3];
	int		i;

	buf[0] = 0;
	if (!t)
		return 0;
	for (i = 0; i < 3; i++)
		v[i] = Watch_Whole (t->origin[i]) - (prev ? Watch_Whole (prev->origin[i]) : 0);
	snprintf (buf, size, "%.0f,%.0f,%.0f,%.0f,%d,%d,%.0f,%s,%d", v[0], v[1], v[2], Watch_Whole (t->speed), t->type,
		t->ground, Watch_Whole (t->yaw), t->keys, t->buttons);
	return strlen (buf);
}

void Movewatch_Trail (const movewatch_player_t *who, const char *why)
{
	const movewatch_t	*w = who->record;
	const movewatch_trail_t	*t, *prev = NULL;
	char				keys[MOVEWATCH_KEYS], trail[WATCH_TRAIL_TEXT], entry[WATCH_ENTRY];
	size_t				lens[MOVEWATCH_TRAIL], rest = 0, len = 0;
	int					span, count, cut, i;
	unsigned			first;		// the oldest entry's server frame; unsigned, as the subtraction may wrap

	if (!KPLOG_ON (LA_MOVE, LL_DEBUG) || !w->has_end)
		return;
	span = who->frame_msec > 0 ? MOVEWATCH_TRAIL_MSEC / who->frame_msec : MOVEWATCH_TRAIL;
	span = span < 1 ? 1 : span > MOVEWATCH_TRAIL ? MOVEWATCH_TRAIL : span;
	for (count = span; count > 1 && !Watch_TrailEntry (w, (int)((unsigned)who->frame - (unsigned)(count - 1))); count--)
		;
	first = (unsigned)who->frame - (unsigned)(count - 1);
	for (i = 0; i < count; i++)		// measure each entry as a relative one, with its ';'
	{
		t = Watch_TrailEntry (w, (int)(first + (unsigned)i));
		lens[i] = Watch_EntryText (t, prev, entry, sizeof(entry)) + 1;
		rest += lens[i];
		if (t)
			prev = t;
	}
	i = 0;
	while (i < count - 1
		&& Watch_EntryText (Watch_TrailEntry (w, (int)(first + (unsigned)i)), NULL, entry, sizeof(entry)) + rest - lens[i]
			>= sizeof(trail))
	{
		do		// drop the oldest entry and any empty ones after it
			rest -= lens[i++];
		while (i < count - 1 && !Watch_TrailEntry (w, (int)(first + (unsigned)i)));
	}
	cut = i > 0;
	first += (unsigned)i;
	count -= i;

	trail[0] = 0;
	for (i = 0, prev = NULL; i < count; i++)
	{
		t = Watch_TrailEntry (w, (int)(first + (unsigned)i));
		Watch_EntryText (t, prev, entry, sizeof(entry));
		len += (size_t)snprintf (trail + len, sizeof(trail) - len, "%s%s", i ? ";" : "", entry);
		if (t)
			prev = t;
	}
	KPLOG (LA_MOVE, LL_DEBUG, "move.trail", "%s why=%s first_frame=%d entries=%d span_ms=%d frame_ms=%d cut=%d trail=%s",
		Movewatch_Keys (who, keys, sizeof(keys)), why, (int)first, count, count * who->frame_msec, who->frame_msec, cut,
		trail);
}

// logs move.stuck for the step s that opened an episode (a: the player after it; tr: the test where it ended);
// skipped: episodes the rate limit left out before it
static void Watch_Stuck (const movewatch_player_t *who, const movewatch_step_t *s, const watchafter_t *a, const trace_t *tr,
	int skipped)
{
	watchline_t	line;

	Watch_BeginEpisode (&line, who);
	Watch_Add (&line, " skipped=%d", skipped);
	Watch_Player (&line, who, s, a);
	Watch_End (&line, who, s, tr);
	Watch_Traces (&line, who, s->traces, a->origin);
	Watch_Records (&line, s);
	KPLOG (LA_MOVE, LL_INFO, "move.stuck", "%s", Watch_Text (&line));
	Movewatch_Trail (who, "stuck");
}

// opens an episode at step s and logs move.stuck, unless the rate limit skips it
static void Watch_Open (const movewatch_player_t *who, const movewatch_step_t *s, movewatch_stuck_t why,
	const watchafter_t *a, const trace_t *tr)
{
	movewatch_t	*w = who->record;
	int			skipped;

	w->stuck_why = why;
	w->stuck_steps = 1;
	w->stuck_msec = s->pm->cmd.msec;
	VectorCopy (a->origin, w->stuck_origin);
	w->total.episodes++;
	w->total.msec += w->stuck_msec;
	w->stuck_quiet = !KPLog_Limit (&w->stuck_limit, w->clock, MOVEWATCH_LOG_MSEC, &skipped);
	if (!w->stuck_quiet)
		Watch_Stuck (who, s, a, tr, skipped);
}

// ends the episode at step s and logs move.free, if its move.stuck was logged
static void Watch_Free (const movewatch_player_t *who, const movewatch_step_t *s, const watchafter_t *a)
{
	movewatch_t	*w = who->record;
	watchline_t	line;

	if (!w->stuck_quiet)
	{
		Watch_BeginEpisode (&line, who);
		Watch_Add (&line, " step=%s type=%d steps=%d msec=%d", watch_ran[s->ran], s->pm->s.pm_type, w->stuck_steps,
			w->stuck_msec);
		Watch_At (&line, "stuck_at", w->stuck_origin);
		Watch_At (&line, "free_at", a->origin);
		KPLOG (LA_MOVE, LL_INFO, "move.free", "%s", Watch_Text (&line));
	}
	w->stuck_why = MOVEWATCH_NOT_STUCK;
}

qboolean Movewatch_Clips (int pm_type)
{
	return pm_type != PM_SPECTATOR && pm_type != PM_FREEZE;
}

qboolean Movewatch_Asks (int pm_type, qboolean asks)
{
	return asks && (pm_type < PM_DEAD || pm_type > PM_FREEZE);
}

movewatch_stuck_t Movewatch_Why (int *still_msec, int msec, qboolean asks, qboolean moved, qboolean solid,
	qboolean held)
{
	*still_msec = asks && !moved ? *still_msec + msec : 0;
	if (solid)
		return MOVEWATCH_STUCK_SOLID;
	if (held)
		return MOVEWATCH_STUCK_HELD;
	return *still_msec >= MOVEWATCH_BLOCKED_MSEC ? MOVEWATCH_STUCK_BLOCKED : MOVEWATCH_NOT_STUCK;
}

qboolean Movewatch_Ends (movewatch_stuck_t open, movewatch_stuck_t why, qboolean moved, qboolean clips)
{
	return open != MOVEWATCH_NOT_STUCK && why == MOVEWATCH_NOT_STUCK
		&& (moved || !clips || open != MOVEWATCH_STUCK_BLOCKED);
}

const char *Movewatch_StuckName (movewatch_stuck_t why)
{
	return watch_stuck[why];
}

// whether the step's command asks to move and the player's type lets it
static qboolean Watch_Asks (const movewatch_step_t *s)
{
	const usercmd_t	*cmd = &s->pm->cmd;

	return Movewatch_Asks (s->pm_type, cmd->forwardmove || cmd->sidemove || cmd->upmove);
}

static float Watch_Length (const vec3_t v)
{
	return sqrtf (DotProduct (v, v));
}

// a horizontal speed
static float Watch_HSpeed (const vec3_t v)
{
	return sqrtf (v[0] * v[0] + v[1] * v[1]);
}

// writes to keys (4 bytes) the directions cmd asks for: F or B, R or L, U or D; "-" for none
static void Watch_MoveKeys (const usercmd_t *cmd, char *keys)
{
	char	*p = keys;

	if (cmd->forwardmove)
		*p++ = cmd->forwardmove > 0 ? 'F' : 'B';
	if (cmd->sidemove)
		*p++ = cmd->sidemove > 0 ? 'R' : 'L';
	if (cmd->upmove)
		*p++ = cmd->upmove > 0 ? 'U' : 'D';
	if (p == keys)
		*p++ = '-';
	*p = 0;
}

// stores step s as this server frame's trail entry, if move.trail is being logged. On a record's first step it first
// marks every entry empty, by giving each a frame number that its place in the trail cannot hold
static void Watch_TrailAdd (const movewatch_player_t *who, const movewatch_step_t *s, const watchafter_t *a)
{
	movewatch_t	*w = who->record;
	movewatch_trail_t	*t;
	int			i;

	if (!w->has_end)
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
	// the heading the player turns to (PM_ClampAngles): the command's yaw plus the game's turn
	t->yaw = SHORT2ANGLE ((short)(s->pm->cmd.angles[YAW] + s->pm->s.delta_angles[YAW]));
	Watch_MoveKeys (&s->pm->cmd, t->keys);
	t->buttons = s->pm->cmd.buttons;
}

// logs move.set if step s started more than MOVEWATCH_SET_UNITS from where the last step ended; then remembers where
// s ended
static void Watch_Set (const movewatch_player_t *who, const movewatch_step_t *s, const watchafter_t *a)
{
	movewatch_t	*w = who->record;
	watchline_t	line;
	vec3_t		d;
	int			skipped;

	VectorSubtract (s->origin, w->end, d);
	if (w->has_end && KPLOG_ON (LA_MOVE, LL_DEBUG) && DotProduct (d, d) > MOVEWATCH_SET_UNITS * MOVEWATCH_SET_UNITS
		&& KPLog_Limit (&w->set_limit, w->clock, MOVEWATCH_LOG_MSEC, &skipped))
	{
		Watch_Begin (&line, who);
		Watch_At (&line, "from", w->end);
		Watch_At (&line, "to", s->origin);
		Watch_Add (&line, " dist=%g frames=%d type=%d", Watch_Length (d), who->frame - w->end_frame, s->pm_type);
		Watch_Mode (&line, s);
		Watch_Add (&line, " skipped=%d", skipped);
		KPLOG (LA_MOVE, LL_DEBUG, "move.set", "%s", Watch_Text (&line));
		Movewatch_Trail (who, "set");
	}
	VectorCopy (a->origin, w->end);
	w->end_frame = who->frame;
	w->has_end = true;
}

// logs move.crash if step s lost MOVEWATCH_CRASH_DROP or more of horizontal speed and was stopped by one of the
// module's traces or by a wall
static void Watch_Crash (const movewatch_player_t *who, const movewatch_step_t *s, const watchafter_t *a)
{
	movewatch_t				*w = who->record;
	const movecode_trace_t	*stop = s->traces && s->traces->stopped ? &s->traces->stop : NULL;
	watchline_t				line;
	int						skipped;

	if (!KPLOG_ON (LA_MOVE, LL_DEBUG) || (!stop && !s->pm->wall_collision)
		|| Watch_HSpeed (s->velocity) - Watch_HSpeed (a->velocity) < MOVEWATCH_CRASH_DROP
		|| !KPLog_Limit (&w->crash_limit, w->clock, MOVEWATCH_LOG_MSEC, &skipped))
		return;
	Watch_Begin (&line, who);
	Watch_Add (&line, " speed=%g>%g hspeed=%g>%g", Watch_Length (s->velocity), Watch_Length (a->velocity),
		Watch_HSpeed (s->velocity), Watch_HSpeed (a->velocity));
	if (stop)
		Watch_Vec (&line, "normal", stop->normal);
	else
		Watch_Add (&line, " normal=-");
	Watch_At (&line, "pos", a->origin);
	Watch_Add (&line, " type=%d", s->pm->s.pm_type);
	Watch_Mode (&line, s);
	Watch_Add (&line, " step=%s stop_ent=%d", watch_ran[s->ran], stop ? who->entity (stop->ent) : -1);
	if (stop)
		Watch_Ent (&line, who, "stop_ent", stop->ent);
	Watch_Add (&line, " skipped=%d", skipped);
	KPLOG (LA_MOVE, LL_DEBUG, "move.crash", "%s", Watch_Text (&line));
	Movewatch_Trail (who, "crash");
}

// logs move.sample once every MOVEWATCH_SAMPLE_MSEC of the player's command time
static void Watch_Sample (const movewatch_player_t *who, const movewatch_step_t *s, const watchafter_t *a)
{
	movewatch_t		*w = who->record;
	const pmove_t	*pm = s->pm;
	watchline_t		line;

	if (!KPLOG_ON (LA_MOVE, LL_DEBUG) || KPLog_Before (w->clock, w->next_sample))
		return;
	w->next_sample = w->clock + MOVEWATCH_SAMPLE_MSEC;
	Watch_Begin (&line, who);
	Watch_At (&line, "pos", a->origin);
	Watch_Vec (&line, "vel", a->velocity);
	Watch_Add (&line, " speed=%g type=%d", Watch_Length (a->velocity), pm->s.pm_type);
	Watch_Mode (&line, s);
	Watch_Add (&line, " ground=%d ground_ent=%d pm_flags=%d waterlevel=%d msec=%d fwd=%d side=%d up=%d buttons=%d",
		pm->groundentity != NULL, who->entity (pm->groundentity), pm->s.pm_flags, pm->waterlevel, pm->cmd.msec,
		pm->cmd.forwardmove, pm->cmd.sidemove, pm->cmd.upmove, pm->cmd.buttons);
	Watch_Vec (&line, "angles", a->angles);
	Watch_Records (&line, s);
	KPLOG (LA_MOVE, LL_DEBUG, "move.sample", "%s", Watch_Text (&line));
}

void Movewatch_Before (movewatch_step_t *s, pmove_t *pm, const pmstep_t *step, const pmstate_t *state)
{
	memset (s, 0, sizeof(*s));
	s->pm = pm;
	s->step = step;
	s->state = state;
	Watch_Pos (pm, step, s->origin, s->velocity);
	s->pm_type = pm->s.pm_type;
	s->pm_flags = pm->s.pm_flags;
	s->pm_time = pm->s.pm_time;
	s->ground = pm->groundentity != NULL;
}

void Movewatch_After (const movewatch_player_t *who, const movewatch_step_t *s)
{
	movewatch_t		*w = who->record;
	pmove_t			*pm = s->pm;
	int				msec = pm->cmd.msec, i;
	movewatch_stuck_t	why = MOVEWATCH_NOT_STUCK;
	qboolean		clips = Movewatch_Clips (s->pm_type), moved;
	watchafter_t	a;
	trace_t			tr;

	w->clock += msec;
	w->total.held += s->ran == MOVEWATCH_HELD;
	Watch_Pos (pm, s->step, a.origin, a.velocity);
	for (i = 0; i < 3; i++)
		a.angles[i] = SHORT2ANGLE (pm->cmd.angles[i]);
	Watch_TrailAdd (who, s, &a);
	Watch_Set (who, s, &a);
	moved = a.origin[0] != s->origin[0] || a.origin[1] != s->origin[1] || a.origin[2] != s->origin[2];
	memset (&tr, 0, sizeof(tr));
	if (clips)
	{
		tr = Watch_Test (who, pm, a.origin, pm->mins, pm->maxs);
		why = Movewatch_Why (&w->still_msec, msec, Watch_Asks (s), moved, tr.startsolid || tr.allsolid,
			s->ran == MOVEWATCH_HELD);
	}
	else
		w->still_msec = 0;

	if (Movewatch_Ends (w->stuck_why, why, moved, clips))
		Watch_Free (who, s, &a);
	else if (w->stuck_why != MOVEWATCH_NOT_STUCK)
	{
		w->stuck_steps++;
		w->stuck_msec += msec;
		w->total.msec += msec;
	}
	else if (why != MOVEWATCH_NOT_STUCK)
		Watch_Open (who, s, why, &a, &tr);
	Watch_Crash (who, s, &a);
	Watch_Sample (who, s, &a);

	w->has_box = clips;
	VectorCopy (pm->mins, w->mins);
	VectorCopy (pm->maxs, w->maxs);
}

void Movewatch_Level (movewatch_t *w)
{
	movewatch_totals_t	total = w->total;

	memset (w, 0, sizeof(*w));
	w->total = total;
}
