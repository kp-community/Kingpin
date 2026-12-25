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
// then: a slot record names its connection by the slot's lastconnect and kpnp.id when it was written (read from
// svs.clients, as the game's unicast reads a slot), and a record of another connection reads as none. Whether a wide
// level can be served is the server's answer, given to SV_MoveWideBegin: nothing here asks the client code. Nothing here
// calls the error routine: every failure is a status (KP-RFC 0002, Section 6).

#include "server.h"
#include "../game/kp_move_wide.h"

// a client slot's wide position
typedef struct
{
	qboolean	set;			// the library gave the slot a position this level
	int			lastconnect;	// the connection it was given for: the slot's lastconnect and kpnp.id then
	uint32_t	conn;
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
} mw;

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
MW_SetPos
===============
*/
static int32_t KP_EXT_CALL MW_SetPos (int32_t client, const kp_move_wide_pos_t *pos)
{
	return KP_MOVE_WIDE_NOT_WIDE;
}

/*
===============
MW_Pmove
===============
*/
static int32_t KP_EXT_CALL MW_Pmove (int32_t client, kp_pmove_wide_t *pm, const kp_move_wide_world_t *world)
{
	return KP_MOVE_WIDE_NOT_WIDE;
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

A level starts, before the library's SpawnEntities: nothing declared, no slot's position kept, no Pmove call running.
The slots are made at the game's first level, as many as maxclients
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
	mw.spawning = false;
	mw.wide = false;
	memset (&mw.bounds, 0, sizeof(mw.bounds));
	mw.inside = false;
	mw.world = NULL;
}

/*
===============
SV_MoveWideSpawning
===============
*/
void SV_MoveWideSpawning (qboolean spawning)
{
	mw.spawning = spawning;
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
	return false;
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
