/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

#define KPLOG_AREA	LA_CLIENT		// this file's prints are in this log area (qcommon.h, kplog.h)
#include "client.h"

/*
===================
CL_CheckPredictionError
===================
*/
void CL_CheckPredictionError (void)
{
	int		delta[3];
	int		len;
	frame_t	*oldframe;

	if (!cl_predict->value || (cl.frame.playerstate.pmove.pm_flags & PMF_NO_PREDICTION))
		return;

	len = CL_PredictCheck (&cl.pred, cls.netchan.incoming_acknowledged, cl.frame.playerstate.pmove.origin, delta);
	if (len <= PRED_TELEPORT)
	{
		if (cl_showmiss->value && (delta[0] || delta[1] || delta[2]) )
			Com_Printf ("prediction miss on %i: %i %i %i\n", cl.frame.serverframe,
			delta[0], delta[1], delta[2]);

		if (len)
			CL_NetStats_PredictionMiss (len);		// net.window (cl_netstats.c)
	}

	oldframe = &cl.frames[(cl.frame.serverframe - 1) & UPDATE_MASK];
	if (oldframe->serverframe == cl.frame.serverframe - 1 && (oldframe->playerstate.pmove.pm_flags & PMF_NO_PREDICTION))
		CL_PredictClearError (&cl.pred);
}


#define TRACE_SKIP_MAX	8

// what stops the clip against the entities and what it leaves out
typedef struct
{
	int		mask;					// contents the solid entities stop the trace at
	int		ignore;					// entity number left out (the local player, the shooter); 0 = none
	int		skip[TRACE_SKIP_MAX];	// more entity numbers left out
	int		num_skip;
} entclip_t;

// true when the clip leaves out the entity with this number
static qboolean CL_ClipLeavesOut (const entclip_t *clip, int number)
{
	int		i;

	if (number == clip->ignore)
		return true;
	for (i = 0 ; i < clip->num_skip ; i++)
	{
		if (number == clip->skip[i])
			return true;
	}
	return false;
}

/*
====================
CL_ClipMoveToEntities

Clips the trace against the solid entities, under the contents mask given and leaving out the entity numbered ignore
and those in the skip list.
====================
*/
static void CL_ClipMoveToEntities ( vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, const entclip_t *clip, trace_t *tr )
{
	int			i, x, zd, zu;
	trace_t		trace;
	int			headnode;
	float		*angles;
	entity_state_t	*ent;
	int			num;
	cmodel_t		*cmodel;
	vec3_t		bmins, bmaxs;

	for (i=0 ; i<cl.frame.num_entities ; i++)
	{
		num = (cl.frame.parse_entities + i)&(MAX_PARSE_ENTITIES-1);
		ent = &cl_parse_entities[num];

		if (!ent->solid)
			continue;

		if (CL_ClipLeavesOut (clip, ent->number))
			continue;

		if (ent->solid == 31)
		{	// special value for bmodel
			cmodel = cl.model_clip[ent->modelindex];
			if (!cmodel)
				continue;
			headnode = cmodel->headnode;
			angles = ent->angles;
		}
		else
		{	// encoded bbox
			x = 8*(ent->solid & 31);
			zd = 8*((ent->solid>>5) & 31);
			zu = 8*((ent->solid>>10) & 63) - 32;

			bmins[0] = bmins[1] = -x;
			bmaxs[0] = bmaxs[1] = x;
			bmins[2] = -zd;
			bmaxs[2] = zu;

			headnode = CM_HeadnodeForBox (bmins, bmaxs);
			angles = vec3_origin;	// boxes don't rotate
		}

		if (tr->allsolid)
			return;

		trace = CM_TransformedBoxTrace (start, end,
			mins, maxs, headnode,  clip->mask,
			ent->origin, angles);

		if (trace.allsolid || trace.startsolid ||
		trace.fraction < tr->fraction)
		{
			trace.ent = (struct edict_s *)ent;
		 	if (tr->startsolid)
			{
				*tr = trace;
				tr->startsolid = true;
			}
			else
				*tr = trace;
		}
		else if (trace.startsolid)
			tr->startsolid = true;
	}
}


/*
================
CL_PMTraceMask

A trace through the map, which stops it at the contents in world_mask, and through the solid entities other than the
local player, which stop it at MASK_PLAYERSOLID.
================
*/
trace_t		CL_PMTraceMask (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, int world_mask)
{
	trace_t	t;
	entclip_t	clip = {MASK_PLAYERSOLID, cl.playernum+1};

	// check against world
	t = CM_BoxTrace (start, end, mins, maxs, 0, world_mask);
	if (t.fraction < 1.0)
		t.ent = (struct edict_s *)1;

	// check all other solid models
	CL_ClipMoveToEntities (start, mins, maxs, end, &clip, &t);

	return t;
}

/*
================
CL_PMTrace
================
*/
trace_t		CL_PMTrace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	return CL_PMTraceMask (start, mins, maxs, end, MASK_PLAYERSOLID);
}

#define FLAME_ALPHA_STEP		4	// units the world trace moves on to leave a see-through brush

// the world trace of the flame: it goes on past each see-through brush it hits
static trace_t	CL_FlameWorldTrace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, int mask)
{
	vec3_t	dir, from;
	float	len, travelled;
	trace_t	t;

	t = CM_BoxTrace (start, end, mins, maxs, 0, mask);
	VectorSubtract (end, start, dir);
	len = VectorNormalize (dir);
	if (len <= 0)
		return t;

	// each time a see-through brush is hit, trace on from just past it
	travelled = 0;
	while (t.fraction < 1 && (t.contents & CONTENTS_ALPHA))
	{
		travelled += t.fraction * (len - travelled) + FLAME_ALPHA_STEP;
		if (travelled >= len)
		{
			t.fraction = 1;
			VectorCopy (end, t.endpos);
			t.startsolid = t.allsolid = false;
			t.contents = 0;
			return t;
		}
		VectorMA (start, travelled, dir, from);
		t = CM_BoxTrace (from, end, mins, maxs, 0, mask);
	}

	// the fraction is of the whole trace
	t.fraction = (travelled + t.fraction * (len - travelled)) / len;
	return t;
}

/*
================
CL_TraceThroughAlpha

A trace for the weapon effects that stop at what is solid to the eye (the flame, the railgun's hit point): the world and
the solid entities, under the contents mask given, leaving out the entity numbered ignore (the shooter). As in Kingpin
1.21, it passes through the world's see-through brushes (fences, grates) and, as in the community patch, through the
entities that are drawn with alpha surfaces (up to TRACE_SKIP_MAX of them).
================
*/
trace_t		CL_TraceThroughAlpha (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, int mask, int ignore)
{
	entclip_t		clip = {mask, ignore};
	const entity_state_t	*ent;
	trace_t			world, t;

	world = CL_FlameWorldTrace (start, mins, maxs, end, mask);
	t = world;
	CL_ClipMoveToEntities (start, mins, maxs, end, &clip, &t);

	while (t.ent)
	{
		ent = (const entity_state_t *)t.ent;
		if (ent->renderfx2 & RF2_SURF_ALPHA)
			t.contents |= CONTENTS_ALPHA;
		if (!(t.contents & CONTENTS_ALPHA) || clip.num_skip == TRACE_SKIP_MAX)
			break;

		// leave this entity out and trace again
		clip.skip[clip.num_skip++] = ent->number;
		t = world;
		CL_ClipMoveToEntities (start, mins, maxs, end, &clip, &t);
	}

	return t;
}

int		CL_PMpointcontents (vec3_t point)
{
	int			i;
	entity_state_t	*ent;
	int			num;
	cmodel_t		*cmodel;
	int			contents;

	contents = CM_PointContents (point, 0);

	for (i=0 ; i<cl.frame.num_entities ; i++)
	{
		num = (cl.frame.parse_entities + i)&(MAX_PARSE_ENTITIES-1);
		ent = &cl_parse_entities[num];

		if (ent->solid != 31) // special value for bmodel
			continue;

		cmodel = cl.model_clip[ent->modelindex];
		if (!cmodel)
			continue;

		contents |= CM_TransformedPointContents (point, cmodel->headnode, ent->origin, ent->angles);
	}

	return contents;
}


/*
=================
CL_PredictMovement

Fills in what the prediction reads and runs it. Called once per drawn frame
=================
*/
void CL_PredictMovement (void)
{
	predin_t	in;

	if (cls.state != ca_active)
		return;

	if (cl_paused->value)
		return;

	memset (&in, 0, sizeof(in));
	in.base = cl.frame.playerstate.pmove;
	in.ack = cls.netchan.incoming_acknowledged;
	in.current = cls.netchan.outgoing_sequence;
	in.snap_nearest = cls.snapfix;
	in.cmds = cl.cmds;
	in.pending_msec = cl_pending_msec;
	if (in.pending_msec >= 1)
		CL_PendingCmd (&in.pending, in.pending_msec);
	VectorCopy (cl.viewangles, in.viewangles);
	in.realtime = cls.realtime;
	in.frametime = cls.frametime;
	in.move_frac = cl_move_frac;
	in.async = cl_async_on;
	in.predict = cl_predict->value != 0;
	in.trace = CL_PMTrace;
	in.pointcontents = CL_PMpointcontents;

	if (!CL_Predict (&in, &cl.pred) && cl_showmiss->value)
		Com_Printf ("exceeded CMD_BACKUP\n");
}
