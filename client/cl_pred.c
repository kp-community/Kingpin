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

static predwatch_t	cl_predwatch;
static int			cl_predwatch_epoch;		// the cls.epoch it was cleared for
static int			cl_predwatch_seq;		// the command whose step it saw last

// returns the prediction watch, cleared first if the client's state was cleared since its last use; NULL while the
// client does not predict with a module
static predwatch_t *CL_PredWatch (void)
{
	if (!Movelevel_ClientRunsModule ())
		return NULL;
	if (cl_predwatch_epoch != cls.epoch)
	{
		CL_PredWatchClear (&cl_predwatch);
		cl_predwatch_epoch = cls.epoch;
		cl_predwatch_seq = 0;
	}
	return &cl_predwatch;
}

// gives the watch a snapshot's check: the position predicted for the acknowledged command, and CL_PredictCheck's delta
// and len
static void CL_WatchSnapshot (const int predicted[3], const int delta[3], int len)
{
	predwatch_t	*w;
	predcheck_t	c;
	int			i;

	if (!KPLOG_ON (LA_MOVE, LL_DEBUG))
		return;
	w = CL_PredWatch ();
	if (!w)
		return;
	c.srv_frame = cl.frame.serverframe;
	c.ack = cls.netchan.incoming_acknowledged;
	c.realtime = cls.realtime;
	for (i=0 ; i<3 ; i++)
	{
		c.server[i] = cl.frame.pmw.origin[i];
		c.delta[i] = delta[i];
		c.predicted[i] = predicted[i];
	}
	c.len = len;
	c.pm_type = cl.frame.playerstate.pmove.pm_type;
	c.mode = cl.pred.sent.mode;
	c.pm_flags = cl.frame.playerstate.pmove.pm_flags;
	CL_PredWatchCheck (w, &c);
}

// the number of the entity a client trace hit: 0 for the world, -1 for none
static int CL_PredWatchEntity (struct edict_s *ent)
{
	if (!ent)
		return -1;
	if (ent == CL_WORLD_ENT)
		return 0;
	return ((const entity_state_t *)ent)->number;
}

// gives the watch the predicted step of the last sent command, once per command
static void CL_WatchSentStep (void)
{
	const prediction_t	*p = &cl.pred;
	const usercmd_t		*cmd = &cl.cmds[p->sent.seq & (CMD_BACKUP-1)];
	predwatch_t			*w;
	predstep_t			s;

	if (!KPLOG_ON (LA_MOVE, LL_INFO))
		return;
	w = CL_PredWatch ();
	if (!w || p->sent.seq == cl_predwatch_seq)
		return;
	cl_predwatch_seq = p->sent.seq;
	memset (&s, 0, sizeof(s));
	s.srv_frame = cl.frame.serverframe;
	s.ack = cls.netchan.incoming_acknowledged;
	s.realtime = cls.realtime;
	s.msec = cmd->msec;
	VectorCopy (p->sent.origin, s.at);
	VectorCopy (p->sent.mins, s.mins);
	VectorCopy (p->sent.maxs, s.maxs);
	VectorCopy (p->sent.velocity, s.velocity);
	s.pm_type = p->sent.pm_type;
	s.mode = p->sent.mode;
	s.ground = p->sent.ground;
	s.asks = cmd->forwardmove || cmd->sidemove || cmd->upmove;
	VectorCopy (cl.frame.pmw.origin, s.server);
	s.trace = CL_PMTrace;
	s.entity = CL_PredWatchEntity;
	CL_PredWatchStep (w, &s);
}

/*
===================
CL_CheckPredictionError
===================
*/
void CL_CheckPredictionError (void)
{
	int		predicted[3], delta[3];
	int		len;
	frame_t	*oldframe;

	if (!Movelevel_Client (cl_predict->value != 0) || (cl.frame.playerstate.pmove.pm_flags & PMF_NO_PREDICTION))
		return;

	VectorCopy (cl.pred.origins[cls.netchan.incoming_acknowledged & (CMD_BACKUP - 1)], predicted);
	len = CL_PredictCheck (&cl.pred, cls.netchan.incoming_acknowledged, cl.frame.pmw.origin, delta);
	CL_WatchSnapshot (predicted, delta, len);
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


// fills in what CL_Predict reads for this frame from the client's state
static void CL_PredictInput (predin_t *in)
{
	memset (in, 0, sizeof(*in));
	in->base = cl.frame.playerstate.pmove;
	in->basew = cl.frame.pmw;
	in->wide = cl.movement == CL_MOVE_WIDE;
	memcpy (in->values, cl.frame.movevalues, sizeof(in->values));
	memcpy (in->state, cl.frame.movestate, sizeof(in->state));
	in->ack = cls.netchan.incoming_acknowledged;
	in->current = cls.netchan.outgoing_sequence;
	in->snap_nearest = cls.snapfix;
	in->cmds = cl.cmds;
	in->pending_msec = cl_pending_msec;
	if (in->pending_msec >= 1)
		CL_PendingCmd (&in->pending, in->pending_msec);
	VectorCopy (cl.viewangles, in->viewangles);
	in->realtime = cls.realtime;
	in->frametime = cls.frametime;
	in->move_frac = cl_move_frac;
	in->async = cl_async_on;
	in->move = Movelevel_Client (cl_predict->value != 0);
	in->trace = CL_PMTrace;
	in->pointcontents = CL_PMpointcontents;
	in->world = (pmworld_t){ CL_PMShapeTrace, cl.playernum };
}

/*
=================
CL_PredictMovement

Runs the prediction once per drawn frame, then works out the bound stats (cl_hudstat.c). A level whose movement the
client cannot run is not predicted (only the view angles are set); on CL_MOVE_NONE the predicted origin is the server's.
=================
*/
void CL_PredictMovement (void)
{
	predin_t	in;
	int			i;
	qboolean	ran, predicted;

	if (cls.state != ca_active)
		return;

	if (cl_paused->value)
		return;

	CL_PredictInput (&in);
	ran = CL_Predict (&in, &cl.pred);
	if (!ran && cl_showmiss->value)
		Com_Printf ("exceeded CMD_BACKUP\n");
	if (cl.movement == CL_MOVE_NONE)
		for (i=0 ; i<3 ; i++)
			cl.pred.origin[i] = cl.frame.pmw.origin[i]*0.125;
	predicted = ran && CL_PredictsMovement (&in) && !cl.attractloop && cl.movement != CL_MOVE_NONE;
	CL_HudStatFrame (&cl.hudstat, &cl.pred, predicted);
	CL_WatchSentStep ();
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
