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
// cl_predcore.c -- the client's movement prediction (cl_predcore.h): a function of its input, with no client state
#include "../qcommon/qcommon.h"
#include "cl_predcore.h"

/*
===================
CL_PredictCheck

The server's origin after command ack, against what was predicted for it: delta gets the difference in 1/8 units, the
error the view eases out is set from it and the ring is corrected. Over PRED_TELEPORT the error is cleared instead.
Returns the sum of the absolute values of delta.
===================
*/
int CL_PredictCheck (prediction_t *p, int ack, const short origin[3], int delta[3])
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
void CL_PredictClearError (prediction_t *p)
{
	VectorClear (p->error);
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
qboolean CL_Predict (const predin_t *in, prediction_t *p)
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
