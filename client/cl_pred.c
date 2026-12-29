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
#include "../qcommon/movelevel.h"
#include "cl_predwatch.h"
#include "cl_present.h"

static predwatch_t	cl_predwatch;
static int			cl_predwatch_count;		// the cl.servercount it was cleared for
static int			cl_predwatch_seq;		// the command whose step it saw last

// the prediction watch, cleared at a level's start and on a new connection (its commands' sequence starts again); NULL
// while the client's movement is not a module
static predwatch_t *CL_PredWatch (void)
{
	if (!Movelevel_ClientRunsModule ())
		return NULL;
	if (cl_predwatch_count != cl.servercount || cl.pred.end_seq < cl_predwatch_seq)
	{
		CL_PredWatchClear (&cl_predwatch);
		cl_predwatch_count = cl.servercount;
		cl_predwatch_seq = 0;
	}
	return &cl_predwatch;
}

// the snapshot's check, which gave delta and len (CL_PredictCheck), to the watch
static void CL_PredWatchChecked (const int delta[3], int len)
{
	predwatch_t	*w = CL_PredWatch ();
	predcheck_t	c;
	int			i;

	if (!w)
		return;
	c.srv_frame = cl.frame.serverframe;
	c.ack = cls.netchan.incoming_acknowledged;
	c.realtime = cls.realtime;
	for (i = 0; i < 3; i++)
	{
		c.server[i] = cl.frame.pmw.origin[i];
		c.delta[i] = delta[i];
		c.predicted[i] = (int)((int64_t)c.server[i] - delta[i]);
	}
	c.len = len;
	c.pm_type = cl.frame.playerstate.pmove.pm_type;
	c.mode = cl.pred.mode;
	c.pm_flags = cl.frame.playerstate.pmove.pm_flags;
	CL_PredWatchCheck (w, &c);
}

// the number of a trace's entity: the world's 0 (CL_WorldTrace), a solid entity's its own; -1 for none
static int CL_PredWatchEntity (struct edict_s *ent)
{
	if (!ent)
		return -1;
	if (ent == (struct edict_s *)1)
		return 0;
	return ((const entity_state_t *)ent)->number;
}

// whether the run of in ended with its pending command, as CL_Predict runs one: of a millisecond or more, after a last
// sent command of a movement type that is no vehicle
static qboolean CL_PredPendingRan (const predin_t *in)
{
	return in->pending_msec >= 1 && !CL_PmVehicle (cl.pred.pm_type);
}

// the last sent command's predicted step of the run of in to the watch, once per command (CL_PredictMovement)
static void CL_PredWatchStepped (const predin_t *in)
{
	const prediction_t	*p = &cl.pred;
	const usercmd_t		*cmd = &cl.cmds[p->end_seq & (CMD_BACKUP-1)];
	predwatch_t			*w;
	predstep_t			s;

	if (!KPLOG_ON (LA_MOVE, LL_INFO))
		return;
	w = CL_PredWatch ();
	if (!w || p->end_seq == cl_predwatch_seq)
		return;
	cl_predwatch_seq = p->end_seq;
	memset (&s, 0, sizeof(s));
	s.srv_frame = cl.frame.serverframe;
	s.ack = cls.netchan.incoming_acknowledged;
	s.realtime = cls.realtime;
	s.seq = p->end_seq;
	s.msec = cmd->msec;
	VectorCopy (p->end, s.at);
	VectorCopy (p->mins, s.mins);
	VectorCopy (p->maxs, s.maxs);
	VectorCopy (p->velocity, s.velocity);
	s.pm_type = p->pm_type;
	s.mode = p->mode;
	s.ground = p->ground;
	s.asks = cmd->forwardmove || cmd->sidemove || cmd->upmove;
	VectorCopy (cl.frame.pmw.origin, s.server);
	s.trace = CL_PMTrace;
	s.entity = CL_PredWatchEntity;
	if (cl.predlocal.local.floats + cl.predlocal.local.ints)
		s.local = &cl.predlocal.local;
	s.pending = CL_PredPendingRan (in);
	CL_PredWatchStep (w, &s);
}

// the local words of the run's last step and the movement type it left (cl.predlocal); none when the run did not
// predict (move NULL) or its last step was not a module's that succeeded
static void CL_PredLocal (pmstepfn_t move)
{
	const movecode_local_t	*local = move ? Movelevel_ClientLocalWords () : NULL;

	if (local)
		cl.predlocal.local = *local;
	else
		memset (&cl.predlocal.local, 0, sizeof(cl.predlocal.local));
	cl.predlocal.mode = cl.pred.state.mode;
}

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

	if (!Movelevel_Client (cl_predict->value != 0) || (cl.frame.playerstate.pmove.pm_flags & PMF_NO_PREDICTION))
		return;

	len = CL_PredictCheck (&cl.pred, cls.netchan.incoming_acknowledged, cl.frame.pmw.origin, delta);
	CL_PredWatchChecked (delta, len);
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


/*
=================
CL_PredictMovement

Fills in what the prediction reads and runs it. Called once per drawn frame. A level whose movement the client cannot
run (Movelevel_Client gives no step) is not predicted: only the view angles are set, as with cl_predict 0; on one whose
movement it does not know (CL_MOVE_NONE) the predicted origin is the server's, which the crosshair's name and the lag
record read. Returns whether the prediction moved on (not while not in the game or paused, nor with more than
CMD_BACKUP commands outstanding).
=================
*/
qboolean CL_PredictMovement (void)
{
	predin_t	in;
	qboolean	ran;
	int			i;

	if (cls.state != ca_active)
		return false;

	if (cl_paused->value)
		return false;

	memset (&in, 0, sizeof(in));
	in.base = cl.frame.playerstate.pmove;
	in.basew = cl.frame.pmw;
	in.wide = cl.movement == CL_MOVE_WIDE;
	memcpy (in.values, cl.frame.movevalues, sizeof(in.values));
	memcpy (in.state, cl.frame.movestate, sizeof(in.state));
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
	in.move = Movelevel_Client (cl_predict->value != 0);
	in.trace = CL_PMTrace;
	in.pointcontents = CL_PMpointcontents;
	in.world = (pmworld_t){ CL_PMShapeTrace, cl.playernum };

	ran = CL_Predict (&in, &cl.pred);
	if (!ran && cl_showmiss->value)
		Com_Printf ("exceeded CMD_BACKUP\n");
	if (cl.movement == CL_MOVE_NONE)
		for (i=0 ; i<3 ; i++)
			cl.pred.origin[i] = cl.frame.pmw.origin[i]*0.125;
	CL_PredLocal (in.move);
	CL_PresentStatFrame (&cl.predstat);
	CL_PredWatchStepped (&in);
	return ran;
}


/*
=================
CL_WorldView

The one place the world queries read the client: the solid entities of the current snapshot and the inline models.
=================
*/
void CL_WorldView (cl_world_t *w)
{
	w->ents = cl_parse_entities;
	w->ring_mask = MAX_PARSE_ENTITIES - 1;
	w->first = cl.frame.parse_entities;
	w->count = cl.frame.num_entities;
	w->models = cl.model_clip;
	w->num_models = cl.num_models;
	w->origins = NULL;
	w->shapes = cl_parse_shapes;
}

/*
================
CL_PMTrace

The map and the solid entities other than the local player, both stopping the trace at MASK_PLAYERSOLID.
================
*/
trace_t		CL_PMTrace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	cl_world_t	w;
	cl_clip_t	clip = {MASK_PLAYERSOLID, MASK_PLAYERSOLID, cl.playernum+1};

	CL_WorldView (&w);
	return CL_WorldTrace (&w, start, mins, maxs, end, &clip);
}

/*
================
CL_PMShapeTrace

A movement module's shaped trace: the map and the solid entities other than the moving player, both stopping the shape
at mask.
================
*/
trace_t		CL_PMShapeTrace (const vec3_t start, const vec3_t end, const cmshape_t *shape, int mask, int mover)
{
	cl_world_t	w;
	cl_clip_t	clip = {mask, mask, mover + 1};

	CL_WorldView (&w);
	return CL_WorldShapeTrace (&w, start, end, shape, &clip);
}

int		CL_PMpointcontents (vec3_t point)
{
	cl_world_t	w;

	CL_WorldView (&w);
	return CL_WorldPointContents (&w, point);
}

// the flame and the railgun's hit point: through see-through brushes and entities (cl_world.c), leaving out the entity numbered ignore
trace_t		CL_TraceThroughAlpha (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, int mask, int ignore)
{
	cl_world_t	w;
	cl_clip_t	clip = {mask, mask, ignore};

	CL_WorldView (&w);
	return CL_WorldTraceThroughAlpha (&w, start, mins, maxs, end, &clip);
}
