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
	int		frame;
	int		delta[3];
	int		i;
	int		len;
	frame_t	*oldframe;

	if (!cl_predict->value || (cl.frame.playerstate.pmove.pm_flags & PMF_NO_PREDICTION))
		return;

	// calculate the last usercmd_t we sent that the server has processed
	frame = cls.netchan.incoming_acknowledged;
	frame &= (CMD_BACKUP-1);

	// compare what the server returned with what we had predicted it to be
	VectorSubtract (cl.frame.playerstate.pmove.origin, cl.predicted_origins[frame], delta);

	// save the prediction error for interpolation
	len = abs(delta[0]) + abs(delta[1]) + abs(delta[2]);
	if (len > 640)	// 80 world units
	{	// a teleport or something
		VectorClear (cl.prediction_error);
	}
	else
	{
		if (cl_showmiss->value && (delta[0] || delta[1] || delta[2]) )
			Com_Printf ("prediction miss on %i: %i %i %i\n", cl.frame.serverframe,
			delta[0], delta[1], delta[2]);

		if (len)
			CL_NetStats_PredictionMiss (len);		// net.window (cl_netstats.c)
		VectorCopy (cl.frame.playerstate.pmove.origin, cl.predicted_origins[frame]);

		// save for error itnerpolation
		for (i=0 ; i<3 ; i++)
			cl.prediction_error[i] = delta[i]*0.125;
	}

	oldframe = &cl.frames[(cl.frame.serverframe - 1) & UPDATE_MASK];
	if (oldframe->serverframe == cl.frame.serverframe - 1 && (oldframe->playerstate.pmove.pm_flags & PMF_NO_PREDICTION))
		VectorClear (cl.prediction_error);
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

Sets cl.predicted_origin and cl.predicted_angles
=================
*/

/*
=================
CL_StepSmooth

A rise of step (in 1/8 units) on the ground by one command is a stair step: the view is lowered by it and brought up over
the next frames. Returns whether it was one.
=================
*/
// the vehicles' movement carries state from one Pmove to the next, so they are predicted from the commands sent only
static qboolean CL_PmVehicle (int pm_type)
{
	return pm_type >= PM_HOVERCAR && pm_type <= PM_CAR;
}

static qboolean CL_StepSmooth (int step, const pmove_t *pm)
{
	if (step > 63 && step < 160 && (pm->s.pm_flags & PMF_ON_GROUND) )
	{
		cl.predicted_step = step * 0.125;
		cl.predicted_step_time = cls.realtime - cls.frametime * 500;
		return true;
	}
	return false;
}

void CL_PredictMovement (void)
{
	int			ack, current;
	int			frame;
	usercmd_t	*cmd;
	pmove_t		pm;
	int			i;
	int			oldz;
	int			frame_ran = 0;		// a command was predicted (see the end)
	static int	step_seq, pending_step_seq;	// the commands whose stair step has been taken (sent, pending)

	if (cls.state != ca_active)
		return;

	if (cl_paused->value)
		return;

	if (!cl_predict->value || (cl.frame.playerstate.pmove.pm_flags & PMF_NO_PREDICTION))
	{	// just set angles
		for (i=0 ; i<3 ; i++)
		{
			cl.predicted_angles[i] = cl.viewangles[i] + SHORT2ANGLE(cl.frame.playerstate.pmove.delta_angles[i]);
		}
		return;
	}

	ack = cls.netchan.incoming_acknowledged;
	current = cls.netchan.outgoing_sequence;

	// if we are too far out of date, just freeze
	if (current - ack >= CMD_BACKUP)
	{
		if (cl_showmiss->value)
			Com_Printf ("exceeded CMD_BACKUP\n");
		return;	
	}

	// copy current state to pmove
	memset (&pm, 0, sizeof(pm));
	pm.trace = CL_PMTrace;
	pm.pointcontents = CL_PMpointcontents;

	pm.s = cl.frame.playerstate.pmove;

//	SCR_DebugGraph (current - ack - 1, 0);

	frame = 0;

	pm_snap_nearest = cls.snapfix;	// the server rounds this client's position the same way (kpded2's "snp")

	// run frames
	while (++ack < current)
	{
		frame = ack & (CMD_BACKUP-1);
		cmd = &cl.cmds[frame];

		pm.cmd = *cmd;
		Pmove (&pm);
		frame_ran = 1;

		// save for debug checking
		VectorCopy (pm.s.origin, cl.predicted_origins[frame]);

		if (pm.s.pm_type == PM_HOVERCAR_GROUND || pm.s.pm_type == PM_BIKE)
		{
			cl.kp_vehicle_vec[0] = pm_vehicle_vec[0];
			cl.kp_vehicle_vec[1] = pm_vehicle_vec[1];
			cl.kp_vehicle_vec[2] = pm_vehicle_vec[2];
		}
	}

	// the stair step of the last command sent. With cl_async several frames are drawn per command: the step is taken once
	// per command (it restarted the smoothing on each of those frames), and not again if it was taken while the command
	// was pending
	if (!cl_async_on || (step_seq != current - 1 && pending_step_seq != current - 1))
	{
		int		oldframe = (ack-2) & (CMD_BACKUP-1);

		oldz = cl.predicted_origins[oldframe][2];
		CL_StepSmooth (pm.s.origin[2] - oldz, &pm);
	}
	step_seq = current - 1;

	// cl_async: the time since the last command, as the command that would be sent now. Without it the view only moved when
	// a command went out (cl_maxfps, or about 20 a second while idle) however many frames were drawn. Vehicles keep the commands
	// sent: their movement carries state from one Pmove to the next.
	if (cl_pending_msec >= 1 && !CL_PmVehicle (pm.s.pm_type))
	{
		usercmd_t	pending;

		CL_PendingCmd (&pending, cl_pending_msec);
		oldz = pm.s.origin[2];
		pm.cmd = pending;
		Pmove (&pm);
		frame_ran = 1;

		if (pending_step_seq != current && CL_StepSmooth (pm.s.origin[2] - oldz, &pm))
			pending_step_seq = current;
	}
	pm_snap_nearest = false;


	// copy results out for rendering
	cl.predicted_origin[0] = pm.s.origin[0]*0.125;
	cl.predicted_origin[1] = pm.s.origin[1]*0.125;
	cl.predicted_origin[2] = pm.s.origin[2]*0.125;

	// the commands cover whole milliseconds; the rest of the frame's exact time (under a millisecond either way, cl_main.c)
	// is covered by the velocity, so the view moves by the same distance in every frame of a steady run. The same movement
	// types as the pending command (spectators too), except frozen: Pmove does not move it, but keeps the server's velocity
	if (cl_move_frac && !CL_PmVehicle (pm.s.pm_type) && pm.s.pm_type != PM_FREEZE)
	{
		for (i=0 ; i<3 ; i++)
			cl.predicted_origin[i] += pm.s.velocity[i] * 0.125 * (cl_move_frac * 0.001);
	}

	if (frame_ran)
		VectorCopy (pm.viewangles, cl.predicted_angles);
	else
	{
		// every command sent has been acknowledged, so no Pmove ran and pm.viewangles is the memset's
		// (0, 0, 0). Quake II sent a command every frame before this call, so one was always outstanding; with cl_async (N6) commands go
		// out at cl_maxfps and frames are drawn in between, and those frames looked north (yaw 0) until the next command: the view
		// alternated between two directions at a high frame rate. The angles are those of the last command sent, as PM_ClampAngles
		// makes them (the origin above is the server's, which has run that command).
		cmd = &cl.cmds[(current - 1) & (CMD_BACKUP-1)];
		if (pm.s.pm_flags & PMF_TIME_TELEPORT)
		{
			cl.predicted_angles[YAW] = SHORT2ANGLE(cmd->angles[YAW] + pm.s.delta_angles[YAW]);
			cl.predicted_angles[PITCH] = 0;
			cl.predicted_angles[ROLL] = 0;
		}
		else
		{
			for (i=0 ; i<3 ; i++)
				cl.predicted_angles[i] = SHORT2ANGLE((short)(cmd->angles[i] + pm.s.delta_angles[i]));
			if (cl.predicted_angles[PITCH] > 89 && cl.predicted_angles[PITCH] < 180)
				cl.predicted_angles[PITCH] = 89;
			else if (cl.predicted_angles[PITCH] < 271 && cl.predicted_angles[PITCH] >= 180)
				cl.predicted_angles[PITCH] = 271;
		}
	}
}
