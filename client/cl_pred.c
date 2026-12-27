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
record read
=================
*/
void CL_PredictMovement (void)
{
	predin_t	in;
	int			i;

	if (cls.state != ca_active)
		return;

	if (cl_paused->value)
		return;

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
	in.world = (pmworld_t){ CL_PMOrientedTrace, cl.playernum };

	if (!CL_Predict (&in, &cl.pred) && cl_showmiss->value)
		Com_Printf ("exceeded CMD_BACKUP\n");
	if (cl.movement == CL_MOVE_NONE)
		for (i=0 ; i<3 ; i++)
			cl.pred.origin[i] = cl.frame.pmw.origin[i]*0.125;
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
CL_PMOrientedTrace

A movement module's oriented trace: the map and the solid entities other than the moving player, both stopping the box
at mask.
================
*/
trace_t		CL_PMOrientedTrace (const vec3_t start, const vec3_t end, const cmobox_t *box, int mask, int mover)
{
	cl_world_t	w;
	cl_clip_t	clip = {mask, mask, mover + 1};

	CL_WorldView (&w);
	return CL_WorldOrientedTrace (&w, start, end, box, &clip);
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
