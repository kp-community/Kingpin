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
// sv_movewide.c: wide movement, the extension KP_DRAFT_MOVE_WIDE_1 that the server offers game libraries
// (game/kp_move_wide.h, whose comments are its rules).
//
// A library declares a level wide during its SpawnEntities, and then moves its players with 32-bit positions and
// velocities. Each client slot keeps the last wide position the library gave it, for the connection that held the slot
// then: a slot record names its connection by the slot's connection number when it was written (read from svs.clients,
// as the game's unicast reads a slot), and a record of another connection reads as none. Whether a wide level can be
// served is the server's answer, given to SV_MoveWideBegin: nothing here asks the client code. Nothing here calls the
// error routine: every failure is a status (KP-RFC 0002, Section 6).

#include "server.h"
#include "../qcommon/movelevel.h"
#include "../game/kp_move_wide.h"

// a client slot's wide position
typedef struct
{
	qboolean	set;			// the library gave the slot a position this level
	unsigned	connection;		// the connection it was given for (client_t.connection)
	pmwide_t	pos;
} mw_slot_t;

static struct
{
	qboolean				can_serve;	// SV_MoveWideBegin's answer: a wide level can be served now
	qboolean				spawning;	// the library's SpawnEntities runs
	qboolean				wide;		// the library declared the level wide
	kp_move_wide_level_t	bounds;		// the declaration's bounds, which only its line reads
	mw_slot_t				*slots;		// maxclients of them, for the game that runs; NULL until its first level
	int						numslots;
	qboolean				inside;		// a Pmove call runs: its world's callbacks may not call Pmove
	const kp_move_wide_world_t	*world;	// that call's world
	qboolean				bad_entity;	// that call's Trace gave an entity outside -1 to num_edicts - 1
} mw;

// the move reads a trace's surface through its flags only, at once, so one will do
static csurface_t	mw_surface;

_Static_assert (KP_MOVE_WIDE_MAXTOUCH == MAXTOUCH, "the library's touch list holds the move's");
_Static_assert (PM_FREEZE == 9, "the header's pm_type range ends at PM_FREEZE");
_Static_assert (PM_MODE_FIRST == 16 && PM_MODE_LAST == 255, "the header's pm_type range goes on with 16 to 255");

/*
===============
MW_DeclareLevel
===============
*/
static int32_t KP_EXT_CALL MW_DeclareLevel (const kp_move_wide_level_t *level)
{
	int		i;

	if (!mw.spawning)
		return KP_MOVE_WIDE_BAD_TIME;
	if (!level)
		return KP_MOVE_WIDE_BAD_VALUE;
	for (i = 0; i < 3; i++)
		if (level->mins[i] >= level->maxs[i] || level->mins[i] < -KP_MOVE_WIDE_BOUND
			|| level->maxs[i] > KP_MOVE_WIDE_BOUND)
			return KP_MOVE_WIDE_BAD_VALUE;
	if (!mw.can_serve)
		return KP_MOVE_WIDE_UNAVAILABLE;

	mw.wide = true;
	mw.bounds = *level;
	Com_DPrintf ("Wide movement: the level's players are expected from (%i %i %i) to (%i %i %i).\n",
		(int)level->mins[0], (int)level->mins[1], (int)level->mins[2], (int)level->maxs[0], (int)level->maxs[1],
		(int)level->maxs[2]);
	return KP_MOVE_WIDE_OK;
}

/*
===============
MW_Slot

The slot of client for the connection that holds it now: NULL unless client is from 0 below maxclients and the slot
holds a connection the library has accepted (ClientConnect returned true)
===============
*/
static mw_slot_t *MW_Slot (int32_t client)
{
	if (client < 0 || client >= mw.numslots || svs.clients[client].state < cs_connected)
		return NULL;
	return &mw.slots[client];
}

// whether slot's record was written for the connection that holds client's slot now
static qboolean MW_SameConnection (const mw_slot_t *slot, int client)
{
	return slot->connection == svs.clients[client].connection;
}

// the slot's wide position becomes *pos, for the connection that holds it now
static void MW_Keep (mw_slot_t *slot, int client, const pmwide_t *pos)
{
	slot->set = true;
	slot->connection = svs.clients[client].connection;
	slot->pos = *pos;
}

// the library's position and velocity as the engine's
static void MW_PosIn (const kp_move_wide_pos_t *pos, pmwide_t *w)
{
	memcpy (w->origin, pos->origin, sizeof(w->origin));
	memcpy (w->velocity, pos->velocity, sizeof(w->velocity));
}

/*
===============
MW_SetPos
===============
*/
static int32_t KP_EXT_CALL MW_SetPos (int32_t client, const kp_move_wide_pos_t *pos)
{
	mw_slot_t	*slot;
	pmwide_t	w;

	if (!mw.wide)
		return KP_MOVE_WIDE_NOT_WIDE;
	slot = MW_Slot (client);
	if (!slot)
		return KP_MOVE_WIDE_BAD_CLIENT;
	if (!pos)
		return KP_MOVE_WIDE_BAD_VALUE;

	MW_PosIn (pos, &w);
	MW_Keep (slot, client, &w);
	return KP_MOVE_WIDE_OK;
}

// the entity of a number a Trace gave: NULL for none, and for a number outside -1 to num_edicts - 1, which marks the
// call
static edict_t *MW_Entity (int32_t number)
{
	if (number == KP_MOVE_WIDE_NO_ENTITY)
		return NULL;
	if (number < 0 || number >= ge->num_edicts)
	{
		mw.bad_entity = true;
		return NULL;
	}
	return EDICT_NUM (number);
}

/*
===============
MW_Trace

pmove_t's trace during a Pmove call: the library's world's Trace, its record as a trace_t (the plane's normal and
distance: the move reads nothing else of it). A record the Trace leaves alone reads as nothing hit
===============
*/
static trace_t MW_Trace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	kp_move_wide_trace_t	rec;
	trace_t					tr;

	memset (&rec, 0, sizeof(rec));
	rec.fraction = 1;
	VectorCopy (end, rec.endpos);
	rec.entity = KP_MOVE_WIDE_NO_ENTITY;
	mw.world->Trace (mw.world->user, start, mins, maxs, end, &rec);

	memset (&tr, 0, sizeof(tr));
	tr.allsolid = rec.allsolid != 0;
	tr.startsolid = rec.startsolid != 0;
	tr.fraction = rec.fraction;
	VectorCopy (rec.endpos, tr.endpos);
	VectorCopy (rec.normal, tr.plane.normal);
	tr.plane.dist = rec.dist;
	mw_surface.flags = rec.surface_flags;
	tr.surface = &mw_surface;
	tr.contents = rec.contents;
	tr.ent = MW_Entity (rec.entity);
	return tr;
}

// the movement watch's tests during a Pmove call (movewatch.h): MW_Trace, but a bad entity does not mark the call, so that
// the watch cannot change the move's answer
static trace_t MW_WatchTrace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	qboolean	bad = mw.bad_entity;
	trace_t		tr = MW_Trace (start, mins, maxs, end);

	mw.bad_entity = bad;
	return tr;
}

// pmove_t's pointcontents during a Pmove call: the library's world's PointContents
static int MW_PointContents (vec3_t point)
{
	return mw.world->PointContents (mw.world->user, point);
}

// the statuses Pmove tests before it moves, in their order; OK to move
static int32_t MW_PmoveStatus (int32_t client, const kp_pmove_wide_t *pm, const kp_move_wide_world_t *move_world)
{
	if (!mw.wide)
		return KP_MOVE_WIDE_NOT_WIDE;
	if (mw.inside)
		return KP_MOVE_WIDE_BAD_TIME;
	if (client != -1 && !MW_Slot (client))
		return KP_MOVE_WIDE_BAD_CLIENT;
	if (!pm || !move_world || !move_world->Trace || !move_world->PointContents || pm->s.pm_type < PM_NORMAL
		|| (pm->s.pm_type > PM_FREEZE && pm->s.pm_type < PM_MODE_FIRST) || pm->s.pm_type > PM_MODE_LAST)
		return KP_MOVE_WIDE_BAD_VALUE;
	return KP_MOVE_WIDE_OK;
}

// the engine's move set up from the library's: the state but its position and velocity (*w's), the command, the world
static void MW_MoveIn (const kp_pmove_wide_t *in, pmove_t *p, pmwide_t *w)
{
	memset (p, 0, sizeof(*p));
	PM_SetType (&p->s, in->s.pm_type);
	p->s.pm_flags = in->s.pm_flags;
	p->s.pm_time = in->s.pm_time;
	p->s.gravity = in->s.gravity;
	memcpy (p->s.delta_angles, in->s.delta_angles, sizeof(p->s.delta_angles));
	p->s.runscale = in->s.runscale;
	MW_PosIn (&in->s.pos, w);

	p->cmd.msec = in->cmd.msec;
	p->cmd.buttons = in->cmd.buttons;
	memcpy (p->cmd.angles, in->cmd.angles, sizeof(p->cmd.angles));
	p->cmd.forwardmove = in->cmd.forwardmove;
	p->cmd.sidemove = in->cmd.sidemove;
	p->cmd.upmove = in->cmd.upmove;
	p->cmd.impulse = in->cmd.impulse;
	p->cmd.lightlevel = in->cmd.lightlevel;
	p->snapinitial = in->snapinitial != 0;
	p->trace = MW_Trace;
	p->pointcontents = MW_PointContents;
}

// the moved state and the outputs back into the library's move, entities as numbers
static void MW_MoveOut (const pmove_t *p, const pmwide_t *w, kp_pmove_wide_t *out)
{
	int		i;

	memcpy (out->s.pos.origin, w->origin, sizeof(out->s.pos.origin));
	memcpy (out->s.pos.velocity, w->velocity, sizeof(out->s.pos.velocity));
	out->s.pm_type = p->s.pm_type;
	out->s.pm_flags = p->s.pm_flags;
	out->s.pm_time = p->s.pm_time;
	out->s.gravity = p->s.gravity;
	memcpy (out->s.delta_angles, p->s.delta_angles, sizeof(out->s.delta_angles));
	out->s.runscale = p->s.runscale;

	out->numtouch = p->numtouch;
	for (i = 0; i < p->numtouch; i++)
		out->touchents[i] = (int32_t)NUM_FOR_EDICT (p->touchents[i]);
	VectorCopy (p->viewangles, out->viewangles);
	out->viewheight = p->viewheight;
	VectorCopy (p->mins, out->mins);
	VectorCopy (p->maxs, out->maxs);
	out->groundentity = p->groundentity ? (int32_t)NUM_FOR_EDICT (p->groundentity) : KP_MOVE_WIDE_NO_ENTITY;
	out->watertype = p->watertype;
	out->waterlevel = p->waterlevel;
	out->footsteptype = p->footsteptype;
	out->wall_collision = p->wall_collision;
}

// the step of a Pmove for client (-1: none) on the position and velocity in *w: the client's rounding, its slot's
// movement values and a copy of its slot's movement state record in *state (zeros for -1)
static void MW_StepFor (int32_t client, pmstep_t *step, pmwide_t *w, pmstate_t *state)
{
	memset (step, 0, sizeof(*step));
	memset (state, 0, sizeof(*state));
	step->snap_nearest = client >= 0 && svs.clients[client].snapfix;
	step->wide = w;
	if (client < 0)
		return;
	memcpy (step->values, svs.clients[client].movevalues, sizeof(step->values));
	*state = svs.clients[client].movestate;
}

/*
===============
MW_Pmove

The server's move in 32 bits through the library's world: the engine's, or the server's movement module while one is
loaded (movelevel.h). Rounding to the nearest eighth is the named client's own ("snp"), off for -1, for this call only,
and so are the movement values the module reads (KP_DRAFT_MOVE_VALUES_1): the named slot's, zeros for -1. The step
runs with a copy of the named slot's movement state record (KP_DRAFT_MOVE_STATE_1), kept only when the call answers OK;
with -1 it reads zeros and keeps nothing. The named client's step is watched for a stuck player (movewatch.h)
===============
*/
static int32_t KP_EXT_CALL MW_Pmove (int32_t client, kp_pmove_wide_t *pm, const kp_move_wide_world_t *move_world)
{
	pmove_t		p;
	pmwide_t	w;
	pmstep_t	step;
	pmstate_t	st;
	movewho_t	who;
	qboolean	snap;
	int32_t		status;

	status = MW_PmoveStatus (client, pm, move_world);
	if (status != KP_MOVE_WIDE_OK)
		return status;

	MW_MoveIn (pm, &p, &w);
	MW_StepFor (client, &step, &w, &st);
	if (client >= 0)
	{
		SV_MoveWho (&svs.clients[client], &who);
		who.trace = MW_WatchTrace;
	}
	snap = pm_snap_nearest;
	mw.inside = true;
	mw.world = move_world;
	mw.bad_entity = false;
	Movelevel_ServerStep (&p, &step, client >= 0 ? &st : NULL, client >= 0 ? &who : NULL);
	mw.inside = false;
	mw.world = NULL;
	pm_snap_nearest = snap;
	MW_MoveOut (&p, &w, pm);

	if (mw.bad_entity)
		return KP_MOVE_WIDE_BAD_VALUE;
	if (client >= 0)
	{
		MW_Keep (&mw.slots[client], client, &w);
		svs.clients[client].movestate = st;
	}
	return KP_MOVE_WIDE_OK;
}

static const kp_move_wide_draft1_t	mw_table = { MW_DeclareLevel, MW_SetPos, MW_Pmove };

/*
===============
SV_MoveWideRegister
===============
*/
void SV_MoveWideRegister (void)
{
	SV_RegisterExtension (KP_MOVE_WIDE_DRAFT1, &mw_table);
}

/*
===============
SV_MoveWideBegin

A level starts, and the library's SpawnEntities with it, the only time DeclareLevel is allowed: nothing declared, no
slot's position kept, no Pmove call running and no client's rounding set (a server error can long-jump out of a world
callback). The slots are made at the game's first level, as many as maxclients
===============
*/
void SV_MoveWideBegin (qboolean can_serve)
{
	if (!mw.slots)
	{
		mw.numslots = (int)maxclients->value;
		mw.slots = Z_Malloc (sizeof(mw_slot_t) * mw.numslots);
	}
	memset (mw.slots, 0, sizeof(mw_slot_t) * mw.numslots);
	mw.can_serve = can_serve;
	mw.spawning = true;
	mw.wide = false;
	memset (&mw.bounds, 0, sizeof(mw.bounds));
	mw.inside = false;
	mw.world = NULL;
	mw.bad_entity = false;
	pm_snap_nearest = false;
}

/*
===============
SV_MoveWideSpawned
===============
*/
void SV_MoveWideSpawned (void)
{
	mw.spawning = false;
}

/*
===============
SV_MoveWideLevel
===============
*/
qboolean SV_MoveWideLevel (void)
{
	return mw.wide;
}

/*
===============
SV_MoveWidePos
===============
*/
qboolean SV_MoveWidePos (int client, pmwide_t *out)
{
	const mw_slot_t	*slot;

	if (!mw.wide || client < 0 || client >= mw.numslots)
		return false;
	slot = &mw.slots[client];
	if (!slot->set || !MW_SameConnection (slot, client))
		return false;
	*out = slot->pos;
	return true;
}

/*
===============
SV_MoveWideShutdown

The game is shut down: the slots are freed and nothing is kept for the next game
===============
*/
void SV_MoveWideShutdown (void)
{
	if (mw.slots)
		Z_Free (mw.slots);
	memset (&mw, 0, sizeof(mw));
}
