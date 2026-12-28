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
 * sv_antilag.c: lag compensation for instant-hit shots, as kpded2 does it (sv_antilag): for the length of a player's
 * shot trace, the other players are put back where that player saw them.
 *
 * Every game frame records the box of each player entity (1 to maxclients, bots included). A point MASK_SHOT trace from
 * a living player whose clock is set moves the other players to their boxes at that player's shot time, and the end of
 * the trace puts them back.
 */
#include <limits.h>
#include "server.h"
#include "sv_lagcore.h"

#define ANTILAG_DEFAULT_CAP		500		// ms, for sv_antilag 1

_Static_assert ((LAG_HISTORY - 1) * (1000 / SV_FPS_MAX) >= ANTILAG_DEFAULT_CAP, "the default cap holds at every frame rate");

typedef struct
{
	laghistory_t	history;
	lagclock_t		clock;
	lagbox_t		now;					// the body a moved player has now, while a trace has him rewound
	qboolean		moved;					// set to his rewound box for the current trace
	qboolean		unlinked;				// taken out of the world for the current trace: not there at the shot time
	int				interval;				// ms between the frames his client is sent (SV_AntilagAck)
} antilag_t;

static cvar_t		*sv_antilag;
static cvar_t		*game_antilag;			// the game library's own antilag cvar, NULL when it has none
static qboolean		game_antilag_looked;	// game_antilag looked up on this level
static antilag_t	antilag[MAX_CLIENTS];	// player entity n is antilag[n - 1]

// the number of player entities, 1 to this
static int SV_AntilagPlayers (void)
{
	int		n;

	n = (int)maxclients->value;
	return n > MAX_CLIENTS ? MAX_CLIENTS : n;
}

// sv.time as the history's time, or -1 past the times an int holds (some 24 days on one level): nothing is rewound then
static int SV_AntilagNow (void)
{
	return sv.time > (unsigned)INT_MAX ? -1 : (int)sv.time;
}

// the record of a player entity, NULL for any other entity
static antilag_t *SV_AntilagSlot (const edict_t *ent)
{
	int		n;

	if (!ent)
		return NULL;
	n = (int)NUM_FOR_EDICT(ent);
	if (n < 1 || n > SV_AntilagPlayers ())
		return NULL;
	return &antilag[n - 1];
}

void SV_AntilagInit (void)
{
	sv_antilag = Cvar_Get ("sv_antilag", "1", CVAR_SERVERINFO);
	SV_AntilagClear ();
}

void SV_AntilagClear (void)
{
	int		i;

	for (i = 0 ; i < MAX_CLIENTS ; i++)
	{
		SV_LagClear (&antilag[i].history);
		SV_LagClockClear (&antilag[i].clock);
		antilag[i].interval = SV_BASE_MSEC;
		antilag[i].moved = antilag[i].unlinked = false;
	}
	game_antilag = NULL;
	game_antilag_looked = false;
}

// ent's record at time: its box, its angles and its shape
static void SV_AntilagTake (const edict_t *ent, int time, lagbox_t *box)
{
	box->time = time;
	VectorCopy (ent->s.origin, box->origin);
	VectorCopy (ent->mins, box->mins);
	VectorCopy (ent->maxs, box->maxs);
	VectorCopy (ent->s.angles, box->angles);
	box->shape = *SV_EntityShapeRecord ((int)NUM_FOR_EDICT (ent));
}

// ent given the body of a record: its box, its angles and its shape (not linked)
static void SV_AntilagPut (edict_t *ent, const lagbox_t *box)
{
	VectorCopy (box->origin, ent->s.origin);
	VectorCopy (box->mins, ent->mins);
	VectorCopy (box->maxs, ent->maxs);
	VectorCopy (box->angles, ent->s.angles);
	SV_SetEntityShape ((int)NUM_FOR_EDICT (ent), &box->shape);
}

static void SV_AntilagRecordPlayer (antilag_t *lag, const edict_t *ent, int now)
{
	qboolean	event, flag;
	lagbox_t	box;

	if (!ent->inuse)
	{
		SV_LagBreak (&lag->history);
		SV_LagClockClear (&lag->clock);
		return;
	}
	if (!ent->client || ent->solid == SOLID_NOT)
	{
		SV_LagBreak (&lag->history);
		return;
	}
	event = ent->s.event == EV_PLAYER_TELEPORT || ent->s.event == EV_OTHER_TELEPORT;
	flag = (ent->client->ps.pmove.pm_flags & PMF_TIME_TELEPORT) != 0;
	SV_LagTeleport (&lag->history, event, flag);
	SV_AntilagTake (ent, now, &box);
	SV_LagRecord (&lag->history, &box);
}

void SV_AntilagRecord (void)
{
	int		i, n, now;

	now = SV_AntilagNow ();
	if (sv.state != ss_game || now < 0)
		return;
	n = SV_AntilagPlayers ();
	for (i = 1 ; i <= n ; i++)
		SV_AntilagRecordPlayer (&antilag[i - 1], EDICT_NUM(i), now);
}

void SV_AntilagAck (edict_t *player, int acked, int interval)
{
	antilag_t	*lag;

	lag = SV_AntilagSlot (player);
	if (!lag)
		return;
	SV_LagAck (&lag->clock, acked);
	if (acked >= 0)
		lag->interval = interval > 0 ? interval : SV_BASE_MSEC;
}

void SV_AntilagThink (edict_t *player, int msec)
{
	antilag_t	*lag;

	lag = SV_AntilagSlot (player);
	if (lag)
		SV_LagThink (&lag->clock, lag->interval, msec);
}

// ms, the furthest back a shot can reach: the frames a client sent 10 a second can acknowledge, within the history
static int SV_AntilagReach (void)
{
	int		acked, held;

	acked = (UPDATE_BACKUP - 1) * SV_BASE_MSEC;
	held = (LAG_HISTORY - 1) * svs.frame_msec;
	return acked < held ? acked : held;
}

// how far back a shot reaches, in ms; a value above the reach works as the reach, said once per change
static int SV_AntilagCap (void)
{
	int		cap, reach;

	reach = SV_AntilagReach ();
	if (sv_antilag->value > reach)
	{
		if (sv_antilag->modified)
			Com_Printf ("sv_antilag %s is above the maximum: it works as %i\n", sv_antilag->string, reach);
		cap = reach;
	}
	else
	{
		cap = (int)sv_antilag->value;
		if (cap == 1)
			cap = ANTILAG_DEFAULT_CAP;
	}
	sv_antilag->modified = false;
	return cap;
}

// true while the game library's own antilag cvar is on; looked up at the first shot of a level
static qboolean SV_AntilagGameOwn (void)
{
	if (!game_antilag_looked)
	{
		game_antilag_looked = true;
		game_antilag = Cvar_FindVar ("antilag");
		if (game_antilag && game_antilag->value)
			Com_Printf ("The game's own antilag is on: sv_antilag does nothing while it stays on\n");
	}
	return game_antilag && game_antilag->value;
}

static qboolean SV_AntilagIsPoint (const vec3_t mins, const vec3_t maxs)
{
	return !mins[0] && !mins[1] && !mins[2] && !maxs[0] && !maxs[1] && !maxs[2];
}

// the time the shooter's trace sees the other players at, or -1 when it is not a compensated shot
static int SV_AntilagShotTime (const edict_t *shooter, const vec3_t mins, const vec3_t maxs, int contentmask)
{
	antilag_t	*lag;
	int			now;

	if (!(sv_antilag->value >= 1))		// off (a value that is not a number too)
		return -1;
	if ((contentmask & MASK_SHOT) != MASK_SHOT || !SV_AntilagIsPoint (mins, maxs))
		return -1;
	lag = SV_AntilagSlot (shooter);
	if (!lag || (shooter->svflags & SVF_DEADMONSTER))
		return -1;
	now = SV_AntilagNow ();
	if (sv.state != ss_game || now < 0 || SV_AntilagGameOwn ())
		return -1;
	return SV_LagShotTime (&lag->clock, now, UPDATE_BACKUP * lag->interval, SV_AntilagCap ());
}

// whether start is inside the body of record box: its shape by an exact position test when it collides as one (a
// shape, ent's solid SOLID_BBOX or SOLID_TRIGGER and finite angles, as SV_EntityShape decides), else its box
static qboolean SV_AntilagInside (const edict_t *ent, const lagbox_t *box, const vec3_t start)
{
	static const cmshape_t	point = { NULL, 0 };

	if (box->shape.kind == CM_ENTSHAPE_NONE || (ent->solid != SOLID_BBOX && ent->solid != SOLID_TRIGGER)
		|| !isfinite (box->angles[0]) || !isfinite (box->angles[1]) || !isfinite (box->angles[2]))
		return SV_LagBoxContains (box, start);
	return CM_EntityShapeTrace (start, start, &point, &box->shape, box->origin, box->angles, MASK_ALL).startsolid;
}

static qboolean SV_AntilagSameShape (const cmentshape_t *a, const cmentshape_t *b)
{
	int		i;

	if (a->kind != b->kind)
		return false;
	for (i = 0 ; i < 3 ; i++)
	{
		if (a->mins[i] != b->mins[i] || a->maxs[i] != b->maxs[i])
			return false;
	}
	return true;
}

/*
==================
SV_AntilagShapeSkip

Whether the shot leaves the player where he is: it starts inside the body of record box, or that body is the one he
has now. When the record or the player has a shape, the start is tested against the shape exactly and the angles and
the shape are compared too; otherwise the start is tested against the box's bounds.
==================
*/
static qboolean SV_AntilagShapeSkip (edict_t *ent, lagbox_t *box, const vec3_t start)
{
	const cmentshape_t	*now;
	qboolean			shaped;

	now = SV_EntityShapeRecord ((int)NUM_FOR_EDICT (ent));
	shaped = box->shape.kind != CM_ENTSHAPE_NONE || now->kind != CM_ENTSHAPE_NONE;
	if (shaped ? SV_AntilagInside (ent, box, start) : SV_LagBoxContains (box, start))
		return true;
	if (!VectorCompare (box->origin, ent->s.origin) || !VectorCompare (box->mins, ent->mins)
		|| !VectorCompare (box->maxs, ent->maxs))
		return false;
	return !shaped || (VectorCompare (box->angles, ent->s.angles) && SV_AntilagSameShape (&box->shape, now));
}

// puts one player where he was at time for the trace from start; true when he was moved or taken out
static qboolean SV_AntilagMove (antilag_t *lag, edict_t *ent, const vec3_t start, int time)
{
	lagbox_t	box;

	if (!ent->inuse || ent->solid == SOLID_NOT || !ent->area.prev)
		return false;
	if (!SV_LagBoxAt (&lag->history, time, &box))
	{
		SV_UnlinkEdict (ent);
		lag->unlinked = true;
		return true;
	}
	if (SV_AntilagShapeSkip (ent, &box, start))
		return false;
	SV_AntilagTake (ent, SV_AntilagNow (), &lag->now);
	SV_AntilagPut (ent, &box);
	SV_LinkEdict (ent);
	lag->moved = true;
	return true;
}

qboolean SV_AntilagBegin (edict_t *shooter, const vec3_t start, const vec3_t mins, const vec3_t maxs, int contentmask)
{
	int			i, n, time;
	qboolean	rewound;

	time = SV_AntilagShotTime (shooter, mins, maxs, contentmask);
	if (time < 0)
		return false;
	rewound = false;
	n = SV_AntilagPlayers ();
	for (i = 1 ; i <= n ; i++)
	{
		edict_t	*ent = EDICT_NUM(i);

		if (ent != shooter && SV_AntilagMove (&antilag[i - 1], ent, start, time))
			rewound = true;
	}
	return rewound;
}

// puts one player back; a hit on his rewound body is moved onto his body where it is now (plane.dist of an entity hit
// is relative to the entity's origin, so it holds for both)
static void SV_AntilagRestore (antilag_t *lag, edict_t *ent, trace_t *trace)
{
	vec3_t	offset;

	if (lag->moved)
	{
		if (trace->ent == ent)
		{
			VectorSubtract (lag->now.origin, ent->s.origin, offset);
			VectorAdd (trace->endpos, offset, trace->endpos);
		}
		SV_AntilagPut (ent, &lag->now);
	}
	SV_LinkEdict (ent);
	lag->moved = lag->unlinked = false;
}

void SV_AntilagEnd (trace_t *trace)
{
	int		i, n;

	n = SV_AntilagPlayers ();
	for (i = 1 ; i <= n ; i++)
	{
		if (antilag[i - 1].moved || antilag[i - 1].unlinked)
			SV_AntilagRestore (&antilag[i - 1], EDICT_NUM(i), trace);
	}
}
