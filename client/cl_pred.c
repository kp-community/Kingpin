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

// what one prediction reads. Everything pointed to is borrowed for the call
typedef struct
{
	// from the last snapshot
	pmove_state_t	base;			// the server's player movement state

	// from the channel
	int				ack;			// last command the server has run
	int				current;		// sequence the next command will get
	qboolean		snap_nearest;	// the server rounds positions to the nearest eighth

	// from input
	const usercmd_t	*cmds;			// ring of CMD_BACKUP commands, by sequence
	usercmd_t		pending;		// the command that would be sent now (cl_async)
	int				pending_msec;	// the time it covers; 0 = none
	vec3_t			viewangles;		// the client's own view angles

	// from the frame loop
	int				realtime;		// milliseconds
	float			frametime;		// seconds
	float			move_frac;		// the part of this frame's time the commands do not cover, in milliseconds
	qboolean		async;			// several frames are drawn per command

	// settings
	qboolean		predict;		// cl_predict

	// the world, as pmove_t takes it
	trace_t			(*trace) (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end);
	int				(*pointcontents) (vec3_t point);
} predin_t;



#define PRED_TELEPORT	640		// a miss over this (80 world units, in 1/8 units) is a teleport: the error is cleared instead

/*
===================
CL_PredictCheck

The server's origin after command ack, against what was predicted for it: delta gets the difference in 1/8 units, the
error the view eases out is set from it and the ring is corrected. Over PRED_TELEPORT the error is cleared instead.
Returns the sum of the absolute values of delta.
===================
*/
static int CL_PredictCheck (prediction_t *p, int ack, const short origin[3], int delta[3])
{
	int		frame;
	int		i;
	int		len;

	// the last usercmd_t we sent that the server has processed
	frame = ack & (CMD_BACKUP-1);

	// compare what the server returned with what we had predicted it to be
	VectorSubtract (origin, p->origins[frame], delta);

	// save the prediction error for interpolation
	len = abs(delta[0]) + abs(delta[1]) + abs(delta[2]);
	if (len > PRED_TELEPORT)
	{	// a teleport or something
		VectorClear (p->error);
	}
	else
	{
		VectorCopy (origin, p->origins[frame]);

		// save for error interpolation
		for (i=0 ; i<3 ; i++)
			p->error[i] = delta[i]*0.125;
	}
	return len;
}

// the player was placed by the server: there is no miss to ease out
static void CL_PredictClearError (prediction_t *p)
{
	VectorClear (p->error);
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


/*
====================
CL_ClipMoveToEntities

Clips the trace against the solid entities, under the contents mask given and leaving out the entity numbered ignore.
====================
*/
static void CL_ClipMoveToEntities ( vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, trace_t *tr, int mask, int ignore )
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

		if (ent->number == ignore)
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
			mins, maxs, headnode,  mask,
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
CL_PMTrace
================
*/
trace_t		CL_PMTrace (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end)
{
	trace_t	t;

	// check against world
	t = CM_BoxTrace (start, end, mins, maxs, 0, MASK_PLAYERSOLID | (pm_trace_mask_extra * 0x38));
	if (t.fraction < 1.0)
		t.ent = (struct edict_s *)1;

	// check all other solid models
	if (pm_trace_clip_ents)
		CL_ClipMoveToEntities (start, mins, maxs, end, &t, MASK_PLAYERSOLID, cl.playernum+1);

	return t;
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
#define TRACE_SKIP_MAX	8

trace_t		CL_TraceThroughAlpha (vec3_t start, vec3_t mins, vec3_t maxs, vec3_t end, int mask, int ignore)
{
	entity_state_t	*skipped[TRACE_SKIP_MAX];
	int				skipped_solid[TRACE_SKIP_MAX];
	entity_state_t	*ent;
	trace_t			world, t;
	int				i, num;

	world = CL_FlameWorldTrace (start, mins, maxs, end, mask);
	t = world;
	CL_ClipMoveToEntities (start, mins, maxs, end, &t, mask, ignore);

	num = 0;
	while (t.ent)
	{
		ent = (entity_state_t *)t.ent;
		if (ent->renderfx2 & RF2_SURF_ALPHA)
			t.contents |= CONTENTS_ALPHA;
		if (!(t.contents & CONTENTS_ALPHA) || num == TRACE_SKIP_MAX)
			break;

		// leave this entity out and trace again
		skipped[num] = ent;
		skipped_solid[num] = ent->solid;
		ent->solid = 0;
		num++;
		t = world;
		CL_ClipMoveToEntities (start, mins, maxs, end, &t, mask, ignore);
	}

	for (i = 0 ; i < num ; i++)
		skipped[i]->solid = skipped_solid[i];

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
CL_PmVehicle

The vehicles' movement carries state from one Pmove to the next, so they are predicted from the commands sent only
=================
*/
static qboolean CL_PmVehicle (int pm_type)
{
	return pm_type >= PM_HOVERCAR && pm_type <= PM_CAR;
}

/*
=================
CL_StepSmooth

A rise of step (in 1/8 units) on the ground by one command is a stair step: the view is lowered by it and brought up over
the next frames. Returns whether it was one.
=================
*/
static qboolean CL_StepSmooth (const predin_t *in, prediction_t *p, int step, const pmove_t *pm)
{
	if (step > 63 && step < 160 && (pm->s.pm_flags & PMF_ON_GROUND) )
	{
		p->step = step * 0.125;
		p->step_time = in->realtime - in->frametime * 500;
		return true;
	}
	return false;
}

/*
=================
CL_Predict

Runs the commands the server has not acknowledged yet (and the pending one) from the server's movement state, and writes
the result to p: the view origin and angles, the stair step, the vehicle angles and the origin after each command. Besides
in and Pmove's results, it reads only what it wrote to p before (the origins, and the commands whose stair step it
has taken). Returns false when more than CMD_BACKUP commands are outstanding: p is left as it was.
=================
*/
static qboolean CL_Predict (const predin_t *in, prediction_t *p)
{
	int			ack, current;
	int			frame;
	const usercmd_t	*cmd;
	pmove_t		pm;
	int			i;
	int			oldz;
	int			frame_ran = 0;		// a command was predicted (see the end)

	if (!in->predict || (in->base.pm_flags & PMF_NO_PREDICTION))
	{	// just set angles
		for (i=0 ; i<3 ; i++)
		{
			p->angles[i] = in->viewangles[i] + SHORT2ANGLE(in->base.delta_angles[i]);
		}
		return true;
	}

	ack = in->ack;
	current = in->current;

	// if we are too far out of date, just freeze
	if (current - ack >= CMD_BACKUP)
		return false;

	// copy current state to pmove
	memset (&pm, 0, sizeof(pm));
	pm.trace = in->trace;
	pm.pointcontents = in->pointcontents;

	pm.s = in->base;

//	SCR_DebugGraph (current - ack - 1, 0);

	frame = 0;

	pm_snap_nearest = in->snap_nearest;	// the server rounds this client's position the same way (kpded2's "snp")

	// run frames
	while (++ack < current)
	{
		frame = ack & (CMD_BACKUP-1);
		cmd = &in->cmds[frame];

		pm.cmd = *cmd;
		Pmove (&pm);
		frame_ran = 1;

		// save for debug checking
		VectorCopy (pm.s.origin, p->origins[frame]);

		if (pm.s.pm_type == PM_HOVERCAR_GROUND || pm.s.pm_type == PM_BIKE)
		{
			p->vehicle_vec[0] = pm_vehicle_vec[0];
			p->vehicle_vec[1] = pm_vehicle_vec[1];
			p->vehicle_vec[2] = pm_vehicle_vec[2];
		}
	}

	// the stair step of the last command sent. With cl_async several frames are drawn per command: the step is taken once
	// per command (it restarted the smoothing on each of those frames), and not again if it was taken while the command
	// was pending
	if (!in->async || (p->step_seq != current - 1 && p->pending_step_seq != current - 1))
	{
		int		oldframe = (ack-2) & (CMD_BACKUP-1);

		oldz = p->origins[oldframe][2];
		CL_StepSmooth (in, p, pm.s.origin[2] - oldz, &pm);
	}
	p->step_seq = current - 1;

	// cl_async: the time since the last command, as the command that would be sent now. Without it the view only moved when
	// a command went out (cl_maxfps, or about 20 a second while idle) however many frames were drawn. Vehicles keep the commands
	// sent: their movement carries state from one Pmove to the next.
	if (in->pending_msec >= 1 && !CL_PmVehicle (pm.s.pm_type))
	{
		oldz = pm.s.origin[2];
		pm.cmd = in->pending;
		Pmove (&pm);
		frame_ran = 1;

		if (p->pending_step_seq != current && CL_StepSmooth (in, p, pm.s.origin[2] - oldz, &pm))
			p->pending_step_seq = current;
	}
	pm_snap_nearest = false;


	// copy results out for rendering
	p->origin[0] = pm.s.origin[0]*0.125;
	p->origin[1] = pm.s.origin[1]*0.125;
	p->origin[2] = pm.s.origin[2]*0.125;

	// the commands cover whole milliseconds; the rest of the frame's exact time (under a millisecond either way, cl_main.c)
	// is covered by the velocity, so the view moves by the same distance in every frame of a steady run. The same movement
	// types as the pending command (spectators too), except frozen: Pmove does not move it, but keeps the server's velocity
	if (in->move_frac && !CL_PmVehicle (pm.s.pm_type) && pm.s.pm_type != PM_FREEZE)
	{
		for (i=0 ; i<3 ; i++)
			p->origin[i] += pm.s.velocity[i] * 0.125 * (in->move_frac * 0.001);
	}

	if (frame_ran)
		VectorCopy (pm.viewangles, p->angles);
	else
	{
		// every command sent has been acknowledged, so no Pmove ran and pm.viewangles is the memset's
		// (0, 0, 0). Quake II sent a command every frame before this call, so one was always outstanding; with cl_async (N6) commands go
		// out at cl_maxfps and frames are drawn in between, and those frames looked north (yaw 0) until the next command: the view
		// alternated between two directions at a high frame rate. The angles are those of the last command sent, as PM_ClampAngles
		// makes them (the origin above is the server's, which has run that command).
		cmd = &in->cmds[(current - 1) & (CMD_BACKUP-1)];
		if (pm.s.pm_flags & PMF_TIME_TELEPORT)
		{
			p->angles[YAW] = SHORT2ANGLE(cmd->angles[YAW] + pm.s.delta_angles[YAW]);
			p->angles[PITCH] = 0;
			p->angles[ROLL] = 0;
		}
		else
		{
			for (i=0 ; i<3 ; i++)
				p->angles[i] = SHORT2ANGLE((short)(cmd->angles[i] + pm.s.delta_angles[i]));
			if (p->angles[PITCH] > 89 && p->angles[PITCH] < 180)
				p->angles[PITCH] = 89;
			else if (p->angles[PITCH] < 271 && p->angles[PITCH] >= 180)
				p->angles[PITCH] = 271;
		}
	}
	return true;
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
